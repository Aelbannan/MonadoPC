// Where the shadow maps of the characters are, and how strong each shadow is (monolib/scn/CharacterShadows).

#include "monolib/scn/CharacterShadowsMath.hpp"
#include "monolib/scn/MovingSunMath.hpp"
#include "test_support.hpp"

using namespace character_shadows;

namespace {

bool isNear(f32 a, f32 b, f32 limit = 0.0001f) { return std::abs(a - b) <= limit; }

Vector transform(const f32 (&view)[3][4], const Vector& v) {
    f32 out[3];
    for (int i = 0; i < 3; i++) {
        out[i] = view[i][0] * v.x + view[i][1] * v.y + view[i][2] * v.z + view[i][3];
    }
    return {out[0], out[1], out[2]};
}

void testLimitSlant() {
    const Vector steep = limitSlant({-0.5f, 0.7f, -0.5f});
    CHECK(isNear(steep.x / steep.y, -0.5f / 0.7f) && isNear(steep.z / steep.y, -0.5f / 0.7f)); // unchanged
    CHECK(isNear(dot(steep, steep), 1.0f));
    // From the horizon, and even from below
    for (const f32 height : {0.0f, -1.0f}) {
        const Vector low = limitSlant({3.0f, height, 4.0f});
        CHECK(isNear(low.y / std::sqrt(low.x * low.x + low.z * low.z), 0.7f));
        CHECK(isNear(low.x / low.z, 0.75f));
    }
    CHECK(isNear(limitSlant({0.0f, 0.0f, 0.0f}).y, 1.0f)); // no direction at all
}

void testMovingSun() {
    using namespace moving_sun;
    const Vector own = normalize({-0.5f, 0.71f, -0.5f});
    const auto at = [&](f32 hour) { return getPosition(own, (s32)(hour * 3600.0f)); };
    // The game's own light at midday and in the middle of the night
    CHECK(getDistance(at(12.25f).toLight, own) < 0.002f && getDistance(at(0.25f).toLight, own) < 0.002f);
    // From the east to the west, low at both ends
    CHECK(at(6.0f).toLight.x > 0.4f && at(19.0f).toLight.x < -0.5f);
    CHECK(at(6.0f).toLight.y < 0.45f && at(19.0f).toLight.y < 0.45f && at(9.0f).toLight.y > at(7.0f).toLight.y);
    // No light while the sun and the moon change places, and all of it soon after
    CHECK(at(5.0f).share < 0.01f && at(19.5f).share < 0.01f);
    CHECK(at(5.4f).share == 1.0f && at(19.1f).share == 1.0f && at(19.9f).share == 1.0f && at(4.6f).share == 1.0f);
    Position last = at(0.0f);
    for (s32 second = 0; second < 86400; second += STEP) {
        const Position now = getPosition(own, second);
        CHECK(isNear(dot(now.toLight, now.toLight), 1.0f) && now.toLight.y > 0.3f);
        // In small steps, but where there is no light. limitSlant leaves it alone
        CHECK(getDistance(now.toLight, last.toLight) < KeptShadowMap::MAX_TURN || std::min(now.share, last.share) < 0.01f);
        CHECK(std::abs(now.share - last.share) < 0.02f);
        CHECK(getDistance(limitSlant(now.toLight, 0.3f), now.toLight) < 0.001f);
        last = now;
    }
    // From right above it still moves, and what is lower than the limit keeps its height
    CHECK(isNear(getPosition({0.0f, 1.0f, 0.0f}, 44100).toLight.y, 1.0f));
    CHECK(getPosition({0.0f, 1.0f, 0.0f}, 25200).toLight.y < 0.9f);
    CHECK(isNear(getPosition({1.0f, -1.0f, 0.0f}, 25200).toLight.y, -std::sqrt(0.5f)));
}

void testView() {
    const f32 pixel = 0.01f;
    const Vector center = {-650.3f, -24.3f, 147.7f};
    for (const Vector& direction : {Vector{0.5f, -0.7f, 0.5f}, Vector{0.0f, -1.0f, 0.0f}, Vector{-0.8f, 0.6f, 0.1f}}) {
        const Vector z = normalize(direction);
        f32 view[3][4];
        makeView(view, z, center, pixel);
        // The center is in the middle, but for less than a pixel
        const Vector middle = transform(view, center);
        CHECK(middle.x >= -0.001f && middle.x <= pixel + 0.001f);
        CHECK(middle.y >= -0.001f && middle.y <= pixel + 0.001f);
        CHECK(isNear(middle.z, 0.0f, 0.001f));
        // What is towards z comes closer, and nothing is scaled or mirrored
        const Vector moved = transform(view, {center.x + z.x, center.y + z.y, center.z + z.z});
        CHECK(isNear(moved.z - middle.z, 1.0f, 0.001f));
        const Vector rows[3] = {{view[0][0], view[0][1], view[0][2]},
                                {view[1][0], view[1][1], view[1][2]},
                                {view[2][0], view[2][1], view[2][2]}};
        for (const Vector& row : rows) {
            CHECK(isNear(dot(row, row), 1.0f));
        }
        CHECK(isNear(dot(cross(rows[0], rows[1]), rows[2]), 1.0f));
    }
}

void testViewMovesByPixels() {
    const f32 pixel = 0.01f;
    const Vector z = normalize({0.5f, -0.7f, 0.5f});
    f32 before[3][4], after[3][4];
    makeView(before, z, {10.0f, 5.0f, 3.0f}, pixel);
    makeView(after, z, {10.0123f, 5.0077f, 3.0031f}, pixel);
    for (int i = 0; i < 2; i++) {
        const f32 pixels = (after[i][3] - before[i][3]) / pixel;
        CHECK(isNear(pixels, std::round(pixels), 0.001f));
    }
}

void testRealShare() {
    CHECK(getRealShare(0.0f, 1.0f, 12.0f) == 1.0f);
    CHECK(getRealShare(9.0f, 1.0f, 12.0f) == 1.0f);
    CHECK(isNear(getRealShare(10.0f, 1.0f, 12.0f), 0.5f));
    CHECK(getRealShare(11.0f, 1.0f, 12.0f) == 0.0f); // still all in the map
    CHECK(getRealShare(0.0f, 13.0f, 12.0f) == 0.0f); // larger than the map
}

void testKeptMap() {
    const Vector center = {10.0f, 5.0f, 3.0f}, sun = normalize({0.5f, 0.7f, 0.5f});
    KeptShadowMap map;
    CHECK(!map.canStay(center, sun)); // never drawn
    for (int round = 0; round < 3; round++) {
        map.renew(center, sun);
        for (u32 i = 1; i < KeptShadowMap::PICTURES; i++) {
            CHECK(map.canStay(center, sun));
        }
        CHECK(!map.canStay(center, sun));
    }
    map.renew(center, sun);
    CHECK(map.canStay({center.x + 29.0f, center.y, center.z}, sun));
    CHECK(!map.canStay({center.x + 31.0f, center.y, center.z}, sun));
    map.renew(center, sun);
    CHECK(map.canStay(center, normalize({0.501f, 0.7f, 0.5f})));
    CHECK(!map.canStay(center, normalize({0.51f, 0.7f, 0.5f})));
}

void testSunlight() {
    CHECK(getSunlight(0.5f) == 1.0f); // neutral ground
    CHECK(getSunlight(1.0f) == 1.0f);
    CHECK(getSunlight(0.0f) == 0.35f);
    f32 last = 0.0f;
    for (f32 ground = 0.0f; ground <= 0.5f; ground += 0.05f) {
        const f32 light = getSunlight(ground);
        CHECK(light >= last);
        last = light;
    }
}

} // namespace

int main() {
    testLimitSlant();
    testMovingSun();
    testView();
    testViewMovesByPixels();
    testRealShare();
    testKeptMap();
    testSunlight();
    return test::finish("test_character_shadows");
}
