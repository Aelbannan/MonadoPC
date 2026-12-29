// See SplitView.hpp.

#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "kyoshin/cf/SplitView.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfCamBase.hpp"
#include "kyoshin/cf/CfCamEventManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfRes.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/menu/CMenuFade.hpp"
#include "kyoshin/menu/CMenuSelectShop.hpp"
#include "kyoshin/menu/CMenuShopBuy.hpp"
#include "kyoshin/menu/CMenuShopSell.hpp"
#include "kyoshin/menu/CMenuTutorial.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <optional>

namespace cf {
namespace split_view {
namespace {

// The follow camera of the leader keeps some of its state in globals (CfCamShared). Those of the second camera are
// in their place while it does something.
class PartnerCamera : public CfCamFollow {
public:
    using CfCamFollow::CfCamFollow;

    virtual CPad* getActivePad() { return player_two::getPad(); }
    virtual u32 getEnemyId() {
        CfObjectActor* actor = getObjectActor(getTarget());
        return actor != nullptr ? actor->getTargetId() : 0;
    }
};

std::optional<PartnerCamera> sCamera;
CfCamShared sShared;
// Of the second player: what runs the shots of chain attacks and visions, with sCamera as its follow camera, and the
// one of its cameras that is in use. Inside of a SharedScope those of the leader.
std::optional<CfCamEventManager> sShots;
CfCamEventManager* sEvents = nullptr;
CfCam* sCurrent = nullptr;
bool sIsUpdating = false;

enum class Talk { None, InHalf, Full };
Talk sTalk = Talk::None; // decided once a frame, for all who draw
int sTalkHalf = 0;

void beginSecond() {
    CfCam::swapShared(sShared);
    CfGameManager::swapCameras(sCurrent, sEvents);
    sIsUpdating = true;
}

void endSecond() {
    sIsUpdating = false;
    CfGameManager::swapCameras(sCurrent, sEvents);
    CfCam::swapShared(sShared);
}

class SharedScope {
public:
    SharedScope() { beginSecond(); }
    ~SharedScope() { endSecond(); }
};

CScnItemCamera* findSceneCamera() {
    CScn* scene = CfRes::getScene();
    return scene != nullptr ? scene->findCamera(CSplitScreen::SECOND_CAMERA) : nullptr;
}

// Also while the right half is drawn, when the current camera is that of the second player.
CScnItemCamera* findLeaderCamera() {
    return CfRes::getScene()->findCamera(CSplitScreen::isActive() ? 0 : -1);
}

// Something fills the screen, or shows the world with a camera of its own. A talk or a shop is up to decideTalk.
bool isScreenTaken() {
    return player_menus::isFull() || CMenuTutorial::isCreated() ||
           (fights::getBusyFlags() & ~GAME_MASK_TALK) != 0 || (gmGameFlags & (GAME_FLAG_EVENT | GAME_FLAG_GAME_OVER)) != 0 ||
           isKizunaTalk() || isSimpleEvent() || CfGameManager::isEventRunning() ||
           !(CfCamEventManager::isFollowType() || CfCamEventManager::isBattleType());
}

// For what goes on while the screen is not divided
bool isFading() {
    CMenuFade* fade = CMenuFade::getInstance();
    return fade != nullptr && fade->isActive();
}

// Whether the windows of everybody who talks fit
bool doTalksFit() {
    bool fits = true;
    for (int i = 0; i < talks::kMaxCount; i++) {
        const talks::TalkScope talk(i);
        fits = fits && CUIWindowManager::fitsHalf();
    }
    return fits;
}

bool isShopOpen() {
    return CMenuSelectShop::isCreated() || CMenuShopBuy::isCreated() || CMenuShopSell::isCreated();
}

Talk decideTalk() {
    if (isScreenTaken()) {
        return player_two::hasControls() ? Talk::Full : Talk::None;
    }
    if ((gmGameFlags & GAME_MASK_TALK) != 0 || isShopOpen() ||
        (player_two::hasControls() && CUIWindowManager::isInWay())) {
        return doTalksFit() ? Talk::InHalf : Talk::Full;
    }
    // Between two menus, or a talk and its shop, nothing is open for a moment, and it stays as it was
    return player_two::hasControls() ? (sTalk == Talk::InHalf ? Talk::InHalf : Talk::Full) : Talk::None;
}

bool hasOwnCamera() {
    CfObjectMove* member = CfGameManager::getPlayer(1);
    // On a page either player can change what the character wears, or its reader take another one, which loads then
    const bool isPageOpen = CMainMenu::isAnyMenuOpen() && player_menus::isApart();
    return player_two::isSteering(member) && (member->isReady() || isPageOpen) &&
           CfGameManager::getFollowCamera() != nullptr;
}

// The second player is in a menu or talks to somebody. The leader may be far away from there.
bool isSecondWanted() {
    return player_two::hasControls() && talks::getShownOwner() != 0 && !CfGameManager::isEventRunning() &&
           (CfCamEventManager::isFollowType() || CfCamEventManager::isBattleType());
}

void follow(CfObjectMove* member) {
    CScnItemCamera* sceneCamera = findSceneCamera();
    if (sCamera && sCamera->mScnCamera != sceneCamera) {
        release(); // that of a scene that is gone
    }
    if (!sCamera) {
        CfCam::copyShared(sShared);
        sShots.emplace(CSplitScreen::SECOND_CAMERA);
        sEvents = &*sShots;
        SharedScope scope;
        sCamera.emplace(member, sceneCamera);
        sShots->slots[CfCamEventManager::SLOT_FOLLOW] = &*sCamera;
        CfGameManager::getInstance()->mCamera = &*sCamera;
        sCamera->setFlag(CfCam::CAM_ACTIVE_SLOT, 1);
        sCamera->setTarget(member); // with the height for this character
        sCamera->resetView(0);
        return;
    }
    const ml::CVec3 way = *member->getPosVector() - sCamera->mLastSource;
    if (sCamera->getTarget() != member || (!CSplitScreen::isActive() && way.lenSq() > 25.0f)) {
        SharedScope scope;
        sCamera->setTarget(member);
        if (way.lenSq() > 25.0f) {
            sCamera->resetView(0); // and not for another character at the same place
        }
    }
}

} // namespace

void update() {
    player_menus::update();
    sTalk = decideTalk();
    sTalkHalf = std::max(talks::getOwner(), 0);
    if (talks::getOwner() < 0 && player_two::hasControls()) {
        sTalkHalf = 1;
    }
    const bool isActive = hasOwnCamera() && !player_two::isPartyMoved() && !isScreenTaken() && sTalk != Talk::Full;
    talks::chooseShown(isActive);
    const bool isSecondFull = !isActive && hasOwnCamera() && isSecondWanted();
    if (isActive || isSecondFull) {
        follow(CfGameManager::getPlayer(1));
        {
            SharedScope scope;
            if (CfCamEventManager::isBattleType() && !fights::isAnybodyLeftAlone()) {
                CfGameManager::createFollowCamera(0, 0, 0); // it has been broken off
            }
            sShots->update();
        }
        if (!CfCamEventManager::isBattleType()) { // those of a shot are for the leader only
            CfCamEventManager::applyShake(sCamera->mScnCamera);
        }
    }
    CSplitScreen::setActive(isActive);
    CSplitScreen::setSecondFull(isSecondFull);
    CSplitScreen::setController(player_two::hasControls() ? 1 : 0);
}

int getTalkHalf() {
    if (!CSplitScreen::isActive() || sTalk != Talk::InHalf) {
        return -1;
    }
    return talks::getId() != 0 ? std::max(talks::getOwner(), 0) : sTalkHalf;
}

bool isTaken() { return isScreenTaken() || isFading(); }

void release() {
    sTalk = Talk::None;
    CSplitScreen::setActive(false);
    CSplitScreen::setSecondFull(false);
    if (sCamera) {
        {
            SharedScope scope;
            sShots->releaseAllSlots();
            sShots->slots[CfCamEventManager::SLOT_FOLLOW] = nullptr;
            sCamera.reset();
        }
        sShots.reset();
        sEvents = nullptr;
        sCurrent = nullptr;
    }
}

void forget(const CfObject* object) {
    CfCam* shot = sShots ? sShots->getSlot(CfCamEventManager::SLOT_EVENT) : nullptr;
    if (shot != nullptr && shot->getTarget() == object) {
        shot->setTarget(nullptr);
    }
    if (sCamera && sCamera->getTarget() == object) {
        if (!player_menus::isReading(object)) { // whose page covers the half while they take another character
            CSplitScreen::setActive(false);
            CSplitScreen::setSecondFull(false);
        }
        SharedScope scope;
        sCamera->setTarget(nullptr);
    }
}

bool isOwnCamera(const CfObject* object) {
    return CSplitScreen::isActive() && sCamera && object != nullptr && sCamera->getTarget() == object;
}

CfCam* getCamera(const CfObject* object) {
    return isOwnCamera(object) && !sIsUpdating ? sCurrent : CfGameManager::getCamera();
}

CScnItemCamera* getSceneCamera(const CfObject* object) {
    return isOwnCamera(object) ? sCamera->mScnCamera : findLeaderCamera();
}

ShotScope::ShotScope()
    : mIsSecond(false), mIsShown(!fights::isLeftAlone(CfGameManager::getPlayer(0))) {
    if (!mIsShown && !sIsUpdating && sCamera && (fights::getHalves() >> 1 & 1) != 0) {
        mIsSecond = mIsShown = true;
        beginSecond();
    }
}

ShotScope::~ShotScope() {
    if (mIsSecond) {
        endSecond();
    }
}

int getCameraSlot() { return sIsUpdating ? 1 : 0; }

CScnItemCamera* getShotCamera() { return sIsUpdating ? sCamera->mScnCamera : CfRes::getScene()->findCamera(-1); }

bool isCloseToSecondShot(CfObjectMove* object) {
    if (!CSplitScreen::isActive() || sIsUpdating || !sCamera || sCurrent == &*sCamera) {
        return false;
    }
    // As CfObjectMove::isNearCamera does for that of the leader
    const f32 distance = object == sCurrent->getTarget() ? 0.4f : 1.8f;
    return object->mColi.hitSphere(sCamera->mScnCamera->mTransform.mPrevPos, distance, 1, nullptr);
}

CPad* getUpdatingPad() {
    return sIsUpdating ? player_two::getPad() : nullptr;
}

bool isInAnyView(const ml::CVec3& pos) {
    const auto isInView = [&](const CScnItemCamera* camera) {
        return CheckViewAngle60(camera->mTransform.mPrevPos, camera->mTarget, pos);
    };
    return isInView(findLeaderCamera()) || (CSplitScreen::isActive() && isInView(findSceneCamera()));
}

CScnItemCamera* getNearestCamera(const ml::CVec3& pos) {
    CScnItemCamera* nearest = findLeaderCamera();
    if (CSplitScreen::isActive()) {
        CScnItemCamera* other = findSceneCamera();
        if ((pos - other->mTransform.mPrevPos).lenSq() < (pos - nearest->mTransform.mPrevPos).lenSq()) {
            nearest = other;
        }
    }
    return nearest;
}

f32 getCameraDistance(const ml::CVec3& pos) {
    return (pos - getNearestCamera(pos)->mTransform.mPrevPos).length();
}

f32 getNearestDistanceSq(const ml::CVec3& pos) {
    f32 nearest = (*CfGameManager::getPlayer(0)->getPosVector() - pos).lenSq();
    CfObjectMove* member = CfGameManager::getPlayer(1);
    if ((CSplitScreen::isActive() || CSplitScreen::isSecondFull()) && member != nullptr) {
        const f32 distance = (*member->getPosVector() - pos).lenSq();
        nearest = distance < nearest ? distance : nearest;
    }
    return nearest;
}

} // namespace split_view
} // namespace cf
