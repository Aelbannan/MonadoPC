// Which lamps light which tiles of the picture

#include "test_support.hpp"
#include "../../src/monado/gfx_aurora/lamp_tiles.hpp"

#include <vector>

using namespace monado;
using namespace monado::scenery_lamps;

namespace {

const host::NormalizedView PICTURE = {1.0f, 16.0f / 9.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f};

Lamp makeLamp(float x, float y, float z, float radius) {
    Lamp lamp = {};
    lamp.position[0] = x;
    lamp.position[1] = y;
    lamp.position[2] = z;
    lamp.radius = radius;
    return lamp;
}

TiledLamps sort(const std::vector<Lamp>& lamps) {
    return sortIntoTiles({{1.0f, 1.0f, 1.0f}, lamps.data(), static_cast<uint32_t>(lamps.size())}, PICTURE);
}

bool isInTile(const TiledLamps& lamps, uint32_t lamp, uint32_t x, uint32_t y) {
    return (lamps.tiles[y * TILES_X + x][lamp / 32] >> (lamp % 32) & 1) != 0;
}

void testTiles() {
    const TiledLamps found = sort({
        makeLamp(0.0f, 0.0f, -20.0f, 1.0f),    // in the middle
        makeLamp(-15.0f, 8.0f, -20.0f, 1.0f),  // at the top left
        makeLamp(0.0f, 0.0f, 20.0f, 1.0f),     // behind the camera
        makeLamp(100.0f, 0.0f, -20.0f, 1.0f),  // to the right
        makeLamp(0.0f, 100.0f, -20.0f, 1.0f),  // above
        makeLamp(0.0f, 0.0f, 1.0f, 3.0f),      // behind the camera, but reaches in front of it
    });
    CHECK(found.lamps.size() == 3);
    CHECK(found.lamps[0].lamp.radius == 3.0f); // the closest
    CHECK(isInTile(found, 0, 0, 0) && isInTile(found, 0, TILES_X - 1, TILES_Y - 1));
    CHECK(isInTile(found, 1, 7, 4) && isInTile(found, 1, 8, 4) && !isInTile(found, 1, 6, 4));
    CHECK(!isInTile(found, 1, 7, 2) && !isInTile(found, 1, 7, 6));
    CHECK(isInTile(found, 2, 2, 1) && !isInTile(found, 2, 2, 7) && !isInTile(found, 2, 13, 1));
}

// Every point that a lamp reaches is in one of its tiles.
void testCoverage() {
    for (float x = -30.0f; x <= 30.0f; x += 7.0f) {
        for (float z = -40.0f; z <= 4.0f; z += 5.0f) {
            const TiledLamps found = sort({makeLamp(x, x * 0.4f, z, 5.0f)});
            for (float dx = -2.8f; dx <= 2.8f; dx += 1.4f) {
                for (float dy = -2.8f; dy <= 2.8f; dy += 1.4f) {
                    for (float dz = -2.8f; dz <= 2.8f; dz += 1.4f) {
                        const float distance = -(z + dz);
                        if (distance <= 0.1f) {
                            continue;
                        }
                        const float u = (x + dx) * PICTURE.scaleX / distance * 0.5f + 0.5f;
                        const float v = -(x * 0.4f + dy) * PICTURE.scaleY / distance * 0.5f + 0.5f;
                        if (u > 0.0f && u < 1.0f && v > 0.0f && v < 1.0f) {
                            CHECK(isInTile(found, 0, static_cast<uint32_t>(u * TILES_X),
                                           static_cast<uint32_t>(v * TILES_Y)));
                        }
                    }
                }
            }
        }
    }
}

void testLimit() {
    std::vector<Lamp> lamps;
    for (int i = 400; i > 0; i--) {
        lamps.push_back(makeLamp(0.0f, 0.0f, -10.0f - i, 1.0f));
    }
    const TiledLamps found = sort(lamps);
    CHECK(found.lamps.size() == MAX_LAMPS);
    CHECK(found.lamps.front().brightness == 1.0f && found.lamps.back().brightness < 0.05f);
    CHECK(sort({}).lamps.empty());
}

} // namespace

int main() {
    testTiles();
    testCoverage();
    testLimit();
    return test::finish("test_scenery_lamps");
}
