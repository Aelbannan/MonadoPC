#pragma once

// Shadows from two depth maps of the characters, seen along the light from both sides. See
// monolib/scn/CharacterShadows.hpp. Only for the files that see Aurora's headers.

#include "../../../include/monado/shadow_view.hpp"
#include "normalized_view.hpp"

#include <aurora/gfx.hpp>

namespace monado {
namespace character_shadows {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// What GX draws after each of the two goes into a shadow map. Nothing else may follow if one returns false.
// `scene` has the depth buffer of what is drawn so far.
bool beginFar(aurora::gfx::ResolvedTargets scene);
bool beginNear();
// Darkens what was drawn before beginFar().
void end(const host::NormalizedView& picture, const ShadowView& view);

} // namespace character_shadows
} // namespace monado
