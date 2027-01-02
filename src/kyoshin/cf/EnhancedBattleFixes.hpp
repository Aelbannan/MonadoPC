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

// 10. Enhanced Defense, Agility/Evasion, PoE-style Dodge Entropy, and Night Vision rebalance:
// - Defense: Replaces flat (atk - def) subtraction with percentage mitigation using a level-scaled
//   constant K_def = 100 + 9 * targetLevel (~190 at Lv 10, ~550 at Lv 50, ~991 at Lv 99), giving
//   linear EHP scaling (1 + def / K_def). Enemies have armPhy/armEth == 0 and are unaffected.
// - Agility & Evasion: Decouples PC physical accuracy from Agility and Armor Weight (base 95%
//   accuracy). PC physical evasion uses a hyperbolic curve with K_eva = 60 and a 5% floor from
//   Net Evasion = targetAgi - targetWeight - attackerAgi + targetEvasionBonus (where attackerAgi
//   acts as Enemy Accuracy and targetEvasionBonus carries PC Serene Heart +50/+75 inside the curve).
// - Dodge Entropy: Path of Exile-style per-target entropy counter (0..99, 6s idle reset) so dodge
//   tanks take smooth, predictable hits. Vision previews read entropy without mutating it.
// - Night Vision: At night, grants Accuracy + (value / 4) Crit Rate instead of defensive evasion.
constexpr f32 kBasePhysicalMissChance = 5.0f; // 95% base physical accuracy for PCs
constexpr f32 kDodgeHyperbolicK = 60.0f;
constexpr f32 kDodgeFloor = 5.0f;
constexpr f32 kDodgeCap = 95.0f;
constexpr f32 kDodgeEntropyResetSeconds = 6.0f;

inline f32 calcDefenseConstant(s32 targetLevel) {
    const s32 clampedLevel = targetLevel > 0 ? targetLevel : 1;
    return 100.0f + 9.0f * static_cast<f32>(clampedLevel);
}

inline f32 calcDefenseMitigatedAttack(s32 atkValue, s32 defValue, s32 targetLevel, bool enhanced) {
    if (!enhanced || defValue <= 0) {
        return static_cast<f32>(atkValue - defValue);
    }
    const f32 kDef = calcDefenseConstant(targetLevel);
    return static_cast<f32>(atkValue) * (kDef / (kDef + static_cast<f32>(defValue)));
}

inline f32 calcHyperbolicDodgeChance(f32 netEvasion) {
    if (netEvasion <= 0.0f) {
        return kDodgeFloor;
    }
    const f32 curve = 100.0f * (netEvasion / (netEvasion + kDodgeHyperbolicK));
    return curve < kDodgeFloor ? kDodgeFloor : curve;
}

inline f32 calcPhysicalEvadeRate(
    bool targetIsPc,
    bool attackerIsPc,
    f32 baseChance,
    s32 targetAgi,
    s32 targetTableAgi,
    s32 targetWeight,
    s32 attackerAgi,
    s32 attackerWeight,
    bool enhanced,
    s32 targetEvasionBonus = 0) {
    if (!enhanced) {
        f32 rate = baseChance - static_cast<f32>(targetWeight);
        if (attackerIsPc) {
            rate += 0.25f * static_cast<f32>(attackerWeight);
        }
        rate += static_cast<f32>(targetAgi - attackerAgi);
        if (rate < 0.0f) return 0.0f;
        if (rate > kDodgeCap) return kDodgeCap;
        return rate;
    }

    if (targetIsPc) {
        const f32 netEvasion = static_cast<f32>(targetAgi - targetWeight - attackerAgi + targetEvasionBonus);
        f32 rate = baseChance + calcHyperbolicDodgeChance(netEvasion);
        if (rate < kDodgeFloor) return kDodgeFloor;
        if (rate > kDodgeCap) return kDodgeCap;
        return rate;
    }

    // PC (or non-PC) attacking an enemy: base 95% physical accuracy (5% base miss), decoupled
    // from attacker Agility and Armor Weight. Enemies wear no armour, so targetWeight only holds
    // enemy evasion buffs/skills (negative values increase evade, matching Vanilla sign).
    // Enemy Agility buffs/debuffs relative to base stats also nudge enemy dodge smoothly.
    f32 rate = baseChance + kBasePhysicalMissChance - static_cast<f32>(targetWeight);
    const s32 agiBuffDelta = targetAgi - targetTableAgi;
    if (agiBuffDelta > 0) {
        rate += 100.0f * (static_cast<f32>(agiBuffDelta) / (static_cast<f32>(agiBuffDelta) + kDodgeHyperbolicK));
    } else if (agiBuffDelta < 0) {
        const f32 penalty = static_cast<f32>(-agiBuffDelta);
        rate -= 100.0f * (penalty / (penalty + kDodgeHyperbolicK));
    }
    if (rate < 0.0f) return 0.0f;
    if (rate > kDodgeCap) return kDodgeCap;
    return rate;
}

inline s32 calcNightVisionCritBonus(s32 nightVisionValue, bool enhanced) {
    if (!enhanced || nightVisionValue <= 0) {
        return 0;
    }
    return nightVisionValue / 4;
}

inline bool shouldApplyNightVisionDefEvade(bool enhanced) {
    return !enhanced;
}

struct DodgeEntropyState {
    s32 entropy = 0;
    f32 lastTime = 0.0f;
    bool initialized = false;
};

// Path of Exile-style dodge entropy:
// - Seeds from (roll % 100) on first roll or after kDodgeEntropyResetSeconds idle.
// - Adds hitChance = 100 - evadeRate; if >= 100, the hit lands and entropy wraps by -100.
// - When previewOnly is true (Vision precalculation/playback), does not mutate state.
inline bool resolvePhysicalEvadeWithEntropy(
    DodgeEntropyState& state,
    s32 evadeRate,
    u32 roll,
    f32 nowSeconds,
    bool previewOnly,
    bool enhanced) {
    if (!enhanced) {
        return static_cast<s32>(roll % 100u) < evadeRate;
    }
    const s32 clampedEvade = evadeRate < 0 ? 0 : (evadeRate > 100 ? 100 : evadeRate);
    const s32 hitChance = 100 - clampedEvade;

    const bool expired = !state.initialized || (nowSeconds - state.lastTime) >= kDodgeEntropyResetSeconds;
    s32 cur = expired ? static_cast<s32>(roll % 100u) : state.entropy;
    cur += hitChance;
    bool evaded = true;
    if (cur >= 100) {
        evaded = false;
        cur -= 100;
    }
    if (!previewOnly) {
        state.entropy = cur;
        state.lastTime = nowSeconds;
        state.initialized = true;
    }
    return evaded;
}

// 11. Enhanced Level-Difference Rebalance & Superboss Stat Compensation:
// - Removes level-difference penalties/bonuses on physical evade, ether block, PC physical guard,
//   and the diff > 10 hard-disable on Topple-or-Bind and Steal.
// - Drops avoidChance from the separate enemy physical guard roll so enemies use raw guardRate.
// - Clamps attacker and target levels at 99 when computing physical and ether damage multipliers
//   so Lv 99 players are not penalized for the level cap; over-cap enemies (Lv 105+ superbosses)
//   instead receive their compensating HP/STR/ETH/AGI in CfObjectEne::loadRow() after poplist scaling.
constexpr s32 kMaxLevelForDamageDiff = 99;

inline f32 calcLevelDiffPhysicalEvadeMod(s32 targetLevel, s32 attackerLevel, bool enhanced) {
    if (enhanced) {
        return 0.0f;
    }
    s32 lv = targetLevel - attackerLevel;
    if (lv < -10) {
        lv = -10;
    } else if (lv > 10) {
        lv = 10;
    }
    if (lv < -5 || lv > 5) {
        return static_cast<f32>(lv * 20);
    }
    if (lv < -2 || lv > 2) {
        return static_cast<f32>(lv * 8);
    }
    return 0.0f;
}

inline f32 calcLevelDiffEtherBlockMod(s32 targetLevel, s32 attackerLevel, bool enhanced) {
    if (enhanced) {
        return 0.0f;
    }
    s32 lv = targetLevel - attackerLevel;
    if (lv < -10) {
        lv = -10;
    } else if (lv > 10) {
        lv = 10;
    }
    if (lv < -5 || lv > 5) {
        return static_cast<f32>(lv * 11);
    }
    if (lv < -2 || lv > 2) {
        return static_cast<f32>(lv * 6);
    }
    return 0.0f;
}

inline s32 calcPhysicalGuardRate(
    bool targetIsPc,
    s32 guardRate,
    s32 avoidChance,
    s32 targetLevel,
    s32 attackerLevel,
    bool enhanced) {
    s32 chance = guardRate;
    if (!enhanced) {
        if (targetIsPc) {
            const s32 d = targetLevel - attackerLevel;
            if (d < -2 || d > 2) {
                chance += d * 5;
            }
        } else {
            chance = avoidChance + guardRate;
        }
    }
    if (chance < 0) {
        return 0;
    }
    if (chance > 95) {
        return 95;
    }
    return chance;
}

inline bool isBlockedByExtremeLevelDiff(s32 targetLevel, s32 giverLevel, bool enhanced) {
    return !enhanced && (targetLevel - giverLevel > 10);
}

inline f32 calcLevelDiffPhysicalDamageMult(s32 targetLevel, s32 attackerLevel, bool enhanced) {
    if (enhanced) {
        if (targetLevel > kMaxLevelForDamageDiff) targetLevel = kMaxLevelForDamageDiff;
        if (attackerLevel > kMaxLevelForDamageDiff) attackerLevel = kMaxLevelForDamageDiff;
    }
    const s32 diff = targetLevel - attackerLevel;
    if (diff >= -2) {
        if (diff >= 6) return 0.5f;
        if (diff >= 3) return 0.75f;
        return 1.0f;
    }
    if (diff < -9) return 2.0f;
    if (diff < -5) return 1.5f;
    return 1.25f;
}

inline f32 calcLevelDiffEtherDamageMult(s32 targetLevel, s32 attackerLevel, bool enhanced) {
    if (enhanced) {
        if (targetLevel > kMaxLevelForDamageDiff) targetLevel = kMaxLevelForDamageDiff;
        if (attackerLevel > kMaxLevelForDamageDiff) attackerLevel = kMaxLevelForDamageDiff;
    }
    const s32 diff = targetLevel - attackerLevel;
    if (diff >= 7) return 0.5f;
    if (diff >= 4) return 0.75f;
    if (diff <= -7) return 1.5f;
    if (diff <= -4) return 1.25f;
    return 1.0f;
}

struct OverCapEnemyStatScale {
    f32 hpMult = 1.0f;
    f32 strMult = 1.0f;
    f32 ethMult = 1.0f;
    s16 agiFloor = 0;
    s16 agiAdd = 0;

    bool hasChanges() const {
        return hpMult != 1.0f || strMult != 1.0f || ethMult != 1.0f || agiFloor > 0 || agiAdd != 0;
    }
};

// Computes the HP/STR/ETH/AGI compensation for an over-cap enemy (Lv > 99, e.g. the 4
// red-tag superbosses: Daedala 105, Arsene 108, Belgazas 114, Abaasy 120) for clamping
// level-difference damage multipliers at Lv 99 and removing level-diff evade penalties.
inline OverCapEnemyStatScale calcOverCapEnemyStatScale(s32 enemyLevel) {
    if (enemyLevel <= kMaxLevelForDamageDiff) {
        return {};
    }
    const s32 over = enemyLevel - kMaxLevelForDamageDiff;
    OverCapEnemyStatScale scale;
    if (over >= 7) {
        scale.hpMult = 2.0f;
    } else if (over >= 6) {
        scale.hpMult = 1.75f;
    } else if (over >= 3) {
        scale.hpMult = 1.3333334f;
    }
    if (over >= 10) {
        scale.strMult = 2.0f;
    } else if (over >= 6) {
        scale.strMult = 1.5f;
    } else if (over >= 3) {
        scale.strMult = 1.25f;
    }
    if (over >= 7) {
        scale.ethMult = 1.5f;
    } else if (over >= 4) {
        scale.ethMult = 1.25f;
    }
    if (over >= 3) {
        scale.agiFloor = 120;
        scale.agiAdd = static_cast<s16>(2 * over);
    }
    return scale;
}

inline s16 scaleEnemyStatS16(s16 value, f32 mult) {
    if (value <= 0 || mult == 1.0f) {
        return value;
    }
    const s32 scaled = static_cast<s32>(static_cast<f32>(value) * mult + 0.5f);
    if (scaled < 1) return 1;
    if (scaled > 32767) return 32767;
    return static_cast<s16>(scaled);
}

inline s16 scaleEnemyAgiS16(s16 value, s16 agiFloor, s16 agiAdd) {
    if (agiFloor <= 0 && agiAdd == 0) {
        return value;
    }
    const s32 base = value < agiFloor ? agiFloor : value;
    const s32 scaled = base + agiAdd;
    if (scaled < 1) return 1;
    if (scaled > 32767) return 32767;
    return static_cast<s16>(scaled);
}

// 12. Wide enemy counter rate (BTL_enelist1301 cnt_atk):
// The cnt_atk column is u8 in most tables, but u16 in BTL_enelist1301.
// Retail Wii reads the first byte of either (the high byte of big-endian u16, always 0).
// Enhanced reads the full 16-bit value, clamped to 255.
inline u8 resolveEnemyCounterRate(bool isU16Column, u16 rawValue, bool enhanced) {
    if (!isU16Column) {
        return static_cast<u8>(rawValue & 0xFFu);
    }
    if (enhanced) {
        return rawValue > 0xFFu ? 0xFFu : static_cast<u8>(rawValue);
    }
    return static_cast<u8>(rawValue >> 8);
}

// 13. Critical Drain (SKILL_CRITICAL_HEALS) chain attack scaling:
// Retail Wii's CActorParam::healOnCritical passes giver = owner with move = nullptr to
// CBattleManager::getHealRate. Because giver != nullptr and arts == nullptr, getHealRate adds
// the chain attack healing multiplier (mChain.mChainCombo.mGauge.mVal1, up to +7.0 / 8x at Chain MAX).
// All other passive/skill heals pass giver = nullptr so only target-side recovery modifiers apply.
// Enhanced matches them by passing nullptr as giver.
template <typename ActorPtr>
inline ActorPtr criticalDrainHealGiver(ActorPtr owner, bool enhanced) {
    return enhanced ? static_cast<ActorPtr>(nullptr) : owner;
}

// 14. Critical Drain (SKILL_CRITICAL_HEALS) multi-hit art scaling:
// In retail Wii, every critical hit of a multi-hit art heals the full skill percentage (2% per hit).
// In Enhanced mode, hits of multi-hit arts (ARTS_FLAG_IS_ARTS && mDmgType == 1 && mDmgTime > 1)
// heal at most 1% per critical hit, while single-hit arts and auto-attacks keep the full percentage.
inline bool isMultiHitArt(bool isArt, u8 dmgType, u8 dmgTime) {
    return isArt && dmgType == 1 && dmgTime > 1;
}

inline s32 criticalDrainHealPercent(s32 skillVal, bool isArt, u8 dmgType, u8 dmgTime, bool enhanced) {
    if (enhanced && isMultiHitArt(isArt, dmgType, dmgTime) && skillVal > 1) {
        return 1;
    }
    return skillVal;
}

struct CombatTelemetry {
    u32 pcDefRolls = 0;
    s32 pcLastAtk = 0;
    s32 pcLastDef = 0;
    s32 pcLastLevel = 0;
    f32 pcLastEffectiveAtk = 0.0f;
    u32 pcEvadeRolls = 0;
    f32 pcLastEvadeRate = 0.0f;
    s32 pcLastEntropy = -1;
    u32 pcAttackRolls = 0;
    f32 pcLastAttackMissRate = 0.0f;
    s32 pcLastAttackAttackerLevel = 0;
    s32 pcLastAttackTargetLevel = 0;
    u32 nightVisionCritRolls = 0;
    s32 lastNightVisionCritBonus = 0;
    u32 precalcEntropyCommits = 0;
};

CombatTelemetry getCombatTelemetry();
void resetCombatTelemetry();

} // namespace enhanced_battle
} // namespace cf
