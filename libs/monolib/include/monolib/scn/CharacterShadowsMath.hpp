#pragma once

// The parts of CharacterShadows.cpp that need nothing of the game.

#include <types.h>

#include <algorithm>
#include <cmath>

namespace character_shadows {

struct Vector {
    f32 x, y, z;
};

inline f32 dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vector cross(const Vector& a, const Vector& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vector normalize(const Vector& v) {
    const f32 length = std::sqrt(dot(v, v));
    return length > 0.0001f ? Vector{v.x / length, v.y / length, v.z / length} : Vector{0.0f, 1.0f, 0.0f};
}

inline f32 getDistance(const Vector& a, const Vector& b) {
    const Vector d = {a.x - b.x, a.y - b.y, a.z - b.z};
    return std::sqrt(dot(d, d));
}

inline f32 getBrightness(f32 r, f32 g, f32 b) { return 0.3f * r + 0.6f * g + 0.1f * b; }

// The direction towards the light, for shadows of a sensible length: by default at least about 35 degrees over the
// horizon. `rise` is the height per length on the ground.
inline Vector limitSlant(const Vector& toLight, f32 rise = 0.7f) {
    const f32 flat = std::sqrt(toLight.x * toLight.x + toLight.z * toLight.z);
    return normalize({toLight.x, std::max(toLight.y, rise * flat), toLight.z});
}

// World to view space of a map around `center` that looks along the opposite of `z`, which is normalized and not
// along x. The center moves in steps of whole pixels, or the edges of the shadows would crawl.
inline void makeView(f32 (&view)[3][4], const Vector& z, const Vector& center, f32 pixelSize) {
    const Vector y = normalize(cross(z, {1.0f, 0.0f, 0.0f}));
    const Vector x = cross(y, z);
    const f32 left = std::floor(dot(x, center) / pixelSize) * pixelSize;
    const f32 bottom = std::floor(dot(y, center) / pixelSize) * pixelSize;
    const f32 rows[3][4] = {
        {x.x, x.y, x.z, -left}, {y.x, y.y, y.z, -bottom}, {z.x, z.y, z.z, -dot(z, center)}};
    std::copy(&rows[0][0], &rows[0][0] + 12, &view[0][0]);
}

// When a coarse shadow map can stay for the next picture, instead of being drawn again.
class KeptShadowMap {
public:
    static constexpr u32 PICTURES = 4;      // that use the same map
    static constexpr f32 MAX_MOVE = 30.0f;  // of its center. Little next to its size, but a turn or jump is more
    static constexpr f32 MAX_TURN = 0.002f; // of the light, in radians. The sun of a day of 24 minutes needs 14 pictures

    // Counts the picture too.
    bool canStay(const Vector& center, const Vector& toLight) {
        return ++mPictures < PICTURES && getDistance(center, mCenter) <= MAX_MOVE &&
               getDistance(toLight, mToLight) <= MAX_TURN;
    }

    void renew(const Vector& center, const Vector& toLight) {
        mPictures = 0;
        mCenter = center;
        mToLight = toLight;
    }

private:
    u32 mPictures = PICTURES; // since it was drawn
    Vector mCenter = {}, mToLight = {};
};

// How much of its shadow has the real shape, the rest is round: 1 where the map has all of it with some room to
// spare, 0 at the edge.
inline f32 getRealShare(f32 distance, f32 radius, f32 mapRadius) {
    return std::clamp((mapRadius - radius - distance) / 2.0f, 0.0f, 1.0f);
}

// The game lights a character by the color of the ground, on which the shade of the map is painted. 0.5 is
// neutral. In such shade the light that casts the shadow hardly comes in.
inline f32 getSunlight(f32 groundBrightness) {
    return std::clamp((2.0f * groundBrightness - 0.4f) / 0.6f, 0.35f, 1.0f);
}

} // namespace character_shadows
