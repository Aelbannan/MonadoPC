#pragma once

#include <nw4r/lyt/lyt_picture.h>

namespace art_cancel_mark {

// Procedural crisp cyan ring pane for the Arts HUD timed-cancel feedback.
nw4r::lyt::Picture* createRing(float size);

// Procedural soft cyan-white radial flash pane for the Arts HUD timed-cancel feedback.
nw4r::lyt::Picture* createFlash(float size);

} // namespace art_cancel_mark
