// The gems of Enhanced mode: their numbers, which are in saves, and what they do (GemRegistry.hpp, BattleHooks.hpp).

#include "kyoshin/cf/GemRegistry.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

using namespace cf::gems;
using namespace cf::battle_hooks;

namespace {

constexpr u8 kFire = 4, kWater = 5, kElectric = 6, kIce = 7, kWind = 8, kEarth = 9;

bool isNear(float a, float b) { return std::fabs(a - b) <= 0.0001f; }

WornGem wear(GemId id, s32 value) { return {static_cast<u16>(id), value}; }

template <typename Context>
Context run(const std::vector<WornGem>& worn, Hook<Context> Hooks::* hook, Context context = {}) {
    runHook(worn.data(), worn.size(), hook, context);
    return context;
}

// Written out a second time on purpose: whoever changes a number here breaks the saves of players.
void testNumbersOfSaves() {
    const struct {
        u16 id;
        const char* name;
        u8 element;
    } expected[] = {
        {201, "Cancel Power", kFire},     {202, "Cancel Recast", kWind},  {203, "Cancel Gauge", kWater},
        {204, "Physical Cancel", kEarth}, {205, "Ether Cancel", kElectric}, {206, "Fire Imbue", kFire},
        {207, "Water Imbue", kWater},     {208, "Electric Imbue", kElectric}, {209, "Ice Imbue", kIce},
        {210, "Wind Imbue", kWind},       {211, "Earth Imbue", kEarth},
        {212, "Blue Chain", kWater},      {213, "Orange Chain", kFire},
    };
    if (!CHECK(std::size(expected) == std::size(kGems))) {
        return;
    }
    for (size_t i = 0; i < std::size(kGems); i++) {
        CHECK_NOTE(static_cast<u16>(kGems[i].id) == expected[i].id, expected[i].name);
        CHECK_NOTE(std::strcmp(kGems[i].name, expected[i].name) == 0, expected[i].name);
        CHECK_NOTE(kGems[i].element == expected[i].element, expected[i].name);
    }
}

void testValues() {
    for (const GemSpec& gem : kGems) {
        CHECK_NOTE(std::strstr(gem.caption, "$1") != nullptr, gem.name);
        for (size_t rank = 0; rank < kRankCount; rank++) {
            const std::string note = std::string(gem.name) + ", rank " + std::to_string(rank);
            CHECK_NOTE(gem.lowest[rank] > 0 && gem.lowest[rank] <= gem.highest[rank], note);
            CHECK_NOTE(gem.highest[rank] <= gem.maxValue, note);
            CHECK_NOTE(rank == 0 || gem.lowest[rank] >= gem.lowest[rank - 1], note);
        }
        const Hooks& hooks = gem.hooks;
        CHECK_NOTE(hooks.modifyAttackElement || hooks.modifyDamage || hooks.modifyHeal || hooks.modifyCancelLimits ||
                       hooks.modifyTimedCancel || hooks.modifyChainHolds || hooks.onHit || hooks.onKill || hooks.onTick,
                   gem.name);
    }
}

void testCrystals() {
    CHECK((getIdsOfElement(kFire) == std::vector<u16>{201, 206, 213}));
    CHECK((getIdsOfElement(kIce) == std::vector<u16>{209}));
    CHECK(getIdsOfElement(0).empty());
}

void testCancelGems() {
    const std::vector<WornGem> worn = {wear(GemId::CancelPower, 30), wear(GemId::CancelRecast, 20),
                                       wear(GemId::CancelGauge, 10), wear(GemId::PhysicalCancel, 2),
                                       wear(GemId::EtherCancel, 3)};
    // Cancel Power adds to what is there, and only after a timed cancel
    DamageContext damage;
    damage.rateBonus = 0.1f;
    CHECK(isNear(run(worn, &Hooks::modifyDamage, damage).rateBonus, 0.1f));
    damage.isTimedCancel = true;
    CHECK(isNear(run(worn, &Hooks::modifyDamage, damage).rateBonus, 0.4f));
    HealContext heal;
    heal.rateBonus = 0.1f;
    CHECK(isNear(run(worn, &Hooks::modifyHeal, heal).rateBonus, 0.1f));
    heal.isTimedCancel = true;
    CHECK(isNear(run(worn, &Hooks::modifyHeal, heal).rateBonus, 0.4f));

    const auto cancel = run<TimedCancelContext>(worn, &Hooks::modifyTimedCancel);
    CHECK(cancel.recastPercent == 20);
    CHECK(cancel.gauge == 10);
    const auto limits = run<CancelLimitContext>(worn, &Hooks::modifyCancelLimits);
    CHECK(limits.physicalArts == 2);
    CHECK(limits.etherArts == 3);
}

void testChainGems() {
    const auto holds = run<ChainHoldContext>({wear(GemId::BlueChain, 2), wear(GemId::OrangeChain, 1)}, &Hooks::modifyChainHolds);
    CHECK(holds.blueArts == 2 && holds.orangeArts == 1);
    const auto capped = run<ChainHoldContext>({wear(GemId::BlueChain, 2), wear(GemId::BlueChain, 3)}, &Hooks::modifyChainHolds);
    CHECK(capped.blueArts == 3 && capped.orangeArts == 0);
}

void testStacking() {
    // Of the same kind together, to the maximum
    const auto cancel = run<TimedCancelContext>(
        {wear(GemId::CancelRecast, 15), wear(GemId::CancelRecast, 15)}, &Hooks::modifyTimedCancel);
    CHECK(cancel.recastPercent == 30);
    const auto capped = run<TimedCancelContext>(
        {wear(GemId::CancelRecast, 25), wear(GemId::CancelRecast, 25)}, &Hooks::modifyTimedCancel);
    CHECK(capped.recastPercent == 35);
    DamageContext damage;
    damage.isTimedCancel = true;
    CHECK(isNear(run({wear(GemId::CancelPower, 30), wear(GemId::CancelPower, 30)}, &Hooks::modifyDamage, damage).rateBonus, 0.5f));

    // More than the eight of the original game
    std::vector<WornGem> many(11, wear(GemId::CancelGauge, 1));
    many.push_back(wear(GemId::EtherCancel, 2));
    CHECK(run<TimedCancelContext>(many, &Hooks::modifyTimedCancel).gauge == 11);
    CHECK(run<CancelLimitContext>(many, &Hooks::modifyCancelLimits).etherArts == 2);
}

AttackElementContext getElement(const std::vector<WornGem>& worn, bool isAutoAttack = true) {
    AttackElementContext context;
    context.isAutoAttack = isAutoAttack;
    return run(worn, &Hooks::modifyAttackElement, context);
}

void testImbue() {
    CHECK(getElement({}).element == 0);
    CHECK(getElement({{1, 50}, {42, 30}, {0, 0}}).element == 0); // the game's own gems
    CHECK(getElement({wear(GemId::FireImbue, 50)}, false).element == 0); // an art

    const struct {
        GemId id;
        u8 element;
    } all[] = {{GemId::FireImbue, kFire}, {GemId::WaterImbue, kWater}, {GemId::ElectricImbue, kElectric},
               {GemId::IceImbue, kIce},   {GemId::WindImbue, kWind},   {GemId::EarthImbue, kEarth}};
    for (const auto& gem : all) {
        const auto one = getElement({wear(gem.id, 55)});
        CHECK_NOTE(one.element == gem.element && one.percent == 55, std::to_string(static_cast<int>(gem.id)));
    }

    const auto stacked = getElement({wear(GemId::FireImbue, 55), wear(GemId::FireImbue, 60)});
    CHECK(stacked.element == kFire && stacked.percent == 100);
    const auto highest = getElement({wear(GemId::FireImbue, 40), wear(GemId::IceImbue, 75)});
    CHECK(highest.element == kIce && highest.percent == 75);
    const auto two = getElement({wear(GemId::WaterImbue, 70), wear(GemId::ElectricImbue, 45), wear(GemId::ElectricImbue, 45)});
    CHECK(two.element == kElectric && two.percent == 90);
    // Between equals the first one worn counts, in either order of the registry
    CHECK(getElement({{10, 50}, wear(GemId::WindImbue, 60), wear(GemId::EarthImbue, 60)}).element == kWind);
    CHECK(getElement({{10, 50}, wear(GemId::EarthImbue, 60), wear(GemId::WindImbue, 60)}).element == kEarth);
}

void testReentry() {
    bool isRunning = false;
    {
        const ReentryGuard outer(isRunning);
        CHECK(outer.canRun());
        {
            const ReentryGuard inner(isRunning);
            CHECK(!inner.canRun());
        }
        const ReentryGuard second(isRunning); // the end of the inner one did not open it
        CHECK(!second.canRun());
    }
    const ReentryGuard later(isRunning);
    CHECK(later.canRun());
}

} // namespace

int main() {
    testNumbersOfSaves();
    testValues();
    testCrystals();
    testCancelGems();
    testChainGems();
    testStacking();
    testImbue();
    testReentry();
    return test::finish("test_gem_registry");
}
