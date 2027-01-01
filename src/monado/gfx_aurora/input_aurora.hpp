#pragma once

// The keyboard and gamepad controls.
//
// MONADO_CONTROLLER=classic (default) or nunchuk selects what the game sees.
//
// MONADO_INPUT_SCRIPT=<frame>:<button>[:<frames held>],... presses buttons by itself, for
// unattended tests, e.g. "700:a,900:down,960:a:10". The buttons are the ones of the
// Classic Controller: a b x y plus minus home l r zl zr up down left right.

#include "../../../include/monado/config.hpp"

#include <cstdint>
#include <string>
#include <vector>

union SDL_Event;

namespace monado {
namespace input_aurora {

// After WPADInit.
void init();
// Once a frame, before the events are handled.
void update(uint32_t frame);
// Gives both players their devices. After the events of a frame, and before anything looks at them.
void updatePlayers();

// Whether the first player has this key (an SDL_Scancode) for something in the game.
bool isFirstPlayersKey(int scancode);
// Whether all keys belong to the second player.
bool isKeyboardLent();

// A second person joins in the settings window: somebody asks for it, and the device on which something is pressed next
// is theirs. Not the one that the first player has, unless they have another one too. It stays theirs until they leave,
// also while it is unplugged.
void startJoining();
void cancelJoining();
bool isJoining();
// Whether the button that has ended it, by joining or cancelling, is still down.
bool isJoiningButtonHeld();
// Somebody pressed something on the only device of the first player.
bool isJoiningRefused();
bool hasSecondPlayer();
void removeSecondPlayer();
// Of the player 0 or 1. Empty if there is none now.
std::string getDeviceName(int player);
// The Home button of a gamepad opens and closes the settings.
void noteEvent(const SDL_Event& event);

// Input for test_rpc, on top of what the devices report.
struct Override {
    std::vector<std::string> buttons; // named as in MONADO_INPUT_SCRIPT
    float leftStick[2] = {0.0f, 0.0f}; // x to the right and y up, from -1 to 1
    float rightStick[2] = {0.0f, 0.0f}; // only on the Classic Controller
    config::ButtonPrompts device = config::ButtonPrompts::Automatic; // whose buttons it has; Automatic for the real one
    bool connected = true;             // only of the second player, whose controller is not plugged in at first
};
bool isButton(const std::string& name);
constexpr int kPlayers = 2;
// Of the player 0 or 1. Held from the next update() on, until this is called again. Null for no input;
// the controller stays as it is then.
void setOverride(int player, const Override* input);
config::ButtonPrompts getOverriddenDevice(int player); // Automatic without one
// Releases all test_rpc overrides on client disconnect so normal input resumes untouched.
void clearOverrides();
// Applies any active test_rpc override synchronously to KPAD samples (bypasses 200Hz real-time timer).
// `samples` points to an array of `KPADStatus` (stride == sizeof(KPADStatus)), `capacity` is max entries.
// Returns the updated sample count.
int32_t applyOverrideToKpad(int32_t chan, void* samples, size_t stride, int32_t count, int32_t capacity);
// PC version: true while physical R3 (gamepad right-stick click, keyboard R, or script r3) is held for `chan`
// and diamond_arts is enabled. Applied by KPADReadEx after repeat-sample handling so s_lastSamples stays clean.
bool isPhysicalR3Held(int32_t chan);
// PC version: true while physical L3 (gamepad left-stick click, keyboard Left Ctrl, or script l3) is held for `chan`.
bool isPhysicalL3Held(int32_t chan);

} // namespace input_aurora
} // namespace monado
