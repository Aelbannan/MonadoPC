#pragma once

// What the game tells the host about the water of a map. For both sides: only needs the standard library. See
// monolib/scn/WaterHost.hpp.

namespace monado {

// The host repeats its waves after so many seconds, so the time can start again there.
constexpr float WATER_PERIOD = 8192.0f;

constexpr int WATER_RIPPLES = 40;
constexpr int WATER_SWIMMERS = 8;

// A corner of a triangle of the surface, in the world: `y` is the middle of the waves.
struct WaterPoint {
    float x, y, z;
    float added; // 1 for what is not in the game: only drawn where the ground is close below. Otherwise 0
};

struct WaterView {
    float toView[3][4]; // from the world
    float eye[3];       // in the world
    float time;         // in seconds, below WATER_PERIOD
    float pace;         // how fast the waves are, 1 for those of a real sea
    float light[3];     // that the scenery is drawn with
    float shallow[3];   // the color of the water where the ground is close, in white light
    float deep[3];
    float murk;         // how fast the ground vanishes under it, 1 for clear water
    float skyTint;      // how much of the color of the water its reflection of the sky has, 0 to 1
    float glints;       // how bright the light on the waves is, 0 for none
    float swell;        // how high the waves are, from the middle to the top, in meters
    float level;        // the height of the surface that is mirrored
    float skyColor[3];  // that its reflection of the sky is multiplied with
    float dabs;         // 0 for soft sparkles, 1 for white dabs of paint
    float surfRate;     // how many waves run up a beach in a second
    float surfReach;    // how high they run up, in meters
    float rain;         // 0 to 1
    float toSun[3];
    float sunLight[3];  // 0 without a sun
    float ripples[WATER_RIPPLES][4];   // rings around swimmers: x and z of the middle, age in seconds, strength
    float swimmers[WATER_SWIMMERS][4]; // x and z, from 0 to 1 how much it swims, height of the feet
    int rippleCount, swimmerCount;
    int fogType; // GXFogType
    float fogStart, fogEnd;
    float fogColor[3];
};

// The scenery as the water mirrors it: seen from below the surface. The picture is mirrored from left to right, so that
// triangles keep their front.
struct WaterMirror {
    float toMirror[3][4];   // from the world to its view space
    float projection[4][4]; // cuts off what is below the surface. Not one of GX, which has no such planes
    float heightScale;      // its depth is 1 - heightScale * height over the surface / distance
};

} // namespace monado
