// PC version. See SplitScreen.hpp.

#include "monolib/scn/SplitScreen.hpp"

#include "CScnCameraMan.hpp"
#include "CScnEnvLgtCtrlResList.hpp"
#include "CScnItemModel.hpp"
#include "monolib/core/CView.hpp"
#include "monolib/core/CViewRoot.hpp"
#include "monolib/device/CDeviceGX.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScnRoot.hpp"
#include "monolib/scn/DisplayMotion.hpp"
#include "monolib/scn/IScnRender.hpp"
#include <revolution/GX.h>

namespace {

CScnItemList* getModels(CScn* scene) {
    return scene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
}

// Makes a camera the current one, with the shape of the area that is set now.
void useCamera(CScn* scene, int id) {
    scene->mCamWork->mCamId = id;
    CScnItemCamera* camera = scene->findCamera(id);
    camera->apply();
    camera->rebuild(); // for CamMan_ProjectToScreen
}

} // namespace

void CSplitScreen::setActive(bool isActive) {
    static bool s_hasRoom = false;
    sIsActive = isActive && (s_hasRoom || ml::gpHostReserveDrawBuffers == nullptr);
    if (isActive && !s_hasRoom && ml::gpHostReserveDrawBuffers != nullptr) {
        // From the next picture on: the host has already begun this one
        ml::gpHostReserveDrawBuffers(COUNT);
        s_hasRoom = true;
    }
}

// The scenes of the menus show their models as always. Only that of the field has the depth effects.
bool CSplitScreen::isSplit(const CScn* scene) {
    return sIsActive && scene->mHasDepthEffects != 0;
}

// It stays the current one until the next picture, so that the menus place themselves by it.
void CSplitScreen::useSecondCamera(CScn* scene) {
    if (!sIsSecondFull || scene->mHasDepthEffects == 0) {
        return;
    }
    const CScnItemCamera* first = scene->findCamera(0);
    CScnItemCamera* second = scene->findCamera(SECOND_CAMERA);
    second->mNearZ = first->mNearZ;
    second->mFarZ = first->mFarZ;
    useCamera(scene, SECOND_CAMERA);
    scene->mLgtCtrl->useView(1);
}

void CSplitScreen::drawHalf(CScn* scene) {
    // Each half finds out anew which models it shows
    for (CScnItemList::iterator it = getModels(scene)->begin(); it != getModels(scene)->end(); ++it) {
        static_cast<CScnItemModel*>(*it)->mFlags2.reset(SCN_MODEL2_CULL_TESTED);
    }
    if (scene->mModelDrawEnabled != 0) {
        scene->mRoot->DrawFrame();
    }
    for (int i = 0; i < scene->mRenderCBCount; i++) {
        if (scene->mRenderCBs[i].cb->isInWorld()) {
            scene->mRenderCBs[i].draw(scene);
        }
    }
    // GX reads the matrices of the models from memory that the next half overwrites
    GXDrawDone();
}

void CSplitScreen::drawInHalf(CScn* scene, CView* view) {
    const ml::CRect16 full = view->getScreenRect();
    const s16 half = full.mSize.x / COUNT;
    const ml::CRect16 area(full.mPos.x + scene->mHalf * half, full.mPos.y, half, full.mSize.y);
    const s16 width = full.mSize.x * scene->mHalfScale;
    const s16 height = full.mSize.y * scene->mHalfScale;
    const int camera = scene->mCamWork->mCamId;

    display_motion::endCamera(); // useCamera puts it where the game has it
    sIsDrawing = true;
    sRect.set(area.mPos.x + (half - width) / 2, area.mPos.y + (full.mSize.y - height) / 2, width, height);
    CViewRoot::pushScissorRects(sRect, area, ml::CRect16(0, 0, width, height));
    useCamera(scene, camera);
    display_motion::beginCamera(scene);
    scene->mRoot->DrawFrame();
    display_motion::endCamera();
    CDeviceGX::getCacheInstance()->resetGXStateA();
    CViewRoot::popScissorRects();
    sIsDrawing = false;
    useCamera(scene, camera);
}

void CSplitScreen::draw(CScn* scene, CView* view) {
    const ml::CRect16 full = view->getScreenRect();
    const s16 width = full.mSize.x / COUNT;
    CScnItemCamera* first = scene->findCamera(0);
    CScnItemCamera* second = scene->findCamera(SECOND_CAMERA);
    second->mNearZ = first->mNearZ;
    second->mFarZ = first->mFarZ;

    // A second picture must leave the culling as it was at the update, see CScnItemModelNw4r::updateCulled
    const bool keepsCulling = display_motion::isActive() && ml::picture_pair::isSecond();
    for (CScnItemList::iterator it = getModels(scene)->begin(); it != getModels(scene)->end(); ++it) {
        CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        model->mFlags2.set(SCN_MODEL2_WAS_CULLED, model->mFlags.test(SCN_MODEL_CULLED));
    }

    sIsDrawing = true;
    for (sHalf = 0; sHalf < COUNT; sHalf++) {
        const ButtonScope buttons(sHalf);
        sRect.set(full.mPos.x + sHalf * width, full.mPos.y, width, full.mSize.y);
        CViewRoot::pushScissorRects(sRect, sRect, ml::CRect16(0, 0, width, full.mSize.y));
        useCamera(scene, sHalf == 0 ? 0 : SECOND_CAMERA);
        scene->mLgtCtrl->useView(sHalf);
        display_motion::beginCamera(scene); // useCamera puts it where the game has it
        drawHalf(scene);
        display_motion::endCamera();
        if (sHalf == 0) {
            for (CScnItemList::iterator it = getModels(scene)->begin(); it != getModels(scene)->end(); ++it) {
                CScnItemModel* model = static_cast<CScnItemModel*>(*it);
                model->mFlags2.set(SCN_MODEL2_IN_LEFT_HALF, !model->mFlags.test(SCN_MODEL_CULLED));
            }
        }
        CDeviceGX::getCacheInstance()->resetGXStateA();
        CViewRoot::popScissorRects();
    }
    sIsDrawing = false;
    sHalf = 0;

    // The game lets models rest that are not on the screen
    for (CScnItemList::iterator it = getModels(scene)->begin(); it != getModels(scene)->end(); ++it) {
        CScnItemModel* model = static_cast<CScnItemModel*>(*it);
        const bool isCulled = model->mFlags.test(SCN_MODEL_CULLED);
        const bool wanted = keepsCulling ? model->mFlags2.test(SCN_MODEL2_WAS_CULLED)
                                         : isCulled && !model->mFlags2.test(SCN_MODEL2_IN_LEFT_HALF);
        if (isCulled != wanted) {
            model->mFlags.set(SCN_MODEL_CULLED, wanted);
            model->updateNodeVisibility(1);
        }
    }
    useCamera(scene, 0);
}
