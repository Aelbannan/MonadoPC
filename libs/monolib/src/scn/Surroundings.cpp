// PC version. See Surroundings.hpp and monolib/scn/Surroundings.hpp.

#include <types.h>
#include <cmath>
#include "Surroundings.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CharacterShadows.hpp"
#include "SceneryShadows.hpp"
#include "monado/config.hpp"
#include "monado/maps.hpp"
#include "monolib/lod/CTaskLOD.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/scn/Surroundings.hpp"
#include <nw4r/g3d/g3d_draw.h>
#include <nw4r/g3d/g3d_init.h>

using namespace character_shadows;

namespace {

constexpr f32 FARTHEST_MODEL = 80.0f; // from the camera, in meters
constexpr f32 NEW_PLACE = 15.0f;      // so far from the last one, the old picture is of no use
constexpr f32 NEAR = 0.3f, FAR = 20000.0f;
constexpr f32 SMALLEST = 1.0f; // radius: smaller things are lost in the blur

struct Side {
    f32 right[3], up[3], ahead[3];
};
constexpr Side SIDES[ml::SURROUNDINGS_SIDES] = {
    {{0, 0, 1}, {0, 1, 0}, {1, 0, 0}},   {{0, 0, -1}, {0, 1, 0}, {-1, 0, 0}}, {{-1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
    {{-1, 0, 0}, {0, 0, 1}, {0, -1, 0}}, {{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}},  {{1, 0, 0}, {0, 1, 0}, {0, 0, -1}},
};

int s_side = 0;
bool s_hasPlace = false;
bool s_isDrawn = false; // in this picture, by either half of a split screen
int s_map = -1;
ml::CVec3 s_place;

f32 getDistance(const ml::CVec3& a, const ml::CVec3& b) {
    const ml::CVec3 way(a.x - b.x, a.y - b.y, a.z - b.z);
    return std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
}

const CScnItemModel* findClosestMetal(CScn* scene, const ml::CVec3& eye) {
    const CScnItemModel* closest = nullptr;
    f32 least = FARTHEST_MODEL;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        const CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        if (!model->mFlags2.test(SCN_MODEL2_METAL) || isCarried(model) || !isInScene(model)) {
            continue;
        }
        const f32 distance = getDistance(model->mBound.mCenter, eye) - model->mBound.mRadius;
        if (distance < least) {
            least = distance;
            closest = model;
        }
    }
    return closest;
}

void drawSide(CScn* scene, const Side& side, const ml::CVec3& eye) {
    const f32* rows[3] = {side.right, side.up, side.ahead};
    ml::CMat34 view;
    for (int row = 0; row < 3; row++) {
        const f32 sign = row == 2 ? -1.0f : 1.0f; // a camera looks along -z
        for (int i = 0; i < 3; i++) {
            view.m[row][i] = sign * rows[row][i];
        }
        view.m[row][3] = -(view.m[row][0] * eye.x + view.m[row][1] * eye.y + view.m[row][2] * eye.z);
    }
    f32 projection[4][4] = {};
    projection[0][0] = projection[1][1] = 1.0f;
    projection[2][2] = -NEAR / (FAR - NEAR);
    projection[2][3] = -FAR * NEAR / (FAR - NEAR);
    projection[3][2] = -1.0f;
    GXSetProjection(projection, GX_PERSPECTIVE);

    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
    const nw4r::g3d::ScopedShapeCull shapeCull(projection);
    const LOD::LODManager::ShadowRange range = {0.0f, FAR, SMALLEST, 1.0f, 1.0f};
    u32 matrix = 0;
    CScnItemList* list = scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
        CScnItemModel* item = static_cast<CScnItemModel*>(*it);
        // Characters have a shadow of their own. They would have to be drawn from inside of the model itself
        if (item->mPolyShadow != nullptr || item->mFlags2.test(SCN_MODEL2_CHARACTER) || isCarried(item) ||
            !isInScene(item)) {
            continue;
        }
        ml::CVec3 center = item->mBound.mCenter;
        PSMTXMultVec(view.mtx, center, center);
        CScnItemModelNw4r* model = static_cast<CScnItemModelNw4r*>(item);
        if (range.contains(center, item->mBound.mRadius) && drawFromView(model, view, matrix, ViewUse::REFLECTION)) {
            matrix += getMatrixSpace(model);
        }
    }
    if (CTaskLOD::spInstance != nullptr && CTaskLOD::spInstance->mpActiveManager != nullptr) {
        nw4r::g3d::G3dReset();
        nw4r::math::MTX34 viewMtx, cameraMtx;
        PSMTXInverse(view.mtx, viewMtx);
        PSMTXCopy(scene->getCameraMtx(-1)->mtx, cameraMtx);
        CTaskLOD::spInstance->mpActiveManager->drawShadowCasters(viewMtx, cameraMtx, range);
    }
    GXInvalidateVtxCache();
    nw4r::g3d::G3dReset();
}

} // namespace

void drawSurroundings(CScn* scene) {
    if (ml::gpHostShowSurroundings == nullptr) {
        return;
    }
    const ml::CMat34& camera = *scene->getCameraMtx(-1);
    const CScnItemModel* model = scene->mHasDepthEffects && monado::config::getMetalShine() > 0
                                     ? findClosestMetal(scene, camera.getTranslation())
                                     : nullptr;
    if (!CSplitScreen::isDrawing() || CSplitScreen::getHalf() == 0) {
        // Without a side in the last picture the others may be of another time, and those of another map are of no use
        const int map = monado::maps::s_current;
        s_hasPlace = s_hasPlace && s_isDrawn && map == s_map;
        s_map = map;
        s_isDrawn = false;
    }
    if (model == nullptr) {
        ml::gpHostShowSurroundings(nullptr);
        return;
    }
    // Both halves of a split screen show the same surroundings: those of the first one, if it sees metal
    if (!s_isDrawn) {
        const ml::CVec3 place = model->mBound.mCenter;
        const bool isNew = !s_hasPlace || getDistance(place, s_place) > NEW_PLACE;
        scene->mLgtCtrl->loadSceneLights(); // the last model may have had its own
        if (isNew) {
            bool allDrawn = true;
            for (int side = 0; side < ml::SURROUNDINGS_SIDES; side++) {
                if (!ml::gpHostBeginSurroundings(side, side == 0)) {
                    allDrawn = false;
                    break;
                }
                drawSide(scene, SIDES[side], place);
                if (!ml::gpHostEndSurroundings()) {
                    allDrawn = false;
                    break;
                }
            }
            if (allDrawn) {
                s_side = ml::SURROUNDINGS_SIDES - 1;
                s_place = place;
                s_hasPlace = true;
                s_isDrawn = true;
            }
        } else {
            s_side = (s_side + 1) % ml::SURROUNDINGS_SIDES;
            if (ml::gpHostBeginSurroundings(s_side, false)) {
                drawSide(scene, SIDES[s_side], place);
                if (ml::gpHostEndSurroundings()) {
                    s_place = place;
                    s_hasPlace = true;
                    s_isDrawn = true;
                }
            }
        }
    }
    f32 toWorld[3][3];
    for (int row = 0; row < 3; row++) {
        for (int i = 0; i < 3; i++) {
            toWorld[row][i] = camera.m[row][i];
        }
    }
    ml::gpHostShowSurroundings(toWorld);
}
