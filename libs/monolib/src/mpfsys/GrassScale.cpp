// See GrassScale.hpp.
#include "monolib/mpfsys/GrassScale.hpp"

#include <cmath>

#include "monado/config.hpp"

namespace mpfsys {

GrassScale sGrassScale;

GrassScale getWantedGrassScale() {
    GrassScale scale;
    scale.density = monado::config::getGrassDensity();
    scale.distance = monado::config::getGrassDistance();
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

// Aurora aborts when a frame of the whole game does not fit in its buffers (resources.hpp). getDrawBufferScale asks for
// larger ones, but most cards allow only four times 16 MB of vertex arrays and 4 MB of indices. So this stops at 48 times
// the Wii's 400 KB, of which one half is drawn in a frame, and in a split screen in each picture: some 190000 billboards,
// which take 9.6 MB of arrays and 2.3 MB each of vertices and indices. Gaur Plain needs 27 times at the highest settings.
u32 GrassScale::scaleListSize(u32 size) const {
    const u32 factor = density * distance * distance;
    return size * (factor < 48 ? factor : 48);
}

} // namespace mpfsys
