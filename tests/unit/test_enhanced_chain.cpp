// The rules of chain attacks in Enhanced mode.

#include "kyoshin/cf/chain/EnhancedChainRules.hpp"
#include "test_support.hpp"

#include <cmath>
#include <utility>
#include <vector>

namespace {

using namespace cf::enhanced_chain;

using Rows = std::vector<std::pair<Source, s32>>;

s32 chance(const Turn& turn, s32 base, bool isPerfect, s32 rollCount, Rows* rows = nullptr) {
    return getRollChance(turn, base, isPerfect, rollCount, [&](Source source, s32 points) {
        if (rows != nullptr) rows->push_back({source, points});
    });
}

s32 gain(const Turn& turn, Rows* rows = nullptr) {
    return forEachGain(turn, [&](Source source, s32 points) {
        if (rows != nullptr) rows->push_back({source, points});
    });
}

bool isNear(f32 a, f32 b) { return std::abs(a - b) < 0.001f; }

void testChance() {
    CHECK(chance({}, 35, false, 0) == 35);
    CHECK(chance({}, 35, true, 0) == 55);
    CHECK(chance({.isLinked = true}, 35, false, 0) == 45);
    CHECK(chance({.isLinked = true, .combo = Combo::Topple}, 35, true, 0) == 75);
    // Once per art, whatever it does
    CHECK(chance({.isCondition = true, .isDebuff = true, .combo = Combo::Break}, 0, false, 0) == 10);
    CHECK(chance({.isCritical = true}, 35, false, 0) == 35);

    // 10 less for each roll before, also from more than 100
    CHECK(chance({}, 35, false, 1) == 25);
    CHECK(chance({}, 35, false, 14) == 0);
    CHECK(chance({}, 130, false, 0) == 100);
    CHECK(chance({}, 130, false, 3) == 100);
    CHECK(chance({}, 130, false, 7) == 60);

    Rows rows;
    chance({.isLinked = true, .isCondition = true, .isDebuff = true, .combo = Combo::Topple}, 35, true, 3, &rows);
    CHECK((rows == Rows{{Source::Perfect, 20}, {Source::Link, 10}, {Source::Topple, 10}, {Source::Length, -30}}));
    rows.clear();
    chance({.isDebuff = true}, 35, false, 0, &rows);
    CHECK((rows == Rows{{Source::Debuff, 10}}));
    for (const auto& [source, points] : rows) CHECK(isChance(source));
    CHECK(isChance(Source::Length) && !isChance(Source::GaugeArt) && !isChance(Source::Save));
}

void testGains() {
    CHECK(gain({}) == 10);
    CHECK(gain({.isSupport = true}) == 35);
    CHECK(gain({.isCritical = true}) == 20);
    CHECK(gain({.isDebuff = true, .combo = Combo::Topple}) == 10); // these raise the chance
    Rows rows;
    CHECK(gain({.isCritical = true, .isCondition = true}, &rows) == 40);
    CHECK((rows == Rows{{Source::Attack, 10}, {Source::Critical, 10}, {Source::Condition, 20}}));
}

void testSaveAndEnd() {
    CHECK(canSave(100, false) && !canSave(99, false) && !canSave(300, true));
    CHECK(gaugeAfterChain(80, true) == 80 && gaugeAfterChain(250, true) == 100);
    CHECK(gaugeAfterChain(250, false) == 0);
}

void testLinks() {
    const f32 expected[] = {1.0f, 1.0f, 2.0f, 3.0f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f, 7.0f, 7.5f, 8.0f, 8.0f};
    for (int count = 0; count < static_cast<int>(std::size(expected)); count++) {
        CHECK(isNear(linkMultiplier(count), expected[count]));
    }
    constexpr u8 kPurple = 2, kWhite = 8;
    CHECK(isSupportArt(kBlue, false) && isSupportArt(kOrange, false));
    CHECK(!isSupportArt(kBlue, true) && !isSupportArt(kPurple, false) && !isSupportArt(kWhite, false));
}

void testPrompt() {
    CHECK(isNear(promptSpeed(0), 1.0f) && isNear(promptSpeed(3), 1.6f));
    CHECK(isNear(promptSpeed(4), 1.7f) && isNear(promptSpeed(7), 2.0f));
    CHECK(isNear(promptSpeed(17), 3.0f) && isNear(promptSpeed(27), 4.0f));
}

void testCritGauge() {
    CritGauge gauge;
    CHECK(gauge.take(false));
    gauge.advance(0.9f);
    CHECK(!gauge.take(false));
    gauge.advance(0.2f);
    gauge.onArtsStart();
    CHECK(gauge.take(true));
    gauge.advance(5.0f);
    CHECK(!gauge.take(true)); // a later hit of the same art
    CHECK(gauge.take(false));
    gauge.advance(5.0f);
    gauge.onArtsStart();
    CHECK(gauge.take(true));
}

} // namespace

int main() {
    testChance();
    testGains();
    testSaveAndEnd();
    testLinks();
    testPrompt();
    testCritGauge();
    return test::finish("enhanced_chain");
}
