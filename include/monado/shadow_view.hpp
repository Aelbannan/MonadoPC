#pragma once

// What the game tells the host about the shadow maps of the characters. For both sides: only needs the standard
// library. See monolib/scn/CharacterShadows.hpp.

#include <cstdint>

namespace monado {

constexpr uint32_t SHADOW_MAP_SIZE = 2048; // pixels in each direction
constexpr uint32_t MAX_SHADOW_CASTERS = 16;

struct ShadowCaster {
    float x, y, radius; // of a circle around it in the shadow map, from 0 to 1
    float opacity;      // of its shadow on other things, 0 to 1
    float lightShare;   // how much of its brightness is from the light, 0 to 1
    float reach;        // how far the shadow falls, in the units of the game
};

struct ShadowView {
    // From the view space of the picture to the first shadow map: x and y from 0 to 1, z as in its depth buffer.
    float toShadowMap[3][4];
    float depthRange; // of the shadow maps, in the units of the game
    float toLight[3]; // in the view space of the picture, normalized
    float up[3];      // the same
    uint32_t casterCount;
    ShadowCaster casters[MAX_SHADOW_CASTERS];
};

// The shadows of the scenery have two maps, both seen from the light: a sharp one of what is near, and a coarse one
// that reaches far.
constexpr uint32_t SCENERY_SHADOW_MAPS = 2;
// The coarse one stays for a few frames, so each half of a split screen has its own.
constexpr uint32_t FAR_SCENERY_SHADOW_MAPS = 2;

struct SceneryShadowView {
    struct Map {
        float toShadowMap[3][4]; // as above
        float depthRange;
        float pixelSize; // in the units of the game
    } maps[SCENERY_SHADOW_MAPS];
    float toLight[3];
    float up[3];
    uint32_t farMap; // which of them, counted from 0
    float strength; // of the light on what faces it, relative to the light in the shade
};

} // namespace monado
