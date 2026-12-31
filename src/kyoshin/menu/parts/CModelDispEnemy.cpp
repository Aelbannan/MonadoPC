// See CModelDispEnemy.hpp.

#include "kyoshin/menu/parts/CModelDispEnemy.hpp"

#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/ResToken.hpp"
#include "kyoshin/action/CActParamAnim.hpp"
#include "kyoshin/cf/CMcaFile.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfRes.hpp"
#include "kyoshin/cf/IResInfo.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/object/CObjectState.hpp"
#include "kyoshin/menu/parts/CModelDispEquip.hpp"
#include "libs/monolib/src/scn/CMdlAnmEye.hpp"
#include "libs/monolib/src/scn/CScnItemAnim.hpp"
#include "libs/monolib/src/scn/CScnItemModelNw4r.hpp"
#include "monado/config.hpp"
#include "monolib/core/CTaskManager.hpp"
#include "monolib/core/CView.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScnVirtualLight.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CEventFile.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr u32 kSceneSize = 0x200000;
constexpr s32 kReserve = 0x800000; // of the memory, which the file leaves free
constexpr int kReadDelay = 8; // frames, so that not every enemy is read that the cursor passes
constexpr f32 kFade = 0.125f; // per frame
constexpr f32 kTurn = 0.6f, kPitch = 0.15f; // radians: a little from the side and from above
constexpr f32 kMargin = 1.25f; // for what is around the bones
constexpr f32 kLeastOfBox = 0.85f; // of the box, which has room for more than the enemy: for shells and the like, without bones
constexpr f32 kMostOfBox = 1.7f; // times the bones: some boxes are far too large
constexpr f32 kReach = 0.25f; // of the size of the enemy, from its joints to the ends of its limbs
constexpr f32 kFollow = 0.08f; // of the way to where the camera should be, per frame

// Joints, and further parts such as ears and tails
bool isJoint(const char* bone) { return bone[0] == 'J' || std::strncmp(bone, "EX", 2) == 0; }

// Points for effects, of which those up to ep099 are mostly at the ends of limbs. Some are far away from the enemy
bool isEnd(const char* bone) { return std::strncmp(bone, "ep0", 3) == 0; }

} // namespace

void CModelDispEnemy::open(CScn* menuScene) {
    CTaskGame* game = CTaskGame::getInstance();
    mView = game->getThread()->pssCreateView("CModelDispEnemy", game->getView(), 0);
    mView->setRect(cf::CfGameManager::getMainView()->getRect());
    mView->setClearColor(ml::CCol4(0.0f, 0.0f, 0.0f, 0.0f));
    mView->setColorClear(false);

    ScnInitParam param(menuScene, 0.0f, 0x20, 0x20, 0x10);
    mScene = CScnNw4r::create(CTaskManager::GetRootProcScn(), "CModelDispEnemyScn", kSceneSize, mtl::MemManager::getHandleMEM2(), &param);
    mScene->setView(mView, 0);
#ifdef TARGET_PC
    // As in CPartyStateWin: otherwise parts of it are missing until their pipelines are done
    getScnG3dRoot(mScene)->SetScnRootFlag(nw4r::g3d::ScnRoot::SCNROOTFLAG_BLOCKING_DRAWS, 1);
#endif
    mScene->getVirtualLight()->initLights2();
}

void CModelDispEnemy::close() {
    closeFileHandle(&mFile);
    release();
    if (mScene != nullptr) {
        mScene->mStopped = 1;
        mScene->SetRemove();
        mScene = nullptr;
    }
    if (mView != nullptr) {
        CTaskGame::getInstance()->getThread()->pssDetachView(mView->mWorkID);
        mView->wkSetEvent(CWorkThread::EVT_EXIT);
        mView = nullptr;
    }
    mWanted = mLoaded = 0;
}

void CModelDispEnemy::show(const char* resource) {
    const u32 wanted = resource != nullptr && *resource != '\0' ? parseTokenFile(resource) : 0;
    if (wanted != mWanted) {
        mWanted = wanted;
        mFramesWanted = 0;
    }
}

bool CModelDispEnemy::attach(CEventFile* event) {
    if (mFile == nullptr || event->mFileHandle != mFile) {
        return false;
    }
    if (event->mResult == CBM_DONE) {
        mData = mFile->mData;
        mFile->mData = nullptr;
    }
    mFile = nullptr;
    return true;
}

void CModelDispEnemy::hide() {
    if (mScene != nullptr) {
        mScene->setDrawEnabled(0);
    }
}

bool CModelDispEnemy::isShown() const { return mModel != nullptr && mTransparency < 1.0f && mScene->mDrawEnabled != 0; }

void CModelDispEnemy::update(IWorkEvent* page, f32 x, f32 y, f32 width, f32 height, u8 alpha) {
    if (mScene == nullptr) {
        return;
    }
    place(x, y, width, height);
    mScene->setDrawEnabled(mModel != nullptr && !cf::player_menus::isWaiting());

    mFramesWanted++;
    if (mLoaded != mWanted) {
        if (mModel != nullptr && mTransparency < 1.0f) {
            mTransparency = std::min(mTransparency + 2.0f * kFade, 1.0f);
        } else if (mFile == nullptr) { // a read that has begun ends first
            release();
            mLoaded = 0;
            if (mWanted != 0 && mFramesWanted >= kReadDelay) {
                read(page);
            }
        }
    } else if (mModel != nullptr) {
        if (pointCamera()) {
            mTransparency = std::max(mTransparency - kFade, 0.0f);
        }
    } else if (mData != nullptr) {
        build();
    }
    if (mModel != nullptr) {
        if (mMotion != nullptr) {
            mActParam.tickAnimFrame();
        }
        mModel->setTransparency(1.0f - (1.0f - mTransparency) * static_cast<f32>(alpha) / 255.0f);
    }
}

// The view covers the rectangle. A page beside another player is smaller, in the half of its owner
void CModelDispEnemy::place(f32 x, f32 y, f32 width, f32 height) {
    const ml::CRect16 full = cf::CfGameManager::getMainView()->getRect();
    const int half = cf::player_menus::getHalf();
    const monado::config::ViewExtent extent = monado::config::getViewExtent();
    const f32 zoom = half >= 0 ? getHalfScale(SHOP_SPLIT_SCALE) : 1.0f;
    const f32 scaleX = zoom / (CDeviceVI::getWidthScale() * extent.x), scaleY = zoom / extent.y;
    const f32 middle = static_cast<f32>(full.mSize.x) * (half < 0 ? 0.5f : half == 0 ? 0.25f : 0.75f);
    const ml::CRect16 rect(static_cast<s16>(middle + x * scaleX), static_cast<s16>(static_cast<f32>(full.mSize.y) * 0.5f + y * scaleY),
                           static_cast<s16>(width * scaleX), static_cast<s16>(height * scaleY));
    mView->setRect(rect);
    mAspect = width / height;
}

void CModelDispEnemy::read(IWorkEvent* page) {
    mLoaded = mWanted; // also if there is no such file, or no room for it: not again then
    ml::FixStr<64> path;
    if (formatToken(path, mWanted, 1, 1) == 0) {
        return;
    }
    const mtl::ALLOC_HANDLE memory = mtl::MemManager::getHandleMEM2();
    const int size = CDeviceFile::getFileSize(path.c_str(), 1);
    if (size <= 0 || size > static_cast<s32>(mtl::MemManager::getMaxAllocSize(memory)) - kReserve) {
        return;
    }
    mFile = CDeviceFile::readFile(memory, path.c_str(), page, 0, 0);
}

void CModelDispEnemy::build() {
    u32 size = 0;
    auto* model = static_cast<nw4r::g3d::ResFileData*>(findArchiveFile(mData, ARCHIVE_FILE_MODEL, &size));
    auto* motion = static_cast<ActParamStream*>(findArchiveFile(mData, ARCHIVE_FILE_MOTION, &size));
    mModel = model != nullptr ? mScene->loadModel(model, -1, 1) : nullptr;
    if (mModel == nullptr) {
        mtl::MemManager::deallocate(mData);
        mData = nullptr;
        return;
    }
    mModel->setEyeState(CMdlAnmEye::EYE_BLINK);
    if (motion != nullptr) {
        mMotion = initMcaFile(mScene, motion, "enemy");
        mActParam.initAnimState();
        mActParam.attachAnimObj(mModel, mMotion, motion);
        mActParam.mFlags.reset(CActParamAnim::ANIM_PLACED_BY_OWNER);
        mActParam.setModelPos(ml::CVec3(0.0f, 0.0f, 0.0f));
        mActParam.snapRotY(kTurn);
        mActParam.mFlags.set(CActParamAnim::ANIM_PLACED_BY_OWNER | CActParamAnim::ANIM_NO_GRAVITY | CActParamAnim::ANIM_NO_TURN);
        setActParamParent(&mActParam, this);
        mActParam.startAnimSlot(cf::ACTION_IDLE, 0, -1, 0);
    }
    mTransparency = 1.0f;
    mModel->setTransparency(mTransparency);
    mModel->setFixedLight(3, 0);
    mBones.clear();
    const nw4r::g3d::ResMdl resource = static_cast<CScnItemModelNw4r*>(mModel)->getResMdl();
    for (u32 i = 0; i < resource.GetResNodeNumEntries(); i++) {
        if (isJoint(resource.GetResNode(i).GetName())) mBones.push_back(i);
    }
    if (mBones.empty()) mBones.push_back(0); // the root
    mCameraDistance = 0.0f;
}

// So near that its bones just fit in all of its poses so far: the box of the resource is often far larger, and begins at the ground
// also for what flies. False while there is no pose yet
bool CModelDispEnemy::pointCamera() {
    if (!mModel->mFlags.test(SCN_MODEL_MTX_READY)) {
        return false;
    }
    const bool isFirst = mCameraDistance == 0.0f;
    const f32 sine = std::sin(kPitch), cosine = std::cos(kPitch);
    const auto getPoint = [&](u32 index) { // in the axes of the camera
        const nw4r::math::MTX34& bone = *mModel->getNodeMtxAt(index);
        return ml::CVec3(bone._03, bone._13 * cosine - bone._23 * sine, bone._13 * sine + bone._23 * cosine);
    };
    const auto include = [&](const ml::CVec3& point) {
        mLow = ml::CVec3(std::min(mLow.x, point.x), std::min(mLow.y, point.y), std::min(mLow.z, point.z));
        mHigh = ml::CVec3(std::max(mHigh.x, point.x), std::max(mHigh.y, point.y), std::max(mHigh.z, point.z));
    };
    if (isFirst) {
        mLow = mHigh = getPoint(mBones[0]);
    }
    for (const u32 index : mBones) {
        include(getPoint(index));
    }
    if (isFirst) { // the ends of limbs that are near the joints
        const ml::CVec3 low = mLow, high = mHigh;
        const f32 reach = kReach * std::max(high.x - low.x, high.y - low.y);
        const nw4r::g3d::ResMdl resource = static_cast<CScnItemModelNw4r*>(mModel)->getResMdl();
        for (u32 i = 0; i < resource.GetResNodeNumEntries(); i++) {
            if (!isEnd(resource.GetResNode(i).GetName())) {
                continue;
            }
            const ml::CVec3 point = getPoint(i);
            if (point.x > low.x - reach && point.x < high.x + reach && point.y > low.y - reach && point.y < high.y + reach) {
                mBones.push_back(i);
                include(point);
            }
        }
    }
    const ml::CVec3 box = mModel->mBox.mPoints[1] - mModel->mBox.mPoints[0];
    CScnItemCamera* camera = mScene->findCamera(-1);
    const f32 slope = std::tan(0.5f * camera->getFovY() * ml::deg2rad);
    const f32 boxWidth = box.x * std::cos(kTurn) + box.z * std::sin(kTurn);
    const f32 boxSize = kLeastOfBox * std::max(box.y, boxWidth / mAspect); // all that there is for a model with only a root
    const f32 bones = std::max(mHigh.y - mLow.y, (mHigh.x - mLow.x) / mAspect);
    const f32 extent = 0.5f * std::max(kMargin * bones, bones > 0.0f ? std::min(boxSize, kMostOfBox * bones) : boxSize);
    const f32 distance = std::max(0.5f * (mLow.z + mHigh.z) + 0.25f * (mHigh.z - mLow.z) + extent / slope, 0.1f);
    const f32 right = 0.5f * (mLow.x + mHigh.x), up = 0.5f * (mLow.y + mHigh.y);
    const f32 part = isFirst ? 1.0f : kFollow;
    mCameraDistance += (distance - mCameraDistance) * part;
    mCameraRight += (right - mCameraRight) * part;
    mCameraUp += (up - mCameraUp) * part;

    const ml::CVec3 middle(mCameraRight, mCameraUp * cosine, -mCameraUp * sine);
    camera->setNearFar(mCameraDistance * 0.02f, mCameraDistance * 10.0f);
    camera->pointAt(middle + ml::CVec3(0.0f, mCameraDistance * sine, mCameraDistance * cosine), middle, 0.0f);
    return true;
}

void CModelDispEnemy::release() {
    if (mData == nullptr) {
        return;
    }
    CDeviceVI::waitForDrawDone();
    if (mModel != nullptr) {
        if (mMotion != nullptr) {
            mActParam.releaseAnimObj(mMotion);
            mActParam.initAnimState();
            CScn::releaseItem(mMotion);
        }
        CScn::releaseItem(mModel);
        mMotion = nullptr;
        mModel = nullptr;
    }
    mtl::MemManager::deallocate(mData);
    mData = nullptr;
}
