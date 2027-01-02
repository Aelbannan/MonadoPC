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
    LampView view = {};
    view.lamps = lamps.data();
    view.count = static_cast<uint32_t>(lamps.size());
    return sortIntoTiles(view, PICTURE);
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

void testInView() {
    const auto isInView = [](const Lamp& lamp) {
        LampView view = {};
        view.lamps = &lamp;
        view.count = 1;
        return isAnyInView(PICTURE, view);
    };
    CHECK(!isAnyInView(PICTURE, {}));
    CHECK(isInView(makeLamp(0.0f, 0.0f, -20.0f, 1.0f)));
    CHECK(!isInView(makeLamp(0.0f, 0.0f, 20.0f, 1.0f)) && !isInView(makeLamp(0.0f, 100.0f, -20.0f, 1.0f)));
    // The scenery is darker further away than its light gets
    Lamp lamp = makeLamp(0.0f, 0.0f, 20.0f, 1.0f);
    lamp.reach = 30.0f;
    CHECK(isInView(lamp));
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

    // The small ones make room for the others, however close they are
    for (Lamp& lamp : lamps) {
        lamp.isSmall = lamp.position[2] > -310.0f;
    }
    const TiledLamps mixed = sort(lamps);
    CHECK(mixed.lamps.size() == MAX_LAMPS);
    for (std::size_t i = 0; i < mixed.lamps.size(); i++) {
        CHECK(mixed.lamps[i].lamp.isSmall == (i >= 101));
        CHECK(mixed.lamps[i].lamp.isSmall || mixed.lamps[i].brightness == 1.0f);
    }
    CHECK(mixed.lamps.back().brightness < 0.05f);
}

void testShareAtTime() {
    const auto at = [](int start, int end, int hour, int minute) {
        return monado::getShareAtTime(start, end, (hour * 60 + minute) * 60);
    };
    CHECK(at(0, 0, 0, 0) == 1.0f && at(0, 0, 12, 0) == 1.0f);
    // From 5:30 to 1:30, over midnight
    CHECK(at(330, 90, 12, 0) == 1.0f && at(330, 90, 0, 0) == 1.0f);
    CHECK(at(330, 90, 1, 30) == 0.0f && at(330, 90, 3, 0) == 0.0f && at(330, 90, 5, 30) == 0.0f);
    CHECK(at(330, 90, 5, 31) > 0.3f && at(330, 90, 5, 31) < 0.4f && at(330, 90, 1, 29) == at(330, 90, 5, 31));
    // Within a day
    CHECK(at(420, 1380, 6, 59) == 0.0f && at(420, 1380, 7, 5) == 1.0f && at(420, 1380, 23, 0) == 0.0f);
}

void testAmbientBounceMath() {
    // GX spot lamps (COS, SHARP, FLAT, narrow RING2) can have negative a0; outside the cone bounce must be 0, never negative.
    const float flatSpot[3] = {-200.0f, 200.0f, 0.0f};
    CHECK(evalLampBounceCone(flatSpot, 0.0f) == 0.0f);
    CHECK(evalLampBounceCone(flatSpot, 0.5f) == 0.0f);
    CHECK(evalLampBounceCone(flatSpot, 1.0f) == 0.0f);
    const float cosSpot[3] = {-1.0f, 2.0f, 0.0f};
    CHECK(evalLampBounceCone(cosSpot, 0.0f) == 0.0f);
    CHECK(evalLampBounceCone(cosSpot, 0.25f) == 0.0f);
    CHECK(evalLampBounceCone(cosSpot, 1.0f) == 1.0f);
    // Directional panels with positive a0 get a gentle wrap floor behind them.
    const float panel[3] = {0.3f, 0.7f, 0.0f};
    CHECK(evalLampBounceCone(panel, 0.0f) > 0.0f && evalLampBounceCone(panel, 1.0f) == 1.0f);
    // Zero input & zero strength yield zero bounce; bright overlapping lamps stay bounded below strength and preserve hue.
    float zero[3] = {0.0f, 0.0f, 0.0f};
    compressAmbientBounce(zero, 0.20f);
    CHECK(zero[0] == 0.0f && zero[1] == 0.0f && zero[2] == 0.0f);
    float bright[3] = {6.0f, 3.0f, 1.5f};
    compressAmbientBounce(bright, 0.20f);
    CHECK(bright[0] > 0.0f && bright[0] < 0.20f);
    CHECK(bright[0] > bright[1] && bright[1] > bright[2]);
    // Negative inputs are floored to 0 before compression.
    float neg[3] = {-2.0f, 1.0f, -0.5f};
    compressAmbientBounce(neg, 0.20f);
    CHECK(neg[0] == 0.0f && neg[1] > 0.0f && neg[2] == 0.0f);
}

} // namespace

int main() {
    testTiles();
    testInView();
    testCoverage();
    testLimit();
    testShareAtTime();
    testAmbientBounceMath();
    return test::finish("test_scenery_lamps");
}
