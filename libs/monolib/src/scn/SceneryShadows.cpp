// PC version. See SceneryShadows.hpp and monolib/scn/CharacterShadows.hpp.

#include <types.h>
#include <algorithm>
#include "SceneryShadows.hpp"
#include "CharacterShadows.hpp"
#include "CLightEnv.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemLight.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnLightMan.hpp"
#include "monado/config.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CharacterShadows.hpp"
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

Vector toVector(const ml::CVec3& v) { return {v.x, v.y, v.z}; }

// Unlike isDrawnInScene, also for what is behind the camera or hidden by something else in the picture
bool isInScene(const CScnItemModel* model) {
    return model->isShown() && !model->mFlags.test(SCN_MODEL_HIDDEN) && !model->mFlags2.test(SCN_MODEL2_SUPPRESSED) &&
           model->mFlags.test(SCN_MODEL_MTX_READY);
}

// Whether it can cast a shadow into the map with that view.
bool isInMap(const CScnItemModel* model, const ml::CMat34& view, const MapSize& size) {
    ml::CVec3 center = model->mBound.mCenter;
    PSMTXMultVec(view.mtx, center, center);
    const f32 radius = model->mBound.mRadius;
    return radius >= size.minCaster && ml::math::abs(center.x) < size.radius + radius &&
           ml::math::abs(center.y) < size.radius + radius && ml::math::abs(center.z) < size.depth + radius;
}

// The brightest directional light that the scenery gets. `strength` is its brightness on a surface that faces it,
// relative to the light in the shade.
bool findSun(const CScn* scene, Vector* toLight, f32* strength) {
    const CLightEnv& env = scene->mLightMan->mLight->mEnv;
    f32 brightest = 0.0f;
    for (u32 i = 0; i < env.mSlotMax[CLightEnv::SLOT_MAP]; i++) {
        const CLight& light = env.mSlotPtrs[CLightEnv::SLOT_MAP][i];
        const f32 brightness = getBrightness(light.mColor.r, light.mColor.g, light.mColor.b) * light.mIntensity;
        if (light.isEnabled() && light.mType == CLight::TYPE_DIRECTIONAL && brightness > brightest) {
            brightest = brightness;
            *toLight = limitSlant(toVector(light.mDir));
        }
    }
    const ml::CCol4& shade = env.mSlotColors[CLightEnv::SLOT_MAP];
    *strength = brightest / std::max(getBrightness(shade.r, shade.g, shade.b), 0.01f);
    return brightest > 0.0f;
}

ml::CMat34 makeMapView(const Vector& toLight, const ml::CMat34& camera, const MapSize& size) {
    const Vector eye = toVector(camera.getTranslation());
    const Vector center = {eye.x - camera.m[0][2] * size.focus, eye.y - camera.m[1][2] * size.focus,
                           eye.z - camera.m[2][2] * size.focus};
    f32 m[3][4];
    makeView(m, toLight, center, size.getPixelSize());
    return ml::CMat34(m[0][0], m[0][1], m[0][2], m[0][3], m[1][0], m[1][1], m[1][2], m[1][3], m[2][0], m[2][1],
                      m[2][2], m[2][3]);
}

void drawMap(CScn* scene, const ml::CMat34& view, const ml::CMat34& camera, const MapSize& size) {
    f32 projection[4][4] = {};
    projection[0][0] = projection[1][1] = 1.0f / size.radius;
    projection[2][2] = -0.5f / size.depth;
    projection[2][3] = -0.5f;
    projection[3][3] = 1.0f;
    GXSetProjection(projection, GX_ORTHOGRAPHIC);
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
    u32 matrix = 0;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* item = static_cast<CScnItemModel*>(*it);
        CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(item);
        // Characters have a shadow of their own, and so does what they carry
        const bool isScenery = item->mPolyShadow == nullptr && !item->mFlags2.test(SCN_MODEL2_CHARACTER) &&
                               !isCarried(item) && isInScene(item) && isInMap(item, view, size);
        if (isScenery && drawForShadow(model, view, matrix, false)) {
            matrix += getMatrixSpace(model);
        }
    }
    CTaskLOD* scenery = CTaskLOD::spInstance;
    if (scenery != nullptr && scenery->mpActiveManager != nullptr) {
        nw4r::g3d::G3dReset();
        nw4r::math::MTX34 lightMtx, cameraMtx;
        PSMTXCopy(camera.mtx, cameraMtx);
        PSMTXInverse(view.mtx, lightMtx);
        scenery->mpActiveManager->drawShadowCasters(lightMtx, cameraMtx, {size.radius, size.depth, size.minCaster});
    }
}

} // namespace

void drawSceneryShadows(CScn* scene, const ml::DepthView& picture) {
    const int map = monado::maps::s_current;
    if (!scene->mHasDepthEffects || ml::gpSceneryShadowHost == nullptr || !monado::config::getSceneryShadows(map) ||
        (scene->mLgtCtrl->isIndoor() && !monado::config::areSceneryShadowsForced(map))) {
        return;
    }
    Vector toLight;
    f32 strength;
    if (!findSun(scene, &toLight, &strength)) {
        return;
    }
    const ml::CMat34& camera = *scene->getCameraMtx(-1);
    monado::SceneryShadowView shadow;
    shadow.strength = strength;
    if (!ml::gpSceneryShadowHost->beginNear()) {
        return;
    }
    bool isComplete = true;
    for (u32 index = 0; index < monado::SCENERY_SHADOW_MAPS; index++) {
        if (index > 0 && !ml::gpSceneryShadowHost->beginFar()) {
            isComplete = false;
            break;
        }
        const MapSize& size = kMaps[index];
        const ml::CMat34 view = makeMapView(toLight, camera, size);
        drawMap(scene, view, camera, size);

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
    if (isComplete) {
        ml::gpSceneryShadowHost->end(picture, shadow);
    }
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}
