// How the drawing distance of the maps follows the setting and the memory for drawing (monolib/lod/MapDistance).

#include "monolib/lod/MapDistance.hpp"
#include "test_support.hpp"

namespace {

f32 settle(f32 scale, f32 wanted, f32 share) {
    for (int i = 0; i < 200; i++) {
        scale = ml::moveMapDistance(scale, wanted, share);
    }
    return scale;
}

void testFollowsTheSetting() {
    CHECK(ml::moveMapDistance(1.0f, 1.0f, 0.0f) == 1.0f);
    CHECK(settle(1.0f, 3.0f, 0.1f) == 3.0f);
    CHECK(ml::moveMapDistance(3.0f, 1.0f, 0.1f) == 1.0f); // the Wii's distance at once
    // Not at once in the other direction, so that the guard has time
    CHECK(ml::moveMapDistance(1.0f, 3.0f, 0.1f) < 1.1f);
}

void testGivesWay() {
    CHECK(ml::moveMapDistance(3.0f, 3.0f, 0.8f) < 3.0f);
    CHECK(settle(3.0f, 3.0f, 0.8f) == 1.0f); // never less than the Wii's
    CHECK(settle(2.0f, 3.0f, 0.6f) == 2.0f); // neither up nor down in between
}

} // namespace

int main() {
    testFollowsTheSetting();
    testGivesWay();
    return test::finish("test_map_distance");
}
