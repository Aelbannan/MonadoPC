#pragma once

#include <nw4r/math.h>

class CScnItemModelNw4r;

// For the matrices of a detailed face, after the bones that it shares with the head it is attached to have been copied
// from there. Hangs its own bones (lids, brows, lips, chin) on those, closes the lids when the head blinks, and moves the
// chin with the jaw of the head.
//
// The motions of the cutscenes have tracks for those bones. All other motions only have one for the jaw, and the eyes of
// the plain heads blink with pictures.
void poseDetailedFace(CScnItemModelNw4r* face, nw4r::math::MTX34* matrices);
