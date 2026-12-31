// The scores of Time Attack.

#include "test_support.hpp"

#include "monado/time_attack.hpp"

namespace attack = monado::time_attack;
using attack::Category;
using attack::Rank;

namespace {

const attack::Goals& GOALS = attack::kHumbleBeginnings.goals;

void testRanks() {
    // The time is better the shorter it is, and the limit itself still counts
    CHECK(attack::getRank(GOALS, Category::Time, 0) == Rank::S);
    CHECK(attack::getRank(GOALS, Category::Time, 190) == Rank::S);
    CHECK(attack::getRank(GOALS, Category::Time, 191) == Rank::A);
    CHECK(attack::getRank(GOALS, Category::Time, 210) == Rank::A);
    CHECK(attack::getRank(GOALS, Category::Time, 240) == Rank::B);
    CHECK(attack::getRank(GOALS, Category::Time, 241) == Rank::C);

    // The others the other way round
    CHECK(attack::getRank(GOALS, Category::Topples, 0) == Rank::C);
    CHECK(attack::getRank(GOALS, Category::Topples, 1) == Rank::B);
    CHECK(attack::getRank(GOALS, Category::Topples, 3) == Rank::A);
    CHECK(attack::getRank(GOALS, Category::Topples, 5) == Rank::A);
    CHECK(attack::getRank(GOALS, Category::Topples, 6) == Rank::S);
    CHECK(attack::getRank(GOALS, Category::Heals, 2999) == Rank::A);
}

void testTotal() {
    attack::Result result{};
    attack::get(result, Category::Time) = 1000;
    CHECK(attack::getTotalPoints(GOALS, result) == 10);
    CHECK(attack::getTotalRank(GOALS, result) == Rank::C);

    // The time alone gives its own rank
    attack::get(result, Category::Time) = 240;
    CHECK(attack::getTotalRank(GOALS, result) == Rank::B);
    attack::get(result, Category::Time) = 210;
    CHECK(attack::getTotalRank(GOALS, result) == Rank::A);
    attack::get(result, Category::Time) = 190;
    CHECK(attack::getTotalRank(GOALS, result) == Rank::S);

    // Good fighting makes up for a slow time: 300 + 40 + 80 + 100 + 100 = 620, but not without the last of them
    result = {};
    attack::get(result, Category::Time) = 210;
    attack::get(result, Category::Heals) = 3000;
    attack::get(result, Category::ChainAttacks) = 3;
    attack::get(result, Category::ChainArts) = 7;
    CHECK(attack::getTotalPoints(GOALS, result) == 520);
    CHECK(attack::getTotalRank(GOALS, result) == Rank::A);
    attack::get(result, Category::Topples) = 6;
    CHECK(attack::getTotalPoints(GOALS, result) == 620);
    CHECK(attack::getTotalRank(GOALS, result) == Rank::S);

    // All of the best
    result = {190, 3000, 3, 7, 10, 50, 12, 6};
    CHECK(attack::getTotalPoints(GOALS, result) == 1100);
}

void testSeconds() {
    CHECK(attack::getSeconds(29, 30) == 0);
    CHECK(attack::getSeconds(30, 30) == 1);
    CHECK(attack::getSeconds(190 * 30 + 29, 30) == 190); // still S while the clock shows 3:10
}

// Goals in the wrong order would make a rank impossible
void testChallenges() {
    const attack::Challenge& challenge = attack::kHumbleBeginnings;
    for (int i = 0; i < attack::kCategories; i++) {
        const attack::Goal& goal = challenge.goals[static_cast<size_t>(i)];
        const bool isTime = static_cast<Category>(i) == Category::Time;
        CHECK(isTime ? goal.s < goal.a && goal.a < goal.b : goal.b < goal.a && goal.a < goal.s);
        for (int rank = 1; rank < attack::kRanks; rank++) {
            CHECK(attack::kPoints[i][rank] > attack::kPoints[i][rank - 1]);
        }
    }
    for (int i = 0; i < challenge.waveCount; i++) {
        const attack::Wave& wave = challenge.waves[i];
        CHECK(wave.count >= 1 && wave.count <= attack::kMaxEnemies);
        for (int j = 0; j < wave.count; j++) {
            CHECK(wave.enemies[j].row != 0 && wave.enemies[j].hp != 0 && wave.enemies[j].level != 0);
        }
    }
}

} // namespace

int main() {
    testRanks();
    testTotal();
    testSeconds();
    testChallenges();
    return test::finish("time_attack");
}
