#pragma once

// How an attack does a part of its damage with another element, for the Imbue gems (GemRegistry.hpp).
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

constexpr s32 kMaxConversionPercent = 100;
constexpr f32 kConvertedDamageBonus = 0.25f; // +25% damage bonus on the converted portion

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
