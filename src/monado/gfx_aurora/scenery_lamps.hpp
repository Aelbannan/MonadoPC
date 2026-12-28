#pragma once

// The light of the lamps on the scenery. See monolib/scn/SceneryLampHost.hpp. Only for the files that see Aurora's
// headers.

#include "../../../include/monado/lamp_view.hpp"
#include "normalized_view.hpp"

#include <aurora/gfx.hpp>

namespace monado {
namespace scenery_lamps {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// `scene` has the color and the depth of what is drawn so far.
void draw(const host::NormalizedView& picture, const aurora::gfx::ResolvedTargets& scene, const LampView& view);

// What GX draws between these goes into a shadow map, unless the first returns false.
bool beginShadow();
void endShadow(uint32_t layer);

} // namespace scenery_lamps
} // namespace monado
