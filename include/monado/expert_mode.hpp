#pragma once

// The rules of Expert Mode, without anything of the game: EXP of quests, places and achievements goes into a reserve, and
// a character's level can be lowered, which gives the EXP back to the reserve, and raised again with it.

#include <array>
#include <cstddef>
#include <cstdint>

namespace monado {
namespace expert_mode {

constexpr int kMaxCharacters = 14; // rows of CtrlObjectParamWork::entries
constexpr int kMaxLevel = 99;
// Everything that a character can have had goes in: that of all levels, and what comes after the last one.
constexpr uint32_t kMaxReserve = 999999999;

struct Character {
    uint32_t reserve = 0;
    // The highest level so far, while the character is below it. 0: they are not. A level gives its affinity coin once.
    uint8_t highestLevel = 0;
};

using State = std::array<Character, kMaxCharacters>;

inline bool isEmpty(const Character& character) { return character.reserve == 0 && character.highestLevel == 0; }

inline bool isEmpty(const State& state) {
    for (const Character& character : state) {
        if (!isEmpty(character)) {
            return false;
        }
    }
    return true;
}

inline void addReserve(Character& character, uint32_t exp) {
    const uint64_t sum = static_cast<uint64_t>(character.reserve) + exp;
    character.reserve = static_cast<uint32_t>(sum < kMaxReserve ? sum : kMaxReserve);
}

// The EXP from one level to the next one, by the next one, like the column level_exp.
using LevelExp = std::array<uint32_t, kMaxLevel + 1>;

// All EXP that it takes to get from the first level to this one.
inline uint32_t getExpUpTo(const LevelExp& table, int level) {
    uint32_t sum = 0;
    for (int i = 2; i <= level && i <= kMaxLevel; i++) {
        sum += table[i];
    }
    return sum;
}

struct Progress {
    int level = 1;
    uint32_t exp = 0; // since that level
};

// What `progress` and `reserve` would be at the level `target`. False, and nothing changes, if the EXP is not enough.
// Lowering also puts what counted for the next level into the reserve, which would otherwise raise the level at once.
inline bool moveTo(const LevelExp& table, int target, Progress& progress, uint32_t& reserve) {
    if (target < 1 || target > kMaxLevel) {
        return false;
    }
    if (target == progress.level) {
        return true;
    }
    const uint32_t from = getExpUpTo(table, progress.level), to = getExpUpTo(table, target);
    uint64_t available = static_cast<uint64_t>(reserve) + progress.exp;
    if (target < progress.level) {
        available += from - to;
    } else {
        if (available < to - from) {
            return false;
        }
        available -= to - from;
    }
    reserve = static_cast<uint32_t>(available < kMaxReserve ? available : kMaxReserve);
    progress = {target, 0};
    return true;
}

// The character leaves this level downwards.
inline void noteLowered(Character& character, int fromLevel) {
    if (fromLevel > character.highestLevel) {
        character.highestLevel = static_cast<uint8_t>(fromLevel);
    }
}

// The character has reached a level, by fighting or with the reserve. Whether it is a new one, which gives a coin.
inline bool noteReached(Character& character, int level) {
    if (level < character.highestLevel) {
        return false;
    }
    const bool isNew = level > character.highestLevel;
    character.highestLevel = 0;
    return isNew;
}

} // namespace expert_mode
} // namespace monado
