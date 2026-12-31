#pragma once

// The rules of the Time Attack challenges, without anything of the game: what they consist of, and what a result is worth.
// Everything as in the Definitive Edition.

#include <array>
#include <cstddef>
#include <cstdint>

namespace monado {
namespace time_attack {

// From the worst to the best
enum class Rank { C, B, A, S };
constexpr int kRanks = 4;

inline const char* getRankName(Rank rank) {
    static const char* const names[kRanks] = {"C", "B", "A", "S"};
    return names[static_cast<int>(rank)];
}

// In the order of the results page
enum class Category { Time, Heals, ChainAttacks, ChainArts, VisionTags, Statuses, ChanceArts, Topples };
constexpr int kCategories = 8;

// Of each category: seconds, HP, or how many
using Result = std::array<uint32_t, kCategories>;

inline uint32_t& get(Result& result, Category category) { return result[static_cast<size_t>(category)]; }
inline uint32_t get(const Result& result, Category category) { return result[static_cast<size_t>(category)]; }

// What it takes for B, A and S. Of the time at most, of the others at least
struct Goal {
    uint32_t b, a, s;
};
using Goals = std::array<Goal, kCategories>;

// By rank, from C to S
constexpr uint32_t kPoints[kCategories][kRanks] = {
    {10, 100, 300, 600}, {0, 10, 20, 40}, {0, 20, 40, 80}, {0, 30, 50, 100},
    {0, 30, 50, 100},    {0, 10, 20, 40}, {0, 10, 20, 40}, {0, 30, 50, 100},
};
constexpr uint32_t kPointsForB = 100, kPointsForA = 300, kPointsForS = 600;

inline Rank getRank(const Goals& goals, Category category, uint32_t value) {
    const Goal& goal = goals[static_cast<size_t>(category)];
    if (category == Category::Time) {
        return value <= goal.s ? Rank::S : value <= goal.a ? Rank::A : value <= goal.b ? Rank::B : Rank::C;
    }
    return value >= goal.s ? Rank::S : value >= goal.a ? Rank::A : value >= goal.b ? Rank::B : Rank::C;
}

inline uint32_t getPoints(Category category, Rank rank) {
    return kPoints[static_cast<size_t>(category)][static_cast<int>(rank)];
}

inline uint32_t getTotalPoints(const Goals& goals, const Result& result) {
    uint32_t sum = 0;
    for (int i = 0; i < kCategories; i++) {
        const Category category = static_cast<Category>(i);
        sum += getPoints(category, getRank(goals, category, get(result, category)));
    }
    return sum;
}

// Never worse than the rank of the time: its points alone are enough for the same total rank.
inline Rank getTotalRank(const Goals& goals, const Result& result) {
    const uint32_t points = getTotalPoints(goals, result);
    return points >= kPointsForS ? Rank::S : points >= kPointsForA ? Rank::A : points >= kPointsForB ? Rank::B : Rank::C;
}

// Whole seconds: it only counts as over once it has passed
inline uint32_t getSeconds(uint32_t frames, uint32_t framesPerSecond) { return frames / framesPerSecond; }

struct Enemy {
    uint16_t row; // in the table of the enemies of the map (BTL_enelist)
    uint8_t level;
    uint32_t hp;
    int16_t strength, ether, agility;
    float scale;
    uint8_t physicalDefense, doubleAttack, counter; // in percent
    float delay; // seconds between two attacks
};

struct Place {
    float x, y, z;
};

constexpr int kMaxEnemies = 4;

struct Wave {
    Place place;
    int count;
    Enemy enemies[kMaxEnemies];
    bool isWaiting; // they only fight once they see somebody, or somebody attacks
};

struct Challenge {
    const wchar_t* name;
    int level; // recommended
    uint16_t map, area;
    Place start;
    float yaw; // in degrees
    int waveCount;
    const Wave* waves;
    Goals goals;
};

// Colony 9, at the Mechon Wreckage Site
constexpr Wave kHumbleBeginningsWaves[] = {
    {{-646.0f, 21.0f, -345.0f}, 4, {
        {12, 21, 4200, 160, 150, 40, 1.2f, 50, 10, 0, 2.2f}, // Colony Krabble
        {12, 21, 4200, 160, 150, 40, 1.2f, 50, 10, 0, 2.2f},
        {16, 22, 4800, 180, 170, 40, 1.3f, 25, 15, 0, 2.4f}, // Marble Krabble
        {16, 22, 4800, 180, 170, 40, 1.3f, 25, 15, 0, 2.4f},
    }, true},
    {{-665.0f, 21.0f, -350.0f}, 4, {
        {19, 22, 4600, 150, 150, 37, 0.7f, 0, 10, 0, 2.3f}, // Baby Armu
        {19, 22, 4600, 150, 150, 37, 0.7f, 0, 10, 0, 2.3f},
        {19, 22, 4600, 150, 150, 37, 0.7f, 0, 10, 0, 2.3f},
        {19, 23, 5600, 180, 180, 39, 0.8f, 0, 10, 0, 2.3f},
    }, false},
    {{-649.0f, 21.0f, -362.0f}, 3, {
        {3, 23, 5000, 160, 150, 36, 1.5f, 0, 0, 10, 1.8f}, // Knuckle Bunnit
        {4, 24, 5300, 200, 190, 36, 1.3f, 0, 0, 0, 2.0f}, // Wood Bunnit
        {6, 25, 6800, 170, 170, 35, 1.6f, 0, 10, 5, 2.1f}, // Junk Bunnit
    }, false},
};

constexpr Challenge kHumbleBeginnings = {
    L"Humble Beginnings", 20, 1, 1, {-655.0f, 21.0f, -350.0f}, 61.0f, 3, kHumbleBeginningsWaves,
    {{{240, 210, 190}, {500, 1500, 3000}, {1, 2, 3}, {2, 4, 7}, {3, 6, 10}, {20, 35, 50}, {2, 5, 12}, {1, 3, 6}}},
};

} // namespace time_attack
} // namespace monado
