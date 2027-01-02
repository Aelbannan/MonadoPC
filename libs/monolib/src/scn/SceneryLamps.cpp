// PC version. See SceneryLamps.hpp.

#include <types.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>
#include "SceneryLamps.hpp"
#include "SceneryShadows.hpp"
#include "CharacterShadows.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnLightMan.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "IScnEnvCtl.hpp"
#include "monado/config.hpp"
#include "monado/timings.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScnVirtualLight.hpp"
#include "monolib/scn/SceneryLampHost.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/work/PicturePair.hpp"
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

namespace scenery_lamps {

namespace {

// In the units of the game, about a meter each
constexpr f32 STREET_RADIUS = 30.0f; // of lamps on posts, and others that light a whole place
constexpr f32 DARK_REACH = 1.6f; // around a lamp, in multiples of its radius
constexpr f32 MOST_DARK_REACH = 70.0f;
constexpr f32 REACH = 1.5f;     // of the lamps, in multiples of what they have for characters
constexpr f32 FACE_NEAR = 0.7f; // what is closer to the flame belongs to the lamp, and would darken all around it
constexpr f32 FACE_FAR = 40.0f;
constexpr f32 FACE_SCALE = 0.96f; // a bit more than 90 degrees, for the soft edges of the shadows
constexpr f32 FOCUS = 5.0f;       // from the camera to what it looks at, if it does not say
constexpr f32 MAX_FOCUS = 15.0f;
constexpr f32 FADE = 1.0f / 30.0f; // of the shadows, for each frame
constexpr u32 REST = 4;            // complete lamps get a new map of their scenery once in so many frames
// The lamps with shadows. One slot is left, so that a shadow can appear while another one vanishes.
constexpr u32 MAX_SHADOW_LAMPS = monado::LAMP_SHADOW_SLOTS - 1;
constexpr f32 CHARACTER_REACH = 14.0f; // from a lamp to the characters with shadows
constexpr u32 MAX_CHARACTERS = 6;
constexpr u32 MAX_CHARACTER_FACES = 6; // in each frame, for all lamps together
constexpr u32 MAX_STRONGEST_FACES = 4; // of them for the strongest lamp, which gets them in every frame
constexpr u32 ALL_FACES = (1 << monado::LAMP_FACES) - 1;

// The shadow maps of a lamp
struct ShadowSlot {
    const void* row = nullptr;
    ml::CVec3 place;
    f32 radius = 0.0f;
    monado::Lamp lamp = {};
    ml::CVec3 direction; // of a spot, in the world
    u32 faces = 0; // a bit for each that is drawn
    u32 nextFace = 0;
    u32 characterFaces = 0; // the same for those of the characters
    u32 characterAges[monado::LAMP_FACES] = {}; // frames since they were drawn
    f32 light = 0.0f; // where the party is
    f32 fade = 0.0f;  // 0 to 1

    f32 getShadow() const { return fade * fade * (3.0f - 2.0f * fade); }
};

CScnItemModelNw4r* s_map = nullptr;
// Those of each half of a split screen, or only the first ones
struct ShadowSlots {
    ShadowSlot slots[monado::LAMP_SHADOW_SLOTS];
    u32 turn = 0;
};
ShadowSlots s_halves[CSplitScreen::COUNT];
static_assert(std::size(s_halves) * monado::LAMP_SHADOW_SLOTS == monado::LAMP_SHADOW_SLOTS_IN_ALL);
bool s_hasPicture = false;
std::vector<monado::Lamp> s_lamps; // of this frame, in the view space

ShadowSlot (&getSlots())[monado::LAMP_SHADOW_SLOTS] { return s_halves[CSplitScreen::getViewer()].slots; }

// The number of one of those among all of them
u32 getSlotNumber(u32 index) { return CSplitScreen::getViewer() * monado::LAMP_SHADOW_SLOTS + index; }

// Like getLight in the shader, for a surface that faces the lamp. `way` goes from the lamp to it, in the same space as
// `direction`.
f32 getLight(const monado::Lamp& lamp, const ml::CVec3& way, const ml::CVec3& direction) {
    const f32 distance = std::sqrt(way.lenSq());
    const f32 share = distance / lamp.radius;
    if (share >= 1.0f) {
        return 0.0f;
    }
    const f32 window = 1.0f - share * share * share * share;
    const f32 falloff = lamp.distance[0] + distance * (lamp.distance[1] + distance * lamp.distance[2]);
    const f32 along = way.x * direction.x + way.y * direction.y + way.z * direction.z;
    const f32 cosine = std::max(along / std::max(distance, 0.001f), 0.0f);
    const f32 cone = std::max(lamp.angle[0] + cosine * (lamp.angle[1] + cosine * lamp.angle[2]), 0.0f);
    const f32 close = std::max(1.0f - distance / monado::CLOSE_RADIUS, 0.0f);
    return character_shadows::getBrightness(lamp.color[0], lamp.color[1], lamp.color[2]) *
           (1.0f + lamp.closeLight * close * close) * window * window * cone /
           std::max(falloff, 0.001f);
}

// What the camera looks at, in its own space: in the game that is the party. The same lamps are the strongest there when
// the camera turns around it.
ml::CVec3 getFocus(CScn* scene, const ml::CMat34& toView) {
    ml::CVec3 focus(0.0f, 0.0f, -FOCUS);
    if (const CScnItemCamera* camera = scene->findCamera(-1)) {
        ml::CVec3 target;
        PSMTXMultVec(toView.mtx, camera->mTarget, target);
        // Cutscenes move the camera without its target, which is somewhere to the side then
        const f32 aside = target.x * target.x + target.y * target.y;
        if (target.z < -1.0f && aside < 0.01f * target.z * target.z) {
            focus.z = std::max(target.z, -MAX_FOCUS);
        }
    }
    return focus;
}

// Gives slots to the strongest lamps, and those the shadows of their slots. A lamp that is not one any more loses its
// shadows slowly before another one gets the slot.
void updateSlots(std::vector<monado::Lamp>& lamps, const ml::CMat34& toWorld, const ml::CVec3& focus) {
    auto& slots = getSlots();
    static std::vector<monado::Lamp*> strongest;
    strongest.clear();
    for (monado::Lamp& lamp : lamps) {
        const bool hasSlot = std::any_of(std::begin(slots), std::end(slots),
                                         [&](const ShadowSlot& slot) { return slot.row == lamp.row; });
        // Not back and forth between two that are as strong
        const ml::CVec3 way(focus.x - lamp.position[0], focus.y - lamp.position[1], focus.z - lamp.position[2]);
        const f32 light = getLight(lamp, way, ml::CVec3(lamp.direction[0], lamp.direction[1], lamp.direction[2])) *
                          (hasSlot ? 1.4f : 1.0f);
        if (lamp.isFixed && light > 0.0f) {
            lamp.shadow = light; // for the order
            strongest.push_back(&lamp);
        }
    }
    std::sort(strongest.begin(), strongest.end(),
              [](const monado::Lamp* a, const monado::Lamp* b) { return a->shadow > b->shadow; });
    if (strongest.size() > MAX_SHADOW_LAMPS) {
        strongest.resize(MAX_SHADOW_LAMPS);
    }
    // As fast at 60 pictures a second
    const f32 step = ml::picture_pair::isSecond() ? 0.0f : FADE;
    // Faster while there is a lamp that waits for a slot
    const auto isIn = [](const std::vector<monado::Lamp*>& list, const ShadowSlot& slot) {
        return std::any_of(list.begin(), list.end(), [&](const monado::Lamp* lamp) { return lamp->row == slot.row; });
    };
    const auto count = [&](auto condition) {
        return std::count_if(std::begin(slots), std::end(slots), condition);
    };
    const auto newLamps = (std::ptrdiff_t)strongest.size() - count([&](const ShadowSlot& slot) { return isIn(strongest, slot); });
    const bool isWaiting = newLamps > count([](const ShadowSlot& slot) { return slot.row == nullptr; });
    const f32 endStep = isWaiting ? 3.0f * step : step;
    for (ShadowSlot& slot : slots) {
        // No light any more, so its shadows need not fade
        const bool isGone = std::none_of(lamps.begin(), lamps.end(),
                                         [&](const monado::Lamp& lamp) { return lamp.row == slot.row; });
        if (slot.row != nullptr && isGone) {
            slot = ShadowSlot();
            continue;
        }
        const auto wanted = std::find_if(strongest.begin(), strongest.end(),
                                         [&](const monado::Lamp* lamp) { return lamp->row == slot.row; });
        if (wanted != strongest.end()) {
            slot.light = (*wanted)->shadow;
            strongest.erase(wanted);
            slot.fade = slot.faces == ALL_FACES ? std::min(slot.fade + step, 1.0f) : 0.0f;
        } else {
            slot.light = 0.0f;
            slot.fade = std::max(slot.fade - endStep, 0.0f);
            if (slot.fade == 0.0f) {
                slot = ShadowSlot();
            }
        }
    }
    for (ShadowSlot& slot : slots) {
        if (slot.row == nullptr && !strongest.empty()) {
            const monado::Lamp& lamp = *strongest.front();
            slot.row = lamp.row;
            slot.place = ml::CVec3(lamp.place[0], lamp.place[1], lamp.place[2]);
            slot.radius = lamp.radius;
            slot.light = lamp.shadow;
            strongest.erase(strongest.begin());
        }
    }
    for (monado::Lamp& lamp : lamps) {
        lamp.shadow = 0.0f;
        lamp.characterFaces = 0;
        for (u32 i = 0; i < monado::LAMP_SHADOW_SLOTS; i++) {
            if (slots[i].row == lamp.row) {
                lamp.shadow = slots[i].getShadow();
                lamp.slot = getSlotNumber(i);
                slots[i].lamp = lamp;
                slots[i].direction =
                    toWorld.rotate(ml::CVec3(lamp.direction[0], lamp.direction[1], lamp.direction[2]));
                lamp.characterFaces = slots[i].characterFaces;
            }
        }
    }
}

// The view from `place` along an axis of the world, or against it. Not mirrored, so the two have x and y the other way
// around. The shader has the same.
ml::CMat34 makeLampFace(const ml::CVec3& place, u32 face) {
    const u32 axis = face / 2;
    const bool isAlong = face % 2 == 0;
    f32 rows[3][4] = {};
    rows[0][(axis + (isAlong ? 2 : 1)) % 3] = 1.0f;
    rows[1][(axis + (isAlong ? 1 : 2)) % 3] = 1.0f;
    rows[2][axis] = isAlong ? -1.0f : 1.0f;
    for (auto& row : rows) {
        row[3] = -(row[0] * place.x + row[1] * place.y + row[2] * place.z);
    }
    return ml::CMat34(rows[0][0], rows[0][1], rows[0][2], rows[0][3], rows[1][0], rows[1][1], rows[1][2], rows[1][3],
                      rows[2][0], rows[2][1], rows[2][2], rows[2][3]);
}

void getProjection(f32 (&projection)[4][4]) {
    for (auto& row : projection) {
        for (f32& v : row) {
            v = 0.0f;
        }
    }
    projection[0][0] = projection[1][1] = FACE_SCALE;
    projection[2][2] = -FACE_NEAR / (FACE_FAR - FACE_NEAR);
    projection[2][3] = -FACE_FAR * FACE_NEAR / (FACE_FAR - FACE_NEAR);
    projection[3][2] = -1.0f;
}

void setProjection(f32 (&projection)[4][4]) {
    getProjection(projection);
    GXSetProjection(projection, GX_PERSPECTIVE);
}

struct Character {
    CScnItemModel* model;
    f32 distance;                          // from the lamp
    std::vector<CScnItemModelNw4r*> parts; // with what it carries
};

void addParts(Character& character, CScnItemModel* model) {
    CScnItemModelNw4r* part = static_cast<CScnItemModelNw4r*>(model);
    const bool isNew = std::find(character.parts.begin(), character.parts.end(), part) == character.parts.end();
    if (isInScene(model) && isNew) {
        character.parts.push_back(part);
        forEachCarried(model, [&](CScnItemModel* carried) { addParts(character, carried); });
    }
}

// The strongest to the lamp come first.
std::vector<Character> findCharacters(CScn* scene, const ShadowSlot& slot) {
    std::vector<Character> characters;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        if (model->mPolyShadow == nullptr || isCarried(model) || !isInScene(model) || model->getTransparency() > 0.5f) {
            continue;
        }
        ml::CVec3 way;
        way.sub(model->mBound.mCenter, slot.place);
        const f32 distance = std::sqrt(way.lenSq());
        if (model != slot.lamp.object && distance < std::min(slot.radius, CHARACTER_REACH)) {
            characters.push_back({model, distance, {}});
        }
    }
    std::sort(characters.begin(), characters.end(),
              [](const Character& a, const Character& b) { return a.distance < b.distance; });
    if (characters.size() > MAX_CHARACTERS) {
        characters.resize(MAX_CHARACTERS);
    }
    for (Character& character : characters) {
        addParts(character, character.model);
    }
    return characters;
}

bool isInFace(const ml::CVec3& place, f32 radius, const ml::CMat34& view) {
    ml::CVec3 center = place;
    PSMTXMultVec(view.mtx, center, center);
    const f32 width = -center.z / FACE_SCALE + 1.5f * radius; // the sides are slanted
    return radius - center.z > FACE_NEAR && ml::math::abs(center.x) < width && ml::math::abs(center.y) < width;
}

// Whether any of it may be in that view, with what it carries.
bool isInFace(const Character& character, const ml::CMat34& view) {
    return std::any_of(character.parts.begin(), character.parts.end(), [&](const CScnItemModelNw4r* part) {
        return isInFace(part->mBound.mCenter, 1.2f * part->mBound.mRadius, view);
    });
}

// What glows among the objects of a map, but gives no light in the game.
struct GlowType {
    int map;  // its id
    u16 type; // index of the LODTypeDesc
    f32 color[3];
    f32 radius;
    f32 falloff;  // with the square of the distance
    bool isSmall; // too many for shadows
    f32 height = 0.0f; // of the light above the place of the object
    s16 start = 0, end = 0; // when there is light, in minutes. The same for all day
};
constexpr GlowType GLOW_TYPES[] = {
    {501, 37, {0.50f, 1.30f, 1.90f}, 40.0f, 0.004f, true, 17.0f, 1075, 359},   // the glowing trees, too high for shadows
    {501, 41, {0.64f, 1.70f, 2.50f}, 150.0f, 0.0003f, true, 85.0f, 1075, 359}, // the giant one
    {501, 62, {1.40f, 0.90f, 0.40f}, 14.0f, 0.08f, false, 3.0f},               // the lamps of the machines
    {601, 86, {1.90f, 1.55f, 0.30f}, 20.0f, 0.05f, false},       // the round lanterns with yellow flowers
    {601, 88, {0.20f, 0.55f, 0.09f}, 6.0f, 0.40f, true, 1.2f},   // on the ropes of the bridges
    {601, 90, {0.20f, 0.55f, 0.09f}, 6.0f, 0.40f, true, 0.4f},   // the same on the low ones
    {1101, 27, {0.45f, 0.75f, 1.60f}, 28.0f, 0.015f, false, 13.0f, 1130, 330}, // the blue crystals on tall posts
    {1101, 67, {1.40f, 0.90f, 0.50f}, 7.0f, 0.40f, true, 2.2f, 1130, 330},     // the small lamps along the way to the Imperial Villa
    {1101, 96, {0.25f, 0.95f, 1.15f}, 14.0f, 0.08f, true, 1.0f, 1130, 330},    // the blue signs in the air
    // The blue tubes in Agniratha: 8 short ones, and 28 others. Those of the Factory Transporter have lamps of the game
    {1901, 86, {0.10f, 0.25f, 0.29f}, 11.0f, 0.10f, true, -0.7f},
    {1901, 147, {0.12f, 0.32f, 0.36f}, 16.0f, 0.04f, false, 0.6f},
    // The blue flames on posts in Prison Island: three kinds, which flicker at different times. The same in both of its maps
    {1201, 137, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1201, 140, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1201, 143, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1202, 129, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1202, 132, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1202, 135, {0.25f, 0.55f, 1.60f}, 11.0f, 0.12f, true},
    {1301, 17, {0.80f, 0.62f, 0.22f}, 10.0f, 0.15f, true, 3.0f, 1080, 359}, // the crystals that glow at night
    // The green bars in the walls of Sword Valley, 100 meters high
    {1401, 25, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 26, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 27, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 28, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 29, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 30, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 31, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    {1401, 45, {0.05f, 0.45f, 0.12f}, 60.0f, 0.002f, true},
    // The orange screens in the air around machines
    {1401, 130, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1401, 131, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1501, 13, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1501, 29, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1501, 45, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1701, 42, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1701, 43, {1.10f, 0.58f, 0.12f}, 9.0f, 0.18f, true, 1.6f},
    {1501, 27, {0.10f, 0.95f, 0.45f}, 22.0f, 0.02f, true, -22.0f}, // the pillars of ether, next to the floor
    {1501, 32, {0.10f, 0.95f, 0.45f}, 30.0f, 0.01f, true, -30.0f},
    {1701, 34, {1.20f, 1.10f, 0.85f}, 16.0f, 0.06f, true},
    {1701, 64, {0.90f, 0.90f, 0.90f}, 70.0f, 0.0015f, true, -42.0f}, // the panels high in the walls
    {1701, 68, {0.90f, 0.25f, 0.25f}, 8.0f, 0.25f, true},           // the red signs of the long bridge
    {2101, 13, {0.08f, 0.26f, 0.13f}, 34.0f, 0.008f, true},         // the large green crystals in the air
    {701, 168, {0.20f, 0.94f, 0.35f}, 9.0f, 0.30f, true},   // on the ropes of the lower bridges
    {701, 170, {0.56f, 0.30f, 1.19f}, 9.0f, 0.30f, true},   // at the hanging bridges
    {701, 172, {0.17f, 0.50f, 1.00f}, 9.0f, 0.30f, true},   // on the ropes of the railings
    {701, 176, {1.90f, 1.55f, 0.30f}, 20.0f, 0.05f, false}, // the round lanterns on long ropes
};

constexpr f32 WINDOW_COLOR[] = {1.7f, 0.96f, 0.3f}; // of a square meter
constexpr f32 WINDOW_RADIUS = 9.0f;
constexpr f32 WINDOW_FALLOFF = 0.19f;
// Of the panels in Central Factory
constexpr f32 ORANGE_COLOR[] = {4.5f, 2.5f, 1.0f}; // much more than a square meter
constexpr f32 WHITE_COLOR[] = {1.4f, 1.4f, 1.35f};
constexpr f32 PALE_COLOR[] = {1.4f, 1.3f, 0.9f};
constexpr f32 RED_COLOR[] = {2.0f, 0.6f, 0.6f};
constexpr f32 BLUE_COLOR[] = {0.5f, 1.5f, 1.6f};

// What gives light to the front only: the lit windows of houses, together where one side has several, and panels in walls.
struct PanelType {
    int map;  // its id
    u16 type; // index of the LODTypeDesc of the house or wall
    f32 place[3];   // in front of the wall, in the space of the object
    s8 x, z;        // away from the wall
    f32 area;
    s16 start, end; // when there is light, in minutes. The same for all day
    s8 y = 0;       // with x and z, of any length
    const f32* color = WINDOW_COLOR; // of a square meter
    f32 radius = WINDOW_RADIUS;
};
constexpr PanelType PANEL_TYPES[] = {
    {1001, 33, {0.0f, 7.2f, -44.0f}, 0, 1, 1.0f, 0, 0, 0, RED_COLOR, 12.0f}, // over the way to the teleporters
    {1601, 25, {0.0f, 6.2f, 0.0f}, 1, 0, 1.0f, 1080, 359, 0, BLUE_COLOR, 16.0f}, // the round lamps of the houses
    // Each window is an object of its own
    {101, 23, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 30},
    {101, 26, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 30},
    {101, 29, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 30},
    {101, 32, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 30},
    {101, 66, {0.8f, 1.1f, 0.7f}, 0, 1, 0.6f, 1110, 90},
    // The same in Colony 6
    {401, 34, {0.0f, 1.7f, 0.6f}, 0, 1, 0.6f, 1110, 0}, // in doors
    {401, 36, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 30},
    {401, 39, {0.0f, 0.0f, 0.6f}, 0, 1, 0.6f, 1110, 0},
    {401, 80, {0.8f, 0.0f, 0.0f}, 1, 0, 0.8f, 1095, 330},
    // One house with windows on all sides, which is turned a little
    {401, 106, {7.3f, 0.9f, 7.7f}, 5, -1, 0.8f, 1110, 60},
    {401, 106, {5.1f, 1.7f, 11.2f}, 1, 5, 0.6f, 1110, 60},
    {401, 106, {1.4f, 1.5f, 7.5f}, -5, 1, 1.0f, 1110, 60},
    {401, 106, {3.7f, 1.7f, 4.4f}, -1, -5, 1.0f, 1110, 60},
    {701, 6, {0.0f, 1.5f, 1.7f}, 0, 1, 0.6f, 330, 90},
    {701, 6, {-1.8f, 0.6f, 0.1f}, -1, 0, 0.5f, 330, 90},
    {701, 6, {1.8f, 1.2f, -0.1f}, 1, 0, 1.0f, 330, 90},
    {701, 6, {0.0f, 1.1f, -1.7f}, 0, -1, 1.2f, 330, 90},
    {701, 9, {0.0f, 1.5f, 1.7f}, 0, 1, 0.6f, 1110, 30},
    {701, 9, {-1.8f, 0.6f, 0.1f}, -1, 0, 0.5f, 1110, 30},
    {701, 9, {1.8f, 0.6f, 0.7f}, 1, 0, 0.5f, 1110, 30},
    {701, 10, {0.0f, 2.0f, 1.3f}, 0, 1, 1.0f, 330, 90},
    {701, 10, {0.0f, 2.0f, -1.4f}, 0, -1, 1.0f, 330, 90},
    {701, 10, {-1.5f, 1.7f, 0.0f}, -1, 0, 0.5f, 330, 90},
    {701, 10, {1.5f, 1.7f, 0.0f}, 1, 0, 0.5f, 330, 90},
    {701, 13, {0.0f, 2.0f, 1.3f}, 0, 1, 1.0f, 1110, 30},
    {701, 13, {-1.5f, 1.7f, 0.0f}, -1, 0, 0.5f, 1110, 30},
    {701, 13, {1.5f, 1.7f, 0.0f}, 1, 0, 0.5f, 1110, 30},
    {701, 14, {0.0f, 1.5f, 3.7f}, 0, 1, 0.6f, 360, 30},
    {701, 14, {-1.8f, 0.6f, 1.4f}, -1, 0, 0.5f, 360, 30},
    {701, 14, {1.8f, 0.6f, 2.5f}, 1, 0, 0.5f, 360, 30},
    {701, 14, {0.0f, -0.6f, 3.4f}, 0, 1, 0.6f, 420, 1380},
    {701, 17, {1.6f, 1.5f, 4.1f}, 0, 1, 0.6f, 375, 60},
    {701, 17, {3.4f, 0.6f, 2.8f}, 1, 0, 0.5f, 375, 60},
    {701, 17, {-1.6f, 1.5f, 4.1f}, 0, 1, 0.6f, 375, 60},
    {701, 17, {-3.4f, 0.6f, 1.8f}, -1, 0, 0.5f, 375, 60},
    {701, 17, {-0.8f, -1.1f, 3.8f}, 0, 1, 1.1f, 435, 1410},
    {701, 17, {2.7f, -0.7f, 2.9f}, 0, 1, 0.4f, 435, 1410},
    {701, 20, {1.5f, 3.2f, 2.0f}, 1, 0, 0.5f, 345, 75},
    {701, 20, {0.0f, 2.8f, 4.1f}, 0, 1, 1.8f, 345, 75},
    {701, 20, {-1.6f, 0.8f, 4.0f}, 0, 1, 0.2f, 345, 75},
    {701, 20, {-3.4f, 0.6f, 1.8f}, -1, 0, 0.5f, 345, 75},
    {701, 20, {1.6f, 0.8f, 4.0f}, 0, 1, 0.2f, 345, 75},
    {701, 20, {3.4f, 0.6f, 2.8f}, 1, 0, 0.5f, 345, 75},
    {701, 20, {-2.0f, -0.7f, 4.3f}, 0, 1, 0.7f, 390, 15},
    {701, 20, {1.9f, -1.1f, 3.5f}, 0, 1, 1.1f, 390, 15},
    {701, 23, {0.0f, -0.5f, -0.9f}, 0, -1, 0.4f, 405, 1365},
    {701, 23, {0.0f, -0.5f, 0.9f}, 0, 1, 0.4f, 405, 1365},
    {701, 76, {-0.3f, 0.7f, 1.3f}, 0, 1, 0.4f, 0, 0},
    {701, 76, {2.6f, 1.9f, -0.3f}, 1, 0, 0.1f, 0, 0},
    {701, 76, {-2.6f, 1.9f, 0.0f}, -1, 0, 0.1f, 0, 0},
    {701, 76, {2.6f, -1.0f, -0.2f}, 1, 0, 0.7f, 0, 0},
    {701, 80, {-0.5f, 1.7f, -1.9f}, 0, -1, 0.9f, 0, 0},
    {701, 80, {0.2f, 2.1f, 2.0f}, 0, 1, 1.3f, 0, 0},
    {701, 80, {1.7f, -0.9f, 2.5f}, 0, 1, 0.8f, 0, 0},
    {701, 80, {1.7f, -0.9f, -2.8f}, 0, -1, 0.8f, 0, 0},
    {701, 80, {4.2f, 1.4f, -0.2f}, 1, 0, 1.0f, 0, 0},
    {701, 80, {-4.4f, 1.1f, -0.2f}, -1, 0, 0.7f, 0, 0},
    // The orange ones: at the floor, and the two halves of a tall one above it
    {2001, 132, {0.4f, -21.4f, -3.1f}, 9, 0, 1.0f, 0, 0, 3, ORANGE_COLOR, 14.0f},
    {2001, 132, {-1.0f, 20.0f, -3.1f}, 1, 0, 1.0f, 0, 0, 0, ORANGE_COLOR, 20.0f},
    {2001, 132, {-1.0f, 7.0f, -3.1f}, 1, 0, 1.0f, 0, 0, 0, ORANGE_COLOR, 20.0f},
    // At the top of the pillars
    {2001, 8, {2.8f, 1.75f, 1.5f}, 0, 1, 1.0f, 0, 0, 0, WHITE_COLOR},
    {2001, 8, {2.8f, 1.75f, -1.5f}, 0, -1, 1.0f, 0, 0, 0, WHITE_COLOR},
    // On the inside of the barriers
    {2001, 235, {0.8f, 0.3f, -8.0f}, 9, 0, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 237, {-4.1f, 0.3f, 0.0f}, 9, 1, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 237, {4.1f, 0.3f, 0.0f}, -9, 1, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 238, {0.0f, 0.3f, 3.5f}, 1, -9, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 238, {0.0f, 0.3f, -3.6f}, 1, 9, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 239, {0.0f, 0.3f, -9.1f}, -1, 9, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 239, {0.0f, 0.3f, 9.1f}, -1, -9, 0.9f, 0, 0, 4, PALE_COLOR},
    {2001, 143, {0.0f, 0.2f, -0.3f}, 0, -9, 1.0f, 0, 0, 3, PALE_COLOR},
    // High in the red rooms
    {2001, 22, {0.0f, 10.6f, -28.4f}, 0, 1, 0.6f, 0, 0, 0, RED_COLOR, 14.0f},
    {2001, 22, {-8.7f, 10.6f, -21.3f}, 1, 0, 0.6f, 0, 0, 0, RED_COLOR, 14.0f},
    {2001, 22, {-8.7f, 10.6f, -7.5f}, 1, 0, 0.6f, 0, 0, 0, RED_COLOR, 14.0f},
    {2001, 22, {8.7f, 10.6f, -7.5f}, -1, 0, 0.6f, 0, 0, 0, RED_COLOR, 14.0f},
    {2001, 22, {8.7f, 10.6f, -21.3f}, -1, 0, 0.6f, 0, 0, 0, RED_COLOR, 14.0f},
};

// Those near the last picture, for the characters
struct GlowLight {
    monado::Lamp lamp;
    ml::CVec3 direction; // in the world
};
std::vector<GlowLight> s_glowLights;
// Where it gets darker, see monado::Lamp::reach. Of the last picture, with both halves of a split screen
struct DarkPlace {
    const void* row; // that of the lamp
    ml::CVec3 place;
    f32 reach, presence;
};
std::vector<DarkPlace> s_darkPlaces;

// Lit lamps and glows near the last picture, for soft omnidirectional ambient bounce on characters.
struct BounceLight {
    const void* row;
    ml::CVec3 place;
    ml::CVec3 direction; // in the world
    f32 color[3];
    f32 radius;
    f32 distance[3];
    f32 angle[3];
    f32 presence;
};
std::vector<BounceLight> s_bounceLights;

// The halves see many of the same lamps.
void addDarkPlace(const monado::Lamp& lamp, std::size_t othersEnd) {
    const ml::CVec3 place(lamp.place[0], lamp.place[1], lamp.place[2]);
    for (std::size_t i = 0; i < othersEnd; i++) {
        DarkPlace& other = s_darkPlaces[i];
        if (other.row == lamp.row && other.place.x == place.x && other.place.y == place.y && other.place.z == place.z) {
            other.presence = std::max(other.presence, lamp.presence);
            return;
        }
    }
    s_darkPlaces.push_back({lamp.row, place, lamp.reach, lamp.presence});
}

void addBounceLight(const monado::Lamp& lamp, const ml::CVec3& direction, std::size_t othersEnd) {
    const f32 peak = std::max({lamp.color[0], lamp.color[1], lamp.color[2]});
    if (peak <= 0.005f || lamp.presence <= 0.0f) {
        return;
    }
    const ml::CVec3 place(lamp.place[0], lamp.place[1], lamp.place[2]);
    for (std::size_t i = 0; i < othersEnd; i++) {
        BounceLight& other = s_bounceLights[i];
        if (other.row == lamp.row && other.place.x == place.x && other.place.y == place.y && other.place.z == place.z) {
            other.presence = std::max(other.presence, lamp.presence);
            return;
        }
    }
    s_bounceLights.push_back({
        lamp.row,
        place,
        direction,
        {lamp.color[0], lamp.color[1], lamp.color[2]},
        lamp.radius,
        {lamp.distance[0], lamp.distance[1], lamp.distance[2]},
        {lamp.angle[0], lamp.angle[1], lamp.angle[2]},
        lamp.presence,
    });
}
std::vector<Glow> s_glows;
constexpr f32 GLOW_ON_CHARACTERS = 0.4f;        // of their light in daytime/default: only a tint, or faces look painted
constexpr f32 GLOW_ON_CHARACTERS_NIGHT = 0.55f; // stronger warm/colored catchlight at night on outdoor maps
constexpr f32 MOST_ON_CHARACTERS = 2.0f;        // of the color before that: large panels have more for the scenery
// Pre-2*tint cap on omnidirectional ambient bounce added to mAmbient (adds up to ~0.20 on neutral 0.5 ground).
constexpr f32 BOUNCE_STRENGTH = 0.20f;

constexpr f32 SUN_SHARE = 0.5f; // of what a surface gets that faces it
constexpr f32 GLOW_DISTANCE = 90.0f; // from the camera to what it lights

struct MapGlow {
    u16 elem;
    const GlowType* type; // or else
    const PanelType* panel;
};

void findGlows(const LOD::LODManager& manager, std::vector<MapGlow>& glows) {
    const int map = monado::maps::s_current;
    glows.clear();
    std::vector<bool> isSeen(manager.mElemCount, false);
    std::vector<u32> boxes = {0};
    while (!boxes.empty()) {
        const LODBoxElem& box = manager.mBoxes[boxes.back()];
        boxes.pop_back();
        if (box.mBoxListOffset != 0) {
            const LODIndexList* list = manager.mFile->getData<LODIndexList>(box.mBoxListOffset);
            for (int i = 0; i < list->mCount; i++) {
                boxes.push_back(list->mEntries[i]);
            }
        }
        if (box.mElemListOffset == 0) {
            continue;
        }
        const LODTypedElemList* list = manager.mFile->getData<LODTypedElemList>(box.mElemListOffset);
        for (int i = 0; i < list->mCount; i++) {
            const LODTypedElem& entry = list->mEntries[i];
            for (const GlowType& type : GLOW_TYPES) {
                if (type.map == monado::maps::MAPS[map].id && type.type == entry.mType && !isSeen[entry.mElem]) {
                    isSeen[entry.mElem] = true;
                    glows.push_back({entry.mElem, &type, nullptr});
                }
            }
            if (isSeen[entry.mElem]) {
                continue;
            }
            for (const PanelType& panel : PANEL_TYPES) {
                if (panel.map == monado::maps::MAPS[map].id && panel.type == entry.mType) {
                    isSeen[entry.mElem] = true; // after all of its panels
                    glows.push_back({entry.mElem, nullptr, &panel});
                }
            }
        }
    }
}

// Adds a light of the scenery, and to s_glowLights, whose first `othersEnd` are from the other half of a split screen.
void addGlow(std::vector<monado::Lamp>& lamps, const monado::Lamp& lamp, const ml::CVec3& direction, std::size_t othersEnd) {
    lamps.push_back(lamp);
    const bool isKnown = std::any_of(s_glowLights.begin(), s_glowLights.begin() + othersEnd, [&](const GlowLight& other) {
        return other.lamp.row == lamp.row && std::equal(lamp.place, lamp.place + 3, other.lamp.place);
    });
    if (!isKnown) {
        s_glowLights.push_back({lamp, direction});
    }
}

// How far it is darker around a lamp, see monado::Lamp::reach. Never less than its light, or that would have an edge.
f32 getDarkReach(f32 radius) { return std::max(std::min(radius * DARK_REACH, MOST_DARK_REACH), radius); }

// It goes with a lamp that fades.
f32 getLitShare(const monado::Lamp& lamp) {
    return std::min(5.0f * std::max({lamp.color[0], lamp.color[1], lamp.color[2]}), 1.0f);
}

// The dark around a light comes slowly as one gets closer: a light that appears at GLOW_DISTANCE would bring it all at once.
f32 getGlowPresence(const ml::CVec3& pos, f32 radius) {
    constexpr f32 FADE = 35.0f;
    return std::clamp((GLOW_DISTANCE + radius - std::sqrt(pos.lenSq())) / FADE, 0.0f, 1.0f);
}

// Whether a light reaches what the camera may see.
bool isGlowNear(const ml::CVec3& pos, f32 radius) {
    return pos.z <= getDarkReach(radius) && pos.lenSq() <= (GLOW_DISTANCE + radius) * (GLOW_DISTANCE + radius);
}

// Those of setGlows
void collectOtherGlows(std::vector<monado::Lamp>& lamps, const ml::CMat34& toView, f32 roomLight, std::size_t othersEnd) {
    for (const Glow& glow : s_glows) {
        ml::CVec3 pos;
        PSMTXMultVec(toView.mtx, glow.place, pos);
        if (!isGlowNear(pos, glow.radius)) {
            continue;
        }
        monado::Lamp lamp = {{pos.x, pos.y, pos.z}, glow.radius};
        lamp.color[0] = glow.color.r * roomLight;
        lamp.color[1] = glow.color.g * roomLight;
        lamp.color[2] = glow.color.b * roomLight;
        lamp.distance[0] = 1.0f;
        lamp.distance[2] = glow.falloff;
        lamp.hue = 1.0f;
        lamp.angle[0] = 1.0f;
        lamp.presence = getGlowPresence(pos, glow.radius) * getLitShare(lamp);
        lamp.isFixed = true;
        lamp.isInObject = true;
        lamp.object = glow.object;
        lamp.row = glow.key;
        lamp.place[0] = glow.place.x;
        lamp.place[1] = glow.place.y;
        lamp.place[2] = glow.place.z;
        addGlow(lamps, lamp, ml::CVec3(0.0f, 0.0f, 0.0f), othersEnd);
    }
}

void collectGlows(std::vector<monado::Lamp>& lamps, const ml::CMat34& toView, int second, f32 roomLight) {
    static std::vector<MapGlow> glows;
    static const void* s_file = nullptr;
    static int s_glowMap = -1;
    static s32 s_count = 0;
    // Both halves of a split screen add theirs
    if (CSplitScreen::getHalf() == 0) {
        s_glowLights.clear();
    }
    const auto othersEnd = s_glowLights.size();
    collectOtherGlows(lamps, toView, roomLight, othersEnd);
    const LOD::LODManager* manager = CTaskLOD::spInstance != nullptr ? CTaskLOD::spInstance->mpActiveManager : nullptr;
    if (manager == nullptr || !(manager->mFlags & LOD::LODManager::FLAG_READY) || manager->mFile == nullptr ||
        manager->mBoxes == nullptr) {
        s_file = nullptr;
        return;
    }
    if (s_file != manager->mFile || s_glowMap != monado::maps::s_current || s_count != manager->mElemCount) {
        s_file = manager->mFile;
        s_glowMap = monado::maps::s_current;
        s_count = manager->mElemCount;
        findGlows(*manager, glows);
    }
    for (const MapGlow& glow : glows) {
        const LODElem& elem = manager->mElems[glow.elem];
        const LODElemDesc& desc = manager->mElemDescs[glow.elem];
        if ((elem.mFlags & LODElem::FLAG_HIDDEN) || elem.mAlpha <= 0) {
            continue;
        }
        f32 share = roomLight * std::min<s32>(elem.mAlpha, 255) / 255.0f;
        ml::CVec3 place = desc.mPos;
        ml::CVec3 inWorld(0.0f, 0.0f, 0.0f), direction(0.0f, 0.0f, 0.0f);
        if (glow.panel != nullptr) {
            const PanelType& panel = *glow.panel;
            // A light is a single point, which gets too bright on the wall next to it for more than a square meter
            share *= std::min(panel.area, 1.0f) * monado::getShareAtTime(panel.start, panel.end, second);
            if (share <= 0.0f) {
                continue;
            }
            const auto toWorld = [&](f32 x, f32 y, f32 z) {
                return ml::CVec3(desc.mMtx[0] * x + desc.mMtx[1] * y + desc.mMtx[2] * z,
                                 desc.mMtx[3] * x + desc.mMtx[4] * y + desc.mMtx[5] * z,
                                 desc.mMtx[6] * x + desc.mMtx[7] * y + desc.mMtx[8] * z);
            };
            const ml::CVec3 way = toWorld(panel.place[0], panel.place[1], panel.place[2]);
            place = ml::CVec3(place.x + way.x, place.y + way.y, place.z + way.z);
            inWorld = toWorld(panel.x, panel.y, panel.z);
            inWorld.normalizeSub(); // some objects are larger than others
            direction = toView.rotate(inWorld);
        }
        if (glow.type != nullptr) {
            share *= monado::getShareAtTime(glow.type->start, glow.type->end, second);
            if (share <= 0.0f) {
                continue;
            }
            place.y += glow.type->height;
        }
        const f32 radius = glow.panel != nullptr ? glow.panel->radius : glow.type->radius;
        ml::CVec3 pos;
        PSMTXMultVec(toView.mtx, place, pos);
        if (!isGlowNear(pos, radius)) {
            continue;
        }
        // Without close light: they are as bright as they should be there
        monado::Lamp lamp = {{pos.x, pos.y, pos.z}, radius};
        for (int i = 0; i < 3; i++) {
            lamp.color[i] = (glow.panel != nullptr ? glow.panel->color : glow.type->color)[i] * share;
        }
        lamp.distance[0] = 1.0f;
        lamp.distance[2] = glow.panel != nullptr ? WINDOW_FALLOFF : glow.type->falloff;
        lamp.hue = glow.panel != nullptr ? monado::maps::getLampLook(monado::maps::s_current).hue : 1.0f;
        if (glow.panel != nullptr) {
            lamp.angle[0] = 0.3f; // more to the front than to the sides
            lamp.angle[1] = 0.7f;
            lamp.direction[0] = direction.x;
            lamp.direction[1] = direction.y;
            lamp.direction[2] = direction.z;
        } else {
            lamp.angle[0] = 1.0f;
        }
        // Fades with it at its times of the day, but a small panel is as good as a large one
        lamp.presence = getGlowPresence(pos, radius) * std::min(share / (glow.panel != nullptr ? std::min(glow.panel->area, 1.0f) : 1.0f), 1.0f);
        lamp.isSmall = glow.panel != nullptr || glow.type->isSmall;
        lamp.isFixed = !lamp.isSmall;
        lamp.row = &desc;
        lamp.place[0] = place.x;
        lamp.place[1] = place.y;
        lamp.place[2] = place.z;
        addGlow(lamps, lamp, inWorld, othersEnd);
    }
}

bool isMapLit() {
    return s_map != nullptr && s_map->isShown() && ml::gpSceneryLampHost != nullptr &&
           monado::config::getSceneryLamps(monado::maps::s_current);
}

void forget() {
    std::fill(std::begin(s_halves), std::end(s_halves), ShadowSlots());
    s_glowLights.clear();
    s_darkPlaces.clear();
    s_bounceLights.clear();
}

} // namespace

void setGlows(const std::vector<Glow>& glows) { s_glows = glows; }

void takePicture() { s_hasPicture = ml::gpSceneryLampHost->takePicture(); }

f32 getLampCloseness(const ml::CVec3& place) {
    if (!isMapLit()) {
        return 0.0f; // the scenery does not get darker then either
    }
    // Like getCloseness and getLights in the shader
    f32 away = 1.0f;
    for (const DarkPlace& lamp : s_darkPlaces) {
        ml::CVec3 way;
        way.sub(place, lamp.place);
        const f32 distance = way.lenSq();
        if (distance < lamp.reach * lamp.reach) {
            const f32 share = std::clamp((std::sqrt(distance) / lamp.reach - 0.35f) / 0.65f, 0.0f, 1.0f);
            away *= 1.0f - lamp.presence * (1.0f - share * share * (3.0f - 2.0f * share));
        }
    }
    return 1.0f - away;
}

ml::CCol3 getAmbientBounce(const ml::CVec3& place, bool isIndoors, int second) {
    ml::CCol3 zero(0.0f, 0.0f, 0.0f);
    if (!isMapLit() || s_bounceLights.empty()) {
        return zero;
    }
    // On outdoor maps, keep daytime lighting untouched by scaling bounce with night share.
    const bool isOutdoor = !isIndoors && monado::maps::getLampLook(monado::maps::s_current).isOutdoors;
    const f32 timeScale = isOutdoor ? monado::config::getNightShare(second) : 1.0f;
    if (timeScale <= 0.0f) {
        return zero;
    }
    float rgb[3] = {0.0f, 0.0f, 0.0f};
    for (const BounceLight& lamp : s_bounceLights) {
        ml::CVec3 way;
        way.sub(place, lamp.place);
        const f32 distSq = way.lenSq();
        if (distSq >= lamp.radius * lamp.radius) {
            continue;
        }
        const f32 dist = std::sqrt(distSq);
        const f32 share = dist / lamp.radius;
        const f32 window = 1.0f - share * share * share * share;
        const f32 falloff = lamp.distance[0] + dist * (lamp.distance[1] + dist * lamp.distance[2]);
        const f32 along = way.x * lamp.direction.x + way.y * lamp.direction.y + way.z * lamp.direction.z;
        const f32 cosine = std::max(along / std::max(dist, 0.001f), 0.0f);
        const f32 cone = monado::evalLampBounceCone(lamp.angle, cosine);
        if (cone <= 0.0f) {
            continue;
        }
        const f32 atten = lamp.presence * window * window * cone / std::max(falloff, 0.25f);
        rgb[0] += std::max(lamp.color[0], 0.0f) * atten;
        rgb[1] += std::max(lamp.color[1], 0.0f) * atten;
        rgb[2] += std::max(lamp.color[2], 0.0f) * atten;
    }
    monado::compressAmbientBounce(rgb, BOUNCE_STRENGTH * timeScale);
    return ml::CCol3(rgb[0], rgb[1], rgb[2]);
}

f32 getShadowLampLight(const ml::CVec3& place) {
    f32 strongest = 0.0f;
    // The slots may be old if the lamps are off
    if (!isMapLit() || !monado::config::getSceneryLampShadows()) {
        return strongest;
    }
    for (const ShadowSlot& slot : getSlots()) {
        if (slot.row != nullptr) {
            ml::CVec3 way;
            way.sub(place, slot.place);
            strongest = std::max(strongest, slot.getShadow() * getLight(slot.lamp, way, slot.direction));
        }
    }
    return strongest;
}

void setMap(CScnItemModelNw4r* map) {
    s_map = map;
    forget();
    if (map != nullptr) {
        map->mScnMdl->SetPriorityDrawOpa(PRIORITY_SCENERY);
    }
}

bool areOn(CScn* scene) { return scene->mHasDepthEffects && isMapLit(); }

bool getGlowLight(const ml::CVec3& place, int second, ml::CCol3* color, ml::CVec3* toLight) {
    if (s_glowLights.empty() || !isMapLit()) {
        return false;
    }
    const bool isOutdoor = monado::maps::getLampLook(monado::maps::s_current).isOutdoors;
    const f32 night = isOutdoor ? monado::config::getNightShare(second) : 0.0f;
    const f32 glowOnCharacters = GLOW_ON_CHARACTERS + (GLOW_ON_CHARACTERS_NIGHT - GLOW_ON_CHARACTERS) * night;
    *color = ml::CCol3(0.0f, 0.0f, 0.0f);
    *toLight = ml::CVec3(0.0f, 0.0f, 0.0f);
    for (const GlowLight& glow : s_glowLights) {
        ml::CVec3 way(place.x - glow.lamp.place[0], place.y - glow.lamp.place[1], place.z - glow.lamp.place[2]);
        if (way.lenSq() >= glow.lamp.radius * glow.lamp.radius) {
            continue;
        }
        const f32 distance = std::sqrt(way.lenSq());
        const f32 light = getLight(glow.lamp, way, glow.direction);
        const f32 brightness = character_shadows::getBrightness(glow.lamp.color[0], glow.lamp.color[1], glow.lamp.color[2]);
        if (light <= 0.0f || brightness <= 0.0f) {
            continue;
        }
        const f32 strongest = std::max({glow.lamp.color[0], glow.lamp.color[1], glow.lamp.color[2]});
        const f32 share = glowOnCharacters * std::min(MOST_ON_CHARACTERS / strongest, 1.0f) * light / brightness;
        color->r += glow.lamp.color[0] * share;
        color->g += glow.lamp.color[1] * share;
        color->b += glow.lamp.color[2] * share;
        const f32 along = -light / std::max(distance, 0.5f);
        toLight->x += way.x * along;
        toLight->y += way.y * along;
        toLight->z += way.z * along;
    }
    const f32 most = std::max({color->r, color->g, color->b});
    if (most < 0.01f || toLight->lenSq() < 1e-8f) {
        return false;
    }
    if (most > 1.0f) { // the lights of the Wii end there
        color->r /= most;
        color->g /= most;
        color->b /= most;
    }
    toLight->normalizeSub();
    return true;
}

// The light that the scenery is drawn with: what the lamps add is relative to that. Of the sun and the moon about what a
// surface gets that is not turned to them, since nobody knows how each pixel is.
ml::CCol3 getSceneryLight(const CScn* scene, bool isOutdoors) {
    const CLightEnv& env = scene->mLightMan->mLight->mEnv;
    const ml::CCol4& ambient = env.mSlotColors[isOutdoors ? CLightEnv::SLOT_SUNLESS_MAP : CLightEnv::SLOT_INDOOR];
    ml::CCol3 sum(ambient.r, ambient.g, ambient.b);
    for (u32 i = 0; isOutdoors && i < env.mSlotMax[CLightEnv::SLOT_SUNLIT_MAP]; i++) {
        const CLight& light = env.mSlotPtrs[CLightEnv::SLOT_SUNLIT_MAP][i];
        if (light.isEnabled() && light.mType == CLight::TYPE_DIRECTIONAL) {
            sum.r += SUN_SHARE * light.mIntensity * light.mColor.r;
            sum.g += SUN_SHARE * light.mIntensity * light.mColor.g;
            sum.b += SUN_SHARE * light.mIntensity * light.mColor.b;
        }
    }
    if (isOutdoors) {
        // Inside of its houses, and in between at their doors
        const ml::CCol4& inside = env.mSlotColors[CLightEnv::SLOT_INDOOR];
        const f32 share = scene->mVirtualLight->mIndoorRate;
        sum.r += share * (inside.r - sum.r);
        sum.g += share * (inside.g - sum.g);
        sum.b += share * (inside.b - sum.b);
    }
    return sum;
}

// Alcamoth has two of the same lamp in each of its crystals. As one they look the same and take only one of the shadow
// slots.
void mergeSameLamps(std::vector<monado::Lamp>& lamps) {
    const auto areSame = [](const monado::Lamp& a, const monado::Lamp& b) {
        return a.radius == b.radius && a.isFixed == b.isFixed && std::equal(a.place, a.place + 3, b.place) &&
               std::equal(a.color, a.color + 3, b.color) && std::equal(a.distance, a.distance + 3, b.distance) &&
               std::equal(a.angle, a.angle + 3, b.angle) && std::equal(a.direction, a.direction + 3, b.direction);
    };
    static std::vector<monado::Lamp> single;
    static std::vector<int> counts;
    single.clear();
    counts.clear();
    for (const monado::Lamp& lamp : lamps) {
        const auto known = std::find_if(single.begin(), single.end(), [&](const monado::Lamp& other) { return areSame(lamp, other); });
        if (known != single.end()) {
            counts[known - single.begin()]++;
        } else {
            single.push_back(lamp);
            counts.push_back(1);
        }
    }
    for (std::size_t i = 0; i < single.size(); i++) {
        for (f32& color : single[i].color) {
            color *= static_cast<f32>(counts[i]);
        }
    }
    lamps.swap(single);
}

bool find(CScn* scene, const ml::DepthView& picture) {
    s_hasPicture = false;
    if (CSplitScreen::getHalf() == 0) {
        s_darkPlaces.clear(); // the other half adds its own
        s_bounceLights.clear();
    }
    std::vector<monado::Lamp>& lamps = s_lamps;
    lamps.clear();
    const ml::CMat34& toView = *scene->getCameraMtxInv(-1);
    const reslist<IScnEnvCtl*>& controllers = scene->mLgtCtrl->mCtrls;
    for (reslist<IScnEnvCtl*>::const_iterator it = controllers.begin(); it != controllers.end(); ++it) {
        if ((*it)->isRunning()) {
            (*it)->collectLamps(lamps, toView);
        }
    }
    const monado::maps::LampLook look = monado::maps::getLampLook(monado::maps::s_current);
    mergeSameLamps(lamps);
    const bool hasSmallLampColor = std::any_of(std::begin(look.smallLampColor), std::end(look.smallLampColor),
                                               [](f32 color) { return color > 0.0f; });
    const f32 roomLight = look.isOutdoors ? 1.0f + scene->mVirtualLight->mIndoorRate * (look.roomLight - 1.0f) : 1.0f;
    for (monado::Lamp& lamp : lamps) {
        if (hasSmallLampColor && lamp.radius < STREET_RADIUS) {
            // Still fades with the one of the game
            const f32 brightness = character_shadows::getBrightness(lamp.color[0], lamp.color[1], lamp.color[2]);
            for (int i = 0; i < 3; i++) {
                lamp.color[i] = look.smallLampColor[i] * brightness;
            }
        }
        for (f32& color : lamp.color) {
            color *= (lamp.radius >= STREET_RADIUS ? look.streetLight : look.smallLight) * roomLight;
        }
        lamp.presence = getLitShare(lamp);
        lamp.radius *= REACH;
        lamp.distance[1] /= REACH;
        lamp.distance[2] /= REACH * REACH;
        lamp.hue = look.hue;
        lamp.closeLight = look.closeLight;
        lamp.closeWhite = look.closeWhite;
    }
    collectGlows(lamps, toView, scene->mLgtCtrl->mTime, roomLight);
    const ml::CMat34& toWorld = *scene->getCameraMtx(-1);
    const std::size_t othersEnd = s_darkPlaces.size();
    const std::size_t bounceOthersEnd = s_bounceLights.size();
    for (monado::Lamp& lamp : lamps) {
        lamp.reach = getDarkReach(lamp.radius);
        addDarkPlace(lamp, othersEnd);
        const ml::CVec3 worldDir =
            toWorld.rotate(ml::CVec3(lamp.direction[0], lamp.direction[1], lamp.direction[2]));
        addBounceLight(lamp, worldDir, bounceOthersEnd);
    }
    monado::LampView view = {};
    view.lamps = lamps.data();
    view.count = (uint32_t)lamps.size();
    return ml::gpSceneryLampHost->areInView(picture, view);
}

void draw(CScn* scene, const ml::DepthView& picture) {
    std::vector<monado::Lamp>& lamps = s_lamps;
    const ml::CMat34& toView = *scene->getCameraMtxInv(-1);
    const monado::maps::LampLook look = monado::maps::getLampLook(monado::maps::s_current);
    const ml::CMat34& toWorld = *scene->getCameraMtx(-1);
    if (monado::config::getSceneryLampShadows()) {
        updateSlots(lamps, toWorld, getFocus(scene, toView)); // also without any, to end the shadows
    } else {
        std::fill(std::begin(s_halves), std::end(s_halves), ShadowSlots());
    }
    if (!s_hasPicture) {
        return;
    }
    const ml::CCol3 ambient = getSceneryLight(scene, look.isOutdoors);
    // That of the light above
    const auto getHere = [&](auto get) {
        const f32 value = get(!look.isOutdoors);
        return look.isOutdoors ? value + scene->mVirtualLight->mIndoorRate * (get(true) - value) : value;
    };
    const int map = monado::maps::s_current, second = scene->mLgtCtrl->mTime;
    monado::LampView view = {{ambient.r, ambient.g, ambient.b}};
    view.remaining = getHere([&](bool isIndoors) { return monado::config::getRemainingLight(map, isIndoors, second); });
    view.atLamps = getHere([&](bool isIndoors) { return monado::config::getRemainingLightAtLamps(map, isIndoors, second); });
    for (int i = 0; i < 3; i++) {
        view.tint[i] = getHere([&](bool isIndoors) { return monado::config::getNightTint(map, isIndoors, second)[i]; });
    }
    view.lamps = lamps.data();
    view.count = (uint32_t)lamps.size();
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            view.toWorld[row][column] = toWorld.m[row][column];
        }
    }
    view.faceProjection[0] = FACE_SCALE;
    view.faceProjection[1] = -FACE_NEAR / (FACE_FAR - FACE_NEAR);
    view.faceProjection[2] = -FACE_FAR * FACE_NEAR / (FACE_FAR - FACE_NEAR);
    ml::gpSceneryLampHost->draw(picture, view);
}

void drawCharacterMaps(CScn* scene) {
    const monado::timings::Scope scope("Scene: shadow maps");
    if (!areOn(scene) || !monado::config::getSceneryLampShadows()) {
        return;
    }
    struct Wanted {
        u32 slot, face;
        u32 age; // the oldest first, and before them those that have no map yet
    };
    std::vector<Wanted> wanted;
    std::vector<Character> characters[monado::LAMP_SHADOW_SLOTS];
    auto& slots = getSlots();
    const ShadowSlot* strongest = std::max_element(
        std::begin(slots), std::end(slots), [](const ShadowSlot& a, const ShadowSlot& b) {
            return (a.fade > 0.0f ? a.light : -1.0f) < (b.fade > 0.0f ? b.light : -1.0f);
        });
    for (u32 i = 0; i < monado::LAMP_SHADOW_SLOTS; i++) {
        ShadowSlot& slot = slots[i];
        if (slot.row == nullptr || slot.fade == 0.0f) {
            slot.characterFaces = 0;
            continue;
        }
        characters[i] = findCharacters(scene, slot);
        ml::CMat34 faceViews[monado::LAMP_FACES];
        for (u32 face = 0; face < monado::LAMP_FACES; face++) {
            faceViews[face] = makeLampFace(slot.place, face);
        }
        // First the faces with the middle of somebody, then those that others only reach into
        std::vector<u32> faces;
        for (const bool isMiddle : {true, false}) {
            for (const Character& character : characters[i]) {
                for (u32 face = 0; face < monado::LAMP_FACES; face++) {
                    const ml::CMat34& view = faceViews[face];
                    const bool isIn = isMiddle ? isInFace(character.model->mBound.mCenter, 0.0f, view)
                                               : isInFace(character, view);
                    if (isIn && std::find(faces.begin(), faces.end(), face) == faces.end()) {
                        faces.push_back(face);
                    }
                }
            }
        }
        u32 stillWanted = 0;
        for (u32 k = 0; k < faces.size(); k++) {
            const u32 face = faces[k];
            const bool hasMap = (slot.characterFaces & (1 << face)) != 0;
            const u32 age = hasMap ? ++slot.characterAges[face] : 0xFFFFFFFE;
            stillWanted |= 1 << face;
            wanted.push_back({i, face, &slot == strongest && k < MAX_STRONGEST_FACES ? 0xFFFFFFFF : age});
        }
        // The others keep their maps until their turn comes, one or two frames later
        slot.characterFaces &= stillWanted;
    }
    std::stable_sort(wanted.begin(), wanted.end(), [](const Wanted& a, const Wanted& b) { return a.age > b.age; });
    if (wanted.size() > MAX_CHARACTER_FACES) {
        wanted.resize(MAX_CHARACTER_FACES);
    }
    for (const Wanted& next : wanted) {
        ShadowSlot& slot = slots[next.slot];
        const ml::CMat34 view = makeLampFace(slot.place, next.face);
        if (!ml::gpSceneryLampHost->beginShadow()) {
            break;
        }
        f32 projection[4][4];
        setProjection(projection);
        GXInvalidateVtxCache();
        nw4r::g3d::G3dReset();
        {
            const nw4r::g3d::ScopedShapeCull shapeCull(projection);
            const nw4r::g3d::ScopedDepthOnlyShadow depthOnly;
            u32 matrix = 0;
            for (const Character& character : characters[next.slot]) {
                if (!isInFace(character, view)) {
                    continue;
                }
                for (CScnItemModelNw4r* part : character.parts) {
                    if (drawFromView(part, view, matrix, ViewUse::SHADOW)) {
                        matrix += getMatrixSpace(part);
                    }
                }
            }
        }
        ml::gpSceneryLampHost->endShadow(getSlotNumber(next.slot) * monado::LAMP_LAYERS + monado::LAMP_FACES + next.face);
        slot.characterFaces |= 1 << next.face;
        slot.characterAges[next.face] = 0;
    }
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}

void drawShadowMap(CScn* scene) {
    const monado::timings::Scope scope("Scene: shadow maps");
    if (!isMapLit()) {
        forget();
    }
    if (!areOn(scene) || !monado::config::getSceneryLampShadows() || ml::picture_pair::isSecond()) {
        return;
    }
    auto& slots = getSlots();
    // One that is not complete, or else all of them in turns
    u32& turn = s_halves[CSplitScreen::getViewer()].turn;
    turn++;
    // The halves of a split screen do not redraw theirs in the same picture
    const u32 step = turn + CSplitScreen::getViewer() * REST / CSplitScreen::COUNT;
    u32 used[monado::LAMP_SHADOW_SLOTS];
    u32 usedCount = 0;
    for (u32 i = 0; i < monado::LAMP_SHADOW_SLOTS; i++) {
        if (slots[i].row != nullptr) {
            used[usedCount++] = i;
        }
    }
    if (usedCount == 0) {
        return;
    }
    u32 index = used[step / REST % usedCount];
    for (u32 i = 0; i < usedCount; i++) {
        if (slots[used[i]].faces != ALL_FACES) {
            index = used[i];
            break;
        }
    }
    ShadowSlot& slot = slots[index];
    if ((slot.faces == ALL_FACES && step % REST != 0) || !ml::gpSceneryLampHost->beginShadow()) {
        return;
    }
    const u32 face = slot.nextFace;
    f32 projection[4][4];
    setProjection(projection);
    const f32 reach = 1.1f * slot.radius;
    if (!slot.lamp.isInObject) {
        const nw4r::g3d::ScopedShapeCull shapeCull(projection);
        const nw4r::g3d::ScopedDepthOnlyShadow depthOnly;
        drawSceneryCasters(scene, makeLampFace(slot.place, face), *scene->getCameraMtx(-1), reach, reach, 0.0f);
    }
    ml::gpSceneryLampHost->endShadow(getSlotNumber(index) * monado::LAMP_LAYERS + face);
    slot.faces |= 1 << face;
    slot.nextFace = (face + 1) % monado::LAMP_FACES;
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}

} // namespace scenery_lamps
