#pragma once

namespace cf {

// PC version (Enhanced mode): L3 / Left Ctrl toggles field sprint outside battle
// (land, swimming, and climbing). Stacks additively with Quick Step / move-speed
// skills and automatically disables when the player stops moving or enters battle.
struct FieldSprint {
    static constexpr float kBonusSpeedRate = 0.35f;
    static constexpr float kMinMoveTilt = 0.1f;

    bool active = false;

    void reset() { active = false; }

    float update(bool enhanced, bool inBattle, bool canMove, float stickTilt, bool togglePressed, float baseSpeedRate) {
        if (!enhanced || inBattle || !canMove || stickTilt < kMinMoveTilt) {
            active = false;
            return baseSpeedRate;
        }
        if (togglePressed) {
            active = !active;
        }
        return active ? (baseSpeedRate + kBonusSpeedRate) : baseSpeedRate;
    }
};

} // namespace cf
