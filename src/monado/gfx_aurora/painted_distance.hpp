#pragma once

// Haze over the scenery far away, like the paler and bluer distance in a painting. Only for the files that see
// Aurora's headers.

#include "../../../include/monado/distance_fog.hpp"
#include "normalized_view.hpp"

#include <aurora/gfx.hpp>

namespace monado {
namespace painted_distance {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// Over what the current pass has drawn so far, of which `scene` has the depth buffer.
void draw(const host::NormalizedView& view, const aurora::gfx::ResolvedTargets& scene, const DistanceFog& fog);

} // namespace painted_distance
} // namespace monado
