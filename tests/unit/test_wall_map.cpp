// The distances to rocks and banks that the froth of Better Water needs, compared to the exact ones.

#include "monado/wall_map.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

using monado::WallLine;
using monado::WallMap;

constexpr float HALF = 0.5f * WallMap::SIZE * WallMap::CELL;

float getExact(const std::vector<WallLine>& lines, float x, float z) {
    float closest = WallMap::REACH;
    for (const WallLine& line : lines) {
        closest = std::min(closest, line.getDistance(x, z));
    }
    return closest;
}

// The largest error at the middles of the cells that are at least `margin` from the edge of the map.
float getWorst(const WallMap& map, const std::vector<WallLine>& lines, float margin) {
    const int first = static_cast<int>(margin / WallMap::CELL);
    float worst = 0.0f;
    for (int row = first; row < WallMap::SIZE - first; row += 3) {
        for (int column = first; column < WallMap::SIZE - first; column += 3) {
            const float x = map.x + (column + 0.5f) * WallMap::CELL, z = map.z + (row + 0.5f) * WallMap::CELL;
            worst = std::max(worst, std::abs(map.getDistance(x, z) - getExact(lines, x, z)));
        }
    }
    return worst;
}

std::vector<WallLine> makeRock(float x, float z, float radius, int sides) {
    std::vector<WallLine> lines;
    for (int i = 0; i < sides; i++) {
        const float a = 6.2831853f * i / sides, b = 6.2831853f * (i + 1) / sides;
        lines.push_back({x + radius * std::cos(a), z + radius * std::sin(a), x + radius * std::cos(b), z + radius * std::sin(b)});
    }
    return lines;
}

void testDistances() {
    // A rock, a pebble smaller than a cell, and banks that reach far beyond the map on both sides
    std::vector<WallLine> lines = makeRock(1010.0f, -495.0f, 6.0f, 7);
    const std::vector<WallLine> pebble = makeRock(960.3f, -520.2f, 0.2f, 3);
    lines.insert(lines.end(), pebble.begin(), pebble.end());
    lines.push_back({-3000.0f, -900.0f, 4000.0f, -300.0f});
    lines.push_back({1080.0f, 5000.0f, 1080.0f, -5000.0f});
    const WallMap map = WallMap::create(lines, 1000.0f, -500.0f, 3.0f);
    CHECK(map.level == 3.0f);
    const float worst = getWorst(map, lines, WallMap::REACH);
    CHECK_NOTE(worst < 0.15f, std::to_string(worst));
    CHECK(std::abs(map.getDistance(1010.0f, -480.0f) - getExact(lines, 1010.0f, -480.0f)) < 1.0f);
}

void testNoWalls() {
    const WallMap empty = WallMap::create({}, 0.0f, 0.0f, 0.0f);
    CHECK(std::all_of(empty.distances.begin(), empty.distances.end(), [](uint8_t d) { return d == 255; }));
    // None of these is on the map
    const WallMap far = WallMap::create({{HALF + 50.0f, -900.0f, HALF + 50.0f, 900.0f}, {-900.0f, 1e5f, 900.0f, 1e5f}}, 0.0f, 0.0f, 0.0f);
    CHECK(far.distances == empty.distances);
}

// The froth must not jump when a new map replaces the one before
void testMoves() {
    const std::vector<WallLine> lines = makeRock(20.0f, 10.0f, 5.0f, 9);
    const WallMap before = WallMap::create(lines, 0.0f, 0.0f, 0.0f), after = WallMap::create(lines, 40.3f, -7.7f, 0.0f);
    float worst = 0.0f;
    for (float x = -20.0f; x < 60.0f; x += 0.4f) {
        for (float z = -30.0f; z < 50.0f; z += 0.4f) {
            worst = std::max(worst, std::abs(before.getDistance(x, z) - after.getDistance(x, z)));
        }
    }
    CHECK_NOTE(worst < 0.01f, std::to_string(worst));
}

} // namespace

int main() {
    testDistances();
    testNoWalls();
    testMoves();
    return test::finish("test_wall_map");
}
