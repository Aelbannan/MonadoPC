// PC version. See CharacterShadows.hpp and monolib/scn/CharacterShadows.hpp.

#include <types.h>
#include "CharacterShadows.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "SceneryLamps.hpp"
#include "monado/arachnophobia_g3d.hpp"
#include "monado/config.hpp"
#include "monado/friendly_slime.hpp"
#include "monado/timings.hpp"
#include "monolib/scn/CharacterShadows.hpp"
#include "monolib/scn/CharacterShadowsMath.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/PicturePair.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnMaruShadowNw4r.hpp"
#include "CurvedModels.hpp"
#include <nw4r/g3d/g3d_calcview.h>
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

using namespace character_shadows;

namespace {

const f32 kMapRadius = 12.0f; // half the width of the shadow maps, in the units of the game
const f32 kMapDepth = 24.0f;  // half of what they cover along the light
const f32 kPixelSize = 2.0f * kMapRadius / monado::SHADOW_MAP_SIZE;
const f32 kMaxDistance = 40.0f; // from the camera to the closest character

// The matrices of all models of one shadow map. GX reads them only when the map is done. From the heap of the
// game: the host does not know how large other arrays are.
const u32 kMaxMatrices = 2048;
struct Matrices {
    nw4r::math::MTX34 positions[kMaxMatrices];
    nw4r::math::MTX34 textures[kMaxMatrices];
    nw4r::math::MTX33 normals[kMaxMatrices];
};
Matrices* sMatrices = nullptr;

// What is in the shadow maps
struct DrawnModel {
    CScnItemModelNw4r* model;
    u32 caster;
};
const u32 kMaxModels = 128;
DrawnModel sModels[kMaxModels];
u32 sModelCount;
f32 sRealShares[monado::MAX_SHADOW_CASTERS];

// How the maps lay in the last frame, from which they move on smoothly
struct {
    Vector eye;
    Vector toLight;
    f32 focus; // distance from the camera
    bool valid;
} sLasts[CSplitScreen::COUNT]; // of each half of a split screen

Vector toVector(const ml::CVec3& v) { return {v.x, v.y, v.z}; }

ml::CMat34 toMatrix(const f32 (&m)[3][4]) {
    return ml::CMat34(m[0][0], m[0][1], m[0][2], m[0][3], m[1][0], m[1][1], m[1][2], m[1][3], m[2][0], m[2][1],
                      m[2][2], m[2][3]);
}

} // namespace

// Allocates them the first time.
static bool hasMatrices() {
    if (sMatrices == nullptr) {
        sMatrices = static_cast<Matrices*>(
            mtl::MemManager::allocate_tail(mtl::MemManager::getHandleMEM2(), sizeof(Matrices), 0x20));
    }
    return sMatrices != nullptr;
}

// Unlike by G3dProc, neither the model nor its callbacks notice.
bool drawFromView(CScnItemModelNw4r* model, const ml::CMat34& view, u32 firstMatrix, ViewUse use) {
    nw4r::g3d::ScnMdl* mdl = model->mScnMdl;
    const monado::config::ArachnophobiaMode arachnoMode =
        monado::arachnophobia::getActiveMode(mdl->GetResMdl().GetName());
    if (arachnoMode == monado::config::ArachnophobiaMode::FriendlySlime) {
        nw4r::math::MTX34 camera;
        PSMTXCopy(view.mtx, camera.m);
        return drawSlime(model, camera, use == ViewUse::REFLECTION ? monado::friendly_slime::Pass::COLOR
                                                                   : monado::friendly_slime::Pass::DEPTH);
    }
    if (!hasMatrices() || firstMatrix + getMatrixSpace(model) > kMaxMatrices) {
        return false;
    }
    nw4r::math::MTX34* positions = &sMatrices->positions[firstMatrix];
    const nw4r::math::MTX34* wldMtx = mdl->GetWldMtxArray();
    const u32* wldAttr = mdl->GetWldMtxAttribArray();
    nw4r::math::MTX34 hiddenLegMtx[monado::arachnophobia::kMaxTempMatrices];
    u32 hiddenLegAttr[monado::arachnophobia::kMaxTempMatrices];
    if (arachnoMode == monado::config::ArachnophobiaMode::HideLegs &&
        monado::arachnophobia::prepareHiddenLegMatrices(mdl->GetResMdl(), wldMtx, wldAttr, mdl->GetByteCodeMix(),
                                                        hiddenLegMtx, hiddenLegAttr)) {
        wldMtx = hiddenLegMtx;
        wldAttr = hiddenLegAttr;
    }
    nw4r::math::MTX33* normals = &sMatrices->normals[firstMatrix];
    nw4r::math::MTX34* textures = mdl->GetViewTexMtxArray() != nullptr ? &sMatrices->textures[firstMatrix] : nullptr;
    nw4r::g3d::CalcView(positions, normals, wldMtx, wldAttr, mdl->GetNumViewMtx(),
                        view, mdl->GetResMdl(), textures);
    curved_models::prepare(model->mParent, model, false);
    nw4r::g3d::DrawResMdlDirectly(mdl->GetResMdl(), positions, normals, textures, mdl->GetByteCodeDrawOpa(),
                                  use != ViewUse::OPAQUE_SHADOW ? mdl->GetByteCodeDrawXlu() : nullptr,
                                  &mdl->GetDrawResMdlReplacement(), mdl->GetDrawMode());
    return true;
}

// GX reads the matrices in blocks of the cache.
u32 getMatrixSpace(const CScnItemModelNw4r* model) {
    const nw4r::g3d::ScnMdl* mdl = model->mScnMdl;
    if (monado::arachnophobia::isReplacementMode(monado::arachnophobia::getActiveMode(mdl->GetResMdl().GetName()))) {
        return 0; // what is drawn in its place has matrices of its own
    }
    return (mdl->GetNumViewMtx() + 7) & ~7u;
}

namespace {

void drawMap(const f32 (&view)[3][4]) {
    f32 projection[4][4] = {};
    projection[0][0] = projection[1][1] = 1.0f / kMapRadius;
    projection[2][2] = -0.5f / kMapDepth;
    projection[2][3] = -0.5f;
    projection[3][3] = 1.0f;
    GXSetProjection(projection, GX_ORTHOGRAPHIC);
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
    const nw4r::g3d::ScopedShapeCull shapeCull(projection);
    const nw4r::g3d::ScopedDepthOnlyShadow depthOnly;
    const ml::CMat34 viewMtx = toMatrix(view);
    u32 matrix = 0;
    for (u32 i = 0; i < sModelCount; i++) {
        drawFromView(sModels[i].model, viewMtx, matrix, ViewUse::SHADOW);
        matrix += getMatrixSpace(sModels[i].model);
    }
}

} // namespace

// Whether the scene draws it. A hidden model is only taken out of its draw group, and keeps its old matrices.
bool isDrawnInScene(const CScnItemModel* model) {
    return model->isDrawn() && !model->mFlags.test(SCN_MODEL_TAKEN_OUT) && model->mFlags.test(SCN_MODEL_MTX_READY);
}

void forEachCarried(const CScnItemModel* model, const std::function<void(CScnItemModel*)>& function) {
    // The arrays can have empty places
    const auto visit = [&](CScnItemModel* carried) {
        if (carried != nullptr) {
            function(carried);
        }
    };
    visit(model->mCoupled);
    for (CScnItemModel* attached : model->mAttached) {
        visit(attached);
    }
    for (CScnItemModel* linked : model->mNodeLinked) {
        visit(linked);
    }
}

namespace {

bool isAdded(const CScnItemModel* model) {
    for (u32 i = 0; i < sModelCount; i++) {
        if (sModels[i].model == model) {
            return true;
        }
    }
    return false;
}

// With what it carries. `radius` becomes that of a sphere around `center` with all of it.
void addTree(CScnItemModel* item, u32 caster, const Vector& center, f32& radius, u32& matrixCount) {
    if (!isDrawnInScene(item) || isAdded(item)) {
        return;
    }
    CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(item);
    const u32 space = getMatrixSpace(model);
    if (sModelCount == kMaxModels || matrixCount + space > kMaxMatrices) {
        return;
    }
    matrixCount += space;
    sModels[sModelCount++] = {model, caster};
    radius = std::max(radius, getDistance(toVector(item->mBound.mCenter), center) + item->mBound.mRadius);
    forEachCarried(item, [&](CScnItemModel* carried) { addTree(carried, caster, center, radius, matrixCount); });
}

bool castsShadow(const CScnItemModel* model) {
    return model->mPolyShadow != nullptr && isDrawnInScene(model) &&
           static_cast<const CScnMaruShadowNw4r*>(model->mPolyShadow)->isActive();
}

} // namespace

// Whether another model carries it. Unlike isLinked(), not for a model that another one is coupled to.
bool isCarried(const CScnItemModel* model) {
    return model->mNodeOwner != nullptr || model->mFlags.test(SCN_MODEL_ATTACHED) ||
           model->mFlags2.test(SCN_MODEL2_COUPLED_TO_OWNER);
}

ml::CVec3 getFeet(const CScnItemModel* model) {
    // Of a model that is put together from two, only the inner one moves
    const ml::CVec3& root = const_cast<CScnItemModel*>(model)->getTransform()->mPrevPos;
    if (model->mFlags.test(SCN_MODEL_CULLED)) {
        return root;
    }
    const f32 x = model->mPos.x - root.x, z = model->mPos.z - root.z, radius = model->mBound.mRadius;
    // An animation can take the model far away from its root, as in cutscenes
    const bool isAtRoot = x * x + z * z < 4.0f * radius * radius;
    return ml::CVec3(model->mPos.x, isAtRoot ? root.y : model->mPos.y - 1.5f * radius, model->mPos.z);
}

static f32 getLightBrightness(const CLight& light) { return getBrightness(light.mColor.r, light.mColor.g, light.mColor.b); }

Vector getShadowDirection(const CScn* scene, const CLight& light) {
    // The moving sun has a limit of its own, below which other lights can be
    const f32 rise = scene->mLgtCtrl->isSunMoving() ? 0.3f : 0.7f;
    return limitSlant({light.mDir.x, light.mDir.y, light.mDir.z}, rise);
}

bool findShadowLight(const CScnItemModel* model, Vector* toLight, f32* brightestOut) {
    const CScnEnvLgtData& env = model->mEnvLight;
    f32 brightest = 0.0f;
    for (int i = 0; i < 8 && env.mLights[i].isEnabled(); i++) {
        const CLight& light = env.mLights[i];
        const f32 brightness = getLightBrightness(light);
        if (light.mType == CLight::TYPE_DIRECTIONAL && brightness > brightest) {
            brightest = brightness;
            *toLight = getShadowDirection(model->getParent(), light);
        }
    }
    if (brightestOut != nullptr) {
        *brightestOut = brightest;
    }
    return brightest > 0.0f;
}

namespace {

// How much of the shadow is left next to a lamp: only the stronger light has one, but it changes slowly.
f32 getShareNextToLamp(const CScnItemModel* model) {
    const f32 lamp = scenery_lamps::getShadowLampLight(model->mBound.mCenter);
    if (lamp <= 0.0f) {
        return 1.0f;
    }
    Vector unused;
    f32 light = 0.0f;
    findShadowLight(model, &unused, &light);
    const f32 t = std::clamp((light / std::max(light + lamp, 0.001f) - 0.35f) / 0.3f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// How much of the model's brightness is from directional lights that come from about there.
f32 getLightShare(const CScnItemModel* model, const Vector& toLight) {
    const CScnEnvLgtData& env = model->mEnvLight;
    f32 fromThere = 0.0f;
    f32 sum = getBrightness(env.mColor.x, env.mColor.y, env.mColor.z);
    for (int i = 0; i < 8 && env.mLights[i].isEnabled(); i++) {
        const CLight& light = env.mLights[i];
        const f32 brightness = getLightBrightness(light);
        sum += brightness;
        if (light.mType == CLight::TYPE_DIRECTIONAL && dot(getShadowDirection(model->getParent(), light), toLight) > 0.9f) {
            fromThere += brightness;
        }
    }
    return sum > 0.0f ? fromThere / sum : 0.0f;
}

} // namespace

f32 getRealShadowShare(const CScnItemModel* model) {
    for (u32 i = 0; i < sModelCount; i++) {
        if (sModels[i].model == model) {
            return sRealShares[sModels[i].caster];
        }
    }
    return 0.0f;
}

void drawCharacterShadows(CScn* scene, const ml::DepthView& picture) {
    const monado::timings::Scope scope("Scene: shadow maps");
    auto& last = sLasts[CSplitScreen::getViewer()];
    sModelCount = 0;
    if (!scene->mHasDepthEffects || ml::gpShadowMapHost == nullptr ||
        monado::config::getCharacterShadows() != monado::config::CharacterShadows::Real) {
        last.valid = false;
        return;
    }

    // Who casts one, from the closest to the camera on
    struct Candidate {
        CScnItemModel* model;
        f32 distance;
    };
    const auto isCloser = [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; };
    const u32 kMaxCandidates = 64;
    Candidate candidates[kMaxCandidates];
    u32 candidateCount = 0;
    const ml::CMat34& camera = *scene->getCameraMtx(-1);
    const Vector eye = toVector(camera.getTranslation());
    const Vector ahead = {-camera.m[0][2], -camera.m[1][2], -camera.m[2][2]};
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        const f32 distance = getDistance(toVector(model->mBound.mCenter), eye);
        Vector unused;
        // Without such a light there is no direction for a shadow, and the round one stays
        if (distance >= kMaxDistance + kMapRadius || !castsShadow(model) || !findShadowLight(model, &unused)) {
            continue;
        }
        if (candidateCount < kMaxCandidates) {
            candidates[candidateCount++] = {model, distance};
            continue;
        }
        Candidate* farthest = std::max_element(candidates, candidates + candidateCount, isCloser);
        if (distance < farthest->distance) {
            *farthest = {model, distance};
        }
    }
    std::sort(candidates, candidates + candidateCount, [&](const Candidate& a, const Candidate& b) {
        // What is carried comes after what may carry it
        const bool carriedA = isCarried(a.model), carriedB = isCarried(b.model);
        return carriedA != carriedB ? carriedB : isCloser(a, b);
    });
    if (candidateCount == 0 || candidates[0].distance > kMaxDistance) {
        last.valid = false;
        return;
    }

    // Where the maps are, and from where the light comes. Not smoothly after a cut of the camera
    Vector light;
    findShadowLight(candidates[0].model, &light);
    const bool isSecond = ml::picture_pair::isSecond();
    const bool isCut = !last.valid || (!isSecond && getDistance(eye, last.eye) > 3.0f);
    // As fast at 60 pictures a second
    const f32 speed = isCut ? 1.0f : isSecond ? 0.0f : 0.1f;
    const Vector& old = last.toLight;
    last.toLight = normalize({old.x + (light.x - old.x) * speed, old.y + (light.y - old.y) * speed,
                               old.z + (light.z - old.z) * speed});
    last.focus += (candidates[0].distance - last.focus) * speed;
    if (!isSecond || isCut) {
        last.eye = eye;
    }
    last.valid = true;
    const Vector toLight = last.toLight;
    const Vector center = {eye.x + ahead.x * last.focus, eye.y + ahead.y * last.focus,
                           eye.z + ahead.z * last.focus};

    monado::ShadowView shadow;
    shadow.depthRange = 2.0f * kMapDepth;
    const f32 sunShare = scene->mLgtCtrl->getSunShare();
    // The first map looks towards the light
    f32 farView[3][4];
    makeView(farView, {-toLight.x, -toLight.y, -toLight.z}, center, kPixelSize);

    u32 casterCount = 0;
    u32 matrixCount = 0;
    for (u32 i = 0; i < candidateCount && casterCount < monado::MAX_SHADOW_CASTERS; i++) {
        CScnItemModel* model = candidates[i].model;
        const Vector middle = toVector(model->mBound.mCenter);
        const f32 distance = getDistance(middle, center);
        if (isAdded(model) || getRealShare(distance, model->mBound.mRadius, kMapRadius) == 0.0f) {
            continue;
        }
        const u32 oldModelCount = sModelCount, oldMatrixCount = matrixCount;
        f32 radius = 0.0f;
        addTree(model, casterCount, middle, radius, matrixCount);
        const f32 realShare = getRealShare(distance, radius, kMapRadius);
        if (sModelCount == oldModelCount || realShare == 0.0f) {
            sModelCount = oldModelCount;
            matrixCount = oldMatrixCount;
            continue;
        }
        sRealShares[casterCount] = realShare;
        const CScnEnvLgtData& env = model->mEnvLight;
        // Not mFade of the round shadow: the game hides that in high grass and water, where a flat one looks wrong
        const f32 opacity =
            realShare * std::clamp(1.0f - model->getTransparency(), 0.0f, 1.0f) * getShareNextToLamp(model);
        monado::ShadowCaster& caster = shadow.casters[casterCount++];
        const auto project = [&](int row) {
            return dot({farView[row][0], farView[row][1], farView[row][2]}, middle) + farView[row][3];
        };
        caster.x = project(0) * 0.5f / kMapRadius + 0.5f;
        caster.y = project(1) * -0.5f / kMapRadius + 0.5f;
        caster.radius = radius * 0.5f / kMapRadius;
        caster.opacity = opacity * sunShare * getSunlight(getBrightness(env.mTint.x, env.mTint.y, env.mTint.z));
        caster.lightShare = opacity * getLightShare(model, toLight);
        // From its head to its feet along the light, and some more for a jump
        caster.reach = 2.0f * radius / toLight.y + 1.0f;
    }
    shadow.casterCount = casterCount;
    if (casterCount == 0) {
        return;
    }
    if (!hasMatrices() || !ml::gpShadowMapHost->beginFar()) {
        sModelCount = 0;
        return;
    }

    drawMap(farView);
    if (ml::gpShadowMapHost->beginNear()) {
        f32 nearView[3][4];
        for (int i = 0; i < 4; i++) {
            nearView[0][i] = farView[0][i];
            nearView[1][i] = -farView[1][i];
            nearView[2][i] = -farView[2][i];
        }
        drawMap(nearView);

        const ml::CMat34 toMap = toMatrix(farView) * camera;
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
        const ml::CVec3 up = scene->getCameraMtxInv(-1)->rotate(ml::CVec3(0.0f, 1.0f, 0.0f));
        shadow.up[0] = up.x;
        shadow.up[1] = up.y;
        shadow.up[2] = up.z;
        ml::gpShadowMapHost->end(picture, shadow);
    } else {
        sModelCount = 0;
    }
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}
