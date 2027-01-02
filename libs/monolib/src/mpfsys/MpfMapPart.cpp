// Owner of the map part files of one field map: loads them, keeps their draw buffer
// and queues the draw callback.
#include "monolib/mpfsys/MpfMapPart.hpp"
#include "monolib/mpfsys/MpfDrawState.hpp"
#include "monolib/mpfsys/GrassScale.hpp"
#include "monolib/mpfsys/MpfLayerDrawer.hpp"
#include "monolib/mpfsys/MPFDrawDisplayList.hpp"
#include "monolib/math/CVec3.hpp"
#include "monolib/scn/CScnRootNw4r.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/device/CDeviceGX.hpp"
#include "monolib/scn/PlantMarks.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/util/MemManager.hpp"
#include <algorithm>
#include <cstring>
#include <vector>
#include <nw4r/math.h>
#include <nw4r/g3d/g3d_obj.h>
#include <nw4r/g3d/g3d_scnobj.h>
#include <nw4r/g3d/g3d_scnproc.h>
#include <nw4r/g3d/res/g3d_resfile.h>
#include <revolution/GX.h>
#include "monolib/core/CView.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "../scn/SceneryLamps.hpp"

MPFDrawSlot* MpfMapPart::spSharedBuffer;

// The Wii's sizes of the two parts of the draw buffer.
static const u32 SLOT_SIZE = 0x96000;
static const u32 LIST_SIZE = 0x64000;

// Draw buffer for more grass than on the Wii, which MEM1 has no room for. Null while sGrassScale is the Wii's. Like
// the shared one it is for one map at a time.
static MPFDrawSlot* sGrassBuffer;
static void* sGrassMemory; // what malloc returned for it
static mpfsys::GrassScale sLastWantedScale;

// PC version: the plants of the right half of a split screen, swapped in while it is drawn. For one map at a time.
static struct {
    MpfMapPart* owner;
    MpfFileHeader* desc;
    mpfsys::GrassScale scale;
    void* memory;
    MPFDrawSlot* slots;
    u8* drawCfg;
    u32* marks;
    Vec viewPos[16];
    s16 itemIndex;
    u8 dirty;
} sSecond;

static void swapSecond(MpfMapPart* part) {
    std::swap(part->mSlots, sSecond.slots);
    std::swap(part->mDrawCfg, sSecond.drawCfg);
    std::swap(part->mMarks, sSecond.marks);
    std::swap(part->mDrawState.mItemViewPos, sSecond.viewPos);
    std::swap(part->mDrawState.mItemIndex, sSecond.itemIndex);
    std::swap(part->mDrawState.mDirty, sSecond.dirty);
}

// Makes it anew the next time.
static void forgetSecond() {
    if (sSecond.drawCfg != nullptr) {
        mpfsys::MPFDrawDisplayList::releaseCfg((const MPFDrawCfg*)sSecond.drawCfg);
    }
    if (sSecond.memory != nullptr) {
        // Aurora still reads the last frame's lists, on its own thread.
        GXDrawDone();
        std::free(sSecond.memory);
    }
    sSecond.memory = nullptr;
    sSecond.drawCfg = nullptr;
    sSecond.owner = nullptr;
}

static bool prepareSecond(MpfMapPart* part) {
    if (sSecond.owner == part && sSecond.desc == part->mDesc && sSecond.scale == mpfsys::sGrassScale) {
        return true;
    }
    forgetSecond();
    const u32 slotSize = mpfsys::sGrassScale.scaleSlotSize(SLOT_SIZE);
    const u32 listSize = mpfsys::sGrassScale.scaleListSize(LIST_SIZE);
    sSecond.memory = std::malloc(slotSize + listSize + 0x1F);
    if (sSecond.memory == nullptr) {
        return false;
    }
    sSecond.owner = part;
    sSecond.desc = part->mDesc;
    sSecond.scale = mpfsys::sGrassScale;
    sSecond.slots = (MPFDrawSlot*)ROUND_UP((uintptr_t)sSecond.memory, 0x20);
    memset(sSecond.slots, 0, offsetof(MPFDrawSlot, sprites));
    const u32 markSize = ((part->mDesc->layerCount << 8) + 1) << 2;
    sSecond.slots->size = slotSize - markSize;
    sSecond.marks = (u32*)((u8*)sSecond.slots + (slotSize - markSize));
    sSecond.marks[0] = 0x80;
    sSecond.drawCfg = (u8*)sSecond.slots + slotSize;
    part->mDrawState.initDisplayLists(part->mDesc, (MPFDrawCfg*)sSecond.drawCfg, listSize);
    for (Vec& pos : sSecond.viewPos) {
        pos.x = pos.y = pos.z = -100000.0f;
    }
    sSecond.itemIndex = 0;
    sSecond.dirty = 1;
    return true;
}

// Replaces the buffer and sGrassScale. Without the memory it stays at the Wii's amount.
static void setGrassScale(const mpfsys::GrassScale& scale) {
    if (sGrassMemory != nullptr) {
        // Aurora still reads the last frame's lists, on its own thread.
        GXDrawDone();
        std::free(sGrassMemory);
    }
    sGrassMemory = nullptr;
    sGrassBuffer = nullptr;
    sLastWantedScale = scale;
    mpfsys::sGrassScale = mpfsys::GrassScale();
    if (!scale.isVanilla()) {
        sGrassMemory = std::malloc(scale.scaleSlotSize(SLOT_SIZE) + scale.scaleListSize(LIST_SIZE) + 0x1F);
        if (sGrassMemory != nullptr) {
            sGrassBuffer = (MPFDrawSlot*)ROUND_UP((uintptr_t)sGrassMemory, 0x20);
            mpfsys::sGrassScale = scale;
        }
    }
}

// Attaches a map part file and adds its draw callback to the scene.
int MpfMapPart::attach(MpfFileHeader* desc, CScn* cscn, CView* view) {
    clear();
    if (mDrawState.tryAttach(
            desc, &mResFile, cscn, view)) {
        mDesc = desc;
        mFlags = FLAG_LOADED | FLAG_VISIBLE | FLAG_PLACE;
        allocBuffer(SLOT_SIZE, LIST_SIZE);
        if (!mSlots) {
            clear();
        }
        mDrawState.setNearFade(4.0);
        u32 size;
        nw4r::g3d::ScnProc* proc = nw4r::g3d::ScnProc::Construct(
            getScnAllocP(cscn), &size,
            &MpfMapPart::drawCallback, true, true, 0);
        mScnProc = proc;
        proc->SetUserData(this);
        proc->SetPriorityDrawOpa(scenery_lamps::PRIORITY_SCENERY);
        nw4r::g3d::ScnObj* procCopy = mScnProc;
        nw4r::g3d::ScnGroup* group = getScnGroupChild(cscn, 8);
        group->PushBack(procCopy);
        return 1;
    }
    return 0;
}

// Moves the swinging parts while the map is visible.
void MpfMapPart::update(ml::CMat34* viewMtx) {
    u32 flags = mFlags;
    if ((flags & FLAG_LOADED) == 0) return;
    if ((flags & FLAG_VISIBLE) == 0) return;
    mDrawState.update();
}

void MpfMapPart::freeSlots() {
    if (mFlags & FLAG_OWN_SLOTS) {
        operator delete(mSlots);
        mFlags &= ~FLAG_OWN_SLOTS;
    }
    mSlots = nullptr;
}

// Lays the draw buffer out: `slotSize` bytes of slots, with the mark lists at their end, and `listSize` bytes of
// display lists. Both are the Wii's sizes. Without the memory mSlots stays null.
void MpfMapPart::allocBuffer(u32 slotSize, u32 listSize) {
    freeSlots();
    if (sGrassBuffer != nullptr) {
        slotSize = mpfsys::sGrassScale.scaleSlotSize(slotSize);
        listSize = mpfsys::sGrassScale.scaleListSize(listSize);
        mSlots = sGrassBuffer;
    } else if (spSharedBuffer) {
        mSlots = spSharedBuffer;
    } else {
        mSlots = (MPFDrawSlot*)::operator new[](
            slotSize + listSize, mtl::MemManager::getHandleMEM1(), 0x20);
        if (mSlots) {
            mFlags |= FLAG_OWN_SLOTS;
        }
    }
    if (!mSlots) {
        mFlags &= ~FLAG_BUFFER;
    } else {
        mFlags |= FLAG_BUFFER;
        memset(mSlots, 0, offsetof(MPFDrawSlot, sprites));
        // The size word, then for every layer a list of 128 words and one for its fading elements.
        u32 markSize = ((mDesc->layerCount << 8) + 1) << 2;
        mSlots->size = slotSize - markSize;
        mMarks = (u32*)((u8*)mSlots + (slotSize - markSize));
        mMarks[0] = 0x80;
        mDrawCfg = (u8*)mSlots + slotSize;
        mDrawState.initDisplayLists(mDesc, (MPFDrawCfg*)mDrawCfg, listSize);
    }
}

void MpfMapPart::updateGrassScale() {
    const mpfsys::GrassScale wanted = mpfsys::getWantedGrassScale();
    // While the billboards stay where they are, nothing would fill the new buffer.
    if (wanted == sLastWantedScale || (mFlags & FLAG_PLACE) == 0) return;
    // Aurora still reads the last frame's lists, on its own thread, whichever buffer they are in.
    GXDrawDone();
    freeSlots();
    setGrassScale(wanted);
    forgetSecond();
    allocBuffer(SLOT_SIZE, LIST_SIZE);
    mDrawState.forgetViewpoints();
    mDrawState.markDirty();
}

void MpfMapPart::setTimeScale(float value) {
    mDrawState.mTimeScale = value;
}

void MpfMapPart::setWind(int wind) {
    mDrawState.setWind(wind);
}

void MpfMapPart::showPart(int index) {
    mDrawState.showPart(index);
}

void MpfMapPart::hidePart(int index) {
    mDrawState.hidePart(index);
}

void MpfMapPart::detach() { clear(); }

void MpfMapPart::markDirty() {
    sSecond.dirty = 1; // PC version
    mDrawState.markDirty();
}

// PC version. Removes the scattered plants and places them again, with the colors that their ground has now.
void MpfMapPart::replant() {
    if (!(mFlags & FLAG_BUFFER)) {
        return;
    }
    // One free block again, as in allocBuffer
    forgetSecond();
    const u32 size = (u8*)mMarks - (u8*)mSlots;
    memset(mSlots, 0, offsetof(MPFDrawSlot, sprites));
    mSlots->size = size;
    mDrawState.forgetViewpoints();
    mDrawState.markDirty();
}

void MpfMapPart::clear() {
    mPos = ml::CVec3::zero;
    mDesc = nullptr;
    forgetSecond(); // PC version
    if (mDrawCfg != nullptr) {
        mpfsys::MPFDrawDisplayList::releaseCfg((const MPFDrawCfg*)mDrawCfg);
    }
    if (mFlags & FLAG_LOADED) {
        mResFile.Terminate();
    }
    freeSlots();
    mFlags = 0;
    if (mScnProc != nullptr) {
        nw4r::g3d::ScnGroup* group = getScnGroupChild(mDrawState.mScene, 8);
        if (group->Size() != 0) {
            group->Remove(mScnProc);
            mScnProc->Destroy();
        }
        mScnProc = nullptr;
    }
}

// PC version: those that the opaque pass of the current scene has drawn, for markPlants.
static std::vector<MpfMapPart*> sDrawnParts;

// Draw callback of the scene node.
void MpfMapPart::drawCallback(
    nw4r::g3d::ScnProc* proc, bool opa) {
    CView* view;
    CScnItemCamera* cam;
    MpfMapPart* part =
        (MpfMapPart*)proc->GetUserData();
    if ((part->mFlags & FLAG_LOADED) == 0) return;
    if ((part->mFlags & FLAG_VISIBLE) == 0) return;
    if (getScnRootPtr(part->mDrawState.mScene)->mInBloomPass != 0) return;
    view = CView::getCurrentView();
    cam = CScn::getCurrentScene()->findViewCamera(view);
    sMpfsysDrawState = &part->mDrawState;
    if (opa) {
        part->updateGrassScale();
    }
    if (!part->mSlots) return;
    const bool isSecond = CSplitScreen::getHalf() != 0 && prepareSecond(part);
    if (isSecond) { // PC version
        swapSecond(part);
    }
    if (opa) {
        part->mDrawState.updateBillboards(
            part->mDesc,
            part->mSlots, part->mDrawCfg, (part->mFlags & FLAG_PLACE) != 0);
        f32 f = cam->mFovY;
        MpfLayerDrawer::getInstance()->mpfDrawLayerOpa(
            part->mDesc, part->mSlots,
            part->mDrawCfg, part->mMarks, &part->mResFile,
            cam->mTransform.mLocalMat, part->mFlags & FLAG_GREY, f);
        sDrawnParts.push_back(part);
    } else {
        f32 f = cam->mFovY;
        MpfLayerDrawer::getInstance()->mpfDrawLayerXlu(
            part->mDesc, part->mSlots,
            part->mDrawCfg, part->mMarks, &part->mResFile,
            cam->mTransform.mLocalMat, part->mFlags & FLAG_GREY, f);
    }
    if (isSecond) {
        swapSecond(part);
    }
}

void MpfMapPart::markPlants(bool areNeeded) {
    if (areNeeded && !sDrawnParts.empty() && ml::gpPlantMarkHost != nullptr && ml::gpPlantMarkHost->begin()) {
        // Only the alpha, which needs a format that has it
        nw4r::g3d::G3DState::Invalidate();
        GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);
        GXSetColorUpdate(GX_FALSE);
        GXSetAlphaUpdate(GX_TRUE);
        GXSetDstAlpha(GX_TRUE, ml::getPlantMarkAlpha());
        const CScnItemCamera* camera = CScn::getCurrentScene()->findViewCamera(CView::getCurrentView());
        const bool isSecondHalf = CSplitScreen::getHalf() != 0;
        for (MpfMapPart* part : sDrawnParts) {
            const bool isSecond = isSecondHalf && prepareSecond(part);
            if (isSecond) {
                swapSecond(part);
            }
            sMpfsysDrawState = &part->mDrawState;
            MpfLayerDrawer::getInstance()->drawPlantMarks(part->mDesc, part->mSlots, part->mDrawCfg, part->mMarks,
                                                         &part->mResFile, camera->mTransform.mLocalMat, camera->mFovY);
            if (isSecond) {
                swapSecond(part);
            }
        }
        GXSetDstAlpha(GX_FALSE, 0);
        GXSetColorUpdate(GX_TRUE);
        GXSetPixelFmt(CDeviceGX::getPixelFormat(), GX_ZC_LINEAR);
        nw4r::g3d::G3DState::Invalidate();
        ml::gpPlantMarkHost->end();
    }
}

void MpfMapPart::forgetPlants() {
    sDrawnParts.clear();
    MpfLayerDrawer::clearPlantMarkCache();
    mpfsys::MPFDrawDisplayList::advanceScatterFrame();
    if (ml::gpPlantMarkHost != nullptr) {
        ml::gpPlantMarkHost->forget();
    }
}

// Creates the draw buffer that all maps share.
void MpfMapPart::createSharedBuffer() {
    if (spSharedBuffer) {
        if (spSharedBuffer) {
            operator delete(spSharedBuffer);
            spSharedBuffer = nullptr;
        }
    }
    spSharedBuffer = (MPFDrawSlot*)::operator new[](
        0xFA000, mtl::MemManager::getHandleMEM1(), 0x20);
}

void MpfMapPart::destroySharedBuffer() {
    if (spSharedBuffer) {
        delete spSharedBuffer;
    }
    spSharedBuffer = nullptr;
    setGrassScale(mpfsys::GrassScale());
}
