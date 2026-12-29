#pragma once

// Finds which lamps can light which parts of the picture, so that a pixel only looks at a few of them.

#include "../../../include/monado/lamp_view.hpp"
#include "normalized_view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace monado {
namespace scenery_lamps {

constexpr uint32_t MAX_LAMPS = 256;
constexpr uint32_t TILES_X = 16;
constexpr uint32_t TILES_Y = 9;

struct TiledLamps {
    struct Entry {
        Lamp lamp;
        float brightness; // 0 to 1
    };
    std::vector<Entry> lamps; // at most MAX_LAMPS, the small ones last, and the closest first
    // A bit for each of them, for the tiles of the viewport from the top left
    std::array<std::array<uint32_t, MAX_LAMPS / 32>, TILES_X * TILES_Y> tiles;
};

// The tiles from `first` to `last` that a lamp covers in one direction. `middle` is its position in the view, `scale`
// that of the projection. False if there are none.
inline bool findTiles(float middle, float distance, float radius, float scale, uint32_t count, uint32_t& first,
                      uint32_t& last) {
    const float closest = distance - radius, farthest = distance + radius;
    if (farthest <= 0.0f) {
        return false;
    }
    first = 0;
    last = count - 1;
    if (closest <= 0.01f) {
        return true; // around the camera
    }
    const float low = middle - radius, high = middle + radius;
    const float start = scale * low / (low < 0.0f ? closest : farthest);
    const float end = scale * high / (high > 0.0f ? closest : farthest);
    if (start >= 1.0f || end <= -1.0f) {
        return false;
    }
    const auto toTile = [&](float place) {
        return static_cast<uint32_t>(std::clamp((place * 0.5f + 0.5f) * count, 0.0f, count - 1.0f));
    };
    first = toTile(start);
    last = toTile(end);
    return true;
}

struct LampTiles {
    uint32_t left, right, top, bottom;
};

inline bool findTiles(const Lamp& lamp, const host::NormalizedView& picture, LampTiles& tiles) {
    const float* p = lamp.position;
    const float radius = std::max(lamp.radius, lamp.reach);
    // The camera looks along -z, and the picture has its top at -1
    return findTiles(p[0], -p[2], radius, picture.scaleX, TILES_X, tiles.left, tiles.right) &&
           findTiles(-p[1], -p[2], radius, picture.scaleY, TILES_Y, tiles.top, tiles.bottom);
}

inline bool isAnyInView(const host::NormalizedView& picture, const LampView& view) {
    LampTiles tiles;
    return std::any_of(view.lamps, view.lamps + view.count,
                       [&](const Lamp& lamp) { return findTiles(lamp, picture, tiles); });
}

inline TiledLamps sortIntoTiles(const LampView& view, const host::NormalizedView& picture) {
    struct Found {
        const Lamp* lamp;
        float distance;
        LampTiles tiles;
    };
    std::vector<Found> found;
    for (uint32_t i = 0; i < view.count; i++) {
        const Lamp& lamp = view.lamps[i];
        const float *p = lamp.position;
        Found entry{&lamp, std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), {}};
        if (findTiles(lamp, picture, entry.tiles)) {
            found.push_back(entry);
        }
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return a.lamp->isSmall != b.lamp->isSmall ? b.lamp->isSmall : a.distance < b.distance;
    });

    TiledLamps result = {};
    // Those that are nearly too many get darker, so that none vanishes all at once
    const Found* next = found.size() > MAX_LAMPS ? &found[MAX_LAMPS] : nullptr;
    for (std::size_t i = 0; i < std::min<std::size_t>(found.size(), MAX_LAMPS); i++) {
        const Found& entry = found[i];
        float brightness = 1.0f;
        if (next != nullptr && next->distance > 0.0f && next->lamp->isSmall == entry.lamp->isSmall) {
            brightness = std::min((next->distance - entry.distance) / (0.2f * next->distance), 1.0f);
        }
        result.lamps.push_back({*entry.lamp, brightness});
        for (uint32_t y = entry.tiles.top; y <= entry.tiles.bottom; y++) {
            for (uint32_t x = entry.tiles.left; x <= entry.tiles.right; x++) {
                result.tiles[y * TILES_X + x][i / 32] |= 1u << (i % 32);
            }
        }
    }
    return result;
}

} // namespace scenery_lamps
} // namespace monado
