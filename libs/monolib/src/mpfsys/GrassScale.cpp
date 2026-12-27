// See GrassScale.hpp.
#include "monolib/mpfsys/GrassScale.hpp"

#include <cmath>

#include "monado/config.hpp"

namespace mpfsys {

GrassScale sGrassScale;

GrassScale getWantedGrassScale() {
    const monado::config::Config& config = monado::config::get();
    GrassScale scale;
    scale.density = config.grassDensity;
    scale.distance = config.grassDistance;
    return scale;
}

s32 GrassScale::scaleSide(s32 side) const {
    if (density == 1) {
        return side;
    }
    return static_cast<s32>(std::lround(side * std::sqrt(static_cast<f64>(density))));
}

u32 GrassScale::scaleSlotSize(u32 size) const {
    return size * density * distance * distance;
}

// Aurora aborts when a frame of the whole game has more than 16 MB of vertex arrays or 4 MB of indices (resources.hpp).
// So this stops at 32 times the Wii's 400 KB, of which one half is drawn in a frame: some 125000 billboards, which take
// 6.4 MB of arrays and 1.5 MB each of vertices and indices.
u32 GrassScale::scaleListSize(u32 size) const {
    const u32 factor = density * distance * distance;
    return size * (factor < 32 ? factor : 32);
}

} // namespace mpfsys
