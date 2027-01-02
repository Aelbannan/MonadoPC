#pragma once

#include <cstdint>

namespace cf {
namespace coop_qte {

// Matches CMenuZeal::Result values without pulling in menu/UI headers.
enum Result : int {
    RESULT_MISSED = 0,
    RESULT_GOOD = 1,
    RESULT_BEST = 2,
};

// Number of participating players in a bitmask (bit 0 = P1, bit 1 = P2).
inline int countParticipants(uint8_t promptMask) {
    int count = 0;
    if ((promptMask & 1u) != 0) ++count;
    if ((promptMask & 2u) != 0) ++count;
    return count;
}

// Splits a reward evenly across `participantCount` players so that
// participantCount * splitBonus(amount, participantCount) <= amount (never exceeds 1x).
// For participantCount <= 1, returns `amount` unchanged.
inline int32_t splitBonus(int32_t amount, int participantCount) {
    if (participantCount <= 1 || amount == 0) {
        return amount;
    }
    return amount / participantCount;
}

// Battle-Start Zeal base tension reward for one player's QTE press, split across
// `participantCount` players in a shared fight (1 = solo or separate fight, 2 = shared fight).
// Vanilla values: GOOD = 50, BEST = 100.
inline int32_t computeBattleStartTension(int result, int participantCount) {
    int32_t base = 0;
    if (result == RESULT_BEST) {
        base = 100;
    } else if (result == RESULT_GOOD) {
        base = 50;
    }
    return splitBonus(base, participantCount);
}

// Burst Affinity (CSuddenCommu) combined integer reward (party gauge or affinity)
// across all participating players in `promptMask`.
// - 1 participant (solo or separate fight): 1x (goodValue / bestValue / 0).
// - 2 participants (shared fight): average of both players' rewards, so total never
//   exceeds the single-player 1x maximum (both BEST = 1x bestValue, both GOOD = 1x goodValue,
//   one BEST + one MISS = 0.5x bestValue, one GOOD + one MISS = 0.5x goodValue).
inline int32_t computeSuddenCommuReward(uint8_t promptMask, const int8_t results[2],
                                        int32_t goodValue, int32_t bestValue) {
    const int count = countParticipants(promptMask);
    if (count <= 0) {
        return 0;
    }
    int32_t sum = 0;
    for (int p = 0; p < 2; ++p) {
        if ((promptMask & (1u << p)) == 0) continue;
        if (results[p] == RESULT_BEST) {
            sum += bestValue;
        } else if (results[p] == RESULT_GOOD) {
            sum += goodValue;
        }
    }
    return sum / count;
}

// Fraction of participating players who succeeded (GOOD or BEST), in [0.0f, 1.0f].
// Scales percentage-based rewards (e.g. SKILL_HEAL_ON_COMMU) so shared fights grant
// 1.0x when both succeed, 0.5x when one succeeds, and 0.0x when both miss.
inline float computeSuccessRatio(uint8_t promptMask, const int8_t results[2]) {
    const int count = countParticipants(promptMask);
    if (count <= 0) {
        return 0.0f;
    }
    int successes = 0;
    for (int p = 0; p < 2; ++p) {
        if ((promptMask & (1u << p)) == 0) continue;
        if (results[p] == RESULT_GOOD || results[p] == RESULT_BEST) {
            ++successes;
        }
    }
    return static_cast<float>(successes) / static_cast<float>(count);
}

// Combined outcome across participating players for CSuddenCommu state transitions:
// RESULT_BEST if any participant hit BEST, else RESULT_GOOD if any hit GOOD, else RESULT_MISSED.
inline int combineSuddenCommuOutcome(uint8_t promptMask, const int8_t results[2]) {
    int best = RESULT_MISSED;
    for (int p = 0; p < 2; ++p) {
        if ((promptMask & (1u << p)) == 0) continue;
        if (results[p] > best) {
            best = results[p];
        }
    }
    return best;
}

} // namespace coop_qte
} // namespace cf
