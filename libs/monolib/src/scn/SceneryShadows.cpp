// PC version. See SceneryShadows.hpp and monolib/scn/CharacterShadows.hpp.

#include <types.h>
#include <algorithm>
#include <iterator>
#include "SceneryShadows.hpp"
#include "CharacterShadows.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnLightMan.hpp"
#include "monado/config.hpp"
#include "monado/timings.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/lod/MapDistance.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CharacterShadows.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

using namespace character_shadows;

namespace {

// In the units of the game, about a meter each
struct MapSize {
    f32 radius;    // half its width
    f32 depth;     // half of what it covers along the light: cliffs far above cast shadows too
    f32 focus;     // from the camera to its middle
    f32 minCaster; // radius of the smallest things in it

    f32 getPixelSize() const { return 2.0f * radius / monado::SHADOW_MAP_SIZE; }
};
const MapSize kMaps[monado::SCENERY_SHADOW_MAPS] = {{45.0f, 150.0f, 30.0f, 0.0f}, {300.0f, 500.0f, 230.0f, 1.0f}};

// Indoors the walls and the roof already shade most small things, and there can be thousands of them
const f32 kMinCasterIndoors = 6.0f;

Vector toVector(const ml::CVec3& v) { return {v.x, v.y, v.z}; }

// Whether it can cast a shadow into the map with that view.
bool isInMap(const CScnItemModel* model, const ml::CMat34& view, f32 width, f32 depth, f32 minCaster) {
    ml::CVec3 center = model->mBound.mCenter;
    PSMTXMultVec(view.mtx, center, center);
    const f32 radius = model->mBound.mRadius;
    return radius >= minCaster && ml::math::abs(center.x) < width + radius && ml::math::abs(center.y) < width + radius &&
           ml::math::abs(center.z) < depth + radius;
}

// The brightest directional light that the scenery gets. `strength` is its brightness on a surface that faces it,
// relative to the light in the shade.
bool findSun(const CScn* scene, Vector* toLight, f32* strength) {
    const CLightEnv& env = scene->mLightMan->mLight->mEnv;
    f32 brightest = 0.0f;
    for (u32 i = 0; i < env.mSlotMax[CLightEnv::SLOT_SUNLIT_MAP]; i++) {
        const CLight& light = env.mSlotPtrs[CLightEnv::SLOT_SUNLIT_MAP][i];
        const f32 brightness = getBrightness(light.mColor.r, light.mColor.g, light.mColor.b) * light.mIntensity;
        if (light.isEnabled() && light.mType == CLight::TYPE_DIRECTIONAL && brightness > brightest) {
            brightest = brightness;
            *toLight = getShadowDirection(scene, light);
        }
    }
    const ml::CCol4& shade = env.mSlotColors[CLightEnv::SLOT_SUNLIT_MAP];
    *strength = brightest / std::max(getBrightness(shade.r, shade.g, shade.b), 0.01f);
    return brightest > 0.0f;
}

Vector getMapCenter(const ml::CMat34& camera, const MapSize& size) {
    const Vector eye = toVector(camera.getTranslation());
    return {eye.x - camera.m[0][2] * size.focus, eye.y - camera.m[1][2] * size.focus,
                           eye.z - camera.m[2][2] * size.focus};
}

ml::CMat34 makeMapView(const Vector& toLight, const Vector& center, const MapSize& size) {
    f32 m[3][4];
    makeView(m, toLight, center, size.getPixelSize());
    return ml::CMat34(m[0][0], m[0][1], m[0][2], m[0][3], m[1][0], m[1][1], m[1][2], m[1][3], m[2][0], m[2][1],
                      m[2][2], m[2][3]);
}

void drawMap(CScn* scene, const ml::CMat34& view, const ml::CMat34& camera, const MapSize& size, bool isIndoors) {
    f32 projection[4][4] = {};
    projection[0][0] = projection[1][1] = 1.0f / size.radius;
    projection[2][2] = -0.5f / size.depth;
    projection[2][3] = -0.5f;
    projection[3][3] = 1.0f;
    GXSetProjection(projection, GX_ORTHOGRAPHIC);
    const nw4r::g3d::ScopedShapeCull shapeCull(projection);
    const nw4r::g3d::ScopedDepthOnlyShadow depthOnly;
    drawSceneryCasters(scene, view, camera, size.radius, size.depth,
                       isIndoors ? std::max(size.minCaster, kMinCasterIndoors) : size.minCaster);
}

// The far map, which has most of the scenery and changes little
struct FarMap {
    KeptShadowMap kept;
    const void* objects = nullptr; // the file with those of the area
    bool isIndoors = false;
    bool isDrawn = false;
    bool isWaiting = false; // for its turn, see canRenew
    ml::CMat34 view;
};
FarMap s_farMaps[monado::FAR_SCENERY_SHADOW_MAPS];
static_assert(monado::FAR_SCENERY_SHADOW_MAPS == CSplitScreen::COUNT);

// Whether a far map has been drawn in this picture. The host cannot draw a picture that needs more memory than there
// is, and a far map takes a lot of it. So only one half of a split screen gets a new one in each picture.
bool s_isFarMapTaken = false;

// Whether it is the turn of this half. One with no map does not leave its turn to the other, and does not wait unless
// it can show that of the other.
bool canRenew(bool hasMap, bool canBorrow) {
    if (!CSplitScreen::isDrawing() || (!hasMap && !canBorrow)) {
        return true;
    }
    bool isAllowed = !s_isFarMapTaken;
    for (int other = CSplitScreen::getHalf() + 1; hasMap && other < CSplitScreen::COUNT; other++) {
        isAllowed = isAllowed && !s_farMaps[other].isWaiting;
    }
    return isAllowed;
}

// How large the smallest things in the far maps of a split screen are, as a multiple of the usual size: more when the
// memory of the host runs low.
f32 getFarCasterScale() {
    static f32 s_scale = 1.0f;
    if (!CSplitScreen::isDrawing() || ml::gpHostGetDrawBufferShare == nullptr) {
        return 1.0f;
    }
    const f32 share = ml::gpHostGetDrawBufferShare();
    if (share > 0.75f) {
        s_scale = std::min(s_scale * 1.5f, 10.0f);
    } else if (share < 0.55f) {
        s_scale = std::max(s_scale * 0.9f, 1.0f);
    }
    return s_scale;
}

} // namespace

bool isInScene(const CScnItemModel* model) {
    return model->isShown() && !model->mFlags.test(SCN_MODEL_HIDDEN) && !model->mFlags2.test(SCN_MODEL2_SUPPRESSED) &&
           model->mFlags.test(SCN_MODEL_MTX_READY);
}

void drawSceneryCasters(CScn* scene, const ml::CMat34& view, const ml::CMat34& camera, f32 width, f32 depth,
                        f32 minCaster) {
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
    u32 matrix = 0;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* item = static_cast<CScnItemModel*>(*it);
        CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(item);
        // Characters have a shadow of their own, and so does what they carry
        const bool isScenery = item->mPolyShadow == nullptr && !item->mFlags2.test(SCN_MODEL2_CHARACTER) &&
                               !isCarried(item) && isInScene(item) && isInMap(item, view, width, depth, minCaster);
        if (isScenery && drawFromView(model, view, matrix, ViewUse::OPAQUE_SHADOW)) {
            matrix += getMatrixSpace(model);
        }
    }
    CTaskLOD* scenery = CTaskLOD::spInstance;
    if (scenery != nullptr && scenery->mpActiveManager != nullptr) {
        nw4r::g3d::G3dReset();
        nw4r::math::MTX34 lightMtx, cameraMtx;
        PSMTXCopy(camera.mtx, cameraMtx);
        PSMTXInverse(view.mtx, lightMtx);
        scenery->mpActiveManager->drawShadowCasters(lightMtx, cameraMtx, {width, depth, minCaster}, true);
    }
}

// Whether the settings want them in this scene.
static bool areOn(CScn* scene) {
    const int map = monado::maps::s_current;
    return scene->mHasDepthEffects && ml::gpSceneryShadowHost != nullptr && monado::config::getSceneryShadows(map) &&
           (!scene->mLgtCtrl->isIndoor() || monado::config::hasSceneryShadowsIndoors(map));
}

bool hasSceneryShadows(CScn* scene) {
    Vector toLight;
    f32 strength;
    return areOn(scene) && findSun(scene, &toLight, &strength);
}

void drawSceneryShadows(CScn* scene, const ml::DepthView& picture) {
    const monado::timings::Scope scope("Scene: shadow maps");
    if (ml::gpSceneryShadowHost != nullptr) {
        ml::gpSceneryShadowHost->startScene();
    }
    FarMap& far = s_farMaps[CSplitScreen::getViewer()];
    if (CSplitScreen::getHalf() == 0) {
        s_isFarMapTaken = false;
    }
    if (!areOn(scene)) {
        far = FarMap();
        return;
    }
    Vector toLight;
    f32 strength;
    if (!findSun(scene, &toLight, &strength)) {
        far = FarMap();
        return;
    }
    const ml::CMat34& camera = *scene->getCameraMtx(-1);
    monado::SceneryShadowView shadow;
    shadow.strength = strength;
    shadow.farMap = CSplitScreen::getViewer();
    if (!ml::gpSceneryShadowHost->beginNear()) {
        return;
    }
    const LOD::LODManager* manager = CTaskLOD::spInstance != nullptr ? CTaskLOD::spInstance->mpActiveManager : nullptr;
    const bool hasObjects = manager != nullptr && (manager->mFlags & LOD::LODManager::FLAG_READY);
    const void* objects = hasObjects ? manager->mFile : nullptr;
    const bool isIndoors = scene->mLgtCtrl->isIndoor();
    const Vector farCenter = getMapCenter(camera, kMaps[1]);
    const auto fitsArea = [&](const FarMap& map) {
        return map.isDrawn && map.objects == objects && map.isIndoors == isIndoors;
    };
    const bool hasMap = fitsArea(far);
    const bool isOld = !far.kept.canStay(farCenter, toLight) || !hasMap;
    const FarMap* borrowed = std::find_if(std::begin(s_farMaps), std::end(s_farMaps), fitsArea);
    const bool isFarNew = isOld && canRenew(hasMap, borrowed != std::end(s_farMaps));
    far.isWaiting = isOld && !isFarNew;
    s_isFarMapTaken = s_isFarMapTaken || isFarNew;
    // Until its turn comes, a half without a map gets by with that of the other one
    const FarMap* shown = &far;
    if (!isFarNew && !hasMap) {
        shown = borrowed;
        shadow.farMap = shown - s_farMaps;
    }
    bool isComplete = true;
    for (u32 index = 0; index < monado::SCENERY_SHADOW_MAPS; index++) {
        const bool isDrawn = index == 0 || isFarNew;
        if (index > 0 && isDrawn && !ml::gpSceneryShadowHost->beginFar()) {
            isComplete = false;
            break;
        }
        MapSize size = kMaps[index];
        if (index > 0 && isDrawn) {
            size.minCaster *= getFarCasterScale();
        }
        const ml::CMat34 view = isDrawn ? makeMapView(toLight, getMapCenter(camera, size), size) : shown->view;
        if (isDrawn) {
            drawMap(scene, view, camera, size, isIndoors);
        }
        if (index > 0 && isDrawn) {
            far.kept.renew(farCenter, toLight);
            far.objects = objects;
            far.isIndoors = isIndoors;
            far.view = view;
            far.isDrawn = true;
        }

        monado::SceneryShadowView::Map& result = shadow.maps[index];
        result.depthRange = 2.0f * size.depth;
        result.pixelSize = size.getPixelSize();
        const ml::CMat34 toMap = view * camera;
        for (int i = 0; i < 4; i++) {
            const f32 middle = i == 3 ? 0.5f : 0.0f;
            result.toShadowMap[0][i] = toMap.m[0][i] * 0.5f / size.radius + middle;
            result.toShadowMap[1][i] = toMap.m[1][i] * -0.5f / size.radius + middle;
            result.toShadowMap[2][i] = toMap.m[2][i] * 0.5f / size.depth + middle;
        }
    }
    const ml::CVec3 inView = scene->getCameraMtxInv(-1)->rotate(ml::CVec3(toLight.x, toLight.y, toLight.z));
    shadow.toLight[0] = inView.x;
    shadow.toLight[1] = inView.y;
    shadow.toLight[2] = inView.z;
    const ml::CVec3 up = scene->getCameraMtxInv(-1)->rotate(ml::CVec3(0.0f, 1.0f, 0.0f));
    shadow.up[0] = up.x;
    shadow.up[1] = up.y;
    shadow.up[2] = up.z;
    if (!isComplete || !ml::gpSceneryShadowHost->end(picture, shadow)) {
        far = FarMap();
    }
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}
