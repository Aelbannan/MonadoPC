// The rules of chain attacks in Enhanced mode.

#include "kyoshin/cf/chain/ChainFuelRules.hpp"
#include "test_support.hpp"

#include <cmath>
#include <utility>
#include <vector>

namespace {

using namespace cf::chain_fuel;

// All that an art earns
s32 baseFuel(s32 tension, s32 affinity, s32 skills, bool isPerfect) {
    return forEachFuel({}, isPerfect, tension, affinity, skills, [](Source, s32) {});
}
s32 tacticalFuel(const Turn& turn) { return forEachFuel(turn, false, 0, 0, 0, [](Source, s32) {}) - kFlatFuel; }

bool isNear(f32 a, f32 b) { return std::abs(a - b) < 0.001f; }

// Hits of a chain in which every art earns the same. 40 stands for no end.
int countHits(s32 tension, s32 affinity, s32 skills, s32 tactical) {
    s32 gauge = kGaugeMax;
    int hits = 0;
    while (canGoOn(gauge) && hits < 40) {
        hits++;
        gauge = std::min(gauge - kBar + baseFuel(tension, affinity, skills, hits > 3) + tactical, kGaugeMax);
    }
    return hits;
}

void testBase() {
    CHECK(baseFuel(4, 2500, 2, true) == 73);
    CHECK(baseFuel(4, 2500, 2, false) == 53);
    CHECK(baseFuel(4, 5000, 2, false) == 53);
    CHECK(baseFuel(0, 0, 0, false) == 35);
    CHECK(baseFuel(2, 1250, 0, false) == 41);
    CHECK(baseFuel(0, -1, 0, false) == 35); // no affinity between the two
}

void testTactical() {
    CHECK(tacticalFuel({}) == 0);
    CHECK(tacticalFuel({.isHold = true}) == 10);
    CHECK(tacticalFuel({.combo = Combo::Topple}) == 15);
    CHECK(tacticalFuel({.isCondition = true}) == 15);
    CHECK(tacticalFuel({.isDebuff = true}) == 15);
    CHECK(tacticalFuel({.combo = Combo::Break, .isCondition = true, .isDebuff = true}) == 45);
}

// What the player has done comes first, and what earns nothing is not there
void testSources() {
    std::vector<std::pair<Source, s32>> sources;
    const auto add = [&](Source source, s32 points) { sources.push_back({source, points}); };
    const Turn turn = {.combo = Combo::Topple, .isCondition = true, .isDebuff = true};
    CHECK(forEachFuel(turn, true, 4, 5000, 2, add) == 118);
    CHECK((sources == std::vector<std::pair<Source, s32>>{{Source::Perfect, 20}, {Source::Topple, 15}, {Source::Condition, 15},
                                                          {Source::Debuff, 15}, {Source::Base, 35}, {Source::Tension, 5},
                                                          {Source::Affinity, 8}, {Source::Skill, 5}}));
    sources.clear();
    CHECK(forEachFuel({}, false, 0, 0, 0, add) == 35);
    CHECK((sources == std::vector<std::pair<Source, s32>>{{Source::Base, 35}}));
}

void testLength() {
    CHECK(countHits(1, 500, 0, 0) == 4); // early in the game
    CHECK(countHits(2, 2500, 0, 0) == 5);
    CHECK(countHits(4, 2500, 2, 0) == 6);
    CHECK(countHits(4, 2500, 2, 15) == 12); // even the best ends
    CHECK(countHits(4, 2500, 2, 30) == 40);
    CHECK(canGoOn(100) && !canGoOn(99));
    CHECK(gaugeAfterMiss(290) == 99 && gaugeAfterMiss(40) == 40);
}

void testLinks() {
    Link link;
    const f32 expected[] = {1.0f, 1.5f, 2.5f, 3.5f, 5.0f, 5.0f};
    for (f32 multiplier : expected) {
        link.add(COLOR_RED, false);
        CHECK(isNear(linkMultiplier(link.count), multiplier));
    }
    link.add(COLOR_BLUE, true); // pauses
    CHECK(link.count == 5 && link.color == COLOR_RED);
    link.add(COLOR_GREEN, false);
    CHECK(link.count == 1);
    link.add(COLOR_WHITE, false);
    link.add(COLOR_PURPLE, false); // over white to another color
    CHECK(link.count == 3);
    link.add(COLOR_BLUE, false); // with a blow it is a color like others
    CHECK(link.count == 1);

    CHECK(isSupportHold(COLOR_BLUE, false) && isSupportHold(COLOR_ORANGE, false));
    CHECK(!isSupportHold(COLOR_BLUE, true) && !isSupportHold(COLOR_PURPLE, false) && !isSupportHold(COLOR_WHITE, false));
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
    testBase();
    testTactical();
    testSources();
    testLength();
    testLinks();
    testPrompt();
    testCritGauge();
    return test::finish("chain_fuel");
}
