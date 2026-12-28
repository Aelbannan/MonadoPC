#pragma once

// What the game tells the host about the lamps of a map. For both sides: only needs the standard library. See
// monolib/scn/SceneryLampHost.hpp.

#include <cstdint>

namespace monado {

// In the view space of the picture. The factors are those of GX: a lamp's light at a distance d is divided by
// distance[0] + distance[1] * d + distance[2] * d * d, and multiplied by the same sum over `angle` with the cosine of
// the angle to its direction.
struct Lamp {
    float position[3];
    float radius; // nothing further away gets any of its light
    float color[3];
    float direction[3];
    float distance[3];
    float angle[3];
};

struct LampView {
    float ambient[3]; // the light that the scenery is drawn with
    const Lamp* lamps;
    uint32_t count;
};

} // namespace monado
