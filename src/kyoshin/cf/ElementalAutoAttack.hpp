#pragma once

// Pure selection and split-damage helpers for Enhanced-mode Elemental Imbue auto-attack gems.
// Kept free of game-object dependencies so unit tests can exercise all rules directly.

#include <cstddef>
#include <types.h>

namespace cf::elemental_auto {

constexpr u8 kElementNone = 0;
constexpr u8 kElementFire = 4;
constexpr u8 kElementWater = 5;
constexpr u8 kElementElectric = 6;
constexpr u8 kElementIce = 7;
constexpr u8 kElementWind = 8;
constexpr u8 kElementEarth = 9;

constexpr size_t kNumElements = 6;
constexpr s32 kMaxConversionPercent = 100;
constexpr f32 kConvertedDamageBonus = 0.25f; // +25% damage bonus on the converted portion

struct GemIds {
    u16 fire = 0;
    u16 water = 0;
    u16 electric = 0;
    u16 ice = 0;
    u16 wind = 0;
    u16 earth = 0;
};

struct GemSlotView {
    u16 skillId = 0;
    s32 value = 0;
    u16 maxValue = 0;
};

struct ActiveElementalAuto {
    u8 element = kElementNone;
    s32 conversionPercent = 0;
};

enum class ElementMatch : u8 {
    Neutral = 0,
    Weak = 1,
    Resist = 2,
    Absorb = 3,
};

struct SplitDamageResult {
    f32 baseDamage = 0.0f;
    f32 damageRateDelta = 0.0f;
    bool absorbed = false;
};

inline u8 elementForIndex(size_t idx) {
    constexpr u8 kTable[kNumElements] = {
        kElementFire, kElementWater, kElementElectric, kElementIce, kElementWind, kElementEarth,
    };
    return idx < kNumElements ? kTable[idx] : kElementNone;
}

inline int indexForSkillId(u16 skillId, const GemIds& ids) {
    if (skillId == 0) {
        return -1;
    }
    if (skillId == ids.fire) return 0;
    if (skillId == ids.water) return 1;
    if (skillId == ids.electric) return 2;
    if (skillId == ids.ice) return 3;
    if (skillId == ids.wind) return 4;
    if (skillId == ids.earth) return 5;
    return -1;
}

// Picks the active elemental auto-attack gem from equipped slots.
// Same-element gems stack up to their cap (max 100%).
// If multiple different elements are equipped, the highest conversion % wins,
// breaking ties by earliest slot order.
inline ActiveElementalAuto selectActiveElementalAuto(
    const GemSlotView* entries, size_t count, const GemIds& ids) {
    ActiveElementalAuto best{};
    if (entries == nullptr || count == 0) {
        return best;
    }

    s32 totals[kNumElements] = {};
    u16 caps[kNumElements] = {};
    size_t firstSlot[kNumElements] = {};
    bool seen[kNumElements] = {};

    for (size_t i = 0; i < count; ++i) {
        const int idx = indexForSkillId(entries[i].skillId, ids);
        if (idx < 0 || entries[i].value <= 0) {
            continue;
        }
        if (!seen[idx]) {
            seen[idx] = true;
            firstSlot[idx] = i;
        }
        totals[idx] += entries[i].value;
        if (entries[i].maxValue > caps[idx]) {
            caps[idx] = entries[i].maxValue;
        }
    }

    size_t bestSlot = count;
    for (size_t idx = 0; idx < kNumElements; ++idx) {
        if (!seen[idx]) {
            continue;
        }
        s32 cap = caps[idx] > 0 ? static_cast<s32>(caps[idx]) : kMaxConversionPercent;
        if (cap > kMaxConversionPercent) {
            cap = kMaxConversionPercent;
        }
        s32 val = totals[idx] > cap ? cap : totals[idx];
        if (val <= 0) {
            continue;
        }
        if (val > best.conversionPercent ||
            (val == best.conversionPercent && firstSlot[idx] < bestSlot)) {
            best.element = elementForIndex(idx);
            best.conversionPercent = val;
            bestSlot = firstSlot[idx];
        }
    }

    return best;
}

inline f32 matchBaseMultiplier(ElementMatch match) {
    switch (match) {
    case ElementMatch::Absorb:
        return -1.0f;
    case ElementMatch::Resist:
        return 0.5f;
    case ElementMatch::Weak:
    case ElementMatch::Neutral:
    default:
        return 1.0f;
    }
}

inline f32 matchDamageRateDelta(ElementMatch match) {
    return match == ElementMatch::Weak ? 0.25f : 0.0f;
}

// Splits auto-attack damage between the native element (1 - p) and the imbued element (p),
// adding +25% bonus damage rate to the converted elemental portion (when not absorbed).
// Uses true weighted split math so combined base * (1 + rateDelta) == (1 - p) * nativeFinal + p * elemFinal.
inline SplitDamageResult applyElementalAutoSplit(
    f32 baseDamage, ElementMatch nativeMatch, ElementMatch elemMatch, s32 conversionPercent) {
    s32 clamped = conversionPercent;
    if (clamped < 0) clamped = 0;
    if (clamped > kMaxConversionPercent) clamped = kMaxConversionPercent;

    const f32 p = static_cast<f32>(clamped) / 100.0f;
    const f32 q = 1.0f - p;

    const f32 nativeBase = matchBaseMultiplier(nativeMatch);
    const f32 nativeRate = matchDamageRateDelta(nativeMatch);

    const f32 elemBase = matchBaseMultiplier(elemMatch);
    const f32 elemRate =
        matchDamageRateDelta(elemMatch) + (elemMatch == ElementMatch::Absorb ? 0.0f : kConvertedDamageBonus);

    const f32 combinedBaseMult = q * nativeBase + p * elemBase;
    const f32 nativeFinal = nativeBase * (1.0f + nativeRate);
    const f32 elemFinal = (elemMatch == ElementMatch::Absorb) ? -1.0f : elemBase * (1.0f + elemRate);
    const f32 combinedFinal = q * nativeFinal + p * elemFinal;

    SplitDamageResult out{};
    if (combinedBaseMult > 0.0f) {
        out.baseDamage = baseDamage * combinedBaseMult;
        out.damageRateDelta = (q * nativeBase * nativeRate + p * elemBase * elemRate) / combinedBaseMult;
        out.absorbed = false;
    } else {
        out.baseDamage = baseDamage * combinedFinal;
        out.damageRateDelta = 0.0f;
        out.absorbed = combinedFinal < 0.0f;
    }
    return out;
}

struct Telemetry {
    u32 hitsApplied = 0;
    u8 lastElement = kElementNone;
    s32 lastConversion = 0;
    s32 lastAppliedDamage = 0;
    f32 lastDamageRateDelta = 0.0f;
    bool lastAbsorbed = false;
};

Telemetry getTelemetry();
void resetTelemetry();

} // namespace cf::elemental_auto
