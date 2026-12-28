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

const f32 kMapRadius = 45.0f; // half the width of the shadow map, in the units of the game
const f32 kMapDepth = 150.0f; // half of what it covers along the light: cliffs far above cast shadows too
const f32 kPixelSize = 2.0f * kMapRadius / monado::SHADOW_MAP_SIZE;
const f32 kFocus = 30.0f; // from the camera to the middle of the map

Vector toVector(const ml::CVec3& v) { return {v.x, v.y, v.z}; }

// Unlike isDrawnInScene, also for what is behind the camera or hidden by something else in the picture
bool isInScene(const CScnItemModel* model) {
    return model->isShown() && !model->mFlags.test(SCN_MODEL_HIDDEN) && !model->mFlags2.test(SCN_MODEL2_SUPPRESSED) &&
           model->mFlags.test(SCN_MODEL_MTX_READY);
}

// Whether it can cast a shadow into the map with that view.
bool isInMap(const CScnItemModel* model, const ml::CMat34& view) {
    ml::CVec3 center = model->mBound.mCenter;
    PSMTXMultVec(view.mtx, center, center);
    const f32 radius = model->mBound.mRadius;
    return ml::math::abs(center.x) < kMapRadius + radius && ml::math::abs(center.y) < kMapRadius + radius &&
           ml::math::abs(center.z) < kMapDepth + radius;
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

} // namespace

void drawSceneryShadows(CScn* scene, const ml::DepthView& picture) {
    const int map = monado::maps::s_current;
    if (!scene->mHasDepthEffects || ml::gpSceneryShadowHost == nullptr || !monado::config::getSceneryShadows(map) ||
        (scene->mLgtCtrl->isIndoor() && !monado::config::areSceneryShadowsForced(map))) {
        return;
    }
    const ml::CMat34& camera = *scene->getCameraMtx(-1);
    const Vector eye = toVector(camera.getTranslation());
    Vector toLight;
    f32 strength;
    if (!findSun(scene, &toLight, &strength)) {
        return;
    }
    const Vector center = {eye.x - camera.m[0][2] * kFocus, eye.y - camera.m[1][2] * kFocus,
                           eye.z - camera.m[2][2] * kFocus};
    f32 rows[3][4];
    makeView(rows, toLight, center, kPixelSize);
    const ml::CMat34 view(rows[0][0], rows[0][1], rows[0][2], rows[0][3], rows[1][0], rows[1][1], rows[1][2],
                          rows[1][3], rows[2][0], rows[2][1], rows[2][2], rows[2][3]);
    if (!ml::gpSceneryShadowHost->begin()) {
        return;
    }

    f32 projection[4][4] = {};
    projection[0][0] = projection[1][1] = 1.0f / kMapRadius;
    projection[2][2] = -0.5f / kMapDepth;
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
                               !isCarried(item) && isInScene(item) && isInMap(item, view);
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
        scenery->mpActiveManager->drawShadowCasters(lightMtx, cameraMtx, {kMapRadius, kMapDepth});
    }

    monado::SceneryShadowView shadow;
    shadow.depthRange = 2.0f * kMapDepth;
    shadow.strength = strength;
    const ml::CMat34 toMap = view * camera;
    for (int i = 0; i < 4; i++) {
        const f32 middle = i == 3 ? 0.5f : 0.0f;
        shadow.toShadowMap[0][i] = toMap.m[0][i] * 0.5f / kMapRadius + middle;
        shadow.toShadowMap[1][i] = toMap.m[1][i] * -0.5f / kMapRadius + middle;
        shadow.toShadowMap[2][i] = toMap.m[2][i] * 0.5f / kMapDepth + middle;
    }
    const ml::CVec3 inView = scene->getCameraMtxInv(-1)->rotate(ml::CVec3(toLight.x, toLight.y, toLight.z));
    shadow.toLight[0] = inView.x;
    shadow.toLight[1] = inView.y;
    shadow.toLight[2] = inView.z;
    ml::gpSceneryShadowHost->end(picture, shadow);
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}
