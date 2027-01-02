#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include "distance_fog.hpp"
#include "wall_map.hpp"

// What the game tells the host about the water of a map. For both sides: only needs the standard library. See
// monolib/scn/WaterHost.hpp.

namespace monado {

// The host repeats its waves after so many seconds, so the time can start again there.
constexpr float WATER_PERIOD = 8192.0f;

constexpr int WATER_SWIMMERS = 8;
constexpr int WATER_KINDS = 4;
constexpr int WATER_FALLS = 24;
constexpr int WATER_INFLOWS = 12;

// A corner of a triangle of the surface, in the world: `y` is the height of the water.
struct WaterPoint {
    float x, y, z;
    float added; // 1 for what is not in the game: only drawn where the ground is close below. Otherwise 0, or in rivers
                 // the distance to their edge in meters, as a negative number
    // As parts of 127: how far it falls there, in meters for each meter, if it is a river, the way it flows, along x and z,
    // and how fast, as a part of WaterView::current. All of a river has the same pace: that would tear its pattern apart. In
    // few bytes, as large rivers have many points
    int8_t steep, flow[2], pace;
};

// Where a waterfall lands: a line on the water, in the world. With a negative height, spray where a current hits a rock:
// `line` has the place and the way that it splashes, and `width` how strong it is, 0 to 1.
struct WaterFall {
    float line[4]; // x and z of both ends
    float width;   // to each side of it, in meters
    float level;   // of the water
    float height;  // from there to its top
    float seed;    // a whole number, another one for each
    float color[3]; // of the water where it lands, in white light
    float pace;     // of the river that runs down a low one, see WaterPoint
};

// Where a river runs into a lake: a part of the line between them, in the world. The lake turns into the river there. A map
// can have several of them, but only one kind of river with any.
struct WaterInflow {
    float line[4]; // x and z of both ends
    float level;
    float steep;   // see WaterPoint, but not in parts
    float flow[2]; // the way that the river flows there, along x and z, as long as its pace, see WaterPoint. 0 without a current
};

// How one kind of water looks, and which of the points it has. A map can have several, up to WATER_KINDS.
struct WaterView {
    uint32_t firstPoint, pointCount;
    float toView[3][4]; // from the world
    float eye[3];       // in the world
    float time;         // in seconds, below WATER_PERIOD
    float light[3];     // that the scenery is drawn with
    float shallow[3];   // the color of the water where the ground is close, in white light
    float deep[3];
    float murk;         // how fast the ground vanishes under it, 1 for clear water
    float grayness;     // 0 for water that turns turquoise where it is shallow, to 1 for that of gray rivers
    float skyTint;      // how much of the color of the water its reflection of the sky has, 0 to 1
    float mirror;       // how clear full reflections are, 0 for a faint wash to 1
    float glints;       // how bright the light on the waves is, 0 for none
    float level;        // the height of the surface that is closest to the camera
    bool isMirrored;    // that surface is the one of the mirrored picture
    float skyColor[3];  // that its reflection of the sky is multiplied with
    float surfRate;     // how many waves run up a beach in a second
    float surfReach;    // how high they run up, in meters. 0 for none of them
    float surfRun;      // how far at most, in meters along the ground. 0 for no end
    float floorEnd;     // how deep the ground is where it ends, in meters. 0 if it does not
    bool isRiver;       // its points have the distance to their edge, see WaterPoint
    float reflections;  // how much it mirrors, 0 to 1
    float dazzle;       // how bright and lively it is, with twinkling lights all over it, 0 to 1
    float wind;         // the way the waves run, as an angle from x to z
    // How fast it flows, in meters a second, and the angle of the first of the ways that the shader has patterns for. Which
    // way that is, each point knows
    float current[2];
    float stir;         // how rough the current makes it, with froth at walls. 0 for calm water
    double carried;     // how far its pattern has moved with that so far, in meters
    std::shared_ptr<const WallMap> walls; // null without froth at them
    float rain;         // 0 to 1
    float foam;         // how much of it is at the edges and around things, besides that of the surf, 0 to 1
    float toSun[3];
    float sunLight[3];  // 0 without a sun
    float swimmers[WATER_SWIMMERS][4]; // x and z, from 0 to 1 how much it swims, height of the feet
    int swimmerCount, fallCount, inflowCount;
    WaterInflow inflows[WATER_INFLOWS];
    WaterFall falls[WATER_FALLS];
    int fogType; // GXFogType
    float fogStart, fogEnd;
    float fogColor[3];
    const DistanceFog* hazeFog; // that the haze of painted_distance is made of, null without haze
};

// The scenery as the water mirrors it: seen from below the surface. The picture is mirrored from left to right, so that
// triangles keep their front.
struct WaterMirror {
    float toMirror[3][4];   // from the world to its view space
    float projection[4][4]; // cuts off what is below the surface. Not one of GX, which has no such planes
    float heightScale;      // its depth is 1 - heightScale * height over the surface / distance
};

// Conservative world-space AABB for a waterfall's mist or rock-spray puffs (matching getFallSize/vsMist/getSpray in
// water_shaders.hpp).
inline void getWaterFallMistBounds(const WaterFall& fall, float (&minPos)[3], float (&maxPos)[3]) {
    if (fall.height < 0.0f) {
        // Spray burst: fall.line[0..1] is origin, fall.line[2..3] is splash direction vector.
        const float dirLen = std::hypot(fall.line[2], fall.line[3]);
        const float strength = std::max(fall.width, 0.0f);
        const float padXZ = 1.4f * dirLen + 1.6f * std::max(dirLen, 1.0f) + 2.0f + 1.5f * strength;
        const float maxUp = (1.9f + 2.9f + 0.9f) * std::sqrt(strength) + 2.0f;
        const float maxH = 0.12f + maxUp * 1.05f + 1.5f * (0.6f + 0.6f * strength);
        minPos[0] = fall.line[0] - padXZ;
        maxPos[0] = fall.line[0] + padXZ;
        minPos[1] = fall.level - 2.0f;
        maxPos[1] = fall.level + maxH + 2.0f;
        minPos[2] = fall.line[1] - padXZ;
        maxPos[2] = fall.line[1] + padXZ;
        return;
    }
    const float tall = fall.height >= 1.0f ? 1.0f : 0.0f;
    const float baseSize = std::clamp(0.35f + fall.height / 90.0f, 0.4f, 1.6f) +
                           std::max(fall.height - 185.0f, 0.0f) / 25.0f;
    const float size = baseSize * (0.65f + 0.35f * tall);
    const float lineLen = std::hypot(fall.line[2] - fall.line[0], fall.line[3] - fall.line[1]);
    const float wide = std::clamp(lineLen / std::max(8.0f * size, 1e-4f), 1.0f, 2.2f);
    // Max drift (along + outward + sideways) + max puff radius from vsMist.
    const float maxRadius = std::max(7.0f, (3.4f + 0.5f * wide) * wide) * 1.25f * size;
    const float padXZ = 0.10f * lineLen + 0.60f * std::max(fall.width, 0.0f) + 9.5f * size + maxRadius + 4.0f;
    const float minX = std::min(fall.line[0], fall.line[2]);
    const float maxX = std::max(fall.line[0], fall.line[2]);
    const float minZ = std::min(fall.line[1], fall.line[3]);
    const float maxZ = std::max(fall.line[1], fall.line[3]);
    minPos[0] = minX - padXZ;
    maxPos[0] = maxX + padXZ;
    minPos[1] = fall.level - maxRadius - 2.0f;
    maxPos[1] = fall.level + std::max(fall.height, 10.5f * size) + maxRadius + 4.0f;
    minPos[2] = minZ - padXZ;
    maxPos[2] = maxZ + padXZ;
}

} // namespace monado
