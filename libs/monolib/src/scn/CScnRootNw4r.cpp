#include <types.h>
#include "monolib/scn/CScnItemPool.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnMem.hpp"
#include "monolib/scn/CScnRootNw4r.hpp"
#include "monolib/scn/AmbientOcclusion.hpp"
#include "monolib/scn/ModelLighting.hpp"
#include "monolib/scn/AntiAliasing.hpp"
#include "monolib/scn/PaintedDistance.hpp"
#include "monolib/scn/SoftPicture.hpp"
#include "CScnCameraMan.hpp"
#include "CharacterShadows.hpp"
#include "SceneryLamps.hpp"
#include "SceneryShadows.hpp"
#include "Surroundings.hpp"
#include "Water.hpp"
#include "monolib/mpfsys/MpfMapPart.hpp"
#include "monado/config.hpp"
#include "monado/timings.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/scn/CScnTexWorkMan.hpp"
#include "monolib/scn/CScnBloomView.hpp"
#include "CScnFogMan.hpp"
#include "CScnItemModelNw4r.hpp"
#include "CScnLightMan.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/PlantMarks.hpp"
#include <stdlib.h>
#include <optional>
#include "CScnEnvLgtCtrlResList.hpp"

CScnRootNw4r::CScnRootNw4r(CScn* scn, const ScnInitParam* param) : CScnRoot(scn) {
    mScnRoot = nullptr;
    mBloom = nullptr;
    mFrameDone = 0;
    mRedrawReq = 0;
    mGroupNo = 0;
    mPairCount = 0;
    mQueuedCount = 0;
    mAllocTail = 0;
    mGroup[0].mHandle = mtl::INVALID_HANDLE;
    mGroup[1].mHandle = mtl::INVALID_HANDLE;
    mGroup[2].mHandle = mtl::INVALID_HANDLE;
    mGroup[3].mHandle = mtl::INVALID_HANDLE;

    f32 smallPercent = 20.0f;
    u32 maxScnObj = 200;
    u16 groupMax[10];
    for (u32 i = 0; i < 10; i++) {
        groupMax[i] = 160;
    }

    if (param != nullptr) {
        smallPercent = param->mSmallPercent;
        maxScnObj = param->mMaxScnObj;
        for (u32 i = 0; i < 10; i++) {
            groupMax[i] = param->mGroupMax[i];
        }
    }

    // Size the scene-root buffers from the owning region's size.
    smallPercent *= 0.01f;
    CScnMem* mem = mpScn->mMem;
    s32 memSize = labs((s32)mem->mAllocSize);

    s32 sizeS = ((s32)((f32)memSize * smallPercent) & 0x1F)
                    ? (s32)((f32)memSize * smallPercent) + 0x20 - ((s32)((f32)memSize * smallPercent) & 0x1F)
                    : (s32)((f32)memSize * smallPercent);
    s32 size = memSize - sizeS;
    s32 sizeP = 0;
    if (size >= 0x80000) {
        sizeP = (s32)((f32)size * 0.08f);
        if (sizeP & 0xF) {
            sizeP = sizeP + 0x10 - (sizeP & 0xF);
        }
        size -= sizeP;
    }

    // Four regions of the scene's memory, or MEM2 when it gets none.
    if (smallPercent > 0.0f) {
        mGroup[0].mHandle = mtl::MemManager::create(mem->mAllocId, size - 0x100, "NW4R Mem");
    } else {
        mGroup[0].mHandle = mtl::MemManager::getHandleMEM2();
    }
    mGroup[0].mFuncs.allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mGroup[0].mFuncs.freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    // The owner goes in `heap`, which these allocators do not use otherwise: heapParam1 is too small
    // for a 64-bit pointer.
    mAlloc[0].funcs = &mGroup[0].mFuncs;
    mAlloc[0].heap = (MEMiHeapHead*)this;
    mAlloc[0].heapParam1 = 0;
    mAlloc[0].heapParam2 = mGroup[0].mHandle;

    if (smallPercent > 0.0f) {
        mGroup[1].mHandle = mtl::MemManager::create(mpScn->mMem->mAllocId, sizeP - 0x100, "NW4R Mem(P)");
    } else {
        mGroup[1].mHandle = mtl::MemManager::getHandleMEM2();
    }
    mGroup[1].mFuncs.allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mGroup[1].mFuncs.freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    mAlloc[1].funcs = &mGroup[1].mFuncs;
    mAlloc[1].heap = (MEMiHeapHead*)this;
    mAlloc[1].heapParam1 = 0;
    mAlloc[1].heapParam2 = mGroup[1].mHandle;

    if (smallPercent > 0.0f) {
        mGroup[2].mHandle = mtl::MemManager::create(mpScn->mMem->mAllocId, sizeS - 0x100, "NW4R Mem(S)");
    } else {
        mGroup[2].mHandle = mtl::MemManager::getHandleMEM2();
    }
    mGroup[2].mFuncs.allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mGroup[2].mFuncs.freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    mAlloc[2].funcs = &mGroup[2].mFuncs;
    mAlloc[2].heap = (MEMiHeapHead*)this;
    mAlloc[2].heapParam1 = 0;
    mAlloc[2].heapParam2 = mGroup[2].mHandle;

    if (smallPercent > 0.0f) {
        mGroup[3].mHandle = mtl::MemManager::create(mGroup[2].mHandle, sizeS / 2, "NW4R Mem(A)");
    } else {
        mGroup[3].mHandle = mtl::MemManager::getHandleMEM2();
    }
    mGroup[3].mFuncs.allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mGroup[3].mFuncs.freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    mAlloc[3].funcs = &mGroup[3].mFuncs;
    mAlloc[3].heap = (MEMiHeapHead*)this;
    mAlloc[3].heapParam1 = 0;
    mAlloc[3].heapParam2 = mGroup[3].mHandle;

    // MEM1 and MEM2.
    mFuncs[0].allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mFuncs[0].freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    mAlloc[4].funcs = &mFuncs[0];
    mAlloc[4].heap = (MEMiHeapHead*)this;
    mAlloc[4].heapParam1 = 0;
    mAlloc[4].heapParam2 = mtl::MemManager::getHandleMEM1();

    mFuncs[1].allocFunc = (MEMAllocatorAllocFunc)RootNw4r_AllocBuf;
    mFuncs[1].freeFunc = (MEMAllocatorFreeFunc)RootNw4r_FreeBuf;
    mAlloc[5].funcs = &mFuncs[0];
    mAlloc[5].heap = (MEMiHeapHead*)this;
    mAlloc[5].heapParam1 = 0;
    mAlloc[5].heapParam2 = mtl::MemManager::getHandleMEM2();

    mScnRoot = nw4r::g3d::ScnRoot::Construct(&mAlloc[1], nullptr, 10, maxScnObj, 0x20, 4);

    mBloom = new (getGroupHandle()) CScnBloomView(scn);

    // The draw groups. The object itself gets their callbacks.
    for (u32 i = 0; i < 10; i++) {
        MEMAllocator* alloc = (mGroup[2].mHandle == mtl::INVALID_HANDLE)
                                  ? &mAlloc[0]
                                  : &mAlloc[2];
        nw4r::g3d::ScnGroup* group = nw4r::g3d::ScnGroup::Construct(alloc, nullptr, groupMax[i]);
        mScnRoot->PushBack(group);
        group->SetScnObjCallback(this);
        group->EnableScnObjCallbackTiming(nw4r::g3d::ScnObj::CALLBACK_TIMING_A);
        group->EnableScnObjCallbackExecOp(nw4r::g3d::ScnObj::EXECOP_CALC_WORLD);
    }

}

u32 CScnRootNw4r::getGroupHandle() {
    u32 handle = mGroup[2].mHandle;
    u32 result;
    if (handle != mtl::INVALID_HANDLE) {
        result = handle;
    } else {
        result = getBaseHandle();
    }
    return result;
}

// Destroys what is still in the scene.
CScnRootNw4r::~CScnRootNw4r() {
    while (mScnRoot->Size() != 0) {
        nw4r::g3d::G3dObj::DynamicCast<nw4r::g3d::ScnGroup>(mScnRoot->PopBack())->Destroy();
    }
    mScnRoot->Destroy();

    CScnBloomView* bloom = mBloom;
    mScnRoot = nullptr;
    if (bloom != nullptr) {
        delete bloom;
        mBloom = nullptr;
    }

    if (mGroup[0].mHandle != mtl::MemManager::getHandleMEM2()) {
        mtl::MemManager::erase(mGroup[0].mHandle);
    }
    mGroup[0].mHandle = mtl::INVALID_HANDLE;

    if (mGroup[1].mHandle != mtl::MemManager::getHandleMEM2()) {
        mtl::MemManager::erase(mGroup[1].mHandle);
    }
    mGroup[1].mHandle = mtl::INVALID_HANDLE;

    if (mGroup[3].mHandle != mtl::MemManager::getHandleMEM2()) {
        mtl::MemManager::erase(mGroup[3].mHandle);
    }
    mGroup[3].mHandle = mtl::INVALID_HANDLE;

    if (mGroup[2].mHandle != mtl::MemManager::getHandleMEM2()) {
        mtl::MemManager::erase(mGroup[2].mHandle);
    }
    mGroup[2].mHandle = mtl::INVALID_HANDLE;

}

void CScnRootNw4r::ApplyCamera(CScnItemCamera* cam) {
    nw4r::g3d::Camera camera = mScnRoot->GetCamera(cam->mIndex);
    camera.SetProjectionMtxDirectly((const nw4r::math::MTX44*)&cam->mProjMtx2);
    camera.SetCameraMtxDirectly(*cam->mTransform.mLocalMatInv);

    ml::CRect16* viewport = CDeviceGX::getCacheInstance()->getViewRectGX();
    camera.SetViewport(viewport->mPos.x, viewport->mPos.y, viewport->mSize.x, viewport->mSize.y);

    CGXCache* cache = CDeviceGX::getCacheInstance();
    camera.SetScissor((u32)cache->mScissor.mPos.x, (u32)cache->mScissor.mPos.y,
                      (u32)cache->mScissor.mSize.x, (u32)cache->mScissor.mSize.y);

    mScnRoot->SetCurrentCamera(cam->mIndex);
}

void CScnRootNw4r::unqueueModel(CScnItemModel* model) {
    u32 count = mQueuedCount;
    for (u32 i = 0; i < count; i++) {
        if (mQueuedModels[i] == model) {
            for (u32 j = i; j < mQueuedCount - 1; j++) {
                mQueuedModels[j] = mQueuedModels[j + 1];
            }
            mQueuedCount = mQueuedCount - 1;
            return;
        }
    }
}

// Puts the model into its draw group, or into the queue while the scene takes no models. Returns 1
// unless the group refused it.
s32 CScnRootNw4r::addModel(CScnItemModelNw4r* model) {
    u8 canAdd = mpScn->mCanAddModels;
    if (canAdd == 0) {
        mQueuedModels[mQueuedCount++] = model;
        return 1;
    }

    s16 idx = model->mDrawGroup;
    nw4r::g3d::ScnGroup* group = nw4r::g3d::G3dObj::DynamicCast<nw4r::g3d::ScnGroup>((*getScnRoot())[idx]);

    if (model->mGroup != nullptr) {
        if (group->Insert(group->Size(), model->mGroup)) {
            mAttachCount++;
            return 1;
        }
    } else {
        if (group->Insert(group->Size(), model->mScnMdl)) {
            mAttachCount++;
            return 1;
        }
    }
    return 0;
}

// Takes the model out of its draw group. Returns 1 when it was in there.
s32 CScnRootNw4r::removeModel(CScnItemModelNw4r* model) {
    s16 idx = model->mDrawGroup;
    nw4r::g3d::ScnGroup* group = nw4r::g3d::G3dObj::DynamicCast<nw4r::g3d::ScnGroup>((*getScnRoot())[idx]);

    if (model->mGroup != nullptr) {
        if (group->Remove(model->mGroup)) {
            mAttachCount--;
            return 1;
        }
    } else {
        if (group->Remove(model->mScnMdl)) {
            mAttachCount--;
            return 1;
        }
    }
    return 0;
}

void CScnRootNw4r::UpdateFrame() {
    if (mScnRoot == nullptr) {
        return;
    }

    mGroupNo = 0;
    CScn::setCurrentScene(mpScn);

    nw4r::g3d::AnmScn* anm = mScnRoot->mpAnmScn;
    if (anm != nullptr) {
        anm->SetUpdateRate(mpScn->getFrameDelta());
    }

    mpScn->mLgtCtrl->updateSlots();
    mScnRoot->UpdateFrame();
    mScnRoot->CalcWorld();
    mScnRoot->CalcMaterial();
    CScn::setCurrentScene(nullptr);
    mFrameDone = 1;
}

static ml::DepthView getDepthView(CScn* scene);

// PC version. Fog 0 of the scene that is drawn. Not to be read later: models with light of their own put theirs there.
static monado::DistanceFog s_outdoorFog;

static void readOutdoorFog(nw4r::g3d::ScnRoot* root) {
    s_outdoorFog = {};
    nw4r::g3d::Fog fog = root->GetFog(0);
    if (fog.IsValid()) {
        GXFogType type;
        GXColor color;
        fog.GetFog(&type, &s_outdoorFog.start, &s_outdoorFog.end, nullptr, nullptr, &color);
        s_outdoorFog.type = type;
        s_outdoorFog.color[0] = color.r / 255.0f;
        s_outdoorFog.color[1] = color.g / 255.0f;
        s_outdoorFog.color[2] = color.b / 255.0f;
    }
}

void CScnRootNw4r::DrawFrame() {
    if (mScnRoot == nullptr) {
        return;
    }
    if (mFrameDone == 0) {
        return;
    }

    mpScn->mCamWork->refreshCurrentCamera();

    s32 skip = 0;
    CGXCache* cache = (CGXCache*)CDeviceGX::getCacheInstance();
    if (cache->mScissor.mSize.x <= 0 || cache->mScissor.mSize.y <= 0) {
        skip = 1;
    }
    if (skip != 0) {
        return;
    }

    ICulling* culling = mpScn->mCulling;
    if (culling != nullptr) {
        culling->update(mpScn->findCamera(-1));
    }

    const monado::timings::Scope scope("Scene: drawing the rest"); // PC version

    mpScn->mLgtCtrl->updateFilters();
    mpScn->mLightMan->apply();
    mpScn->mFogMan->applyFog();
    readOutdoorFog(mScnRoot); // PC version
    mpScn->mItemPool->applyAll();

    {
        const monado::timings::Scope preparation("Scene: preparation"); // PC version
        mScnRoot->CalcView();
        mScnRoot->GatherDrawScnObj();
    }

    DrawDispatch(0);
    DrawDispatch(1);
    // PC version
    if (mpScn->mHasDepthEffects && ml::gpHostAntiAlias != nullptr) {
        ml::gpHostAntiAlias(getDepthView(mpScn));
    }

    mpScn->mLgtCtrl->useOutdoorFog();
}

// PC version. How the depth buffer is being drawn.
static ml::DepthView getDepthView(CScn* scene) {
    const auto& projection = scene->findCamera(-1)->mProjMtx2.mtx;
    const ml::CRect16* viewport = CDeviceGX::getCacheInstance()->getViewRectGX();
    ml::DepthView view;
    view.scaleX = projection[0][0];
    view.scaleY = projection[1][1];
    view.depthScale = projection[2][2];
    view.depthOffset = projection[2][3];
    view.x = viewport->mPos.x;
    view.y = viewport->mPos.y;
    view.width = viewport->mSize.x;
    view.height = viewport->mSize.y;
    return view;
}

// PC version. Before anything transparent is drawn, which has no depth of its own.
static void drawAmbientOcclusion(CScn* scene) {
    if (scene->mHasDepthEffects && ml::gpHostDrawAmbientOcclusion != nullptr) {
        ml::gpHostDrawAmbientOcclusion(getDepthView(scene));
    }
}

// PC version
static void drawEnergyLines(CScn* scene) {
    if (scene->mHasDepthEffects && ml::gpHostDrawEnergyLines != nullptr) {
        ml::gpHostDrawEnergyLines(getDepthView(scene));
    }
}

// PC version. After markPlants(), and before the shadows, which stay as they are.
static void softenFarGrass(CScn* scene) {
    if (scene->mHasDepthEffects && ml::gpHostSoftenFarGrass != nullptr && monado::config::getSoftFarGrass() > 0) {
        ml::gpHostSoftenFarGrass(getDepthView(scene));
    }
}

const monado::DistanceFog* ml::getHazeFog(CScn* scene) {
    const bool hasHaze = scene->mHasDepthEffects && ml::gpHostDrawPaintedDistance != nullptr &&
                         monado::config::getPaintedDistance() > 0 && !scene->mLgtCtrl->isIndoor();
    return hasHaze ? &s_outdoorFog : nullptr;
}

// PC version
static void drawPaintedDistance(CScn* scene) {
    if (const monado::DistanceFog* fog = ml::getHazeFog(scene)) {
        ml::gpHostDrawPaintedDistance(getDepthView(scene), *fog);
    }
}

// PC version. For the light of the lamps and the shadows that come next, which find out by the depth buffer what they
// fall on.
static void markPlants(CScn* scene, bool areNeeded) {
    MpfMapPart::markPlants(areNeeded && scene->mHasDepthEffects && monado::config::getBetterGrass());
}

static const char* const SOLID = "Scene: scenery and characters"; // PC version, for its time

// Phase 0 draws the scene, phase 1 redraws it when an item asks for it and applies the bloom.
void CScnRootNw4r::DrawDispatch(int phase) {
    if (phase == 0) {
        mInBloomPass = 0;
        nw4r::g3d::G3dReset();
        if (ml::gpHostSetViewUp != nullptr) { // PC version
            const auto& toWorld = mpScn->getCameraMtx(-1)->mtx;
            ml::gpHostSetViewUp(toWorld[1][0], toWorld[1][1], toWorld[1][2]);
        }
        // Indoors the shadows of the scenery come before the light of the lamps, which reaches into them. The characters
        // have their own light there. Outdoors they are in those shadows too
        const bool hasLamps = scenery_lamps::areOn(mpScn);
        const bool hasEarlyShadows = hasLamps && mpScn->mLgtCtrl->isIndoor();
        std::optional<better_water::OpaquePass> withoutWater(std::in_place, mpScn);
        if (hasLamps) {
            {
                const monado::timings::Scope scope(SOLID);
                mScnRoot->DrawOpa(0, scenery_lamps::PRIORITY_SCENERY);
            }
            const bool areInView = scenery_lamps::find(mpScn, getDepthView(mpScn));
            markPlants(mpScn, areInView || hasEarlyShadows);
            if (areInView) {
                scenery_lamps::takePicture();
            }
            if (hasEarlyShadows) {
                drawSceneryShadows(mpScn, getDepthView(mpScn));
            }
            scenery_lamps::drawCharacterMaps(mpScn);
            scenery_lamps::draw(mpScn, getDepthView(mpScn));
            if (ml::gpPlantMarkHost != nullptr) {
                ml::gpPlantMarkHost->forget();
            }
            const monado::timings::Scope scope(SOLID);
            mScnRoot->DrawOpa(scenery_lamps::PRIORITY_SCENERY + 1, 0xFF);
        } else {
            const monado::timings::Scope scope(SOLID);
            mScnRoot->DrawOpa();
        }
        withoutWater.reset();
        // Again after lamps: characters may stand in front of the plants by now
        markPlants(mpScn, monado::config::getCharacterShadows() == monado::config::CharacterShadows::Real ||
                              (!hasEarlyShadows && hasSceneryShadows(mpScn)) || monado::config::getSoftFarGrass() > 0 ||
                              monado::config::getAmbientOcclusion() > 0);
        softenFarGrass(mpScn);
        drawSurroundings(mpScn); // after the marks, which need the projection of the scene
        drawAmbientOcclusion(mpScn);
        if (!hasEarlyShadows) {
            drawSceneryShadows(mpScn, getDepthView(mpScn));
        }
        drawPaintedDistance(mpScn);
        drawCharacterShadows(mpScn, getDepthView(mpScn));
        MpfMapPart::forgetPlants();
        scenery_lamps::drawShadowMap(mpScn);
        drawEnergyLines(mpScn);
        {
            const monado::timings::Scope scope("Scene: water and see-through things");
            const better_water::Replacement water(mpScn, getDepthView(mpScn));
            mScnRoot->DrawXlu();
        }

        CScnItemList* list = mpScn->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
        CDeviceGX::getCacheInstance()->resetGXStateA();
        CViewRoot::updateViewRoot();

        if (MaruShadowSetupTexturePipe(mpScn) != 0) {
            for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
                CScnItemModel* item = static_cast<CScnItemModel*>(*it);
                if (item->mPolyShadow != nullptr) {
                    item->mPolyShadow->draw(static_cast<CScnItemModelNw4r*>(item));
                }
            }
        }
    } else if (phase == 1) {
        if (!(mBloom->mFlags & CScnBloomView::FLAG_ON)) {
            return;
        }
        mInBloomPass = 1;

        CScnItemList* list = mpScn->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
        // Only the nodes with bloom are shown while the scene is drawn again.
        int pending = mRedrawReq;
        mRedrawReq = 0;
        for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
            pending = (static_cast<CScnItemModel*>(*it)->setBloomNodesOnly(1) | pending) != 0;
        }

        if (pending != 0) {
            mBloom->captureScreen();
            nw4r::g3d::G3dReset();
            mScnRoot->DrawOpa();
            mScnRoot->DrawXlu();
            mBloom->drawBloom();
        } else if (mBloom->mFlags & CScnBloomView::FLAG_BLUR_PASS) {
            mBloom->drawBlurOnly();
        }

        for (CScnItemList::iterator it = list->begin(); it != list->end(); ++it) {
            static_cast<CScnItemModel*>(*it)->setBloomNodesOnly(0);
        }
        mInBloomPass = 0;
    }
}

// Puts the queued models into their draw groups.
void CScnRootNw4r::AttachQueued() {
    for (int i = 0; i < mQueuedCount; i++) {
        addModel(mQueuedModels[i]);
    }
    mQueuedCount = 0;
}

MEMAllocator* CScnRootNw4r::getAlloc() { return &mAlloc[0]; }

MEMAllocator* CScnRootNw4r::getAllocP() { return &mAlloc[1]; }

MEMAllocator* CScnRootNw4r::getAllocS() {
    if (mGroup[2].mHandle == mtl::INVALID_HANDLE) return &mAlloc[0];
    return &mAlloc[2];
}

MEMAllocator* CScnRootNw4r::getAllocA() {
    if (mGroup[3].mHandle == mtl::INVALID_HANDLE) return &mAlloc[0];
    return &mAlloc[3];
}

MEMAllocator* CScnRootNw4r::getAllocMEM2() { return &mAlloc[5]; }

// Falls back to MEM2 when the region is nearly full.
void* RootNw4r_AllocBuf(MEMAllocator* alloc, u32 size) {
    CScnRootNw4r* root = (CScnRootNw4r*)alloc->heap;
    u32 handle = alloc->heapParam2;
    u8 tail = root->mAllocTail;

    if (mtl::MemManager::getMaxAllocSize(handle) < size * 2) {
        handle = mtl::MemManager::getHandleMEM2();
        tail = 1;
    }

    if (tail != 0) {
        return mtl::MemManager::allocate_tail(handle, size, 0x20);
    }
    return mtl::MemManager::allocate_head(handle, size, 0x20);
}

void RootNw4r_FreeBuf(MEMAllocator* alloc, void* p) {
    if (p != nullptr) {
        mtl::MemManager::deallocate(p);
    }
}

void CScnRootNw4r::ExecCallback_CALC_WORLD(nw4r::g3d::ScnObj::Timing timing,
                                           nw4r::g3d::ScnObj* obj, u32 param,
                                           void* info) {
    if (obj != nullptr) {
        obj->IsDerivedFrom(nw4r::g3d::ScnGroup::GetTypeObjStatic());
    }

    for (u32 i = 0; i < mPairCount; i++) {
        if (mRenderPairGroups[i] == mGroupNo) {
            mRenderPairs[i]->cbRenderPair(mpScn, mGroupNo);
        }
    }
    mGroupNo = mGroupNo + 1;
}

void CScnRootNw4r::AddPair(IScnRenderPair* cb, u32 group) {
    mRenderPairs[mPairCount] = cb;
    mRenderPairGroups[mPairCount++] = group;
}

void CScnRootNw4r::RemovePair(IScnRenderPair* cb, s32 group) {
    u32 count = mPairCount;
    for (u32 i = 0; i < count; i++) {
        IScnRenderPair* cur = mRenderPairs[i];
        if (cur == cb && group == mRenderPairGroups[i]) {
            for (u32 j = i; j < mPairCount - 1; j++) {
                mRenderPairs[j] = mRenderPairs[j + 1];
                mRenderPairGroups[j] = mRenderPairGroups[j + 1];
            }
            mPairCount = mPairCount - 1;
            return;
        }
    }
}

CScnBloomView* CScnRootNw4r::getBloom() { return mBloom; }

u32 CScnRootNw4r::getAllocHandle() {
    u32 handle = mGroup[1].mHandle;
    u32 result;
    if (handle != mtl::INVALID_HANDLE) {
        result = handle;
    } else {
        result = getBaseHandle();
    }
    return result;
}
