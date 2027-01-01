#pragma once

#include <algorithm>
#include <cstdint>

namespace cf::hitstop {

// Base simulation rate used for frame-count constants (30 fps).
constexpr float kBaseFps = 30.0f;

// Hitstop durations in 30fps frame units (exact integers avoid float32 1/30 rounding drift).
constexpr float kMeleeAutoFrames = 1.0f;        // 1f (~33.3 ms)
constexpr float kNormalArtFrames = 2.0f;        // 2f (~66.7 ms)
constexpr float kCritOrPositionalFrames = 3.0f; // 3f (~100.0 ms)
constexpr float kBreakToppleDazeFrames = 4.0f;  // 4f (~133.3 ms)

constexpr float kMeleeAutoSeconds = kMeleeAutoFrames / kBaseFps;
constexpr float kNormalArtSeconds = kNormalArtFrames / kBaseFps;
constexpr float kCritOrPositionalSeconds = kCritOrPositionalFrames / kBaseFps;
constexpr float kBreakToppleDazeSeconds = kBreakToppleDazeFrames / kBaseFps;

constexpr float kExpireEpsilonFrames = 1e-4f;

// Mirror of relevant CAttackParam::ArtsCond values so rules can be unit-tested standalone.
// Verified by static_assert in Hitstop.cpp against CAttackParam.
namespace arts_cond {
constexpr uint8_t kFront = 1;
constexpr uint8_t kSide = 2;
constexpr uint8_t kBack = 3;
constexpr uint8_t kSideArmoured = 25;
} // namespace arts_cond

inline bool isPositionalCondition(uint8_t spCond) {
    return spCond == arts_cond::kFront || spCond == arts_cond::kSide ||
           spCond == arts_cond::kBack || spCond == arts_cond::kSideArmoured;
}

struct HitQuery {
    bool isEnhanced = false;
    bool isPlayerControlled = false;
    bool inVisionOrEvent = false;
    bool inChainAttack = false;
    bool isCleanHit = false;
    bool isAutoAttack = false;
    bool isMeleeAuto = false;
    bool isDamagingArt = false;
    bool isCritical = false;
    bool isPositional = false;
    bool inflictedBreakToppleDaze = false;
    bool targetIsBossOrUnique = false;
};

struct HitstopDecision {
    float attackerFrames = 0.0f;
    float targetFrames = 0.0f;
};

inline HitstopDecision evaluateHitstop(const HitQuery& q) {
    HitstopDecision out{};
    if (!q.isEnhanced || !q.isPlayerControlled || q.inVisionOrEvent || q.inChainAttack || !q.isCleanHit) {
        return out;
    }

    // Ranged/ether auto-attacks (e.g. Sharla, Melia) do not trigger hitstop.
    if (q.isAutoAttack && !q.isMeleeAuto) {
        return out;
    }

    float frames = 0.0f;
    if (q.isAutoAttack && q.isMeleeAuto) {
        frames = kMeleeAutoFrames;
    }
    if (q.isDamagingArt) {
        frames = std::max(frames, kNormalArtFrames);
    }
    if (q.isCritical || q.isPositional) {
        frames = std::max(frames, kCritOrPositionalFrames);
    }
    if (q.inflictedBreakToppleDaze) {
        frames = std::max(frames, kBreakToppleDazeFrames);
    }

    if (frames <= 0.0f) {
        return out;
    }

    out.attackerFrames = frames;
    // Bosses and Unique Monsters only freeze on Break / Topple / Daze.
    if (q.targetIsBossOrUnique && !q.inflictedBreakToppleDaze) {
        out.targetFrames = 0.0f;
    } else {
        out.targetFrames = frames;
    }
    return out;
}

// Cap overlapping hits (e.g. AoE hitting multiple enemies on one frame) to the strongest hit
// rather than stacking durations additively.
inline float mergeDuration(float currentRemaining, float incomingDuration) {
    return std::max(currentRemaining, incomingDuration);
}

// Advance a remaining frame counter by frameDelta (1.0f per 30fps logic tick).
// Clamps tiny float rounding residuals to 0 so 1f/2f/3f/4f expire on exact tick boundaries.
inline float advanceRemainingFrames(float currentRemaining, float frameDelta) {
    if (currentRemaining <= 0.0f) {
        return 0.0f;
    }
    if (frameDelta <= 0.0f) {
        return currentRemaining;
    }
    const float next = currentRemaining - frameDelta;
    return next <= kExpireEpsilonFrames ? 0.0f : next;
}

} // namespace cf::hitstop
