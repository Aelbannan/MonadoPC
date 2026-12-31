#include "kyoshin/cf/CameraLock.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CtrlPc.hpp"
#include "monado/profiles.hpp"
#include "monolib/core/CPadManager.hpp"

namespace cf {
namespace camera_lock {
namespace {

monado::camera_lock::State sState{};
bool sTracking[monado::camera_lock::kMaxPlayers] = {false, false};
bool sR3Consumed[monado::camera_lock::kMaxPlayers] = {false, false};
bool sTargetsConsumed[monado::camera_lock::kMaxPlayers] = {false, false};

bool isValidPlayer(int player) { return player >= 0 && player < monado::camera_lock::kMaxPlayers; }

u32 getBothTargetsMask() {
    if (!CfGameManager::isClassicController(-1)) {
        return 0;
    }
    return getPadConfigEntry(BUTTON_TARGET);
}

} // namespace

bool isAvailable() { return monado::profiles::isEnhanced() && CfGameManager::isClassicController(-1); }

bool isEnabled(int player) { return isAvailable() && isValidPlayer(player) && sState.enabled[player]; }

bool toggle(int player) {
    if (!isAvailable() || !isValidPlayer(player)) {
        return false;
    }
    sState.enabled[player] = !sState.enabled[player];
    if (!sState.enabled[player]) {
        sTracking[player] = false;
    }
    return sState.enabled[player];
}

bool aimsOnJoin(int player) { return !isAvailable() || isEnabled(player); }

const monado::camera_lock::State& getState() { return sState; }

void setState(const monado::camera_lock::State& state) {
    sState = state;
    for (int i = 0; i < monado::camera_lock::kMaxPlayers; ++i) {
        sTracking[i] = false;
        sR3Consumed[i] = false;
        sTargetsConsumed[i] = false;
    }
}

void reset() { setState({}); }

bool isTracking(int player) { return isEnabled(player) && isValidPlayer(player) && sTracking[player]; }

void setTracking(int player, bool tracking) {
    if (isValidPlayer(player)) {
        sTracking[player] = tracking && isEnabled(player);
    }
}

bool isToggleChordHeld(const CPad* pad) {
    if (!isAvailable() || pad == nullptr) {
        return false;
    }
    const u32 mask = getBothTargetsMask();
    return mask != 0 && (pad->mHeldButtonFlags & mask) == mask;
}

bool isToggleChordPressed(const CPad* pad) {
    return isToggleChordHeld(pad) && (pad->mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_R3) != 0;
}

void updateChordLatches(int player, const CPad* pad) {
    if (!isValidPlayer(player) || pad == nullptr) {
        return;
    }
    const u32 active = pad->mHeldButtonFlags | pad->mReleasedButtonFlags | pad->mShortPressButtonFlags;
    if (sR3Consumed[player] && (active & PAD_INPUT_FLAG_CLASSIC_R3) == 0) {
        sR3Consumed[player] = false;
    }
    const u32 targetMask = getBothTargetsMask();
    if (sTargetsConsumed[player] && (targetMask == 0 || (active & targetMask) == 0)) {
        sTargetsConsumed[player] = false;
    }
}

void consumeChord(int player) {
    if (!isValidPlayer(player)) {
        return;
    }
    sR3Consumed[player] = true;
    sTargetsConsumed[player] = true;
}

bool isR3Suppressed(int player, const CPad* pad) {
    if (!isAvailable() || !isValidPlayer(player) || pad == nullptr) {
        return false;
    }
    return sR3Consumed[player] || (isToggleChordHeld(pad) && (pad->mHeldButtonFlags & PAD_INPUT_FLAG_CLASSIC_R3) != 0);
}

bool isTargetButtonsSuppressed(int player, const CPad* pad) {
    if (!isAvailable() || !isValidPlayer(player) || pad == nullptr) {
        return false;
    }
    return sTargetsConsumed[player] || isToggleChordHeld(pad);
}

} // namespace camera_lock
} // namespace cf
