#pragma once

// PC version: all gems that Enhanced mode adds. One entry in kGems is a gem: its text, its values, and what it does in
// battle. EnhancedBdat.cpp makes the rows of BTL_skilllist from them, and crystals of the same element can have them.
//
// To add a gem: a number at the end of GemId, an entry at the end of kGems, and if no effect here does what it should, a
// function for a hook (BattleHooks.hpp). tests/unit/test_gem_registry.cpp has the list of the numbers, too.
//
// Without the game's headers, for the unit tests.

#include "kyoshin/cf/BattleHooks.hpp"
#include "kyoshin/cf/ElementalAutoAttack.hpp"

#include <algorithm>
#include <cstddef>
#include <types.h>
#include <vector>

namespace cf::gems {

// Rows of BTL_skilllist. Gems and crystals in a save have these numbers, so one that has been released never changes, and
// that of a gem that is gone is not used again.
//
// The game's own skills are below. The functions of the items sort skills into groups by their number, and know none
// above 400 (getSkillIdGroup).
enum class GemId : u16 {
    None = 0,
    CancelPower = 201,
    CancelRecast = 202,
    CancelGauge = 203,
    PhysicalCancel = 204,
    EtherCancel = 205,
    FireImbue = 206,
    WaterImbue = 207,
    ElectricImbue = 208,
    IceImbue = 209,
    WindImbue = 210,
    EarthImbue = 211,
    BlueChain = 212,
    OrangeChain = 213,
};

constexpr u16 kFirstId = 201;
constexpr u16 kLastPossibleId = 400;
constexpr size_t kRankCount = 6; // E, D, C, B, A, S

// Column rvs_type: how menus write the value.
enum class ValueFormat : u8 { Number = 1, Percent = 3 };

struct GemSpec {
    GemId id;
    const char* name;
    const char* caption; // $1 is the value
    u8 element;          // cf::Element: its colour, and the crystals that can have it
    ValueFormat format;
    u16 maxValue; // of all that somebody wears together
    u8 lowest[kRankCount];
    u8 highest[kRankCount];
    battle_hooks::Hooks hooks;
};

// A gem that somebody wears.
struct WornGem {
    u16 skillId = 0;
    s32 value = 0;
};

namespace effects {

using namespace battle_hooks;

inline void cancelPowerDamage(DamageContext& context, const ActiveEffect& effect) {
    if (context.isTimedCancel) {
        context.rateBonus += 0.01f * static_cast<f32>(effect.value);
    }
}

inline void cancelPowerHeal(HealContext& context, const ActiveEffect& effect) {
    if (context.isTimedCancel) {
        context.rateBonus += 0.01f * static_cast<f32>(effect.value);
    }
}

inline void cancelRecast(TimedCancelContext& context, const ActiveEffect& effect) {
    context.recastPercent += effect.value;
}

inline void cancelGauge(TimedCancelContext& context, const ActiveEffect& effect) { context.gauge += effect.value; }

inline void physicalCancel(CancelLimitContext& context, const ActiveEffect& effect) {
    context.physicalArts += effect.value;
}

inline void etherCancel(CancelLimitContext& context, const ActiveEffect& effect) { context.etherArts += effect.value; }

inline void blueChain(ChainHoldContext& context, const ActiveEffect& effect) { context.blueArts += effect.value; }

inline void orangeChain(ChainHoldContext& context, const ActiveEffect& effect) { context.orangeArts += effect.value; }

// An auto-attack has one element beside its own: that with the highest percentage, or the first one worn.
inline void imbue(AttackElementContext& context, const ActiveEffect& effect) {
    if (!context.isAutoAttack) {
        return;
    }
    if (effect.value > context.percent || (effect.value == context.percent && effect.order < context.order)) {
        context.element = effect.element;
        context.percent = effect.value;
        context.order = effect.order;
    }
}

constexpr Hooks makeCancelPower() {
    Hooks hooks;
    hooks.modifyDamage = cancelPowerDamage;
    hooks.modifyHeal = cancelPowerHeal;
    return hooks;
}

constexpr Hooks makeTimedCancel(Hook<TimedCancelContext> function) {
    Hooks hooks;
    hooks.modifyTimedCancel = function;
    return hooks;
}

constexpr Hooks makeCancelLimit(Hook<CancelLimitContext> function) {
    Hooks hooks;
    hooks.modifyCancelLimits = function;
    return hooks;
}

constexpr Hooks makeChainHold(Hook<ChainHoldContext> function) {
    Hooks hooks;
    hooks.modifyChainHolds = function;
    return hooks;
}

constexpr Hooks makeImbue() {
    Hooks hooks;
    hooks.modifyAttackElement = imbue;
    return hooks;
}

} // namespace effects

constexpr GemSpec makeImbueGem(GemId id, const char* name, const char* caption, u8 element) {
    return {id, name, caption, element, ValueFormat::Percent, elemental_auto::kMaxConversionPercent,
            {20, 35, 50, 65, 80, 100}, {30, 45, 60, 75, 90, 100}, effects::makeImbue()};
}

// In the order of their numbers, which is also that of their effects.
inline constexpr GemSpec kGems[] = {
    {GemId::CancelPower, "Cancel Power", "Boosts damage and healing of timed art cancels by $1.",
     elemental_auto::kElementFire, ValueFormat::Percent, 50,
     {5, 10, 15, 20, 25, 30}, {8, 13, 18, 23, 28, 30}, effects::makeCancelPower()},
    {GemId::CancelRecast, "Cancel Recast", "Reduces art cooldown on timed art cancels by $1.",
     elemental_auto::kElementWind, ValueFormat::Percent, 35,
     {5, 8, 12, 16, 20, 25}, {7, 11, 15, 19, 23, 25}, effects::makeTimedCancel(effects::cancelRecast)},
    {GemId::CancelGauge, "Cancel Gauge", "Increases Talent and Party Gauge on timed cancels by $1.",
     elemental_auto::kElementWater, ValueFormat::Number, 25,
     {3, 5, 7, 10, 12, 15}, {4, 6, 9, 11, 14, 15}, effects::makeTimedCancel(effects::cancelGauge)},
    {GemId::PhysicalCancel, "Physical Cancel", "Allows chaining up to $1 consecutive Physical art cancels.",
     elemental_auto::kElementEarth, ValueFormat::Number, 4,
     {1, 1, 2, 2, 3, 4}, {1, 1, 2, 2, 3, 4}, effects::makeCancelLimit(effects::physicalCancel)},
    {GemId::EtherCancel, "Ether Cancel", "Allows chaining up to $1 consecutive Ether art cancels.",
     elemental_auto::kElementElectric, ValueFormat::Number, 4,
     {1, 1, 2, 2, 3, 4}, {1, 1, 2, 2, 3, 4}, effects::makeCancelLimit(effects::etherCancel)},
    makeImbueGem(GemId::FireImbue, "Fire Imbue",
                 "Converts $1 of auto-attack damage to Fire and boosts it by 25%.", elemental_auto::kElementFire),
    makeImbueGem(GemId::WaterImbue, "Water Imbue",
                 "Converts $1 of auto-attack damage to Water and boosts it by 25%.", elemental_auto::kElementWater),
    makeImbueGem(GemId::ElectricImbue, "Electric Imbue",
                 "Converts $1 of auto-attack damage to Electric and boosts it by 25%.", elemental_auto::kElementElectric),
    makeImbueGem(GemId::IceImbue, "Ice Imbue",
                 "Converts $1 of auto-attack damage to Ice and boosts it by 25%.", elemental_auto::kElementIce),
    makeImbueGem(GemId::WindImbue, "Wind Imbue",
                 "Converts $1 of auto-attack damage to Wind and boosts it by 25%.", elemental_auto::kElementWind),
    makeImbueGem(GemId::EarthImbue, "Earth Imbue",
                 "Converts $1 of auto-attack damage to Earth and boosts it by 25%.", elemental_auto::kElementEarth),
    {GemId::BlueChain, "Blue Chain", "Up to $1 blue support Arts per chain keep the multiplier.",
     elemental_auto::kElementWater, ValueFormat::Number, 3,
     {1, 1, 2, 2, 3, 3}, {1, 1, 2, 2, 3, 3}, effects::makeChainHold(effects::blueChain)},
    {GemId::OrangeChain, "Orange Chain", "Up to $1 orange support Arts per chain keep the multiplier.",
     elemental_auto::kElementFire, ValueFormat::Number, 3,
     {1, 1, 2, 2, 3, 3}, {1, 1, 2, 2, 3, 3}, effects::makeChainHold(effects::orangeChain)},
};

constexpr bool areIdsValid() {
    u16 previous = kFirstId - 1;
    for (const GemSpec& gem : kGems) {
        const u16 id = static_cast<u16>(gem.id);
        if (id <= previous || id > kLastPossibleId) {
            return false;
        }
        previous = id;
    }
    return true;
}
static_assert(areIdsValid(), "the numbers of the gems have to rise, without one twice, and stay in their range");

// Calls `function(gem, effect)` for every gem of the registry that is worn, in the order of the registry. The values of
// gems of the same kind are added up. There may be any number of gems.
template <typename Function>
void forEachWorn(const WornGem* worn, size_t count, Function&& function) {
    for (const GemSpec& gem : kGems) {
        battle_hooks::ActiveEffect effect;
        effect.element = gem.element;
        for (size_t i = 0; i < count; i++) {
            if (worn[i].skillId != static_cast<u16>(gem.id) || worn[i].value <= 0) {
                continue;
            }
            if (effect.value == 0) {
                effect.order = i;
            }
            effect.value += worn[i].value;
        }
        if (effect.value > 0) {
            effect.value = std::min<s32>(effect.value, gem.maxValue);
            function(gem, effect);
        }
    }
}

// Calls one hook of all gems that are worn.
template <typename Context>
void runHook(const WornGem* worn, size_t count, battle_hooks::Hook<Context> battle_hooks::Hooks::* hook, Context& context) {
    forEachWorn(worn, count, [&](const GemSpec& gem, const battle_hooks::ActiveEffect& effect) {
        if (gem.hooks.*hook != nullptr) {
            (gem.hooks.*hook)(context, effect);
        }
    });
}

// The gems that a crystal of this element can have.
inline std::vector<u16> getIdsOfElement(u8 element) {
    std::vector<u16> ids;
    for (const GemSpec& gem : kGems) {
        if (gem.element == element) {
            ids.push_back(static_cast<u16>(gem.id));
        }
    }
    return ids;
}

} // namespace cf::gems
