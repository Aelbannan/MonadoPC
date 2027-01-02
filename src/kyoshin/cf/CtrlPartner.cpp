// See CtrlPartner.hpp. The code follows CtrlRemote, the controller of the leader.
#include "kyoshin/cf/BattleSwap.hpp" // PC version
#include "kyoshin/cf/CameraLock.hpp" // PC version
#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "kyoshin/cf/CtrlPartner.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/EnhancedArts.hpp" // PC version
#include "monado/profiles.hpp" // PC version

#include "kyoshin/CGimmickGlobal.hpp"
#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CArtsParam.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfCam.hpp"
#include "kyoshin/cf/CfCamBase.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfPadTask.hpp"
#include "kyoshin/cf/CfPartyCommandPick.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "monado/config.hpp"
#include "kyoshin/menu/CMenuZeal.hpp"
#include "kyoshin/cf/SplitView.hpp"
#include "kyoshin/menu/CMenuBattleCommu.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/object/CfObjectNpc.hpp"
#include "kyoshin/cf/object/CfObjectObj.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/cf/object/CfObjectSelectorObj.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "kyoshin/cf/CfMapMineManager.hpp"
#include "kyoshin/cf/object/CfObjectPoint.hpp"
#include "kyoshin/menu/CMenuArtsSelect.hpp"
#include "kyoshin/menu/CMenuSkipTimer.hpp"
#include "monolib/math/Utility.hpp"
#include "monolib/scn/SplitScreen.hpp"

namespace {

constexpr f32 kLeaderJump = 4.0f; // on the ground, in one frame: something has moved the leader elsewhere
constexpr f32 kLeaderNear = 8.0f; // on the ground: moved to this member
constexpr f32 kTargetRange = 15.0f; // out of battle an enemy as near as this becomes the target
constexpr f32 kSwitchRange = 20.0f; // as near as this the buttons reach
constexpr f32 kKeepTargetRange = 25.0f;

f32 getFlatLengthSq(const ml::CVec3& v) {
    return v.x * v.x + v.z * v.z;
}

// The marker of a lift, a door or the like
bool isSwitch(cf::CfObject* object) {
    if (!object->isPointKind() || static_cast<cf::CfObjectPoint*>(object)->mIsGimmick == 0) {
        return false;
    }
    const int kind = static_cast<cf::CfObjectPoint*>(object)->getKind();
    return kind < cf::CfObjectPoint::CF_OBJECT_POINT_KIND_9 || kind > 0xC;
}

f32 getStick(f32 value) { // as CtrlRemote::getStickX
    return ml::math::clamp(value, -55.0f, 55.0f) / 55.0f;
}

} // namespace

extern f32 sObjSelectorConeRange;
extern f32 sObjSelectorConeAngle;

cf::CtrlPartner::CtrlPartner(CfObjectMove* owner) : CtrlPc(owner, 0), mHasPerson(false), mIsSteered(false), mWasInBattle(false), mEnemyId(0), mFramesOnAlly(0), mObjectTargetId(0), mIsUsingPoint(false),
    mLeader(nullptr), mHasLeaderJumped(false), mHasFallen(false) {}

bool cf::CtrlPartner::isMoveAngleAbsolute() {
    return !mIsSteered || player()->mImpl->hasAnyFlags(CfObjectImpl::FLAG_NO_CONTROL);
}

bool cf::CtrlPartner::isTurnAllowed() {
    if (!mIsSteered) {
        return CtrlPc::isTurnAllowed();
    }
    return player()->mImpl->hasAnyFlags(CfObjectImpl::FLAG_NO_CONTROL) ||
           !player()->mImpl->hasAnyFlags(CfObjectImpl::FLAG_FACE_TARGET);
}

CPad* cf::CtrlPartner::getActivePad() const {
    if (!mIsSteered || battle_swap::isControlling(mMoveObj)) {
        return CtrlPc::getActivePad();
    }
    return player()->mImpl->hasAnyFlags(CfObjectImpl::FLAG_NO_CONTROL) ? CPadManager::getDummyPad()
                                                                       : player_two::getPad();
}

CPad* cf::CtrlPartner::getPad() {
    if (battle_swap::isControlling(mMoveObj)) {
        return CtrlPc::getPad();
    }
    return mIsSteered || fights::getPaletteSlot(mMoveObj) != 0 ? player_two::getPad() : CtrlPc::getPad();
}

CScnItemCamera* cf::CtrlPartner::getMoveCamera(CScn* scene) {
    if (battle_swap::isControlling(mMoveObj)) {
        return CtrlPc::getMoveCamera(scene);
    }
    return split_view::isOwnCamera(mMoveObj) ? split_view::getSceneCamera(mMoveObj) : CtrlPc::getMoveCamera(scene);
}

void cf::CtrlPartner::updateInput() {
    const bool isP1 = battle_swap::isControlling(mMoveObj);
    const bool hasPerson = isP1 || player_two::isSteering(mMoveObj);
    // A turn in a chain attack or for a warning only lends the place in the party. What was picked in it stays queued.
    const CBattleManager* battle = CBattleManager::getInstance();
    if (hasPerson != mHasPerson && !battle->mChain.isRunning() && !battle->mVisionTell.isRunning()) {
        setHasPerson(hasPerson);
    }
    const bool isLeftToComputer =
        isP1 ? (battle->mChain.isRunningFor(player()) || battle->mVisionTell.isRunningFor(player()) ||
                fights::isInVision(player()) || player_two::isPartyMoved())
             : player_two::isLeftToComputer();
    const bool isSteered = hasPerson && player()->mTarget[0] != nullptr && !isLeftToComputer;
    if (isSteered != mIsSteered) {
        setSteered(isSteered);
    }
    if (!isSteered) {
        CtrlPc::updateInput();
        return;
    }

    mInputFlags = 0;
    CfObjectActor* leader = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
    followBattle();
    updateTarget();
    if (!isP1) {
        updateObjectTarget();
        if (useObject()) {
            return;
        }
        openMenu();
    }
    aim();
    steer();
    updateBattleState();
    updateJump();
    if (isP1) {
        dispatchOrderButtons();
    }
    pressTalentArtPrompt();
    if (!pressBattleStartPrompt()) {
        startPartyCommand();
    }
    runNextAction();
    useSelectedArts();
    if (!isP1) {
        keepNearLeader(leader);
    }
}

void cf::CtrlPartner::setHasPerson(bool hasPerson) {
    mHasPerson = hasPerson;
    // What the computer had planned, or the person
    player()->ring.queue.clear();
    if (!hasPerson && !player()->hasActorStatus(ACTOR_STATE_IN_BATTLE) && !talks::isTalker(player())) {
        player()->setTargetId(0);
    }
}

void cf::CtrlPartner::setSteered(bool isSteered) {
    mIsSteered = isSteered;
    mFieldSprint.reset();
    mHasLeaderJumped = false;
    mHasFallen = false;
    mObjectTargetId = 0;
    mIsUsingPoint = false;
    if (const CfObjectMove* leader = CfGameManager::getPlayer(0)) {
        mLeader = leader;
        mLeaderPos = *const_cast<CfObjectMove*>(leader)->getPosVector();
    }
    // Only the auto attack is left of what the computer would do, or all of it comes back
    getCfObjectPc(mMoveObj)->refreshActionTable();
    if (CActParamAnimGame* anim = player()->mTarget[0]) {
        // Climbs where the stick says, and does not step off an edge by accident
        if (isSteered) {
            anim->mClimbFlags |= CActParamAnimGame::CLIMB_PLAYER;
        } else {
            anim->mClimbFlags &= ~CActParamAnimGame::CLIMB_PLAYER;
        }
    }
    if (!isSteered) {
        // The computer looks at the leader anew
        if (const CfObjectMove* leader = CfGameManager::getPlayer(0)) {
            mMovePc.startAt(const_cast<CfObjectMove*>(leader)->getPosVector());
        }
        player()->mImpl->clearFlags(CfObjectImpl::FLAG_NO_CONTROL | CfObjectImpl::FLAG_FACE_TARGET);
    }
}

// The first person talks, reads a menu or cannot steer either, or this member cannot act.
bool cf::CtrlPartner::isHeldStill() const {
    CfObjectActor* actor = player();
    return actor->hasActorStatus(ACTOR_STATE_TALK) || actor->hasActorStatus(2) ||
           actor->hasActorStatus(ACTOR_STATE_BATTLE_END) || actor->hasActorStatus(ACTOR_STATE_TURNS) ||
           actor->hasActorStatus(ACTOR_STATE_HELD) || actor->isStatusActive(BATTLE_STATUS_FAINT) ||
           actor->isStatusActive(BATTLE_STATUS_SLEEP) || actor->isStatusActive(0xa) ||
           actor->isStatusActive(BATTLE_STATUS_SWAY) ||
           getGimmickGlobal()->isHeld(actor) || CMenuSkipTimer::isCreated() ||
           player_menus::isMainMenuOpenFor(actor) || player_menus::isReading(actor) ||
           (gmGameFlags & (GAME_FLAG_PC_CTRL_OFF | GAME_FLAG_TBOX_OPENING | GAME_FLAG_TALK_EVENT)) != 0 ||
           CfMapMineManager::isMining(mMoveObj) ||
           gmTestPauseFlags(PAUSE_FLAG_WAIT_POP | PAUSE_FLAG_WAIT_NEAR_POP | PAUSE_FLAG_PAD_DISABLED) ||
           CfPadTask::isInputDisabled() || actor->mTarget[0]->isHeld();
}

// Goes into battle when they attack or are hit, and out of it when no enemy of theirs is left (CfObjectImplPc::findTarget).
void cf::CtrlPartner::followBattle() {
    CfObjectActor* actor = player();
    if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_END) != 0) {
        mInputFlags |= INPUT_BATTLE_END;
    } else if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_START) != 0 && !actor->isDead()) {
        mInputFlags |= INPUT_BATTLE_START;
    }
}

void cf::CtrlPartner::pickTarget(int step) {
    CfObjectActor* actor = player();
    CfEnumListHolder holder;
    CfObjEnumList* list = holder.get();
    if (step == 0 && actor->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        // With the buttons also one that does not fight yet, as the leader can
        list->startEnumObjects(CfObjEnumList::ENUM_BATTLE_ENE_2, 0);
    } else {
        list->startEnumObjects(CfObjEnumList::ENUM_ENE,
                               CfObjEnumList::ENUM_OPT_VISIBLE | CfObjEnumList::ENUM_OPT_ALIVE);
        list->filterInRange(actor->getPosVector(), 0, step == 0 ? kTargetRange : kSwitchRange);
    }
    if (actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) && step == 0) {
        fights::filterInReach(list, actor);
    }
    // By their numbers, so that each button press leads to another one until all had their turn
    if (list->mObjList.mCount == 0 && step != 0 && actor->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        list->startEnumObjects(CfObjEnumList::ENUM_BATTLE_ENE_2, 0); // all are farther away
        fights::filterInReach(list, actor);
    }
    const u32 present = actor->getTargetId();
    u32 nearest = 0, lowest = 0, highest = 0, before = 0, after = 0;
    f32 nearestDistance = 0.0f;
    for (u32 i = 0; i < list->mObjList.mCount; i++) {
        const u32 id = list->getObjectIdAt(i);
        const CfObjectActor* enemy = getObjectActor(findObjectById(id));
        if (enemy == nullptr || const_cast<CfObjectActor*>(enemy)->isDead()) {
            continue;
        }
        const f32 distance =
            (*const_cast<CfObjectActor*>(enemy)->getPosVector() - *actor->getPosVector()).lenSq();
        if (nearest == 0 || distance < nearestDistance) {
            nearest = id;
            nearestDistance = distance;
        }
        lowest = lowest == 0 || id < lowest ? id : lowest;
        highest = id > highest ? id : highest;
        before = id < present && id > before ? id : before;
        after = id > present && (after == 0 || id < after) ? id : after;
    }
    u32 picked = nearest;
    if (step > 0) {
        picked = after != 0 ? after : lowest;
    } else if (step < 0) {
        picked = before != 0 ? before : highest;
    }
    if (picked != 0 && picked != present) {
        player()->mImpl->changeTarget(picked); // not during arts
    }
}

// An art for a party member leaves that one as the target, and nobody would attack any more. The leader has the
// target selection to put this right.
void cf::CtrlPartner::returnToEnemy() {
    CfObjectActor* actor = player();
    const CfObject* target = findObjectById(static_cast<int>(actor->getTargetId()));
    if (target == nullptr || target->isKind(CfObject::KIND_ENE)) {
        mEnemyId = actor->getTargetId() != 0 ? actor->getTargetId() : mEnemyId;
        mFramesOnAlly = 0;
        return;
    }
    bool isBusy = actor->hasActorStatus(ACTOR_STATE_ARTS) || actor->hasActorStatus(ACTOR_STATE_TALENT_ARTS) ||
                  actor->hasActorStatus(ACTOR_STATE_COMMAND);
    // The auto attack may wait there as well. It has no target of its own, and waits for an enemy.
    for (u32 i = 0; i < actor->ring.queue.size(); i++) {
        isBusy = isBusy || actor->ring.queue[i].mTargetId == actor->getTargetId();
    }
    if (isBusy) {
        mFramesOnAlly = 0;
        return;
    }
    // Between the choice of an action and its start nothing of this holds for a moment
    if (++mFramesOnAlly < 15) {
        return;
    }
    CfObjectActor* enemy = getObjectActor(findObjectById(static_cast<int>(mEnemyId)));
    if (enemy != nullptr && !enemy->isDead() && enemy->isKind(CfObject::KIND_ENE)) {
        actor->mImpl->changeTarget(mEnemyId);
    } else {
        actor->mImpl->changeTarget(0); // the nearest one follows
    }
}

void cf::CtrlPartner::updateTarget() {
    CfObjectActor* actor = player();
    if (isHeldStill() || actor->isDead()) {
        return;
    }
    if (!actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) && actor->getTargetId() != 0) {
        CfObjectActor* target = getObjectActor(findObjectById(static_cast<int>(actor->getTargetId())));
        if (target == nullptr || target->isDead() || !target->isKind(CfObject::KIND_ENE) ||
            (*target->getPosVector() - *actor->getPosVector()).lenSq() > kKeepTargetRange * kKeepTargetRange) {
            actor->mImpl->changeTarget(0);
        }
    }
    returnToEnemy();
    // As CtrlRemote::updateTargetButtons. With the Nunchuk the same buttons select the art.
    bool canSwitch = false;
    if (CfGameManager::isClassicController(-1)) {
        if (monado::config::getDiamondArts()) {
            canSwitch = !isHeld(PAD_INPUT_FLAG_CLASSIC_L | PAD_INPUT_FLAG_CLASSIC_R) &&
                        !(isHeld(PAD_INPUT_FLAG_CLASSIC_ZL) && isHeld(PAD_INPUT_FLAG_CLASSIC_ZR));
        } else {
            canSwitch = !isHeld(PAD_INPUT_FLAG_CLASSIC_ZR);
        }
        const int playerIndex = battle_swap::isControlling(mMoveObj) ? 0 : 1;
        if (cf::camera_lock::isTargetButtonsSuppressed(playerIndex, getPad())) {
            canSwitch = false;
        }
    } else {
        canSwitch = isHeld(getPadConfigEntry(BUTTON_TARGET));
    }
    if (actor->getTargetId() == 0) {
        pickTarget(0);
    } else if (!actor->isStatusActive(BATTLE_STATUS_TARGET_LOCK) && canSwitch) {
        if (isPressed(getPadConfigEntry(BUTTON_NEXT_TARGET))) {
            pickTarget(1);
        } else if (isPressed(getPadConfigEntry(BUTTON_PREV_TARGET))) {
            pickTarget(-1);
        }
    }
}

// Their own camera turns to the target as that of the leader does (CtrlRemote::updateAim, CfObjectImplWalker::
// onJoinBattle).
void cf::CtrlPartner::aim() {
    const bool isInBattle = player()->hasActorStatus(ACTOR_STATE_IN_BATTLE);
    const bool hasJoined = isInBattle && !mWasInBattle;
    mWasInBattle = isInBattle;
    const bool isP1 = battle_swap::isControlling(mMoveObj);
    if (!isP1 && !split_view::isOwnCamera(mMoveObj)) {
        cf::camera_lock::setTracking(1, false);
        return;
    }
    CfCam* camera = isP1 ? CfGameManager::getFollowCamera() : split_view::getCamera(mMoveObj);
    if (camera == nullptr) {
        return;
    }
    CfObjectMove* target = static_cast<CfObjectMove*>(findObjectById(static_cast<int>(player()->getTargetId())));
    const int playerIndex = isP1 ? 0 : 1;
    if (!isP1 && hasJoined && target != nullptr && cf::camera_lock::aimsOnJoin(playerIndex)) {
        camera->setFlag(CfCam::CAM_AIM, 1);
        camera->setLookatSrc(target->getPosVector());
    }
    aimCamera(camera, target != mMoveObj ? target : nullptr, playerIndex);
}

// The way of the stick as seen from the target (CtrlRemote::decideAction).
void cf::CtrlPartner::setDirectionFlags(CfObjectActor* target) {
    CfObjectActor* actor = player();
    if (actor->hasActorStatus(ACTOR_STATE_ARTS)) {
        return;
    }
    if (!actor->mImpl->hasAnyFlags(CfObjectImpl::FLAG_FACE_TARGET)) {
        mInputFlags.set(INPUT_FORWARD, mInputFlags.test(INPUT_STICK));
        return;
    }
    const ml::CVec3 way = *target->getPosVector() - *actor->getPosVector();
    mFaceAngle = ml::math::atan2Rad(way.x, way.z);
    if (mInputFlags.test(INPUT_STICK)) {
        CfCam* camera = battle_swap::isControlling(mMoveObj) ? CfGameManager::getFollowCamera()
                                                             : split_view::getCamera(mMoveObj);
        const f32 camYaw = camera != nullptr ? camera->getDir()->y : 0.0f;
        const f32 moveAngle = ml::pi + camYaw - mMoveAngle;
        const f32 angle = wrapAnglePi(moveAngle - mFaceAngle) * ml::rad2deg;
        mInputFlags.set(INPUT_LEFT, angle > 35.0f && angle < 140.0f);
        mInputFlags.set(INPUT_RIGHT, angle < -35.0f && angle > -140.0f);
        mInputFlags.set(INPUT_FORWARD, angle >= -35.0f && angle <= 35.0f);
        mInputFlags.set(INPUT_BACK, angle >= 140.0f || angle <= -140.0f);
    }
}

void cf::CtrlPartner::turnToTarget() {
    CfObjectActor* actor = player();
    CfObjectActor* target = getObjectActor(findObjectById(static_cast<int>(actor->getTargetId())));
    if (target != nullptr && target != actor) {
        const ml::CVec3 way = *target->getPosVector() - *actor->getPosVector();
        actor->setRotY(ml::math::atan2Rad(way.x, way.z));
    }
}

// The stick, relative to the camera that shows the member.
void cf::CtrlPartner::steer() {
    CfObjectActor* actor = player();
    CfObjectImpl* impl = actor->mImpl;
    CActParamAnimGame* anim = actor->mTarget[0];

    if (!actor->hasActorStatus(ACTOR_STATE_BLOWN_AWAY)) {
        anim->endClimb();
    } else if (!anim->mMoveFlags.test(CActParamAnimGame::MOVE_FIXED_LEVEL)) {
        // Keeps the height it has now
        anim->mMoveFlags.set(CActParamAnimGame::MOVE_FIXED_LEVEL);
        anim->mFixedLevelY = actor->getPosVector()->y;
    }

    ml::CVec3 sway;
    if (actor->isStatusActive(BATTLE_STATUS_SWAY) && calcSwayDir(&sway) != 0) {
        mFieldSprint.reset();
        mMoveAngle = mFaceAngle = ml::math::atan2Rad(sway.x, sway.z);
        mMoveRate = 0.4f;
        impl->setFlags(CfObjectImpl::FLAG_NO_CONTROL, true);
        return;
    }
    mMoveRate = 0.0f;
    if (isHeldStill() || actor->hasActorStatus(ACTOR_STATE_COMMAND)) {
        mFieldSprint.reset();
        if (!impl->hasAnyFlags(CfObjectImpl::FLAG_NO_CONTROL)) {
            impl->setFlags(CfObjectImpl::FLAG_NO_CONTROL, true);
            actor->mTarget[0]->mFlags.set(CActParamAnim::ANIM_KEEP_HEADING);
        }
        return;
    }
    if (actor->checkObjFlags(ACTOR_WANTS_TURN) != 0 &&
        (actor->hasActorStatus(ACTOR_STATE_IDLE) || actor->hasActorStatus(ACTOR_STATE_BATTLE) ||
         actor->hasActorStatus(ACTOR_STATE_ATTACK) || actor->hasActorStatus(ACTOR_STATE_ANY_CAST))) {
        turnToTarget();
        actor->clearObjFlags(ACTOR_WANTS_TURN);
    }
    impl->clearFlags(CfObjectImpl::FLAG_NO_CONTROL);

    CPad* pad = getActivePad();
    if (ml::math::abs(pad->mLStickX) > 10 || ml::math::abs(pad->mLStickY) > 10 ||
        isPressed(getPadConfigEntry(BUTTON_JUMP))) {
        mInputFlags.set(INPUT_STICK);
    }
    const f32 stickX = getStick(pad->mLStickX);
    const f32 stickY = getStick(pad->mLStickY);
    const bool isMoved = stickX != 0.0f || stickY != 0.0f;
    if (isMoved) {
        mStickAngle = ml::math::atan2Rad(stickX, stickY);
        if (!actor->hasActorStatus(ACTOR_STATE_DEFEATED) && !actor->hasActorStatus(ACTOR_STATE_REVIVE) &&
            !actor->hasActorStatus(ACTOR_STATE_DODGE) && !actor->hasActorStatus(ACTOR_STATE_GUARD) &&
            !actor->hasActorStatus(ACTOR_STATE_ANY_DOWN)) {
            mMoveAngle = mStickAngle;
        }
    }

    CfObjectActor* target = nullptr;
    if (actor->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        target = getObjectActor(findObjectById(static_cast<int>(actor->getTargetId())));
        if (target != nullptr && (*target->getPosVector() - *actor->getPosVector()).lenSq() >= 225.0f) {
            target = nullptr;
        }
    }
    impl->setFlags(CfObjectImpl::FLAG_FACE_TARGET, target != nullptr);
    setDirectionFlags(target);

    if (actor->isStatusActive(BATTLE_STATUS_NO_MOVE) || actor->isStatusActive(BATTLE_STATUS_BIND)) {
        mFieldSprint.reset();
        return;
    }
    const f32 rawTilt = ml::math::sqrt(stickX * stickX + stickY * stickY);
    const f32 tilt = rawTilt < 1.0f ? rawTilt : 1.0f;
    const bool inBattle = actor->hasActorStatus(ACTOR_STATE_IN_BATTLE);
    const bool sprintBlocked =
        actor->hasActorStatus(ACTOR_STATE_DEFEATED) ||
        actor->hasActorStatus(ACTOR_STATE_ANY_DOWN);
    const f32 speedRate = mFieldSprint.update(
        monado::profiles::isEnhanced(),
        inBattle,
        !sprintBlocked,
        tilt,
        isPressed(PAD_INPUT_FLAG_CLASSIC_L3),
        actor->getSpeedRate());
    mMoveRate = tilt * speedRate;
    if (inBattle && !actor->hasActorStatus(ACTOR_STATE_KNOCK_BACK) &&
        !actor->hasActorStatus(ACTOR_STATE_BLOWN_AWAY)) {
        mMoveRate *= 0.81f;
    }

    if (!actor->isVisible()) {
        // CfObjectMove::moveByController, which knows no camera
        CfCam* camera = battle_swap::isControlling(mMoveObj) ? CfGameManager::getFollowCamera()
                                                             : split_view::getCamera(mMoveObj);
        const f32 camYaw = camera != nullptr ? camera->getDir()->y : 0.0f;
        mMoveAngle = ml::pi + camYaw - mMoveAngle;
    }
}

void cf::CtrlPartner::updateJump() {
    CfObjectActor* actor = player();
    // With L (or L/R in diamond arts mode) the button belongs to another command
    const u32 jumpBlockMask = monado::config::getDiamondArts()
                                  ? (PAD_INPUT_FLAG_CLASSIC_L | PAD_INPUT_FLAG_CLASSIC_R)
                                  : PAD_INPUT_FLAG_CLASSIC_L;
    const bool isTaken = CfGameManager::isClassicController(-1) && isHeld(jumpBlockMask);
    if ((actor->hasActorStatus(ACTOR_STATE_IDLE) || actor->hasActorStatus(ACTOR_STATE_JUMP)) && !isTaken &&
        !actor->isStatusActive(BATTLE_STATUS_BIND) && isPressed(getPadConfigEntry(BUTTON_JUMP))) {
        mInputFlags |= INPUT_JUMP;
    }
}

// Helps the member that needs it (CtrlRemote::updatePromptButton).
// As the leader's target selection finds one by itself: the nearest in front, or for a chest at any side
// (CfObjectSelectorData::frameUpdate). Of the points only those with ether.
void cf::CtrlPartner::updateObjectTarget() {
    mObjectTargetId = 0;
    CfObjectActor* actor = player();
    // A talk would close the window that the first person has open
    if (isHeldStill() || CUIWindowManager::isInWay() || !talks::canTouch(actor) || actor->isDead() || actor->getTargetId() != 0 ||
        !actor->hasActorStatus(ACTOR_STATE_IDLE) || fights::isOccupied(actor)) {
        return;
    }
    CfEnumListHolder holder;
    CfEnumListHolder chests;
    CfObjEnumList* list = holder.get();
    list->startEnumObjects(CfObjEnumList::ENUM_NPC | CfObjEnumList::ENUM_POINT,
                           CfObjEnumList::ENUM_OPT_VISIBLE | CfObjEnumList::ENUM_OPT_ALIVE);
    list->filterInCone(actor->getPosVector(), 0, sObjSelectorConeRange, sObjSelectorConeAngle, actor->getRotY());
    chests.get()->startEnumObjects(CfObjEnumList::ENUM_TBOX, CfObjEnumList::ENUM_OPT_VISIBLE);
    chests.get()->filterInRange(actor->getPosVector(), 0, sObjSelectorConeRange);
    list->appendEnumEntries(chests.get());
    list->sortEntriesByDistance(actor->getPosVector());
    for (u32 i = 0; i < list->mObjList.mCount && mObjectTargetId == 0; i++) {
        CfObject* object = findObjectById(list->getObjectIdAt(i));
        if (object == nullptr) {
            continue;
        }
        bool isUsable = object->isTboxKind();
        if (object->isNpcKind()) {
            // Nobody talks with those of type 9 (CfObjectImplWalker::onTalkRequested)
            isUsable = static_cast<CfObjectNpc*>(static_cast<CfObjectMove*>(object)->getNpc())->getIconType() != 9;
        } else if (object->isPointKind()) {
            isUsable = static_cast<CfObjectPoint*>(object)->getKind() == 0xC || // CfMapMineManager::RespawnPoint
                       isSwitch(object);
        }
        // Beside the talk of somebody else only another one can begin
        isUsable = isUsable && (object->isNpcKind() || isSwitch(object) ? talks::canTalk(actor, object) : talks::canBegin(actor));
        if (isUsable) {
            mObjectTargetId = object->getObjectId();
        }
    }
}

// Talks, exchanges items, opens a chest or mines. Returns whether this member does nothing else in this frame.
bool cf::CtrlPartner::useObject() {
    mIsUsingPoint = false;
    CfObject* object = mObjectTargetId != 0 ? findObjectById(static_cast<int>(mObjectTargetId)) : nullptr;
    // Together with the camera button it zooms (CtrlRemote::interactTarget)
    if (object == nullptr || isHeld(getPadConfigEntry(BUTTON_CAMERA)) ||
        (monado::config::getDiamondArts() && CfGameManager::isClassicController(-1) &&
         isHeld(PAD_INPUT_FLAG_CLASSIC_L | PAD_INPUT_FLAG_CLASSIC_R))) {
        return false;
    }
    CfObjectImplWalker* leader = dynamic_cast<CfObjectImplWalker*>(CfGameManager::getPlayer(0)->mImpl);
    if (!isPressed(getPadConfigEntry(BUTTON_TALK))) {
        if (leader == nullptr || !object->isNpcKind() || !isPressed(getPadConfigEntry(BUTTON_BATTLE)) ||
            !leader->startExchangeOf(player(), object)) {
            return false;
        }
        player_two::takeControls();
        return true;
    }
    if (object->isPointKind()) {
        mIsUsingPoint = !isSwitch(object);
    }
    if (mIsUsingPoint) {
        return false;
    }
    if (leader == nullptr ||
        !(object->isTboxKind() ? leader->openTbox(player(), object) : leader->startTalkOf(player(), object))) {
        return isSwitch(object);
    }
    player_two::takeControls();
    return true;
}

void cf::CtrlPartner::openMenu() {
    const bool diamondModifier =
        monado::config::getDiamondArts() && CfGameManager::isClassicController(-1) &&
        isHeld(PAD_INPUT_FLAG_CLASSIC_L | PAD_INPUT_FLAG_CLASSIC_R);
    if (!diamondModifier && !isHeldStill() && !CUIWindowManager::isInWay() && talks::canTouch(player()) &&
        !fights::isOccupied(player()) && isPressed(getPadConfigEntry(BUTTON_MENU))) {
        player_two::openMainMenu(1);
    }
}

void cf::CtrlPartner::startPartyCommand() {
    CfObjectActor* actor = player();
    CfObjectImplPc* impl = static_cast<CfObjectImplPc*>(actor->mImpl);
    const int command = pickPartyCommand(&impl->mPartyCommand, impl->mActor, 0, nullptr);
    if (!isPressed(getPadConfigEntry(BUTTON_PROMPT)) || actor->hasActorStatus(ACTOR_STATE_ARTS) ||
        CBattleManager::getInstance()->mSuddenCommu.isActive()) {
        return;
    }
    int type;
    switch (command) {
    case PARTY_COMMAND_REVIVE:
        type = CAIActionEntry::AI_ACTION_REVIVE;
        break;
    case PARTY_COMMAND_WAKE:
        type = CAIActionEntry::AI_ACTION_WAKE;
        break;
    case PARTY_COMMAND_HELP_UP:
        type = CAIActionEntry::AI_ACTION_HELP_UP;
        break;
    case PARTY_COMMAND_ENCOURAGE:
        type = CAIActionEntry::AI_ACTION_ENCOURAGE;
        break;
    case PARTY_COMMAND_VISION_TELL:
        if (impl->mPartyCommand.mVisionPick == 1 && CVisionTell::warn(actor, impl->mPartyCommand.mTarget)) {
            actor->setObjFlags(ACTOR_WANTS_COMMAND);
            CMenuBattleCommu::brightOut(battle_swap::isControlling(mMoveObj) ? 0 : 1);
        }
        return;
    default:
        return;
    }
    CAIActionSlot action;
    action.setActionOn(impl->mPartyCommand.mTarget->getObjectId(), type, 0, 0, 0.0f);
    actor->startAct(ACTION_IDLE, 0, -1, 1);
    actor->pushActionFront(&action);
    actor->setObjFlags(ACTOR_WANTS_COMMAND);
    CMenuBattleCommu::brightOut(battle_swap::isControlling(mMoveObj) ? 0 : 1);
}

// Battle-Start Zeal prompt for Player 2 (or swapped-in Player 1).
bool cf::CtrlPartner::pressBattleStartPrompt() {
    if (CBattleManager::getInstance()->mSuddenCommu.isActive()) {
        return false;
    }
    const int slot = fights::getPromptSlot(player());
    CMenuZeal* zeal = slot >= 0 ? CMenuZeal::getInstance(slot) : nullptr;
    if (zeal == nullptr || zeal->mKind != CMenuZeal::KIND_BATTLE_START ||
        player()->isDead() || player_menus::isMainMenuOpenFor(player()) ||
        (getPad()->mPressedButtonFlags & getPadConfigEntry(BUTTON_PROMPT)) == 0) {
        return false;
    }
    CfObjectImplPc* impl = static_cast<CfObjectImplPc*>(player()->mImpl);
    switch (zeal->getZealResult()) {
    case CMenuZeal::RESULT_MISSED:
        impl->onZealFail();
        break;
    case CMenuZeal::RESULT_GOOD:
        impl->applyBattleStartZealSuccess(0, zeal->mShareCount, zeal->mGroupId);
        zeal->addEffect(0);
        break;
    case CMenuZeal::RESULT_BEST:
        impl->applyBattleStartZealSuccess(1, zeal->mShareCount, zeal->mGroupId);
        zeal->addEffect(1);
        break;
    }
    return true;
}

// Between the parts of Dunban's talent art (CtrlPc::handleMenuSelect).
void cf::CtrlPartner::pressTalentArtPrompt() {
    const int slot = fights::getPromptSlot(player());
    CMenuZeal* menu = slot >= 0 ? CMenuZeal::getInstance(slot) : nullptr;
    // Not with isHeldStill: the art holds the character itself, which does not keep the leader from it either
    // (CtrlPc::handleMenuSelect)
    if (menu != nullptr && menu->mKind == CMenuZeal::KIND_TALENT_ARTS && menu->mSlot == slot &&
        !player()->isDead() && !player()->isStatusActive(BATTLE_STATUS_FAINT) && !player_menus::isMainMenuOpenFor(player()) &&
        (getPad()->mPressedButtonFlags & getPadConfigEntry(BUTTON_PROMPT)) != 0) {
        useTalentArtPrompt(menu);
    }
}

// What was picked in the arts palette.
void cf::CtrlPartner::useSelectedArts() {
    CfObjectActor* actor = player();
    const CArtsSelectState* selection =
        battle_swap::isControlling(mMoveObj) ? CMenuArtsSelect::getSelectState()
                                             : CMenuArtsSelect::getPartnerSelectState();
    if (selection == nullptr || selection->mIndex == -1 || isHeldStill()) {
        return;
    }
    if (!actor->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        // Whatever was picked begins the battle
        const CfObjectActor* enemy = getObjectActor(findObjectById(static_cast<int>(actor->getTargetId())));
        if (enemy != nullptr && enemy->isKind(CfObject::KIND_ENE) && actor->hasActorStatus(ACTOR_STATE_IDLE) &&
            !actor->isDead() && !actor->mTarget[0]->mMoveFlags.test(CActParamAnimGame::MOVE_IN_WATER)) {
            actor->setObjFlags(ACTOR_WANTS_BATTLE_START);
        }
        return;
    }
    if (selection->mKind == CArtsSelectState::KIND_COMMAND) {
        // Not between the parts of Dunban's talent art (CtrlPc::handleMenuSelect)
        if (cf::enhanced_arts::isDunbanBlossomDance(
                actor->mDataIndex,
                static_cast<u16>(actor->getArtsSet()->getArtsSlotRC(2, 0)),
                monado::profiles::isEnhanced()) &&
            actor->getActionNo() >= 7 && actor->getActionNo() <= 0xA) {
            return;
        }
        if (selection->mIndex == CArtsSelectState::COMMAND_BATTLE) {
            if (!actor->hasActorStatus(ACTOR_STATE_ANY_HURT)) {
                actor->setObjFlags(ACTOR_WANTS_BATTLE_END);
            }
            return;
        }
        queueCommand(selection->mIndex);
    } else if (actor->getArtsSet2()->getParamAt(selection->mIndex)->isForAllies()) {
        if (battle_swap::isControlling(mMoveObj)) {
            // Main palette encodes mTarget as an mPlayers[] slot index (0..2), which queueArts expects.
            queueArts(selection->mIndex, selection->mTarget);
        } else {
            useArtsOnAlly(selection->mIndex, selection->mTarget);
        }
    } else {
        queueArts(selection->mIndex, -1);
    }
}

// The member in this row of the party has been picked (CMenuArtsSelect::selectTarget).
void cf::CtrlPartner::useArtsOnAlly(int index, int row) {
    CfObjectActor* actor = player();
    CfObjectActor* target = row >= 0 ? findPcByDataId(CtrlObjectParamWork::getSlots()->ids.battle[row]) : nullptr;
    if (target == nullptr || target->isDead() || !fights::canReachAlly(actor, target)) {
        return;
    }
    CAIActionSlot slot;
    slot.setActionOn(target->getObjectId(),
                     artsFlatIndex(actor->getArtsSet()->mActiveRow, index) + CAIActionEntry::AI_ACTION_ARTS_0, 0,
                     CAIActionEntry::AI_ACTION_FLAG_ONE_TRY | CAIActionEntry::AI_ACTION_FLAG_SLOT_GIVEN, 0.0f);
    actor->pushActionFront(&slot);
}

// A gimmick moves the leader alone, and this member stays where it is.
void cf::CtrlPartner::stayBehind(const ml::CVec3& leaderPos) {
    mLeaderPos = leaderPos;
}

// Puts the member next to the leader when it has fallen off the map or the game has moved the leader elsewhere. Otherwise it
// stays where the person has left it, however far away: the world is loaded around both (players::getPlaces).
void cf::CtrlPartner::keepNearLeader(CfObjectActor* leader) {
    CfObjectActor* actor = player();
    CActParamAnimGame* anim = actor->mTarget[0];
    const ml::CVec3 way = *leader->getPosVector() - *actor->getPosVector();
    // Not when the leader has come back to this member (CfObjectImplWalker::updateBattle)
    // Nor when a chain attack has made somebody else the leader for a turn
    if (leader == mLeader && getFlatLengthSq(*leader->getPosVector() - mLeaderPos) > kLeaderJump * kLeaderJump) {
        mHasLeaderJumped = getFlatLengthSq(way) > kLeaderNear * kLeaderNear;
    }
    if (anim->mMoveFlags.test(CActParamAnimGame::MOVE_FATAL)) {
        if (!mHasFallen) {
            CBattleManager::getInstance()->mPartyGauge.setClamped(0); // as when the leader falls
        }
        mHasFallen = true;
    }
    mLeader = leader;
    mLeaderPos = *leader->getPosVector();
    if (talks::isTalker(actor)) {
        mHasLeaderJumped = false; // stays there
        return;
    }
    const bool isLost = mHasLeaderJumped || mMovePc.isWarpRequested() || mHasFallen;
    const bool isInBattle = actor->hasActorStatus(ACTOR_STATE_IN_BATTLE);
    // Not into the air
    const bool canWarp =
        isLost && leader->mTarget[0] != nullptr && leader->mTarget[0]->mFlags.test(CActParamAnim::ANIM_ON_GROUND);
    if (canWarp) {
        mMovePc.requestWarp(0);
        mHasLeaderJumped = false;
    } else if (!isInBattle) {
        return;
    }
    mMovePc.updateBattle(true);
    if (canWarp && !mMovePc.isWarpRequested()) {
        mHasFallen = false; // it has been put there
    }
    if (!isInBattle) {
        anim->mMoveFlags.clear(CActParamAnimGame::MOVE_STOP_AT_EDGE | CActParamAnimGame::MOVE_HOLD_AT_EDGE |
                               CActParamAnimGame::MOVE_EDGE_GRACE | CActParamAnimGame::MOVE_FATAL);
    }
}
