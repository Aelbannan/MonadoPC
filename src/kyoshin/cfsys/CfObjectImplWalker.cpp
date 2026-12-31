#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "monolib/core/CView.hpp"

#include "kyoshin/cf/CfCamBase.hpp"
#include "kyoshin/cf/object/CfObjectEff.hpp" // PC version
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/object/CfObjectColl.hpp"
#include "kyoshin/cf/object/CfObjectTbox.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectNpc.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CPartyGauge.hpp"
#include "kyoshin/CGimmickGlobal.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"
#include "kyoshin/cf/CfSpawnPose.hpp"
#include "kyoshin/cf/BattleSwap.hpp"
#include "kyoshin/cf/CameraLock.hpp" // PC version
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/SplitView.hpp"
#include "kyoshin/cf/object/CActorParamSkillTable.hpp"
#include "monolib/scn/CScn.hpp"
#include "libs/monolib/src/scn/CScnItemModel.hpp"
#include "libs/monolib/src/scn/CScnItemModelNw4r.hpp"

#include "kyoshin/cf/CfAward.hpp"
#include "kyoshin/cf/voice/CCharVoiceMan.hpp"
#include "kyoshin/menu/CMenuKizunagram.hpp"
#include "kyoshin/menu/CMenuZeal.hpp"
#include "kyoshin/CTaskGameEff.hpp"
#include "kyoshin/cfsys/CfObjectImpl.hpp"
#include "kyoshin/CUICfManager.hpp"
#include <PowerPC_EABI_Support/MSL_C/MSL_Common/rand.h>
#include "kyoshin/cf/CtrlBase.hpp"
#include "kyoshin/cf/CtrlNpc.hpp"
#include "kyoshin/cf/object/CfObjectSelectorObj.hpp"
#include <monolib/device/CDeviceVI.hpp>
#include <string.h>
#include "kyoshin/cf/CfGameManagerData.hpp"  // H3 label-owner decl (gmScene; gmGameFlags)
#include "kyoshin/plugin/ocBdat.hpp"
#include "kyoshin/cf/CfGameManager.hpp"  // cf::CfGameManager::getCamera (owner)
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/CQuestWindow.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/CSysWinBuff.hpp"
#include "kyoshin/menu/CMenuQstCnt.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "kyoshin/menu/CMenuTutorialList.hpp"
#include "kyoshin/CQuestData.hpp"
#include "kyoshin/menu/CMenuBattleDamage.hpp"
#include "kyoshin/menu/CMenuItemExchange.hpp"
#include "kyoshin/menu/CMenuUpdate.hpp"
#include "kyoshin/CTalkWindow.hpp"

// name-guess: player priority of the talk start and end sounds, inlined at its three call sites. Evidence: its 80.0f
// opens the pool.
u32 getTalkSoundPriority() {
    f32 value = 80.0f;
    return (u32)value;
}

void cf::CfObjectImplWalker::init() {
    cf::CBattleManager::getInstance()->setFlag(cf::CBattleManager::BATTLE_FLAG_NO_ATTACK_YET, 1);
    CfObjectImplPc::init();
    mTalkId = 0;
    mTalkStep = PARTY_TALK_START;
    mTalkRow = 0;
    mIsHighReply = 0;
    mTalkPartnerId = 0;
    mHasPresetPartner = 0;
    mTboxOpenerId = 0;
    mIsOpeningTbox = 0;
    mDownTimer = 0.0f;
    mIsComingBack = false;
    mSafePos = ml::CVec3::zero;
}

// The windows of the talk that runs, and what is left to do when it is over. PC version: also for another player, and then
// while the leader stands still (CfObjectPc::update).
void cf::CfObjectImplWalker::updateTalk() {
    {
        const cf::talks::OutsideScope outside;
        updateMutters();
    }
    if (cf::talks::countRunning() == 0) {
        stepTalk();
        return;
    }
    for (int i = 0; i < cf::talks::kMaxCount; i++) {
        const cf::talks::TalkScope talk(i);
        if (cf::talks::getId() != 0 && !cf::talks::isHeld()) {
            stepTalk();
        }
    }
}

cf::CfObjectImplWalker::TalkState cf::CfObjectImplWalker::getTalkState() {
    TalkState state;
    state.talkId = mTalkId;
    state.step = mTalkStep;
    state.row = mTalkRow;
    state.isHighReply = mIsHighReply;
    state.partnerId = mTalkPartnerId;
    state.hasPresetPartner = mHasPresetPartner;
    for (const u32 flag : {FLAG_PARTY_TALK, FLAG_EXCHANGE_TALK, FLAG_QUEST_REPORTED}) {
        state.flags |= hasAnyFlags(flag) ? flag : 0;
    }
    return state;
}

void cf::CfObjectImplWalker::setTalkState(const TalkState& state) {
    mTalkId = state.talkId;
    mTalkStep = state.step;
    mTalkRow = state.row;
    mIsHighReply = state.isHighReply;
    mTalkPartnerId = state.partnerId;
    mHasPresetPartner = state.hasPresetPartner;
    clearFlags(FLAG_PARTY_TALK | FLAG_EXCHANGE_TALK | FLAG_QUEST_REPORTED);
    setFlags(state.flags, true);
}

void cf::CfObjectImplWalker::stepTalk() {
    updateTalkWindow();
    if (gmGameFlags & GAME_FLAG_BIT_23) {
        if (!cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_TALK_EVENT)) {
            getTalker()->lookAtNode(nullptr, "JUhead");
            getTalker()->setActorStatus(cf::ACTOR_STATE_IDLE);
            gmGameFlags &= ~GAME_FLAG_BIT_23;
        }
    }
    if (gmGameFlags & GAME_FLAG_PARTY_TALK) {
        if (!cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_TALK_EVENT)) {
            getTalker()->lookAtNode(nullptr, "JUhead");
            getTalker()->setActorStatus(cf::ACTOR_STATE_IDLE);
            gmGameFlags &= ~GAME_FLAG_PARTY_TALK;
            CQuestData::reportToQuests(QUEST_GOAL_ITEM, 0, 0);
        }
    }
}

// Per-frame update of the player: walk speed, talks, battle, target and what the controller asks for (talk, exchange
// of items, treasure box).
void cf::CfObjectImplWalker::update() {
    if (mActor != nullptr &&
        *mActor->getRunSpeed() != 0.0f) {
        mActor->setRunSpeed(*mActor->getRunSpeed());
        mActor->setWalkSpeed(
            *mActor->getRunSpeed() * 0.5f);
    }
    if (static_cast<cf::CfObjectMove*>(mObject)->isReady()) {
        if (mActor != nullptr) {
            updateTalk();
            updateBattle();
            updateTargetSelection();
            updateTarget();
            cf::CtrlBase* cast = dynamic_cast<cf::CtrlBase*>(mActor->getController());
            if (cast != nullptr) {
                if (cast->isTalkRequested()) onTalkRequested();
                if (cast->isExchangeRequested()) startExchangeTalk();
                if (cast->isTboxRequested()) startTboxOpening();
                if (gmGameFlags & GAME_FLAG_TBOX_OPENING) updateTboxOpening();
            }
            CfObjectImplMove::updateGroundContact();
        }
        if (mMoveObject->mModelData != nullptr) {
            getCharEffect()->update();
            mVoice.updatePosition();
        }
    }
}

cf::CCharEffect* cf::CfObjectImplPc::getCharEffect() { return &mEffect; }

static bool isLockedOut(const ml::CVec3& pos) {
    ml::CVec3 place = pos;
    return (getGimmickGlobal()->mFlags & CGimmickGlobal::FLAG_LOCK_ACTIVE) && !getGimmickGlobal()->isInLockArea(&place);
}

static void warpPlayer(cf::CfObjectActor* actor, const ml::CVec3& pos) {
    actor->warp(&pos);
    actor->mTarget[0]->setAnimVelocity(&ml::CVec3::zero);
    actor->mTarget[0]->mDrift = ml::CVec3::zero;
    actor->setTransparency(1.0f);
    actor->fadeIn(20.0f);
    if (cf::CfCam* camera = cf::split_view::getCamera(actor)) {
        camera->resetView(0);
    }
}

// PC version: puts a player next to `other` as soon as that one stands on something. When a locked area keeps the
// two apart, to `safePos` instead. Returns whether it has.
static bool warpToPlayer(cf::CfObjectActor* actor, cf::CfObjectActor* other, const ml::CVec3& safePos) {
    if (isLockedOut(*other->getPosVector()) && !isLockedOut(safePos)) {
        warpPlayer(actor, safePos);
        return true;
    }
    cf::CActParamAnimGame* ground = other->mTarget[0];
    if (!ground->mFlags.test(CActParamAnim::ANIM_ON_GROUND) && !ground->mMoveFlags.test(cf::CActParamAnimGame::MOVE_IN_WATER)) {
        return false;
    }
    // As CtrlMovePC::updateBattle puts a member next to the leader. Where there is no room: to the same place.
    const ml::CVec3 center = *other->getPosVector();
    cf::CfSpawnPose pose(center, other->getRotY(), 1, (u16)ml::math::mtRand(), 2.0f, 4.0f);
    const ml::CVec3 height(0.0f, 0.8f, 0.0f);
    ml::CVec3 spot;
    if (pose.place(&spot) == 0 || probeSegment(center + height, spot + height, SCN_COLI_SKIP_PC | SCN_COLI_WATER) != 0 ||
        isLockedOut(spot)) {
        spot = center;
    }
    warpPlayer(actor, spot);
    return true;
}

void cf::CfObjectImplPc::noteSafePos() {
    cf::CActParamAnimGame* body = mActor->mTarget[0];
    if (body != nullptr && !mActor->isDead() && body->mFlags.test(CActParamAnim::ANIM_ON_GROUND) &&
        !(body->mMoveFlags & (cf::CActParamAnimGame::MOVE_FATAL | cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR))) {
        mSafePos = *mActor->getPosVector();
    }
}

bool cf::CfObjectImplPc::isDownOnBadGround() {
    return (mActor->mActorFlags & cf::CActorParam::ACTOR_FLAG_KILLED_BY_GROUND) ||
           (mActor->mTarget[0] != nullptr && (mActor->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR));
}

// PC version: killed by the ground nobody could revive a player, and they would lie there forever. `other` is a player
// who stands. With so little HP not onto ground that hurts.
bool cf::CfObjectImplPc::returnFromBadGround(cf::CfObjectActor* other) {
    if (!isDownOnBadGround() || mActor->mTarget[0] == nullptr ||
        (other->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR) || !warpToPlayer(mActor, other, mSafePos)) {
        return false;
    }
    const bool isInBattle = cf::fights::hasEnemies(mActor);
    mActor->mActorFlags &= ~cf::CActorParam::ACTOR_FLAG_KILLED_BY_GROUND;
    mActor->addHp(1.0f);
    mActor->initTension();
    mActor->startAct(cf::ACTION_REVIVE, isInBattle ? 0 : 1, -1, 1);
    if (!isInBattle) {
        mActor->setObjFlags(cf::ACTOR_WANTS_BATTLE_END);
    }
    return true;
}

// Every frame: the game is over after a fall into the deep. While the player is down it gets up again when the battle
// has ended; without help it is a game over.
void cf::CfObjectImplWalker::updateBattle() {
    CfObjectImplPc::updateBattle();
    if (gmPauseFlags & PAUSE_FLAG_BIT_19) return;

    // PC version: while another player stands the game goes on. MOVE_FATAL is only there for one frame, and the other one
    // may be in the air (mIsComingBack).
    const bool canGoOn = (gmGameFlags & (GAME_FLAG_EVENT | GAME_FLAG_GAME_OVER)) == 0;
    cf::CfObjectActor* other = canGoOn ? cf::players::findOther(mActor, true) : nullptr;
    // The others may only be down in a vision that leaves this one alone
    const bool isVisionPlaying = cf::fights::isLeftAlone(mActor) && cf::CBattleManager::getInstance() != nullptr &&
                                 cf::CBattleManager::getInstance()->mVision.isPlaying();
    noteSafePos();
    if (mActor->mTarget[0] != nullptr && cf::CfGameManager::testDebugFlag(0x800) == 0 &&
        ((mActor->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_FATAL) || mIsComingBack)) {
        // The first fall is an award.
        cf::CfObjectActor* playerObj = static_cast<cf::CfObjectActor*>(cf::CfGameManager::getPlayer(0));
        if (mActor == playerObj) {
            if (cf::CfGameManager::getAwardCount(AWARD_FALL_DEATH) == 0) {
                cf::CfGameManager::setAwardCount(AWARD_FALL_DEATH, 1);
                cf::CfGameManager::queueAward(AWARD_FALL_DEATH);
            }
        }
        if (cf::CBattleManager::getInstance() != nullptr && !mIsComingBack) {
            cf::CBattleManager::getInstance()->mPartyGauge.setClamped(0);
        }
        cf::CfObjectActor* standing = canGoOn ? cf::players::findOther(mActor, false) : nullptr;
        if (standing != nullptr) {
            mIsComingBack = !warpToPlayer(mActor, standing, mSafePos);
        } else if (isVisionPlaying) {
            mIsComingBack = true; // later
        } else {
            mIsComingBack = mIsComingBack && (gmGameFlags & GAME_FLAG_EVENT) != 0; // goes on after the event
            cf::CfGameManager::beginGameOver(1);
        }
    }
    if (mActor->getMaxHp() == 0.0f) return;

    if (other != nullptr) {
        mDownTimer = 0.0f; // PC version: the time runs once nobody stands
    }
    if (mActor->hasActorStatus(cf::ACTOR_STATE_DEFEATED)) {
        if (!cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT) && !isVisionPlaying && other == nullptr) {
            // Game over after 60 seconds.
            mDownTimer = mDownTimer + gmScene->getFrameDelta();
            f32 frames = (f32)(CDeviceVI::getTargetFramerate() * 0x3c);
            if (mDownTimer >= frames) {
                cf::CfGameManager::beginGameOver(0);
                mDownTimer = 0.0f;
            }
        }
        // Nothing happens to the two actors of a running vision.
        cf::CVisionSub* rec = cf::CBattleManager::getInstance()->getActiveVision();
        if (!cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT) || rec == nullptr ||
            (rec->mTargetId != mActor->mObjectId && rec->mActorId != mActor->mObjectId)) {
            f32 dist = *mActor->getAttackTimer();
            CfEnumListHolder holder;
            holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, cf::CfObjEnumList::ENUM_OPT_ALIVE);

            // Out of battle with a party member left: stand up again.
            if (mActor->mTarget[0] != nullptr && mActor->mTarget[0]->hasReachedEnd(0) &&
                !(mActor->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR) &&
                    !(mActor->mActorFlags & cf::CActorParam::ACTOR_FLAG_KILLED_BY_GROUND) &&
                !cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_GAME_OVER) &&
                !cf::fights::hasEnemies(mActor) &&
                holder.get()->mObjList.mCount != 0) {
                mActor->addHp(1.0f);
                mActor->initTension();
                mActor->startAct(cf::ACTION_REVIVE, 1, -1, 1);
                mActor->setObjFlags(cf::ACTOR_WANTS_BATTLE_END);
                cf::CfGameManager::cancelGameOver();
                return;
            }
            if (!cf::CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT) && !isVisionPlaying) {
                holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, cf::CfObjEnumList::ENUM_OPT_NOT_FALLEN);
                if (dist > 5.0f && other != nullptr) {
                    if (returnFromBadGround(other)) { // PC version
                        return;
                    }
                } else if (dist > 5.0f) {
                    // Nobody can revive the player: the party gauge is too
                    // low, no helper is left or the battle is over.
                    if (cf::CBattleManager::getInstance()->mPartyGauge.gaugeValue < 0x64 ||
                        holder.get()->mObjList.mCount == 0 ||
                        cf::CBattleManager::getInstance()->mPartyActors.size() == 0 ||
                        (mActor->mActorFlags & cf::CActorParam::ACTOR_FLAG_KILLED_BY_GROUND)) {
                        cf::CfGameManager::beginGameOver(0);
                    }
                    if (mActor->mTarget[0] != nullptr &&
                        (mActor->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR)) {
                        cf::CfGameManager::beginGameOver(0);
                    }
                }
            }
        }
    }
    // Back on its feet: the timer starts anew.
    if (!mActor->hasActorStatus(cf::ACTOR_STATE_DEFEATED)) {
        mDownTimer = 0.0f;
    }
}

// Looks after the target of the player: drops it when it is gone, takes the nearest one when there is none, and follows
// the target selection.
void cf::CfObjectImplWalker::updateTarget() {
    if (cf::battle_swap::isSwappedOut(mActor)) {
        CfObjectImplPc::updateTarget();
        return;
    }
    if (gmGameFlags & (GAME_FLAG_TALK_EVENT | GAME_FLAG_VISION_EVENT)) return;
    if (gmScene->getFrameDelta() == 0.0f) return;
    u32 targetId = CfObjectSelectorData::getInstance()->getTargetId();
    cf::CfObjectMove* actor =
        static_cast<cf::CfObjectMove*>(findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId()));
    if (targetId != 0) {
        if (actor == nullptr || !actor->isVisible() ||
            ((actor->mKindFlags & cf::CfObject::KIND_NPC) && actor->getTransparency() != 0.0f)) {
            changeTarget(0);
            mActor->setActorStatus(cf::ACTOR_STATE_NO_TARGET);
        } else {
            cf::CfObjectMove* src = getMoveObject(actor);
            if (src != nullptr && !src->isModelShown()) {
                changeTarget(0);
                mActor->setActorStatus(cf::ACTOR_STATE_NO_TARGET);
            }
        }
    } else if ((int)targetId == 0) {
        mActor->setActorStatus(cf::ACTOR_STATE_NO_TARGET);
    }

    // In a battle, without a target that can be attacked: takes the nearest enemy, or leaves the battle.
    if (!mActor->hasActorStatus(cf::ACTOR_STATE_OUT_OF_BATTLE) &&
        ((mActor->hasActorStatus(cf::ACTOR_STATE_TARGET_DEFEATED) && actor == nullptr) ||
        mActor->hasActorStatus(cf::ACTOR_STATE_NO_TARGET) ||
         (actor != nullptr && !(actor->mKindFlags & cf::CfObject::KIND_ENE) && !(actor->mKindFlags & cf::CfObject::KIND_PC)))) {
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_BATTLE_ENE_2, 0);
        cf::fights::filterInReach(holder.get(), mActor); // PC version
        holder.get()->sortEntriesByDistance(getPosVector());
        if (holder.get()->mObjList.mCount != 0) {
            if (CfObjectSelectorData::getInstance()->issueRequest(cf::CfObjEnumList::ENUM_TARGET_ENE, 0,
                holder.get()->getObjectIdAt(0))) {
                changeTarget(CfObjectSelectorData::getInstance()->getTargetId());
            } else {
                mActor->setObjFlags(cf::ACTOR_WANTS_BATTLE_END);
            }
        } else if (mActor->hasActorStatus(cf::ACTOR_STATE_ANY_CAST)) {
            mActor->startAct(cf::ACTION_BREAK_OFF, 0, -1, 1);
        } else if (mActor->hasActorStatus(cf::ACTOR_STATE_IN_BATTLE)) {
            mActor->setObjFlags(cf::ACTOR_WANTS_BATTLE_END);
        }
    }
    // The character follows the selection, or the selection the character.
    if (CfObjectSelectorData::getInstance()->getTargetId() != 0) {
        if (CfObjectSelectorData::getInstance()->getTargetId() != mActor->getTargetId() &&
            !mActor->isStatusActive(cf::BATTLE_STATUS_TARGET_LOCK)) {
            // Without control of the player only during a chain attack.
            if (!mActor->mImpl->hasAnyFlags(cf::CfObjectImpl::FLAG_NO_CONTROL) ||
                (cf::CBattleManager::getInstance()->mChain.isRunningFor(mActor) &&
                 mActor->getMove()->mTargetId != 0) ||
                (cf::CBattleManager::isVisionTellRunningFor(mActor) &&
                 mActor->getMove()->mTargetId != 0)) {
                changeTarget(CfObjectSelectorData::getInstance()->getTargetId());
            }
        }
    } else if (mActor->getTargetId() != 0 && !(gmGameFlags & GAME_FLAG_TALK_EVENT)) {
        if (CfObjectSelectorData::getInstance()->issueRequest(cf::CfObjEnumList::ENUM_TARGET_ENE, 0,
            mActor->getTargetId())) {
            if (cf::CBattleManager::getInstance()->checkFlag(cf::CBattleManager::BATTLE_FLAG_NO_ATTACK_YET) != 0) {
                findTarget();
            }
        } else {
            changeTarget(0);
            mActor->setActorStatus(cf::ACTOR_STATE_NO_TARGET);
        }
    }
}

// Passes what the controller asks for on to the target selection.
void cf::CfObjectImplWalker::updateTargetSelection() {
    if (cf::battle_swap::isSwappedOut(mActor)) {
        return;
    }
    cf::CtrlBase* cast = dynamic_cast<cf::CtrlBase*>(mActor->getController());
    if (gmScene->getFrameDelta() != 0.0f && cast != nullptr) {
        if (cast->isNextTargetRequested()) {
            CfObjectSelectorData::getInstance()->requestNextTarget();
        }
        if (cast->isPrevTargetRequested()) {
            CfObjectSelectorData::getInstance()->requestPrevTarget();
        }
        if (cast->isTargetCancelled()) {
            CfObjectSelectorData::getInstance()->fetchResult();
            changeTarget(0);
        }
        if (cast->isTargetRequested()) {
            CfObjectSelectorData::getInstance()->reissueRequest();
        }
        if (cast->isRetargetRequested()) {
            CfObjectSelectorData::getInstance()->reissueRequest();
        }
        cast->vfunc30();
        cast->vfunc34();
        cast->vfunc38();
        cast->vfunc3C();
        cast->vfunc40();
    }
}

// name-guess: the quest is fulfilled and waits for the report.
static inline bool isQuestFulfilled(int state) {
    bool done = true;
    if (state != QUEST_STATE_FULFILLED_A && state != QUEST_STATE_FULFILLED_B) done = false;
    return done;
}

void cf::CfObjectImplWalker::updateMutters() {
    {
        // Pick the one talkable NPC in the middle of the screen and show its
        // talk window; close the windows of the others.
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_NPC, 0);
        ml::CVec3* pos = mActor->getPosVector();
        holder.get()->filterInRange(pos, 1, 15.0f);
        holder.get()->filterOnScreen(gmScene, 1);
        ml::CRect16 rect = gmScene->getView(-1)->getScreenClientRect();
        s32 found = 0;
        for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
            cf::CfObjEnumList::sObjInfo* item = holder.get()->getEntryAt(i);
            cf::CfObjectMove* src = getMoveObject(item->object);
            if ((gmGameFlags & GAME_FLAG_TALK_EVENT) || (item->mMarks & cf::CfObjEnumList::MARK_REJECTED) ||
                item->mScreenPos.x < (f32)(rect.mSize.x / 4) || item->mScreenPos.x > (f32)(rect.mSize.x / 4 * 3) ||
                found != 0 || src->getTransparency() != 0.0f || src->getAppearAlpha() != 1.0f ||
                !src->isVisible() || src->mTarget[0] == nullptr || !src->isModelShown() ||
                src->mModel == nullptr || !gmScene->isFadeInDone() ||
                (!mActor->hasActorStatus(cf::ACTOR_STATE_IDLE) && !mActor->hasActorStatus(cf::ACTOR_STATE_JUMP))) {
                if (src->checkObjFlags(cf::ACTOR_WANTS_MUTTER) != 0) {
                    CUIWindowManager::closeTalkWhenDone(src->mObjectId);
                    src->clearObjFlags(cf::ACTOR_WANTS_MUTTER);
                }
            } else if (!CTalkWindow::isActive()) {
                src->setObjFlags(cf::ACTOR_WANTS_MUTTER);
                found = 1;
            }
        }
    }

}

void cf::CfObjectImplWalker::updateTalkWindow() {
    if (!(gmGameFlags & GAME_FLAG_TALK_EVENT)) return;

    cf::CfObjectActor* talker = getTalker(); // PC version: any player
    if (talker->mTarget[0] == nullptr) return;
    if (cf::talks::hasLostGround(!(talker->mTarget[0]->mFlags.test(CActParamAnim::ANIM_ON_GROUND)) && // PC version
        !(talker->mTarget[0]->mMoveFlags & cf::CActParamAnimGame::MOVE_IN_WATER))) {
        // The player lost the ground under its feet: ends the talk.
        CUIWindowManager::closeAll(1, 0);
        talker->lookAtNode(nullptr, "JUhead");
        talker->setActorStatus(cf::ACTOR_STATE_IDLE);
        gmGameFlags &= ~GAME_FLAG_TALK_EVENT;
        cf::CfObject* actor = findObjectById((int)getTalkTargetId());
        if (actor != nullptr) {
            actor->clearObjFlags(cf::ACTOR_WANTS_TALK);
            actor->setObjState(cf::ACTOR_STATE_IDLE);
            actor->setTargetId(0);
            if (actor->mKindFlags & cf::CfObject::KIND_NPC) {
                static_cast<cf::CfObjectModel*>(actor)->lookAtNode(nullptr, "JUhead");
            }
        }
        return;
    }

    int busy = 0;
    if (!CUIWindowManager::isBlocking(1)) {
        if (hasAnyFlags(cf::CfObjectImpl::FLAG_PARTY_TALK)) {
            if (stepPartyTalk(mTalkId, 0) != 0) return;
        } else if (hasAnyFlags(cf::CfObjectImpl::FLAG_EXCHANGE_TALK)) {
            if (stepExchangeTalk(0, 0) != 0) return;
        }
    }
    if (getQuestWindowCount() != 0) return;

    CfEnumListHolder holder;
    holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC | cf::CfObjEnumList::ENUM_NPC |
            cf::CfObjEnumList::ENUM_POINT, 0);
    cf::CfObject* src;
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        src = findObjectById(holder.get()->getObjectIdAt(i));
        if (talker != src && cf::talks::isOfCurrent(src) && // PC version
            (src->checkObjFlags(cf::ACTOR_WANTS_TALK) != 0 || src->checkObjFlags(cf::ACTOR_KEEPS_TALK) != 0 || src->checkObjState(cf::ACTOR_STATE_TALK) != 0)) {
            busy = 1;
            break;
        }
    }
    if (busy == 0 && !CUIWindowManager::isBlocking(1)) {
        holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
        for (u32 i = 0; cf::talks::hidesOthers() && i < holder.get()->mObjList.mCount; i++) {
            cf::CfObjectMove* src = getMoveObject(findObjectById(holder.get()->getObjectIdAt(i)));
            if (src->mObjectFlags & cf::CfObject::OBJ_VISIBLE) {
                src->fadeIn(20.0f);
            }
        }
        cf::CfObject* actor = findObjectById((int)talker->getTargetId());
        if (actor != nullptr) {
            if (!hasAnyFlags(cf::CfObjectImpl::FLAG_QUEST_REPORTED) && !(gmGameFlags & GAME_FLAG_PARTY_TALK)) {
                CQuestData* quest = CQuestData::loadAcceptedOf(actor->mDataIndex);
                if (quest != nullptr) {
                    if (isQuestFulfilled(quest->mState)) {
                        quest->finish();
                        setFlags(cf::CfObjectImpl::FLAG_QUEST_REPORTED, true);
                        return;
                    }
                    if ((int)quest->mState == 2) {
                        if (CUIWindowManager::getSelectNum() == 0) {
                            quest->finish();
                        } else {
                            quest->restart();
                        }
                    }
                } else {
                    CQuestData* offer = CQuestData::loadOfferOf(actor->mDataIndex);
                    if (offer != nullptr) {
                        if ((int)CUIWindowManager::getSelectNum() == 1) {
                            offer->accept();
                        } else {
                            CUIWindowManager::getSelectNum();
                        }
                    }
                }
            } else {
                clearFlags(cf::CfObjectImpl::FLAG_QUEST_REPORTED);
            }
            if (actor->mKindFlags & cf::CfObject::KIND_NPC) {
                cf::CfObjectNpc* npc = static_cast<cf::CfObjectNpc*>(
                    static_cast<cf::CfObjectMove*>(actor)->getNpc());
                if (npc->getRltMeet() != 0) {
                    setGameFlag(npc->getRltMeet() + FLAG_NPC_MEET, 1);
                    awardNpcsMet();
                }
                if (!(gmGameFlags & GAME_FLAG_PARTY_TALK)) {
                    int memberId = talker->mDataIndex;
                    if (memberId == cf::CHARA_FIORA_MECHON) memberId = cf::CHARA_FIORA;
                    CQuestData::reportToQuests(QUEST_GOAL_TALK, actor->mDataIndex, memberId);
                }
                CtrlObjectParamWork::setLastTalkNpc(npc->mDataIndex);
            } else if ((actor->mKindFlags & cf::CfObject::KIND_POINT) || (actor->mKindFlags & cf::CfObject::KIND_ATTR)) {
                CQuestData::reportToQuests(QUEST_GOAL_TALK_ENEMY, actor->mDataIndex, 0);
            }
        }
        talker->lookAtNode(nullptr, "JUhead");
        talker->setActorStatus(cf::ACTOR_STATE_IDLE);
        gmGameFlags &= ~GAME_FLAG_TALK_EVENT;
    }
}

// PC version: the player whose talk it is, or the leader.
cf::CfObjectActor* cf::CfObjectImplWalker::getTalker() {
    cf::CfObjectActor* talker = cf::talks::getTalker();
    return talker != nullptr ? talker : mActor;
}

// PC version: whom they talk to. Only the leader has the target selection.
u32 cf::CfObjectImplWalker::getTalkTargetId() {
    cf::CfObjectActor* talker = getTalker();
    return talker == mActor ? CfObjectSelectorData::getInstance()->getTargetId() : talker->getTargetId();
}

// The move of the player hits its target.
void cf::CfObjectImplWalker::onHit(CActParamAnim* src) {
    if (src == mActor->mTarget[0]) {
        getController();
        cf::CBattleManager::getInstance()->hitTargets(mActor);
    }
}

// The action `kind` of the player starts.
void cf::CfObjectImplWalker::onTransition(CActParamAnim* src, u32 kind, const CActParamRec* rec, u32 prevKind,
    u32 actionNo) {
    if (src != mActor->mTarget[0]) return;
    CfObjectImplPc::onTransition(src, kind, rec, prevKind, actionNo);
    switch (kind) {
        case cf::ACTION_BATTLE_START:
            mActor->clearObjFlags(cf::ACTOR_WANTS_TURN);
            CfObjectSelectorData::getInstance()->setRequestParams(cf::CfObjEnumList::ENUM_TARGET_ENE, 0, 0);
            break;
        case cf::ACTION_BATTLE_END:
            mActor->clearObjFlags(cf::ACTOR_DEFEAT_SHOWN);
            mActor->mObjectFlags &= ~cf::CfObject::OBJ_FADE_OUT;
            CfObjectSelectorData::getInstance()->setRequestParams(cf::CfObjEnumList::ENUM_TARGET_ANY,
                    cf::CfObjEnumList::ENUM_OPT_VISIBLE | cf::CfObjEnumList::ENUM_OPT_IN_CONE, 0);
            break;
        case cf::ACTION_ATTACK:
            if (mActor->hasActorStatus(cf::ACTOR_STATE_IDLE)) {
                cf::CBattleManager::getInstance()->registerBattleActor(mActor);
            }
            break;
        case cf::ACTION_HURT:
            // A hit ends the talk.
            if (mActor->hasActorStatus(cf::ACTOR_STATE_TALK) || mActor->hasActorStatus(2)) {
                mActor->setActorStatus(cf::ACTOR_STATE_HURT_OUT_OF_BATTLE);
                CUIWindowManager::closeAll(1, 0);
            }
            mActor->clearObjFlags(cf::ACTOR_WANTS_BATTLE_START);
            break;
    }
}


// Points the camera at the target and calls the party to the battle.
void cf::CfObjectImplWalker::onJoinBattle() {
    if (cf::battle_swap::isSwappedOut(mActor)) {
        CfObjectImplPc::onJoinBattle();
        return;
    }
    if (CfObjectSelectorData::getInstance()->getTargetId() != 0) {
        findTarget();
    }
    mActor->mObjectState->clearObjState(cf::ACTOR_STATE_TARGET_DEFEATED);
    mActor->mObjectState->clearObjState(cf::ACTOR_STATE_NO_TARGET);
    cf::CfCam* gm = cf::CfGameManager::getInstance()->getCamera();
    if (gm != nullptr && cf::camera_lock::aimsOnJoin(0)) {
        gm->setFlag(cf::CfCam::CAM_AIM, 1);
        if (CfObjectSelectorData::getInstance() != nullptr) {
            cf::CfObjectMove* obj = static_cast<cf::CfObjectMove*>(
                findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId()));
            if (obj != nullptr) {
                gm->setLookatSrc(obj->getPosVector());
            }
        }
    }
    // The rest of the party joins.
    CfEnumListHolder holder;
    holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, cf::CfObjEnumList::ENUM_OPT_NOT_READY);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        cf::CfObject* obj = findObjectById(holder.get()->getObjectIdAt(i));
        // PC version: with separate fights the other players are left out, and the rest comes when it is close (CtrlPc)
        if (obj != cf::CfGameManager::getPlayer(0) && !cf::fights::areSeparate()) {
            (getObjectActor(obj))->setObjFlags(cf::ACTOR_WANTS_BATTLE_START);
        }
    }
    // name-guess: the first enemy: the timing press for the start of the battle, unless arts opened it.
    if (!cf::fights::hasEnemies(mActor)) { // PC version: or none of this player
        if (!(mActor->getSelectedMove()->mFlags[1].flags & (cf::CActorMove::MOVE_ARTS | cf::CActorMove::MOVE_TALENT_ARTS))) {
            {
                bool off = getGameFlag(FLAG_TUTORIAL_SUDDEN_COMMU) == 0;
                if (!off) {
                    CUICfManager::createZealMenu(CMenuZeal::KIND_BATTLE_START, 1.0f);
                    cf::CfObjectEff* effect = CTaskGameEff::createCasterEffect(0xC3, nullptr);
                    if (effect != nullptr) {
                        effect->setHalves(1); // PC version: the button is for the leader (CMenuZeal)
                    }
                }
            }
        }
    }
    CfObjectImplPc::onJoinBattle();
}

void cf::CfObjectImplWalker::onLeaveBattle() {
    mActor->createController(cf::CfObjectMove::CONTROLLER_REMOTE);
    CfObjectImplPc::onLeaveBattle();
}

// Fades out the NPCs around the one that is the target.
void cf::CfObjectImplWalker::hideOtherNpcs() {
    if (!cf::talks::hidesOthers()) return; // PC version
    cf::CfObject* v = findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId());
    if (v == nullptr) {
        v = findObjectById((int)mActor->getTargetId());
    }
    if (v == nullptr) return;
    cf::CfObjectMove* mgr = static_cast<cf::CfObjectMove*>(v)->getNpc();
    if (mgr == nullptr) return;

    CfEnumListHolder holder;
    holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        cf::CfObjectMove* src = getMoveObject(
            findObjectById(holder.get()->getObjectIdAt(i)));
        if (src == mgr) continue;
        if (src->mKindFlags & cf::CfObject::KIND_EVENT) continue;
        if (!src->isVisible()) continue;
        src->fadeOut(20.0f);
    }
}

// Puts the character back to its previous position.
static inline void moveToPrevPos(cf::CfObjectMove& move) {
    move.setPos(&move.mTarget[0]->mPrevPos);
}

// The player asks to talk: outside of a battle and of the minutes around 6:00 and 18:00, starts the talk with the
// selected NPC, or touches the selected point. During a talk it goes on to the next line.
void cf::CfObjectImplWalker::onTalkRequested() {
    if (cf::fights::isOccupied(mActor)) return;
    if (cf::talks::isRunning() && !(cf::fights::areSeparate() && cf::talks::canTouch(mActor))) { // PC version
        if (cf::talks::isTalker(mActor)) hideOtherNpcs();
        return;
    }
    cf::CfObject* actor = findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId());
    if (actor == nullptr) {
        actor = findObjectById((int)mActor->getTargetId());
    }
    if (actor != nullptr) startTalk(mActor, actor);
}

// PC version: the second part of onTalkRequested, for any player.
void cf::CfObjectImplWalker::startTalk(cf::CfObjectActor* talker, cf::CfObject* actor) {
    if (!cf::talks::canTalk(talker, actor)) return;
    u16 h = cf::CfGameManager::getClockHour();
    u16 m = cf::CfGameManager::getClockMinute();
    u32 t = (u32)m + (u32)h * 60;
    if ((0x167 <= t && t <= 0x169) || (0x437 <= t && t <= 0x439)) return;
    if (getGimmickGlobal()->mFlags & CGimmickGlobal::FLAG_TOUCH_WAIT) return;
    if (CMenuQstCnt::isCreated()) return;
    cf::CActParamAnimGame* bf = talker->mTarget[0];
    if (bf != nullptr) {
        if (bf->mClimbFlags & cf::CActParamAnimGame::CLIMB_ACTIVE) return;
        if (!(bf->mMoveFlags & cf::CActParamAnimGame::MOVE_ON_GROUND) &&
            !(bf->mMoveFlags & cf::CActParamAnimGame::MOVE_IN_WATER)) return;
    }
    u32 kindFlags = actor->mKindFlags;
    bool isNpc = kindFlags & cf::CfObject::KIND_NPC;
    if (isNpc) {
        cf::CfObjectNpc* mgr = static_cast<cf::CfObjectNpc*>(static_cast<cf::CfObjectMove*>(actor)->getNpc());
        if (mgr->getIconType() == 9) return;
        if (mgr->getAppearAlpha() < 1.0f) return;
        if (!(mgr->mObjectFlags & cf::CfObject::OBJ_VISIBLE) || (mgr->mObjectFlags & (cf::CfObject::OBJ_APPEAR | cf::CfObject::OBJ_DISAPPEAR))) return;
        if (!gmScene->isFadeInDone()) return;
        if (cf::CfGameManager::isEventActive()) return;
        if (static_cast<cf::CtrlNpc*>(mgr->getController())->isActive()) return;
        if (cf::player_menus::isNoticePageOpenFor(talker) || // PC version
            CSysWinBuff::getInstance() != nullptr) return;
        cf::CfObjectMove& move = *talker;
        cf::CActParamAnimGame* bsub = move.mTarget[0];
        if (!(bsub->mMoveFlags & cf::CActParamAnimGame::MOVE_IN_WATER)) {
            // Not without ground or water under the player.
            int blocked = 1;
            ml::CVec3 pos = *move.getPosVector() + ml::CVec3(0.0f, 0.8f, 0.0f);
            if (ScnColi_QueryVertical(&pos, -6.0f, 0.0f, SCN_COLI_SKIP_PC, 0, 0) != 0) {
                if (ScnColi_GetHitNormal(0)->y > 0.0f) {
                    blocked = 0;
                }
            }
            if (blocked != 0) return;
        }
        if (talker->checkObjFlags(cf::ACTOR_WANTS_TALK) == 0) {
            CUIWindowManager::closeAll(1, 1);
        }
        CMenuUpdate::requestRemove();
        mgr->setObjFlags(cf::ACTOR_WANTS_TALK);
        mgr->setTargetId(talker->mObjectId);
        cf::CActParamAnimGame* sub = mgr->mTarget[0];
        if (sub != nullptr) {
            if (!sub->mData.mMain.mFlags.test(ACT_FLAG_NO_TALK_VOICE)) {
                if (mgr->mKindFlags & cf::CfObject::KIND_HUMAN_NPC) {
                    mgr->requestVoice(
                        0x1195, -1, 1.0f, 30.0f);
                } else {
                    mgr->playSound(0x65, 0,
                                  getTalkSoundPriority(),
                                  1.0f, 30.0f);
                }
            }
        }
        if (talker->mTarget[0] != nullptr) {
            talker->mTarget[0]->mMoveFlags |= cf::CActParamAnimGame::MOVE_SET_DOWN;
            moveToPrevPos(*talker);
        }
        cf::talks::begin(this, talker, mgr, GAME_FLAG_TALK_EVENT); // PC version: sets the flag
        cf::talks::addSpeaker(actor);
        if (static_cast<cf::CfObjectMove*>(actor)->mTarget[0] != nullptr) {
            talker->lookAtNode(actor, "JUhead");
        }
        // The others fade out, see hideOtherNpcs.
        {
            CfEnumListHolder holder;
            holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
            for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
                cf::CfObjectMove* src = getMoveObject(
                    findObjectById(holder.get()->getObjectIdAt(i)));
                if (src != mgr) {
                    if (cf::talks::hidesOthers() && src->isVisible()) {
                        src->fadeOut(20.0f);
                    }
                }
            }
            awardCountTalk();
        }
    } else if ((kindFlags & cf::CfObject::KIND_POINT) || (kindFlags & cf::CfObject::KIND_ATTR)) {
        cf::CfObjectPoint* point =
            dynamic_cast<cf::CfObjectPoint*>(actor);
        if (point->getKind() == 0xc) return;
        if (point->mIsGimmick != 0) {
            getGimmickGlobal()->mTouchedObject = actor;
            getGimmickGlobal()->mToucherId = talker->getObjectId(); // PC version
            return;
        }
        if (cf::player_menus::isNoticePageOpenFor(talker) || // PC version
            CSysWinBuff::getInstance() != nullptr) return;
        CMenuUpdate::requestRemove();
        point->setObjFlags(cf::ACTOR_WANTS_TALK);
        cf::talks::begin(this, talker, actor, GAME_FLAG_TALK_EVENT); // PC version: sets the flag
        {
            CfEnumListHolder holder;
            holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
            for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
                cf::CfObjectMove* talk =
                    getMoveObject(findObjectById(
                        holder.get()->getObjectIdAt(i)));
                if (cf::talks::hidesOthers() && talk->isVisible()) {
                    talk->fadeOut(20.0f);
                }
            }
        }
    } else if (kindFlags & cf::CfObject::KIND_TBOX) {
        return;
    }
    CUIWindowManager::clearSelectNum();
    talker->clearObjFlags(cf::ACTOR_WANTS_TALK);
    talker->setActorStatus(cf::ACTOR_STATE_TALK);
    talker->clearAttackTimer();
}

// PC version: another player talks to somebody. Returns whether the talk begins.
bool cf::CfObjectImplWalker::startTalkOf(cf::CfObjectActor* talker, cf::CfObject* person) {
    if (cf::fights::isOccupied(talker) || !cf::talks::canTalk(talker, person)) {
        return false;
    }
    startTalk(talker, person);
    if (!cf::talks::isTalker(talker) || !(cf::talks::getFlagsOf(talker) & GAME_FLAG_TALK_EVENT)) {
        return false;
    }
    talker->setTargetId(person->mObjectId);
    return true;
}

// PC version: with several players one of those who are close to the talk answers, or nobody (0).
u32 cf::CfObjectImplWalker::pickAnswerer() {
    u32 ids[cf::players::kMaxCount] = {};
    int count = 0;
    for (int i = 0; i < cf::players::kMaxCount; i++) {
        cf::CfObjectActor* member = static_cast<cf::CfObjectActor*>(cf::CfGameManager::getPlayer(i));
        if (member != nullptr && member != getTalker() && cf::talks::canWeighIn(member)) {
            ids[count++] = member->mObjectId;
        }
    }
    return count != 0 ? ids[rand() % count] : 0;
}

// Party talk in three steps: the walker opens it, a party member answers (well or
// badly, depending on their relation) and after a good answer the walker replies.
// The lines come from the pctalk tables. Returns 1 when a line was started, 0
// when the talk is over.
int cf::CfObjectImplWalker::stepPartyTalk(int talkId, int hasPresetPartner) {
    cf::CfObjectActor* talker = getTalker(); // PC version: any player
    const char* tbl[3] = {"pctalk_01", "pctalk_02", "pctalk_02"};
    CBdat* bdat = CBdat::getInstance();
    if (talkId != 0 && mTalkStep != PARTY_TALK_END) {
        if (!hasAnyFlags(cf::CfObjectImpl::FLAG_PARTY_TALK)) {
            setFlags(cf::CfObjectImpl::FLAG_PARTY_TALK, true);
            mTalkStep = PARTY_TALK_START;
            mTalkId = talkId;
        }
        BdatHeader* fp = CBdat::getInstance()->getFP(tbl[mTalkStep]);
        if (fp != nullptr && bdat != nullptr) {
            int rowCount = CBdat::getMaxRow(fp);
            switch (mTalkStep) {
            case PARTY_TALK_START: {
                mHasPresetPartner = hasPresetPartner;
                cf::CfObject* obj = findObjectById((int)getTalkTargetId());
                if (obj != nullptr) {
                    obj->setObjState(cf::ACTOR_STATE_TALK);
                }
                for (int i = 0; i < rowCount; i++) {
                    int idx = i + 1;
                    BdatValue cKind = getBdatStringColumnValue(fp, "type", idx);
                    if (cKind.b == talkId) {
                        BdatValue cType = getBdatStringColumnValue(fp, "server", idx);
                        int speakerId;
                        int memberId = talker->mDataIndex;
                        speakerId = cType.b;
                        if (memberId == cf::CHARA_FIORA_MECHON) memberId = cf::CHARA_FIORA;
                        if (memberId == speakerId) {
                            char* col3 =
                                getBdatStringColumnValue(fp, "message", idx).str;
                            CUIWindowManager::createTalk(talker->mObjectId, col3, 1);
                            mTalkStep++;
                            return 1;
                        }
                    }
                }
                break;
            }
            case PARTY_TALK_ANSWER: {
                if (mHasPresetPartner == 0) {
                    // 86 times out of 100 only one of two groups is asked, picked at
                    // random, otherwise anybody.
                    u32 mask;
                    if (rand() % 100 < 0x56) {
                        mask = (rand() & 1) ? cf::CfObjEnumList::ENUM_MEMBER_2 : cf::CfObjEnumList::ENUM_MEMBER_3;
                    } else {
                        mask = 0;
                    }
                    if (cf::fights::areSeparate()) { // PC version
                        mTalkPartnerId = mask != 0 ? pickAnswerer() : 0;
                    } else {
                        CfEnumListHolder holder;
                        holder.get()->startEnumObjects(mask, 0);
                        mTalkPartnerId = holder.get()->findFirstUnmarkedId();
                    }
                }
                cf::CfObjectMove* talk =
                    getMoveObject(findObjectById((int)mTalkPartnerId));
                if (talk == nullptr) break;
                int talkIndex = talk->mDataIndex;
                if (talkIndex == 8) talkIndex = 3;
                for (int row = 0; row < rowCount; row++) {
                    int idx = row + 1;
                    BdatValue cKind = getBdatStringColumnValue(fp, "type", idx);
                    if (cKind.b == talkId) {
                        BdatValue cType = getBdatStringColumnValue(fp, "server", idx);
                        int speakerId;
                        int memberId = talker->mDataIndex;
                        speakerId = cType.b;
                        if (memberId == cf::CHARA_FIORA_MECHON) memberId = cf::CHARA_FIORA;
                        if (memberId == speakerId) {
                            BdatValue cFight = getBdatStringColumnValue(fp, "receiver", idx);
                            if (cFight.b == talkIndex) {
                                char* pTime =
                                    getBdatStringColumnValue(fp, "low_receiver", idx).str;
                                // The label ends in the relation number, one or two digits before a colon.
                                s32 digit = (s8)pTime[9] - '0';
                                if ((u8)pTime[0xb] == ':') {
                                    digit = digit * 10 + ((s8)pTime[0xa] - '0');
                                }
                                int hit = getGameFlag(
                                    getFlagInRange(FLAG_RANGE_PC_RELATE, digit + 1));
                                mIsHighReply = 0;
                                if (rand() % 100 < hit * 0.02f * 0.6f + 20.0f) {
                                    mIsHighReply = 1;
                                }
                                char* col5 = getBdatStringColumnValue(
                                    fp, mIsHighReply ? "high_receiver"
                                                        : "low_receiver",
                                    idx).str;
                                CUIWindowManager::createTalk(talk->mObjectId, col5, 1);
                                mTalkRow = idx;
                                mTalkStep++;
                                // PC version: another player answers, but goes on with what they do
                                if (!cf::players::isPlayer(talk)) {
                                    talk->lookAtNode(talker, "JUhead");
                                    talk->setObjState(cf::ACTOR_STATE_TALK);
                                    cf::talks::addSpeaker(talk);
                                }
                                awardCountReply();
                                return 1;
                            }
                        }
                    }
                }
                break;
            }
            case PARTY_TALK_REPLY: {
                if (mIsHighReply == 0) break;
                char* col = getBdatStringColumnValue(
                    fp, "high_server", mTalkRow).str;
                CUIWindowManager::createTalk(talker->mObjectId, col, 1);
                cf::CfObjectMove* talk =
                    getMoveObject(findObjectById((int)mTalkPartnerId));
                if (talk != nullptr) {
                    talker->lookAtNode(talk, "JUhead");
                }
                mTalkStep++;
                return 1;
            }
            }
        }
    }

    // The talk is over or could not go on: everyone looks away again.
    cf::CfObjectMove* talk =
        getMoveObject(findObjectById((int)mTalkPartnerId));
    // PC version: not one who has been attacked meanwhile, or another player
    if (talk != nullptr && (!cf::fights::areSeparate() || talk->checkObjState(cf::ACTOR_STATE_TALK) != 0)) {
        talk->lookAtNode(nullptr, "JUhead");
        talk->setObjState(cf::ACTOR_STATE_IDLE);
    }
    cf::CfObjectMove* talk2 =
        getMoveObject(
            findObjectById((int)getTalkTargetId()));
    if (talk2 != nullptr) {
        talker->lookAtNode(talk2, "JUhead");
    }
    mTalkId = 0;
    mTalkStep = PARTY_TALK_START;
    mTalkRow = 0;
    mIsHighReply = 0;
    mHasPresetPartner = 0;
    clearFlags(cf::CfObjectImpl::FLAG_PARTY_TALK);
    return 0;
}

// The player asks for an exchange of items: starts the talk with the selected NPC when it is one who exchanges, not
// in a battle, an event or the minutes around 6:00 and 18:00. stepExchangeTalk goes on with it.
void cf::CfObjectImplWalker::startExchangeTalk() {
    startExchange(mActor, findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId()));
}

// PC version: the same for any player.
void cf::CfObjectImplWalker::startExchange(cf::CfObjectActor* talker, cf::CfObject* actor) {
    if (cf::fights::isOccupied(talker)) return;
    if (!cf::talks::canTalk(talker, nullptr)) return; // PC version
    if (gmGameFlags & (GAME_MASK_EVENT_SCENE | GAME_FLAG_TALK_EVENT | GAME_FLAG_PARTY_TALK)) return;
    if (actor == nullptr) return;
    if (CMenuQstCnt::isCreated()) return;
    u16 h = cf::CfGameManager::getClockHour();
    u16 m = cf::CfGameManager::getClockMinute();
    u32 t = (u32)m + (u32)h * 60;
    if ((0x167 <= t && t <= 0x169) || (0x437 <= t && t <= 0x439)) return;

    if (actor->mKindFlags & cf::CfObject::KIND_NPC) {
        cf::CfObjectNpc* mgr = static_cast<cf::CfObjectNpc*>(static_cast<cf::CfObjectMove*>(actor)->getNpc());
        if ((s32)mgr->getIconType() != cf::CfObjectNpc::ICON_TYPE_EXCHANGE) return;
        if (mgr->getAppearAlpha() < 1.0f) return;
        if (!(mgr->mObjectFlags & cf::CfObject::OBJ_VISIBLE) || (mgr->mObjectFlags & (cf::CfObject::OBJ_APPEAR | cf::CfObject::OBJ_DISAPPEAR))) return;
        if (mgr->checkObjState(cf::ACTOR_STATE_TURNS) != 0) return;
        if (!cf::talks::canTalk(talker, mgr)) return; // PC version
        CUIWindowManager::closeAll(1, 1);
        if (cf::player_menus::isNoticePageOpenFor(talker) || // PC version
            CSysWinBuff::getInstance() != nullptr) return;
        CMenuUpdate::requestRemove();
        mgr->setObjFlags(cf::ACTOR_WANTS_TALK);
        mgr->setTargetId(talker->mObjectId);
        cf::talks::begin(this, talker, mgr, GAME_FLAG_TALK_EVENT | GAME_FLAG_PARTY_TALK); // PC version: sets the flags
        setFlags(cf::CfObjectImpl::FLAG_EXCHANGE_TALK, true);
        cf::talks::addSpeaker(actor);
        talker->lookAtNode(actor, "JUhead");

        // The others fade out, see hideOtherNpcs.
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_ENE | cf::CfObjEnumList::ENUM_NPC, 0);
        for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
            cf::CfObjectMove* src = getMoveObject(
                findObjectById(holder.get()->getObjectIdAt(i)));
            if (src == mgr) continue;
            if (!cf::talks::hidesOthers() || !src->isVisible()) continue;
            src->fadeOut(20.0f);
        }
        talker->setActorStatus(cf::ACTOR_STATE_TALK);
        talker->clearAttackTimer();
        if (talker->mTarget[0] != nullptr) {
            talker->mTarget[0]->mMoveFlags |= cf::CActParamAnimGame::MOVE_SET_DOWN;
            moveToPrevPos(*talker);
        }
        // SKILL_EXCHANGE_VALUE_UP of any character, in the party or not, is shown when it helps.
        int found = 0;
        int* base = CtrlObjectParamWork::getSlots()->ids.all;
        for (int j = 0; j < 9; j++) {
            if (base[j] != 0 &&
                CtrlObjectParamWork::getCharEntry((u16)base[j])->mSkillTable
                    .TestBit(cf::SKILL_EXCHANGE_VALUE_UP) != 0) {
                found = 1;
            }
        }
        if (found != 0) {
            CMenuBattleDamage::showLabel(talker->mObjectId, cf::SKILL_EXCHANGE_VALUE_UP,
                                         CMenuBattleDamage::LABEL_BUFF | CMenuBattleDamage::LABEL_SKILL);
        }
    }
    // PC version: beside the talk of somebody else this would be the step of that one
    if ((actor->mKindFlags & cf::CfObject::KIND_NPC) || !cf::talks::isApart()) {
        mTalkStep = EXCHANGE_TALK_START;
    }
}

// PC version: another player exchanges items with somebody. Returns whether the talk begins.
bool cf::CfObjectImplWalker::startExchangeOf(cf::CfObjectActor* talker, cf::CfObject* person) {
    startExchange(talker, person);
    if (!cf::talks::isTalker(talker) || !(cf::talks::getFlagsOf(talker) & GAME_FLAG_TALK_EVENT)) {
        return false;
    }
    talker->setTargetId(person->mObjectId);
    return true;
}

// The talk with an NPC who exchanges items, step by step (mTalkStep). When nobody talks any more it goes to
// the last step, which clears the talk. Always returns 1.
int cf::CfObjectImplWalker::stepExchangeTalk(int, int) {
    // The NPC is the target of the player.
    BdatHeader* npcTable;
    cf::CfObjectActor* talker = getTalker(); // PC version: any player
    cf::CfObjectMove* mgr = static_cast<cf::CfObjectMove*>(findObjectById((int)getTalkTargetId()));
    mgr = mgr != nullptr ? mgr->getNpc() : nullptr;
    npcTable = ::cf::CfBdat::spFldNpcListFileData;

    int found = 0;
    {
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC | cf::CfObjEnumList::ENUM_NPC, 0);
        for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
            cf::CfObjectMove* talk =
                getMoveObject(
                    findObjectById(holder.get()->getObjectIdAt(i)));
            if (talker == talk || !cf::talks::isOfCurrent(talk)) { // PC version
                continue;
            }
            if (talk->checkObjFlags(cf::ACTOR_WANTS_TALK) != 0 || talk->checkObjState(cf::ACTOR_STATE_TALK) != 0) {
                found = 1;
                break;
            }
        }

        if (found == 0 || mgr == nullptr) {
            // Nobody talks any more.
            talker->lookAtNode(nullptr, "JUhead");
            talker->setActorStatus(cf::ACTOR_STATE_IDLE);
            gmGameFlags &= ~GAME_FLAG_TALK_EVENT;
            mTalkStep = EXCHANGE_TALK_END;
        }
    }

    switch (mTalkStep) {
    case EXCHANGE_TALK_START:
        if (mgr->checkObjState(cf::ACTOR_STATE_TALK) != 0) {
            BdatValue talkId = getBdatStringColumnValue(npcTable, "exc_talk_id", mgr->mDataIndex);
            int kind = talkId.b;
            BdatValue col = getBdatStringColumnValue(
                ::cf::CfBdat::spCurExTalkListFileData, "exc_talk1", kind);
            CUIWindowManager::closeAll(1, 1);
            mTalkPartnerId = mgr->mObjectId;
            mTalkRow = kind;
            CUIWindowManager::createTalk(mTalkPartnerId, col.str, 1);
            mgr->playSound(0x65, 0,
                          getTalkSoundPriority(),
                          1.0f, 30.0f);
            mTalkStep++;
        }
        break;
    case EXCHANGE_TALK_OPEN_WINDOW: {
        CUIWindowManager::createTalk(mTalkPartnerId, "<ex>", 1);
        mTalkStep++;
        mgr->stopSound(0x65, 0);
        break;
    }
    case EXCHANGE_TALK_WINDOW_CLOSED:
        if (CMenuItemExchange::gotPresent() != 0) {
            CUIWindowManager::createTalk(mTalkPartnerId,
                          getBdatStringColumnValue(
                              ::cf::CfBdat::spCurExTalkListFileData, "exc_talk2",
                              mTalkRow).str,
                          1);
            mgr->playSound(0x66, 0,
                          getTalkSoundPriority(),
                          1.0f, 30.0f);
            mTalkStep++;
        } else {
            CUIWindowManager::createTalk(mTalkPartnerId,
                          getBdatStringColumnValue(
                              ::cf::CfBdat::spCurExTalkListFileData, "exc_talk3",
                              mTalkRow).str,
                          1);
            mTalkStep = EXCHANGE_TALK_END;
        }
        break;
    case EXCHANGE_TALK_PRESENT: {
        // The present of the NPC.
        BdatValue ev = getBdatStringColumnValue(
            npcTable, "present", (int)mgr->mDataIndex);
        CUIWindowManager::createGetItemMulti(ev.h, 0, 0, 0, 0, 1, 0, 1, 0);
        mTalkStep++;
        break;
    }
    case EXCHANGE_TALK_GOODBYE:
        CUIWindowManager::createTalk(mTalkPartnerId,
                      getBdatStringColumnValue(
                          ::cf::CfBdat::spCurExTalkListFileData, "exc_talk3",
                          mTalkRow).str,
                      1);
        mTalkStep++;
        break;
    case EXCHANGE_TALK_END:
        // Clears the members of the talk and the flag for it.
        mTalkId = 0;
        mTalkStep = EXCHANGE_TALK_START;
        mTalkRow = 0;
        mIsHighReply = 0;
        mTalkPartnerId = 0;
        mHasPresetPartner = 0;
        clearFlags(cf::CfObjectImpl::FLAG_EXCHANGE_TALK);
        break;
    }
    return 1;
}

// Changes the target of the player.
void cf::CfObjectImplWalker::changeTarget(u32 id) {
    if (cf::battle_swap::isSwappedOut(mActor)) {
        CfObjectImplPc::changeTarget(id);
        return;
    }
    u32 bound = mActor->getTargetId();
    if (bound != id) {
        mActor->setTargetId(id);
        u32 g = CfObjectSelectorData::getInstance()->getTargetId();
        bound = mActor->getTargetId();
        if (bound != g) {
            cf::CfObjectMove& sub = *mActor;
            u32 own = sub.mObjectId;
            bound = sub.getTargetId();
            if (bound != own) {
                mActor->setObjFlags(cf::ACTOR_WANTS_TURN);
            }
        }
        if (id == 0) {
            mActor->clearObjFlags(cf::ACTOR_WANTS_TALK);
        }
        onTargetChanged(id);
    } else {
        if (id != 0) {
            mActor->mObjectState->clearObjState(cf::ACTOR_STATE_NO_TARGET);
        }
    }
}

// Opens the targeted chest, if there is no battle, no event and no window.
void cf::CfObjectImplWalker::startTboxOpening() {
    openTbox(getObjectActor(cf::CfGameManager::getPlayer(0)),
             findObjectById((int)CfObjectSelectorData::getInstance()->getTargetId()));
}

// Whether it begins to open.
bool cf::CfObjectImplWalker::openTbox(cf::CfObjectActor* rec, cf::CfObject* found) {
    if (cf::fights::isOccupied(rec)) return false;
    if (cf::talks::isRunning() || !cf::talks::canBegin(rec)) return false; // PC version
    if (gmGameFlags & (GAME_MASK_EVENT_SCENE | GAME_FLAG_MAP_JUMP | GAME_FLAG_GIMMICK_JUMP | GAME_FLAG_TBOX_OPENING |
                       GAME_FLAG_TALK_EVENT | GAME_FLAG_VISION_EVENT | GAME_FLAG_PARTY_TALK)) return false;
    if (CUIWindowManager::isBlocking(1)) return false;
    if (rec != nullptr) {
        if (rec->mTarget[0] != nullptr &&
            rec->mTarget[0]->mMoveFlags & (cf::CActParamAnimGame::MOVE_FALLING |
                cf::CActParamAnimGame::MOVE_FALLING_DEEP)) {
            return false;
        }
        if (rec->isDead()) return false;
        if (gmGameFlags & GAME_FLAG_EVENT) return false;
    }
    if (found == nullptr) return false;
    if ((found->mKindFlags & cf::CfObject::KIND_TBOX) == 0) return false;
    cf::CfObjectTbox* actor = static_cast<cf::CfObjectTbox*>(found);
    CScnItemModel* sub = actor->mModel;
    if (sub != nullptr) {
        sub->setHideWhenCulled(0);
    }
    actor->startAct(0x21, 0, -1, 1);
    actor->setGlowSignal(1);
    CUIWindowManager::closeAll(1, 0);
    gmGameFlags |= GAME_FLAG_TBOX_OPENING;
    cf::CfGameManager::getInstance()->mOpenTboxId = actor->mObjectId;
    mIsOpeningTbox = 1;
    mTboxOpenerId = rec != nullptr ? rec->mObjectId : 0;
    return true;
}

// name-guess: whether the player may open the chest (out of battle, input ready).
static inline bool canOpenTbox(cf::CfObjectTbox* obj, cf::CfObjectActor* rec) {
    bool ok = true;
    if (rec == nullptr || rec->isDead()) ok = false;
    else if (obj == nullptr) ok = false;
    else if (gmTestGameFlags(GAME_FLAG_EVENT)) ok = false;
    else if (gmTestGameFlags(GAME_FLAG_MAP_JUMP)) ok = false;
    else if (!cf::CfGameManager::isFadeInDone()) ok = false;
    return ok;
}

// While a chest opens: gives up when the player can no longer open it; at the end of the motion shows
// what was in it and counts it for the awards.
void cf::CfObjectImplWalker::updateTboxOpening() {
    if ((gmGameFlags & (GAME_MASK_EVENT_SCENE | GAME_FLAG_TALK_EVENT | GAME_FLAG_VISION_EVENT | GAME_FLAG_PARTY_TALK)) ||
        CUIWindowManager::isBlocking(1) || mIsOpeningTbox == 0) return;
    if ((gmGameFlags & GAME_FLAG_TBOX_OPENING) == 0) return;
    cf::CfObject* found = findObjectById((int)cf::CfGameManager::getInstance()->mOpenTboxId);
    if (found == nullptr) return;
    if (!(found->mKindFlags & cf::CfObject::KIND_TBOX)) return;
    cf::CfObjectTbox* obj = static_cast<cf::CfObjectTbox*>(found);
    if (!canOpenTbox(obj, getObjectActor(findObjectById((int)mTboxOpenerId)))) {
        // Give up.
        mIsOpeningTbox = 0;
        if (obj != nullptr && obj->mModel != nullptr)
            obj->mModel->releaseChrAnim(nullptr);
        gmGameFlags &= ~GAME_FLAG_TBOX_OPENING;
        cf::CfGameManager::getInstance()->mOpenTboxId = 0;
    } else {
        cf::CActParamAnimGame* sub = obj->mTarget[0];
        if (sub != nullptr) {
            if (sub->getAttachedAnimTime() == sub->getAttachedAnimLength() - 1.0f) {
                CItemFour::rollEnemyBox(obj->mTbox.mRank, obj->mTbox.mRow);
                CUIWindowManager::createGetItemMulti(&sBoxItems, 0);
                gmGameFlags &= ~GAME_FLAG_TBOX_OPENING;
                mIsOpeningTbox = 0;
                // Awards for the number of chests opened.
                if (obj->mTbox.mRank == ITEM_DROP_RARE) {
                    u32 c = cf::CfGameManager::getAwardCount(AWARD_RANK_2_BOXES_10) + 1;
                    cf::CfGameManager::setAwardCount(AWARD_RANK_2_BOXES_10, c);
                    if (c == 10) {
                        cf::CfGameManager::queueAward(AWARD_RANK_2_BOXES_10);
                    } else if (c == 50) {
                        cf::CfGameManager::queueAward(AWARD_RANK_2_BOXES_50);
                    }
                }
                if (obj->mTbox.mRank == ITEM_DROP_SUPER_RARE) {
                    u32 c = cf::CfGameManager::getAwardCount(AWARD_RANK_3_BOXES_1) + 1;
                    cf::CfGameManager::setAwardCount(AWARD_RANK_3_BOXES_1, c);
                    if (c == 1) {
                        cf::CfGameManager::queueAward(AWARD_RANK_3_BOXES_1);
                    } else if (c == 10) {
                        cf::CfGameManager::queueAward(AWARD_RANK_3_BOXES_10);
                    } else if (c == 50) {
                        cf::CfGameManager::queueAward(AWARD_RANK_3_BOXES_50);
                    }
                }
                if (obj->mTbox.mRank >= ITEM_DROP_RARE) {
                    u32 c = cf::CfGameManager::getAwardCount(AWARD_BOXES_1000) + 1;
                    cf::CfGameManager::setAwardCount(AWARD_BOXES_1000, c);
                    if (c == 1000) {
                        cf::CfGameManager::queueAward(AWARD_BOXES_1000);
                    }
                }
            }
        }
    }
}

// The timing press at the start of a battle succeeded (isBest: with RESULT_BEST): raises the lowest
// tension of the party, and the ON_PRESS skills may give it a status.
void cf::CfObjectImplWalker::onZealSuccess(u32 isBest) {
    {
        CfEnumListHolder holderA;
        holderA.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
        for (u32 i = 0; i < holderA.get()->mObjList.mCount; i++) {
            cf::CfObjectActor* rec = getObjectActor(
                holderA.get()->getObjectAt((int)i));
            if (rec->getTensionLevel() == TENSION_LOWEST) {
                rec->setTensionLevel(TENSION_LOW);
            }
        }
    }

    if (isBest != 0) {
        cf::CBattleManager::getInstance()->applyTensionEvent(mActor, nullptr, cf::CBattleManager::TENSION_EVENT_BATTLE_START_BEST, 0);
    } else {
        cf::CBattleManager::getInstance()->applyTensionEvent(mActor, nullptr, cf::CBattleManager::TENSION_EVENT_BATTLE_START, 0);
    }
    CCharVoiceMan::enqueueBattleBeginVoice(mActor);

    CfEnumListHolder holder;
    holder.get()->startEnumObjects(cf::CfObjEnumList::ENUM_PC, 0);
    for (u32 i = 0; i < holder.get()->mObjList.mCount; i++) {
        cf::CfObjectActor* rec = getObjectActor(
            holder.get()->getObjectAt((int)i));
        if (rec->getSkillTable() == nullptr) continue;

        s32 effectValue;
        s32 chance;
        f32 effectTime;
        cf::CBattleStateEntry spawn;
        // getSkillTable() is called again for every query.
        cf::CActorParamSkillTable* sub = rec->getSkillTable();
        // The two for the resistances have a chance to work, the others always do. Each goes to the whole party.
        if (sub->QuerySumMaxFloat(cf::SKILL_PARTY_PHYS_RESIST_UP_ON_PRESS, &effectValue, &chance, &effectTime) &&
            (s32)ml::math::mtRand(100) < chance) {
            memset(&spawn, 0, sizeof(cf::CBattleStateEntry));
            spawn.mId = cf::BATTLE_STATUS_PHYS_RESIST_UP;
            spawn.mValue = effectValue;
            spawn.mTimeLeft = effectTime;
            for (u32 j = 0; j < holder.get()->mObjList.mCount; j++) {
                cf::CfObjectActor* item = getObjectActor(
                    holder.get()->getObjectAt((int)j));
                cf::CBattleManager::getInstance()->applySelfEvent(item, &spawn,
                    cf::SKILL_PARTY_PHYS_RESIST_UP_ON_PRESS);
            }
        }
        sub = rec->getSkillTable();
        if (sub->QuerySumMaxFloat(cf::SKILL_PARTY_ETHER_RESIST_UP_ON_PRESS, &effectValue, &chance, &effectTime) &&
            (s32)ml::math::mtRand(100) < chance) {
            memset(&spawn, 0, sizeof(cf::CBattleStateEntry));
            spawn.mId = cf::BATTLE_STATUS_ETHER_RESIST_UP;
            spawn.mValue = effectValue;
            spawn.mTimeLeft = effectTime;
            for (u32 j = 0; j < holder.get()->mObjList.mCount; j++) {
                cf::CfObjectActor* item = getObjectActor(
                    holder.get()->getObjectAt((int)j));
                cf::CBattleManager::getInstance()->applySelfEvent(item, &spawn,
                    cf::SKILL_PARTY_ETHER_RESIST_UP_ON_PRESS);
            }
        }
        sub = rec->getSkillTable();
        if (sub->QuerySumFloat(cf::SKILL_PARTY_ATTACK_SPEED_UP_ON_PRESS, &effectValue, &effectTime)) {
            memset(&spawn, 0, sizeof(cf::CBattleStateEntry));
            spawn.mId = cf::BATTLE_STATUS_ATTACK_SPEED_UP;
            spawn.mValue = effectValue;
            spawn.mTimeLeft = effectTime;
            for (u32 j = 0; j < holder.get()->mObjList.mCount; j++) {
                cf::CfObjectActor* item = getObjectActor(
                    holder.get()->getObjectAt((int)j));
                cf::CBattleManager::getInstance()->applySelfEvent(item, &spawn,
                    cf::SKILL_PARTY_ATTACK_SPEED_UP_ON_PRESS);
            }
        }
        sub = rec->getSkillTable();
        if (sub->GetSum(cf::SKILL_PARTY_TENSION_ON_PRESS, &effectValue)) {
            for (u32 j = 0; j < holder.get()->mObjList.mCount; j++) {
                cf::CfObjectActor* item = getObjectActor(
                    holder.get()->getObjectAt((int)j));
                item->addTension(effectValue);
            }
        }
    }
}

void cf::CfObjectImplWalker::onZealFail() {}

cf::CfObjectImplWalker::~CfObjectImplWalker() {}
