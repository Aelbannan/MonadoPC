#include "kyoshin/cf/BattleEffects.hpp"

#include "kyoshin/cf/ArtCancel.hpp"
#include "kyoshin/cf/CArtsSet.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/EnhancedBdat.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/GemRegistry.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "monado/profiles.hpp"

#include <array>
#include <type_traits>
#include <vector>

namespace cf::battle_effects {
namespace {

using namespace battle_hooks;

Telemetry sTelemetry;
bool sIsInHit = false;
bool sIsInKill = false;

// In co-op, somebody can die of a status while its giver is in a vision, which puts the giver back to what was before it
struct WaitingKill {
    u32 attackerId, targetId;
};
std::vector<WaitingKill> sWaitingKills;

bool canHaveEffects(const CfObjectActor* actor) {
    return monado::profiles::isEnhanced() && actor != nullptr && (actor->mKindFlags & CfObject::KIND_PC) != 0;
}

// The attack that a vision shows is carried out like any other, but it has not happened. Players whom the vision leaves
// alone go on with their own fight.
bool isOnlyShown(const CfObjectActor* actor) {
    return CfGameManager::getInstance()->testGameFlags(GAME_FLAG_VISION_EVENT) && !fights::isLeftAlone(actor);
}

template <typename Context>
void run(CfObjectActor* actor, Hook<Context> Hooks::* hook, Context& context) {
    const CBattleStateGemTable* table = actor->getGemTable();
    if (table == nullptr || !enhanced_bdat::hasGems()) { // without their rows, the numbers mean nothing
        return;
    }
    std::array<gems::WornGem, std::extent_v<decltype(table->entries)>> worn;
    for (size_t i = 0; i < worn.size(); i++) {
        worn[i] = {table->entries[i].mSkill, table->entries[i].mValue};
    }
    gems::runHook(worn.data(), worn.size(), hook, context);
}

bool isAutoAttack(const CActorMove* move) {
    return move != nullptr && (move->mFlags[1].flags & CActorMove::MOVE_ATTACK) != 0;
}

bool isArt(const CActorMove* move) {
    return move != nullptr && move->mArts != nullptr && (move->mArts->mFlags & CAttackParam::ARTS_FLAG_IS_ARTS) != 0;
}

} // namespace

AttackElementContext getAttackElement(CfObjectActor* attacker, const CActorMove* move) {
    AttackElementContext context;
    context.isAutoAttack = isAutoAttack(move);
    if (canHaveEffects(attacker) && move != nullptr) {
        run(attacker, &Hooks::modifyAttackElement, context);
    }
    return context;
}

f32 getDamageBonus(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move) {
    if (!canHaveEffects(attacker) || move == nullptr) {
        return 0.0f;
    }
    DamageContext context;
    context.attacker = attacker;
    context.target = target;
    context.move = move;
    context.isAutoAttack = isAutoAttack(move);
    context.isArt = isArt(move);
    context.isTimedCancel = context.isArt && art_cancel::isActiveMoveTimedCancel(attacker);
    context.rateBonus = art_cancel::computeDamageBonus(context.isTimedCancel);
    run(attacker, &Hooks::modifyDamage, context);
    return context.rateBonus;
}

f32 getHealBonus(CfObjectActor* giver, CfObjectActor* target, const CActorMove* move) {
    if (!canHaveEffects(giver)) {
        return 0.0f;
    }
    HealContext context;
    context.giver = giver;
    context.target = target;
    context.move = move;
    context.isHealingArt = isArt(move) && move->mArts->mAtkType == CAttackParam::ARTS_ATK_TYPE_EFFECT;
    context.isTimedCancel = context.isHealingArt && art_cancel::isActiveMoveTimedCancel(giver);
    context.rateBonus = art_cancel::computeHealBonus(context.isTimedCancel);
    run(giver, &Hooks::modifyHeal, context);
    return context.rateBonus;
}

CancelLimitContext getCancelLimits(CfObjectActor* actor) {
    CancelLimitContext context;
    if (canHaveEffects(actor)) {
        run(actor, &Hooks::modifyCancelLimits, context);
    }
    return context;
}

TimedCancelContext getTimedCancelBonus(CfObjectActor* actor) {
    TimedCancelContext context;
    if (canHaveEffects(actor)) {
        run(actor, &Hooks::modifyTimedCancel, context);
    }
    return context;
}

ChainHoldContext getChainHolds(CfObjectActor* actor) {
    ChainHoldContext context;
    if (canHaveEffects(actor)) {
        run(actor, &Hooks::modifyChainHolds, context);
    }
    return context;
}

void onHit(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move, s32 damage) {
    if (!canHaveEffects(attacker) || isOnlyShown(attacker)) {
        return;
    }
    if (target == attacker) { // reflected
        return;
    }
    if (gmTestGameFlags(GAME_FLAG_VOICE_EVENT) || gmTestPauseFlags(PAUSE_FLAG_GAME_OVER)) { // no damage is done now
        return;
    }
    // What a barrier has left over is below 0, like the healing of an absorbed element
    if (damage < 0 && (move->mFlags[0].flags & CActorMove::RESULT_BARRIER) != 0) {
        damage = 0;
    }
    const ReentryGuard guard(sIsInHit);
    if (!guard.canRun()) {
        return;
    }
    sTelemetry.hits++;
    const HitContext context{attacker, target, move, isAutoAttack(move), damage};
    run(attacker, &Hooks::onHit, context);
}

void onKill(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move) {
    if (!canHaveEffects(attacker) || isOnlyShown(attacker)) {
        return;
    }
    if (fights::isInVision(attacker)) {
        sWaitingKills.push_back({attacker->mObjectId, target->mObjectId});
        return;
    }
    const ReentryGuard guard(sIsInKill);
    if (!guard.canRun()) {
        return;
    }
    sTelemetry.kills++;
    sTelemetry.lastKiller = attacker->mDataIndex;
    const KillContext context{attacker, target, move};
    run(attacker, &Hooks::onKill, context);
}

void onTick(CfObjectActor* actor, f32 seconds) {
    if (!canHaveEffects(actor) || isOnlyShown(actor)) {
        return;
    }
    if (!sWaitingKills.empty() && !fights::isInVision(actor)) {
        std::vector<WaitingKill> kills;
        kills.swap(sWaitingKills);
        for (const WaitingKill& kill : kills) {
            if (kill.attackerId == actor->mObjectId) {
                onKill(actor, getObjectActor(findObjectById(kill.targetId)), nullptr);
            } else {
                sWaitingKills.push_back(kill);
            }
        }
    }
    if (seconds <= 0.0f || actor->isDead()) {
        return;
    }
    reslist<CfObjectActor*>& party = CBattleManager::getInstance()->mPartyActors;
    if (party.find(actor) == party.end()) {
        return;
    }
    sTelemetry.ticks++;
    const TickContext context{actor, seconds};
    run(actor, &Hooks::onTick, context);
}

void forgetWaitingKills() { sWaitingKills.clear(); }

Telemetry getTelemetry() { return sTelemetry; }

void reset() {
    sTelemetry = {};
    forgetWaitingKills();
}

} // namespace cf::battle_effects
