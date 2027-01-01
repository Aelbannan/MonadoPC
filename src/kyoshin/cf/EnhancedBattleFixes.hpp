#pragma once

#include <types.h>

// Pure decision and calculation helpers for Enhanced-mode battle bug fixes.
// Kept free of game-object dependencies so unit tests can exercise both Enhanced
// and Vanilla behavior directly.
namespace cf {
namespace enhanced_battle {

constexpr s32 kFamilyPeople = 0xa;
constexpr u32 kSpreadMoveTargetFlagMask = 0xFFFF0F00u; // clears 0xFF and MOVE_DEFEATED..MOVE_BARRIER_USED

// 1. Reyn's Last Stand in Visions:
// In Vanilla, BATTLE_STATUS_SURVIVE grants +50 Party Gauge even during a Vision playback.
// In Enhanced, suppress the Party Gauge gain while a Vision is playing.
inline bool shouldGrantLastStandPartyGauge(bool inVision, bool enhanced) {
    return !enhanced || !inVision;
}

// 2. Monado versus toppled/dazed/incapacitated people:
// In Vanilla, the Monado I ether block against people (family 0xa) sits inside the
// "target can react" guard, so ether arts like Monado Purge hit toppled/dazed/sleeping people.
// In Enhanced, always block Monado I ether attacks against people regardless of reaction state.
inline bool isMonadoEtherBlockedAgainstPeople(
    bool isPhysical, s32 targetFamily, bool piercesArmour, bool piercesAllArmour, bool enhanced) {
    return enhanced && !isPhysical && targetFamily == kFamilyPeople && piercesArmour && !piercesAllArmour;
}

// Companion guard for fix 2: in Vanilla, rollHit could never block/evade a toppled, dazed,
// or sleeping target, so carryOutBlow's ACTION_DODGE guard omitted DOWN/FAINT/SLEEP.
// In Enhanced, suppress ACTION_DODGE when the target is incapacitated.
inline bool canPlayDodgeOnEvadeOrBlock(bool targetIncapacitated, bool enhanced) {
    return !enhanced || !targetIncapacitated;
}

// 3. Demon Slayer Glitch:
// In Vanilla, ARTS_PROC_DOWN_OTHERS passes the same CBattleStateEntry across every enemy,
// causing Topple Plus (BATTLE_STATUS_DOWN_LONGER) to multiply mTimeLeft exponentially per enemy.
// In Enhanced, each enemy receives a fresh copy of the entry.
template <typename Entry, typename Fn>
inline void dispatchSharedEvent(Entry& sharedEntry, bool enhanced, Fn&& fn) {
    if (enhanced) {
        Entry perTarget = sharedEntry;
        fn(&perTarget);
    } else {
        fn(&sharedEntry);
    }
}

// 4. Unsustained and Resustained Spirits:
// In Vanilla, Sustained Spirit (SKILL_HELD_STATUS_LONGER) adds +10s even to indefinite auras
// whose mTimeLeft is 0.0f, causing enterStatusEntry to clear FLAG_NO_TIME_LIMIT.
// In Enhanced, only extend held statuses that have a finite duration (mTimeLeft > 0.0f).
inline bool shouldExtendHeldStatusDuration(f32 timeLeft, bool enhanced) {
    return !enhanced || timeLeft > 0.0f;
}

// 5. Damage range bug:
// In Vanilla, weapon damage uses (roll % (dmgHi - dmgLow + 1)) where roll is 0..99,
// capping the offset at +99 and introducing modulo bias for smaller spans.
// In Enhanced, linearly map roll in [0, 99] across [0, span] with rounding.
inline s32 rollWeaponDamageOffset(f32 dmgLow, f32 dmgHi, u32 roll, bool enhanced) {
    const s32 count = static_cast<s32>(dmgHi - dmgLow + 1.0f);
    if (count <= 1) {
        return 0;
    }
    if (!enhanced) {
        return static_cast<s32>(roll) % count;
    }
    const s32 clampedRoll = roll > 99u ? 99 : static_cast<s32>(roll);
    if (count <= 100) {
        // Uniformly map [0, 99] across [0, count - 1] (at most +/-1 bucket difference,
        // avoiding half-weight endpoints on small spans).
        return (clampedRoll * count) / 100;
    }
    const s32 span = count - 1;
    return (clampedRoll * span + 49) / 99;
}

// 6. Mechon-Balancer:
// In Vanilla, RESULT_ARMOUR checks !ACTOR_STATE_ARTS && !ACTOR_STATE_TALENT_ARTS on the target,
// skipping ACTION_REPELLED on the attacker when the Mechon is mid-art.
// In Enhanced, armour hits always repel the attacker without interrupting the Mechon's art.
inline bool shouldRepelOnArmour(bool targetInArts, bool targetInTalentArts, bool enhanced) {
    return enhanced || (!targetInArts && !targetInTalentArts);
}

// 7. Face Mechon AoE bypass:
// In Vanilla, hitTargets clears only ~0xFF on secondary AoE move copies, leaving MOVE_DEFEATED
// (and per-target hit/survive/heal/barrier state) intact from a defeated primary target, which
// causes rollHit to return early before the FAMILY_FULLY_ARMOURED armour check.
// In Enhanced, clear per-target move flags (matching startMove's 0xFFFF0F00) and reset per-target state.
inline void resetSpreadMoveState(
    u32& flags1, f32& targetHp, s16& hitsLeft, s16& absorbLeft, f32 newTargetHp, bool enhanced) {
    if (enhanced) {
        flags1 &= kSpreadMoveTargetFlagMask;
        targetHp = newTargetHp;
        hitsLeft = 0;
        absorbLeft = 0;
    } else {
        flags1 &= ~0xFFu;
    }
}

// 8. Monado Enchant bonus damage on arts:
// In Vanilla, BATTLE_STATUS_ADDED_DAMAGE from PIERCE_ARMOUR / PIERCE_ALL_ARMOUR sits inside
// the MOVE_ATTACK (auto-attack) guard in carryOutBlow, so arts never receive the bonus damage.
// In Enhanced, arts and talent arts also trigger the Enchant added-damage event (excluding
// RESULT_ARTS_GUARDED and RESULT_ABSORBED hits), and ADDED_DAMAGE does not wake a target put
// to sleep by the same move (e.g. Shutdown). Note: like Vanilla auto-attacks, ADDED_DAMAGE
// entries from the same attacker merge within their 0.35s window.
inline bool shouldApplyEnchantAddedDamage(
    bool isAutoAttack, bool isArtOrTalentArt, bool isBlockedByGuardOrAbsorb, bool enhanced) {
    if (enhanced && isBlockedByGuardOrAbsorb) {
        return false;
    }
    return isAutoAttack || (enhanced && isArtOrTalentArt);
}

inline bool shouldAddedDamageClearSleep(
    u16 sleepMoveSerial, u16 addedDamageMoveSerial, bool enhanced) {
    return !enhanced || sleepMoveSerial == 0 || sleepMoveSerial != addedDamageMoveSerial;
}

// 9. Melia's Elemental Discharge double-triggering on-hit effects:
// Elemental Discharge is a 2-hit talent art where hit 0 (moveIndex == 0) releases the elemental
// from Melia and hit 1 (moveIndex == 1) actually hits the target. In Vanilla, carryOutMove still
// runs post-hit effects (BATTLE_STATUS_ARTS_HEAL, hitstop, MOVE_FIRST_STRIKE, combo consumption,
// and ARTS_GUARD removal) on hit 0, causing Arts Heal to trigger twice (or 2*N times instead of
// N times on AoE discharges). In Enhanced, skip post-hit effects on the release hit (computed
// before carryOutAura so a status spike on hit 1 cannot reset mMoveIndex to 0).
inline bool isElementalDischargeReleaseHit(
    bool isMeliaElementalDischarge, bool isTalentArts, s32 moveIndex, bool enhanced) {
    return enhanced && isMeliaElementalDischarge && isTalentArts && moveIndex == 0;
}

} // namespace enhanced_battle
} // namespace cf
