#pragma once

// PC version. Moves the nodes of the effects to where they are in a picture between two updates, like
// monolib/scn/DisplayMotion.hpp does for the models, which calls this.

#include <types.h>

namespace effect_motion {

// The place in the pool goes to a new node, which has nothing to do with the last one there.
void forget(s32 poolIndex);

// Once per update, while the models still are where the update left them.
void record();
// After the models were moved, and before they are put back.
void shift();
void restore();

} // namespace effect_motion
