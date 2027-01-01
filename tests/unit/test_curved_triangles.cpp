// Which edges of a model become round, and how round. See monolib/scn/CurvedTriangles.hpp.

#include "test_support.hpp"

#include <monolib/scn/CurvedTriangles.hpp>

#include <cmath>
#include <vector>

using namespace curved_triangles;

namespace {

const float kPi = 3.14159265f;

struct Mesh {
    Places places{1e-4f};
    std::vector<Triangle> triangles;

    void add(const Vec (&corners)[3], const Vec (&normals)[3], bool isRigid = true) {
        Triangle triangle;
        for (int i = 0; i < 3; i++) {
            triangle.place[i] = places.find(corners[i]);
            triangle.normal[i] = normals[i];
        }
        triangle.isRigid = isRigid;
        triangles.push_back(triangle);
    }
    void addQuad(const Vec& a, const Vec& b, const Vec& c, const Vec& d, const Vec& na, const Vec& nb, const Vec& nc,
                 const Vec& nd, bool isRigid = true) {
        add({a, b, c}, {na, nb, nc}, isRigid);
        add({a, c, d}, {na, nc, nd}, isRigid);
    }
    Result find() const { return findCurves(places.positions(), triangles); }
    const Vec& at(size_t triangle, int corner) const { return places.positions()[triangles[triangle].place[corner % 3]]; }
    Vec end(const Result& result, size_t triangle, int corner) const {
        return at(triangle, corner) + result.moves[triangles[triangle].place[corner % 3]];
    }
    // The middle of the curve of an edge
    Vec middle(const Result& result, size_t triangle, int edge) const {
        const Vec a = end(result, triangle, edge), b = end(result, triangle, edge + 1);
        const Curves& curves = result.curves[triangle];
        return (a + b) * 0.5f + (curves.handle[edge * 2] + curves.handle[edge * 2 + 1]) * 0.375f;
    }
    float bend(const Result& result, size_t triangle, int edge) const {
        return length(middle(result, triangle, edge) - (at(triangle, edge) + at(triangle, edge + 1)) * 0.5f);
    }
};

Vec onCircle(float turns, float radius, float z) {
    return {radius * std::cos(turns * 2.0f * kPi), radius * std::sin(turns * 2.0f * kPi), z};
}

float distanceFromAxis(const Vec& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

// The wall of a pipe, whose normals are either round or one for each side
Mesh makePipe(int sides, bool isSmooth, bool isRigid) {
    Mesh mesh;
    for (int i = 0; i < sides; i++) {
        const float from = (float)i / sides, to = (float)(i + 1) / sides;
        const Vec side = onCircle((from + to) * 0.5f, 1.0f, 0.0f);
        const Vec n0 = isSmooth ? onCircle(from, 1.0f, 0.0f) : side, n1 = isSmooth ? onCircle(to, 1.0f, 0.0f) : side;
        mesh.addQuad(onCircle(from, 1.0f, 0.0f), onCircle(to, 1.0f, 0.0f), onCircle(to, 1.0f, 3.0f),
                     onCircle(from, 1.0f, 3.0f), n0, n1, n1, n0, isRigid);
    }
    return mesh;
}

void testPipeBecomesRound() {
    for (const int sides : {6, 8, 12}) {
        for (const bool isRigid : {false, true}) {
            const Mesh mesh = makePipe(sides, true, isRigid);
            const Result result = mesh.find();
            for (size_t i = 0; i < mesh.triangles.size(); i += 2) {
                const float radius = distanceFromAxis(mesh.middle(result, i, 0));
                CHECK_NOTE(std::abs(radius - 1.0f) < 0.002f, std::to_string(sides)); // straight: 0.87 with six
                CHECK_NOTE(mesh.bend(result, i, 1) < 1e-4f, std::to_string(sides));  // along the pipe
            }
            CHECK_NOTE(result.bulge > 0.5f * (1.0f - std::cos(kPi / sides)), std::to_string(sides));
        }
    }
}

void testFlatSidesStay() {
    for (const int sides : {4, 6, 8}) {
        const Mesh mesh = makePipe(sides, false, true);
        const Result result = mesh.find();
        for (size_t i = 0; i < mesh.triangles.size(); i++) {
            for (int edge = 0; edge < 3; edge++) {
                CHECK_NOTE(mesh.bend(result, i, edge) < 1e-4f, std::to_string(sides));
            }
        }
        CHECK_NOTE(result.bulge < 1e-4f, std::to_string(sides));
    }
}

// A cube whose normals are the average of its sides must not become a ball.
void testSmoothCubeStays() {
    const Mesh mesh = makePipe(4, true, false);
    CHECK(mesh.find().bulge < 0.01f); // a ball: 0.29
}

// A band that is drawn on something flat: only its shape tells that it is a ring.
void testFlatRing() {
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    const int kSides = 12;
    for (int i = 0; i < kSides; i++) {
        const float from = (float)i / kSides, to = (float)(i + 1) / kSides;
        mesh.addQuad(onCircle(from, 2.0f, 0.0f), onCircle(to, 2.0f, 0.0f), onCircle(to, 1.6f, 0.0f),
                     onCircle(from, 1.6f, 0.0f), up, up, up, up);
    }
    const Result result = mesh.find();
    for (size_t i = 0; i < mesh.triangles.size(); i += 2) {
        CHECK(std::abs(distanceFromAxis(mesh.middle(result, i, 0)) - 2.0f) < 0.002f);
        CHECK(std::abs(distanceFromAxis(mesh.middle(result, i + 1, 1)) - 1.6f) < 0.002f);
        CHECK(mesh.bend(result, i, 1) < 1e-4f); // across the band
        // The line between both triangles lies in the middle of the band, as far out as on a real one
        CHECK(std::abs(distanceFromAxis(mesh.middle(result, i, 2)) - 1.8f) < 0.01f);
    }
}

// Where a blade begins at a ring, one of its sides has another corner in the middle. It has to go out to the circle.
void testSplitSideOfRing() {
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    const int kSides = 12;
    for (int i = 0; i < kSides; i++) {
        const Vec a = onCircle((float)i / kSides, 2.0f, 0.0f), b = onCircle((float)(i + 1) / kSides, 2.0f, 0.0f);
        const Vec c = onCircle((float)(i + 1) / kSides, 1.6f, 0.0f), d = onCircle((float)i / kSides, 1.6f, 0.0f);
        if (i != 5) {
            mesh.addQuad(a, b, c, d, up, up, up, up);
            continue;
        }
        const Vec between = (a + b) * 0.5f;
        mesh.add({d, a, between}, {up, up, up});
        mesh.add({d, between, c}, {up, up, up});
        mesh.add({c, between, b}, {up, up, up});
        const Vec tip = onCircle(5.5f / kSides, 4.0f, 0.0f);
        mesh.add({a, tip, between}, {up, up, up}); // the blade
        mesh.add({between, tip, b}, {up, up, up});
    }
    const Result result = mesh.find();
    int moved = 0;
    for (const Vec& move : result.moves) {
        moved += length(move) > 1e-5f;
    }
    CHECK(moved == 1);
    const size_t first = 5 * 2;
    CHECK(std::abs(distanceFromAxis(mesh.end(result, first, 2)) - 2.0f) < 1e-4f);
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, first, 1)) - 2.0f) < 0.002f);
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, first + 2, 1)) - 2.0f) < 0.002f);
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, first, 2)) - 1.8f) < 0.01f); // the lines across
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, first + 1, 1)) - 1.8f) < 0.01f);
}

// What holds a ring: a bevel whose edges go away from it at both ends. They must not meet in a corner.
void testArcBesideRing() {
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 12; i++) {
        mesh.addQuad(onCircle(i / 12.0f, 1.0f, 0.0f), onCircle((i + 1) / 12.0f, 1.0f, 0.0f),
                     onCircle((i + 1) / 12.0f, 0.8f, 0.0f), onCircle(i / 12.0f, 0.8f, 0.0f), up, up, up, up);
    }
    const float radii[] = {1.5f, 1.3f, 1.3f, 1.45f};
    for (int i = 0; i < 3; i++) {
        mesh.addQuad(onCircle(i / 12.0f, radii[i], 0.1f), onCircle((i + 1) / 12.0f, radii[i + 1], 0.1f),
                     onCircle((i + 1) / 12.0f, radii[i + 1] + 0.5f, -0.2f), onCircle(i / 12.0f, radii[i] + 0.5f, -0.2f),
                     up, up, up, up);
    }
    const Result result = mesh.find();
    for (int i = 0; i < 2; i++) {
        const Curves &mine = result.curves[24 + i * 2], &next = result.curves[24 + i * 2 + 2];
        const float straight = -dot(normalize(mine.handle[1]), normalize(next.handle[0]));
        CHECK_NOTE(straight > 0.9999f, std::to_string(i));
        CHECK(mesh.bend(result, 24 + i * 2, 0) > 0.02f);
    }
}

// An eye stays as it is, but where it meets the skin it goes along: otherwise there would be a gap.
void testFlatTriangles() {
    Mesh mesh = makePipe(8, true, false);
    mesh.triangles[0].isFlat = mesh.triangles[1].isFlat = true;
    const Result result = mesh.find();
    CHECK(mesh.bend(result, 0, 0) < 1e-4f); // only it has this one
    CHECK(mesh.bend(result, 0, 2) < 1e-4f); // the line between both
    CHECK(mesh.bend(result, 2, 0) > 0.05f);
}

// Both triangles at an edge have to agree that it stays straight, also if only one of them says so.
void testStraightEdge() {
    Mesh mesh = makePipe(8, true, false);
    mesh.triangles[0].isStraight[2] = true; // the line across the first side
    const Result result = mesh.find();
    CHECK(mesh.bend(result, 0, 2) < 1e-4f);
    CHECK(mesh.bend(result, 1, 0) < 1e-4f);
    CHECK(mesh.bend(result, 2, 2) > 0.05f);
}

// A badge closely above a sleeve has to stay in front of it, and the other sides of the sleeve are not changed.
void testBadgeStaysVisible() {
    Mesh mesh = makePipe(8, true, false);
    const float flat = std::cos(kPi / 8.0f); // where the middle of a side is
    const float height = 0.02f;              // it would bend by 0.076
    const Vec out = onCircle(0.5f / 8.0f, 1.0f, 0.0f), along = {0.0f, 0.0f, 0.3f};
    const Vec across = normalize(cross(out, along)) * 0.3f, middle = out * (flat + height) + Vec{0.0f, 0.0f, 1.5f};
    mesh.addQuad(middle - across - along, middle + across - along, middle + across + along, middle - across + along, out,
                 out, out, out, false);
    const Result result = mesh.find();
    // The line across the side goes below the badge
    CHECK(distanceFromAxis(mesh.middle(result, 0, 2)) < flat + height);
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, 4, 2)) - 1.0f) < 0.01f);
}

// The same with something above it that is far larger than the rest, and would be in a great many cells of the grid.
void testLargeSheetStaysVisible() {
    Mesh mesh = makePipe(8, true, false);
    for (int i = 0; i < 2000; i++) { // small parts, which make the cells small
        const Vec at = {5.0f + 0.01f * (float)(i % 50), 0.01f * (float)(i / 50), 0.0f}, up = {0.0f, 0.0f, 1.0f};
        mesh.add({at, at + Vec{0.01f, 0.0f, 0.0f}, at + Vec{0.0f, 0.01f, 0.0f}}, {up, up, up}, false);
    }
    const float flat = std::cos(kPi / 8.0f), height = 0.02f;
    const Vec out = onCircle(0.5f / 8.0f, 1.0f, 0.0f), along = {0.0f, 0.0f, 40.0f};
    const Vec across = normalize(cross(out, along)) * 40.0f, middle = out * (flat + height) + Vec{0.0f, 0.0f, 1.5f};
    mesh.addQuad(middle - across - along, middle + across - along, middle + across + along, middle - across + along, out,
                 out, out, out, false);
    CHECK(distanceFromAxis(mesh.middle(mesh.find(), 0, 2)) < flat + height);
}

// A slot with long sides has the same averaged normals as an octagon.
void testSlotKeepsItsLongSides() {
    const Vec corners[] = {{-3.0f, 1.0f, 0.0f}, {-4.0f, 0.0f, 0.0f}, {-3.0f, -1.0f, 0.0f},
                           {3.0f, -1.0f, 0.0f}, {4.0f, 0.0f, 0.0f},  {3.0f, 1.0f, 0.0f}};
    const Vec deep = {0.0f, 0.0f, -1.0f}, up = {0.0f, 0.0f, 1.0f};
    const auto normal = [&](int i) { // the average of both sides, towards the middle
        const Vec before = normalize(corners[i % 6] - corners[(i + 5) % 6]);
        const Vec after = normalize(corners[(i + 1) % 6] - corners[i % 6]);
        return normalize(cross(up, before + after));
    };
    Mesh mesh;
    for (int i = 0; i < 6; i++) {
        const Vec a = corners[i], b = corners[(i + 1) % 6];
        mesh.addQuad(a, b, b + deep, a + deep, normal(i), normal(i + 1), normal(i + 1), normal(i));
    }
    const Result result = mesh.find();
    CHECK(mesh.bend(result, 2 * 2, 0) < 1e-4f);
    CHECK(mesh.bend(result, 5 * 2, 0) < 1e-4f);
}

// A bar that is only round at one end would bulge.
void testRigidBarStays() {
    const Vec up = {0.0f, 0.0f, 1.0f}, leaning = normalize({0.5f, 0.0f, 1.0f});
    for (const int kind : {0, 1, 2}) {
        const bool isRigid = kind == 1, isSteady = kind == 2;
        Mesh mesh;
        mesh.addQuad({0.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, {5.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, up, leaning, leaning,
                     up, isRigid);
        mesh.triangles[0].isSteady = isSteady;
        CHECK((mesh.bend(mesh.find(), 0, 0) < 1e-4f) == (isRigid || isSteady));
    }
}

// Or there would be gaps between them.
// A finger whose normals lean at the knuckle and at the tip. It is round, but must not swell in between.
void testFingerKeepsItsThickness() {
    const int kSides = 8;
    Mesh mesh;
    const auto lean = [](float turns, float by) { return normalize(onCircle(turns, 1.0f, by)); };
    for (int i = 0; i < kSides; i++) {
        const float from = (float)i / kSides, to = (float)(i + 1) / kSides;
        mesh.addQuad(onCircle(from, 1.0f, 0.0f), onCircle(to, 1.0f, 0.0f), onCircle(to, 0.8f, 3.0f),
                     onCircle(from, 0.8f, 3.0f), lean(from, -0.4f), lean(to, -0.4f), lean(to, 0.4f), lean(from, 0.4f), false);
    }
    const Result swollen = mesh.find();
    for (Triangle& triangle : mesh.triangles) {
        triangle.limb = {0.0f, 0.0f, 1.0f};
    }
    const Result result = mesh.find();
    for (size_t i = 0; i < mesh.triangles.size(); i += 2) {
        CHECK(mesh.bend(swollen, i, 1) > 0.15f); // or this mesh would show nothing
        CHECK(mesh.bend(result, i, 1) < 0.01f);
        const float radius = distanceFromAxis(mesh.middle(result, i, 0));
        CHECK_NOTE(std::abs(radius - 1.0f) < 0.02f, std::to_string(radius)); // straight: 0.92
    }
}

void testNeighborsAgree() {
    const Mesh mesh = makePipe(8, true, true);
    const Result result = mesh.find();
    int shared = 0;
    for (size_t i = 0; i < mesh.triangles.size(); i++) {
        for (size_t j = i + 1; j < mesh.triangles.size(); j++) {
            for (int e = 0; e < 9; e++) {
                const int a = e / 3, b = e % 3;
                const Triangle &one = mesh.triangles[i], &other = mesh.triangles[j];
                if (one.place[a] != other.place[(b + 1) % 3] || one.place[(a + 1) % 3] != other.place[b]) {
                    continue;
                }
                shared++;
                const Curves &mine = result.curves[i], &theirs = result.curves[j];
                CHECK(length(mine.handle[a * 2] - theirs.handle[b * 2 + 1]) == 0.0f);
                CHECK(length(mine.handle[a * 2 + 1] - theirs.handle[b * 2]) == 0.0f);
                CHECK((mine.reversed >> a & 1) != (theirs.reversed >> b & 1));
            }
        }
    }
    CHECK(shared == 16);
}

void testHalf() {
    CHECK(toHalf(0.0f) == 0x0000);
    CHECK(toHalf(1.0f) == 0x3C00);
    CHECK(toHalf(-2.0f) == 0xC000);
    CHECK(toHalf(0.5f) == 0x3800);
    CHECK(toHalf(65504.0f) == 0x7BFF);
    CHECK(toHalf(70000.0f) == 0x7BFF); // no infinity, and no number that means something else
    CHECK(toHalf(-1e9f) == 0xFBFF);
    CHECK(toHalf(-HUGE_VALF) == 0xFBFF);
    CHECK(toHalf(0.99999f) == 0x3C00); // rounded up into the next exponent
    CHECK(toHalf(std::ldexp(1.0f, -14)) == 0x0400);
    CHECK(toHalf(std::ldexp(1.0f, -24)) == 0x0001);
    CHECK(toHalf(std::nanf("")) == 0x0000 || toHalf(std::nanf("")) == 0x8000);
}

} // namespace

int main() {
    testPipeBecomesRound();
    testFlatSidesStay();
    testSmoothCubeStays();
    testFlatRing();
    testSplitSideOfRing();
    testArcBesideRing();
    testFlatTriangles();
    testStraightEdge();
    testBadgeStaysVisible();
    testLargeSheetStaysVisible();
    testSlotKeepsItsLongSides();
    testRigidBarStays();
    testFingerKeepsItsThickness();
    testNeighborsAgree();
    testHalf();
    return test::finish("curved_triangles");
}
