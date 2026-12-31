#pragma once

#include <types.h>

#include "monado/camera_lock.hpp"

struct CPad;

namespace cf {

// PC version (Enhanced mode): per-player toggleable locked camera that tracks the targeted enemy
// in and out of battle, with pitch tracking and temporary right-stick nudge.
namespace camera_lock {

// True when Enhanced mode is active and the current controller supports the toggle chord (Classic Controller).
bool isAvailable();

bool isEnabled(int player);
bool toggle(int player);

// Vanilla always aims at the target when joining battle; Enhanced only does so when locked (or when unavailable, e.g. Nunchuk).
bool aimsOnJoin(int player);

const monado::camera_lock::State& getState();
void setState(const monado::camera_lock::State& state);
void reset();

// Whether the player's locked camera is actively tracking an enemy right now (for the HUD indicator).
bool isTracking(int player);
void setTracking(int player, bool tracking);

// Button chord: both targeting buttons held + R3 pressed (Classic Controller, both Standard and Diamond Arts).
bool isToggleChordHeld(const CPad* pad);
bool isToggleChordPressed(const CPad* pad);

// Per-player latches so a toggle press consumes R3 and both targeting buttons until released.
void updateChordLatches(int player, const CPad* pad);
void consumeChord(int player);
bool isR3Suppressed(int player, const CPad* pad);
bool isTargetButtonsSuppressed(int player, const CPad* pad);

} // namespace camera_lock
} // namespace cf
