#pragma once

#include "monolib/scn/DepthView.hpp"

namespace ml {

// Blends the jagged edges of what is drawn so far. Only of a host, null without one. It decides by the settings
// whether there is anything to do.
inline void (*gpHostAntiAlias)(const DepthView& view) = nullptr;

} // namespace ml
