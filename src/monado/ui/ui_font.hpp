#pragma once

#include <cstdint>
#include <span>

namespace monado::ui {

// Embedded TeX Gyre Heros Regular font (the typeface used to redraw the HD UI font).
std::span<const uint8_t> getUiFontData();

} // namespace monado::ui
