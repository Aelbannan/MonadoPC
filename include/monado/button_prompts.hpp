#pragma once

// What the host tells the game about the pictures of buttons. For both sides: only needs the standard library.
// See src/monado/gfx_aurora/button_prompts.hpp.

#include <atomic>

namespace monado {

// Whether the pictures of the Wii's buttons are replaced by others at the moment.
inline std::atomic<bool> gButtonsReplaced{false};

} // namespace monado
