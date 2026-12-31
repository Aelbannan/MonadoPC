// Elemental Imbue auto-attack gem selection, stacking, and split-damage math.

#include "kyoshin/cf/ElementalAutoAttack.hpp"
#include "test_support.hpp"

#include <cmath>
#include <string>

using namespace cf::elemental_auto;

namespace {

bool isNear(float a, float b, float eps = 0.0001f) {
    return std::fabs(a - b) <= eps;
}

GemIds sampleIds() {
    GemIds ids{};
    ids.fire = 201;
    ids.water = 202;
    ids.electric = 203;
    ids.ice = 204;
    ids.wind = 205;
    ids.earth = 206;
    return ids;
}

void testEmptyAndNonElementalGems() {
    const GemIds ids = sampleIds();
    const GemSlotView slots[3] = {
        {1, 50, 100},
        {42, 30, 50},
        {0, 0, 0},
    };
    const auto active = selectActiveElementalAuto(slots, 3, ids);
    CHECK(active.element == kElementNone);
    CHECK(active.conversionPercent == 0);

    const auto nullActive = selectActiveElementalAuto(nullptr, 0, ids);
    CHECK(nullActive.element == kElementNone);
    CHECK(nullActive.conversionPercent == 0);
}

void testAllSixElementsMapped() {
    const GemIds ids = sampleIds();
    const struct {
        u16 skillId;
        u8 expectedElem;
    } cases[6] = {
        {ids.fire, kElementFire},
        {ids.water, kElementWater},
        {ids.electric, kElementElectric},
        {ids.ice, kElementIce},
        {ids.wind, kElementWind},
        {ids.earth, kElementEarth},
    };

    for (const auto& c : cases) {
        const GemSlotView slot[1] = {{c.skillId, 55, 100}};
        const auto active = selectActiveElementalAuto(slot, 1, ids);
        CHECK_NOTE(active.element == c.expectedElem, "skill " + std::to_string(c.skillId));
        CHECK_NOTE(active.conversionPercent == 55, "skill " + std::to_string(c.skillId));
    }
}

void testStackingAndClamping() {
    const GemIds ids = sampleIds();
    const GemSlotView slots[3] = {
        {ids.fire, 55, 100},
        {ids.fire, 60, 100},
        {0, 0, 0},
    };
    const auto active = selectActiveElementalAuto(slots, 3, ids);
    CHECK(active.element == kElementFire);
    CHECK(active.conversionPercent == 100);
}

void testHighestValueAndSlotOrderTieBreak() {
    const GemIds ids = sampleIds();

    // Higher value wins regardless of slot order.
    {
        const GemSlotView slots[2] = {
            {ids.fire, 40, 100},
            {ids.ice, 75, 100},
        };
        const auto active = selectActiveElementalAuto(slots, 2, ids);
        CHECK(active.element == kElementIce);
        CHECK(active.conversionPercent == 75);
    }

    // Equal value ties break by earliest slot order.
    {
        const GemSlotView slots[3] = {
            {10, 50, 50},
            {ids.wind, 60, 100},
            {ids.earth, 60, 100},
        };
        const auto active = selectActiveElementalAuto(slots, 3, ids);
        CHECK(active.element == kElementWind);
        CHECK(active.conversionPercent == 60);
    }

    // Stacked element beats single higher gem.
    {
        const GemSlotView slots[3] = {
            {ids.water, 70, 100},
            {ids.electric, 45, 100},
            {ids.electric, 45, 100},
        };
        const auto active = selectActiveElementalAuto(slots, 3, ids);
        CHECK(active.element == kElementElectric);
        CHECK(active.conversionPercent == 90);
    }
}

void testZeroConversionMatchesVanilla() {
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Weak, 0);
        CHECK(isNear(r.baseDamage, 100.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(!r.absorbed);
    }
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Resist, ElementMatch::Weak, 0);
        CHECK(isNear(r.baseDamage, 50.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(!r.absorbed);
    }
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Weak, ElementMatch::Absorb, 0);
        CHECK(isNear(r.baseDamage, 100.0f));
        CHECK(isNear(r.damageRateDelta, 0.25f));
        CHECK(!r.absorbed);
    }
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Absorb, ElementMatch::Weak, 0);
        CHECK(isNear(r.baseDamage, -100.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(r.absorbed);
    }
}

void testFullConversionAndBonus() {
    // Neutral target: full conversion adds +25% bonus.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Neutral, 100);
        CHECK(isNear(r.baseDamage, 100.0f));
        CHECK(isNear(r.damageRateDelta, 0.25f));
        CHECK(!r.absorbed);
    }
    // Weak target: +25% weakness + 25% bonus = +50%.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Weak, 100);
        CHECK(isNear(r.baseDamage, 100.0f));
        CHECK(isNear(r.damageRateDelta, 0.50f));
        CHECK(!r.absorbed);
    }
    // Resisted target: 0.5x base damage, +25% bonus rate on the converted portion.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Resist, 100);
        CHECK(isNear(r.baseDamage, 50.0f));
        CHECK(isNear(r.damageRateDelta, 0.25f));
        CHECK(!r.absorbed);
    }
    // Absorbed target: full absorb, no bonus rate amplifying the heal.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Absorb, 100);
        CHECK(isNear(r.baseDamage, -100.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(r.absorbed);
    }
}

void testPartialConversionSplits() {
    // 50% neutral native (1.0) + 50% weak element (1.5): final = 1.25 -> 1.0x base, +0.25 rate.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Weak, 50);
        CHECK(isNear(r.baseDamage, 100.0f));
        CHECK(isNear(r.damageRateDelta, 0.25f));
        CHECK(isNear(r.baseDamage * (1.0f + r.damageRateDelta), 125.0f));
        CHECK(!r.absorbed);
    }
    // 50% neutral native (1.0) + 50% resisted element (0.5 * 1.25 = 0.625): final = 0.8125.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Resist, 50);
        CHECK(isNear(r.baseDamage, 75.0f));
        CHECK(isNear(r.baseDamage * (1.0f + r.damageRateDelta), 81.25f));
        CHECK(!r.absorbed);
    }
    // 50% resisted native (0.5) + 50% neutral element (1.25): final = 0.875.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Resist, ElementMatch::Neutral, 50);
        CHECK(isNear(r.baseDamage, 75.0f));
        CHECK(isNear(r.baseDamage * (1.0f + r.damageRateDelta), 87.5f));
        CHECK(!r.absorbed);
    }
    // 50% absorbed native (-1.0) + 50% weak element (+1.5): final = +0.25, not absorbed.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Absorb, ElementMatch::Weak, 50);
        CHECK(isNear(r.baseDamage * (1.0f + r.damageRateDelta), 25.0f));
        CHECK(!r.absorbed);
    }
    // 50% neutral native (1.0) + 50% absorbed element (-1.0): cancels out to 0.0, not absorbed.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Absorb, 50);
        CHECK(isNear(r.baseDamage, 0.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(!r.absorbed);
    }
    // 75% absorbed element (-1.0) + 25% neutral native (1.0): net -50% base, marked absorbed.
    {
        const auto r = applyElementalAutoSplit(100.0f, ElementMatch::Neutral, ElementMatch::Absorb, 75);
        CHECK(isNear(r.baseDamage, -50.0f));
        CHECK(isNear(r.damageRateDelta, 0.0f));
        CHECK(r.absorbed);
    }
}

} // namespace

int main() {
    testEmptyAndNonElementalGems();
    testAllSixElementsMapped();
    testStackingAndClamping();
    testHighestValueAndSlotOrderTieBreak();
    testZeroConversionMatchesVanilla();
    testFullConversionAndBonus();
    testPartialConversionSplits();
    return test::finish("test_elemental_auto_attack");
}
