// Which edges of a model become round, and how round. See monolib/scn/CurvedTriangles.hpp.

#include "test_support.hpp"

#include <monolib/scn/CurvedDraw.hpp>
#include <monolib/scn/CurvedTriangles.hpp>

#include <chrono>
#include <cmath>
#include <string>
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
    Result find(bool isScenery = false, const IsOutOfReach& isOutOfReach = {}) const {
        return findCurves(places.positions(), triangles, isScenery, isOutOfReach);
    }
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

// A large triangle among tiny ones spans billions of cells, nearly all of them empty.
void testTinyPartsTakeNoTime() {
    Mesh mesh = makePipe(8, true, false);
    for (int i = 0; i < 20000; i++) {
        const Vec at = {5.0f + 0.002f * (float)(i % 200), 0.002f * (float)(i / 200), 0.0f}, up = {0.0f, 0.0f, 1.0f};
        mesh.add({at, at + Vec{0.001f, 0.0f, 0.0f}, at + Vec{0.0f, 0.001f, 0.0f}}, {up, up, up}, false);
    }
    const auto start = std::chrono::steady_clock::now();
    const Result result = mesh.find();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5)); // some hundredths
    CHECK(std::abs(distanceFromAxis(mesh.middle(result, 0, 0)) - 1.0f) < 0.002f);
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

// A round step: a flat top and a wall around it, where each side has one normal all over
Mesh makeStep(int sides, int drawn, float radius) {
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < drawn; i++) {
        const float from = (float)i / sides, to = (float)(i + 1) / sides;
        const Vec side = onCircle((from + to) * 0.5f, 1.0f, 0.0f);
        const Vec a = onCircle(from, radius, 0.5f), b = onCircle(to, radius, 0.5f);
        mesh.addQuad(onCircle(from, radius, 0.0f), onCircle(to, radius, 0.0f), b, a, side, side, side, side);
        mesh.add({a, b, {0.0f, 0.0f, 0.5f}}, {up, up, up});
    }
    return mesh;
}

// A nut on a character stays, but a step with the same shape becomes round.
void testStepOfScenery() {
    const Mesh mesh = makeStep(8, 8, 5.0f);
    const Result ofModel = mesh.find(), ofScenery = mesh.find(true);
    CHECK(ofScenery.rings.size() == 1);
    for (size_t i = 0; i < mesh.triangles.size(); i += 3) {
        CHECK(mesh.bend(ofModel, i, 0) < 1e-4f);
        CHECK(std::abs(distanceFromAxis(mesh.middle(ofScenery, i, 0)) - 5.0f) < 0.01f);     // the foot
        CHECK(std::abs(distanceFromAxis(mesh.middle(ofScenery, i + 2, 0)) - 5.0f) < 0.01f); // the top
        CHECK(mesh.bend(ofScenery, i + 2, 1) < 1e-4f);                                      // to the center
    }
}

// A lower step of which a pillar hides most: three sides are no ring, but go along with the one above.
void testStepBesideRing() {
    Mesh mesh = makeStep(8, 8, 5.0f);
    const size_t first = mesh.triangles.size();
    const Mesh lower = makeStep(8, 3, 7.0f);
    for (size_t i = 0; i < lower.triangles.size(); i++) {
        mesh.add({lower.at(i, 0), lower.at(i, 1), lower.at(i, 2)},
                 {lower.triangles[i].normal[0], lower.triangles[i].normal[1], lower.triangles[i].normal[2]});
    }
    const Result result = mesh.find(true);
    for (size_t i = first; i < mesh.triangles.size(); i += 3) {
        CHECK(std::abs(distanceFromAxis(mesh.middle(result, i, 0)) - 7.0f) < 0.02f);
    }
}

// The side of a large octagon would go out by more than anybody could overlook who walks along it.
void testLargeRingOfSceneryStays() {
    const Mesh mesh = makeStep(8, 8, 20.0f);
    const Result result = mesh.find(true);
    CHECK(result.rings.empty());
    for (size_t i = 0; i < mesh.triangles.size(); i++) {
        CHECK(!result.isBent[i]);
        CHECK(mesh.bend(result, i, 0) == 0.0f);
    }
    // Each half of a side bends little, but the corner between them would have to go out as far
    Mesh split;
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 8; i++) {
        const Vec a = onCircle((float)i / 8, 20.0f, 0.0f), b = onCircle((float)(i + 1) / 8, 20.0f, 0.0f);
        split.add({a, (a + b) * 0.5f, {}}, {up, up, up});
        split.add({(a + b) * 0.5f, b, {}}, {up, up, up});
    }
    for (const Vec& move : split.find(true).moves) {
        CHECK(length(move) == 0.0f);
    }
}

// But a tower or a dome becomes round where nobody can come near.
void testLargeRingOutOfReach() {
    const float kRadius = 100.0f;
    const Mesh mesh = makeStep(8, 8, kRadius);
    const Result round = mesh.find(true, [](const Vec&, float) { return true; });
    CHECK(round.hasLarge && round.rings.size() == 1);
    for (size_t i = 0; i < mesh.triangles.size(); i += 3) {
        CHECK(std::abs(distanceFromAxis(mesh.middle(round, i, 0)) - kRadius) < 0.2f);
    }
    CHECK(!isScaledTooFar(round.reach, 2.0f)); // the size at which it is drawn is part of what was asked
    const Result flat = mesh.find(true, [](const Vec&, float) { return false; });
    CHECK(!flat.hasLarge && flat.rings.empty());

    // Somebody can stand at the corners of one side, and the sides that end there touch them too. All others are round.
    const Vec stand[] = {onCircle(0.0f, kRadius, 0.0f), onCircle(1.0f / 8, kRadius, 0.0f)};
    const auto isFar = [&](const Vec& place, float distance) {
        return length(place - stand[0]) > distance && length(place - stand[1]) > distance;
    };
    const Result partly = mesh.find(true, isFar);
    for (size_t side = 0; side < 8; side++) {
        const bool isNear = side == 0 || side == 1 || side == 7;
        CHECK_NOTE((mesh.bend(partly, side * 3, 0) < 1e-3f) == isNear, std::to_string(side));
    }

    // The sky is a ring as well
    CHECK(makeStep(8, 8, 5000.0f).find(true, [](const Vec&, float) { return true; }).rings.empty());
}

// The corner in the middle of a side moves as far as the side bends.
void testSplitSideOutOfReach() {
    const float kRadius = 100.0f;
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    const auto at = [&](int i) { return onCircle((float)i / 8, kRadius, 0.0f); };
    for (int i = 0; i < 8; i++) {
        mesh.add({at(i), (at(i) + at(i + 1)) * 0.5f, {}}, {up, up, up});
        mesh.add({(at(i) + at(i + 1)) * 0.5f, at(i + 1), {}}, {up, up, up});
    }
    const Vec stand = (at(0) + at(1)) * 0.5f;
    const Result result = mesh.find(true, [&](const Vec& place, float distance) { return length(place - stand) > distance; });
    for (size_t side = 0; side < 8; side++) {
        const float move = length(result.moves[mesh.triangles[side * 2].place[1]]);
        CHECK_NOTE(side == 0 ? move == 0.0f : move > 7.0f, std::to_string(side));
    }
}

// Large stairs whose corners are not at the same distances
void testLargeUnevenStairs() {
    const float kTurns[] = {0.0f, 0.05f, 0.08f, 0.13f, 0.165f, 0.215f, 0.25f, 0.30f};
    Mesh mesh;
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 7; i++) {
        const auto at = [&](int k, float radius) { return onCircle(kTurns[k], radius, 0.0f); };
        mesh.addQuad(at(i, 200.0f), at(i + 1, 200.0f), at(i + 1, 160.0f), at(i, 160.0f), up, up, up, up);
    }
    const Result round = mesh.find(true, [](const Vec&, float) { return true; });
    for (size_t i = 0; i < mesh.triangles.size(); i += 2) {
        CHECK(std::abs(distanceFromAxis(mesh.middle(round, i, 0)) - 200.0f) < 0.4f);
    }
    CHECK(mesh.find(true, [](const Vec&, float) { return false; }).rings.empty());
}

// What is asked about has to enclose all that is added.
void testReachOfLargeRing() {
    const float kRadius = 100.0f;
    const Mesh mesh = makeStep(8, 8, kRadius);
    std::vector<std::pair<Vec, float>> asked;
    const Result result = mesh.find(true, [&](const Vec& place, float distance) {
        asked.emplace_back(place, distance);
        return true;
    });
    CHECK(result.hasLarge);
    for (int i = 0; i < 80; i++) {
        const Vec rim = onCircle((float)i / 80, kRadius + 2.0f, 0.0f); // somebody beside it
        CHECK(std::any_of(asked.begin(), asked.end(), [&](const auto& one) { return length(one.first - rim) < one.second; }));
    }
}

// Something wider beside a large ring goes along with it, but not where somebody can come near to what is wider.
void testArcBesideLargeRing() {
    Mesh mesh = makeStep(8, 8, 100.0f);
    const size_t first = mesh.triangles.size();
    const Mesh wide = makeStep(8, 3, 140.0f);
    for (size_t i = 0; i < wide.triangles.size(); i++) {
        mesh.add({wide.at(i, 0), wide.at(i, 1), wide.at(i, 2)},
                 {wide.triangles[i].normal[0], wide.triangles[i].normal[1], wide.triangles[i].normal[2]});
    }
    const Result all = mesh.find(true, [](const Vec&, float) { return true; });
    CHECK(mesh.bend(all, first, 0) > 5.0f);
    const Result inner = mesh.find(true, [](const Vec& place, float) { return distanceFromAxis(place) < 101.0f; });
    CHECK(mesh.bend(inner, 0, 0) > 5.0f);
    for (size_t i = first; i < mesh.triangles.size(); i++) {
        for (int edge = 0; edge < 3; edge++) {
            CHECK(mesh.bend(inner, i, edge) <= 1.05f * kMostSceneryBulge);
        }
    }

    // Something narrower bends more for its length, and its place counts as it is in the end
    Mesh other = makeStep(8, 8, 100.0f);
    const Mesh narrow = makeStep(8, 3, 60.0f);
    for (size_t i = 0; i < narrow.triangles.size(); i++) {
        other.add({narrow.at(i, 0), narrow.at(i, 1), narrow.at(i, 2)},
                  {narrow.triangles[i].normal[0], narrow.triangles[i].normal[1], narrow.triangles[i].normal[2]});
    }
    const auto findWithin = [&](float free) {
        return other.find(true, [&](const Vec& place, float distance) { return distanceFromAxis(place) > 70.0f || distance < free; });
    };
    CHECK(other.bend(findWithin(16.0f), first, 0) > 4.0f);
    CHECK(other.bend(findWithin(14.5f), first, 0) < 1e-3f);
}

// Stairs whose corners are on a circle, but not at the same distances
void testUnevenStairs() {
    const float kTurns[] = {0.0f, 0.05f, 0.08f, 0.13f, 0.165f, 0.215f, 0.25f, 0.30f};
    const auto make = [&](float wrong) {
        Mesh mesh;
        const Vec up = {0.0f, 0.0f, 1.0f};
        for (int i = 0; i < 7; i++) {
            const auto at = [&](int k, float radius) { return onCircle(kTurns[k], radius + (k % 2 != 0 ? wrong : 0.0f), 0.0f); };
            mesh.addQuad(at(i, 10.0f), at(i + 1, 10.0f), at(i + 1, 8.0f), at(i, 8.0f), up, up, up, up);
        }
        return mesh;
    };
    const Mesh stairs = make(0.0f);
    const Result round = stairs.find(true);
    for (size_t i = 0; i < stairs.triangles.size(); i += 2) {
        CHECK(std::abs(distanceFromAxis(stairs.middle(round, i, 0)) - 10.0f) < 0.02f);
    }
    for (const bool isBent : stairs.find(false).isBent) {
        CHECK(isBent); // of a model all triangles are drawn the same way, even if they are straight
    }
    for (const float wrong : {0.4f, 0.22f}) { // a zigzag, and one that bends the same way all along but is not round
        for (const bool isBent : make(wrong).find(true).isBent) {
            CHECK(!isBent);
        }
    }
}

// Only what touches a ring is drawn in the slower way, and a wall beside it stays straight.
void testStraightScenery() {
    Mesh mesh = makeStep(8, 8, 5.0f);
    const size_t first = mesh.triangles.size();
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 4; i++) {
        const float y = 2.0f * (float)i - 4.0f;
        mesh.addQuad({6.0f, y, 0.5f}, {6.0f, y + 2.0f, 0.5f}, {9.0f, y + 2.0f, 0.5f}, {9.0f, y, 0.5f}, up, up, up, up);
    }
    const Result result = mesh.find(true);
    for (size_t i = 0; i < mesh.triangles.size(); i++) {
        CHECK_NOTE(result.isBent[i] == (i < first), std::to_string(i));
    }
}

void testDistanceOfRing() {
    Ring ring;
    ring.center = {100.0f, 0.0f, 0.0f};
    ring.axis = {0.0f, 1.0f, 0.0f};
    ring.leastRadius = 8.0f, ring.mostRadius = 10.0f;
    ring.leastHeight = -1.0f, ring.mostHeight = 1.0f;
    ring.least = {90.0f, -1.0f, -10.0f}, ring.most = {110.0f, 1.0f, 10.0f};
    ring.bulge = 0.4f;
    CHECK(std::abs(ring.findDistance({100.0f, 0.0f, 0.0f}) - 8.0f) < 1e-4f); // in the middle of a place
    CHECK(ring.findDistance({109.0f, 0.5f, 0.0f}) == 0.0f);
    CHECK(std::abs(ring.findDistance({100.0f, 5.0f, 13.0f}) - 5.0f) < 1e-4f); // 3 out and 4 up
    CHECK(std::abs(findLargestBulge({ring}, {100.0f, 0.0f, 0.0f}) - 0.05f) < 1e-5f);
    Ring farther = ring;
    farther.center.x = 300.0f;
    farther.least.x = 290.0f, farther.most.x = 310.0f;
    CHECK(findLargestBulge({farther, ring}, {100.0f, 0.0f, 0.0f}) == findLargestBulge({ring}, {100.0f, 0.0f, 0.0f}));
    CHECK(findLargestBulge({}, {0.0f, 0.0f, 0.0f}) == 0.0f);
    // Only a piece of it, and the eye is close to where another one is
    ring.most.x = 92.0f;
    CHECK(std::abs(ring.findDistance({109.0f, 0.0f, 0.0f}) - 17.0f) < 1e-4f);
}

void testRingsInView() {
    Ring ring;
    ring.least = {-1.0f, -1.0f, 9.0f}, ring.most = {1.0f, 1.0f, 11.0f};
    ring.center = {0.0f, 0.0f, 10.0f};
    ring.axis = {0.0f, 1.0f, 0.0f};
    ring.leastRadius = 0.5f, ring.mostRadius = 1.0f, ring.leastHeight = -1.0f, ring.mostHeight = 1.0f;
    ring.bulge = 0.1f;
    const auto canSee = [&](const Vec& eye, const Vec& forward) { return View{eye, forward, 1.0f}.canSee(ring); };
    CHECK(canSee({}, {0.0f, 0.0f, 1.0f}));
    CHECK(!canSee({}, {0.0f, 0.0f, -1.0f}));
    CHECK(!canSee({}, {1.0f, 0.0f, 0.0f}));
    CHECK(canSee({11.5f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f})); // only its edge
    CHECK(!canSee({13.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}));
    CHECK(canSee({0.0f, 0.0f, 10.0f}, {1.0f, 0.0f, 0.0f})); // from inside
    Ring other = ring;
    other.region = 2;
    other.least.z = -11.0f, other.most.z = -9.0f, other.center.z = -10.0f;
    std::vector<float> regions(3, 1.0f);
    const View view = {{}, {0.0f, 0.0f, 1.0f}, 1.0f};
    findBulges({ring, other}, view, 0.0f, &regions);
    CHECK(regions[0] > 0.01f && regions[1] == 0.0f && regions[2] == 0.0f);
    // In a reflection also what is behind the camera is round, but no finer than that
    const float seen = regions[0];
    findBulges({ring, other}, view, 0.002f, &regions);
    CHECK(regions[0] == seen && regions[1] == 0.0f && regions[2] == 0.002f);
    findBulges({ring, other}, view, 1.0f, &regions);
    CHECK(std::abs(regions[2] - seen) < 1e-6f);
}

// A small step that is drawn in a larger size must not go out farther than others.
void testReachOfScenery() {
    const float reach = makeStep(8, 8, 5.0f).find(true).reach;
    CHECK(std::abs(reach - 5.0f * (1.0f - std::cos(kPi / 8))) < 0.01f);
    CHECK(!isScaledTooFar(reach, 1.0f));
    CHECK(isScaledTooFar(reach, 4.0f));
    // Here each half of a side bends less than the corner between them moves
    Mesh split;
    const Vec up = {0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 8; i++) {
        const Vec a = onCircle((float)i / 8, 5.0f, 0.0f), b = onCircle((float)(i + 1) / 8, 5.0f, 0.0f);
        split.add({a, (a + b) * 0.5f, {}}, {up, up, up});
        split.add({(a + b) * 0.5f, b, {}}, {up, up, up});
    }
    CHECK(std::abs(split.find(true).reach - reach) < 0.01f);
}

// Steps that are far apart can have a number of parts of their own, but not the sides of one.
void testRegions() {
    Mesh mesh = makeStep(8, 8, 5.0f);
    const size_t first = mesh.triangles.size();
    const Mesh other = makeStep(8, 8, 5.0f);
    for (size_t i = 0; i < first; i++) {
        const Vec away = {100.0f, 0.0f, 0.0f};
        mesh.add({other.at(i, 0) + away, other.at(i, 1) + away, other.at(i, 2) + away},
                 {other.triangles[i].normal[0], other.triangles[i].normal[1], other.triangles[i].normal[2]});
    }
    const Result result = mesh.find(true);
    CHECK(result.regionCount == 2);
    CHECK(result.rings.size() == 2);
    for (size_t i = 0; i < mesh.triangles.size(); i++) {
        CHECK(result.region[i] == result.region[i < first ? 0 : first]);
    }
    CHECK(result.region[0] != result.region[first]);
}

// A line beside a ring whose radius grows a lot on the way would go out far more than the ring.
void testArcsOfSceneryHaveALimit() {
    Mesh mesh = makeStep(8, 8, 10.0f);
    const size_t first = mesh.triangles.size();
    const Mesh wide = makeStep(8, 8, 20.0f);
    for (size_t i = 0; i < wide.triangles.size(); i++) {
        mesh.add({wide.at(i, 0), wide.at(i, 1), wide.at(i, 2)},
                 {wide.triangles[i].normal[0], wide.triangles[i].normal[1], wide.triangles[i].normal[2]});
    }
    const Result result = mesh.find(true);
    CHECK(mesh.bend(result, 0, 0) > 0.5f); // the ring itself
    for (size_t i = first; i < mesh.triangles.size(); i++) {
        for (int edge = 0; edge < 3; edge++) {
            CHECK(mesh.bend(result, i, edge) <= 1.05f * kMostSceneryBulge);
        }
    }
    // Also where nobody can come near, as long as there is no large ring
    Mesh part = makeStep(8, 8, 10.0f);
    const Mesh sides = makeStep(8, 3, 20.0f);
    for (size_t i = 0; i < sides.triangles.size(); i++) {
        part.add({sides.at(i, 0), sides.at(i, 1), sides.at(i, 2)},
                 {sides.triangles[i].normal[0], sides.triangles[i].normal[1], sides.triangles[i].normal[2]});
    }
    CHECK(!part.find(true, [](const Vec&, float) { return true; }).hasLarge);
}

// For each draw its kind, the first byte of its first vertex, and how many triangles and moves it has
struct Draw {
    bool isCurved;
    uint8_t first;
    uint32_t count, moves;
    bool operator==(const Draw&) const = default;
};
std::vector<Draw> s_draws;

// Reads what is in front of it in the list, and leaves the list empty.
void takeStraight(std::vector<uint8_t>& list) {
    for (size_t at = 0; at + 3 < list.size();) {
        CHECK(list[at] == (0x90 | 2));
        const uint32_t vertices = list[at + 1] << 8 | list[at + 2];
        s_draws.push_back({false, list[at + 3], vertices / 3, 0});
        at += 3 + vertices; // one byte for each
    }
    list.clear();
}

void appendDraw(std::vector<uint8_t>& list, uint32_t format, const std::vector<uint8_t>& vertices,
                const std::vector<uint32_t>& curves, const std::vector<uint32_t>& moves, uint32_t count) {
    takeStraight(list);
    CHECK(format == 2 && vertices.size() == count * 3 && curves.size() == count * 10 && moves.size() % 2 == 0);
    s_draws.push_back({true, vertices[0], count, static_cast<uint32_t>(moves.size() / 2)});
}

// `kinds` has an s or a c for each triangle.
std::vector<Draw> drawAll(const std::string& kinds, bool keepsOrder, bool moves) {
    s_draws.clear();
    std::vector<uint8_t> list;
    CurvedDraw draw(list, 2, keepsOrder, appendDraw);
    for (size_t i = 0; i < kinds.size(); i++) {
        const uint8_t vertex = static_cast<uint8_t>(i);
        const uint8_t* const corners[3] = {&vertex, &vertex, &vertex};
        if (kinds[i] == 's') {
            draw.addStraight(corners, 1);
            continue;
        }
        const Vec handles[6] = {}, move = {moves ? 1.0f : 0.0f, 0.0f, 0.0f}, all[3] = {move, move, move};
        const uint64_t ids[3] = {i * 2, i * 2 + 1, i * 2 + 2}; // each shares one corner with the next
        draw.addCurved(corners, 1, handles, all, ids, 0);
    }
    draw.end();
    takeStraight(list);
    return s_draws;
}

void testOrderOfDraws() {
    using Draws = std::vector<Draw>;
    CHECK(drawAll("sscsc", false, false) == (Draws{{false, 0, 3, 0}, {true, 2, 2, 0}}));
    CHECK(drawAll("sscsc", true, false) == (Draws{{false, 0, 2, 0}, {true, 2, 1, 0}, {false, 3, 1, 0}, {true, 4, 1, 0}}));
    CHECK(drawAll("cc", false, true) == (Draws{{true, 0, 2, 5}}));
    CHECK(drawAll("", false, false).empty());
}

// Each region is a draw of its own, and the list knows where each number of steps belongs.
void testRegionsOfDraws() {
    std::vector<uint8_t> list;
    std::vector<CurvedDraw::Steps> steps;
    const auto append = [](std::vector<uint8_t>& out, uint32_t, const std::vector<uint8_t>& vertices,
                           const std::vector<uint32_t>&, const std::vector<uint32_t>&, uint32_t) {
        out.push_back('c');
        out.insert(out.end(), vertices.begin(), vertices.end());
    };
    CurvedDraw draw(list, 2, false, append);
    draw.useRegions([](std::vector<uint8_t>& out) { out.insert(out.end(), {'n', '?'}); }, &steps);
    const Vec none[6] = {}, still[3] = {};
    const uint64_t ids[3] = {0, 1, 2};
    for (const auto& [region, vertex] : {std::pair(4u, 'x'), std::pair(4u, 'y'), std::pair(7u, 'z')}) {
        const uint8_t byte = static_cast<uint8_t>(vertex);
        const uint8_t* const corners[3] = {&byte, &byte, &byte};
        draw.setRegion(region);
        draw.addCurved(corners, 1, none, still, ids, 0);
    }
    draw.end();
    CHECK(steps.size() == 2 && steps[0].region == 4 && steps[1].region == 7);
    for (const auto& [offset, region] : steps) {
        list[offset] = static_cast<uint8_t>('0' + region);
    }
    CHECK(std::string(list.begin(), list.end()) == "n4cxxxyyyn7czzz");
}

// The number of a move has 9 bits, and that of vertices 16.
void testLimitsOfDraws() {
    uint32_t count = 0;
    for (const Draw& draw : drawAll(std::string(1000, 'c'), false, true)) {
        CHECK(draw.moves <= CurvedDraw::MAX_MOVES);
        count += draw.count;
    }
    CHECK(count == 1000);
    const std::vector<Draw> straight = drawAll(std::string(21846, 's'), false, false);
    CHECK(straight.size() == 2 && straight[0].count == 21845 && straight[1].count == 1);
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
    testTinyPartsTakeNoTime();
    testSlotKeepsItsLongSides();
    testRigidBarStays();
    testFingerKeepsItsThickness();
    testNeighborsAgree();
    testStepOfScenery();
    testStepBesideRing();
    testLargeRingOfSceneryStays();
    testLargeRingOutOfReach();
    testReachOfLargeRing();
    testSplitSideOutOfReach();
    testLargeUnevenStairs();
    testArcBesideLargeRing();
    testUnevenStairs();
    testStraightScenery();
    testDistanceOfRing();
    testRingsInView();
    testRegions();
    testReachOfScenery();
    testArcsOfSceneryHaveALimit();
    testRegionsOfDraws();
    testOrderOfDraws();
    testLimitsOfDraws();
    testHalf();
    return test::finish("curved_triangles");
}
