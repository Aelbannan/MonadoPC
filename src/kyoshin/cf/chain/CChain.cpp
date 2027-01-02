#include "kyoshin/menu/EnhancedChainList.hpp" // PC version
#include "kyoshin/cf/BattleEffects.hpp" // PC version
#include <cstring>
#include <iterator>
#include "kyoshin/action/CActParamAnim.hpp"
#include <types.h>
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/object/CActorParamSkillTable.hpp"
#include "kyoshin/cf/CPcEffect07.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"
#include "kyoshin/cf/chain/CChain.hpp"
#include "kyoshin/cf/CfTime.hpp"
#include "kyoshin/cf/chain/CChainVoice.hpp"
#include "kyoshin/cf/chain/CChainTimer.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/CUIErrMesWin.hpp"
#include "kyoshin/cf/chain/CChainCombo.hpp"
#include "kyoshin/cf/BattleSwap.hpp" // PC version
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"
#include "kyoshin/menu/CMenuArtsSelect.hpp"
#include "kyoshin/cf/CArtsSet.hpp" // cf::CAttackParam (arts param +0x5e probe)
#include "monolib/math/Random.hpp"
#include "kyoshin/cf/CSuddenCommu.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/chain/CChainActorInline.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/TimeAttack.hpp" // PC version
#include "monado/profiles.hpp" // PC version
namespace cf {
    CChain::CChain(){
        mChainMenu.trackChainPlayer();
        mCamera.mBlockers.mIsActive = 0;
        mHead.mState = cf::CHAIN_STATE_IDLE;
        reset();
    }


}

// Whether a member is carrying out its art.
inline bool cf::CChain::isActing() {
    bool flag = true;
    int ok = 0;
    if (cf::CHAIN_STATE_ARTS_START <= mHead.mState &&
        mHead.mState <= cf::CHAIN_STATE_WAIT_VOICE) {
        ok = 1;
    }
    if (ok == 0) {
        ok = 0;
        if (cf::CHAIN_STATE_RETARGET_START <= mHead.mState &&
            mHead.mState <= cf::CHAIN_STATE_RETARGET_WAIT) {
            ok = 1;
        }
        if (ok == 0) {
            flag = false;
        }
    }
    return flag;
}
// Ends any chain at once: normal time, no members, no menu, no messages, no voice.
void cf::CChain::reset() {
    settleGauge(); // PC version
    if (mHead.mState != cf::CHAIN_STATE_IDLE) {
        mChainTime.setTime(1.0f, 0);
        gCfTPlayClockFlags &= (u8)~PLAY_CLOCK_PAUSED;
    }
    mHead.mState = cf::CHAIN_STATE_IDLE;
    mHead.mMemberIndex = 0;
    mHead.mLastMemberIndex = -1;
    mChainTime.reset();
    mChainActorList.ClearAll();
    mChainMember.Clear();
    mChainCombo.reset();
    resetEnhancedChain(); // PC version
    mChainMenu.trackChainPlayer();
    mCamera.clear();
    discardChainVoice();
    fights::onInterruptionEnd(fights::CHAIN); // PC version
}
// Per-frame update: drops dead actors, links the rest again and advances a running chain.
void cf::CChain::UpdatePerFrame() {
    if (cf::CfGameManager::isSceneStopped()) return;
    if ((gmPauseFlags & PAUSE_FLAG_BIT_19) != 0) return;
    this->mChainActorList.SweepDeadActors();
    mChainMember.SweepDead();
    this->mChainActorList.RebuildLinks();
    if (mHead.mState != cf::CHAIN_STATE_IDLE) {
        mChainMember.UpdateAll();
        if (this->mChainTimer1.mFrames > 0) this->mChainTimer1.mFrames--;
        if (this->mChainTimer2.mFrames > 0) this->mChainTimer2.mFrames--;
        this->mChainChance.tickCount();
        this->tick();
        isFirstTargetBeaten(); // PC version: as long as it is there
        if (isEnhancedChain() && isInTurn()) updateRollChance(); // PC version
        this->mChainTime.tick();
        // PC version: those who come into a battle meanwhile, or whom an enemy turns to
        if (mChainActorList.mIsMoveLocked && fights::isAnybodyLeftAlone()) {
            mChainActorList.setMoveLocks(1);
        }
        if (!isRunning()) {
            fights::onInterruptionEnd(fights::CHAIN); // PC version: before the last voices, as visions may begin again
        }
        mChainMenu.runRequests();
        updateChainVoice();
    }
    mCamera.updateBlockers();
}
// The current member starts its art: counts it for the combo.
void cf::CChain::onArtsStart(cf::CfObjectActor* obj) {
    if (!isActing()) return;

    s8 idx = mHead.mMemberIndex;
    cf::CChainActor* actor;
    if ((int)idx < (int)mChainMember.mCount) {
        actor = mChainMember.mActors[idx];
    } else {
        actor = nullptr;
    }
    cf::CfObjectActor* current;
    if (actor != nullptr) {
        current = actor->mObj;
    } else {
        current = nullptr;
    }
    if (obj != current) return;
    if (mHead.mHasHit != 0) return;
    if (isEnhancedChain()) { // PC version
        if (mTurn.isStarted) return;
        startTurnArt(obj);
    }
    if (!useHold(obj)) mTurn.isLinked = mChainCombo.update(obj); // PC version: the gems Blue Chain and Orange Chain
    if (mHead.mIsPcChain == 0) return;
    cf::CActorMove* holder = obj->getSelectedMove();
    cf::CAttackParam* arts = holder->mArts;
    mHead.mIsAttackArt = isHealingStatus(arts->mStType, 1) ? 0 : 1;
}

bool cf::CChain::isEnhancedChain() const {
    return isRunning() && mHead.mIsPcChain != 0 && monado::profiles::isEnhanced();
}

bool cf::CChain::isTurnOf(const CfObjectActor* actor) {
    return actor != nullptr && isEnhancedChain() && mTurn.isStarted && !mTurn.isPaid && actor == getCurrentObject() &&
           !CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT);
}

// The art of this turn begins.
void cf::CChain::startTurnArt(CfObjectActor* actor) {
    const CAttackParam* arts = actor->getSelectedMove()->mArts;
    const bool hasBlow = arts->mAtkType != CAttackParam::ARTS_ATK_TYPE_EFFECT &&
                         arts->mAtkType != CAttackParam::ARTS_ATK_TYPE_AURA;
    mTurn.isStarted = true;
    mTurn.isSupport = enhanced_chain::isSupportArt(arts->mChainType, hasBlow);
    enhanced_chain_list::clearGains(); // that of the last art
}

// The art of this turn is over and fills the party gauge.
void cf::CChain::payTurnArt() {
    if (!mTurn.isStarted || mTurn.isPaid) return;
    mTurn.isPaid = true;
    enhanced_chain::forEachGain(mTurn, [&](enhanced_chain::Source source, s32 points) { fillGauge(source, points); });
}

// The chance that the chain goes on after this turn, for the list, too; -1 while that is sure.
s32 cf::CChain::updateRollChance() {
    CfObjectActor* actor = getCurrentObject();
    CfObjectActor* next = getMemberObject(getNextIndex());
    s32 chance = -1;
    std::vector<enhanced_chain_list::Row> bonuses;
    if (mChainChance.hasUsedAllPrompts()) {
        chance = 0;
    } else if (mHead.mIsFirstRound == 0 && actor != nullptr && next != nullptr) {
        chance = enhanced_chain::getRollChance(mTurn, CChainChance::getBaseChance(actor, next), mChainChance.mIsPerfect != 0,
                                               mChainChance.mRollCount,
                                               [&](enhanced_chain::Source source, s32 points) { bonuses.push_back({source, points}); });
    }
    enhanced_chain_list::setChance(chance, std::move(bonuses));
    return chance;
}

// Whether the turn of a member runs, until the roll after it
bool cf::CChain::isInTurn() const {
    return (CHAIN_STATE_PC_TURN_START <= mHead.mState && mHead.mState <= CHAIN_STATE_TURN_END) ||
           (CHAIN_STATE_MONADO_START <= mHead.mState && mHead.mState <= CHAIN_STATE_RETARGET_WAIT);
}

// The roll after a turn. A bar of the party gauge saves the chain from one that fails, once. If the chain goes on, the
// button prompt opens.
bool cf::CChain::rollToGoOn() {
    const s32 chance = updateRollChance();
    if (mChainChance.hasUsedAllPrompts()) return false;
    if (!mChainChance.rollEnhanced(chance)) {
        if (!enhanced_chain::canSave(CBattleManager::getInstance()->mPartyGauge.gaugeValue, mIsSaved)) return false;
        mIsSaved = true;
        fillGauge(enhanced_chain::Source::Save, -enhanced_chain::kSavePrice);
    }
    mChainChance.openPrompt();
    return true;
}

void cf::CChain::noteCondition(const CfObjectActor* actor) {
    if (isTurnOf(actor)) mTurn.isCondition = true;
}

void cf::CChain::noteCritical(const CfObjectActor* attacker, bool isArt) {
    if (isArt && isTurnOf(attacker)) mTurn.isCritical = true;
}

// Whether an art of the current member has done something to an enemy.
bool cf::CChain::isTurnArt(const CfObjectActor* giver, const CfObjectActor* target, const CActorMove* move) {
    return isTurnOf(giver) && move != nullptr && (target->mKindFlags & CfObject::KIND_ENE) != 0 &&
           (move->mFlags[1].flags & (CActorMove::MOVE_ARTS | CActorMove::MOVE_TALENT_ARTS)) != 0;
}

void cf::CChain::noteCombo(const CfObjectActor* giver, const CfObjectActor* target, const CActorMove* move,
                           enhanced_chain::Combo combo) {
    if (isTurnArt(giver, target, move) && mTurn.combo == enhanced_chain::Combo::None) mTurn.combo = combo;
}

void cf::CChain::noteStatus(const CfObjectActor* giver, const CfObjectActor* target, const CActorMove* move, u32 status) {
    if (!isTurnArt(giver, target, move)) return;
    switch (status) {
    case BATTLE_STATUS_BREAK:
        noteCombo(giver, target, move, enhanced_chain::Combo::Break);
        break;
    case BATTLE_STATUS_DOWN:
        noteCombo(giver, target, move, enhanced_chain::Combo::Topple);
        break;
    case BATTLE_STATUS_FAINT:
        noteCombo(giver, target, move, enhanced_chain::Combo::Daze);
        break;
    case BATTLE_STATUS_INSTANT_DEATH: // these do something once and do not stay
    case BATTLE_STATUS_DRAIN_HP:
    case BATTLE_STATUS_DRAIN_HP_RATE:
    case BATTLE_STATUS_DRAIN_DAMAGE:
    case BATTLE_STATUS_DRAIN_TP:
        break;
    default:
        if (isDebuffStatus(status)) mTurn.isDebuff = true;
        break;
    }
}

void cf::CChain::addGaugeArt(const CfObjectActor* giver, s32 points) {
    if (mHasUsedGaugeArt || points <= 0 || !isTurnOf(giver)) return;
    mHasUsedGaugeArt = true;
    fillGauge(enhanced_chain::Source::GaugeArt, std::min(points, enhanced_chain::kGaugeArtMax));
}

void cf::CChain::addEnemyBeaten() { fillGauge(enhanced_chain::Source::EnemyBeaten, enhanced_chain::kBeatenGauge); }

// Not with addClamped, which would show it a second time (noteGauge).
void cf::CChain::fillGauge(enhanced_chain::Source source, s32 points) {
    enhanced_chain_list::addGain(source, points);
    CPartyGauge& gauge = CBattleManager::getInstance()->mPartyGauge;
    gauge.setClamped(gauge.gaugeValue + points);
}

// Not what a player earns who fights far away from the chain.
void cf::CChain::noteGauge(s32 points, const CfObject* earner) {
    if (points > 0 && (earner != nullptr ? isEnhancedChainFor(earner) : isEnhancedChain())) enhanced_chain_list::addGain(enhanced_chain::Source::Other, points);
}

// Whether the enemy that the chain began with has fallen, by now or earlier: the chain may go on with another one.
bool cf::CChain::isFirstTargetBeaten() {
    if (mFirstTargetId != 0 && !mIsFirstTargetBeaten) {
        CfObjectActor* target = getObjectActor(findObjectById(mFirstTargetId));
        mIsFirstTargetBeaten = target != nullptr && target->isDead();
    }
    return mIsFirstTargetBeaten;
}

// What is left of the party gauge after the chain
void cf::CChain::settleGauge() {
    if (mFirstTargetId == 0) return;
    CPartyGauge& gauge = CBattleManager::getInstance()->mPartyGauge;
    gauge.setClamped(enhanced_chain::gaugeAfterChain(gauge.gaugeValue, isFirstTargetBeaten()));
    mFirstTargetId = 0;
}

// Whether a gem of this character keeps the multiplier, though the color of the art would end it. Uses it up.
bool cf::CChain::useHold(CfObjectActor* actor) {
    const int color = actor->getSelectedMove()->mArts->mChainType;
    if (!mTurn.isSupport || !mChainCombo.isEndedBy(color) || actor->mDataIndex >= std::size(mUsedHolds)) return false;
    const battle_hooks::ChainHoldContext holds = battle_effects::getChainHolds(actor);
    const bool isBlue = color == enhanced_chain::kBlue;
    u8& used = mUsedHolds[actor->mDataIndex][isBlue ? 0 : 1];
    if (used >= (isBlue ? holds.blueArts : holds.orangeArts)) return false;
    used++;
    return true;
}

void cf::CChain::resetEnhancedChain() {
    mTurn = {};
    mChainChance.mForcedRoll = -1;
    std::memset(mUsedHolds, 0, sizeof(mUsedHolds));
    mHasUsedGaugeArt = mIsSaved = mIsFirstTargetBeaten = false;
    mFirstTargetId = 0;
    enhanced_chain_list::clear();
}

// Whether the current art has no hit left. name-guess
static inline bool isLastHit(cf::CfObjectActor* obj) {
    if (obj->getSelectedMove()->mArts != nullptr) {
        int hitCount = obj->getSelectedMove()->mArts->mDmgTime;
        if (obj->getMoveIndex() < hitCount - 1) return false;
    }
    return true;
}

// Applies a chain hit of the current member: damage bonus, combo payout, last-hit flag.
void cf::CChain::onHit(cf::CfObjectActor* attacker) {
    if (!isActing()) return;
    cf::CChainActor* actor = mChainMember.getActor(mHead.mMemberIndex);
    if (attacker != (actor != nullptr ? actor->mObj : nullptr)) return;

    if (mHead.mIsPcChain != 0) {
        cf::CActorMove* move = attacker->getMove();
        if (mHead.mIsAttackArt != 0) {
            addDamageRate(move, attacker, cf::SKILL_CHAIN_DAMAGE_UP);
            if (mChainMember.hasChara(cf::CHARA_SHULK)) {
                addDamageRate(move, attacker, cf::SKILL_CHAIN_DAMAGE_UP_WITH_SHULK);
            }
        } else {
            addDamageRate(move, attacker, cf::SKILL_CHAIN_HEAL_UP);
        }
    }

    if (mHead.mHasHit == 0) {
        mChainCombo.payout(attacker);
    }
    mHead.mHasHit = 1;
    mHead.mIsLastHit = isLastHit(attacker);
}
// Adds damage done to an enemy to the total of the party's chain, up to 9999999.
void cf::CChain::addDamage(cf::CfObjectActor* target, float damage) {
    if (mHead.mIsPcChain != 0 && (target->mKindFlags & cf::CfObject::KIND_ENE) != 0 &&
        !fights::isLeftAlone(target)) { // PC version
        if ((int)damage > 0) {
            if (!isActing()) return;
            cf::CChainChance* chance = &mChainChance;
            int sum = chance->mTotalDamage.mValue + (int)damage;
            chance->mTotalDamage.mValue = sum;
            if (sum > 9999999) chance->mTotalDamage.mValue = 9999999;
        }
    }
}
// name-guess
void cf::CChain::discardVoice() { discardChainVoice(); }


// An event runs, there is no member or no target, or a member is gone. name-guess
inline bool cf::CChain::isChainBroken() {
    if ((gmGameFlags & GAME_FLAG_EVENT) != 0) return true;
    if (fights::isPickerGone()) return true; // PC version
    if (getCurrentActor() == nullptr) return true;
    if (getCurrentActor()->getTargetId() == 0) return true;
    return mChainMember.mIsMemberRemoved;
}

// Unlinks the members and puts time, move locks, menu and messages back. name-guess
inline void cf::CChain::endChain() {
    settleGauge(); // PC version
    mChainMember.linkEffects(0, -1);
    mChainTime.setTime(1.0f, 0);
    gCfTPlayClockFlags &= (u8)~PLAY_CLOCK_PAUSED;
    mChainMember.setChainModes(0);
    mChainActorList.setMoveLocks(0);
    cf::CfGameManager::reorderPlayers();
    cf::battle_swap::reapplyAfterReorder(); // PC version
    mCamera.restoreFollowCamera();
    if (mHead.mIsPcChain != 0) {
        mChainChance.mTotalDamage.showTotal();
    }
    mChainCombo.reset();
    mChainMenu.updateChainPlayer();
}

void cf::CChain::tick() {
    if (isChainBroken()) {
        if (mHead.mState < cf::CHAIN_STATE_TURN_START && mHead.mIsPcChain != 0) {
            fillChainStock();
            mFirstTargetId = 0; // PC version: the gauge stays full
        }
        if (isEnhancedChain()) payTurnArt(); // PC version: also the art that has beaten the last enemy
        endChain();
        mHead.mState = cf::CHAIN_STATE_TEARDOWN;
    }
    switch (mHead.mState) {
    case cf::CHAIN_STATE_IDLE:
        break;
    case cf::CHAIN_STATE_START: {
        // Every member follows the first actor's target.
        cf::CChainActor* actor = getCurrentActor();
        cf::CfObjectActor* target = getObjectActor(findObjectById(getCurrentActor()->getTargetId()));
        if (target != nullptr) {
            mChainActorList.FindOrCreateActor(target);
        }
        mChainMember.setTargetIds(getCurrentActor()->getTargetId());
        if (isEnhancedChain()) mFirstTargetId = getCurrentActor()->getTargetId(); // PC version
        gCfTPlayClockFlags |= PLAY_CLOCK_PAUSED;
        if (!fights::isLeftAlone(CfGameManager::getPlayer(0))) { // PC version
            mChainMenu.requestGaugeEffect();
        }
        getCurrentActor()->mObj->startAct(cf::ACTION_COMMAND, 0, cf::COMMAND_BRANCH_CHAIN_START, 1);
        cf::CBattleManager::getInstance()->applyTensionEvent(getCurrentActor()->mObj, nullptr, cf::CBattleManager::TENSION_EVENT_BATTLE_START_BEST, 0);
        mChainChance.reset();
        resetChainVoice();
        actor->speak(CHAIN_VOICE_START, nullptr);
        cf::CfSoundMan::playSound(cf::CfSoundMan::RECORD_COMMON, 0x69, 0, 0, 0.6f);
        mHead.mIsFirstRound = 1;
        mHead.mIsBackward = 0;
        mHead.mState++;
        break;
    }
    case cf::CHAIN_STATE_WAIT_READY: {
        // Wait for the menu, the voice and every member before the first link.
        cf::CChainActor* actor = getCurrentActor();
        if (!mChainMenu.isGaugeEffectOver()) break;
        if (actor->isSpeaking() != 0) break;
        if (mChainMember.hasActorStatus(cf::ACTOR_STATE_BATTLE, 1) == 0) break;
        if (mChainMember.hasActorStatus(cf::ACTOR_STATE_COMMAND, 0) != 0) break;
        if (mChainActorList.isAnyActing()) break;
        mChainMember.clearStatus(cf::BATTLE_STATUS_TARGET_LOCK);
        mHead.mState = cf::CHAIN_STATE_TURN_START;
        break;
    }
    case cf::CHAIN_STATE_TURN_START:
        mTurn = {}; // PC version
        if (mHead.mIsPcChain != 0) {
            mHead.mState = cf::CHAIN_STATE_PC_TURN_START;
        } else {
            mHead.mState = cf::CHAIN_STATE_ENE_TURN_START;
        }
        break;
    case cf::CHAIN_STATE_PC_TURN_START:
        startPcTurn();
        break;
    case cf::CHAIN_STATE_PC_SELECT:
        selectArts();
        break;
    case cf::CHAIN_STATE_ENE_TURN_START: {
        // Let the enemy choose an art.
        cf::CChainActor* actor = getCurrentActor();
        mHead.mHasHit = 0;
        mHead.mIsLastHit = 0;
        mHead.mIsWaiting = 1;
        setTargetIds(actor);
        cf::CAIActionSlot slot;
        slot.entry.mType = cf::CAIActionEntry::AI_ACTION_RANDOM_READY_ATTACK_ARTS;
        slot.mArtsSlot = -1;
        slot.mDelay = 0.0f;
        slot.entry.flags = 0;
        slot.entry.mTarget = cf::CAIActionEntry::AI_ACTION_TARGET_DEFAULT;
        actor->mObj->pushActionBack(&slot);
        mChainTime.setTime(1.25f, 0);
        mChainTimer1.mFrames = 60;
        mHead.mState++;
        break;
    }
    case cf::CHAIN_STATE_ENE_WAIT_ARTS: {
        cf::CChainActor* actor = getCurrentActor();
        if (!actor->mObj->hasActorStatus(cf::ACTOR_STATE_ARTS)) {
            if (mHead.mIsWaiting != 0) {
                mCamera.startWaitCamera(actor->mObj);
                mHead.mIsWaiting = 0;
            }
            if (mChainTimer1.mFrames > 0) break;
            actor->mObj->ring.queue.clear();
            mHead.mState = cf::CHAIN_STATE_TURN_END;
        } else {
            mCamera.startActionCamera(actor->mObj);
            mChainTimer1.mFrames = 5;
            mHead.mState++;
        }
        break;
    }
    case cf::CHAIN_STATE_ENE_WAIT:
        if (mChainTimer1.mFrames > 0) break;
        mChainTime.setTime(0.3f, 1);
        mChainTimer1.mFrames = 10;
        mHead.mState++;
        break;
    case cf::CHAIN_STATE_ENE_SLOW:
        if (mChainTimer1.mFrames > 0) break;
        mChainTime.setTime(1.0f, 0);
        mHead.mState = cf::CHAIN_STATE_ARTS_START;
        break;
    case cf::CHAIN_STATE_ARTS_START:
        if (mHead.mIsPcChain) time_attack::noteChainArt(); // PC version
        mChainTimer1.mFrames = 30;
        mChainTimer2.mFrames = 150;
        mHead.mState++;
        break;
    case cf::CHAIN_STATE_ARTS_RUN:
        waitArtsEnd();
        break;
    case cf::CHAIN_STATE_WAIT_VOICE:
        if (mChainTimer1.mFrames > 0) break;
        if (getCurrentActor()->isSpeaking() != 0) break;
        mHead.mState = cf::CHAIN_STATE_TURN_END;
        break;
    case cf::CHAIN_STATE_TURN_END:
        // Decide whether the chain goes on after the current member.
        if (mHead.mLastMemberIndex != -1) {
            mChainMember.linkEffects(0, mHead.mLastMemberIndex);
        }
        mHead.mLastMemberIndex = mHead.mMemberIndex;
        if (isEnhancedChain()) payTurnArt(); // PC version
        if (mHead.mIsFirstRound != 0) {
            mHead.mState = cf::CHAIN_STATE_CALL_NEXT;
            break;
        }
        if (mChainMember.getActor(getNextIndex())->checkArtsUsable(0) == 0) {
            mHead.mState = cf::CHAIN_STATE_SHOW_TOTAL;
            break;
        }
        if (mHead.mIsTimedOut == 0 && mHead.mIsPcChain != 0) {
            mHead.mState = cf::CHAIN_STATE_CHANCE_ROLL;
            break;
        }
        mHead.mState = cf::CHAIN_STATE_SHOW_TOTAL;
        break;
    case cf::CHAIN_STATE_CALL_NEXT: {
        cf::CChainActor* actor = getCurrentActor();
        cf::CChainActor* next = mChainMember.getActor(getNextIndex());
        mChainTime.setTime(0.3f, 0);
        mChainMember.linkEffects(1, mHead.mMemberIndex);
        if (mHead.mIsFirstRound != 0) {
            actor->speak(CHAIN_VOICE_CALL_NEXT, next);
        } else {
            actor->speak(CHAIN_VOICE_CALL_ON, nullptr);
        }
        mHead.mState++;
        break;
    }
    case cf::CHAIN_STATE_WAIT_CALL:
        if (getCurrentActor()->isSpeaking() != 0) break;
        mHead.mMemberIndex = getNextIndex();
        if ((int)mChainMember.mCount - 1 <= mHead.mMemberIndex) {
            mHead.mIsFirstRound = 0;
        }
        mHead.mState = cf::CHAIN_STATE_TURN_START;
        break;
    case cf::CHAIN_STATE_CHANCE_ROLL: {
        if (isEnhancedChain()) { // PC version
            if (rollToGoOn()) {
                mChainTime.setTime(0.3f, 0);
                mHead.mState++;
            } else {
                mHead.mState = cf::CHAIN_STATE_SHOW_TOTAL;
            }
            break;
        }
        s8 next = getNextIndex();
        cf::CfObjectActor* obj = getCurrentActor()->mObj;
        if (mChainChance.rollActivation(obj, mChainMember.getActor(next)->mObj) != 0) {
            mChainTime.setTime(0.3f, 0);
            mHead.mState++;
        } else {
            mHead.mState = cf::CHAIN_STATE_SHOW_TOTAL;
        }
        break;
    }
    case cf::CHAIN_STATE_CHANCE_BUTTON: {
        u8 success;
        if (mChainChance.readButton(&success) != 0) {
            if (success != 0) {
                mHead.mState = cf::CHAIN_STATE_CALL_NEXT;
            } else {
                mHead.mState = cf::CHAIN_STATE_SHOW_TOTAL;
            }
        }
        break;
    }
    case cf::CHAIN_STATE_MONADO_START:
        mChainTimer1.mFrames = 30;
        mHead.mIsTalentTurn = true;
        mHead.mState++;
        break;
    case cf::CHAIN_STATE_MONADO_WAIT:
        if (mChainTimer1.mFrames > 0) break;
        if (getCurrentActor()->mObj->hasActorStatus(cf::ACTOR_STATE_BATTLE)) {
            mHead.mState = cf::CHAIN_STATE_PC_SELECT;
        }
        break;
    case cf::CHAIN_STATE_RETARGET_START: {
        s8 index = mHead.mMemberIndex;
        mChainTimer1.mFrames = 30;
        mHead.mTargetId = getMemberObject(index)->getTargetId();
        mHead.mState++;
        break;
    }
    case cf::CHAIN_STATE_RETARGET_WAIT:
        if (mHead.mTargetId == getCurrentObject()->getTargetId()) {
            if (mChainTimer1.mFrames > 0 || !getCurrentActor()->mObj->hasActorStatus(cf::ACTOR_STATE_BATTLE)) break;
        } else {
            getCurrentObject()->rebootAction();
        }
        mHead.mState = cf::CHAIN_STATE_TURN_END;
        break;
    case cf::CHAIN_STATE_SHOW_TOTAL:
        if (mHead.mIsPcChain != 0) {
            mChainChance.mTotalDamage.showTotal();
        }
        mChainTime.setTime(1.0f, 0);
        mHead.mState++;
        break;
    case cf::CHAIN_STATE_WAIT_END:
        if (mChainMember.hasActorStatus(cf::ACTOR_STATE_BATTLE, 1) == 0) break;
        if (mHead.mIsPcChain != 0) {
            for (s8 i = 0; i < mChainMember.getCount(); i++) {
                getMemberObject(i)->startAct(cf::ACTION_COMMAND, 0, cf::COMMAND_BRANCH_CHAIN_END, 1);
            }
            bool backward = ml::math::mtRand(2) != 0;
            s8 index = mHead.mMemberIndex;
            mHead.mIsBackward = backward;
            mChainMember.getActor(index)->speak(CHAIN_VOICE_END, nullptr);
            mHead.mMemberIndex = getNextIndex();
            mHead.mState++;
        } else {
            endChain();
            mHead.mState = cf::CHAIN_STATE_TEARDOWN;
        }
        break;
    case cf::CHAIN_STATE_END_VOICES:
        if (mHead.mMemberIndex != mHead.mLastMemberIndex) {
            if (getCurrentActor()->isSpeaking() == 0) {
                getCurrentActor()->speak(CHAIN_VOICE_END_OTHERS, nullptr);
                mHead.mMemberIndex = getNextIndex();
            }
        }
        if (mChainMember.hasActorStatus(cf::ACTOR_STATE_BATTLE, 1) == 0) break;
        endChain();
        mHead.mState++;
        break;
    case cf::CHAIN_STATE_END_VOICES_LAST:
        if (mHead.mMemberIndex != mHead.mLastMemberIndex) {
            if (getCurrentActor()->isSpeaking() == 0) {
                getCurrentActor()->speak(CHAIN_VOICE_END_OTHERS, nullptr);
                mHead.mMemberIndex = getNextIndex();
            }
        }
        if (getCurrentActor()->isSpeaking() != 0) break;
        mHead.mState = cf::CHAIN_STATE_TEARDOWN;
        return;
    case cf::CHAIN_STATE_TEARDOWN:
        mHead.mMemberIndex = 0;
        mHead.mLastMemberIndex = -1;
        mChainActorList.MergeList(&mChainMember);
        discardChainVoice();
        mHead.mState = cf::CHAIN_STATE_IDLE;
        break;
    }
}
// Turn of a party member: clears the state of the last turn, gives every member its target, makes it
// the leader and, from the second turn on, shows its menu and reports the link.
void cf::CChain::startPcTurn() {
    cf::CChainActor* actor = getCurrentActor();
    mHead.mHasHit = 0;
    mHead.mIsLastHit = 0;
    mHead.mIsWaiting = 1;
    mHead.mIsTimedOut = 0;
    mHead.mIsTalentTurn = false;
    mHead.mHeading = actor->mObj->getRotY();
    mChainTimer1.mFrames = 150;
    mChainMember.setTargetIds(actor->getTargetId());
    actor->mObj->clearStatusId(cf::BATTLE_STATUS_GUARD_STANCE);
    // PC version: when another player has begun it, the palette already changes for the first turn
    const int slot = fights::getTurnSlot();
    const bool isNewUser = cf::CfGameManager::getPlayer(slot) != static_cast<cf::CfObjectMove*>(actor->mObj);
    cf::CfGameManager::swapLeader(static_cast<cf::CfObjectMove*>(actor->mObj), slot);
    if (mHead.mLastMemberIndex != -1 || isNewUser) {
        mChainMenu.reinitChainPlayer();
    }
    if (mHead.mLastMemberIndex != -1) {
        actor->speak(CHAIN_VOICE_TURN, nullptr);
        emitChainCountEvents(actor->mObj);
    }
    mHead.mState++;
}

void cf::CChainActor::setTargetId(int key) {
    mObj->setTargetId(key);
}

// Object id of the battle object's target.
int cf::CChainActor::getTargetId() {
    return mObj->getTargetId();
}

// Waits for the current member to settle, then moves on to its command selection.
void cf::CChain::selectArts() {
    cf::CChainActor* actor = mChainMember.getActor(mHead.mMemberIndex);
    if (mHead.mIsWaiting != 0) {
        // Wait until the member stops turning, or the timer runs out.
        f32 heading = mHead.mHeading;
        mHead.mHeading = actor->mObj->getRotY();
        if ((actor->isIdle() != 0 && mHead.mHeading == heading) || mChainTimer1.mFrames <= 0) {
            mCamera.startSelectCamera(actor->mObj);
            mChainMenu.requestGlow();
            mChainTimer2.mFrames = 45;
            mHead.mIsWaiting = 0;
        } else {
            mCamera.startWaitCamera(actor->mObj);
        }
    } else if (actor->checkArtsUsable(1) == 0 && mChainTimer2.mFrames <= 0) {
        mHead.mState = cf::CHAIN_STATE_TURN_END;
        mHead.mIsTimedOut = 1;
        return;
    }

    if (actor->isIdle() != 0 || mChainTimer1.mFrames <= 0) {
        mChainTime.setTime(0.0f, 1);
    } else {
        mChainTime.setTime(1.0f, 0);
    }

    u8 useTalent;
    if (!mChainMenu.isArtSelected(&useTalent)) return;
    mChainTime.setTime(1.0f, 0);
    if (useTalent != 0) {
        // Shulk with one of the two flags of his monado menu.
        int isMonadoReady;  // name-guess
        if (actor->getCharaId() != cf::CHARA_SHULK) {
            isMonadoReady = 0;
        } else if ((actor->mObj->mActorFlags & cf::CActorParam::ACTOR_FLAG_PIERCE_ARMOUR) == 0 &&
            (actor->mObj->mActorFlags & cf::CActorParam::ACTOR_FLAG_PIERCE_ALL_ARMOUR) == 0) {
            isMonadoReady = 0;
        } else {
            isMonadoReady = 1;
        }
        if (isMonadoReady != 0) {
            mCamera.startSelectCamera(actor->mObj);
            mHead.mState = cf::CHAIN_STATE_MONADO_START;
            return;
        }
    }
    if (useTalent != 0) {
        bool isDunban = actor->getCharaId() == cf::CHARA_DUNBAN;
        if (isDunban) {
            mCamera.startActionCamera(actor->mObj);
            mHead.mState = cf::CHAIN_STATE_RETARGET_START;
            return;
        }
    }
    mCamera.startActionCamera(actor->mObj);
    mHead.mState = cf::CHAIN_STATE_ARTS_START;
}
// Waits for the art to end: the action queue has to run empty and the last hit has to land, or the timers run out.
void cf::CChain::waitArtsEnd() {
    cf::CfObjectActor* obj = getCurrentObject();
    if (obj->ring.queue.size() != 0 && (int)obj->ring.queue[0].entry.mType != cf::CAIActionEntry::AI_ACTION_TYPE_1) {
        if (mChainTimer2.mFrames > 0) return;
    } else if (obj->hasActorStatus(cf::ACTOR_STATE_ARTS) || obj->hasActorStatus(cf::ACTOR_STATE_TALENT_ARTS)) {
        if (mChainTimer1.mFrames > 0) return;
        if (mHead.mIsLastHit == 0) return;
    } else {
        if (mChainTimer1.mFrames > 0) return;
    }
    mChainTimer1.mFrames = 2;
    mHead.mState++;
}
// Starts a chain of `starter`, the leader when 0. Returns whether it could.
int cf::CChain::tryActivate(cf::CfObjectActor* starter) {
    // PC version
    if (cf::CBattleManager::getInstance()->mVision.isPlaying() ||
        (fights::isAnybodyLeftAlone() && cf::CBattleManager::isVisionState(&cf::CVision::carryOut))) {
        return 0;
    }
    if (starter != nullptr && (starter->cf::CfObject::mKindFlags & cf::CfObject::KIND_ENE) != 0) {
        if (cf::CBattleManager::getInstance()->getActiveVision() != nullptr) return 0;
    }
    if (starter == nullptr) {
        starter = static_cast<cf::CfObjectActor*>(cf::CfGameManager::getPlayer(0));
    }
    if (starter == nullptr) return 0;
    if (CheckActivateReady(starter) == 0) return 0;
    fights::onInterruptionStart(fights::CHAIN, starter); // PC version
    mChainActorList.CollectChainable(&mChainMember, starter);
    if (fights::areSeparate() && (starter->cf::CfObject::mKindFlags & cf::CfObject::KIND_PC) != 0) {
        mChainMember.startWith(mChainMember.findActor(starter)); // PC version: the leader is the first one anyway
    }
    mChainMember.setTargetIds(starter->getTargetId());
    mChainMember.setChainModes(1);
    mChainActorList.setMoveLocks(1);
    mChainTime.start((starter->cf::CfObject::mKindFlags & cf::CfObject::KIND_PC) != 0);
    mChainMember.linkEffects(0, -1);
    cf::CChainActor* actor = mChainMember.findActor(starter);
    actor->makeEffect();
    mHead.mLastMemberIndex = -1;
    mHead.mMemberIndex = 0;
    mHead.mIsPcChain = (starter->cf::CfObject::mKindFlags & cf::CfObject::KIND_PC) != 0;
    mChainChance.mTotalDamage.mValue = 0;
    mChainCombo.reset();
    resetEnhancedChain(); // PC version
    mChainMenu.trackChainPlayer();
    mCamera.clear();
    emitChainThresholdEvents(starter);
    if (mHead.mIsPcChain) time_attack::noteChainAttack(); // PC version
    mHead.mState = cf::CHAIN_STATE_START;
    return 1;
}
// Whether `starter`, the leader when 0, may start a chain: no vision, no sudden commu and no chain is running.
int cf::CChain::CheckActivateReady(cf::CfObjectActor* starter) {
    if (starter == nullptr) {
        starter = static_cast<cf::CfObjectActor*>(cf::CfGameManager::getPlayer(0));
    }
    if (starter == nullptr) return 0;
    if (cf::CBattleManager::getInstance()->mVisionTell.mState != cf::CVisionTell::STATE_IDLE) return 0;
    if (cf::CBattleManager::getInstance()->mSuddenCommu.isActive()) return 0;
    if (mHead.mState != cf::CHAIN_STATE_IDLE) return 0;
    return mChainActorList.CheckActivatable(starter);
}

void cf::CChain::addActor(cf::CfObjectActor* actor) {
    mChainActorList.FindOrCreateActor(actor);
}

// Object `obj` is going away: takes it out of the effects and the lists.
void cf::CChain::removeObject(cf::CfObjectActor* obj) {
    reslist<cf::CChainActor*>& actors = mChainActorList.mChainActorList;
    for (reslist<cf::CChainActor*>::iterator it = actors.begin(); it != actors.end(); ++it) {
        (*it)->releaseEffect(obj);
    }
    mChainMember.releaseEffects(obj);
    // The inner test decides nothing, but retail has it.
    if (mChainActorList.RemoveActor(obj) == 0) {
        if (mChainMember.removeObject(obj) == 0) {
            return;
        }
    }
}

int cf::CChainActor::getCharaId() {
    return mObj->mDataIndex;
}

// Whether the actor is the leader and uses its talent art in this turn. name-guess
inline bool cf::CChain::isLeaderTalentTurn(cf::CfObjectActor* obj) {
    if (!isRunning()) return false;
    if (obj != cf::CfGameManager::getPlayer(fights::getPaletteSlot(obj))) return false; // PC version
    return mHead.mIsTalentTurn;
}

// Whether the actor may act in the running chain.
bool cf::CChain::canAct(cf::CfObjectActor* obj) {
    if (!isRunning()) return false;
    cf::CChainActor* actor = mChainMember.findActor(obj);
    if (actor == nullptr) return false;
    bool ret = mHead.mState >= (u32)cf::CHAIN_STATE_ARTS_START;
    if (ret != 0) {
        ret = mHead.mState <= (u32)cf::CHAIN_STATE_WAIT_VOICE;
    }
    if (ret == 0) {
        ret = isLeaderTalentTurn(obj);
    }
    if (ret == 0) {
        ret = actor->isReadyToAct();
    }
    return ret;
}

// Whether the player cannot choose arts now: the chain waits for them only in one state. Sharla's talent art stays
// blocked there too.
bool cf::CChain::isArtsBlocked(cf::CfObjectActor* actor, int isTalent) {
    if (isRunningFor(actor)) {
        if (mHead.mState != cf::CHAIN_STATE_PC_SELECT) return true;
        if (actor->mDataIndex == cf::CHARA_SHARLA && isTalent != 0) return true;
    }
    return false;
}

// Whether the actor cannot die now: a member of the running chain keeps 1 HP, except after a hard landing or when the
// art of isKillingArtsRunning hits.
int cf::CChain::isKeptAlive(CfObjectActor* obj) {
    u32 v = mHead.mState;
    int ok = 0;
    if (cf::CHAIN_STATE_START <= v && v <= cf::CHAIN_STATE_END_VOICES) ok = 1;
    if (ok == 0) {
        ok = 0;
    } else {
        ok = mChainMember.findActor(obj) != nullptr;
    }
    int result = 0;
    int memberOk = 0;
    if (ok != 0) {
        if (isKillingArtsRunning() == 0) memberOk = 1;
    }
    if (memberOk != 0) {
        cf::CActParamAnimGame* anim = obj->mTarget[0];
        int flag = (anim != nullptr && anim->isLandingDamage());
        if (flag == 0) result = 1;
    }
    return result;
}
// Whether the actor is a member of the running chain.
bool cf::CChain::isMember(cf::CfObjectActor* obj) {
    u32 v = mHead.mState;
    int valid = 0;
    if (cf::CHAIN_STATE_START <= v && v <= cf::CHAIN_STATE_END_VOICES) valid = 1;
    if (valid == 0) return false;
    return mChainMember.findActor(obj) != nullptr;
}

// Whether enemy 0x9C5 is using its art 4, which kills members of a chain too.
int cf::CChain::isKillingArtsRunning() {
    reslist<cf::CfObject*>* list = getEneObjList();
    reslist<cf::CfObject*>::iterator end = list->end();
    for (reslist<cf::CfObject*>::iterator it = list->begin(); it != end; ++it) {
        cf::CfObjectActor* obj = static_cast<cf::CfObjectActor*>(*it);
        if (obj->mDataIndex == 0x9C5) {
            u32 state = *obj->mObjectState->getObjState();
            if (!testActorStatus(obj, &state, cf::ACTOR_STATE_ARTS)) return 0;
            cf::CActorMove* holder = obj->getSelectedMove();
            if (holder->mArts == nullptr) return 0;
            return (holder->mArts->mIdx == 4)
                       ? 1
                       : 0;
        }
    }
    return 0;
}
