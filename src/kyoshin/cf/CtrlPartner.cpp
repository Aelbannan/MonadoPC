// See CtrlPartner.hpp. The code follows CtrlRemote, the controller of the leader.
#include "kyoshin/cf/CtrlPartner.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version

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
#include "kyoshin/cf/SplitView.hpp"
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
#include "monado/config.hpp"
#include "monolib/math/Utility.hpp"
#include "monolib/scn/SplitScreen.hpp"

namespace {

// Distances to the leader on the ground and in height, in meters. Both have to fit the camera of the leader; a member
// with a camera of their own may go anywhere, the world is loaded around them too (players::getPlaces).
constexpr f32 kLeash = 20.0f; // farther away the stick only leads back
constexpr f32 kWarpBeyondLeash = 12.0f;
constexpr f32 kWarpHeight = 15.0f;
constexpr f32 kLeaderJump = 4.0f; // on the ground, in one frame: something has moved the leader elsewhere
constexpr f32 kLeaderNear = 8.0f; // on the ground: moved to this member
constexpr f32 kTargetRange = 15.0f; // out of battle an enemy as near as this becomes the target
constexpr f32 kSwitchRange = 20.0f; // as near as this the buttons reach
constexpr f32 kKeepTargetRange = 25.0f;

f32 getFlatLengthSq(const ml::CVec3& v) {
    return v.x * v.x + v.z * v.z;
}

// Whether the member can be out of the leader's sight. Also while a menu or a talk of either person fills the screen.
bool hasOwnView() {
    return monado::config::isSplitScreen();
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
    if (!mIsSteered) {
        return CtrlPc::getActivePad();
    }
    return player()->mImpl->hasAnyFlags(CfObjectImpl::FLAG_NO_CONTROL) ? CPadManager::getDummyPad()
                                                                       : player_two::getPad();
}

CPad* cf::CtrlPartner::getPad() {
    return mIsSteered ? player_two::getPad() : CtrlPc::getPad();
}

CScnItemCamera* cf::CtrlPartner::getMoveCamera(CScn* scene) {
    return split_view::isOwnCamera(mMoveObj) ? split_view::getSceneCamera(mMoveObj) : CtrlPc::getMoveCamera(scene);
}

void cf::CtrlPartner::updateInput() {
    const bool hasPerson = player_two::isSteering(mMoveObj);
    if (hasPerson != mHasPerson) {
        setHasPerson(hasPerson);
    }
    const bool isSteered = hasPerson && player()->mTarget[0] != nullptr && !player_two::isLeftToComputer();
    if (isSteered != mIsSteered) {
        setSteered(isSteered);
    }
    if (!isSteered) {
        CtrlPc::updateInput();
        return;
    }

    mInputFlags = 0;
    CfObjectActor* leader = static_cast<CfObjectActor*>(CfGameManager::getPlayer(0));
    followBattle(leader);
    updateTarget();
    updateObjectTarget();
    if (useObject()) {
        return;
    }
    openMenu();
    aim();
    steer();
    updateBattleState();
    updateJump();
    startPartyCommand();
    runNextAction();
    useSelectedArts(leader);
    keepNearLeader(leader);
}

void cf::CtrlPartner::setHasPerson(bool hasPerson) {
    mHasPerson = hasPerson;
    // What the computer had planned, or the person
    player()->ring.queue.clear();
    if (!hasPerson && !player()->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        player()->setTargetId(0);
    }
}

void cf::CtrlPartner::setSteered(bool isSteered) {
    mIsSteered = isSteered;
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
           (getGimmickGlobal()->mFlags & CGimmickGlobal::FLAG_NO_CONTROL) != 0 || CMenuSkipTimer::isCreated() ||
           CMainMenu::getInstance() != nullptr ||
           (gmGameFlags & (GAME_FLAG_PC_CTRL_OFF | GAME_FLAG_TBOX_OPENING | GAME_FLAG_TALK_EVENT)) != 0 ||
           CfMapMineManager::isMining(mMoveObj) ||
           gmTestPauseFlags(PAUSE_FLAG_WAIT_POP | PAUSE_FLAG_WAIT_NEAR_POP | PAUSE_FLAG_PAD_DISABLED) ||
           CfPadTask::isInputDisabled() || actor->mTarget[0]->isHeld();
}

// Goes into battle and out of it with the leader, as the computer does. While the leader is down the others fight on
// (CfObjectImplWalker::updateBattle), and an enemy that attacks then is reason enough.
void cf::CtrlPartner::followBattle(CfObjectActor* leader) {
    CfObjectActor* actor = player();
    if (fights::areSeparate()) {
        // On their own: when they attack or are hit, until no enemy of theirs is left (CfObjectImplPc::findTarget)
        if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_END) != 0) {
            mInputFlags |= INPUT_BATTLE_END;
        } else if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_START) != 0 && !actor->isDead()) {
            mInputFlags |= INPUT_BATTLE_START;
        }
        return;
    }
    const bool isAlone = leader->isDead() && CBattleManager::getInstance()->mEnemyActors.size() != 0;
    if ((actor->hasActorStatus(ACTOR_STATE_IDLE) || actor->hasActorStatus(ACTOR_STATE_JUMP)) && isAlone) {
        actor->setObjFlags(ACTOR_WANTS_BATTLE_START);
    }
    if ((actor->hasActorStatus(ACTOR_STATE_IDLE) || actor->hasActorStatus(ACTOR_STATE_JUMP)) &&
        leader->hasActorStatus(ACTOR_STATE_IN_BATTLE) && !leader->hasActorStatus(ACTOR_STATE_NO_TARGET) &&
        CBattleManager::getInstance()->isBattleMember(leader)) {
        actor->setObjFlags(ACTOR_WANTS_BATTLE_START);
    }
    if (actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) && leader->hasActorStatus(ACTOR_STATE_OUT_OF_BATTLE) &&
        !actor->hasActorStatus(ACTOR_STATE_ANY_HURT)) {
        actor->setObjFlags(ACTOR_WANTS_BATTLE_END);
    }

    if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_END) != 0) {
        mInputFlags |= INPUT_BATTLE_END;
    } else if (actor->checkObjFlags(ACTOR_WANTS_BATTLE_START) != 0 && !actor->isDead() &&
               (isAlone || (leader->hasActorStatus(ACTOR_STATE_IN_BATTLE) &&
                            !leader->hasActorStatus(ACTOR_STATE_COMMAND)))) {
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
    const bool canSwitch = CfGameManager::isClassicController(-1) ? !isHeld(PAD_INPUT_FLAG_CLASSIC_ZR)
                                                                 : isHeld(getPadConfigEntry(BUTTON_TARGET));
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
    if (!split_view::isOwnCamera(mMoveObj)) {
        return;
    }
    CfCam* camera = split_view::getCamera(mMoveObj);
    CfObjectMove* target = static_cast<CfObjectMove*>(findObjectById(static_cast<int>(player()->getTargetId())));
    if (hasJoined && target != nullptr) {
        camera->setFlag(CfCam::CAM_AIM, 1);
        camera->setLookatSrc(target->getPosVector());
    }
    aimCamera(camera, target != mMoveObj ? target : nullptr);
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
        const f32 moveAngle = ml::pi + split_view::getCamera(mMoveObj)->getDir()->y - mMoveAngle;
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
        mMoveAngle = mFaceAngle = ml::math::atan2Rad(sway.x, sway.z);
        mMoveRate = 0.4f;
        impl->setFlags(CfObjectImpl::FLAG_NO_CONTROL, true);
        return;
    }
    mMoveRate = 0.0f;
    if (isHeldStill() || actor->hasActorStatus(ACTOR_STATE_COMMAND)) {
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
        return;
    }
    const f32 tilt = ml::math::sqrt(stickX * stickX + stickY * stickY);
    mMoveRate = (tilt < 1.0f ? tilt : 1.0f) * actor->getSpeedRate();
    if (actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) && !actor->hasActorStatus(ACTOR_STATE_KNOCK_BACK) &&
        !actor->hasActorStatus(ACTOR_STATE_BLOWN_AWAY)) {
        mMoveRate *= 0.81f;
    }

    // At the end of the leash only the part of the way that does not lead farther off is left
    f32 heading = ml::pi + split_view::getCamera(mMoveObj)->getDir()->y - mMoveAngle;
    const ml::CVec3 fromLeader = *actor->getPosVector() - *CfGameManager::getPlayer(0)->getPosVector();
    if (!hasOwnView() && getFlatLengthSq(fromLeader) > kLeash * kLeash) {
        const f32 outward = ml::math::atan2Rad(fromLeader.x, fromLeader.z);
        const f32 turned = wrapAnglePi(heading - outward);
        if (ml::math::cos(turned) > 0.0f) {
            const f32 aside = turned < 0.0f ? -ml::pi / 2.0f : ml::pi / 2.0f;
            mMoveRate *= ml::math::abs(ml::math::sin(turned));
            mMoveAngle = wrapAnglePi(mMoveAngle - (aside - turned));
            heading = outward + aside;
        }
    }
    if (!actor->isVisible()) {
        // CfObjectMove::moveByController, which knows no camera
        mMoveAngle = heading;
    }
}

void cf::CtrlPartner::updateJump() {
    CfObjectActor* actor = player();
    // With L the button belongs to another command
    const bool isTaken = CfGameManager::isClassicController(-1) && isHeld(PAD_INPUT_FLAG_CLASSIC_L);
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
    if (isHeldStill() || CUIWindowManager::isBlocking(1) || actor->isDead() || actor->getTargetId() != 0 ||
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
            isUsable = static_cast<CfObjectPoint*>(object)->getKind() == 0xC; // CfMapMineManager::RespawnPoint
        }
        if (isUsable) {
            mObjectTargetId = object->getObjectId();
        }
    }
}

// Talks, opens a chest or mines. Returns whether this member does nothing else in this frame.
bool cf::CtrlPartner::useObject() {
    mIsUsingPoint = false;
    CfObject* object = mObjectTargetId != 0 ? findObjectById(static_cast<int>(mObjectTargetId)) : nullptr;
    // Together with the camera button it zooms (CtrlRemote::interactTarget)
    if (object == nullptr || isHeld(getPadConfigEntry(BUTTON_CAMERA)) || !isPressed(getPadConfigEntry(BUTTON_TALK))) {
        return false;
    }
    if (object->isPointKind()) {
        mIsUsingPoint = true;
        return false;
    }
    CfObjectImplWalker* leader = dynamic_cast<CfObjectImplWalker*>(CfGameManager::getPlayer(0)->mImpl);
    if (leader == nullptr ||
        !(object->isTboxKind() ? leader->openTbox(player(), object) : leader->startTalkOf(player(), object))) {
        return false;
    }
    player_two::takeControls();
    return true;
}

void cf::CtrlPartner::openMenu() {
    if (!isHeldStill() && !CUIWindowManager::isBlocking(1) && !fights::isOccupied(player()) &&
        isPressed(getPadConfigEntry(BUTTON_MENU))) {
        player_two::openMainMenu();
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
    default:
        return;
    }
    CAIActionSlot action;
    action.setActionOn(impl->mPartyCommand.mTarget->getObjectId(), type, 0, 0, 0.0f);
    actor->startAct(ACTION_IDLE, 0, -1, 1);
    actor->pushActionFront(&action);
    actor->setObjFlags(ACTOR_WANTS_COMMAND);
}

// What was picked in the second arts palette.
void cf::CtrlPartner::useSelectedArts(CfObjectActor* leader) {
    CfObjectActor* actor = player();
    const CArtsSelectState* selection = CMenuArtsSelect::getPartnerSelectState();
    if (selection == nullptr || selection->mIndex == -1 || isHeldStill()) {
        return;
    }
    if (!actor->hasActorStatus(ACTOR_STATE_IN_BATTLE) && fights::areSeparate()) {
        const CfObjectActor* enemy = getObjectActor(findObjectById(static_cast<int>(actor->getTargetId())));
        if (enemy != nullptr && enemy->isKind(CfObject::KIND_ENE) && actor->hasActorStatus(ACTOR_STATE_IDLE) &&
            !actor->isDead() && !actor->mTarget[0]->mMoveFlags.test(CActParamAnimGame::MOVE_IN_WATER)) {
            actor->setObjFlags(ACTOR_WANTS_BATTLE_START);
        }
        return;
    }
    if (!actor->hasActorStatus(ACTOR_STATE_IN_BATTLE)) {
        // Whatever was picked, the leader begins the battle and the party follows. His own enemy goes first.
        CfObjectSelectorData* selector = CfObjectSelectorData::getInstance();
        const CfObject* target = findObjectById(static_cast<int>(selector->getTargetId()));
        const bool hasEnemy = target != nullptr && target->isKind(CfObject::KIND_ENE);
        if (leader->hasActorStatus(ACTOR_STATE_IDLE) && !leader->isDead() &&
            (hasEnemy || (actor->getTargetId() != 0 &&
                          selector->issueRequest(CfObjEnumList::ENUM_TARGET_ENE, 0, actor->getTargetId())))) {
            leader->setObjFlags(ACTOR_WANTS_BATTLE_START);
        }
        return;
    }
    if (selection->mKind == CArtsSelectState::KIND_COMMAND) {
        // Not between the parts of Dunban's talent art (CtrlPc::handleMenuSelect)
        if (actor->mDataIndex == CHARA_DUNBAN && actor->getActionNo() >= 7 && actor->getActionNo() <= 0xA) {
            return;
        }
        if (selection->mIndex == CArtsSelectState::COMMAND_BATTLE) {
            // Only separate fights offer it
            if (fights::areSeparate() && !actor->hasActorStatus(ACTOR_STATE_ANY_HURT)) {
                actor->setObjFlags(ACTOR_WANTS_BATTLE_END);
            }
            return;
        }
        queueCommand(selection->mIndex);
    } else if (actor->getArtsSet2()->getParamAt(selection->mIndex)->isForAllies()) {
        useArtsOnAlly(selection->mIndex);
    } else {
        queueArts(selection->mIndex, -1);
    }
}

// Goes to the member with the least health.
void cf::CtrlPartner::useArtsOnAlly(int index) {
    CfObjectActor* actor = player();
    const bool isForOthers = actor->getArtsSet2()->getParamAt(index)->isForOtherAllies();
    CfObjectActor* target = nullptr;
    for (int i = 0; i < 3; i++) {
        CfObjectActor* member = getObjectActor(CfGameManager::getPlayer(i));
        if (member != nullptr && !member->isDead() && !(isForOthers && member == actor) &&
            (target == nullptr || member->getHpRatio() < target->getHpRatio())) {
            target = member;
        }
    }
    if (target != nullptr) {
        CAIActionSlot slot;
        slot.setActionOn(target->getObjectId(),
                         artsFlatIndex(actor->getArtsSet()->mActiveRow, index) + CAIActionEntry::AI_ACTION_ARTS_0, 0,
                         CAIActionEntry::AI_ACTION_FLAG_ONE_TRY | CAIActionEntry::AI_ACTION_FLAG_SLOT_GIVEN, 0.0f);
        actor->pushActionFront(&slot);
    }
}

// Puts the member next to the leader when it has fallen off the map or the game has moved the leader elsewhere. On a shared
// screen also when it has lost him; with a view of its own the member stays where the person has left it.
void cf::CtrlPartner::keepNearLeader(CfObjectActor* leader) {
    CfObjectActor* actor = player();
    CActParamAnimGame* anim = actor->mTarget[0];
    const ml::CVec3 way = *leader->getPosVector() - *actor->getPosVector();
    constexpr f32 kWarpDistance = kLeash + kWarpBeyondLeash;
    const bool isOutOfView = !hasOwnView() && (getFlatLengthSq(way) > kWarpDistance * kWarpDistance ||
                                               ml::math::abs(way.y) > kWarpHeight);
    // Not when the leader has come back to this member (CfObjectImplWalker::updateBattle)
    // Nor when a chain attack has made somebody else the leader for a turn
    if (leader == mLeader && getFlatLengthSq(*leader->getPosVector() - mLeaderPos) > kLeaderJump * kLeaderJump) {
        mHasLeaderJumped = getFlatLengthSq(way) > kLeaderNear * kLeaderNear;
    }
    if (anim->mMoveFlags.test(CActParamAnimGame::MOVE_FATAL)) {
        mHasFallen = true;
    }
    mLeader = leader;
    mLeaderPos = *leader->getPosVector();
    const bool isLost = isOutOfView || mHasLeaderJumped || mMovePc.isWarpRequested() || mHasFallen;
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
    mMovePc.updateBattle(hasOwnView());
    if (canWarp && !mMovePc.isWarpRequested()) {
        mHasFallen = false; // it has been put there
    }
    if (!isInBattle) {
        anim->mMoveFlags.clear(CActParamAnimGame::MOVE_STOP_AT_EDGE | CActParamAnimGame::MOVE_HOLD_AT_EDGE |
                               CActParamAnimGame::MOVE_EDGE_GRACE | CActParamAnimGame::MOVE_FATAL);
    }
}
