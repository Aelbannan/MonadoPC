#pragma once

// The game's own fog, for painted_distance. For both sides: only needs the standard library. See
// monolib/scn/PaintedDistance.hpp.

namespace monado {

struct DistanceFog {
    float color[3]; // from 0 to 1
    float start, end; // in units of the game
    int type; // GXFogType
};

} // namespace monado
