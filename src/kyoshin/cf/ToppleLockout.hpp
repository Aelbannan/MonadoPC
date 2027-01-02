#pragma once

// Enhanced-mode Topple/Daze anti-stacking, Unstoppable Lockout, and Crush/Burst combo system.
// Pure tier/damage/decision helpers live in this header (free of heavy game headers) so unit
// tests can exercise them directly without linking the full game.

#include <types.h>

namespace cf {
class CActorMove;
class CActorParam;
class CfObjectActor;
struct CBattleStateEntry;
} // namespace cf

namespace cf::topple_lockout {

// Internal classification tag on enemies (defaults to Auto, which falls back to mNamed + overrides).
// Setting Elite on a Lv 100+ enemy keeps it at Elite lockout instead of Boss lockout.
enum class LockoutTag : u8 {
    Auto  = 0,
    None  = 1,
    Elite = 2,
    Boss  = 3,
};

enum class LockoutTier : u8 {
    None  = 0,
    Elite = 1,
    Boss  = 2,
};

// Built-in custom status keys, display names, and help text registered in EnhancedBdat::registerAll().
inline constexpr const char* kKeyUnstoppable = "unstoppable_lockout";
inline constexpr const char* kKeyCrushed = "topple_crushed";
inline constexpr const char* kKeyBurstSpikeSuppress = "burst_spike_suppress";

inline constexpr const char* kNameUnstoppable = "Unstoppable";
inline constexpr const char* kHelpUnstoppable =
    "Cannot be toppled or dazed. Topple arts trigger Crush; Daze arts on Crushed trigger Burst.";
inline constexpr const char* kNameCrushed = "Crushed";
inline constexpr const char* kHelpCrushed =
    "Staggered by Crush. Use a Daze art to trigger Burst.";
inline constexpr const char* kNameBurst = "Burst";
inline constexpr const char* kHelpBurst =
    "Spikes are suppressed by Burst.";

// Sound ID played when Burst triggers (matches vanilla Daze SFX in CfSoundMan::RECORD_COMMON).
inline constexpr u32 kBurstSoundId = 0x194;

// Tuning constants.
inline constexpr f32 kEliteLockoutSeconds = 18.0f;
inline constexpr f32 kBossLockoutSeconds = 35.0f;
inline constexpr f32 kCrushedDurationSeconds = 5.0f;
inline constexpr f32 kBurstSpikeSuppressSeconds = 5.0f;
inline constexpr s32 kBurstPartyGaugeGain = 20; // 20% of one bar (1 bar = 100)
inline constexpr f32 kCrushBaseDamageRate = 0.50f;
inline constexpr f32 kBurstBaseDamageRate = 0.75f;

// Matches CActorParam::FAMILY_FULLY_ARMOURED (Faced Mechon requiring PIERCE_ALL_ARMOUR).
inline constexpr u8 kFamilyFullyArmoured = 2;
// Early Faced Mechon bosses (Colony 9 Metal Face Lv 10, Ether Mine Xord Lv 25) occur before
// Prison Island (Metal Face Lv 52) where Monado II / Anti-Mechon weapons become available.
inline constexpr s32 kEarlyFacedMechonMaxLevel = 39;
inline constexpr s32 kSuperbossMinLevel = 100;

struct EnemyIdOverride {
    u16 enemyId;
    LockoutTag tag;
};

// Explicit per-enemy-ID tag overrides (checked before the mNamed fallback when LockoutTag::Auto).
// Add enemy IDs here to opt out specific bosses or tag Lv 100+ elites.
inline LockoutTag getEnemyIdOverride(u16 /*enemyId*/) {
    return LockoutTag::Auto;
}

inline LockoutTier tagToTier(LockoutTag tag) {
    switch (tag) {
    case LockoutTag::None:  return LockoutTier::None;
    case LockoutTag::Elite: return LockoutTier::Elite;
    case LockoutTag::Boss:  return LockoutTier::Boss;
    case LockoutTag::Auto:
    default:                return LockoutTier::None;
    }
}

// Resolves the Unstoppable Lockout tier for an enemy.
// Priority:
//   1. Explicit per-actor LockoutTag (None / Elite / Boss)
//   2. Explicit per-enemyId override table
//   3. Early Faced Mechon opt-out (FAMILY_FULLY_ARMOURED && level <= 39) -> None
//   4. mNamed fallback: 0 -> None, 1..2 -> Elite (Lv 100+ UMs -> Boss), >= 3 -> Boss
inline LockoutTier resolveLockoutTier(
    u16 enemyId, u8 named, u8 family, s32 level, LockoutTag explicitTag = LockoutTag::Auto) {
    if (explicitTag != LockoutTag::Auto) {
        return tagToTier(explicitTag);
    }

    const LockoutTag idOverride = getEnemyIdOverride(enemyId);
    if (idOverride != LockoutTag::Auto) {
        return tagToTier(idOverride);
    }

    if (family == kFamilyFullyArmoured && level <= kEarlyFacedMechonMaxLevel) {
        return LockoutTier::None;
    }

    if (named >= 3) {
        return LockoutTier::Boss;
    }
    if (named == 2) {
        return level >= kSuperbossMinLevel ? LockoutTier::Boss : LockoutTier::Elite;
    }
    if (named == 1) {
        return LockoutTier::Elite;
    }
    return LockoutTier::None;
}

inline f32 getLockoutDurationSeconds(LockoutTier tier) {
    switch (tier) {
    case LockoutTier::Elite: return kEliteLockoutSeconds;
    case LockoutTier::Boss:  return kBossLockoutSeconds;
    case LockoutTier::None:
    default:                 return 0.0f;
    }
}

// In Enhanced mode, Topple and Daze never stack or refresh on enemies.
inline bool shouldBlockStatusStacking(bool isEnemy, bool enhanced) {
    return enhanced && isEnemy;
}

// In Enhanced mode, enemies can only be Dazed once per Topple (and Daze cannot stack).
inline bool shouldBlockDazeDuringTopple(
    bool isEnemy, bool targetHasFaint, bool toppleDazeSpent, bool enhanced) {
    return enhanced && isEnemy && (targetHasFaint || toppleDazeSpent);
}

// In Enhanced mode, Daze cannot land on an Unstoppable enemy unless it is Crushed (which triggers Burst).
inline bool shouldBlockDazeDuringUnstoppable(
    bool isEnemy, bool targetIsUnstoppable, bool targetIsCrushed, bool enhanced) {
    return enhanced && isEnemy && targetIsUnstoppable && !targetIsCrushed;
}

enum class BlockedDazeFeedback : u8 {
    None     = 0,
    Resisted = 1,
};

// Determines player feedback when Enhanced Topple/Daze lockout blocks a Daze attempt.
// Evaded or guarded hits keep their own miss/guard feedback instead of showing Resist.
inline BlockedDazeFeedback classifyBlockedDazeFeedback(bool blocked, bool evadedOrGuarded) {
    if (!blocked || evadedOrGuarded) {
        return BlockedDazeFeedback::None;
    }
    return BlockedDazeFeedback::Resisted;
}

// Tracks Crush/Burst reaction triggers across a synchronous carryOutMove() call so hitstop
// can detect reaction hits even when the bonus damage kills the target.
struct ReactionTriggerTracker {
    u32 count = 0;
    u32 lastGiverId = 0;
    u32 lastTargetId = 0;

    void record(u32 giverId, u32 targetId) {
        ++count;
        lastGiverId = giverId;
        lastTargetId = targetId;
    }

    bool triggeredSince(u32 prevCount, u32 giverId, u32 targetId) const {
        return count != prevCount && lastGiverId == giverId && lastTargetId == targetId;
    }
};

inline s32 clampPercent(s32 pct) {
    if (pct < 0) return 0;
    if (pct > 200) return 200;
    return pct;
}

inline s32 computeBonusDamage(f32 hitDamage, f32 fallbackBase, f32 baseRate, s32 plusPct, s32 upPct) {
    const f32 base = hitDamage > 0.0f ? hitDamage : (fallbackBase > 0.0f ? fallbackBase : 1.0f);
    const f32 scale = 1.0f + static_cast<f32>(clampPercent(plusPct) + clampPercent(upPct)) / 100.0f;
    const s32 dmg = static_cast<s32>(base * baseRate * scale + 0.5f);
    return dmg > 0 ? dmg : 1;
}

inline s32 computeCrushBonusDamage(f32 hitDamage, f32 fallbackBase, s32 topplePlusPct, s32 toppleUpPct) {
    return computeBonusDamage(hitDamage, fallbackBase, kCrushBaseDamageRate, topplePlusPct, toppleUpPct);
}

inline s32 computeBurstBonusDamage(f32 hitDamage, f32 fallbackBase, s32 dazePlusPct, s32 dazeUpPct) {
    return computeBonusDamage(hitDamage, fallbackBase, kBurstBaseDamageRate, dazePlusPct, dazeUpPct);
}

// --- Engine integration (implemented in ToppleLockout.cpp) ---

void registerBuiltinStatuses();

u16 getUnstoppableStatusId();
u16 getCrushedStatusId();
u16 getBurstStatusId();

bool isUnstoppable(cf::CActorParam* actor);
bool isCrushed(cf::CActorParam* actor);
bool isSpikeSuppressed(cf::CActorParam* actor);

// Called from CActorParam::notifyEntryRemoved when BATTLE_STATUS_DOWN is removed.
void onDownRemoved(cf::CActorParam* actor, const cf::CBattleStateEntry* entry);

// Called from CBattleManager::applyBattleEvent when BATTLE_STATUS_DOWN or BATTLE_STATUS_FAINT
// passes all immunity/guard/Break checks during Unstoppable Lockout in Enhanced mode.
void triggerCrush(cf::CfObjectActor* giver, cf::CfObjectActor* target, cf::CActorMove* move);
void triggerBurst(cf::CfObjectActor* giver, cf::CfObjectActor* target, cf::CActorMove* move);

// Snapshot/query helpers for CBattleManager::carryOutMove to hook Crush/Burst into reaction hitstop.
u32 getReactionTriggerCount();
bool didTriggerReactionSince(u32 prevCount, u32 giverId, u32 targetId);

} // namespace cf::topple_lockout
