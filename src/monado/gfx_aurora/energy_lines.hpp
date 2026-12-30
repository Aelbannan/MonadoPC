#pragma once

// The glow around the lines of energy on Mechon with a face. The lines themselves are drawn brighter by Aurora, which also
// leaves their light in the buffer for the normals (AURORA_LIGHT_GLOWING_LINES). Only for the files that see its headers.

#include "normalized_view.hpp"

namespace monado {
namespace energy_lines {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// Before anything transparent is drawn, over what the current pass has drawn so far.
void draw(const host::NormalizedView& view);

} // namespace energy_lines
} // namespace monado
