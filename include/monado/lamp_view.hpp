#pragma once

// What the game tells the host about the lamps of a map. For both sides: only needs the standard library. See
// monolib/scn/SceneryLampHost.hpp.

#include <cstdint>

namespace monado {

constexpr float CLOSE_RADIUS = 14.0f;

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
    float hue;         // how much is left of the hue of `color`, 0 to 1
    float closeLight;  // how much more there is right next to it, in multiples of its color. It ends at CLOSE_RADIUS
    float closeWhite;  // how much of the hue that part loses, 0 to 1
    const void* row;   // which lamp it is, the same in every frame
    float place[3];    // its position in the world
    bool isFixed;      // never moves
    bool isSmall;      // is left out first where there are too many
    bool isInObject;   // only characters cast shadows in its light, or the object around it would block all of it
    const void* object; // the model of that, if it has one that counts as a character
    float shadow;      // how much of its shadows there is, 0 to 1
    uint32_t slot;     // of its shadow maps, while `shadow` is not 0
    float reach;       // how far the scenery is as dark as LampView::atLamps around it, at least `radius`. That fades
    float presence;    // how much of that there is, 0 to 1
    uint32_t characterFaces; // a bit for each face that has characters in this frame
};

// The scenery around a lamp, as it sees it: six square maps, each for a direction. Face 2 * i looks along the axis i of
// the world, face 2 * i + 1 against it. See makeLampFace in SceneryLamps.cpp.
constexpr uint32_t LAMP_SHADOW_SLOTS = 4;
// Each half of a split screen has slots of its own.
constexpr uint32_t LAMP_SHADOW_SLOTS_IN_ALL = 2 * LAMP_SHADOW_SLOTS;
constexpr uint32_t LAMP_FACES = 6;
// The scenery is in the first six layers of a slot, the characters in the ones after them.
constexpr uint32_t LAMP_LAYERS = 2 * LAMP_FACES;
constexpr uint32_t LAMP_FACE_SIZE = 512; // pixels in each direction

struct LampView {
    float ambient[3]; // the light that the scenery is drawn with
    float remaining;  // how much that is of what it would be without the settings for darkness, above 0 to 1
    float atLamps;    // the same close to a lamp, at most `remaining`
    float tint[3];    // of the light at night, in `ambient` too
    const Lamp* lamps;
    uint32_t count;
    float toWorld[3][3];     // turns directions
    float faceProjection[3]; // [0][0] and [1][1], [2][2], [2][3] of the shadow maps
};

// How bright something is that is lit from one minute of the day to another, and all day if both are the same. It gets
// bright and dark within three minutes, like the windows of the maps.
inline float getShareAtTime(int startMinute, int endMinute, int second) {
    if (startMinute == endMinute) {
        return 1.0f;
    }
    constexpr int DAY = 24 * 60 * 60, FADE = 3 * 60;
    const int length = (endMinute * 60 - startMinute * 60 + DAY) % DAY;
    const int passed = (second - startMinute * 60 + DAY) % DAY;
    if (passed >= length) {
        return 0.0f;
    }
    const int toEnd = passed < length - passed ? passed : length - passed;
    return toEnd < FADE ? static_cast<float>(toEnd) / FADE : 1.0f;
}

// Cone factor for soft omnidirectional ambient bounce. Always >= 0: GX spot lamps (COS, SHARP, FLAT, narrow RING2) can
// have negative angle[0], which must never subtract light outside the cone.
inline float evalLampBounceCone(const float (&angle)[3], float cosine) {
    const float raw = angle[0] + cosine * (angle[1] + cosine * angle[2]);
    const float wrapFloor = angle[0] > 0.0f ? 0.25f * angle[0] : 0.0f;
    return raw > wrapFloor ? raw : wrapFloor;
}

// Hue-preserving shoulder compression for accumulated ambient bounce light, bounded to [0, strength).
inline void compressAmbientBounce(float (&rgb)[3], float strength) {
    for (float& c : rgb) {
        if (c < 0.0f) {
            c = 0.0f;
        }
    }
    const float peak = rgb[0] > rgb[1] ? (rgb[0] > rgb[2] ? rgb[0] : rgb[2]) : (rgb[1] > rgb[2] ? rgb[1] : rgb[2]);
    if (peak <= 1e-4f || strength <= 0.0f) {
        rgb[0] = rgb[1] = rgb[2] = 0.0f;
        return;
    }
    const float scale = strength / (1.0f + peak);
    rgb[0] *= scale;
    rgb[1] *= scale;
    rgb[2] *= scale;
}

} // namespace monado
