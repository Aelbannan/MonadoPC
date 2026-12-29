#pragma once

// Makes parts of the picture softer: the grass far away, and what is behind the characters in a close-up. Only for the
// files that see Aurora's headers.

#include <aurora/gfx.hpp>

#include "normalized_view.hpp"

namespace monado {
namespace soft_picture {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// `scene` has the depth buffer and the picture. The alpha of that is where plants are, see plant_marks.hpp.
void drawFarGrass(const host::NormalizedView& view, const aurora::gfx::ResolvedTargets& scene);

// `strength` from 0 to 1. All that is closer than `sharpEnd`, in the units of the game, stays as it is.
void drawBackgroundBlur(const host::NormalizedView& view, const aurora::gfx::ResolvedTargets& scene, float sharpEnd,
                        float strength);

} // namespace soft_picture
} // namespace monado
