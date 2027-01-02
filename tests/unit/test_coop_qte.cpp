#include "test_support.hpp"

#include "kyoshin/cf/CoopQteMath.hpp"

namespace {

using namespace cf::coop_qte;

void testCountParticipants() {
    CHECK(countParticipants(0x0) == 0);
    CHECK(countParticipants(0x1) == 1);
    CHECK(countParticipants(0x2) == 1);
    CHECK(countParticipants(0x3) == 2);
}

void testSplitBonus() {
    CHECK(splitBonus(100, 1) == 100);
    CHECK(splitBonus(100, 2) == 50);
    CHECK(splitBonus(50, 2) == 25);
    // Odd amounts floor so 2 * splitBonus(amount, 2) <= amount (never > 1x).
    CHECK(splitBonus(15, 2) == 7);
    CHECK(splitBonus(15, 2) * 2 <= 15);
    CHECK(splitBonus(0, 2) == 0);
}

void testBattleStartTension() {
    // Solo or separate fight (1 participant): full 1x vanilla values.
    CHECK(computeBattleStartTension(RESULT_BEST, 1) == 100);
    CHECK(computeBattleStartTension(RESULT_GOOD, 1) == 50);
    CHECK(computeBattleStartTension(RESULT_MISSED, 1) == 0);

    // Shared fight (2 participants): split so total across both players never exceeds 1x.
    const int32_t bestHalf = computeBattleStartTension(RESULT_BEST, 2);
    const int32_t goodHalf = computeBattleStartTension(RESULT_GOOD, 2);
    const int32_t missHalf = computeBattleStartTension(RESULT_MISSED, 2);
    CHECK(bestHalf == 50);
    CHECK(goodHalf == 25);
    CHECK(missHalf == 0);
    CHECK(bestHalf + bestHalf == 100);
    CHECK(goodHalf + goodHalf == 50);
    CHECK(bestHalf + goodHalf == 75);
    CHECK(bestHalf + missHalf == 50);
    CHECK(goodHalf + missHalf == 25);
}

void testSuddenCommuSingleAndSeparate() {
    // P1 alone (0x1): full 1x gauge (50/75) and affinity (10/30).
    {
        const int8_t best[2] = {RESULT_BEST, RESULT_MISSED};
        const int8_t good[2] = {RESULT_GOOD, RESULT_MISSED};
        const int8_t miss[2] = {RESULT_MISSED, RESULT_BEST}; // P2 ignored when not in mask
        CHECK(computeSuddenCommuReward(0x1, best, 50, 75) == 75);
        CHECK(computeSuddenCommuReward(0x1, good, 50, 75) == 50);
        CHECK(computeSuddenCommuReward(0x1, miss, 50, 75) == 0);
        CHECK(computeSuddenCommuReward(0x1, best, 10, 30) == 30);
        CHECK(computeSuddenCommuReward(0x1, good, 10, 30) == 10);
        CHECK(combineSuddenCommuOutcome(0x1, miss) == RESULT_MISSED);
    }

    // P2 alone in a separate fight (0x2): full 1x gauge (50/75) and affinity (10/30).
    {
        const int8_t best[2] = {RESULT_MISSED, RESULT_BEST};
        const int8_t good[2] = {RESULT_MISSED, RESULT_GOOD};
        const int8_t miss[2] = {RESULT_BEST, RESULT_MISSED}; // P1 ignored when not in mask
        CHECK(computeSuddenCommuReward(0x2, best, 50, 75) == 75);
        CHECK(computeSuddenCommuReward(0x2, good, 50, 75) == 50);
        CHECK(computeSuddenCommuReward(0x2, miss, 50, 75) == 0);
        CHECK(computeSuddenCommuReward(0x2, best, 10, 30) == 30);
        CHECK(computeSuddenCommuReward(0x2, good, 10, 30) == 10);
        CHECK(combineSuddenCommuOutcome(0x2, best) == RESULT_BEST);
        CHECK(combineSuddenCommuOutcome(0x2, miss) == RESULT_MISSED);
    }
}

void testSuddenCommuSharedFightSplit() {
    // Shared fight (0x3): combined reward never exceeds 1x (75 gauge / 30 affinity).
    {
        const int8_t bothBest[2] = {RESULT_BEST, RESULT_BEST};
        CHECK(computeSuddenCommuReward(0x3, bothBest, 50, 75) == 75);
        CHECK(computeSuddenCommuReward(0x3, bothBest, 10, 30) == 30);
        CHECK(computeSuccessRatio(0x3, bothBest) == 1.0f);
        CHECK(combineSuddenCommuOutcome(0x3, bothBest) == RESULT_BEST);
    }
    {
        const int8_t bothGood[2] = {RESULT_GOOD, RESULT_GOOD};
        CHECK(computeSuddenCommuReward(0x3, bothGood, 50, 75) == 50);
        CHECK(computeSuddenCommuReward(0x3, bothGood, 10, 30) == 10);
        CHECK(computeSuccessRatio(0x3, bothGood) == 1.0f);
        CHECK(combineSuddenCommuOutcome(0x3, bothGood) == RESULT_GOOD);
    }
    {
        const int8_t p1BestP2Good[2] = {RESULT_BEST, RESULT_GOOD};
        const int8_t p1GoodP2Best[2] = {RESULT_GOOD, RESULT_BEST};
        CHECK(computeSuddenCommuReward(0x3, p1BestP2Good, 50, 75) == 62);
        CHECK(computeSuddenCommuReward(0x3, p1GoodP2Best, 50, 75) == 62);
        CHECK(computeSuddenCommuReward(0x3, p1BestP2Good, 10, 30) == 20);
        CHECK(computeSuddenCommuReward(0x3, p1GoodP2Best, 10, 30) == 20);
        CHECK(computeSuccessRatio(0x3, p1BestP2Good) == 1.0f);
        CHECK(combineSuddenCommuOutcome(0x3, p1BestP2Good) == RESULT_BEST);
    }
    {
        const int8_t p1BestP2Miss[2] = {RESULT_BEST, RESULT_MISSED};
        const int8_t p1MissP2Best[2] = {RESULT_MISSED, RESULT_BEST};
        CHECK(computeSuddenCommuReward(0x3, p1BestP2Miss, 50, 75) == 37);
        CHECK(computeSuddenCommuReward(0x3, p1MissP2Best, 50, 75) == 37);
        CHECK(computeSuddenCommuReward(0x3, p1BestP2Miss, 10, 30) == 15);
        CHECK(computeSuddenCommuReward(0x3, p1MissP2Best, 10, 30) == 15);
        CHECK(computeSuccessRatio(0x3, p1BestP2Miss) == 0.5f);
        CHECK(computeSuccessRatio(0x3, p1MissP2Best) == 0.5f);
    }
    {
        const int8_t p1GoodP2Miss[2] = {RESULT_GOOD, RESULT_MISSED};
        CHECK(computeSuddenCommuReward(0x3, p1GoodP2Miss, 50, 75) == 25);
        CHECK(computeSuddenCommuReward(0x3, p1GoodP2Miss, 10, 30) == 5);
        CHECK(computeSuccessRatio(0x3, p1GoodP2Miss) == 0.5f);
    }
    {
        const int8_t bothMiss[2] = {RESULT_MISSED, RESULT_MISSED};
        CHECK(computeSuddenCommuReward(0x3, bothMiss, 50, 75) == 0);
        CHECK(computeSuddenCommuReward(0x3, bothMiss, 10, 30) == 0);
        CHECK(computeSuccessRatio(0x3, bothMiss) == 0.0f);
        CHECK(combineSuddenCommuOutcome(0x3, bothMiss) == RESULT_MISSED);
    }

    // Exhaustive invariant: across all 9 (r0, r1) pairs with skill bonuses,
    // shared reward never exceeds the single-player 1x bestValue.
    const int32_t goodWithSkill = 65;
    const int32_t bestWithSkill = 90;
    for (int r0 = RESULT_MISSED; r0 <= RESULT_BEST; ++r0) {
        for (int r1 = RESULT_MISSED; r1 <= RESULT_BEST; ++r1) {
            const int8_t pair[2] = {static_cast<int8_t>(r0), static_cast<int8_t>(r1)};
            const int32_t reward = computeSuddenCommuReward(0x3, pair, goodWithSkill, bestWithSkill);
            CHECK(reward >= 0);
            CHECK(reward <= bestWithSkill);
        }
    }
}

} // namespace

int main() {
    testCountParticipants();
    testSplitBonus();
    testBattleStartTension();
    testSuddenCommuSingleAndSeparate();
    testSuddenCommuSharedFightSplit();
    return test::finish("coop_qte");
}
