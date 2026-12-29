// Map LOD manager: which elements of a map are drawn, how they are animated, and
// the models that are placed as elements.

#include "nw4r_g3d.mch"
#include <types.h>
#include "monolib/lod/LODManager.hpp"
#include "monolib/scn/ModelLighting.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "LODElemDraw.hpp"
#include "LODObjectDraw.hpp"
#include "monolib/lod/LODGXState.hpp"
#include "monolib/coli/ColiQueryState.hpp"   // OSSetGQR5, Coli_GetWorkArea
#include "monolib/scn/ScnColi.hpp"
#include "monolib/core/CView.hpp"           // CView::getCurrentView
#include "nw4r/g3d/g3d_obj.h"               // nw4r::g3d::G3dObj::Destroy
#include <string.h>                         // strlen / strcpy
#include <algorithm>
#include <utility>
#include <vector>
#include <math.h>                           // tan
#include "monolib/util/MemManager.hpp"      // mtl::MemManager::deallocate
#include "monolib/math/Random.hpp"          // ml::math::mtRand
#include "monolib/math/Utility.hpp"         // ml::degToRad / ml::sin
#include "monolib/device/CDeviceFile.hpp"   // CDeviceFile::cancel
#include <nw4r/g3d/g3d_scnobj.h>            // nw4r::g3d::ScnGroup (Remove at vtable+0x3C)
#include "monolib/work/CEventFile.hpp"   // CEventFile (global) - file-event record
#include <nw4r/g3d/res/g3d_resfile.h>       // nw4r::g3d::ResFile::Init
#include <nw4r/g3d/res/g3d_resmdl.h>        // nw4r::g3d::ResMdl texture-palette queries
#include <nw4r/g3d/g3d_scnmdl.h>           // nw4r::g3d::ScnMdl::Construct
#include <nw4r/math/math_types.h>           // nw4r::math::MTX34
#include <nw4r/math/math_triangular.h>      // SinFIdx / CosFIdx
#include <nw4r/g3d/g3d_scnproc.h>           // nw4r::g3d::ScnProc::Construct
#include <revolution/MTX.h>                 // PSMTXConcat
#include <revolution/GX.h>                  // GXInitLightColor / GXLoadLightObjImm
#include <nw4r/db/db_assert.h>              // nw4r::db::Panic
#include "monolib/scn/CScnColiHandle.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScnRootNw4r.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScn.hpp"           // CScn::mItemPool (scene pool walk)
#include "../scn/CScnItemModelNw4r.hpp"
#include "monolib/scn/CScnItemPool.hpp"
#include "../scn/CScnLightMan.hpp"
#include "../scn/CScnItemLight.hpp"
#include "../scn/SceneryLamps.hpp"
#include "monado/config.hpp"
#include "monolib/lod/MapDistance.hpp"
#include "monolib/work/PicturePair.hpp"

using LOD::LODBlockSlot;
using LOD::LODLightGroup;
using LOD::LODG3dMgr;
using LOD::LODModelSlot;

// name-guess: ends a list of linked elements
u32 sLodLinkSentinel[2] = {0x0000FFFF, 0x00000000};
// name-guess: frames an LODAnimDesc element takes to fade in and out
f32 sLodAnimFadeFrames = 90.0f;

// name-guess: longest fade between two groups (LODElem::mGroupFrame)
enum { GROUP_FADE_FRAMES = 90 };

LOD::LODManager::LODManager() : mResFile(nullptr) {
    clear();
}

LOD::LODManager::~LODManager() {
    nw4r::g3d::ScnGroup* group;
    if (mOpaProc != nullptr) {
        group = getScnGroupChild(mScene, 7);
        if (!group->Empty()) {
            group->Remove(mOpaProc);
        }
        mOpaProc->Destroy();
        mOpaProc = nullptr;
    }
    if (mXluProc != nullptr) {
        group = getScnGroupChild(mScene, 8);
        if (!group->Empty()) {
            group->Remove(mXluProc);
        }
        mXluProc->Destroy();
        mXluProc = nullptr;
    }
    mScene = nullptr;
    mFile = nullptr;
    mG3dMgr.removeFromScene(nullptr);
    mG3dMgr.destroyAllG3dObjects();
    mMemMan.releaseAll();
    mFlags &= FLAG_PALETTE_MODEL;
}

// Sets up everything that is made from the file.
void LOD::LODManager::setupFile(LODFileHeader* file) {
    mBoxes = nullptr;
    if (mOpaProc != nullptr) {
        nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 7);
        if (group->Size() != 0) {
            group->Remove(mOpaProc);
        }
        mOpaProc->Destroy();
        mOpaProc = nullptr;
    }
    if (mXluProc != nullptr) {
        nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 8);
        if (group->Size() != 0) {
            group->Remove(mXluProc);
        }
        mXluProc->Destroy();
        mXluProc = nullptr;
    }

    mOpaProc = nullptr;
    mXluProc = nullptr;
    mTexPlttInfos = nullptr;
    mActiveHead = nullptr;
    mActiveTail = nullptr;
    mFileChains[2] = nullptr;
    mFileChains[1] = nullptr;
    mFileChains[0] = nullptr;
    mBlockChains[2] = nullptr;
    mBlockChains[1] = nullptr;
    mBlockChains[0] = nullptr;
    mFile = file;
    LOD::LODMemMan::convertFile(file);

    mElemDescs = file->getData<LODElemDesc>(file->mElemOffset);
    mTypes = file->getData<LODTypeDesc>(file->mTypeOffset);
    mColiRecords = file->getData<LODColiRecord>(file->mColiOffset);

    if (file->mMdlFileOffset != 0) {
        mG3dMgr.setup(file->getData<nw4r::g3d::ResFileData>(file->mMdlFileOffset), mScene);
    } else {
        mG3dMgr.setup(nullptr, mScene);
    }

    u32 animCount = 0;
    if (file->mAnimDescCount != 0) {
        mAnimIndices = mFile->getData<monado::be_u16>(file->mAnimOffset);
        // The descriptors follow the indices, 4-aligned.
        u32 indexCount = file->mElemCount;
        if (indexCount & 1) {
            indexCount++;
        }
        mAnimDescs = (LODAnimDesc*)(mAnimIndices + indexCount);
        mAnimDescCount = file->mAnimDescCount;

        LODAnimDesc* d = mAnimDescs;
        for (int i = 0; i < file->mAnimDescCount; i++, d++) {
            animCount += d->mElemCount;
        }
    } else {
        mAnimDescs = nullptr;
        mAnimIndices = nullptr;
        mAnimDescCount = 0;
    }

    u32 texNameCount = 0;
    if (file->mFlags & LODFileHeader::FLAG_TEX_NAMES) {
        texNameCount = mFile->getData<LODTexNameGroup>(file->mTexNameOffset)->mCount;
        mFlags = (mFlags | FLAG_TEX_NAMES) & ~FLAG_TEX_NAMES_FOUND;
    } else {
        mFlags &= ~(FLAG_TEX_NAMES_FOUND | FLAG_TEX_NAMES);
    }

    mMemMan.allocTables(
        file->mElemCount, file->mTypeCount, animCount, texNameCount,
        &mElems, &mTypeChains, &mAnims, &mTexPlttInfos);
    mMemMan.setupPool(file->mElemCount, file->mTypeCount, file->mSize);

    LODElemDesc* e = mElemDescs;
    LODElem* rec = mElems;
    for (int i = 0; i < file->mElemCount; i++, rec++, e++) {
        rec->mIndex = i;
        rec->mFrame = 0.0f;
        rec->mFlags = 0;
        rec->mNearAlpha = 0xFF;
        rec->mAlpha = 0xFF;
        rec->mGroup = 0;
        rec->mPrevGroup = 0;
        rec->mEndFrame = e->mFrameCount;
        if (e->mFlags & LODElemDesc::FLAG_NO_LOOP) {
            rec->mFlags |= LODElem::FLAG_NO_LOOP;
        }
        if (e->mFlags & LODElemDesc::FLAG_HAS_GROUPS) {
            rec->mFlags |= LODElem::FLAG_HAS_GROUPS;
        }
        if (e->mFlags & LODElemDesc::FLAG_HAS_COLI) {
            if (mColiRecords[e->mColiIndex].mFlags & (LODColiRecord::FLAG_MOVES | LODColiRecord::FLAG_VISIBILITY)) {
                CScnColiHandle* p = getScnHandle();
                rec->mMoverEntry = p->findMover(e->mId);
            }
        }
        rec->mNextActive = (u16)sLodLinkSentinel[0];
        if (e->mFrameCount == 0) {
            rec->mFlags |= LODElem::FLAG_STOPPED;
        } else {
            if (mActiveHead == nullptr) {
                mActiveHead = rec;
            } else {
                mActiveTail->mNextActive = i;
            }
            mActiveTail = rec;
            rec->mFlags |= LODElem::FLAG_ACTIVE;
        }
    }

    // Start the moving elements at a random place of their cycle.
    if (mAnimDescCount != 0) {
        LODAnimDesc* d = mAnimDescs;
        LODAnimElem* o = mAnims;
        for (int di = 0; di < mAnimDescCount; di++, d++) {
            int n1000 = (int)d->mPeriod * 1000;
            for (int j = 0; j < d->mElemCount; j++, o++) {
                if (d->mFlags & LODAnimDesc::FLAG_RANDOM_START) {
                    o->mTime = 0.001f * ml::math::mtRand(n1000);
                    o->mSpeed = 1.2f - 0.004 * ml::math::mtRand(100);
                } else {
                    o->mTime = 0.0f;
                    o->mSpeed = 1.0f;
                }
            }
        }
    }

    mElemCount = file->mElemCount;

    if (file->mHasTexFile != 0) {
        mResFile = nw4r::g3d::ResFile(mFile->getData<void>(file->mTexFileOffset));
        mResFile.Init();
    }

    u32 size;
    mOpaProc = nw4r::g3d::ScnProc::Construct(
        getScnAllocP(mScene), &size,
        &LOD::LODManager::drawOpaqueProc,
        true, false, 0);
    mXluProc = nw4r::g3d::ScnProc::Construct(
        getScnAllocP(mScene), &size,
        &LOD::LODManager::drawTranslucentProc,
        false, true, 0);
    mOpaProc->SetUserData(this);
    mOpaProc->SetPriorityDrawOpa(scenery_lamps::PRIORITY_SCENERY);
    mXluProc->SetUserData(this);

    getScnGroupChild(mScene, 6)->PushBack(mOpaProc);
    getScnGroupChild(mScene, 8)->PushBack(mXluProc);

    mSwing.reset();

    mPlaySpeed = 1.0f;
    mTypeFlags = 0;
    mWeatherAlphas[2] = 0.0f;
    mWeatherAlphas[1] = 0.0f;
    mWeatherAlphas[0] = 0.0f;
    mWeather = 0;
    mFlags |= FLAG_DRAW | FLAG_READY;
    mFileSerial++; // PC version
}

// Shows another file.
bool LOD::LODManager::openFile(LODFileHeader* file, CScn* scene) {
    mShortened.clear(); // PC version
    mBoxes = nullptr;
    if (mFlags & FLAG_READY) {
        if (mOpaProc != nullptr) {
            nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 7);
            if (!group->Empty()) {
                group->Remove(mOpaProc);
            }
            mOpaProc->Destroy();
            mOpaProc = nullptr;
        }
        if (mXluProc != nullptr) {
            nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 8);
            if (!group->Empty()) {
                group->Remove(mXluProc);
            }
            mXluProc->Destroy();
            mXluProc = nullptr;
        }
        mG3dMgr.removeFromScene(mScene);
        mMemMan.closeFile();
        mScene = nullptr;
        mFile = nullptr;
        mFlags = (mFlags & ~(FLAG_DRAW | FLAG_READY | FLAG_UPDATED | FLAG_TEX_NAMES_FOUND | FLAG_TEX_NAMES)) | FLAG_CLOSED;
    }
    mFile = nullptr;
    mOpaProc = nullptr;
    mXluProc = nullptr;
    mTexPlttInfos = nullptr;
    mWeatherFadeSpeed = 1.0f;
    mFileChains[2] = nullptr;
    mFileChains[1] = nullptr;
    mFileChains[0] = nullptr;
    mBlockChains[2] = nullptr;
    mBlockChains[1] = nullptr;
    mBlockChains[0] = nullptr;
    u32 flags = mFlags | FLAG_ENABLED;
    mScene = scene;
    mFlags = flags;
    mMemMan.setFileGiven();
    setupFile(file);
    return true;
}

void LOD::LODManager::clear() {
    f32 one, zero;
    zero = 0.0f;
    one = 1.0f;
    mElems = nullptr;
    mBoxes = nullptr;
    mAnims = nullptr;
    mElemCount = 0;
    mFile = nullptr;
    mOpaProc = nullptr;
    mXluProc = nullptr;
    mPaletteModel = nullptr;
    mFlags = 0;
    mHour = 9;
    mMinute = 0;
    mSecond = 0;
    mWeatherAlphas[2] = zero;
    mWeatherAlphas[1] = zero;
    mWeatherAlphas[0] = zero;
    mWeather = 0;
    mPlaySpeed = one;
    mColiLeadFrames = one;
    mAnimDescCount = 0;
    mWeatherFadeSpeed = one;
}
void LOD::LODManager::releaseAll() {
    mFileSerial++; // PC version
    mShortened.clear();
    mBoxes = nullptr;
    mScene = nullptr;
    mFile = nullptr;
    mG3dMgr.removeFromScene(nullptr);
    mG3dMgr.destroyAllG3dObjects();
    mMemMan.releaseAll();
    mFlags &= FLAG_PALETTE_MODEL;
}

// Stops drawing. With `forgetFile` the path of the file is forgotten too.
void LOD::LODManager::closeFile(int forgetFile) {
    mFileSerial++; // PC version
    mShortened.clear();
    mBoxes = nullptr; // for drawShadowCasters, like in setupFile
    if (mOpaProc) {
        nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 7);
        if (group->Size() != 0) {
            group->Remove(mOpaProc);
        }
        mOpaProc->Destroy();
        mOpaProc = nullptr;
    }
    if (mXluProc) {
        nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 8);
        if (group->Size() != 0) {
            group->Remove(mXluProc);
        }
        mXluProc->Destroy();
        mXluProc = nullptr;
    }
    mG3dMgr.removeFromScene(mScene);
    mMemMan.closeFile();
    if (forgetFile) {
        mMemMan.forgetFile();
    }
    mScene = nullptr;
    mFile = nullptr;
    mFlags = (mFlags & ~(FLAG_DRAW | FLAG_READY | FLAG_UPDATED | FLAG_TEX_NAMES_FOUND | FLAG_TEX_NAMES)) | FLAG_CLOSED;
}

// Per frame: loads, animates the elements and moves the swinging points. After a
// change of the file one frame passes before the old models are destroyed.
void LOD::LODManager::update() {
    u32 flags = mFlags;
    if (!(flags & FLAG_ENABLED)) return;
    mFlags = flags & ~FLAG_UPDATED;
    mDrawFlags = 0;
    u32 newFlags = flags & ~FLAG_UPDATED;
    if (flags & (FLAG_CLOSED | FLAG_DESTROY_MODELS)) {
        if (newFlags & FLAG_DESTROY_MODELS) {
            mFlags = newFlags & ~FLAG_DESTROY_MODELS;
            mG3dMgr.destroyAllG3dObjects();
        }
        u32 g = mFlags;
        if (!(g & FLAG_CLOSED)) return;
        mFlags = (g & ~FLAG_CLOSED) | FLAG_DESTROY_MODELS;
        return;
    }
    mMemMan.updateLoading();
    if (!(mFlags & FLAG_READY)) {
        if (mMemMan.getFlags() & LODMemMan::FLAG_LOADED) {
            setupFile(mMemMan.getData());
        } else {
            return;
        }
    }
    mFrameStep = mPlaySpeed * mScene->getFrameDelta();
    if (!(mFlags & FLAG_PAUSED)) {
        mFlags |= FLAG_UPDATED;
        LODFileHeader* file = mFile;
        LOD::LODCurve::setTables(file->getCurves());
        LodTypeDescs = mTypes;
        LodFile = mFile;
        if (mActiveHead != nullptr) {
            int idx = mActiveHead->mIndex;
            while ((u32)idx != sLodLinkSentinel[0]) {
                LODElem* e = &mElems[idx];
                updateElementAnim(e);
                idx = e->mNextActive;
            }
        }
        updateAnimElements();
        u32 flags2 = mFlags;
        if (flags2 & (FLAG_FADE_IN | FLAG_FADE_OUT)) {
            mFadeFrame += mFrameStep;
            if (mFadeFrame >= mFadeFrames) {
                if (flags2 & FLAG_FADE_OUT) {
                    if (mFadeElems[0] != nullptr) mFadeElems[0]->mFlags |= LODElem::FLAG_SKIP_BLOOM;
                    if (mFadeElems[1] != nullptr) mFadeElems[1]->mFlags |= LODElem::FLAG_SKIP_BLOOM;
                }
                mFlags &= ~(FLAG_FADE_IN | FLAG_FADE_OUT);
            }
        }
        if ((mFlags & FLAG_NO_SWING) == 0) {
            mSwing.update(mTypeFlags, mFrameStep);
        }
    }
}

// PC version: what is close to the camera of one half of a split screen, and faded out for it, is not in the other one.
// Each element has the values of the half that was drawn last.
static void useNearAlphas(const void* file, LODElem* elems, int count) {
    static struct {
        const void* file = nullptr;
        const LODElem* elems = nullptr;
        int half = 0;
        std::vector<s16> others; // of the other half
    } s_last;
    const int half = CSplitScreen::getViewer();
    if (s_last.file != file || s_last.elems != elems || static_cast<int>(s_last.others.size()) != count) {
        if (half == 0) {
            s_last.elems = nullptr;
            return; // nothing to keep apart yet
        }
        s_last.file = file;
        s_last.elems = elems;
        s_last.half = 0;
        s_last.others.resize(count);
        for (int i = 0; i < count; i++) {
            s_last.others[i] = elems[i].mNearAlpha;
        }
    }
    if (half != s_last.half) {
        for (int i = 0; i < count; i++) {
            std::swap(elems[i].mNearAlpha, s_last.others[i]);
        }
        s_last.half = half;
    }
}

// Per view: finds the elements to draw and links them into the draw chains.
void LOD::LODManager::updateView(const nw4r::math::MTX34* viewMtx, f32 fovy) {
    if ((mFlags & FLAG_ENABLED) == 0) return;
    if ((mFlags & FLAG_UPDATED) == 0) return;

    // PC version: what goes on from frame to frame has done so with the first half of a split screen, and a second
    // picture has no update before it
    const bool isRepeat = CSplitScreen::isRepeat();
    f32 step = isRepeat ? 0.0f : mFrameStep * mWeatherFadeSpeed;
    useNearAlphas(mFile, mElems, mElemCount);
    if (mFlags & FLAG_WEATHER) {
        // Fade in the current weather and what both weathers show, and the other one out.
        for (int i = 0; i < 2; i++) {
            if (i == mWeather) {
                mWeatherAlphas[i] += step;
                if (mWeatherAlphas[i] > 1.0f) mWeatherAlphas[i] = 1.0f;
            } else {
                mWeatherAlphas[i] -= step;
                if (mWeatherAlphas[i] < 0.0f) mWeatherAlphas[i] = 0.0f;
            }
        }
        mWeatherAlphas[2] += step;
        if (mWeatherAlphas[2] > 1.0f) mWeatherAlphas[2] = 1.0f;
    } else {
        for (int i = 0; i < 3; i++) {
            mWeatherAlphas[i] -= step;
            if (mWeatherAlphas[i] < 0.0f) mWeatherAlphas[i] = 0.0f;
        }
    }

    LODFileHeader* file = mFile;
    mTypeFlags = 0;
    mViewPos.x = viewMtx->_03;
    mViewPos.y = viewMtx->_13;
    mViewPos.z = viewMtx->_23;
    nw4r::math::MTX34 rot = *viewMtx;
    rot._03 = 0.0f;
    rot._13 = 0.0f;
    rot._23 = 0.0f;
    mViewDir.set(0.0f, 0.0f, -1.0f);
    PSMTXMultVec(rot, mViewDir, mViewDir);
    mViewDirInvLenSq = 1.0f / ml::CVec3::dot(mViewDir, mViewDir);

    // Slopes of the view cone that linkBoxElements culls against.
    const monado::config::ViewExtent extent = monado::config::getViewExtent();
    const f32 coneScale = extent.x * extent.y; // one of them is 1
    mConeSlope = 2.0f * ml::math::sin(0.5f * ml::math::degToRad(fovy)) * coneScale;
    f32 rest = 90.0f - fovy;
    if (rest > 0.0f) {
        f32 cot = 1.0f / nw4r::math::TanRad(ml::math::degToRad(rest)) * coneScale;
        mConeRadiusScale = ml::math::sqrt(cot * cot + 1.0f);
    } else {
        mConeRadiusScale = 100.0f;
    }

    mBoxes = mFile->getData<LODBoxElem>(file->mBoxOffset);
    mSeenBits = Coli_GetWorkArea();
    memset(mSeenBits, 0, ((mElemCount >> 5) + 1) * sizeof(u32));
    memset(mTypeChains, 0, file->mTypeCount * (6 * sizeof(LODElem*)));
    mFileChains[0] = mFileChains[1] = mFileChains[2] = nullptr;
    mBlockChains[0] = mBlockChains[1] = mBlockChains[2] = nullptr;
    if ((mFlags & FLAG_PAUSED) == 0) {
        linkVisibleElements(mBoxes);
    }
    joinTypeChains(file->mTypeCount);
    if (CSplitScreen::getHalf() == 0) { // PC version: the other half may still need them
        mG3dMgr.removeUnused(&mMemMan);
    }

    // Tell the scene when an element of the third chain needs the bloom pass.
    if (mDrawFlags & DRAW_BLOOM) {
        LodTimeOfDay = ((mHour * 60) + mMinute) * 60 + mSecond;
        LodFile = mFile;
        LodDrawChain = 2;
        if (mFileChains[2] != nullptr) {
            int link = mFileChains[2]->mIndex;
            while (link != sLodLinkSentinel[0]) {
                LODElem* elem = &mElems[link];
                if (LOD::LODElemDraw::isTypeShown(&mTypes[elem->mSlot])) {
                    CScnRootNw4r* root = getScnRootPtr(mScene);
                    root->mRedrawReq = 1;
                    break;
                }
                link = (u16)elem->mLinks[2];
            }
        }
    }
    findNamedTextures();
}

// Sets up what the elements are drawn with, for a camera with this matrix. After it: resetTevSwap and
// OSSetGQR5(OS_GQR_TYPE_S16, 0).
void LOD::LODManager::beginElements(const nw4r::math::MTX34* viewMtx) {
    LODFileHeader* file = mFile;
    OSSetGQR5(OS_GQR_TYPE_S16, 14);
    mG3dMgr.initLightScales();
    LodFile = mFile;
    LOD::LODElemDraw::beginDraw(
        &viewMtx->m, mTypes, &mG3dMgr, mFile->getData<u8>(file->mTexCoordOffset),
        mFile->getData<u8>(file->mColorOffset), &mSwing, mElemDescs, mAnims, mAnimIndices);
    LOD::LODBillboard::beginDraw(mScene, &mG3dMgr);

    LodTimeOfDay = ((mHour * 60) + mMinute) * 60 + mSecond;
    LodCurrentResFile = &mResFile;
    LodIndTexMtxEntry* indTexMtx = mFile->getData<LodIndTexMtxEntry>(file->mIndTexMtxOffset);
    LodTexSel* texSel = mFile->getData<LodTexSel>(file->mTexSelOffset);
    LodStateRec* state = mFile->getData<LodStateRec>(file->mStateOffset);
    LodStateRecords = state;
    LodTexSelRecords = texSel;
    LodIndTexMtxRecords = indTexMtx;
    if ((mFlags & FLAG_TEX_NAMES) && (mFlags & FLAG_TEX_NAMES_FOUND)) {
        sLodTexPlttInfo = mTexPlttInfos;
    }
    LOD::LODCurve::setTables(file->getCurves());
    if (mFlags & FLAG_RED_ONLY) {
        LOD::LODGXState::setTevSwapRedAlpha();
    } else {
        LOD::LODGXState::setTevSwapIdentity();
    }
    setLodWeatherAlphas(mWeather, mWeatherAlphas[0], mWeatherAlphas[1], mWeatherAlphas[2]);
}

// Whether it is drawn with one of them. Those that an animation or a model chooses do not count.
bool LOD::LODManager::hasTexture(const LodStateRec& state, const std::vector<const char*>& textures) const {
    const LodTexSel* selected = mFile->getData<LodTexSel>(mFile->mTexSelOffset) + state.mTexSelIndex;
    for (int i = 0; i < state.mTexCount; i++) {
        if (selected[i].mFlags & (LodTexSel::FLAG_NAMED | LodTexSel::FLAG_ANIMATED)) {
            continue;
        }
        const char* name = nw4r::g3d::ResFile(mResFile).GetResTex((int)selected[i].mTexIndex).GetName();
        for (const char* texture : textures) {
            if (strcmp(name, texture) == 0) {
                return true;
            }
        }
    }
    return false;
}

namespace LOD {

// Calls it with each display list of a draw chain of an object, up to its first billboards, until it returns true.
template <typename Function>
static bool findBatch(LodDrawObject* object, int chain, Function function) {
    const LodCommand* command = object->getData<LodCommand>(object->mCommandOffsets[chain]);
    for (int i = 0; i < object->mCommandCounts[chain] && (command->mType == 0 || command->mType == 3); i++) {
        if (function(*static_cast<const LodBatchCommand*>(command))) {
            return true;
        }
        command = command->mType == 0 ? static_cast<const LodCommand*>(static_cast<const LodNodeBatchCommand*>(command) + 1)
                                      : static_cast<const LodSwingBatchCommand*>(command) + 1;
    }
    return false;
}

} // namespace LOD

// While a translucent chain is drawn.
bool LOD::LODManager::isHidden(const LODElem& elem) const {
    const LODTypeDesc& type = mTypes[elem.mSlot];
    if (mHiddenTextures.empty() || type.mKind != LODTypeDesc::KIND_DRAW_OBJECT) {
        return false;
    }
    const LodStateRec* states = mFile->getData<LodStateRec>(mFile->mStateOffset);
    return findBatch(mFile->getData<LodDrawObject>(type.mData), 1, [&](const LodBatchCommand& batch) {
        return hasTexture(states[batch.mStateIndex], mHiddenTextures);
    });
}

namespace LOD {

struct BatchCorner : LODManager::Corner {
    const u8* data; // where the display list has it
};

// The triangles of a display list, in the space of its object. Empty if they have another format. `vertexSize` is what
// one of them takes in the list.
static std::vector<BatchCorner> readBatch(LodDrawObject* object, const LodBatchCommand& batch, const u8* fileColors,
                                          u32* vertexSize) {
    std::vector<BatchCorner> corners;
    // See sLodVtxLayoutTable
    const u32 layout = batch.mVtxLayout >> 1 & 0x1F;
    const u32 size = (batch.mVtxLayout & 1) + 1; // of an index
    const bool hasNormals = (layout >= 2 && layout <= 5) || layout >= 9;
    const bool hasColors = layout == 1 || layout == 3 || layout == 5 || layout == 8 || layout == 10 || layout == 12;
    if (layout == 6 || layout > 12 || object->mPosOffset == 0) {
        return corners;
    }
    const u32 positionOffset = layout >= 7 ? 1 : 0; // behind the index of the matrix
    const u32 colorOffset = positionOffset + size * (hasNormals ? 2 : 1);
    const u32 stride = positionOffset + size * (1 + hasNormals + hasColors + (batch.mVtxLayout >> 8));
    *vertexSize = stride;
    const ml::FileVec3* positions = object->getData<ml::FileVec3>(object->mPosOffset);
    const u8* colors = object->mClrOffset != 0 ? object->getData<u8>(object->mClrOffset) : fileColors;
    const u32 positionCount = object->getArraySize(object->mPosOffset) / sizeof(ml::FileVec3);
    const u32 colorCount = object->mClrOffset != 0 ? object->getArraySize(object->mClrOffset) / 4 : 0x10000;

    const u8* next = object->getData<u8>(batch.mDisplayListOffset);
    const u8* const end = next + batch.mDisplayListSize;
    std::vector<BatchCorner> vertices;
    while (next < end) {
        const u8 opcode = *next;
        if (opcode == 0) {
            next++;
            continue;
        }
        if (opcode < 0x80 || opcode >= 0xC0 || end - next < 3) {
            return {};
        }
        const u32 count = next[1] << 8 | next[2];
        next += 3;
        if ((u32)(end - next) < count * stride) {
            return {};
        }
        const auto read = [&](u32 offset) { return size == 1 ? next[offset] : next[offset] << 8 | next[offset + 1]; };
        vertices.clear();
        for (u32 i = 0; i < count; i++, next += stride) {
            if ((u32)read(positionOffset) >= positionCount || (hasColors && (u32)read(colorOffset) >= colorCount)) {
                return {};
            }
            vertices.push_back({{positions[read(positionOffset)],
                                 hasColors && colors != nullptr ? colors[4 * read(colorOffset) + 3] / 255.0f : 1.0f},
                                next});
        }
        const auto add = [&](u32 a, u32 b, u32 c) {
            corners.insert(corners.end(), {vertices[a], vertices[b], vertices[c]});
        };
        switch (opcode & 0xF8) {
        case GX_TRIANGLES:
            for (u32 i = 0; i + 2 < count; i += 3) {
                add(i, i + 1, i + 2);
            }
            break;
        case GX_TRIANGLESTRIP:
            for (u32 i = 0; i + 2 < count; i++) {
                add(i, i + 1 + i % 2, i + 2 - i % 2);
            }
            break;
        case GX_TRIANGLEFAN:
            for (u32 i = 1; i + 1 < count; i++) {
                add(0, i, i + 1);
            }
            break;
        case GX_QUADS:
            for (u32 i = 0; i + 3 < count; i += 4) {
                add(i, i + 1, i + 2);
                add(i, i + 2, i + 3);
            }
            break;
        default: // lines or points
            return {};
        }
    }
    return corners;
}

static ml::CVec3 toWorld(const LODElemDesc& elem, const ml::CVec3& p) {
    const auto row = [&](int r) { return elem.mMtx[3 * r] * p.x + elem.mMtx[3 * r + 1] * p.y + elem.mMtx[3 * r + 2] * p.z; };
    return ml::CVec3(row(0) + elem.mPos.x, row(1) + elem.mPos.y, row(2) + elem.mPos.z);
}

} // namespace LOD

// Calls it with each element of the file and each type that it can have, more than once if several boxes have it.
template <typename Function>
static void forEachTypedElement(LODFileHeader* file, const LODBoxElem& box, Function function) {
    if (box.mBoxListOffset != 0) {
        const LODBoxElem* boxes = file->getData<LODBoxElem>(file->mBoxOffset);
        const LODIndexList* list = file->getData<LODIndexList>(box.mBoxListOffset);
        for (int i = 0; i < list->mCount; i++) {
            forEachTypedElement(file, boxes[list->mEntries[i]], function);
        }
    }
    if (box.mElemListOffset != 0) {
        const LODTypedElemList* list = file->getData<LODTypedElemList>(box.mElemListOffset);
        for (int i = 0; i < list->mCount; i++) {
            function((int)list->mEntries[i].mElem, (int)list->mEntries[i].mType);
        }
    }
}

// The draw object of a type if any of its display lists has one of the textures, else null. Also null for one with
// nodes, in a block, or that is another kind of type.
LOD::LodDrawObject* LOD::LODManager::findObject(int index, const std::vector<const char*>& textures) const {
    const LODTypeDesc& type = mTypes[index];
    if (type.mKind != LODTypeDesc::KIND_DRAW_OBJECT || (type.mFlags & LODTypeDesc::FLAG_IN_BLOCK)) {
        return nullptr;
    }
    LodDrawObject* object = mFile->getData<LodDrawObject>(type.mData);
    const LodStateRec* states = mFile->getData<LodStateRec>(mFile->mStateOffset);
    const auto hasOne = [&](const LodBatchCommand& batch) { return hasTexture(states[batch.mStateIndex], textures); };
    const bool isWanted = !(object->mFlags & LodDrawObject::FLAG_HAS_NODES) &&
                          (findBatch(object, 0, hasOne) || findBatch(object, 1, hasOne));
    return isWanted ? object : nullptr;
}

std::vector<LOD::LODManager::Corner> LOD::LODManager::readTriangles(const std::vector<const char*>& textures) const {
    std::vector<Corner> corners;
    if (!canRead()) {
        return corners;
    }
    std::vector<LodDrawObject*> objects(mFile->mTypeCount);
    for (u32 i = 0; i < objects.size(); i++) {
        objects[i] = findObject((int)i, textures);
    }
    // An element can have several types, the finest is for the shortest distance
    constexpr int NONE = -1;
    std::vector<int> finest(mFile->mElemCount, NONE);
    forEachTypedElement(mFile, *mFile->getData<LODBoxElem>(mFile->mBoxOffset), [&](int elem, int type) {
        if (finest[elem] == NONE || mTypes[type].mDrawDistance < mTypes[finest[elem]].mDrawDistance) {
            finest[elem] = type;
        }
    });
    const LodStateRec* states = mFile->getData<LodStateRec>(mFile->mStateOffset);
    const u8* fileColors = mFile->mColorCount != 0 ? mFile->getData<u8>(mFile->mColorOffset) : nullptr;
    for (u32 i = 0; i < finest.size(); i++) {
        const LODElemDesc& elem = mElemDescs[i];
        LodDrawObject* object = finest[i] != NONE ? objects[finest[i]] : nullptr;
        if (object == nullptr || (elem.mFlags & LODElemDesc::FLAG_MOVING)) {
            continue;
        }
        for (int chain = 0; chain < 2; chain++) {
            findBatch(object, chain, [&](const LodBatchCommand& batch) {
                if (batch.mType == 0 && hasTexture(states[batch.mStateIndex], textures)) {
                    u32 size = 0;
                    for (const BatchCorner& corner : readBatch(object, batch, fileColors, &size)) {
                        corners.push_back({toWorld(elem, corner.place), corner.alpha});
                    }
                }
                return false;
            });
        }
    }
    return corners;
}

void LOD::LODManager::shorten(const std::vector<const char*>& textures,
                              const std::function<bool(const ml::CVec3 (&)[3])>& isLeftOut) {
    mShortened.clear();
    if (!canRead()) {
        return;
    }
    // Only where one element has the draw object, so that no other loses something. Types can share one
    constexpr int SEVERAL = -1;
    std::map<LodDrawObject*, int> owners;
    forEachTypedElement(mFile, *mFile->getData<LODBoxElem>(mFile->mBoxOffset), [&](int elem, int type) {
        if (LodDrawObject* object = findObject(type, textures)) {
            const auto [owner, isNew] = owners.try_emplace(object, elem);
            if (!isNew && owner->second != elem) {
                owner->second = SEVERAL;
            }
        }
    });
    const LodStateRec* states = mFile->getData<LodStateRec>(mFile->mStateOffset);
    for (const auto& [object, owner] : owners) {
        if (owner == SEVERAL || (mElemDescs[owner].mFlags & LODElemDesc::FLAG_MOVING)) {
            continue;
        }
        const LODElemDesc& elem = mElemDescs[owner];
        findBatch(object, 1, [&](const LodBatchCommand& batch) {
            if (batch.mType != 0 || !hasTexture(states[batch.mStateIndex], textures)) {
                return false;
            }
            u32 size = 0;
            const std::vector<BatchCorner> corners = readBatch(object, batch, nullptr, &size);
            std::vector<const u8*> rest;
            for (size_t k = 0; k + 2 < corners.size(); k += 3) {
                const ml::CVec3 places[3] = {toWorld(elem, corners[k].place), toWorld(elem, corners[k + 1].place),
                                             toWorld(elem, corners[k + 2].place)};
                if (!isLeftOut(places)) {
                    rest.insert(rest.end(), {corners[k].data, corners[k + 1].data, corners[k + 2].data});
                }
            }
            if (rest.size() == corners.size() || rest.size() > 0xFFFF) {
                return false;
            }
            std::vector<u8> list;
            if (!rest.empty()) {
                list = {GX_TRIANGLES | GX_VTXFMT0, (u8)(rest.size() >> 8), (u8)rest.size()};
            }
            for (const u8* corner : rest) {
                list.insert(list.end(), corner, corner + size);
            }
            // With zeros at the end, which do nothing
            std::vector<ListPart>& parts = mShortened[object->getData<u8>(batch.mDisplayListOffset)];
            parts.assign(std::max<size_t>((list.size() + sizeof(ListPart) - 1) / sizeof(ListPart), 1), {});
            if (!list.empty()) {
                std::memcpy(parts.data(), list.data(), list.size());
            }
            return false;
        });
    }
}

// Draws one chain. During the bloom pass that is chain 2 (opaque pass only), with
// the elements of fadeElements at their fade alpha; otherwise the opaque pass draws
// chain 0 and the other one chain 1.
void LOD::LODManager::draw(const nw4r::math::MTX34* viewMtx, int opaque) {
    if (!(mFlags & FLAG_ENABLED)) return;
    if (!(mFlags & FLAG_DRAW)) return;
    if (!(mDrawFlags & DRAW_ANY)) return;

    LODFileHeader* file = mFile;
    int chain;
    s16 savedAlphas[2];
    if (getScnRootPtr(mScene)->mInBloomPass != 0) {
        if (opaque == 0) return;
        if (mDrawFlags & DRAW_BLOOM) {
            chain = 2;
            if (mFlags & (FLAG_FADE_IN | FLAG_FADE_OUT)) {
                s32 value;
                if (mFlags & FLAG_FADE_IN) {
                    value = 255.0f * (mFadeFrame / mFadeFrames);
                } else {
                    value = 255.0f * ((mFadeFrames - mFadeFrame) / mFadeFrames);
                }
                u16 alpha = value;
                for (int i = 0; i < 2; i++) {
                    if (mFadeElems[i] == nullptr) break;
                    savedAlphas[i] = mFadeElems[i]->mAlpha;
                    mFadeElems[i]->mAlpha = alpha;
                }
            }
        } else {
            return;
        }
    } else if (opaque != 0) {
        collectLights(viewMtx);
        if (!(mDrawFlags & DRAW_OPAQUE)) return;
        chain = 0;
    } else {
        if (!(mDrawFlags & DRAW_TRANSLUCENT)) return;
        chain = 1;
    }

    beginElements(viewMtx);
    ml::setModelLighting(ml::LitDraws::SCENERY); // PC version

    if (mFileChains[chain] != nullptr) {
        if (mFileChains[chain] != nullptr) {
            LodDrawChain = chain;
            int idx = mFileChains[chain]->mIndex;
            while (idx != sLodLinkSentinel[0]) {
                LODElem* elem = &mElems[idx];
                if (!(elem->mFlags & (LODElem::FLAG_SKIP_OPAQUE << chain)) &&
                    !(chain == 1 && isHidden(*elem))) { // PC version
                    f32 frame = elem->mFrame;
                    sLodFrame = frame;
                    sLodFrameInt = (s16)frame;
                    if (elem->mFlags & (0x200 << chain)) {
                        LodDrawChain = chain - 1;
                        LOD::LODElemDraw::drawElement(elem);
                        LodDrawChain = chain;
                        if (elem->mFlags & LODElem::FLAG_DRAW_BOTH) {
                            LOD::LODElemDraw::drawElement(elem);
                        }
                    } else {
                        LOD::LODElemDraw::drawElement(elem);
                    }
                }
                idx = (u16)elem->mLinks[chain];
            }
        }
    }
    if (mBlockChains[chain] != nullptr) {
        LodDrawChain = chain;
        int idx = mBlockChains[chain]->mIndex;
        while (idx != sLodLinkSentinel[0]) {
            LODElem* elem = &mElems[idx];
            f32 frame = elem->mFrame;
            sLodFrame = frame;
            sLodFrameInt = (s16)frame;
            LOD::LODElemDraw::drawBlockElement(elem->mSlot, elem->mIndex, 1.0f);
            idx = (u16)elem->mLinks[chain];
        }
    }
    ml::setModelLighting(ml::LitDraws::OTHER);
    LOD::LODBillboard::resetTevSwap();
    OSSetGQR5(OS_GQR_TYPE_S16, 0);

    if (chain == 2 && (mFlags & (FLAG_FADE_IN | FLAG_FADE_OUT))) {
        for (int i = 0; i < 2; i++) {
            if (mFadeElems[i] == nullptr) break;
            mFadeElems[i]->mAlpha = savedAlphas[i];
        }
    }
}

void LOD::LODManager::setRunning(int running) {
    if (running != 0) {
        mFlags &= ~FLAG_PAUSED;
    } else {
        mFlags |= FLAG_PAUSED;
    }
}

// The model item whose textures replace the named textures of the file; 0 for none.
void LOD::LODManager::setPaletteModel(CScnItem* item) {
    if (item) {
        if (mOpaProc) {
            nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 7);
            if (!group->Empty()) {
                group->Remove(mOpaProc);
            }
            group->PushBack(mOpaProc);
        }
        if (mXluProc) {
            nw4r::g3d::ScnGroup* group = getScnGroupChild(mScene, 8);
            if (!group->Empty()) {
                group->Remove(mXluProc);
            }
            group->PushBack(mXluProc);
        }
        mPaletteModel = item;
        mFlags = (mFlags | FLAG_PALETTE_MODEL) & ~FLAG_TEX_NAMES_FOUND;
    } else {
        mPaletteModel = nullptr;
        mFlags &= ~(FLAG_PALETTE_MODEL | FLAG_TEX_NAMES_FOUND);
    }
}

// Also looks the moving elements up in the scene collision again.
void LOD::LODManager::setColiLeadFrames(float frames) {
    mColiLeadFrames = frames;
    if (mFile == nullptr) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    LODFileHeader* file = mFile;
    u32 i = 0;
    while (i < file->mElemCount) {
        if ((desc->mFlags & LODElemDesc::FLAG_HAS_COLI) &&
            (mColiRecords[desc->mColiIndex].mFlags &
             (LODColiRecord::FLAG_MOVES | LODColiRecord::FLAG_VISIBILITY)) != 0) {
            elem->mMoverEntry = getScnHandle()->findMover(desc->mId);
        }
        i++;
        elem++;
        desc++;
    }
}

void LOD::LODManager::setTime(u32 hour, u32 minute, u32 second) {
    mHour = hour;
    mMinute = minute;
    mSecond = second;
}

// Moves the frame of an element on in its direction, within lo and hi. Returns the step made.
static inline f32 stepFrame(LODElem* elem, f32 step, f32 lo, f32 hi) { // name-guess
    if (elem->mFlags & LODElem::FLAG_REVERSE) {
        step = -step;
        elem->mFrame += step;
        if (lo > elem->mFrame) {
            if (elem->mFlags & LODElem::FLAG_NO_LOOP) {
                elem->mFrame = lo;
            } else {
                elem->mFrame = hi - (lo - elem->mFrame);
            }
        }
    } else {
        elem->mFrame += step;
        if (hi <= elem->mFrame) {
            if (elem->mFlags & LODElem::FLAG_NO_LOOP) {
                elem->mFrame = hi;
            } else {
                elem->mFrame = lo + (elem->mFrame - hi);
            }
        }
    }
    return step;
}

void LOD::LODManager::showElements(int id) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) elem->mFlags &= ~LODElem::FLAG_HIDDEN;
        i++;
        desc++;
        elem++;
    }
}

void LOD::LODManager::hideElements(int id) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) elem->mFlags |= LODElem::FLAG_HIDDEN;
        i++;
        desc++;
        elem++;
    }
}

void LOD::LODManager::setElementsVisible(int id, int visible) {
    if (visible) {
        if (!(mFlags & FLAG_ENABLED)) return;
        int i = 0;
        LODElem* elem;
        LODElemDesc* desc;
        desc = mElemDescs;
        elem = mElems;
        while (i < mElemCount) {
            if (desc->mId == id) elem->mFlags &= ~LODElem::FLAG_HIDDEN;
            i++;
            desc++;
            elem++;
        }
    } else {
        if (!(mFlags & FLAG_ENABLED)) return;
        int i = 0;
        LODElem* elem;
        LODElemDesc* desc;
        desc = mElemDescs;
        elem = mElems;
        while (i < mElemCount) {
            if (desc->mId == id) elem->mFlags |= LODElem::FLAG_HIDDEN;
            i++;
            desc++;
            elem++;
        }
    }
}

bool LOD::LODManager::isElementVisible(int id) {
    if (mFlags & FLAG_ENABLED) {
        int i = 0;
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        while (i < mElemCount) {
            if (desc->mId == id) {
                return !(elem->mFlags & LODElem::FLAG_HIDDEN);
            }
            i++;
            desc++;
            elem++;
        }
    }
    return false;
}

void LOD::LODManager::setElementAlpha(int id, f32 value) {
    if (!(mFlags & FLAG_ENABLED)) return;
    u16 alpha = (u16)(s32)(255.0f * value);
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            elem->mAlpha = (s16)alpha;
        }
        i++;
        desc++;
        elem++;
    }
}

// Fades the bloom part of up to two elements in or out over `frames`, or switches at
// once when that is 0. A fade that is still running is finished first.
void LOD::LODManager::fadeElements(f32 frames, int id, int show) {
    u32 flags = mFlags;
    if (!(flags & FLAG_ENABLED)) return;
    if (flags & FLAG_FADE_OUT) {
        if (mFadeElems[0] != nullptr) mFadeElems[0]->mFlags |= LODElem::FLAG_SKIP_BLOOM;
        if (mFadeElems[1] != nullptr) mFadeElems[1]->mFlags |= LODElem::FLAG_SKIP_BLOOM;
    }
    f32 zero = 0.0f;
    flags = mFlags & ~(FLAG_FADE_IN | FLAG_FADE_OUT);
    mFlags = flags;
    if (frames <= zero) {
        if (!(flags & FLAG_ENABLED)) return;
        int i;
        LODElem* elem;
        LODElemDesc* desc = mElemDescs;
        elem = mElems;
        i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                if (show != 0) {
                    elem->mFlags &= ~LODElem::FLAG_SKIP_BLOOM;
                } else {
                    elem->mFlags |= LODElem::FLAG_SKIP_BLOOM;
                }
            }
            i++;
            desc++;
            elem++;
        }
    } else {
        int found = 0;
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        mFadeFrame = zero;
        mFadeFrames = frames;
        mFadeElems[0] = nullptr;
        mFadeElems[1] = nullptr;
        while (i < mElemCount) {
            if (desc->mId == id) {
                mFadeElems[found] = elem;
                found++;
                elem->mFlags &= ~LODElem::FLAG_SKIP_BLOOM;
                if (found >= 2) break;
            }
            i++;
            desc++;
            elem++;
        }
        if (found != 0) {
            if (show != 0) {
                mFlags |= FLAG_FADE_IN;
            } else {
                mFlags |= FLAG_FADE_OUT;
            }
        }
    }
}

void LOD::LODManager::setElementLoop(int id, int loop) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            if (loop != 0) {
                elem->mFlags &= ~LODElem::FLAG_NO_LOOP;
            } else {
                elem->mFlags |= LODElem::FLAG_NO_LOOP;
            }
        }
        i++;
        desc++;
        elem++;
    }
}

void LOD::LODManager::setElementFrame(int id, f32 frame) {
    if (mFlags & FLAG_ENABLED) {
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                elem->mFrame = frame;
                if (desc->mFlags & LODElemDesc::FLAG_HAS_COLI) {
                    if (desc->mFrameCount != 0) {
                        elem->onFrameSet();
                    }
                }
            }
            i++;
            desc++;
            elem++;
        }
    }
}

void LOD::LODManager::setElementLastFrame(int id) {
    if (mFlags & FLAG_ENABLED) {
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                elem->mFrame = elem->mEndFrame;
                if (desc->mFlags & LODElemDesc::FLAG_HAS_COLI) {
                    if (desc->mFrameCount != 0) {
                        elem->onFrameSet();
                    }
                }
            }
            i++;
            desc++;
            elem++;
        }
    }
}

f32 LOD::LODManager::getElementFrame(int id) {
    if (mFlags & FLAG_ENABLED) {
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                return elem->mFrame;
            }
            i++;
            desc++;
            elem++;
        }
    }
    return 0.0f;
}

// Lets an element play or stop. A moving one stops one frame later, so that its
// collision is told.
void LOD::LODManager::setElementPlaying(int id, int playing) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            if (playing != 0 && desc->mFrameCount != 0) {
                elem->mFlags &= ~LODElem::FLAG_STOPPED;
                elem->mFlags &= ~LODElem::FLAG_STOP_NEXT;
            } else {
                if (desc->mFlags & LODElemDesc::FLAG_HAS_COLI) {
                    elem->mFlags |= LODElem::FLAG_STOP_NEXT;
                } else {
                    elem->mFlags |= LODElem::FLAG_STOPPED;
                }
            }
        }
        i++;
        desc++;
        elem++;
    }
}

void LOD::LODManager::setElementReverse(int id, int reverse) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            if (reverse != 0) {
                elem->mFlags |= LODElem::FLAG_REVERSE;
            } else {
                elem->mFlags &= ~LODElem::FLAG_REVERSE;
            }
        }
        i++;
        desc++;
        elem++;
    }
}

// Switches to another group of the element's draw commands, with a fade.
void LOD::LODManager::setElementGroup(int id, int group) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            int changed;
            if (elem->mGroup != group && (elem->mFlags & LODElem::FLAG_HAS_GROUPS)) {
                elem->mFlags |= LODElem::FLAG_GROUP_FADE;
                changed = 1;
                elem->mPrevGroup = elem->mGroup;
                elem->mGroup = group;
                elem->mGroupFrame = 0;
            } else {
                changed = 0;
            }
            if (changed) {
                if (!(elem->mFlags & LODElem::FLAG_ACTIVE)) {
                    LODElem* tail = mActiveTail;
                    if (tail == nullptr) {
                        mActiveHead = elem;
                    } else {
                        int own = elem->mIndex;
                        tail->mNextActive = own;
                    }
                    mActiveTail = elem;
                    elem->mNextActive = sLodLinkSentinel[0];
                    elem->mFlags |= LODElem::FLAG_ACTIVE;
                }
            }
        }
        i++;
        desc++;
        elem++;
    }
}

u16 LOD::LODManager::getElementGroup(int id) {
    if (mFlags & FLAG_ENABLED) {
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                return elem->mGroup;
            }
            i++;
            desc++;
            elem++;
        }
    }
    return 0;
}

void LOD::LODManager::setElementEndFrame(int id, f32 frame) {
    if (!(mFlags & FLAG_ENABLED)) return;
    LODElemDesc* desc = mElemDescs;
    LODElem* elem = mElems;
    int i = 0;
    while (i < mElemCount) {
        if (desc->mId == id) {
            elem->mEndFrame = frame;
        }
        i++;
        desc++;
        elem++;
    }
}

f32 LOD::LODManager::getElementEndFrame(int id) {
    if (mFlags & FLAG_ENABLED) {
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                return elem->mEndFrame;
            }
            i++;
            desc++;
            elem++;
        }
    }
    return 0.0f;
}

void LOD::LODManager::updateElement(int id) {
    if (mFlags & FLAG_ENABLED) {
        f32 dt = mScene->getFrameDelta();
        mFrameStep = mPlaySpeed * dt;
        LODElemDesc* desc = mElemDescs;
        LODElem* elem = mElems;
        int i = 0;
        while (i < mElemCount) {
            if (desc->mId == id) {
                updateElementAnim(elem);
            }
            i++;
            desc++;
            elem++;
        }
    }
}

void LOD::LODManager::setPlaySpeed(float speed) { mSwing.mPlaySpeed = speed; mPlaySpeed = speed; }

float LOD::LODManager::getPlaySpeed() {
    return mPlaySpeed;
}

// Shows the map in weather A or B (`weather` 0 or 1), or in the normal one without
// `enable`. A fadeFrames of 0 fades in one frame.
void LOD::LODManager::setWeather(int enable, int weather, f32 fadeFrames) {
    if (enable) {
        mWeather = weather;
        mFlags |= FLAG_WEATHER;
        if ((s16)weather >= 2) {
            mWeather = 1;
        }
    } else {
        mFlags &= ~FLAG_WEATHER;
    }
    if (fadeFrames) {
        mWeatherFadeSpeed = 1.0f / fadeFrames;
    } else {
        mWeatherFadeSpeed = 1.0f;
    }
}

void LOD::LODManager::setWind(int wind) {
    mSwing.setWind(wind);
}

// PC version: factor of all drawing distances. 1 is the Wii's.
static f32 sDistanceScale = 1.0f;

static void updateDistanceScale() {
    // Both pictures of an update show the same
    if (ml::picture_pair::isSecond()) {
        return;
    }
    const f32 wanted = monado::config::getMapDistance();
    const f32 share = ml::gpHostGetDrawBufferShare != nullptr ? ml::gpHostGetDrawBufferShare() : 0.0f;
    sDistanceScale = ml::moveMapDistance(sDistanceScale, wanted, share);
}

static inline bool isInDrawDistance(const LODTypeDesc* type, f32 distSq) {
    const f32 distance = type->mDrawDistance * sDistanceScale;
    return distance * distance > distSq;
}

// Walks the visibility tree from its root box.
void LOD::LODManager::linkVisibleElements(LODBoxElem* root) {
    updateDistanceScale();
    if (ScnColi_HasRayTables() && (mFlags & FLAG_NO_HIDDEN_TEST) == 0) {
        mDrawFlags |= DRAW_HIDDEN_TEST;
    } else {
        mDrawFlags &= ~DRAW_HIDDEN_TEST;
    }
    if (root->mBoxListOffset != 0) {
        u8* data = (u8*)mFile;
        data += root->mBoxListOffset;
        LODIndexList* list = (LODIndexList*)data;
        const monado::be_u16* entries = list->mEntries;
        u16 count = list->mCount;
        int i = 0;
        while (i < count) {
            linkBox(&mBoxes[*entries]);
            i++;
            entries++;
        }
    }
    if (root->mElemListOffset != 0) {
        LODTypedElemList* list = mFile->getData<LODTypedElemList>(root->mElemListOffset);
        linkBoxElements(list->mCount, list->mEntries);
    }
    linkAnimElements();
}

// PC version. Draws the opaque elements around the camera of the picture as something that looks along the light sees
// them, for a shadow map. The picture does not have all of them. Changes nothing that its other passes need.
void LOD::LODManager::drawShadowCasters(const nw4r::math::MTX34& lightMtx, const nw4r::math::MTX34& cameraMtx,
                                        const ShadowRange& range) {
    const u32 kNeeded = FLAG_ENABLED | FLAG_DRAW | FLAG_UPDATED;
    if ((mFlags & kNeeded) != kNeeded || (mFlags & FLAG_PAUSED) || mBoxes == nullptr) {
        return;
    }
    static std::vector<bool> seen;
    static std::vector<ShadowCaster> casters;
    seen.assign(mElemCount, false);
    casters.clear();
    nw4r::math::MTX34 toLight;
    PSMTXInverse(lightMtx, toLight);
    findShadowCasters(mBoxes, true, toLight, range, seen, casters);
    if (casters.empty()) {
        return;
    }
    // Those in blocks change more of the state, so they come last
    std::stable_sort(casters.begin(), casters.end(), [](const ShadowCaster& a, const ShadowCaster& b) {
        return a.block != b.block ? a.block < b.block : a.type < b.type;
    });

    collectLights(&lightMtx); // draw() may not have done it yet
    beginElements(&lightMtx);
    LodDrawChain = 0;
    for (const ShadowCaster& caster : casters) {
        const LODElem& elem = mElems[caster.elem];
        sLodFrame = elem.mFrame;
        sLodFrameInt = (s16)elem.mFrame;
        LOD::LODElemDraw::drawForShadow(elem, caster.type, caster.block);
    }
    LOD::LODBillboard::resetTevSwap();
    OSSetGQR5(OS_GQR_TYPE_S16, 0);
    collectLights(&cameraMtx); // draw() does not do it again for what is transparent
}

// The same choice as linkBox and linkBoxElements make, but for what is in the shadow map instead of in the picture.
void LOD::LODManager::findShadowCasters(const LODBoxElem* box, bool isRoot, const nw4r::math::MTX34& toLight,
                                        const ShadowRange& range, std::vector<bool>& seen,
                                        std::vector<ShadowCaster>& casters) const {
    if (!isRoot && (box->mMax.x < mViewPos.x || box->mMax.y < mViewPos.y || box->mMax.z < mViewPos.z ||
                    box->mMin.x > mViewPos.x || box->mMin.y > mViewPos.y || box->mMin.z > mViewPos.z)) {
        return;
    }
    if (box->mBoxListOffset != 0) {
        const LODIndexList* list = mFile->getData<LODIndexList>(box->mBoxListOffset);
        for (int i = 0; i < list->mCount; i++) {
            findShadowCasters(&mBoxes[list->mEntries[i]], false, toLight, range, seen, casters);
        }
    }
    if (box->mElemListOffset == 0) {
        return;
    }
    const LODTypedElemList* list = mFile->getData<LODTypedElemList>(box->mElemListOffset);
    for (int i = 0; i < list->mCount; i++) {
        const LODTypedElem& entry = list->mEntries[i];
        const LODElem& elem = mElems[entry.mElem];
        const LODElemDesc& desc = mElemDescs[entry.mElem];
        const LODTypeDesc& type = mTypes[entry.mType];
        if (seen[entry.mElem]) {
            continue;
        }
        ml::CVec3 delta;
        nw4r::math::VEC3Sub(delta, desc.mPos.get(), mViewPos);
        if (!isInDrawDistance(&type, ml::CVec3::dot(delta, delta))) {
            continue;
        }
        s16 block = -1;
        if (type.mKind != 1 && (type.mFlags & LODTypeDesc::FLAG_IN_BLOCK)) {
            block = mG3dMgr.findBlock(type.mData);
            if (block < 0) {
                continue;
            }
        }
        seen[entry.mElem] = true;
        // What fades out because the camera is right in front of it still casts its shadow.
        // Models of their own are not drawn here, and what moves has a matrix only while it is in the picture
        if (type.mKind == 1 || !(type.mFlags & LODTypeDesc::FLAG_OPAQUE) || (elem.mFlags & LODElem::FLAG_HIDDEN) ||
            elem.mAlpha < 128 || (desc.mFlags & LODElemDesc::FLAG_MOVING)) {
            continue;
        }
        ml::CVec3 place = desc.mPos;
        PSMTXMultVec(toLight, place, place);
        const f32 radius = desc.mRadius;
        if (range.contains(place, radius)) {
            casters.push_back({entry.mElem, entry.mType, block});
        }
    }
}

// Handles the elements of a box, and the boxes inside, while the camera is in it.
void LOD::LODManager::linkBox(LODBoxElem* box) {
    if (box->mMax.x < mViewPos.x) return;
    if (box->mMax.y < mViewPos.y) return;
    if (box->mMax.z < mViewPos.z) return;
    if (box->mMin.x > mViewPos.x) return;
    if (box->mMin.y > mViewPos.y) return;
    if (box->mMin.z > mViewPos.z) return;
    if (box->mBoxListOffset != 0) {
        u8* data = (u8*)mFile;
        data += box->mBoxListOffset;
        LODIndexList* list = (LODIndexList*)data;
        const monado::be_u16* entries = list->mEntries;
        u16 count = list->mCount;
        int i = 0;
        while (i < count) {
            linkBox(&mBoxes[*entries]);
            i++;
            entries++;
        }
    }
    if (box->mElemListOffset != 0) {
        LODTypedElemList* list = mFile->getData<LODTypedElemList>(box->mElemListOffset);
        linkBoxElements(list->mCount, list->mEntries);
    }
}

// Links every element of a list that is near enough and inside the view cone into
// the draw chains. mSeenBits keeps an element that several boxes list from being
// handled twice.
void LOD::LODManager::linkBoxElements(u16 count, const LODTypedElem* list) {
    ml::CVec3 delta;
    ml::CVec3 side;
    for (int i = 0; i < count; i++, list++) {
        u16 idx = list->mElem;
        if (mSeenBits[idx >> 5] & (1 << (idx & 0x1F))) {
            continue;
        }
        if (mElems[idx].mFlags & LODElem::FLAG_HIDDEN) {
            mSeenBits[idx >> 5] |= 1 << (idx & 0x1F);
            continue;
        }
        LODElemDesc* desc = &mElemDescs[idx];
        LODTypeDesc* type = &mTypes[list->mType];
        nw4r::math::VEC3Sub(delta, desc->mPos.get(), mViewPos);
        f32 distSq = ml::CVec3::dot(delta, delta);
        if (!isInDrawDistance(type, distSq)) {
            continue;
        }
        if (type->mKind == 1) {
            mSeenBits[list->mElem >> 5] |= 1 << (list->mElem & 0x1F);
            mG3dMgr.showModel(mScene, type->mData, idx, desc);
            continue;
        }
        LODElem* elem = &mElems[list->mElem];
        s32 slot;
        if (type->mFlags & LODTypeDesc::FLAG_IN_BLOCK) {
            if (!mG3dMgr.acquireBlock(&mMemMan, type->mData, &slot)) {
                continue;
            }
            elem->mFlags |= LODElem::FLAG_IN_BLOCK;
        } else {
            slot = list->mType;
            elem->mFlags &= ~LODElem::FLAG_IN_BLOCK;
        }
        mSeenBits[list->mElem >> 5] |= 1 << (list->mElem & 0x1F);
        f32 radiusSq = desc->mRadius * desc->mRadius;
        if (radiusSq < distSq) {
            f32 depth = mViewDir.dot(delta);
            if (depth <= 0.0f) {
                f32 along = depth * mViewDirInvLenSq;
                if (radiusSq < along * along) {
                    continue;
                }
                nw4r::math::VEC3Scale(side, mViewDir, along);
                nw4r::math::VEC3Sub(side, delta, side);
                f32 limit = along * mConeSlope + desc->mRadius * mConeRadiusScale;
                if (ml::CVec3::dot(side, side) > limit * limit) {
                    continue;
                }
            } else {
                f32 along = depth * mViewDirInvLenSq;
                nw4r::math::VEC3Scale(side, mViewDir, along);
                nw4r::math::VEC3Sub(side, delta, side);
                f32 limit = along * mConeSlope + desc->mRadius * mConeRadiusScale;
                if (ml::CVec3::dot(side, side) > limit * limit) {
                    continue;
                }
            }
            if ((mDrawFlags & DRAW_HIDDEN_TEST) && (desc->mFlags & LODElemDesc::FLAG_CAN_BE_HIDDEN)) {
                ml::CVec3 elemPos = desc->mPos;
                if (ScnColi_IsHidden(&mViewPos, &elemPos)) {
                    continue;
                }
            }
        }
        if (elem->mAlpha != 0) {
            elem->mSlot = slot;
            linkElementToChains(elem, list->mType, &delta);
        }
    }
}

// The same for the elements that move, which can be anywhere and are not in a box.
// Each takes the first type that is near enough, and gets the matrix it is drawn with.
void LOD::LODManager::linkAnimElements() {
    if (mAnimDescCount == 0) {
        return;
    }
    LODAnimElem* out = mAnims;
    LODAnimDesc* d = mAnimDescs;
    ml::CVec3 delta;
    ml::CVec3 side;
    for (int i = 0; i < mAnimDescCount; i++, d++) {
        int typeCount = d->mTypeCount;
        const monado::be_u16* elems = mFile->getData<monado::be_u16>(d->mElemOffset);
        for (int j = 0; j < d->mElemCount; j++, out++) {
            LODElem* elem = &mElems[elems[j]];
            if (elem->mFlags & LODElem::FLAG_HIDDEN) {
                continue;
            }
            LODElemDesc* desc = &mElemDescs[elems[j]];
            nw4r::math::VEC3Sub(delta, out->mPos, mViewPos);
            f32 distSq = ml::CVec3::dot(delta, delta);
            for (int k = 0; k < typeCount; k++) {
                LODTypeDesc* type = &mTypes[d->mTypes[k]];
                if (!isInDrawDistance(type, distSq)) {
                    continue;
                }
                s32 slot;
                if (type->mKind == 1) {
                    mG3dMgr.showModel(mScene, type->mData, elems[j], desc);
                    break;
                }
                if (type->mFlags & LODTypeDesc::FLAG_IN_BLOCK) {
                    if (!mG3dMgr.acquireBlock(&mMemMan, type->mData, &slot)) {
                        continue;
                    }
                    elem->mFlags |= LODElem::FLAG_IN_BLOCK;
                } else {
                    slot = d->mTypes[k];
                    elem->mFlags &= ~LODElem::FLAG_IN_BLOCK;
                }
                f32 radiusSq = desc->mRadius * desc->mRadius;
                if (radiusSq < distSq) {
                    f32 depth = mViewDir.dot(delta);
                    if (depth <= 0.0f) {
                        f32 along = depth * mViewDirInvLenSq;
                        if (radiusSq < along * along) {
                            continue;
                        }
                        nw4r::math::VEC3Scale(side, mViewDir, along);
                        nw4r::math::VEC3Sub(side, delta, side);
                        f32 limit = along * mConeSlope + desc->mRadius * mConeRadiusScale;
                        if (ml::CVec3::dot(side, side) > limit * limit) {
                            continue;
                        }
                    } else {
                        f32 along = depth * mViewDirInvLenSq;
                        nw4r::math::VEC3Scale(side, mViewDir, along);
                        nw4r::math::VEC3Sub(side, delta, side);
                        f32 limit = along * mConeSlope + desc->mRadius * mConeRadiusScale;
                        if (ml::CVec3::dot(side, side) > limit * limit) {
                            continue;
                        }
                    }
                }
                if (elem->mAlpha == 0) {
                    continue;
                }
                elem->mSlot = slot;
                linkElementToChains(elem, d->mTypes[k], &delta);
                if (d->mFlags & LODAnimDesc::FLAG_TURN) {
                    f32 angle = out->mAngle;
                    bool rotated = false;
                    ml::CMat34 rot;
                    out->mMtx.set(
                        desc->mMtx[0], desc->mMtx[1], desc->mMtx[2], 0.0f,
                        desc->mMtx[3], desc->mMtx[4], desc->mMtx[5], 0.0f,
                        desc->mMtx[6], desc->mMtx[7], desc->mMtx[8], 0.0f);
                    if (d->mFlags & LODAnimDesc::FLAG_TURN_X) {
                        rot.setRotX(ml::math::degToRad(angle * d->mTurnX));
                        rotated = true;
                    }
                    if (d->mFlags & LODAnimDesc::FLAG_TURN_Y) {
                        if (rotated) {
                            rot.addRotY(ml::math::degToRad(angle * d->mTurnY));
                        } else {
                            rot.setRotY(ml::math::degToRad(angle * d->mTurnY));
                            rotated = true;
                        }
                    }
                    if (d->mFlags & LODAnimDesc::FLAG_TURN_Z) {
                        if (rotated) {
                            rot.addRotZ(ml::math::degToRad(angle * d->mTurnZ));
                        } else {
                            rot.setRotZ(ml::math::degToRad(angle * d->mTurnZ));
                        }
                    }
                    ml::CMat34::mul(out->mMtx, rot, out->mMtx);
                    out->mMtx.m[0][3] = out->mPos.x;
                    out->mMtx.m[1][3] = out->mPos.y;
                    out->mMtx.m[2][3] = out->mPos.z;
                } else {
                    out->mMtx.set(
                        desc->mMtx[0], desc->mMtx[1], desc->mMtx[2], out->mPos.x,
                        desc->mMtx[3], desc->mMtx[4], desc->mMtx[5], out->mPos.y,
                        desc->mMtx[6], desc->mMtx[7], desc->mMtx[8], out->mPos.z);
                }
                break;
            }
        }
    }
}

// Looks the named textures up in the model of setPaletteModel, once.
void LOD::LODManager::findNamedTextures() {
    u32 flags = mFlags;
    if (!(flags & FLAG_PALETTE_MODEL)) return;
    if (!(flags & FLAG_TEX_NAMES)) return;
    bool notFound = true;
    CScnItemList* items = mScene->mItemPool->lookupSubPool(CScnItem::ITEM_MODEL);
    CScnItemList::iterator end = items->end();
    for (CScnItemList::iterator it = items->begin(); it != end; ++it) {
        if (*it != mPaletteModel) continue;
        notFound = false;
        if (mFlags & FLAG_TEX_NAMES_FOUND) break;
        mFlags |= FLAG_TEX_NAMES_FOUND;
        LODTexNameGroup* group = (LODTexNameGroup*)((u8*)mFile + mFile->mTexNameOffset);
        const monado::be_u32* names = group->mNameOffsets;
        CScnItemModelNw4r* model = dynamic_cast<CScnItemModelNw4r*>(*it);
        if (model == nullptr) break;
        nw4r::g3d::ResMdl mdl(model->mResMdl);
        int numEntries = mdl.GetResTexPlttInfoOffsetFromTexNameNumEntries();
        int count = group->mCount;
        for (int i = 0; i < count; i++) {
            const char* name = (const char*)group + names[i];
            for (int j = 0; j < numEntries; j++) {
                nw4r::g3d::ResTexPlttInfoOffset offset = mdl.GetResTexPlttInfoOffsetFromTexName((unsigned long)j);
                mTexPlttInfos[i] = offset.GetResTexPlttInfo(0);
                if (strcmp(mTexPlttInfos[i].GetName(), name) == 0) break;
            }
        }
        break;
    }
    if (notFound) {
        mFlags &= ~(FLAG_PALETTE_MODEL | FLAG_TEX_NAMES_FOUND);
        mPaletteModel = nullptr;
    }
}

// Takes an element out of the active list.
void LOD::LODManager::unlinkElement(LODElem* elem) {
    if (!(elem->mFlags & LODElem::FLAG_ACTIVE)) return;
    elem->mFlags &= ~LODElem::FLAG_ACTIVE;
    if (mActiveTail == nullptr || mActiveHead == nullptr) {
        elem->mNextActive = sLodLinkSentinel[0];
        return;
    }
    if (mActiveHead == elem) {
        int next = elem->mNextActive;
        if (next != sLodLinkSentinel[0]) {
            mActiveHead = &mElems[next];
        } else {
            mActiveHead = nullptr;
            mActiveTail = nullptr;
        }
    } else {
        // Find the element before it.
        u32 sentinel;
        s16 elemIdx = elem->mIndex;
        int idx = mActiveHead->mIndex;
        sentinel = sLodLinkSentinel[0];
        while ((u32)idx != sentinel) {
            LODElem* p = &mElems[idx];
            if (p->mNextActive == elemIdx) {
                p->mNextActive = elem->mNextActive;
                if (mActiveTail == elem) mActiveTail = p;
                break;
            }
            idx = p->mNextActive;
        }
    }
    elem->mNextActive = sLodLinkSentinel[0];
}

// PC version: how much of a step per update this picture takes. The two pictures of an update share it.
static s32 getPictureStep(s32 step) {
    switch (ml::picture_pair::gPicture) {
    case ml::picture_pair::Picture::First: return step / 2;
    case ml::picture_pair::Picture::Second: return step - step / 2;
    default: return step;
    }
}

// Links an element into the draw chains of its type. `delta` is the way from the camera
// to it: some types fade out close to the camera.
void LOD::LODManager::linkElementToChains(
    LODElem* elem, u16 typeIndex, const ml::CVec3* delta) {
    LODTypeDesc* desc = &mTypes[typeIndex];
    int base = typeIndex * 6;
    s32 translucent = 0;
    s32 faded = 0;
    mTypeFlags |= desc->mFlags;
    mDrawFlags |= DRAW_ANY;
    if (elem->mAlpha != 0xff) {
        translucent = 1;
        faded = 1;
    } else if (elem->mFlags & LODElem::FLAG_FADED) {
        translucent = 1;
    }
    if (desc->mFlags & LODTypeDesc::FLAG_NEAR_FADE) {
        f32 dist2 = delta->x * delta->x + delta->z * delta->z;
        s32 t = elem->mNearAlpha;
        if (dist2 < desc->mFadeDistanceSq) {
            t -= getPictureStep(26);
            if (t < 0) {
                t = 0;
            } else {
                translucent = 1;
                faded = 1;
            }
        } else {
            t += getPictureStep(51);
            if (t > 0xff) {
                t = 0xff;
            } else {
                translucent = 1;
                faded = 1;
            }
        }
        elem->mNearAlpha = (s16)t;
    }
    if (translucent) {
        if (faded && (desc->mFlags & LODTypeDesc::FLAG_OPAQUE)) {
            elem->mFlags |= LODElem::FLAG_SKIP_OPAQUE | LODElem::FLAG_OPAQUE_LATE | LODElem::FLAG_FADED;
            if (desc->mFlags & LODTypeDesc::FLAG_TRANSLUCENT) {
                elem->mFlags |= LODElem::FLAG_DRAW_BOTH;
            } else {
                elem->mFlags &= ~LODElem::FLAG_DRAW_BOTH;
                mDrawFlags |= DRAW_TRANSLUCENT;
                if (mTypeChains[base + 2] != nullptr) {
                    mTypeChains[base + 3]->mLinks[1] = elem->mIndex;
                } else {
                    mTypeChains[base + 2] = elem;
                }
                mTypeChains[base + 3] = elem;
                return;
            }
        } else {
            elem->mFlags &= ~LODElem::FLAG_FADED;
            elem->mFlags &= ~LODElem::FLAG_SKIP_OPAQUE;
            elem->mFlags &= ~LODElem::FLAG_OPAQUE_LATE;
            elem->mFlags &= ~LODElem::FLAG_DRAW_BOTH;
        }
    }
    for (int i = 0, w = base; i < 3; i++, w += 2) {
        if (desc->mFlags & (LODTypeDesc::FLAG_OPAQUE << i)) {
            mDrawFlags |= (DRAW_OPAQUE << i);
            if (mTypeChains[w] != nullptr) {
                mTypeChains[w + 1]->mLinks[i] = elem->mIndex;
            } else {
                mTypeChains[w] = elem;
            }
            mTypeChains[w + 1] = elem;
        }
    }
}

// Joins the chains of all types to one chain per draw pass, for the elements of the
// file and for those of the blocks.
void LOD::LODManager::joinTypeChains(int typeCount) {
    LODElem* fileTails[3] = { nullptr, nullptr, nullptr };
    LODElem* blockTails[3] = { nullptr, nullptr, nullptr };
    int bound = typeCount * 6;
    int w = 0;
    while (w < bound) {
        for (int i = 0; i < 3; i++, w += 2) {
            LODElem* elem = mTypeChains[w];
            if (elem != nullptr) {
                if (elem->mFlags & LODElem::FLAG_IN_BLOCK) {
                    if (blockTails[i] != nullptr) {
                        blockTails[i]->mLinks[i] = elem->mIndex;
                    } else {
                        mBlockChains[i] = elem;
                    }
                    blockTails[i] = mTypeChains[w + 1];
                } else {
                    if (fileTails[i] != nullptr) {
                        fileTails[i]->mLinks[i] = elem->mIndex;
                    } else {
                        mFileChains[i] = elem;
                    }
                    fileTails[i] = mTypeChains[w + 1];
                }
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        if (fileTails[i] != nullptr) {
            fileTails[i]->mLinks[i] = (u16)sLodLinkSentinel[0];
        }
        if (blockTails[i] != nullptr) {
            blockTails[i]->mLinks[i] = (u16)sLodLinkSentinel[0];
        }
    }
}

// Advances the animation of an element, and its collision when it has one.
void LOD::LODManager::updateElementAnim(LODElem* elem) {
    if ((elem->mFlags & LODElem::FLAG_HAS_GROUPS) && (elem->mFlags & LODElem::FLAG_GROUP_FADE)) {
        s32 cnt = elem->mGroupFrame;
        if (cnt + 1 >= GROUP_FADE_FRAMES) {
            elem->mFlags &= ~LODElem::FLAG_GROUP_FADE;
            LODElemDesc* elemDesc = &mElemDescs[elem->mIndex];
            if (elemDesc->mFrameCount == 0) {
                unlinkElement(elem);
            }
        } else {
            elem->mGroupFrame = cnt + 1;
        }
    }
    if ((elem->mFlags & LODElem::FLAG_STOPPED) != 0 || (elem->mFlags & LODElem::FLAG_HIDDEN) != 0) {
        return;
    }
    {
        LODElemDesc* desc = &mElemDescs[elem->mIndex];
        f32 lo;
        f32 hi = elem->mEndFrame; 
        lo = 0.0f;
        f32 orig;
        f32 step;
        if (desc->mFlags & LODElemDesc::FLAG_HAS_SPEED) {
            f32 base = 0.1f * (f32)desc->mSpeed;
            step = base * mFrameStep;
        } else {
            step = mFrameStep;
        }

        if (desc->mFlags & LODElemDesc::FLAG_HAS_COLI) {
            orig = elem->mFrame;
            LODColiRecord* rec = &mColiRecords[desc->mColiIndex];
            if (rec->mFlags & LODColiRecord::FLAG_LOOP_FRAME) {
                f32 th = (f32)rec->mLoopFrame;
                if (orig >= th) {
                    u32 reverse = elem->mFlags & LODElem::FLAG_REVERSE;
                    if (reverse) {
                        hi = th;
                    }
                    if (!reverse) {
                        lo = th;
                    }
                }
            }
            step = stepFrame(elem, step, lo, hi);
            if (orig != elem->mFrame || (elem->mFlags & LODElem::FLAG_FRAME_SET)) {
                int changed = 0;
                u32 oldFlags = elem->mFlags;
                u32 newFlags = oldFlags & ~LODElem::FLAG_FRAME_SET;
                elem->mFlags = newFlags;
                if (oldFlags & LODElem::FLAG_STOP_NEXT) {
                    // Stopped: stay at the last frame.
                    elem->mFrame = orig;
                    newFlags &= ~LODElem::FLAG_STOP_NEXT;
                    newFlags |= LODElem::FLAG_STOPPED;
                    elem->mFlags = newFlags;
                    changed = 1;
                }
                f32 oldFrame = elem->mFrame;
                f32 frame = oldFrame + step * mColiLeadFrames;
                sLodFrame = frame;
                sLodFrameInt = (s16)frame;
                if (rec->mFlags & LODColiRecord::FLAG_VISIBILITY) {
                    if (ColiLodLookupRecordBin(rec) != 0) {
                        CScnColiHandle* p = getScnHandle();
                        p->enableVolume(desc->mId);
                    } else {
                        CScnColiHandle* p = getScnHandle();
                        p->disableVolume(desc->mId);
                    }
                }
                if (rec->mFlags & LODColiRecord::FLAG_MOVES) {
                    LOD::LODObjectDraw::updateColiMatrices(rec->mTypeIndex, desc, elem->mMoverEntry);
                    if (changed) {
                        CScnColiHandle* p = getScnHandle();
                        p->clearMoverMoved(elem->mMoverEntry);
                    }
                }
            } else {
                if (rec->mFlags & LODColiRecord::FLAG_MOVES) {
                    CScnColiHandle* p = getScnHandle();
                    p->clearMoverMoved(elem->mMoverEntry);
                }
            }
        } else {
            step = stepFrame(elem, step, lo, hi);
        }
    }
}

// Moves the elements of the LODAnimDescs along their line; they fade in and out at
// its ends.
void LOD::LODManager::updateAnimElements() {
    int descCount = mAnimDescCount;
    if (descCount == 0) return;
    LODAnimDesc* desc = mAnimDescs;
    LODAnimElem* anim = mAnims;
    nw4r::math::VEC3 travel;
    // The directions of the elements with one of their own follow the descriptors.
    u8* ownDir = (u8*)desc + descCount * sizeof(LODAnimDesc);
    for (int i = 0; i < mAnimDescCount; i++, desc++) {
        f32 invPeriod = 1.0f / desc->mPeriod;
        f32 speed = desc->mDistance * invPeriod;
        const monado::be_u16* elemIndex = mFile->getData<monado::be_u16>(desc->mElemOffset);
        for (int j = 0; j < desc->mElemCount; j++, elemIndex++, anim++) {
            LODElemDesc* elemDesc = &mElemDescs[*elemIndex];
            if (!(desc->mFlags & LODAnimDesc::FLAG_STILL)) {
                f32 time;
                if (elemDesc->mFlags & LODElemDesc::FLAG_HAS_SPEED) {
                    time = anim->getTime() + elemDesc->mSpeed * 0.1f * mFrameStep;
                } else {
                    time = anim->getTime() + mFrameStep;
                }
                if (desc->mPeriod <= time) time -= desc->mPeriod;
                anim->mTime = time;
                static f32 scale = 1.0f / sLodAnimFadeFrames;
                s32 alpha = 0xff;
                LODElem* elem = &mElems[*elemIndex];
                if (anim->getTime() >= desc->mPeriod - sLodAnimFadeFrames) {
                    alpha = (s32)(scale * (255.0f * (desc->mPeriod - anim->getTime())));
                } else if (anim->getTime() <= sLodAnimFadeFrames) {
                    alpha = (s32)(scale * (255.0f * anim->getTime()));
                }
                elem->mAlpha = (s16)alpha;
            }
            if (elemDesc->mFlags & LODElemDesc::FLAG_OWN_MOVE_DIR) {
                nw4r::math::VEC3Scale(&travel, ((const ml::FileVec3*)ownDir)->get(), speed * anim->getTime());
                ownDir += sizeof(nw4r::math::VEC3);
            } else {
                nw4r::math::VEC3Scale(&travel, desc->mMoveDir.get(), speed * anim->getTime());
            }
            anim->mPos = ml::CVec3(elemDesc->mPos.x + travel.x, elemDesc->mPos.y + travel.y,
                                  elemDesc->mPos.z + travel.z);
            anim->mAngle = invPeriod * anim->getTime() * 360.0f * anim->getSpeed();
        }
    }
}

// Collects the lights of the scene that shine on the map.
void LOD::LODManager::collectLights(const nw4r::math::MTX34* viewMtx) {
    Mtx mtx;
    *(nw4r::math::MTX34*)mtx = *viewMtx;
    PSMTXInverse(mtx, mtx);
    mG3dMgr.clearLights();
    mG3dMgr.resetLightColor();

    CLightEnv& env = mScene->mLightMan->mLight->mEnv;
    for (int g = 0; g < 3; g++) {
        sLodAttnFnTable[g] = GX_AF_NONE;
        const int slot = CLightEnv::SLOT_SUNLESS_MAP + g;
        CLight* d = env.mSlotPtrs[slot];
        s32 count = env.mSlotMax[slot];
        int seen = 0;
        for (int i = 0; i < count; i++, d++) {
            if (d->isEnabled()) {
                mG3dMgr.addLight(d, mtx, g);
                seen++;
            }
        }
        if (seen != 0) {
            sLodDiffuseFnTable[g] = GX_DF_CLAMP;
        } else {
            sLodDiffuseFnTable[g] = GX_DF_NONE;
        }
    }
}

// Draw callback of the opaque pass.
void LOD::LODManager::drawOpaqueProc(nw4r::g3d::ScnProc* proc, bool opa) {
    CView* view = CView::getCurrentView();
    CScnItemCamera* camera = CScn::getCurrentScene()->findViewCamera(view);
    LOD::LODManager* manager = (LOD::LODManager*)proc->GetUserData();
    if (opa) {
        if (getScnRootPtr(CScn::getCurrentScene())->mInBloomPass == 0) {
            manager->updateView(camera->getLocalMtx(), camera->getFovY());
        }
        manager->draw(camera->getLocalMtx(), opa);
    }
}

// Draw callback of the translucent pass.
void LOD::LODManager::drawTranslucentProc(nw4r::g3d::ScnProc* proc, bool opa) {
    if (!opa) {
        CScn* scn = CScn::getCurrentScene();
        CScnRootNw4r* root = getScnRootPtr(scn);
        if (root->mInBloomPass != 0) {
            return;
        }
        CView* view = CView::getCurrentView();
        CScnItemCamera* camera = CScn::getCurrentScene()->findViewCamera(view);
        LOD::LODManager* manager = (LOD::LODManager*)proc->GetUserData();
        // PC version
        if (manager->mBeforeTranslucent != nullptr) {
            manager->mBeforeTranslucent();
        }
        sDrawnShortened = manager->mIsShortened ? &manager->mShortened : nullptr;
        manager->draw(camera->getLocalMtx(), opa);
        sDrawnShortened = nullptr;
    }
}

// PC version: more than the 16 of the Wii with a longer drawing distance, where more is in reach.
static int getUsableSlots() {
    return sDistanceScale > 1.0f ? LOD::LODG3dMgr::MAX_SLOTS : 16;
}

void LOD::LODG3dMgr::setup(nw4r::g3d::ResFileData* resFile, CScn* scene) {
    MEMAllocator* alloc = getScnAllocP(scene);
    u32 size;
    nw4r::g3d::ScnGroup* grp = nw4r::g3d::ScnGroup::Construct(alloc, &size, MAX_SLOTS);
    mGroup = grp;
    nw4r::g3d::ScnGroup* group = getScnGroupChild(scene, 7);
    group->PushBack(grp);
    if (resFile != nullptr) {
        mResFile = nw4r::g3d::ResFile(resFile);
        mResFile.Init();
        mResFile.Bind(mResFile);
    }
    for (int i = 0; i < MAX_SLOTS; i++) {
        mSlots[i].mObject = nullptr;
        mSlots[i].mId = -1;
        mSlots[i].field_0x08 = 0;
        mSlots[i].mFlags = 0;
    }
    for (int i = 0; i < MAX_SLOTS; i++) {
        mBlocks[i].mBlock = nullptr;
        mBlocks[i].mId = -1;
        mBlocks[i].mFlags = 0;
    }
}

// Shows a model of the file as element `elem` for this frame.
int LOD::LODG3dMgr::showModel(CScn* scene, u32 mdlIdx, u32 elem, const LODElemDesc* desc) {
    return showModelInSlot(scene, &mResFile, ((u16)elem << 16) | mdlIdx, mdlIdx, desc);
}

// PC version. The slot of a block, or -1 if it is not in use.
s16 LOD::LODG3dMgr::findBlock(s32 id) const {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (mBlocks[i].mId == id && mBlocks[i].mBlock != nullptr) {
            return (s16)i;
        }
    }
    return -1;
}

// Finds a loaded block, or starts to load it. False while it is not there yet.
s32 LOD::LODG3dMgr::acquireBlock(LOD::LODMemMan* memMan, s32 id, s32* outSlot) {
    s32 slot = -1;

    for (int i = 0; i < MAX_SLOTS; i++) {
        if (mBlocks[i].mId == id) {
            slot = i;
            mBlocks[i].mFlags |= LODBlockSlot::FLAG_USED;
            break;
        }
    }

    if (slot < 0) {
        LODBlockHeader* block = memMan->requestBlock(id);
        if (block != nullptr) {
            for (int j = 0; j < getUsableSlots(); j++) {
                if (mBlocks[j].mId >= 0) {
                    continue;
                }
                slot = j;
                mBlocks[j].mId = (s16)id;
                mBlocks[j].mBlock = block;
                mBlocks[j].mFlags |= LODBlockSlot::FLAG_USED;
                mBlocks[j].mResFile = nw4r::g3d::ResFile(block->getData<void>(block->mTexFileOffset));
                mBlocks[j].mResFile.Init();
                break;
            }
            // PC version: with a longer drawing distance there can be more blocks than slots
            if (slot < 0) {
                memMan->freeBlock(memMan, block);
                return 0;
            }
        } else {
            return 0;
        }
    }

    *outSlot = slot;
    return 1;
}

int LOD::LODG3dMgr::showModelInSlot(CScn* scene, nw4r::g3d::ResFile* resFile, u32 id,
                                     int mdlIdx, const LODElemDesc* desc) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (mSlots[i].mObject != nullptr && mSlots[i].mId == id) {
            mSlots[i].mFlags |= LODModelSlot::FLAG_USED;
            return 1;
        }
    }
    for (int i = 0; i < getUsableSlots(); i++) {
        if (mSlots[i].mObject == nullptr) {
            nw4r::g3d::ResMdl resMdl = resFile->GetResMdl(mdlIdx);
            u32 p;
            nw4r::g3d::ScnMdl* scnMdl = (mSlots[i].mObject =
                nw4r::g3d::ScnMdl::Construct(getScnAlloc(scene), &p, resMdl, 0, 2));
            mGroup->PushBack(scnMdl);
            nw4r::math::MTX34 mtx;
            mtx._03 = desc->mPos.x;
            mtx._13 = desc->mPos.y;
            mtx._23 = desc->mPos.z;
            mtx._00 = desc->mMtx[0];
            mtx._01 = desc->mMtx[1];
            mtx._02 = desc->mMtx[2];
            mtx._10 = desc->mMtx[3];
            mtx._11 = desc->mMtx[4];
            mtx._12 = desc->mMtx[5];
            mtx._20 = desc->mMtx[6];
            mtx._21 = desc->mMtx[7];
            mtx._22 = desc->mMtx[8];
            mSlots[i].mObject->SetMtx(nw4r::g3d::ScnObj::MTX_LOCAL, mtx);
            mSlots[i].mId = id;
            mSlots[i].mFlags |= LODModelSlot::FLAG_USED;
            return 1;
        }
    }
    return 0;
}

// Removes the models and blocks that no element asked for in this frame.
void LOD::LODG3dMgr::removeUnused(LOD::LODMemMan* memMan) {
    int i = 0;
    do {
        if (mSlots[i].mObject != nullptr) {
            u16 flags = mSlots[i].mFlags;
            if (flags & LODModelSlot::FLAG_REMOVED) {
                mSlots[i].mObject->Destroy();
                mSlots[i].mObject = nullptr;
                mSlots[i].mFlags = 0;
            } else {
                if (!(flags & LODModelSlot::FLAG_USED)) {
                    mSlots[i].mFlags = flags | LODModelSlot::FLAG_REMOVED;
                    mGroup->Remove(mSlots[i].mObject);
                } else {
                    mSlots[i].mFlags = flags & 0xFFFD;
                }
                mSlots[i].mFlags &= ~LODModelSlot::FLAG_USED;
            }
        }
        i++;
    } while (i < MAX_SLOTS);

    i = 0;
    do {
        if (mBlocks[i].mBlock != nullptr) {
            if (!(mBlocks[i].mFlags & LODBlockSlot::FLAG_USED)) {
                LOD::LODMemMan::freeBlock(memMan, mBlocks[i].mBlock);
                mBlocks[i].mBlock = nullptr;
                mBlocks[i].mId = -1;
            }
            mBlocks[i].mFlags = 0;
        }
        i++;
    } while (i < MAX_SLOTS);
}

void LOD::LODG3dMgr::destroyAllG3dObjects() {
    int i = 0;
    while (i < MAX_SLOTS) {
        if (mSlots[i].mObject) {
            mGroup->Remove(mSlots[i].mObject);
            mSlots[i].mObject->Destroy();
            mSlots[i].mObject = nullptr;
        }
        i++;
    }
    if (mGroup) {
        mGroup->Destroy();
        mGroup = nullptr;
    }
}

// Takes the models out of the scene without destroying them.
void LOD::LODG3dMgr::removeFromScene(CScn* scene) {
    if (mGroup != nullptr) {
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (mSlots[i].mObject != nullptr) {
                mGroup->Remove(mSlots[i].mObject);
            }
        }
    }
    if (scene != nullptr) {
        if (mGroup != nullptr) {
            getScnGroupChild(scene, 7)->Remove(mGroup);
        }
    }
}

void LOD::LODG3dMgr::clearLights() {
    for (int i = 0; i < 3; i++) {
        mLightGroups[i].mLightCount = 0;
        mLightGroups[i].mScaledMask = 0;
        mLightGroups[i].mLightMask = 0;
    }
}

void LOD::LODG3dMgr::resetLightColor() {
    GXColor zero = {0, 0, 0, 0};
    GXInitLightColor(&mLight, zero);
}

// Adds a light to a light group.
void LOD::LODG3dMgr::addLight(CLight* light, const Mtx viewMtx, int group) {
    if (mLightGroups[group].mLightCount >= 8) return;
    LODLightGroup* lights = &mLightGroups[group];
    const int& type = light->mType;
    if (type == CLight::TYPE_POINT || type == CLight::TYPE_SPOT) {
        sLodAttnFnTable[group] = GX_AF_SPOT;
    } else {
        lights->mScaledMask |= 1 << lights->mLightCount;
    }
    f32 intensity = light->mIntensity;
    ml::CCol4 color = light->getScaledColor(intensity);
    lights->mLightColors[lights->mLightCount] = color;
    light->initGXLight(&lights->mLightObjs[lights->mLightCount], viewMtx);
    lights->mLightMask |= 1 << lights->mLightCount;
    lights->mLightCount++;
}
