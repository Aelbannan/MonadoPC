#pragma once

// PC version (Enhanced mode): the moments of a battle at which an effect can do something. Gems use them now; arts, auras
// and other things that give effects can use the same ones.
//
// Only the types, without the game's headers, so that unit tests can call effects directly. BattleEffects.hpp has the
// functions that the battle calls.
//
// There are two kinds of hooks:
//   modify*  changes a calculation, and nothing else. They also run when the game only works out what would happen, for
//            visions and for each hit in advance, so they must not change an actor, roll dice or count anything.
//   on*      something has really happened. They never run for the attack that a vision shows.
//
// To add a hook: a context, a member of Hooks, a function in BattleEffects, and the call in the battle.

#include <cstddef>
#include <types.h>

namespace cf {

class CfObjectActor;
class CActorMove;

namespace battle_hooks {

// An effect that an actor has now.
struct ActiveEffect {
    s32 value = 0;    // all sources of the same effect together, up to its maximum
    u8 element = 0;   // cf::Element of the source
    size_t order = 0; // of the first source with it, to choose between equals
};

// An element that takes the place of a part of the attack's own.
struct AttackElementContext {
    bool isAutoAttack = false;
    u8 element = 0; // cf::Element, 0: none
    s32 percent = 0;
    size_t order = 0;
};

struct DamageContext {
    CfObjectActor* attacker = nullptr;
    CfObjectActor* target = nullptr;
    const CActorMove* move = nullptr;
    bool isAutoAttack = false;
    bool isArt = false;
    bool isTimedCancel = false; // an art that was cancelled into at the right moment
    f32 rateBonus = 0.0f;       // 0.1 is 10% more damage. All bonuses of the game are added up
};

struct HealContext {
    CfObjectActor* giver = nullptr;
    CfObjectActor* target = nullptr;
    const CActorMove* move = nullptr; // can be missing
    bool isHealingArt = false;
    bool isTimedCancel = false;
    f32 rateBonus = 0.0f;
};

// How many arts in a row can be cancelled into another one, beside the pairs that always can.
struct CancelLimitContext {
    s32 physicalArts = 0;
    s32 etherArts = 0;
};

// How many blue and orange support arts of a chain attack keep the multiplier, though another color was before them.
struct ChainHoldContext {
    s32 blueArts = 0;
    s32 orangeArts = 0;
};

// What a timed cancel gives.
struct TimedCancelContext {
    s32 recastPercent = 0;
    s32 gauge = 0;
};

// A blow of an attack or art has landed on somebody else, so not one that was reflected. `damage` is 0 if a barrier took
// all of it, and negative if it healed a target that absorbs the element.
struct HitContext {
    CfObjectActor* attacker = nullptr;
    CfObjectActor* target = nullptr;
    const CActorMove* move = nullptr;
    bool isAutoAttack = false;
    s32 damage = 0;
};

// Once for each enemy that somebody of the party has defeated: with a blow, a status like bleed or the added damage of
// Monado Enchant, spikes, or its own attack reflected. If a vision is playing for the attacker, it waits for the end of it.
struct KillContext {
    CfObjectActor* attacker = nullptr;
    CfObjectActor* target = nullptr;  // missing if it is gone after a vision
    const CActorMove* move = nullptr; // missing if it was no blow of the attacker, or after a vision
};

// Once a frame for each living member of the party that is in battle, while the time of its statuses runs: not during a
// chain attack, the warning of a vision, or a pause.
struct TickContext {
    CfObjectActor* actor = nullptr;
    f32 seconds = 0.0f; // of the actor's own time
};

template <typename Context>
using Hook = void (*)(Context& context, const ActiveEffect& effect);

// What an effect does. It sets only the hooks that it needs.
struct Hooks {
    Hook<AttackElementContext> modifyAttackElement = nullptr;
    Hook<DamageContext> modifyDamage = nullptr;
    Hook<HealContext> modifyHeal = nullptr;
    Hook<CancelLimitContext> modifyCancelLimits = nullptr;
    Hook<TimedCancelContext> modifyTimedCancel = nullptr;
    Hook<ChainHoldContext> modifyChainHolds = nullptr;
    Hook<const HitContext> onHit = nullptr;
    Hook<const KillContext> onKill = nullptr;
    Hook<const TickContext> onTick = nullptr;
};

// Keeps an effect of a hook from starting the same hook again, like a hit that does damage which is a hit.
class ReentryGuard {
public:
    explicit ReentryGuard(bool& isRunning) : mIsRunning(isRunning), mCanRun(!isRunning) { mIsRunning = true; }
    ~ReentryGuard() {
        if (mCanRun) {
            mIsRunning = false;
        }
    }
    ReentryGuard(const ReentryGuard&) = delete;
    ReentryGuard& operator=(const ReentryGuard&) = delete;

    bool canRun() const { return mCanRun; }

private:
    bool& mIsRunning;
    bool mCanRun;
};

} // namespace battle_hooks
} // namespace cf
