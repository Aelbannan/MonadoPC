#pragma once

// The keyboard and gamepad controls.
//
// MONADO_CONTROLLER=classic (default) or nunchuk selects what the game sees.
//
// MONADO_INPUT_SCRIPT=<frame>:<button>[:<frames held>],... presses buttons by itself, for
// unattended tests, e.g. "700:a,900:down,960:a:10". The buttons are the ones of the
// Classic Controller: a b x y plus minus home l r zl zr up down left right.

#include <cstdint>

namespace monado {
namespace input_aurora {

// After WPADInit.
void init();
// Once a frame, before the events are handled.
void update(uint32_t frame);

} // namespace input_aurora
} // namespace monado
