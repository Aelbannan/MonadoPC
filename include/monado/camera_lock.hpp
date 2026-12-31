#pragma once

// Enhanced mode locked camera state and pure math helpers (pitch tracking and temporary right-stick nudge).
// Persisted per player (P1 and P2 in coop/split-screen) in Enhanced saves (enhanced_save.hpp).

#include <algorithm>
#include <array>
#include <cmath>

namespace monado {
namespace camera_lock {

constexpr int kMaxPlayers = 2;

struct State {
    std::array<bool, kMaxPlayers> enabled = {false, false};

    bool operator==(const State& other) const { return enabled == other.enabled; }
    bool operator!=(const State& other) const { return !(*this == other); }
};

inline bool isEmpty(const State& state) { return !state.enabled[0] && !state.enabled[1]; }

// Temporary right-stick offset while locked onto an enemy.
constexpr float kMaxNudgeYaw = 0.96f;    // ~55 degrees
constexpr float kMaxNudgePitch = 0.52f;  // ~30 degrees
constexpr float kNudgeHoldFrames = 15.0f;
constexpr float kNudgeDecay = 0.88f;
constexpr float kNudgeEpsilon = 0.001f;

struct Nudge {
    float yaw = 0.0f;
    float pitch = 0.0f;
    float holdFrames = 0.0f;

    void reset() {
        yaw = 0.0f;
        pitch = 0.0f;
        holdFrames = 0.0f;
    }
};

inline void updateNudge(Nudge& nudge, float deltaYaw, float deltaPitch, float frameStep = 1.0f,
                        float recenterScale = 1.0f) {
    const float scale = std::clamp(recenterScale, 0.25f, 4.0f);
    if (std::fabs(deltaYaw) > 1e-6f || std::fabs(deltaPitch) > 1e-6f) {
        nudge.yaw = std::clamp(nudge.yaw + deltaYaw, -kMaxNudgeYaw, kMaxNudgeYaw);
        nudge.pitch = std::clamp(nudge.pitch + deltaPitch, -kMaxNudgePitch, kMaxNudgePitch);
        nudge.holdFrames = kNudgeHoldFrames / scale;
        return;
    }
    if (nudge.holdFrames > 0.0f) {
        nudge.holdFrames = std::max(0.0f, nudge.holdFrames - frameStep);
        return;
    }
    const float decay = std::pow(kNudgeDecay, std::max(frameStep, 0.0f) * scale);
    nudge.yaw *= decay;
    nudge.pitch *= decay;
    if (std::fabs(nudge.yaw) < kNudgeEpsilon) {
        nudge.yaw = 0.0f;
    }
    if (std::fabs(nudge.pitch) < kNudgeEpsilon) {
        nudge.pitch = 0.0f;
    }
}

// Desired camera pitch (radians) to frame an enemy at `targetDeltaY` above `lookat` and `targetHorizDist` away.
// Sign convention matches CfCamFollow: positive pitch raises the eye (looks down), negative pitch lowers it (looks up).
inline float computeLockedPitch(float defaultPitchRad, float targetDeltaY, float targetHorizDist, float minPitchRad,
                                float maxPitchRad) {
    const float dist = std::max(targetHorizDist, 1.0f);
    const float elev = std::atan2(targetDeltaY, dist);
    const float desired = defaultPitchRad - elev * 0.8f;
    return std::clamp(desired, minPitchRad, maxPitchRad);
}

} // namespace camera_lock
} // namespace monado
