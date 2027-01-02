#pragma once

#include <types.h>

namespace cf {

class CfObjectActor;

namespace art_cancel_vfx {

// Spawns an expanding world-space cyan ring centered on the caster (Enhanced mode only).
void trigger(CfObjectActor* actor);

// Advances active rings by one frame and unregisters the render callback when idle.
void update();

// Clears all active rings and unregisters the render callback.
void reset();

} // namespace art_cancel_vfx
} // namespace cf
