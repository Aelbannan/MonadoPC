#pragma once

// The keyboard and gamepad controls.
//
// MONADO_CONTROLLER=classic (default) or nunchuk selects what the game sees.
//
// MONADO_INPUT_SCRIPT=<frame>:<button>[:<frames held>],... presses buttons by itself, for
// unattended tests, e.g. "700:a,900:down,960:a:10". The buttons are the ones of the
// Classic Controller: a b x y plus minus home l r zl zr up down left right.

#include <cstdint>
#include <string>
#include <vector>

namespace monado {
namespace input_aurora {

// After WPADInit.
void init();
// Once a frame, before the events are handled.
void update(uint32_t frame);

// Whether the first player has this key (an SDL_Scancode) for something in the game.
bool isFirstPlayersKey(int scancode);
// Whether all keys belong to the second player.
bool isKeyboardLent();

// Input for test_rpc, on top of what the devices report.
struct Override {
    std::vector<std::string> buttons; // named as in MONADO_INPUT_SCRIPT
    float leftStick[2] = {0.0f, 0.0f}; // x to the right and y up, from -1 to 1
    float rightStick[2] = {0.0f, 0.0f}; // only on the Classic Controller
    bool connected = true;             // only of the second player, whose controller is not plugged in at first
};
bool isButton(const std::string& name);
constexpr int kPlayers = 2;
// Of the player 0 or 1. Held from the next update() on, until this is called again. Null for no input;
// the controller stays as it is then.
void setOverride(int player, const Override* input);

} // namespace input_aurora
} // namespace monado
