// See SplitView.hpp.

#include "kyoshin/cf/SplitView.hpp"

#include "kyoshin/CMainMenu.hpp"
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
#include "monado/config.hpp"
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
    virtual bool isReadingPad() { return true; }
    virtual u32 getEnemyId() {
        CfObjectActor* actor = getObjectActor(getTarget());
        return actor != nullptr ? actor->getTargetId() : 0;
    }
};

std::optional<PartnerCamera> sCamera;
CfCamShared sShared;
bool sIsUpdating = false;

class SharedScope {
public:
    SharedScope() {
        CfCam::swapShared(sShared);
        sIsUpdating = true;
    }
    ~SharedScope() {
        sIsUpdating = false;
        CfCam::swapShared(sShared);
    }
};

CScnItemCamera* findSceneCamera() {
    CScn* scene = CfRes::getScene();
    return scene != nullptr ? scene->findCamera(CSplitScreen::SECOND_CAMERA) : nullptr;
}

// Also while the right half is drawn, when the current camera is that of the second player.
CScnItemCamera* findLeaderCamera() {
    return CfRes::getScene()->findCamera(CSplitScreen::isActive() ? 0 : -1);
}

// Something fills the screen, or shows the world with a camera of its own.
bool isScreenTaken() {
    return CMainMenu::getInstance() != nullptr || CMainMenu::isAnyMenuOpen() || fights::getBusyFlags() != 0 ||
           (gmGameFlags & (GAME_FLAG_TALK_EVENT | GAME_FLAG_EVENT | GAME_FLAG_GAME_OVER)) != 0 ||
           isKizunaTalk() || isSimpleEvent() || CfGameManager::isEventRunning() ||
           !(CfCamEventManager::isFollowType() || CfCamEventManager::isBattleType());
}

bool hasOwnCamera() {
    CfObjectMove* member = CfGameManager::getPlayer(1);
    return monado::config::isSplitScreen() && player_two::isSteering(member) && member->isReady() &&
           CfGameManager::getFollowCamera() != nullptr;
}

// The second player is in a menu or talks to somebody. The leader may be far away from there.
bool isSecondWanted() {
    return player_two::hasControls() && !CfGameManager::isEventRunning() &&
           (CfCamEventManager::isFollowType() || CfCamEventManager::isBattleType());
}

void follow(CfObjectMove* member) {
    CScnItemCamera* sceneCamera = findSceneCamera();
    if (sCamera && sCamera->mScnCamera != sceneCamera) {
        release(); // that of a scene that is gone
    }
    if (!sCamera) {
        CfCam::copyShared(sShared);
        SharedScope scope;
        sCamera.emplace(member, sceneCamera);
        sCamera->setFlag(CfCam::CAM_ACTIVE_SLOT, 1);
        sCamera->setTarget(member); // with the height for this character
        sCamera->resetView(0);
        return;
    }
    const ml::CVec3 way = *member->getPosVector() - sCamera->mLastSource;
    if (sCamera->getTarget() != member || (!CSplitScreen::isActive() && way.lenSq() > 25.0f)) {
        SharedScope scope;
        sCamera->setTarget(member);
        sCamera->resetView(0);
    }
}

} // namespace

void update() {
    // Between two menus of the second player nothing is open for a moment, and nobody can move yet
    const bool isActive = hasOwnCamera() && !player_two::isPartyMoved() && !isScreenTaken() &&
                          !player_two::hasControls();
    const bool isSecondFull = !isActive && hasOwnCamera() && isSecondWanted();
    if (isActive || isSecondFull) {
        follow(CfGameManager::getPlayer(1));
        {
            SharedScope scope;
            sCamera->update();
        }
        CfCamEventManager::applyShake(sCamera->mScnCamera);
    }
    CSplitScreen::setActive(isActive);
    CSplitScreen::setSecondFull(isSecondFull);
}

void release() {
    CSplitScreen::setActive(false);
    CSplitScreen::setSecondFull(false);
    if (sCamera) {
        SharedScope scope;
        sCamera.reset();
    }
}

void forget(const CfObject* object) {
    if (sCamera && sCamera->getTarget() == object) {
        CSplitScreen::setActive(false);
        CSplitScreen::setSecondFull(false);
        SharedScope scope;
        sCamera->setTarget(nullptr);
    }
}

bool isOwnCamera(const CfObject* object) {
    return CSplitScreen::isActive() && sCamera && object != nullptr && sCamera->getTarget() == object;
}

CfCam* getCamera(const CfObject* object) {
    return isOwnCamera(object) || (sIsUpdating && sCamera) ? &*sCamera : CfGameManager::getCamera();
}

CScnItemCamera* getSceneCamera(const CfObject* object) {
    return isOwnCamera(object) ? sCamera->mScnCamera : findLeaderCamera();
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
