#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

#include <types.h>

#include "monolib/scn/MapPoint.hpp"

// What BakedShading.cpp computes, without the game's files. For the PC version only.
namespace cf {
namespace baked_shading {

struct Color {
    f32 r = 0.0f, g = 0.0f, b = 0.0f; // 0 to 255

    Color operator+(const Color& o) const { return {r + o.r, g + o.g, b + o.b}; }
    Color operator-(const Color& o) const { return {r - o.r, g - o.g, b - o.b}; }
    Color operator*(f32 scale) const { return {r * scale, g * scale, b * scale}; }
};

inline f32 getBrightness(const Color& color) { return color.r * 0.299f + color.g * 0.587f + color.b * 0.114f; }

// What brings a color to a brightness. The same for red, green and blue: the maps also have the colors
// of sand, moss and the like painted into them, which have to stay.
inline Color getChangeTo(f32 brightness, const Color& color) {
    const f32 change = brightness - getBrightness(color);
    return {change, change, change};
}

using map_mesh::Point;

// The direction that a triangle is seen from when GX leaves out the backs: there its corners go clockwise. As long as
// twice its area.
inline Point getFront(const Point (&corners)[3]) {
    const Point a = {corners[1].x - corners[0].x, corners[1].y - corners[0].y, corners[1].z - corners[0].z};
    const Point b = {corners[2].x - corners[0].x, corners[2].y - corners[0].y, corners[2].z - corners[0].z};
    return {b.y * a.z - b.z * a.y, b.z * a.x - b.x * a.z, b.x * a.y - b.y * a.x};
}

// The light of the sun on a surface with that normal, relative to its light in the shade. These are the values that
// nearly all maps have for the day. In the evening and at night both change alike, so the time does not matter.
inline f32 getSunlight(const Point& normal) {
    const Point toSun = {-0.5f, 0.71f, -0.5f};
    return 0.7f * std::max(normal.x * toSun.x + normal.y * toSun.y + normal.z * toSun.z, 0.0f);
}

// How much of the painted ground is in the sun, about. The rest of it is in the shadows of the painting.
constexpr f32 SUNNY_PART = 0.5f;

enum class Format {
    RGBA6,  // 3 bytes, the vertex colors of maps
    RGB565, // 2 bytes, the plants with a place of their own
    RGB8    // 3 bytes, the ground under scattered plants
};

inline u32 getColorSize(Format format) { return format == Format::RGB565 ? 2 : 3; }

inline u32 readRaw(const u8* data, Format format) {
    return format == Format::RGB565 ? data[0] << 8 | data[1]
                                    : data[0] << 16 | data[1] << 8 | data[2];
}

inline void writeRaw(u8* data, Format format, u32 raw) {
    if (format == Format::RGB565) {
        data[0] = (u8)(raw >> 8);
        data[1] = (u8)raw;
    } else {
        data[0] = (u8)(raw >> 16);
        data[1] = (u8)(raw >> 8);
        data[2] = (u8)raw;
    }
}

struct Channel {
    u32 shift, max;
};

inline const Channel (&getChannels(Format format))[3] {
    static const Channel channels[3][3] = {{{18, 63}, {12, 63}, {6, 63}},
                                           {{11, 31}, {5, 63}, {0, 31}},
                                           {{16, 255}, {8, 255}, {0, 255}}};
    return channels[(int)format];
}

inline Color decode(u32 raw, Format format) {
    const Channel(&channels)[3] = getChannels(format);
    f32 value[3];
    for (int i = 0; i < 3; i++) {
        value[i] = (f32)(raw >> channels[i].shift & channels[i].max) * 255.0f / (f32)channels[i].max;
    }
    return {value[0], value[1], value[2]};
}

// `raw` with `change` added to its color. Its other bits stay: RGBA6 has the alpha there.
inline u32 addColor(u32 raw, Format format, const Color& change) {
    const Channel(&channels)[3] = getChannels(format);
    const f32 add[3] = {change.r, change.g, change.b};
    for (int i = 0; i < 3; i++) {
        const Channel& c = channels[i];
        const f32 level = (f32)(raw >> c.shift & c.max) + add[i] * (f32)c.max / 255.0f;
        const u32 rounded = (u32)std::lround(std::clamp(level, 0.0f, (f32)c.max));
        raw = (raw & ~(c.max << c.shift)) | rounded << c.shift;
    }
    return raw;
}

struct Triangle {
    Point corners[3];
    Color changes[3];      // of the corners' colors
    Color sunlitChanges[3]; // the same with real sunlight
    bool isIndoors = false;
};

inline f32 getArea(const Point (&p)[3]) {
    const f32 ax = p[1].x - p[0].x, ay = p[1].y - p[0].y, az = p[1].z - p[0].z;
    const f32 bx = p[2].x - p[0].x, by = p[2].y - p[0].y, bz = p[2].z - p[0].z;
    const f32 x = ay * bz - az * by, y = az * bx - ax * bz, z = ax * by - ay * bx;
    return 0.5f * std::sqrt(x * x + y * y + z * z);
}

// How bright the surfaces of a map are without its painted light. The average of each one alone would
// show hard edges where two of them meet. They cannot be blended there, because the files use the same
// color in many places. So surfaces that meet are drawn towards each other's average, the more the
// longer their common edge is. Places apart from each other, like a cave, keep their brightness.
class SurfaceBrightness {
public:
    // 0 keeps every average, high values make all surfaces that meet equally bright.
    static constexpr f32 PULL = 20.0f;

    // Returns the index of the surface.
    u32 addSurface() {
        mCornerCounts.push_back(0);
        return (u32)mCornerCounts.size() - 1;
    }

    void addCorner(u32 surface, const Point& point, const Color& color) {
        std::vector<Corner>& corners = mCorners[getKey(point)];
        for (const Corner& corner : corners) {
            if (corner.surface == surface) {
                return;
            }
        }
        corners.push_back({surface, color});
        mCornerCounts[surface]++;
    }

    // The brightness of each surface, from the average of each one alone.
    std::vector<f32> solve(const std::vector<f32>& averages, f32 pull = PULL) const {
        // How many corners two surfaces share. Those with an edge in the painting do not count.
        std::map<std::pair<u32, u32>, u32> shared;
        for (const auto& [key, corners] : mCorners) {
            for (size_t a = 0; a < corners.size(); a++) {
                for (size_t b = a + 1; b < corners.size(); b++) {
                    if (isSimilar(corners[a].color, corners[b].color)) {
                        shared[std::minmax(corners[a].surface, corners[b].surface)]++;
                    }
                }
            }
        }
        struct Neighbor {
            u32 surface;
            f32 weight;
        };
        std::vector<std::vector<Neighbor>> neighbors(averages.size());
        for (const auto& [pair, count] : shared) {
            neighbors[pair.first].push_back({pair.second, pull * (f32)count});
            neighbors[pair.second].push_back({pair.first, pull * (f32)count});
        }

        std::vector<f32> levels = averages;
        for (int step = 0; step < 300; step++) {
            for (size_t i = 0; i < levels.size(); i++) {
                f32 weight = (f32)std::max(mCornerCounts[i], 1u);
                f32 sum = averages[i] * weight;
                for (const Neighbor& neighbor : neighbors[i]) {
                    sum += levels[neighbor.surface] * neighbor.weight;
                    weight += neighbor.weight;
                }
                levels[i] = sum / weight;
            }
        }
        return levels;
    }

private:
    struct Corner {
        u32 surface;
        Color color;
    };

    // Corners at the same place, to a few centimeters
    static u64 getKey(const Point& p) {
        const auto round = [](f32 v) { return (u64)((s64)std::lround(v * 20.0f) & 0x1FFFFF); };
        return round(p.x) << 42 | round(p.y) << 21 | round(p.z);
    }

    static bool isSimilar(const Color& a, const Color& b) {
        const Color d = a - b;
        return std::max({std::abs(d.r), std::abs(d.g), std::abs(d.b)}) <= 12.0f;
    }

    std::vector<u32> mCornerCounts; // of each surface
    std::unordered_map<u64, std::vector<Corner>> mCorners;
};

// Finds the ground under many points at once. The points are sorted into squares, and each triangle
// only looks at the squares that it covers.
class GroundQuery {
public:
    // Plants stand on the ground, but for the rounding of their height.
    static constexpr f32 MAX_DISTANCE = 3.0f;

    explicit GroundQuery(const std::vector<Point>& points)
        : mPoints(points), mDistances(points.size(), MAX_DISTANCE), mChanges(points.size()),
          mSunlitChanges(points.size()), mIndoors(points.size()) {
        if (points.empty()) {
            return;
        }
        f32 maxX = points[0].x, maxZ = points[0].z;
        mMinX = maxX;
        mMinZ = maxZ;
        for (const Point& p : points) {
            mMinX = std::min(mMinX, p.x);
            mMinZ = std::min(mMinZ, p.z);
            maxX = std::max(maxX, p.x);
            maxZ = std::max(maxZ, p.z);
        }
        mScale = (f32)SIDE / std::max({maxX - mMinX, maxZ - mMinZ, 1.0f}) * 0.999f;
        mCells.resize(SIDE * SIDE);
        for (u32 i = 0; i < points.size(); i++) {
            mCells[getCell(points[i].z - mMinZ) * SIDE + getCell(points[i].x - mMinX)].push_back(i);
        }
    }

    void add(const Triangle& t) {
        const Point(&p)[3] = t.corners;
        const f32 det = (p[1].x - p[0].x) * (p[2].z - p[0].z) - (p[1].z - p[0].z) * (p[2].x - p[0].x);
        const auto [x0, x1] = std::minmax({p[0].x, p[1].x, p[2].x});
        const auto [z0, z1] = std::minmax({p[0].z, p[1].z, p[2].z});
        const f32 limit = (f32)SIDE;
        if (mCells.empty() || std::abs(det) < 1e-6f || (x1 - mMinX) * mScale < 0.0f ||
            (z1 - mMinZ) * mScale < 0.0f || (x0 - mMinX) * mScale > limit ||
            (z0 - mMinZ) * mScale > limit) {
            return;
        }
        for (int z = getCell(z0 - mMinZ); z <= getCell(z1 - mMinZ); z++) {
            for (int x = getCell(x0 - mMinX); x <= getCell(x1 - mMinX); x++) {
                for (u32 index : mCells[z * SIDE + x]) {
                    test(t, det, index);
                }
            }
        }
    }

    bool isFound(u32 index) const { return mDistances[index] < MAX_DISTANCE; }
    // What the light and shade on the ground under this point changes by.
    const Color& getChange(u32 index) const { return mChanges[index]; }
    const Color& getSunlitChange(u32 index) const { return mSunlitChanges[index]; }
    bool isIndoors(u32 index) const { return mIndoors[index]; }

private:
    static constexpr int SIDE = 128;

    int getCell(f32 offset) const {
        return (int)std::clamp(offset * mScale, 0.0f, (f32)(SIDE - 1));
    }

    void test(const Triangle& t, f32 det, u32 index) {
        const Point(&p)[3] = t.corners;
        const Point& q = mPoints[index];
        const f32 u = ((q.x - p[0].x) * (p[2].z - p[0].z) - (q.z - p[0].z) * (p[2].x - p[0].x)) / det;
        const f32 v = ((p[1].x - p[0].x) * (q.z - p[0].z) - (p[1].z - p[0].z) * (q.x - p[0].x)) / det;
        const f32 w = 1.0f - u - v;
        if (u < -0.001f || v < -0.001f || w < -0.001f) {
            return;
        }
        const f32 distance = std::abs(p[0].y * w + p[1].y * u + p[2].y * v - q.y);
        if (distance < mDistances[index]) {
            mDistances[index] = distance;
            mIndoors[index] = t.isIndoors;
            mChanges[index] = t.changes[0] * w + t.changes[1] * u + t.changes[2] * v;
            mSunlitChanges[index] = t.sunlitChanges[0] * w + t.sunlitChanges[1] * u + t.sunlitChanges[2] * v;
        }
    }

    const std::vector<Point>& mPoints;
    std::vector<f32> mDistances;
    std::vector<Color> mChanges;
    std::vector<Color> mSunlitChanges;
    std::vector<bool> mIndoors;
    std::vector<std::vector<u32>> mCells;
    f32 mMinX = 0.0f, mMinZ = 0.0f, mScale = 1.0f;
};

} // namespace baked_shading
} // namespace cf
