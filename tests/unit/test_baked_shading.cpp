// The colors of maps and plants, and the search for the ground under plants (kyoshin/cf/BakedShading).

#include "kyoshin/cf/BakedShadingMath.hpp"
#include "test_support.hpp"

#include <string>

using namespace cf::baked_shading;

namespace {

bool isNear(f32 a, f32 b, f32 limit = 0.01f) { return std::abs(a - b) <= limit; }

void testRawColors() {
    u8 data[3] = {0x12, 0x34, 0x56};
    CHECK(readRaw(data, Format::RGBA6) == 0x123456);
    CHECK(readRaw(data, Format::RGB8) == 0x123456);
    CHECK(readRaw(data, Format::RGB565) == 0x1234);
    CHECK(getColorSize(Format::RGBA6) == 3);
    CHECK(getColorSize(Format::RGB565) == 2);

    writeRaw(data, Format::RGB565, 0xABCD);
    CHECK(data[0] == 0xAB && data[1] == 0xCD && data[2] == 0x56); // the next color is left alone
    writeRaw(data, Format::RGBA6, 0x010203);
    CHECK(data[0] == 1 && data[1] == 2 && data[2] == 3);
}

void testDecode() {
    const Color white = decode(0xFFFFFF, Format::RGBA6);
    CHECK(isNear(white.r, 255.0f) && isNear(white.g, 255.0f) && isNear(white.b, 255.0f));
    // Red 63, green 0, blue 21, alpha 63
    const Color color = decode(63u << 18 | 21u << 6 | 63u, Format::RGBA6);
    CHECK(isNear(color.r, 255.0f) && isNear(color.g, 0.0f) && isNear(color.b, 85.0f));
    const Color green = decode(0x07E0, Format::RGB565);
    CHECK(isNear(green.r, 0.0f) && isNear(green.g, 255.0f) && isNear(green.b, 0.0f));
}

void testAddColor() {
    for (const Format format : {Format::RGBA6, Format::RGB565, Format::RGB8}) {
        const std::string note = "format " + std::to_string(static_cast<int>(format));
        // Every level stays as it is without a change
        const u32 mask = format == Format::RGB565 ? 0xFFFF : 0xFFFFFF;
        for (u32 raw = 0; raw < 0x1000000; raw += 0x10203) {
            CHECK_NOTE(addColor(raw & mask, format, {}) == (raw & mask), note);
        }
        // From any color to any other
        const u32 from = 0x5A3C96 & mask, to = 0x96A55A & mask;
        const u32 result = addColor(from, format, decode(to, format) - decode(from, format));
        const u32 alpha = format == Format::RGBA6 ? 0x3F : 0;
        CHECK_NOTE(result == ((to & ~alpha) | (from & alpha)), note);
        // Does not run over into the next channel
        CHECK_NOTE(addColor(from, format, {999, 999, 999}) == ((mask & ~alpha) | (from & alpha)), note);
        CHECK_NOTE(addColor(from, format, {-999, -999, -999}) == (from & alpha), note);
    }
}

void testArea() {
    CHECK(isNear(getArea({{0, 0, 0}, {3, 0, 0}, {0, 0, 4}}), 6.0f));
    CHECK(isNear(getArea({{0, 0, 0}, {1, 1, 1}, {2, 2, 2}}), 0.0f));
}

Triangle makeTriangle(f32 y, f32 change0, f32 change1, f32 change2) {
    return {{{0, y, 0}, {10, y, 0}, {0, y, 10}},
            {{change0, 0, 0}, {change1, 0, 0}, {change2, 0, 0}},
            {{0, change0, 0}, {0, change1, 0}, {0, change2, 0}}};
}

void testGroundQuery() {
    const std::vector<Point> points = {
        {0, 0, 0},        // on a corner
        {2.5f, 0.1f, 5},  // inside
        {9, 0, 9},        // beside the triangle
        {2, 2.9f, 2},     // just near enough
        {2, 50, 2},       // too high
        {-500, 0, 700},   // far away
    };
    GroundQuery query(points);
    query.add(makeTriangle(0.0f, 10.0f, 20.0f, 40.0f));
    CHECK(query.isFound(0) && isNear(query.getChange(0).r, 10.0f));
    CHECK(query.isFound(1) && isNear(query.getChange(1).r, 10.0f * 0.25f + 20.0f * 0.25f + 40.0f * 0.5f));
    CHECK(isNear(query.getSunlitChange(1).g, query.getChange(1).r) && isNear(query.getSunlitChange(1).r, 0.0f));
    CHECK(!query.isFound(2));
    CHECK(query.isFound(3));
    CHECK(!query.isFound(4));
    CHECK(!query.isFound(5));

    // A bridge over the ground only counts for what stands on it, in either order
    Triangle bridge = makeTriangle(3.0f, 70.0f, 70.0f, 70.0f);
    bridge.isIndoors = true;
    query.add(bridge);
    CHECK(query.isIndoors(3) && !query.isIndoors(0));
    CHECK(isNear(query.getChange(3).r, 70.0f));
    CHECK(isNear(query.getChange(0).r, 10.0f));
    query.add(makeTriangle(0.5f, 90.0f, 90.0f, 90.0f));
    CHECK(isNear(query.getChange(3).r, 70.0f));

    // Seen from the side a triangle has no ground
    GroundQuery wall(points);
    wall.add({{{0, 0, 0}, {10, 0, 0}, {5, 10, 0}}, {}});
    CHECK(!wall.isFound(0));

    // Triangles that reach far beyond all the points, and no points at all
    GroundQuery large(points);
    large.add({{{-9000, 0, -9000}, {9000, 0, -9000}, {0, 0, 20000}}, {{5, 0, 0}, {5, 0, 0}, {5, 0, 0}}});
    CHECK(large.isFound(2) && isNear(large.getChange(2).r, 5.0f));
    CHECK(large.isFound(5));
    const std::vector<Point> none;
    GroundQuery empty(none);
    empty.add(makeTriangle(0.0f, 1.0f, 1.0f, 1.0f));

    const std::vector<Point> one = {{1, 0, 1}};
    GroundQuery single(one);
    single.add(makeTriangle(0.0f, 7.0f, 7.0f, 7.0f));
    CHECK(single.isFound(0) && isNear(single.getChange(0).r, 7.0f));
}

void testChangeTo() {
    const Color sand = {200, 180, 120};
    const Color result = sand + getChangeTo(100.0f, sand);
    CHECK(isNear(getBrightness(result), 100.0f));
    CHECK(isNear(result.r - result.b, 80.0f) && isNear(result.r - result.g, 20.0f)); // still sand
}

void testSunlight() {
    CHECK(isNear(getSunlight({-0.5f, 0.71f, -0.5f}), 0.7f)); // faces the sun
    CHECK(isNear(getSunlight({0, 1, 0}), 0.5f));
    CHECK(isNear(getSunlight({0, -1, 0}), 0.0f));
}

void testFront() {
    const Point clockwise = getFront({{0, 0, 0}, {0, 0, -1}, {1, 0, 0}}); // from above
    CHECK(isNear(clockwise.x, 0.0f) && isNear(clockwise.y, 1.0f) && isNear(clockwise.z, 0.0f));
    CHECK(getFront({{0, 0, 0}, {1, 0, 0}, {0, 0, -1}}).y < 0.0f);
}

void testSurfaceBrightness() {
    SurfaceBrightness surfaces;
    const u32 a = surfaces.addSurface(), b = surfaces.addSurface();
    const u32 cave = surfaces.addSurface(), sign = surfaces.addSurface();
    const std::vector<f32> averages = {40, 200, 40, 200};
    for (int i = 0; i < 10; i++) {
        const Point p = {(f32)i, 0, -5};
        surfaces.addCorner(a, p, {90, 90, 90});
        surfaces.addCorner(b, {p.x, 0.01f, p.z}, {95, 90, 90}); // the paint goes on over this edge
        surfaces.addCorner(sign, p, {200, 0, 0});               // but it has one of its own here
        surfaces.addCorner(cave, {p.x, -50, p.z}, {90, 90, 90});
    }
    const std::vector<f32> kept = surfaces.solve(averages, 0.0f);
    CHECK(kept.size() == 4 && isNear(kept[a], 40.0f) && isNear(kept[b], 200.0f));
    const std::vector<f32> levels = surfaces.solve(averages);
    CHECK(isNear(levels[a], levels[b], 5.0f));
    CHECK(isNear(levels[a] + levels[b], 240.0f, 0.5f)); // no light is lost
    CHECK(isNear(levels[cave], 40.0f) && isNear(levels[sign], 200.0f));
    CHECK(SurfaceBrightness().solve({}).empty());
}

} // namespace

int main() {
    testRawColors();
    testDecode();
    testAddColor();
    testArea();
    testGroundQuery();
    testChangeTo();
    testSunlight();
    testFront();
    testSurfaceBrightness();
    return test::finish("test_baked_shading");
}
