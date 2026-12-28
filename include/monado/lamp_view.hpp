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
    const void* row;   // which lamp it is, the same in every frame
    float place[3];    // its position in the world
    bool isFixed;      // never moves
    float shadow;      // how much of its shadows there is, 0 to 1
    uint32_t slot;     // of its shadow maps, while `shadow` is not 0
    uint32_t characterFaces; // a bit for each face that has characters in this frame
};

// The scenery around a lamp, as it sees it: six square maps, each for a direction. Face 2 * i looks along the axis i of
// the world, face 2 * i + 1 against it. See makeLampFace in SceneryLamps.cpp.
constexpr uint32_t LAMP_SHADOW_SLOTS = 1;
constexpr uint32_t LAMP_FACES = 6;
// The scenery is in the first six layers of a slot, the characters in the ones after them.
constexpr uint32_t LAMP_LAYERS = 2 * LAMP_FACES;
constexpr uint32_t LAMP_FACE_SIZE = 512; // pixels in each direction

struct LampView {
    float ambient[3]; // the light that the scenery is drawn with
    const Lamp* lamps;
    uint32_t count;
    float toWorld[3][3];     // turns directions
    float faceProjection[3]; // [0][0] and [1][1], [2][2], [2][3] of the shadow maps
};

} // namespace monado
