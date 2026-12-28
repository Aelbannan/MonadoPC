#pragma once

// Shadows from two depth maps of the scenery, seen from the light. See monolib/scn/CharacterShadows.hpp. Only for the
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

// What GX draws after these goes into the near and then the far shadow map, unless they return false. `scene` has the
// depth buffer of what is drawn so far. Without beginFar() the last far map with that
// number stays.
bool beginNear(const aurora::gfx::ResolvedTargets& scene);
bool beginFar();
// Darkens what was drawn before beginNear(). Returns whether there is a far map that can stay.
bool end(const host::NormalizedView& picture, const SceneryShadowView& view);

} // namespace scenery_shadows
} // namespace monado
