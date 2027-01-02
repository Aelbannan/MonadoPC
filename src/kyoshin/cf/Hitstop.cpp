#include "kyoshin/cf/Hitstop.hpp"

#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/PlayerTwo.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "monado/profiles.hpp"

#include <array>

namespace cf::hitstop {

// Keep HitstopRules.hpp mirrors synchronized with real game enums.
static_assert(arts_cond::kFront == CAttackParam::ARTS_COND_FRONT);
static_assert(arts_cond::kSide == CAttackParam::ARTS_COND_SIDE);
static_assert(arts_cond::kBack == CAttackParam::ARTS_COND_BACK);
static_assert(arts_cond::kSideArmoured == CAttackParam::ARTS_COND_SIDE_ARMOURED);

namespace {

constexpr u32 kEventFreezeMask = GAME_FLAG_VISION_EVENT | GAME_FLAG_EVENT_STARTED |
                                 GAME_FLAG_REALTIME_EVENT | GAME_FLAG_EVENT_SEQUENCE |
                                 GAME_FLAG_EVENT_SCRIPT | GAME_FLAG_PC_CTRL_OFF;

struct ActorHitstopSlot {
    u32 objectId = 0;
    f32 remainingFrames = 0.0f;
};

constexpr size_t kMaxHitstoppedActors = 24;
std::array<ActorHitstopSlot, kMaxHitstoppedActors> sSlots{};

u32 sTotalTriggers = 0;
f32 sLastAttackerSeconds = 0.0f;
f32 sLastTargetSeconds = 0.0f;

bool isInVisionOrEvent() {
    CfGameManager* gm = CfGameManager::getInstance();
    return gm != nullptr && gm->testGameFlags(kEventFreezeMask);
}

bool isInChainFor(const CfObjectActor* actor) {
    if (actor == nullptr) {
        return false;
    }
    CBattleManager* bm = CBattleManager::getInstance();
    return bm != nullptr && bm->mChain.isRunningFor(const_cast<CfObjectActor*>(actor));
}

ActorHitstopSlot* findSlot(u32 objectId) {
    if (objectId == 0) {
        return nullptr;
    }
    for (auto& slot : sSlots) {
        if (slot.objectId == objectId) {
            return &slot;
        }
    }
    return nullptr;
}

ActorHitstopSlot* findOrAllocSlot(u32 objectId) {
    if (objectId == 0) {
        return nullptr;
    }
    if (ActorHitstopSlot* existing = findSlot(objectId)) {
        return existing;
    }
    for (auto& slot : sSlots) {
        if (slot.objectId == 0 || slot.remainingFrames <= 0.0f) {
            slot = ActorHitstopSlot{};
            slot.objectId = objectId;
            return &slot;
        }
    }
    // Evict the slot with the smallest remaining duration if all slots are full.
    ActorHitstopSlot* best = &sSlots[0];
    for (auto& slot : sSlots) {
        if (slot.remainingFrames < best->remainingFrames) {
            best = &slot;
        }
    }
    *best = ActorHitstopSlot{};
    best->objectId = objectId;
    return best;
}

void freezeActorModelsImmediately(CfObjectActor* actor) {
    if (actor == nullptr) {
        return;
    }
    for (int i = 0; i < 3; ++i) {
        ::CActParamAnim* anim = static_cast<::CActParamAnim*>(actor->mTarget[i]);
        if (anim != nullptr && anim->mModel != nullptr) {
            anim->mModel->setAnimSpeed(0.0f);
        }
    }
}

void applyHitstopToActor(CfObjectActor* actor, f32 durationFrames) {
    if (actor == nullptr || durationFrames <= 0.0f) {
        return;
    }
    ActorHitstopSlot* slot = findOrAllocSlot(actor->mObjectId);
    if (slot == nullptr) {
        return;
    }
    slot->remainingFrames = mergeDuration(slot->remainingFrames, durationFrames);
    freezeActorModelsImmediately(actor);
}

bool isRangedAutoCharacter(u16 charaId) {
    return charaId == cf::CHARA_SHARLA || charaId == cf::CHARA_MELIA;
}

} // namespace

void update(f32 frameDelta) {
    CfGameManager* gm = CfGameManager::getInstance();
    const bool nonVisionEvent = gm != nullptr && gm->testGameFlags(kEventFreezeMask & ~GAME_FLAG_VISION_EVENT);
    const bool globalVisionFreeze =
        gm != nullptr && gm->testGameFlags(GAME_FLAG_VISION_EVENT) && !cf::fights::areSeparate();
    if (!monado::profiles::isEnhanced() || nonVisionEvent || globalVisionFreeze) {
        for (auto& slot : sSlots) {
            slot = ActorHitstopSlot{};
        }
        return;
    }
    if (frameDelta <= 0.0f) {
        return;
    }
    for (auto& slot : sSlots) {
        if (slot.objectId == 0) {
            continue;
        }
        slot.remainingFrames = advanceRemainingFrames(slot.remainingFrames, frameDelta);
        if (slot.remainingFrames <= 0.0f) {
            slot = ActorHitstopSlot{};
        }
    }
}

void onHit(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move, bool inflictedReaction) {
    if (attacker == nullptr || target == nullptr || move == nullptr || move->mArts == nullptr) {
        return;
    }
    if (!monado::profiles::isEnhanced()) {
        return;
    }
    if (attacker == target || attacker->isDead()) {
        return;
    }
    if ((attacker->mKindFlags & CfObject::KIND_PC) == 0 || !cf::player_two::isSteeredByPerson(attacker)) {
        return;
    }

    const bool inVisionOrEvent = isInVisionOrEvent();
    const bool inChain = isInChainFor(attacker);

    const CAttackParam* arts = move->mArts;
    const u32 resultFlags = move->mFlags[0].flags;
    const u32 moveFlags = move->mFlags[1].flags;

    constexpr u32 kNegatedHitMask = CActorMove::RESULT_GUARDED | CActorMove::RESULT_EVADED |
                                    CActorMove::RESULT_BLOCKED | CActorMove::RESULT_REFLECTED |
                                    CActorMove::RESULT_ARMOUR | CActorMove::RESULT_ABSORBED |
                                    CActorMove::RESULT_IMMUNE | CActorMove::RESULT_ARTS_GUARDED;
    const bool isCleanHit = (resultFlags & CActorMove::RESULT_HIT) != 0 &&
                            (resultFlags & kNegatedHitMask) == 0;

    const bool isAutoAttack = (moveFlags & CActorMove::MOVE_ATTACK) != 0;
    const bool isPhysicalAtk = arts->mAtkType == CAttackParam::ARTS_ATK_TYPE_PHYSICAL ||
                               arts->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_PHYSICAL;
    const bool isDamagingType = isPhysicalAtk ||
                                arts->mAtkType == CAttackParam::ARTS_ATK_TYPE_ETHER ||
                                arts->mAtkType == CAttackParam::ARTS_ATK_TYPE_AURA_ETHER;
    const bool isArt = (moveFlags & (CActorMove::MOVE_ARTS | CActorMove::MOVE_TALENT_ARTS)) != 0;

    HitQuery q{};
    q.isEnhanced = true;
    q.isPlayerControlled = true;
    q.inVisionOrEvent = inVisionOrEvent;
    q.inChainAttack = inChain;
    q.isCleanHit = isCleanHit;
    q.isAutoAttack = isAutoAttack;
    q.isMeleeAuto = isAutoAttack && isPhysicalAtk && !isRangedAutoCharacter(attacker->mDataIndex);
    q.isDamagingArt = isArt && isDamagingType;
    q.isCritical = (resultFlags & CActorMove::RESULT_CRITICAL) != 0;
    q.isPositional = (resultFlags & CActorMove::RESULT_CONDITION_MET) != 0 &&
                     isPositionalCondition(arts->mSpCond);
    // inflictedReaction covers Break / Topple / Daze / Crush / Burst.
    q.inflictedReaction = inflictedReaction;
    q.targetIsBossOrUnique = (target->mKindFlags & CfObject::KIND_ENE) != 0 && target->mNamed != 0;

    const HitstopDecision decision = evaluateHitstop(q);
    if (decision.attackerFrames <= 0.0f && decision.targetFrames <= 0.0f) {
        return;
    }

    if (decision.attackerFrames > 0.0f) {
        applyHitstopToActor(attacker, decision.attackerFrames);
    }
    if (decision.targetFrames > 0.0f && !target->isDead()) {
        applyHitstopToActor(target, decision.targetFrames);
    }

    sTotalTriggers++;
    sLastAttackerSeconds = decision.attackerFrames / kBaseFps;
    sLastTargetSeconds = decision.targetFrames / kBaseFps;
}

bool isActorHitstopped(const CfObjectActor* actor) {
    if (actor == nullptr || !monado::profiles::isEnhanced()) {
        return false;
    }
    if (isInVisionOrEvent() || isInChainFor(actor)) {
        return false;
    }
    const ActorHitstopSlot* slot = findSlot(actor->mObjectId);
    return slot != nullptr && slot->remainingFrames > 0.0f;
}

void resetActor(const CfObjectActor* actor) {
    if (actor == nullptr) {
        return;
    }
    if (ActorHitstopSlot* slot = findSlot(actor->mObjectId)) {
        *slot = ActorHitstopSlot{};
    }
}

void resetAll() {
    for (auto& slot : sSlots) {
        slot = ActorHitstopSlot{};
    }
    sTotalTriggers = 0;
    sLastAttackerSeconds = 0.0f;
    sLastTargetSeconds = 0.0f;
}

Telemetry getTelemetry(const CfObjectActor* leader) {
    Telemetry t{};
    t.totalTriggers = sTotalTriggers;
    t.lastAttackerSeconds = sLastAttackerSeconds;
    t.lastTargetSeconds = sLastTargetSeconds;
    for (const auto& slot : sSlots) {
        if (slot.objectId != 0 && slot.remainingFrames > 0.0f) {
            t.activeCount++;
        }
    }
    if (leader != nullptr) {
        if (const ActorHitstopSlot* slot = findSlot(leader->mObjectId)) {
            if (slot->remainingFrames > 0.0f) {
                t.leaderActive = true;
                t.leaderRemaining = slot->remainingFrames / kBaseFps;
            }
        }
    }
    return t;
}

} // namespace cf::hitstop
