#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

// How far each place on the water is from the closest rock or bank, around the camera. For froth at walls. Made from the
// collision of the map and not from the picture: what is behind the camera or a swimmer counts too.

namespace monado {

// Where a wall comes out of the water, seen from above
struct WallLine {
    float ax, az, bx, bz;

    float getDistance(float x, float z) const {
        const float sideX = bx - ax, sideZ = bz - az;
        const float squared = std::max(sideX * sideX + sideZ * sideZ, 1e-6f);
        const float part = std::clamp(((x - ax) * sideX + (z - az) * sideZ) / squared, 0.0f, 1.0f);
        const float awayX = ax + part * sideX - x, awayZ = az + part * sideZ - z;
        return std::sqrt(awayX * awayX + awayZ * awayZ);
    }
};

struct WallMap {
    static constexpr int SIZE = 512;       // cells along each side
    static constexpr float CELL = 0.75f;   // in meters
    static constexpr float REACH = 24.0f;  // the largest distance it knows, in meters

    float x, z;  // of its corner
    float level; // of the water
    std::vector<uint8_t> distances; // of the middles of the cells, x first. 255 for REACH or more

    float getDistance(float atX, float atZ) const {
        const int column = std::clamp(static_cast<int>((atX - x) / CELL), 0, SIZE - 1);
        const int row = std::clamp(static_cast<int>((atZ - z) / CELL), 0, SIZE - 1);
        return distances[row * SIZE + column] * (REACH / 255.0f);
    }

    static WallMap create(const std::vector<WallLine>& lines, float middleX, float middleZ, float level) {
        WallMap map;
        // On whole cells, so that a new map has the same values
        map.x = (std::floor(middleX / CELL) - SIZE / 2) * CELL;
        map.z = (std::floor(middleZ / CELL) - SIZE / 2) * CELL;
        map.level = level;
        struct Closest {
            int line = -1;
            float distance = REACH;
        };
        std::vector<Closest> cells(SIZE * SIZE);
        const auto offer = [&](int column, int row, int line) {
            Closest& cell = cells[row * SIZE + column];
            if (line < 0 || line == cell.line) {
                return;
            }
            const float distance = lines[line].getDistance(map.x + (column + 0.5f) * CELL, map.z + (row + 0.5f) * CELL);
            if (distance < cell.distance) {
                cell = {line, distance};
            }
        };
        // The cells next to the lines
        for (int i = 0; i < static_cast<int>(lines.size()); i++) {
            const WallLine& line = lines[i];
            // Only the part of it that is on the map
            const float startX = (line.ax - map.x) / CELL, startZ = (line.az - map.z) / CELL;
            const float wayX = (line.bx - line.ax) / CELL, wayZ = (line.bz - line.az) / CELL;
            float low = 0.0f, high = 1.0f;
            for (const auto& [start, way] : {std::pair(startX, wayX), std::pair(startZ, wayZ)}) {
                if (std::abs(way) < 1e-6f) {
                    high = start >= 0.0f && start <= SIZE ? high : -1.0f;
                } else {
                    const float a = -start / way, b = (SIZE - start) / way;
                    low = std::max(low, std::min(a, b));
                    high = std::min(high, std::max(a, b));
                }
            }
            if (low > high) {
                continue;
            }
            const int steps = 1 + static_cast<int>(2.0f * (high - low) * std::hypot(wayX, wayZ));
            for (int k = 0; k <= steps; k++) {
                const float part = low + (high - low) * k / steps;
                const int column = static_cast<int>(std::floor(startX + part * wayX - 0.5f));
                const int row = static_cast<int>(std::floor(startZ + part * wayZ - 0.5f));
                for (int n = 0; n < 4; n++) {
                    const int c = column + n % 2, r = row + n / 2;
                    if (c >= 0 && c < SIZE && r >= 0 && r < SIZE) {
                        offer(c, r, i);
                    }
                }
            }
        }
        // From there to their neighbors, down and up again
        for (const int way : {1, -1}) {
            const int first = way > 0 ? 0 : SIZE - 1;
            for (int r = 0; r < SIZE; r++) {
                const int row = first + way * r;
                if (r > 0) {
                    const Closest* before = &cells[(row - way) * SIZE];
                    for (int column = 0; column < SIZE; column++) {
                        for (int c = std::max(column - 1, 0); c <= std::min(column + 1, SIZE - 1); c++) {
                            offer(column, row, before[c].line);
                        }
                    }
                }
                for (int column = 1; column < SIZE; column++) {
                    offer(column, row, cells[row * SIZE + column - 1].line);
                }
                for (int column = SIZE - 2; column >= 0; column--) {
                    offer(column, row, cells[row * SIZE + column + 1].line);
                }
            }
        }
        map.distances.resize(cells.size());
        std::transform(cells.begin(), cells.end(), map.distances.begin(), [](const Closest& cell) {
            return static_cast<uint8_t>(std::lround(cell.distance * (255.0f / REACH)));
        });
        return map;
    }
};

} // namespace monado
