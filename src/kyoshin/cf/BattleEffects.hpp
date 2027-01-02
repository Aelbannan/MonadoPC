#pragma once

// PC version (Enhanced mode): what the battle calls so that the effects of its actors can take part. Finds out which
// effects somebody has, now those of the gems (GemRegistry.hpp), and runs their hooks (BattleHooks.hpp).
//
// In a Vanilla profile, and for everybody who is not in the party, nobody has an effect.

#include "kyoshin/cf/BattleHooks.hpp"

#include <types.h>

namespace cf {

class CfObjectActor;
class CActorMove;

namespace battle_effects {

// For calculations. These change nothing.
battle_hooks::AttackElementContext getAttackElement(CfObjectActor* attacker, const CActorMove* move);
// To be added to the factor on damage and on healing. With that of a timed cancel, which needs no gem.
f32 getDamageBonus(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move);
f32 getHealBonus(CfObjectActor* giver, CfObjectActor* target, const CActorMove* move);
battle_hooks::CancelLimitContext getCancelLimits(CfObjectActor* actor);
battle_hooks::TimedCancelContext getTimedCancelBonus(CfObjectActor* actor);
battle_hooks::ChainHoldContext getChainHolds(CfObjectActor* actor);

// Something has happened. They look themselves whether it is only shown by a vision, and whether it counts.
void onHit(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move, s32 damage);
void onKill(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move);
// For everybody whose statuses run on. Looks itself who is in battle.
void onTick(CfObjectActor* actor, f32 seconds);

// The actors of the battle are gone.
void forgetWaitingKills();

// How often each of them took place since the game started a mission, also without any gem. For tests.
struct Telemetry {
    u32 hits = 0;
    u32 kills = 0;
    u16 lastKiller = 0; // character
    u32 ticks = 0;
};

Telemetry getTelemetry();
// For a new mission
void reset();

} // namespace battle_effects
} // namespace cf
