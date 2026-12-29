// PC version. See Water.hpp.

#include <types.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>
#include <vector>
#include "Water.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnLightMan.hpp"
#include "CharacterShadows.hpp"
#include "SceneryShadows.hpp"
#include "monado/config.hpp"
#include "monado/maps.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/MapMesh.hpp"
#include "monolib/scn/ModelLighting.hpp"
#include "monolib/scn/MovingSunMath.hpp"
#include "monolib/scn/WaterHost.hpp"
#include "monolib/work/PicturePair.hpp"
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

namespace better_water {

namespace {

using namespace nw4r;

// All lakes and seas have the same material: these waves, over each other this many times. A second sheet in the same
// place makes them brighter, with fewer.
const char WAVES[] = "wave_plus";
constexpr u32 SURFACE_LAYERS = 5;
constexpr u32 GLEAM_LAYERS = 2;
constexpr f32 MAX_HEIGHT = 0.5f; // of a surface, from its lowest to its highest point
constexpr f32 SHORE_WIDTH = 12.0f; // in meters

// Of the water of a map. See WaterView for most of it.
struct Look {
    int map; // MapInfo::id
    f32 shallow[3], deep[3], skyColor[3];
    f32 murk, skyTint, glints, swell, pace, dabs;
    f32 patternPace; // how fast the sparkle is, 1 as in the game
    f32 surfTime;    // in seconds, for a wave that runs up the beach and back. WATER_PERIOD is a multiple of it
    f32 surfReach;
    const char* surf; // texture of the surf of the game, of the things in LOD::LODManager. This one takes its place
};
const Look kLooks[] = {
    {.map = 101, // Colony 9
     .shallow = {0.29f, 0.55f, 0.64f},
     .deep = {0.106f, 0.30f, 0.45f},
     .skyColor = {0.92f, 1.01f, 1.13f},
     .murk = 1.0f,
     .skyTint = 0.15f,
     .glints = 0.35f,
     .swell = 0.18f,
     .pace = 0.15f,
     .dabs = 0.0f,
     .patternPace = 0.2f,
     .surfTime = 16.0f,
     .surfReach = 0.26f,
     .surf = "test009"},
    {.map = 1001, // Eryth Sea
     .shallow = {0.45f, 1.35f, 1.30f},
     .deep = {0.08f, 1.00f, 1.08f},
     .skyColor = {1.0f, 1.0f, 1.0f},
     .murk = 2.2f,
     .skyTint = 0.35f,
     .glints = 1.0f,
     .swell = 0.62f,
     .pace = 0.27f,
     .dabs = 1.0f,
     .patternPace = 0.2f,
     .surfTime = 32.0f / 3.0f,
     .surfReach = 0.40f,
     .surf = "test016"},
};

CScnItemModelNw4r* s_map = nullptr;
std::vector<const g3d::ResMatData*> s_surfaces, s_gleams;
struct Area { // of one surface
    f32 level;
    f32 minX, minZ, maxX, maxZ;
};
std::vector<Area> s_areas;
std::vector<monado::WaterPoint> s_points; // three for each triangle of all surfaces and their shores

f64 s_patternFrame = 0.0; // of the animation of the game's own water, see SlowPattern
f64 s_time = 0.0; // in seconds
f32 s_step = 0.0f; // of the last update

// Rings that swimmers leave behind, the oldest is overwritten
struct Ripple {
    f32 x, z, age, strength;
};
Ripple s_ripples[monado::WATER_RIPPLES];
u32 s_nextRipple = 0;
f32 s_sinceRipple = 0.0f;
constexpr f32 RIPPLE_TIME = 0.4f; // in seconds, between two of a swimmer
constexpr f32 RIPPLE_LIFE = 4.0f;

bool s_rains = false;
f32 s_rain = 0.0f;             // how much of it there is by now, 0 to 1
constexpr f32 RAIN_TIME = 3.0f; // in seconds, for it to come or go

bool s_isMirroring = false, s_isOriginal = false; // while these pictures are drawn

// For the scene that is being drawn
enum class State { NotDrawn, Drawn, Failed };
State s_state = State::NotDrawn;
CScn* s_scene = nullptr;
ml::DepthView s_picture;

u32 countWaveLayers(g3d::ResMat material) {
    u32 layers = 0;
    for (u32 i = 0; i < material.GetNumResTexPlttInfo(); i++) {
        const char* name = material.GetResTexPlttInfo(i).GetName();
        layers += name != nullptr && std::strncmp(name, WAVES, sizeof(WAVES) - 1) == 0;
    }
    return layers;
}

// Adds the triangles of a shape to s_points. False if it is no flat surface.
bool addSurface(const g3d::ResMdl& model, const g3d::ResShp& shape) {
    math::MTX34 matrix;
    if (!map_mesh::findMatrix(model, shape, &matrix)) {
        return false;
    }
    const std::vector<map_mesh::Vertex> vertices = map_mesh::readTriangles(shape);
    const std::vector<map_mesh::Point> positions = map_mesh::readPositions(model, shape, matrix);
    if (vertices.empty()) {
        return false;
    }
    std::vector<map_mesh::Point> points;
    points.reserve(vertices.size());
    for (const map_mesh::Vertex& vertex : vertices) {
        if (vertex.position >= positions.size()) {
            return false;
        }
        points.push_back(positions[vertex.position]);
    }
    const auto [low, high] = std::minmax_element(points.begin(), points.end(),
                                                 [](const auto& a, const auto& b) { return a.y < b.y; });
    if (high->y - low->y > MAX_HEIGHT) {
        return false;
    }
    Area area = {0.5f * (low->y + high->y), points[0].x, points[0].z, points[0].x, points[0].z};
    for (const map_mesh::Point& point : points) {
        area.minX = std::min(area.minX, point.x);
        area.minZ = std::min(area.minZ, point.z);
        area.maxX = std::max(area.maxX, point.x);
        area.maxZ = std::max(area.maxZ, point.z);
    }
    s_areas.push_back(area);
    for (const map_mesh::Point& point : points) {
        s_points.push_back({point.x, point.y, point.z, 0.0f});
    }
    return true;
}

// Makes the surfaces wider. Those of the game end a few meters before the beach, where a texture hides their edge.
void addShores() {
    using Corner = std::pair<s32, s32>; // in centimeters
    const auto getCorner = [](const monado::WaterPoint& point) {
        return Corner(std::lround(point.x * 100.0f), std::lround(point.z * 100.0f));
    };
    struct Edge {
        size_t start, end, opposite; // in s_points
        u32 triangles;
    };
    std::map<std::pair<Corner, Corner>, Edge> edges;
    for (size_t i = 0; i < s_points.size(); i++) {
        const size_t first = i - i % 3, next = first + (i + 1) % 3, opposite = first + (i + 2) % 3;
        const Corner a = getCorner(s_points[i]), b = getCorner(s_points[next]);
        edges.try_emplace({std::min(a, b), std::max(a, b)}, Edge{i, next, opposite, 0}).first->second.triangles++;
    }
    std::vector<monado::WaterPoint> shores;
    for (const auto& [key, edge] : edges) {
        const monado::WaterPoint &a = s_points[edge.start], &b = s_points[edge.end], &c = s_points[edge.opposite];
        const f32 length = std::hypot(b.x - a.x, b.z - a.z);
        if (edge.triangles != 1 || length < 0.01f) {
            continue;
        }
        const f32 alongX = (b.x - a.x) / length * SHORE_WIDTH, alongZ = (b.z - a.z) / length * SHORE_WIDTH;
        const bool isLeft = alongX * (c.z - a.z) - alongZ * (c.x - a.x) > 0.0f; // the triangle
        const f32 outX = isLeft ? alongZ : -alongZ, outZ = isLeft ? -alongX : alongX;
        // Longer at both ends, for the corners
        const monado::WaterPoint innerA = {a.x - alongX, a.y, a.z - alongZ, 1.0f};
        const monado::WaterPoint innerB = {b.x + alongX, b.y, b.z + alongZ, 1.0f};
        const monado::WaterPoint outerA = {innerA.x + outX, a.y, innerA.z + outZ, 1.0f};
        const monado::WaterPoint outerB = {innerB.x + outX, b.y, innerB.z + outZ, 1.0f};
        shores.insert(shores.end(), {innerA, innerB, outerA, outerA, innerB, outerB});
    }
    // Below the others, which they overlap
    s_points.insert(s_points.begin(), shores.begin(), shores.end());
}

const Look* findLook() {
    const int map = monado::maps::s_current;
    for (const Look& look : kLooks) {
        if (map >= 0 && monado::maps::MAPS[map].id == look.map) {
            return &look;
        }
    }
    return nullptr;
}

// The height of the surface that is closest from above or below.
f32 findLevel(const ml::CVec3& place) {
    f32 closest = 0.0f, level = 0.0f;
    bool isFirst = true;
    for (const Area& area : s_areas) {
        const f32 x = std::max({area.minX - place.x, place.x - area.maxX, 0.0f});
        const f32 z = std::max({area.minZ - place.z, place.z - area.maxZ, 0.0f});
        const f32 distance = x * x + z * z;
        if (isFirst || distance < closest) {
            closest = distance;
            level = area.level;
            isFirst = false;
        }
    }
    return level;
}

// Calls it with the feet of each character that stands or swims in the water, and with how much it swims, from 0 to 1.
// Not for those that are all under water.
template <typename Function>
void forEachSwimmer(CScn* scene, Function function) {
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        const CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        // What has a round shadow walks or swims
        if (model->mPolyShadow == nullptr || isCarried(model) || !isInScene(model)) {
            continue;
        }
        const ml::CVec3& hips = model->mBound.mCenter;
        const f32 level = findLevel(hips);
        const ml::CVec3 feet = getFeet(model);
        // Up to where a wave can reach them on the beach
        if (feet.y < level + 0.5f && hips.y + model->mBound.mRadius > level) {
            function(feet, std::clamp((level - hips.y) / 0.3f, 0.0f, 1.0f));
        }
    }
}

// Towards the sun, and its color. None at night, and in the shade of rain clouds it is as dark as the rest.
void findSunLight(monado::WaterView& view) {
    const f32 hour = (f32)s_scene->mLgtCtrl->mTime / 3600.0f;
    const f32 day = std::clamp(std::min(hour - moving_sun::SUNRISE, moving_sun::SUNSET - hour) / 0.5f, 0.0f, 1.0f);
    const CLightEnv& env = s_scene->mLightMan->mLight->mEnv;
    f32 brightest = 0.0f;
    for (u32 i = 0; i < env.mSlotMax[CLightEnv::SLOT_SUNLIT_MAP]; i++) {
        const CLight& light = env.mSlotPtrs[CLightEnv::SLOT_SUNLIT_MAP][i];
        const f32 brightness = (light.mColor.r + light.mColor.g + light.mColor.b) * light.mIntensity;
        if (light.isEnabled() && light.mType == CLight::TYPE_DIRECTIONAL && brightness > brightest) {
            brightest = brightness;
            const character_shadows::Vector toSun = character_shadows::normalize({light.mDir.x, light.mDir.y, light.mDir.z});
            view.toSun[0] = toSun.x;
            view.toSun[1] = toSun.y;
            view.toSun[2] = toSun.z;
            view.sunLight[0] = light.mColor.r * light.mIntensity * day;
            view.sunLight[1] = light.mColor.g * light.mIntensity * day;
            view.sunLight[2] = light.mColor.b * light.mIntensity * day;
        }
    }
}

bool draw() {
    const Look* look = findLook();
    if (look == nullptr) {
        return false;
    }
    monado::WaterView view = {};
    std::memcpy(view.toView, s_scene->getCameraMtxInv(-1)->m, sizeof(view.toView));
    const ml::CVec3 eye = s_scene->getCameraMtx(-1)->getTranslation();
    view.eye[0] = eye.x;
    view.eye[1] = eye.y;
    view.eye[2] = eye.z;
    const f64 time = std::fmod(s_time + ml::picture_pair::gShift * s_step, (f64)monado::WATER_PERIOD);
    view.time = (f32)(time < 0.0 ? time + monado::WATER_PERIOD : time);
    const ml::CCol4& light = s_scene->mLightMan->mLight->mEnv.mSlotColors[CLightEnv::SLOT_SUNLESS_MAP];
    view.light[0] = light.r;
    view.light[1] = light.g;
    view.light[2] = light.b;
    std::copy(std::begin(look->shallow), std::end(look->shallow), view.shallow);
    std::copy(std::begin(look->deep), std::end(look->deep), view.deep);
    view.murk = look->murk;
    view.skyTint = look->skyTint;
    view.glints = look->glints;
    view.swell = look->swell;
    view.pace = look->pace;
    view.dabs = look->dabs;
    view.surfRate = std::round(monado::WATER_PERIOD / look->surfTime) / monado::WATER_PERIOD; // exact, or it would drift
    view.surfReach = look->surfReach;
    view.rain = s_rain;
    std::copy(std::begin(look->skyColor), std::end(look->skyColor), view.skyColor);
    view.level = findLevel(eye);
    findSunLight(view);
    const f32 shift = ml::picture_pair::gShift * s_step;
    for (const Ripple& ripple : s_ripples) {
        const f32 age = ripple.age + shift;
        if (ripple.strength > 0.0f && age >= 0.0f && age < RIPPLE_LIFE) {
            f32(&out)[4] = view.ripples[view.rippleCount++];
            out[0] = ripple.x;
            out[1] = ripple.z;
            out[2] = age;
            out[3] = ripple.strength;
        }
    }
    // The closest ones, if there are too many
    std::vector<std::pair<f32, std::array<f32, 4>>> swimmers;
    forEachSwimmer(s_scene, [&](const ml::CVec3& feet, f32 swims) {
        const f32 x = feet.x - eye.x, z = feet.z - eye.z;
        swimmers.push_back({x * x + z * z, {feet.x, feet.z, swims, feet.y}});
    });
    view.swimmerCount = std::min<int>(swimmers.size(), monado::WATER_SWIMMERS);
    std::partial_sort(swimmers.begin(), swimmers.begin() + view.swimmerCount, swimmers.end());
    for (int i = 0; i < view.swimmerCount; i++) {
        std::copy(swimmers[i].second.begin(), swimmers[i].second.end(), view.swimmers[i]);
    }

    g3d::Fog fog = getScnG3dRoot(s_scene)->GetFog(0);
    if (fog.IsValid()) {
        GXFogType type;
        GXColor color;
        fog.GetFog(&type, &view.fogStart, &view.fogEnd, nullptr, nullptr, &color);
        view.fogType = type;
        view.fogColor[0] = color.r / 255.0f;
        view.fogColor[1] = color.g / 255.0f;
        view.fogColor[2] = color.b / 255.0f;
    }
    return ml::gpHostDrawWater(s_picture, view, s_points.data(), (u32)s_points.size());
}

bool contains(const std::vector<const g3d::ResMatData*>& materials, const g3d::ResMat& material) {
    return std::find(materials.begin(), materials.end(), material.ptr()) != materials.end();
}

// Several shapes can have the same material, which SlowPattern must change only once.
void addOnce(std::vector<const g3d::ResMatData*>& materials, const g3d::ResMat& material) {
    if (!contains(materials, material)) {
        materials.push_back(material.ptr());
    }
}

// For nw4r::g3d::gpDrawInPlaceOf. All surfaces are drawn at the first one of them.
bool drawInPlaceOf(const g3d::ResMat material, const g3d::ResShp) {
    const bool isSurface = contains(s_surfaces, material);
    if (s_isOriginal) {
        return !isSurface && !contains(s_gleams, material); // nothing else
    }
    if (!isSurface && !contains(s_gleams, material)) {
        return false;
    }
    if (s_isMirroring) {
        return true; // water does not mirror itself
    }
    if (isSurface && s_state == State::NotDrawn) {
        s_state = draw() ? State::Drawn : State::Failed;
        if (s_state == State::Drawn) {
            // Its surf is part of it. The game would draw its own after the map
            LOD::LODManager::sHiddenTexture = findLook()->surf;
        }
    }
    return s_state == State::Drawn;
}

// Draws the scenery as the water mirrors it, for the next draw().
void drawMirror() {
    if (!monado::config::getFullReflections() || ml::gpHostBeginMirror == nullptr) {
        return;
    }
    const ml::CMat34& camera = *s_scene->getCameraMtx(-1);
    const ml::CVec3 eye = camera.getTranslation();
    const f32 level = findLevel(eye);
    if (eye.y - level < 0.2f) {
        return;
    }
    // The camera turned over at the surface, and its picture from left to right
    const ml::CMat34& toView = *s_scene->getCameraMtxInv(-1);
    ml::CMat34 view = toView;
    for (int row = 0; row < 3; row++) {
        const f32 sign = row == 0 ? -1.0f : 1.0f;
        view.m[row][0] = sign * toView.m[row][0];
        view.m[row][1] = -sign * toView.m[row][1];
        view.m[row][2] = sign * toView.m[row][2];
        view.m[row][3] = sign * (toView.m[row][3] + 2.0f * level * toView.m[row][1]);
    }
    // The height over the surface is up.x * x + up.y * y + up.z * z + height in the view space
    const f32 up[3] = {view.m[0][1], view.m[1][1], view.m[2][1]};
    const f32 height = level - eye.y;
    const f32 slantX = 1.0f / s_picture.scaleX, slantY = 1.0f / s_picture.scaleY;
    const f32 highest = std::fabs(up[0]) * slantX + std::fabs(up[1]) * slantY - up[2]; // for each meter of distance
    if (highest <= 0.001f) {
        return; // all of it is below the surface
    }
    monado::WaterMirror mirror = {};
    std::memcpy(mirror.toMirror, view.m, sizeof(mirror.toMirror));
    mirror.heightScale = 0.99f / highest;
    mirror.projection[0][0] = s_picture.scaleX;
    mirror.projection[1][1] = s_picture.scaleY;
    // The depth of GX is 0 far away and -1 where it begins, which is the surface here
    for (int i = 0; i < 3; i++) {
        mirror.projection[2][i] = mirror.heightScale * up[i];
    }
    mirror.projection[2][2] += 1.0f;
    mirror.projection[2][3] = mirror.heightScale * height;
    mirror.projection[3][2] = -1.0f;
    if (!ml::gpHostBeginMirror(s_picture, mirror)) {
        return;
    }
    s_isMirroring = true;
    GXInvalidateVtxCache();
    g3d::G3dReset();
    constexpr f32 FAR = 20000.0f;
    LOD::LODManager::ShadowRange range = {0.0f, FAR, 0.0f, slantX, slantY};
    u32 matrix = 0;
    CScnItemList* list = s_scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(static_cast<CScnItemModel*>(*it));
        ml::CVec3 center = model->mBound.mCenter;
        PSMTXMultVec(view.mtx, center, center);
        if (isInScene(model) && range.contains(center, model->mBound.mRadius) &&
            drawFromView(model, view, matrix, true)) {
            matrix += getMatrixSpace(model);
        }
    }
    if (CTaskLOD::spInstance != nullptr && CTaskLOD::spInstance->mpActiveManager != nullptr) {
        g3d::G3dReset();
        math::MTX34 mirrorMtx, cameraMtx;
        PSMTXInverse(view.mtx, mirrorMtx);
        PSMTXCopy(camera.mtx, cameraMtx);
        range.minCaster = 0.5f;
        ml::setModelLighting(ml::LitDraws::SCENERY);
        CTaskLOD::spInstance->mpActiveManager->drawShadowCasters(mirrorMtx, cameraMtx, range);
        ml::setModelLighting(ml::LitDraws::OTHER);
    }
    s_isMirroring = false;
    ml::gpHostEndMirror();
    GXInvalidateVtxCache();
    g3d::G3dReset();
}

// Has the pattern of the game's own water at a slower time than the rest of the map, while it exists.
class SlowPattern {
public:
    explicit SlowPattern(f32 pace) {
        const g3d::DrawResMdlReplacement& copies = s_map->mScnMdl->GetDrawResMdlReplacement();
        slowDown(copies, pace);
        holdPicture(copies);
    }
    ~SlowPattern() {
        for (const Copy& copy : m_changed) {
            *copy.place = copy.oldPlace;
            *copy.bend = copy.oldBend;
        }
        for (const Texture& copy : m_changedTextures) {
            *copy.texture = copy.oldTexture;
            *copy.palette = copy.oldPalette;
        }
    }

private:
    void slowDown(const g3d::DrawResMdlReplacement& copies, f32 pace) {
        g3d::AnmObjTexSrtRes* animation = s_map->mAnmTexSrt;
        if (animation == nullptr || copies.texSrtDataArray == nullptr || copies.indMtxAndScaleDLArray == nullptr) {
            return;
        }
        const f32 now = animation->GetFrame();
        const f64 frame = s_patternFrame + ml::picture_pair::gShift * s_step * 30.0f * pace;
        const f64 frames = animation->GetResAnm().GetNumFrame();
        animation->SetFrame((f32)std::fmod(frame + frames, frames));
        for (const auto* materials : {&s_surfaces, &s_gleams}) {
            for (const g3d::ResMatData* material : *materials) {
                const u32 id = g3d::ResMat(const_cast<g3d::ResMatData*>(material)).GetID();
                if (animation->TestExistence(id)) {
                    g3d::ResTexSrtData& place = copies.texSrtDataArray[id];
                    g3d::ResIndMtxAndScaleDL& bend = copies.indMtxAndScaleDLArray[id];
                    m_changed.push_back({&place, place, &bend, bend});
                    g3d::TexSrtAnmResult buffer;
                    g3d::ApplyTexSrtAnmResult(g3d::ResTexSrt(&place), g3d::ResMatIndMtxAndScale(&bend),
                                              animation->GetResult(&buffer, id));
                }
            }
        }
        animation->SetFrame(now);
    }

    // The game also changes the pictures of the pattern all the time, which makes it flicker.
    void holdPicture(const g3d::DrawResMdlReplacement& copies) {
        g3d::AnmObjTexPatRes* animation = s_map->mAnmTexPat;
        if (animation == nullptr || copies.texObjDataArray == nullptr || copies.tlutObjDataArray == nullptr) {
            return;
        }
        const f32 now = animation->GetFrame();
        animation->SetFrame(0.0f);
        for (const auto* materials : {&s_surfaces, &s_gleams}) {
            for (const g3d::ResMatData* material : *materials) {
                const u32 id = g3d::ResMat(const_cast<g3d::ResMatData*>(material)).GetID();
                if (animation->TestExistence(id)) {
                    g3d::ResTexObjData& texture = copies.texObjDataArray[id];
                    g3d::ResTlutObjData& palette = copies.tlutObjDataArray[id];
                    m_changedTextures.push_back({&texture, texture, &palette, palette});
                    g3d::TexPatAnmResult buffer;
                    g3d::ApplyTexPatAnmResult(g3d::ResTexObj(&texture), g3d::ResTlutObj(&palette),
                                              animation->GetResult(&buffer, id));
                }
            }
        }
        animation->SetFrame(now);
    }

    struct Texture {
        g3d::ResTexObjData* texture;
        g3d::ResTexObjData oldTexture;
        g3d::ResTlutObjData* palette;
        g3d::ResTlutObjData oldPalette;
    };
    std::vector<Texture> m_changedTextures;

    struct Copy { // of a material, in the model
        g3d::ResTexSrtData* place;
        g3d::ResTexSrtData oldPlace;
        g3d::ResIndMtxAndScaleDL* bend;
        g3d::ResIndMtxAndScaleDL oldBend;
    };
    std::vector<Copy> m_changed;
};

// Draws the water of the game itself, for the next draw().
void drawOriginal() {
    if (findLook() == nullptr || ml::gpHostBeginOriginalWater == nullptr || !ml::gpHostBeginOriginalWater(s_picture)) {
        return;
    }
    s_isOriginal = true;
    GXInvalidateVtxCache();
    g3d::G3dReset();
    {
        const SlowPattern slow(findLook()->patternPace);
        drawFromView(s_map, *s_scene->getCameraMtxInv(-1), 0, true);
    }
    s_isOriginal = false;
    ml::gpHostEndOriginalWater();
    GXInvalidateVtxCache();
    g3d::G3dReset();
}

} // namespace

void setMap(CScnItemModelNw4r* map) {
    s_map = map;
    s_surfaces.clear();
    s_gleams.clear();
    s_points.clear();
    s_areas.clear();
    std::fill(std::begin(s_ripples), std::end(s_ripples), Ripple{});
    s_rains = false; // until setRain says so
    s_rain = 0.0f;
    if (map == nullptr) {
        return;
    }
    const g3d::ResMdl model = map->getResMdl();
    if (!model.IsValid()) {
        return;
    }
    map_mesh::forEachDraw(model, "DrawXlu", [&](u32 materialId, u32 shapeId) {
        const g3d::ResMat material = model.GetResMat((int)materialId);
        const u32 layers = countWaveLayers(material);
        if (layers >= SURFACE_LAYERS && addSurface(model, model.GetResShp((int)shapeId))) {
            addOnce(s_surfaces, material);
        } else if (layers == GLEAM_LAYERS) {
            addOnce(s_gleams, material);
        }
    });
    addShores();
}

void setRain(bool rains, bool now) {
    s_rains = rains;
    if (now) {
        s_rain = rains ? 1.0f : 0.0f;
    }
}

void update() {
    if (s_map != nullptr) {
        s_step = s_map->getAnimSpeed() * s_map->mParent->getFrameDelta() / 30.0f;
        s_rain = std::clamp(s_rain + (s_rains ? s_step : -s_step) / RAIN_TIME, 0.0f, 1.0f);
        s_time = std::fmod(s_time + s_step, (f64)monado::WATER_PERIOD);
        const Look* look = findLook();
        if (look != nullptr && s_map->mAnmTexSrt != nullptr) {
            s_patternFrame = std::fmod(s_patternFrame + s_step * 30.0f * look->patternPace,
                                       (f64)s_map->mAnmTexSrt->GetResAnm().GetNumFrame());
        }
        if (s_surfaces.empty()) {
            return;
        }
        for (Ripple& ripple : s_ripples) {
            ripple.age += s_step;
        }
        s_sinceRipple += s_step;
        if (s_sinceRipple >= RIPPLE_TIME && monado::config::getBetterWater(monado::maps::s_current)) {
            s_sinceRipple = 0.0f;
            u32 count = 0;
            forEachSwimmer(s_map->mParent, [&](const ml::CVec3& feet, f32 swims) {
                if (swims > 0.5f && count++ < 4) { // more would push out each other's
                    s_ripples[s_nextRipple++ % monado::WATER_RIPPLES] = {feet.x, feet.z, 0.0f, 1.0f};
                }
            });
        }
    }
}

Replacement::Replacement(CScn* scene, const ml::DepthView& picture) {
    if (!s_surfaces.empty() && isInScene(s_map) && scene->mHasDepthEffects && ml::gpHostDrawWater != nullptr &&
        monado::config::getBetterWater(monado::maps::s_current)) {
        s_scene = scene;
        s_picture = picture;
        s_state = State::NotDrawn;
        g3d::gpDrawInPlaceOf = drawInPlaceOf;
        drawMirror();
        drawOriginal();
    }
}

Replacement::~Replacement() {
    g3d::gpDrawInPlaceOf = nullptr;
    LOD::LODManager::sHiddenTexture = nullptr;
    if (ml::gpHostForgetWaterPictures != nullptr) {
        ml::gpHostForgetWaterPictures();
    }
}

} // namespace better_water
