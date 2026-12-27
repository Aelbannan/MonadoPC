#pragma once

// Shadows from a depth map of the scenery, seen from the light. See monolib/scn/CharacterShadows.hpp. Only for the
// files that see Aurora's headers.

#include "../../../include/monado/shadow_view.hpp"
#include "normalized_view.hpp"

#include <aurora/gfx.hpp>

namespace monado {
namespace scenery_shadows {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// What GX draws after it goes into the shadow map, unless it returns false. `scene` has the depth buffer of what is
// drawn so far.
bool begin(const aurora::gfx::ResolvedTargets& scene);
// Darkens what was drawn before begin().
void end(const host::NormalizedView& picture, const SceneryShadowView& view);

} // namespace scenery_shadows
} // namespace monado
