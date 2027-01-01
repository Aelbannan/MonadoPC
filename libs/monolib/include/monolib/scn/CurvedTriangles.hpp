#pragma once

// Finds out where the triangles of a model are only there because a round thing had to be made of few of them, and how
// their edges would have to bend. Knows nothing of the game, so that tests can use it.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace curved_triangles {

struct Vec {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline Vec operator+(const Vec& a, const Vec& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(const Vec& a, float f) { return {a.x * f, a.y * f, a.z * f}; }
inline float dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(const Vec& a, const Vec& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec& a) { return std::sqrt(dot(a, a)); }
inline Vec normalize(const Vec& a) {
    const float size = length(a);
    return size > 1e-12f ? a * (1.0f / size) : Vec{};
}

// Of corners that are in the same place, so that the triangles around it are known to be neighbors.
class Places {
public:
    explicit Places(float tolerance) : mScale(1.0f / tolerance) {}

    uint32_t find(const Vec& position) {
        const Key key = {std::llround(position.x * mScale), std::llround(position.y * mScale),
                         std::llround(position.z * mScale)};
        const auto [it, isNew] = mIds.try_emplace(key, static_cast<uint32_t>(mPositions.size()));
        if (isNew) {
            mPositions.push_back(position);
        }
        return it->second;
    }
    const std::vector<Vec>& positions() const { return mPositions; }

private:
    using Key = std::array<long long, 3>;
    struct Hash {
        size_t operator()(const Key& key) const {
            return static_cast<size_t>(key[0] * 73856093LL ^ key[1] * 19349663LL ^ key[2] * 83492791LL);
        }
    };
    float mScale;
    std::unordered_map<Key, uint32_t, Hash> mIds;
    std::vector<Vec> mPositions;
};

struct Triangle {
    uint32_t place[3];
    Vec normal[3];        // of length 1, or 0 if it has none
    bool isRigid = false; // a part that no joint bends: armor, weapons, machines
    bool isSteady = false; // bends only where both ends of an edge bend the same way. Rigid ones do so anyway
    bool isFlat = false;  // stays as it is, except where it meets others
    bool isStraight[3] = {}; // the edge from this corner to the next one has to stay as it is, for its neighbor too
    Vec limb; // the direction of a finger that it belongs to, or 0. Those are round, but do not get thicker on the way
};

// The inner points of the Bezier curves of the edges, from their next corner on, in the order of AuroraCurve
struct Curves {
    Vec handle[6];
    uint32_t reversed = 0;
};

// Of scenery: the edges of one region that follow circles around one line
struct Ring {
    Vec center, axis;
    uint32_t region = 0;
    float leastRadius = 1e30f, mostRadius = 0.0f, leastHeight = 1e30f, mostHeight = -1e30f; // where they are
    Vec least = {1e30f, 1e30f, 1e30f}, most = {-1e30f, -1e30f, -1e30f}; // the same as a box: a large ring is in many regions
    float bulge = 0.0f; // how far one of them leaves the straight line at most

    float findDistance(const Vec& eye) const {
        const Vec from = eye - center;
        const float height = dot(from, axis);
        const float radius = length(from - axis * height);
        const float out = std::max({leastRadius - radius, radius - mostRadius, 0.0f});
        const float up = std::max({leastHeight - height, height - mostHeight, 0.0f});
        const Vec aside = {std::max({least.x - eye.x, eye.x - most.x, 0.0f}), std::max({least.y - eye.y, eye.y - most.y, 0.0f}),
                           std::max({least.z - eye.z, eye.z - most.z, 0.0f})};
        return std::max(std::sqrt(out * out + up * up), length(aside));
    }
};

// What a camera sees, as a cone around its picture
struct View {
    Vec eye, forward;
    float slope; // the tangent of the angle between the middle and a corner of the picture

    bool canSee(const Ring& ring) const {
        const Vec to = (ring.least + ring.most) * 0.5f - eye;
        const float along = dot(to, forward);
        const float aside = length(to - forward * along);
        return aside - slope * along <= 0.5f * length(ring.most - ring.least) * std::sqrt(1.0f + slope * slope);
    }
};

// The largest angle, as a slope, by which an edge of each region leaves the straight line as seen from there. Those that
// are not in the picture get `mostUnseen` at most.
inline void findBulges(const std::vector<Ring>& rings, const View& view, float mostUnseen, std::vector<float>* regions) {
    std::fill(regions->begin(), regions->end(), 0.0f);
    for (const Ring& ring : rings) {
        const float bulge = ring.bulge / std::max(ring.findDistance(view.eye), 0.5f);
        float& most = (*regions)[ring.region];
        most = std::max(most, view.canSee(ring) ? bulge : std::min(bulge, mostUnseen));
    }
}
inline float findLargestBulge(const std::vector<Ring>& rings, const Vec& eye) {
    float most = 0.0f;
    for (const Ring& ring : rings) {
        most = std::max(most, ring.bulge / std::max(ring.findDistance(eye), 0.5f));
    }
    return most;
}

struct Result {
    std::vector<Curves> curves; // one for each triangle
    std::vector<Vec> moves;     // one for each place: how far it has to go. Most are 0
    std::vector<bool> isBent;   // whether a triangle is not as it was. Of scenery that is the smaller part
    std::vector<Ring> rings;    // only of scenery
    // Of scenery: in which part of the map each triangle is. Those that share a bent edge are in the same one, so that
    // regions can be split into different numbers of steps without a gap between them.
    std::vector<uint32_t> region;
    uint32_t regionCount = 0;
    float reach = 0.0f;    // of scenery: how far anything goes out at most, apart from what nobody can come near
    bool hasLarge = false; // whether there is something that nobody can come near and that goes out farther than others may
    float bulge = 0.0f;         // how far most edges leave the straight line at most
};

// Whether nobody can come near to a place, within a distance
using IsOutOfReach = std::function<bool(const Vec& place, float distance)>;
constexpr float kMostBulgeOutOfReach = 50.0f; // meters. The sky is made of rings too, which are kilometers wide

namespace detail {

const float kSameNormal = 0.985f; // the cosine of 10 degrees
// An edge of a round thing turns by half of the corner at each end: 22.5 degrees for eight sides, 30 for six. What turns
// by more was meant to have a corner, and its normals are only the average of the sides.
const float kFullBend = 0.848f; // the cosine of 32 degrees
const float kNoBend = 0.695f;   // of 46

inline uint64_t edgeKey(uint32_t a, uint32_t b) { return static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b); }

struct Side {
    Vec atLow, atHigh; // the normals of one triangle at the end with the lower and the higher number
};
// Of the triangles at an edge, hardly ever more than two
class Sides {
public:
    void push_back(const Side& side) {
        if (mCount < mFirst.size()) {
            mFirst[mCount] = side;
        } else {
            if (mCount == mFirst.size()) {
                mAll.assign(mFirst.begin(), mFirst.end());
            }
            mAll.push_back(side);
        }
        mCount++;
    }
    size_t size() const { return mCount; }
    Side* begin() { return mCount <= mFirst.size() ? mFirst.data() : mAll.data(); }
    Side* end() { return begin() + mCount; }
    const Side* begin() const { return mCount <= mFirst.size() ? mFirst.data() : mAll.data(); }
    const Side* end() const { return begin() + mCount; }
    const Side& operator[](size_t i) const { return begin()[i]; }

private:
    std::array<Side, 2> mFirst;
    std::vector<Side> mAll;
    size_t mCount = 0;
};
struct Edge {
    Sides sides;
    bool isRigid = false;
    bool isSteady = false;
    bool isStraight = false;
    bool isCrease = false; // see findCrease()
    float share = 1.0f; // of its bend that it keeps
    int circle = -1;    // the one that it follows
    bool isArc = false; // beside a ring, where the radius may change on the way
    float growthLow = 0.0f, growthHigh = 0.0f; // of the radius of an arc at both ends, for each radian
    Vec limb;           // the direction of the finger, or 0
    Vec low, high;      // the handles at both ends
};
using Edges = std::unordered_map<uint64_t, Edge>;
using EdgesOf = std::vector<std::array<Edge*, 3>>; // of each triangle, or null where two corners are in one place

// How far its curve leaves the straight line, which is given in either direction
inline float findBulge(const Edge& edge, const Vec& line) {
    const Vec straight = normalize(line);
    const Vec middle = (edge.low + edge.high) * 0.375f;
    return length(middle - straight * dot(middle, straight));
}

// Whether the surface ends there or has a corner, like the rim of a wheel.
inline bool findCrease(const Edge& edge) {
    const auto differs = [&](const Side& side) {
        return dot(side.atLow, edge.sides[0].atLow) < kSameNormal || dot(side.atHigh, edge.sides[0].atHigh) < kSameNormal;
    };
    return edge.sides.size() <= 1 || std::any_of(edge.sides.begin(), edge.sides.end(), differs);
}

// The sides of a round hole are about as long as each other. A long one beside a short one belongs to something that was
// meant to have corners, like a slot, whose normals look the same.
inline void straightenLongSides(Edges& edges, const std::vector<Vec>& places) {
    struct Arm {
        uint64_t key;
        Vec direction; // away from the place
        float length;
    };
    std::unordered_map<uint32_t, std::vector<Arm>> arms;
    for (const auto& [key, edge] : edges) {
        if (edge.isRigid && edge.isCrease) {
            const uint32_t low = static_cast<uint32_t>(key >> 32), high = static_cast<uint32_t>(key);
            const Vec line = places[high] - places[low];
            const Vec direction = normalize(line);
            arms[low].push_back({key, direction, length(line)});
            arms[high].push_back({key, direction * -1.0f, length(line)});
        }
    }
    for (const auto& [place, around] : arms) {
        for (const Arm& arm : around) {
            const Arm* next = nullptr; // the one in which it goes on
            float straightest = 0.0f;
            for (const Arm& other : around) {
                const float along = -dot(arm.direction, other.direction);
                if (other.key != arm.key && along > straightest) {
                    straightest = along;
                    next = &other;
                }
            }
            if (next != nullptr) {
                Edge& edge = edges.at(arm.key);
                edge.share = std::min(edge.share, std::clamp(2.0f * (2.0f - arm.length / next->length), 0.0f, 1.0f));
            }
        }
    }
}

// A nut has the same shape as a coarse pipe, but each of its sides has one normal all over.
inline bool hasFlatSide(const Edge& edge, const Vec& line, const Vec& axis, float halfTurn) {
    return std::any_of(edge.sides.begin(), edge.sides.end(), [&](const Side& side) {
        const float outwards = length(side.atLow - axis * dot(axis, side.atLow));
        return outwards > 0.3f && std::abs(dot(side.atLow, line)) < 0.5f * outwards * halfTurn &&
               std::abs(dot(side.atHigh, line)) < 0.5f * outwards * halfTurn;
    });
}

// What the rings around one line have in common
struct Circle {
    Vec center, axis;
    float radius;     // of the ring that it was found by
    float turn;       // the longest of their sides, as an angle
    bool isLarge = false; // its sides go out farther than others may, and only those bend that nobody can come near

    struct Polar {
        Vec outwards;
        float radius, height;
    };
    Polar locate(const Vec& place) const {
        const Vec from = place - center;
        const float height = dot(from, axis);
        const Vec outwards = from - axis * height;
        return {normalize(outwards), length(outwards), height};
    }
    float angle(const Polar& from, const Polar& to) const {
        return std::atan2(dot(cross(from.outwards, to.outwards), axis), dot(from.outwards, to.outwards));
    }
    // How much the radius changes for each radian from one place to another
    float getGrowth(const Vec& a, const Vec& b) const {
        const Polar from = locate(a), to = locate(b);
        const float turned = angle(from, to);
        return std::abs(turned) > 1e-4f ? (to.radius - from.radius) / turned : 0.0f;
    }
    // The handle at `a` of the way around the circle that goes steadily from one radius and height to the other.
    // `growth` is for one whose radius begins to change in another way.
    Vec makeHandle(const Vec& a, const Vec& b, const float* growth = nullptr) const {
        const Polar from = locate(a), to = locate(b);
        const float turned = angle(from, to);
        const float along = 4.0f / 3.0f * std::tan(0.25f * turned) * from.radius;
        const float change = growth != nullptr ? *growth * turned : to.radius - from.radius;
        return from.outwards * (change / 3.0f) + cross(axis, from.outwards) * along +
               axis * ((to.height - from.height) / 3.0f);
    }
};

// Whether nobody can come near to a side that goes out so far
inline bool isSideOutOfReach(const IsOutOfReach& isOutOfReach, const Vec& from, const Vec& to, float bulge) {
    const float kArm = 3.0f; // somebody who stands there
    if (!isOutOfReach || bulge > kMostBulgeOutOfReach) {
        return false;
    }
    const Vec line = to - from;
    for (const float at : {1.0f / 6.0f, 0.5f, 5.0f / 6.0f}) { // each in the middle of a third
        if (!isOutOfReach(from + line * at, bulge + length(line) / 6.0f + kArm)) {
            return false;
        }
    }
    return true;
}

class Rings {
public:
    // `places` are changed: those in the middle of a straight side of a ring go out to where it will be.
    // The steps and platforms of scenery are meant to be round even if each side has one normal all over. `mostBulge` is
    // how far a side may go out, as nobody can walk on what is added, or farther where nobody can come near.
    Rings(Edges& edges, std::vector<Vec>& places, bool isScenery = false, float mostBulge = 1e9f,
          const IsOutOfReach& isOutOfReach = {})
        : mEdges(edges), mPlaces(places), mStart(places), mIsMoved(places.size()), mLongest(places.size()), mIsScenery(isScenery), mMostBulge(mostBulge),
          mIsOutOfReach(isOutOfReach) {
        findArms();
        for (const auto& [place, around] : mArms) {
            mByX.emplace_back(mStart[place].x, place);
            for (const Arm& arm : around) {
                mLongest[place] = std::max(mLongest[place], arm.length);
            }
        }
        std::sort(mByX.begin(), mByX.end());
        findRings();
        if (isScenery) {
            findUnevenRings();
        }
        for (size_t i = 0; i < mCircles.size(); i++) {
            findArcs(static_cast<int>(i));
        }
        bendAcross();
    }
    const std::vector<Circle>& circles() const { return mCircles; }

private:
    struct Arm {
        uint32_t from, to;
        Edge* edge;
        Edge* second = nullptr; // for a side of two edges, with the place between them
        uint32_t between = 0;
        Vec direction;
        float length;
        mutable bool isChecked = false, isOnLine = false; // for goesOnStraight()
    };

    void addArms(uint32_t from, uint32_t to, Edge* edge, Edge* second, uint32_t between) {
        const Vec line = mPlaces[to] - mPlaces[from];
        const Vec direction = normalize(line);
        mArms[from].push_back({from, to, edge, second, between, direction, length(line)});
        mArms[to].push_back({to, from, edge, second, between, direction * -1.0f, length(line)});
    }

    void findArms() {
        for (auto& [key, edge] : mEdges) {
            if (edge.isRigid) {
                addArms(static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key), &edge, nullptr, 0);
            }
        }
        // Where something else begins in the middle of a side, that is two edges in one line
        std::vector<Arm> sides;
        for (const auto& [place, around] : mArms) {
            for (size_t i = 0; i < around.size(); i++) {
                for (size_t j = i + 1; j < around.size(); j++) {
                    if (dot(around[i].direction, around[j].direction) < -0.9998f) {
                        sides.push_back({around[i].to, around[j].to, around[i].edge, around[j].edge, place, {}, 0.0f});
                    }
                }
            }
        }
        for (const Arm& side : sides) {
            addArms(side.from, side.to, side.edge, side.second, side.between);
        }
    }

    // Those that go on from one in a ring. `use` gets the next one and the turn, whose length is its sine.
    template <typename Use>
    void forNext(const Arm& arm, const Use& use) const {
        const float kLeastTurn = 0.08f, kMostTurn = 0.88f; // the sines of 5 and 61 degrees: from six sides on
        for (const Arm& next : mArms.at(arm.to)) {
            if (std::abs(next.length - arm.length) < 0.1f * arm.length && dot(arm.direction, next.direction) > 0.0f) {
                const Vec turn = cross(arm.direction, next.direction);
                const float size = length(turn);
                if (size > kLeastTurn && size < kMostTurn) {
                    use(next, turn);
                }
            }
        }
    }

    // Rings that are drawn on something flat have no normals that tell about them. But no other thing has four edges in
    // a row that are as long as each other and turn by the same corner.
    void findRings() {
        const auto isSame = [](const Vec& turn, const Vec& other) { return length(turn - other) < 0.2f * length(turn); };
        for (const auto& [place, around] : mArms) {
            for (const Arm& first : around) {
                forNext(first, [&](const Arm& second, const Vec& turn) {
                    forNext(second, [&](const Arm& third, const Vec& secondTurn) {
                        if (!isSame(turn, secondTurn)) {
                            return;
                        }
                        forNext(third, [&](const Arm& fourth, const Vec& thirdTurn) {
                            if (isSame(turn, thirdTurn)) {
                                mFound.push_back({{&first, &second, &third, &fourth}, turn});
                            }
                        });
                    });
                });
            }
        }
        for (const bool isLarge : {false, true}) {
            for (const Found& found : mFound) {
                const Arm& second = *found.arms[1];
                const float bulge = 0.5f * second.length * std::tan(0.25f * std::asin(std::min(length(found.turn), 1.0f)));
                if ((bulge > mMostBulge) != isLarge || (isLarge && !canBeLarge(found.arms, bulge)) ||
                    (mIsScenery && !isLevel(found.arms, normalize(found.turn)))) {
                    continue;
                }
                const int circle = findCircle(second, found.turn, isLarge);
                for (const Arm* arm : found.arms) {
                    follow(*arm, circle);
                }
            }
        }
    }

    // A side is a part of many rows of four, and it takes long to ask about it.
    bool isFree(const Arm& arm, float bulge) {
        Asked& asked = mAsked[edgeKey(arm.from, arm.to)];
        if (bulge > asked.mostFree && bulge < asked.leastBlocked) {
            if (isSideOutOfReach(mIsOutOfReach, mStart[arm.from], mStart[arm.to], bulge)) {
                asked.mostFree = bulge;
            } else {
                asked.leastBlocked = bulge;
            }
        }
        return bulge <= asked.mostFree;
    }
    template <typename Arms>
    bool canBeLarge(const Arms& arms, float bulge) {
        return std::all_of(arms.begin(), arms.end(), [&](const Arm* arm) { return isFree(*arm, bulge); });
    }

    // On a low step there are rings of which one side goes up across the wall. They would lean.
    bool isLevel(const std::array<const Arm*, 4>& arms, const Vec& axis) const {
        return std::all_of(arms.begin(), arms.end(), [&](const Arm* arm) {
            return std::abs(dot(arm->direction, axis)) < 0.01f;
        });
    }

    int findCircle(const Arm& arm, const Vec& turn, bool isLarge) {
        const Vec axis = normalize(turn);
        const float angle = std::asin(std::min(length(turn), 1.0f));
        const Vec middle = (mStart[arm.from] + mStart[arm.to]) * 0.5f;
        const Vec center = middle + cross(axis, arm.direction) * (0.5f * arm.length / std::tan(0.5f * angle));
        return findCircle(center, axis, 0.5f * arm.length / std::sin(0.5f * angle), angle, isLarge);
    }

    // One that is there already, or a new one. `angle` is that of a side.
    int findCircle(const Vec& center, const Vec& axis, float radius, float angle, bool isLarge) {
        for (size_t i = 0; i < mCircles.size(); i++) {
            Circle& circle = mCircles[i];
            const Vec apart = center - circle.center;
            if (circle.isLarge == isLarge && std::abs(dot(circle.axis, axis)) > 0.999f &&
                length(apart - circle.axis * dot(circle.axis, apart)) < 0.03f * std::min(radius, circle.radius)) {
                circle.turn = std::max(circle.turn, angle);
                return static_cast<int>(i);
            }
        }
        mCircles.push_back({center, axis, radius, angle, isLarge});
        return static_cast<int>(mCircles.size() - 1);
    }

    // Stairs and platforms that somebody has drawn by hand: their sides are not as long as each other, but seven corners in
    // a row lie on one circle. findArcs() then follows them.
    void findUnevenRings() {
        std::vector<const Arm*> path;
        for (const auto& [x, place] : mByX) {
            for (const Arm& arm : mArms.at(place)) {
                if (canBeUneven(arm)) {
                    path = {&arm};
                    followUneven(path);
                }
            }
        }
    }

    bool canBeUneven(const Arm& arm) const {
        return arm.second == nullptr && arm.edge->circle < 0 && arm.edge->isCrease;
    }

    bool followUneven(std::vector<const Arm*>& path) {
        constexpr size_t kSides = 6;
        if (path.size() == kSides) {
            return addUneven(path);
        }
        const Arm& last = *path.back();
        for (const Arm& next : mArms.at(last.to)) {
            const Vec turn = cross(last.direction, next.direction);
            const float size = length(turn);
            if (!canBeUneven(next) || next.length > 2.0f * last.length || last.length > 2.0f * next.length ||
                dot(last.direction, next.direction) <= 0.0f || size < 0.05f || size > 0.88f) {
                continue;
            }
            if (path.size() > 1) { // always the same way around
                const Vec before = cross(path[path.size() - 2]->direction, last.direction);
                if (dot(normalize(before), normalize(turn)) < 0.99f) {
                    continue;
                }
            }
            path.push_back(&next);
            const bool isFound = followUneven(path);
            path.pop_back();
            if (isFound) {
                return true;
            }
        }
        return false;
    }

    bool addUneven(const std::vector<const Arm*>& path) {
        const Vec &a = mStart[path[0]->from], &b = mStart[path[3]->from], &c = mStart[path[5]->to];
        const Vec toB = b - a, toC = c - a, across = cross(toB, toC);
        const float size = dot(across, across);
        if (size < 1e-8f) {
            return false;
        }
        const Vec center = a + (cross(across, toB) * dot(toC, toC) + cross(toC, across) * dot(toB, toB)) * (0.5f / size);
        const Vec axis = normalize(across);
        const float radius = length(a - center);
        float longest = 0.0f, turned = 0.0f;
        for (const Arm* arm : path) {
            const Vec from = mStart[arm->to] - center;
            if (std::abs(length(from) - radius) > 0.015f * radius || std::abs(dot(from, axis)) > 0.005f * radius) {
                return false;
            }
            longest = std::max(longest, arm->length);
            turned += arm->length / radius;
        }
        const float angle = 2.0f * std::asin(std::min(0.5f * longest / radius, 1.0f));
        // Less than a sixth of a circle can be anything that bends
        const float bulge = 0.5f * longest * std::tan(0.25f * angle);
        const bool isLarge = bulge > mMostBulge;
        if (turned < 1.0f || (isLarge && !canBeLarge(path, bulge))) {
            return false;
        }
        findCircle(center, axis, radius, angle, isLarge);
        return true;
    }

    bool isFlatSided(const Arm& arm, const Circle& circle) const {
        const float halfTurn = std::abs(std::sin(0.5f * circle.angle(circle.locate(mStart[arm.from]), circle.locate(mStart[arm.to]))));
        return hasFlatSide(*arm.edge, arm.direction, circle.axis, halfTurn) &&
               (arm.second == nullptr || hasFlatSide(*arm.second, arm.direction, circle.axis, halfTurn));
    }

    void follow(const Arm& arm, int index) {
        const Circle& circle = mCircles[index];
        if (arm.edge->circle >= 0 || (arm.second != nullptr && mIsMoved[arm.between]) ||
            (!mIsScenery && isFlatSided(arm, circle))) {
            return;
        }
        arm.edge->circle = index;
        join(arm.from, index);
        join(arm.to, index);
        if (arm.second != nullptr) {
            arm.second->circle = index;
            join(arm.between, index);
            const float radius = 0.5f * (circle.locate(mStart[arm.from]).radius + circle.locate(mStart[arm.to]).radius);
            const Circle::Polar at = circle.locate(mStart[arm.between]);
            mPlaces[arm.between] = mStart[arm.between] + at.outwards * (radius - at.radius);
            mIsMoved[arm.between] = true;
            mLongest[arm.between] = kUnknownLength;
            for (const Arm& other : mArms.at(arm.between)) {
                mLongest[other.to] = kUnknownLength;
            }
        }
    }

    // Whether it is a part of a longer straight line, like a wall that happens to be beside a ring.
    bool goesOnStraight(const Arm& arm) const {
        if (!std::exchange(arm.isChecked, true)) {
            arm.isOnLine = findLine(arm);
        }
        return arm.isOnLine;
    }
    bool findLine(const Arm& arm) const {
        const auto isSameLine = [&](uint32_t place, const Vec& outwards) {
            const std::vector<Arm>& around = mArms.at(place);
            return std::any_of(around.begin(), around.end(), [&](const Arm& other) {
                return other.edge != arm.edge && other.second == nullptr && other.edge->isCrease &&
                       dot(outwards, other.direction) > 0.9998f;
            });
        };
        return isSameLine(arm.to, arm.direction) || isSameLine(arm.from, arm.direction * -1.0f);
    }

    // Most lines are too short or too long for the circle, which is quick to see. The margins are for the radius and the
    // height, which may change on the way.
    static constexpr float kShortestArc = 0.055f, kLongestArc = 1.3f; // as a share of the radius
    static constexpr float kUnknownLength = 1e30f;
    bool canBeArc(const Arm& arm, float radius) const {
        return arm.second == nullptr && (mIsMoved[arm.from] || mIsMoved[arm.to] ||
                                         (arm.length > kShortestArc * radius && arm.length < kLongestArc * radius));
    }

    // Lines that run beside a ring, like the edges of what holds it. They may be short, and come closer to it or go away
    // from it.
    void findArcs(int index) {
        const Circle& circle = mCircles[index];
        std::unordered_map<uint32_t, std::vector<const Arm*>> next;
        // A map has hundreds of circles and ten thousands of places
        const float reach = 3.0f * circle.radius;
        const auto first = std::lower_bound(mByX.begin(), mByX.end(), std::pair(circle.center.x - reach, 0u));
        for (auto it = first; it != mByX.end() && it->first <= circle.center.x + reach; ++it) {
            const uint32_t place = it->second;
            const Vec apart = mPlaces[place] - circle.center;
            if (mLongest[place] < kShortestArc * 0.4f * circle.radius || std::abs(apart.y) > reach ||
                std::abs(apart.z) > reach) {
                continue;
            }
            const Circle::Polar from = circle.locate(mPlaces[place]);
            if (from.radius < 0.4f * circle.radius || from.radius > 2.5f * circle.radius ||
                std::abs(from.height) > circle.radius) {
                continue;
            }
            for (const Arm& arm : mArms.at(place)) {
                if (!canBeArc(arm, from.radius)) {
                    continue;
                }
                const Circle::Polar to = circle.locate(mPlaces[arm.to]);
                const float most = arm.edge->isCrease ? 0.2f : 0.025f; // others can be lines across a surface
                if (std::abs(to.radius - from.radius) >= most * std::min(from.radius, to.radius) ||
                    std::abs(to.height - from.height) >= 0.02f * from.radius) {
                    continue;
                }
                const float angle = std::abs(circle.angle(from, to));
                if (angle > 0.08f && angle < (mIsScenery ? 0.9f : 0.7f) && !(mIsScenery && goesOnStraight(arm))) {
                    next[place].push_back(&arm);
                }
            }
        }
        std::vector<const Arm*> arcs;
        // By chance there may be one or two of them, but not three in a row
        std::unordered_map<uint32_t, bool> isSeen;
        // Not all that one leads to are in there, and none may be added on the way
        const std::vector<const Arm*> none; // not static: another thread can still be here when the game ends
        const auto getNext = [&](uint32_t place) -> const std::vector<const Arm*>& {
            const auto found = next.find(place);
            return found != next.end() ? found->second : none;
        };
        for (const auto& [start, unused] : next) {
            std::vector<uint32_t> chain = {start};
            if (std::exchange(isSeen[start], true)) {
                continue;
            }
            size_t ends = 0;
            for (size_t i = 0; i < chain.size(); i++) {
                for (const Arm* arm : getNext(chain[i])) {
                    ends++;
                    if (!std::exchange(isSeen[arm->to], true)) {
                        chain.push_back(arm->to);
                    }
                }
            }
            if (ends >= 6) {
                for (const uint32_t place : chain) {
                    for (const Arm* arm : getNext(place)) {
                        if (arm->edge->circle < 0) {
                            follow(*arm, index);
                            arm->edge->isArc = arm->edge->circle == index;
                        }
                        if (arm->edge->circle == index) {
                            arcs.push_back(arm);
                        }
                    }
                }
            }
        }
        joinArcs(circle, arcs);
    }

    // Lets each arc go on into the next one without a corner.
    void joinArcs(const Circle& circle, const std::vector<const Arm*>& arcs) {
        std::unordered_map<uint32_t, std::vector<const Arm*>> around;
        for (const Arm* arm : arcs) {
            around[arm->from].push_back(arm);
        }
        const auto getAngle = [&](const Arm& arm) {
            return circle.angle(circle.locate(mPlaces[arm.from]), circle.locate(mPlaces[arm.to]));
        };
        const auto getGrowth = [&](const Arm& arm) { return circle.getGrowth(mPlaces[arm.from], mPlaces[arm.to]); };
        const auto getEnd = [](const Arm& arm) -> float& {
            return arm.from < arm.to ? arm.edge->growthLow : arm.edge->growthHigh;
        };
        std::vector<const Arm*> ends;
        for (const Arm* arm : arcs) {
            const float angle = getAngle(*arm), growth = getGrowth(*arm);
            const Arm* before = nullptr;
            for (const Arm* other : around[arm->from]) {
                if (getAngle(*other) * angle < 0.0f &&
                    (before == nullptr || std::abs(getGrowth(*other) - growth) < std::abs(getGrowth(*before) - growth))) {
                    before = other;
                }
            }
            if (before == nullptr) {
                ends.push_back(arm);
                continue;
            }
            const float mine = std::abs(angle), other = std::abs(getAngle(*before));
            getEnd(*arm) = (growth * other + getGrowth(*before) * mine) / (mine + other);
        }
        for (const Arm* arm : ends) { // goes on as it comes from the other end
            const float atOther = arm->from < arm->to ? arm->edge->growthHigh : arm->edge->growthLow;
            const bool isAlone = std::any_of(ends.begin(), ends.end(), [&](const Arm* other) {
                return other->edge == arm->edge && other->from != arm->from;
            });
            const float growth = getGrowth(*arm);
            getEnd(*arm) = isAlone ? growth : 1.5f * growth - 0.5f * atOther;
        }
    }

    // A piece between two rings is two or more triangles. The edges between them have to go along with both sides, or
    // lines that are drawn around the ring get a corner at each piece.
    void bendAcross() {
        for (auto& [key, edge] : mEdges) {
            if (!edge.isRigid || edge.circle >= 0 || edge.isCrease) {
                continue;
            }
            const uint32_t low = static_cast<uint32_t>(key >> 32), high = static_cast<uint32_t>(key);
            const std::vector<int> circles = mCirclesAt[low];
            for (const int index : circles) {
                const std::vector<int>& others = mCirclesAt[high];
                if (std::find(others.begin(), others.end(), index) == others.end()) {
                    continue;
                }
                const Circle& circle = mCircles[index];
                const Circle::Polar from = circle.locate(mPlaces[low]), to = circle.locate(mPlaces[high]);
                // One that goes from a ring to itself is only a line across what it encloses
                const bool isAcross = std::abs(to.radius - from.radius) + std::abs(to.height - from.height) > 0.03f * from.radius;
                if (isAcross && std::abs(circle.angle(from, to)) < 1.1f * circle.turn) {
                    edge.circle = index;
                    break;
                }
            }
        }
    }

    void join(uint32_t place, int circle) {
        std::vector<int>& circles = mCirclesAt[place];
        if (std::find(circles.begin(), circles.end(), circle) == circles.end()) {
            circles.push_back(circle);
        }
    }

    struct Found {
        std::array<const Arm*, 4> arms;
        Vec turn;
    };
    Edges& mEdges;
    std::vector<Vec>& mPlaces;
    std::vector<Vec> mStart;
    std::vector<bool> mIsMoved;
    std::vector<float> mLongest; // the length of the longest arm at each place, or more
    bool mIsScenery;
    float mMostBulge;
    struct Asked {
        float mostFree = 0.0f, leastBlocked = 1e9f;
    };
    IsOutOfReach mIsOutOfReach;
    std::unordered_map<uint64_t, Asked> mAsked; // of each side
    std::vector<std::pair<float, uint32_t>> mByX; // places with arms
    std::unordered_map<uint32_t, std::vector<Arm>> mArms;
    std::vector<Found> mFound;
    std::vector<Circle> mCircles;
    std::unordered_map<uint32_t, std::vector<int>> mCirclesAt; // of each place on a ring
};

// The normals at the ends of a finger lean, and a line from joint to joint would bend like the side of a sausage. Takes
// out what they lean along the finger: all of it for a line that runs along, nothing for one that runs across. Fingers get
// thinner and are a little bent, so that many lines along them are up to 35 degrees off.
inline void keepThickness(Edge& edge, const Vec& line) {
    const float along = std::abs(dot(normalize(line), edge.limb));
    const float share = std::clamp((along - 0.5f) / 0.3f, 0.0f, 1.0f);
    for (Side& side : edge.sides) {
        for (Vec* normal : {&side.atLow, &side.atHigh}) {
            *normal = normalize(*normal - edge.limb * (dot(*normal, edge.limb) * share));
        }
    }
}

// Puts the bent triangles of scenery into regions: those that belong together, and with them others that are close by, as
// each region takes a draw of its own.
inline void findRegions(Result* result, const std::vector<Vec>& places, const std::vector<Triangle>& triangles,
                        const EdgesOf& edgesOf, const std::vector<Circle>& circles) {
    const float kSize = 32.0f; // meters
    std::vector<uint32_t> first(triangles.size()); // another triangle of the same group, or itself
    for (uint32_t i = 0; i < first.size(); i++) {
        first[i] = i;
    }
    const auto findFirst = [&](uint32_t i) {
        while (first[i] != i) {
            i = first[i] = first[first[i]];
        }
        return i;
    };
    const auto isMoved = [&](uint32_t place) { return dot(result->moves[place], result->moves[place]) != 0.0f; };
    std::unordered_map<uint64_t, uint32_t> atCircle; // by a place on it, which the next side has too
    std::unordered_map<uint32_t, uint32_t> atPlace;
    const auto forEdges = [&](uint32_t triangle, const auto& use) {
        for (int i = 0; i < 3; i++) {
            const Edge* edge = edgesOf[triangle][i];
            if (edge != nullptr && edge->circle >= 0) {
                use(*edge, triangles[triangle].place[i], triangles[triangle].place[(i + 1) % 3]);
            }
        }
    };
    for (uint32_t i = 0; i < triangles.size(); i++) {
        if (!result->isBent[i]) {
            continue;
        }
        forEdges(i, [&](const Edge& edge, uint32_t a, uint32_t b) {
            const uint64_t circle = static_cast<uint64_t>(edge.circle) << 32;
            for (const uint32_t place : {a, b}) {
                first[findFirst(i)] = findFirst(atCircle.try_emplace(circle | place, i).first->second);
            }
        });
        for (const uint32_t place : triangles[i].place) {
            if (isMoved(place)) {
                first[findFirst(i)] = findFirst(atPlace.try_emplace(place, i).first->second);
            }
        }
    }
    struct Group {
        Vec total;
        float count = 0.0f;
    };
    std::unordered_map<uint32_t, Group> groups;
    for (uint32_t i = 0; i < triangles.size(); i++) {
        if (result->isBent[i]) {
            Group& group = groups[findFirst(i)];
            for (const uint32_t place : triangles[i].place) {
                group.total = group.total + places[place];
                group.count++;
            }
        }
    }
    std::unordered_map<uint64_t, uint32_t> cells, rings; // rings by region and circle
    result->region.resize(triangles.size());
    for (uint32_t i = 0; i < triangles.size(); i++) {
        if (!result->isBent[i]) {
            continue;
        }
        const Group& group = groups.at(findFirst(i));
        const auto cell = [&](float total) {
            return static_cast<uint32_t>(static_cast<int32_t>(std::floor(total / group.count / kSize)));
        };
        const uint64_t key = static_cast<uint64_t>(cell(group.total.x)) << 32 | cell(group.total.z);
        const uint32_t region = cells.try_emplace(key, static_cast<uint32_t>(cells.size())).first->second;
        result->region[i] = region;
        forEdges(i, [&](const Edge& edge, uint32_t a, uint32_t b) {
            const Circle& circle = circles[edge.circle];
            const auto [found, isNew] = rings.try_emplace(static_cast<uint64_t>(region) << 32 | static_cast<uint32_t>(edge.circle),
                                                          static_cast<uint32_t>(result->rings.size()));
            if (isNew) {
                result->rings.push_back({circle.center, circle.axis, region});
            }
            Ring& ring = result->rings[found->second];
            ring.bulge = std::max(ring.bulge, findBulge(edge, places[b] - places[a]));
            for (const uint32_t place : {a, b}) {
                const Vec& v = places[place];
                ring.least = {std::min(ring.least.x, v.x), std::min(ring.least.y, v.y), std::min(ring.least.z, v.z)};
                ring.most = {std::max(ring.most.x, v.x), std::max(ring.most.y, v.y), std::max(ring.most.z, v.z)};
                const Circle::Polar at = circle.locate(v);
                ring.leastRadius = std::min(ring.leastRadius, at.radius);
                ring.mostRadius = std::max(ring.mostRadius, at.radius);
                ring.leastHeight = std::min(ring.leastHeight, at.height);
                ring.mostHeight = std::max(ring.mostHeight, at.height);
            }
        });
    }
    result->regionCount = static_cast<uint32_t>(cells.size());
}

// The direction in which the surface leaves `from` towards `to`, or the straight one if that is not known.
inline Vec findTangent(const Vec& straight, const Edge& edge, bool isLow) {
    Vec normals[2];
    int count = 0;
    for (const Side& side : edge.sides) {
        const Vec& normal = isLow ? side.atLow : side.atHigh;
        if (dot(normal, normal) < 0.5f) {
            return straight;
        }
        const auto isSame = [&](const Vec& other) { return std::abs(dot(normal, other)) > kSameNormal; };
        if (std::any_of(normals, normals + count, isSame)) {
            continue;
        }
        if (count == 2) {
            return straight; // several surfaces that only touch there
        }
        normals[count++] = normal;
    }
    if (count == 0) {
        return straight;
    }
    if (count == 2) {
        // A sharp edge, like the rim of a wheel: it runs along both surfaces
        const Vec along = normalize(cross(normals[0], normals[1]));
        return along * (dot(along, straight) < 0.0f ? -1.0f : 1.0f);
    }
    return normalize(straight - normals[0] * dot(normals[0], straight));
}

// How much of a bend is kept, from the cosine of half of the corner.
inline float findShare(float cosine) {
    const float fade = std::clamp((cosine - kNoBend) / (kFullBend - kNoBend), 0.0f, 1.0f);
    return fade * fade * (3.0f - 2.0f * fade);
}

// The same from the normals at both ends. The line across the side of a box leans little at each end, but the surface
// turns by a right angle from one to the other.
inline float findShare(const Edge& edge) {
    float share = 1.0f;
    for (const Side& side : edge.sides) {
        share = std::min(share, findShare(std::sqrt(std::max(0.5f + 0.5f * dot(side.atLow, side.atHigh), 0.0f))));
    }
    return share;
}

// `bend` is what a tangent has across the straight line.
inline Vec makeHandle(const Vec& straight, const Vec& bend, float distance) {
    const float across = std::min(length(bend), 0.99f);
    const float along = std::sqrt(1.0f - across * across);
    const float share = findShare(along);
    // With this length the curve is as good as a circle
    const Vec round = (straight * along + bend) * (distance * 2.0f / (3.0f * (1.0f + along)));
    const Vec flat = straight * (distance / 3.0f);
    return flat + (round - flat) * share;
}

inline void bendEdge(Edge& edge, const Vec& low, const Vec& high, const std::vector<Circle>& circles) {
    if (edge.circle >= 0) {
        edge.low = circles[edge.circle].makeHandle(low, high, edge.isArc ? &edge.growthLow : nullptr);
        edge.high = circles[edge.circle].makeHandle(high, low, edge.isArc ? &edge.growthHigh : nullptr);
        return;
    }
    if (edge.isStraight) {
        edge.low = (high - low) * (1.0f / 3.0f);
        edge.high = edge.low * -1.0f;
        return;
    }
    const float distance = length(high - low);
    const Vec straight = normalize(high - low);
    const Vec back = straight * -1.0f;
    const auto across = [&](const Vec& tangent) { return tangent - straight * dot(tangent, straight); };
    Vec bendLow = across(findTangent(straight, edge, true)), bendHigh = across(findTangent(back, edge, false));
    if (edge.isSteady) {
        // A bar whose end is rounded has a normal there that leans, and would bulge. The side of something round
        // bends the same way at both ends.
        const float sizeLow = length(bendLow), sizeHigh = length(bendHigh);
        const float limit = dot(bendLow, bendHigh) > 0.5f * sizeLow * sizeHigh ? 1.5f * std::min(sizeLow, sizeHigh) : 0.0f;
        bendLow = bendLow * (edge.share * (sizeLow > limit ? limit / sizeLow : 1.0f));
        bendHigh = bendHigh * (edge.share * (sizeHigh > limit ? limit / sizeHigh : 1.0f));
    }
    const float share = findShare(edge);
    bendLow = bendLow * share;
    bendHigh = bendHigh * share;
    edge.low = makeHandle(straight, bendLow, distance);
    edge.high = makeHandle(back, bendHigh, distance);
}

// Badges, pockets and eyes lie closely above something round, which must not come through them.
class Layers {
public:
    Layers(Edges& edges, const EdgesOf& edgesOf, const std::vector<Vec>& places, const std::vector<Triangle>& triangles)
        : mEdges(edges), mEdgesOf(edgesOf), mPlaces(places), mTriangles(triangles) {
        float total = 0.0f;
        for (const auto& [key, edge] : edges) {
            total += length(places[key >> 32] - places[key & 0xFFFFFFFF]);
        }
        mCell = std::max(total / static_cast<float>(std::max<size_t>(edges.size(), 1)), 1e-4f);
        mBoxes.reserve(triangles.size());
        mSeenBy.resize(triangles.size());
        for (uint32_t i = 0; i < triangles.size(); i++) {
            Box& box = mBoxes.emplace_back();
            for (int k = 0; k < 3; k++) {
                box.add(corner(i, k));
            }
            const Vec &least = box.least, &most = box.most;
            const auto count = [&](float from, float to) { return (to - from) / mCell + 1.0f; };
            if (count(least.x, most.x) * count(least.y, most.y) * count(least.z, most.z) > 1000.0f) {
                mLarge.push_back(i);
                continue;
            }
            forCells(least, most, [&](const Key& key) { mCells[key].push_back(i); });
        }
    }

    void limit() {
        std::vector<float> shares(mTriangles.size(), 1.0f);
        for (uint32_t i = 0; i < mTriangles.size(); i++) {
            shares[i] = findShare(i);
        }
        std::unordered_map<Edge*, float> most;
        for (uint32_t i = 0; i < mTriangles.size(); i++) {
            for (int side = 0; side < 3 && shares[i] < 1.0f; side++) {
                if (Edge* edge = getEdge(i, side)) {
                    float& share = most.try_emplace(edge, 1.0f).first->second;
                    share = std::min(share, shares[i]);
                }
            }
        }
        for (auto& [key, edge] : mEdges) {
            const auto found = most.find(&edge);
            if (found != most.end() && edge.circle < 0) {
                const Vec flat = (mPlaces[key & 0xFFFFFFFF] - mPlaces[key >> 32]) * (1.0f / 3.0f);
                edge.low = flat + (edge.low - flat) * found->second;
                edge.high = (edge.high + flat) * found->second - flat;
            }
        }
    }

private:
    struct Box {
        Vec least = {1e30f, 1e30f, 1e30f}, most = {-1e30f, -1e30f, -1e30f};

        void add(const Vec& v) {
            least = {std::min(least.x, v.x), std::min(least.y, v.y), std::min(least.z, v.z)};
            most = {std::max(most.x, v.x), std::max(most.y, v.y), std::max(most.z, v.z)};
        }
        bool touches(const Box& other) const {
            return least.x <= other.most.x && other.least.x <= most.x && least.y <= other.most.y &&
                   other.least.y <= most.y && least.z <= other.most.z && other.least.z <= most.z;
        }
    };
    using Key = std::array<int, 3>;
    struct Hash {
        size_t operator()(const Key& key) const {
            return static_cast<size_t>(key[0] * 73856093LL ^ key[1] * 19349663LL ^ key[2] * 83492791LL);
        }
    };

    const Vec& corner(uint32_t triangle, int i) const { return mPlaces[mTriangles[triangle].place[i]]; }

    Edge* getEdge(uint32_t triangle, int side) const { return mEdgesOf[triangle][side]; }

    template <typename Use>
    void forCells(const Vec& least, const Vec& most, const Use& use) const {
        const auto cell = [&](float value) { return static_cast<int>(std::floor(value / mCell)); };
        for (int x = cell(least.x); x <= cell(most.x); x++) {
            for (int y = cell(least.y); y <= cell(most.y); y++) {
                for (int z = cell(least.z); z <= cell(most.z); z++) {
                    use(Key{x, y, z});
                }
            }
        }
    }

    // How much of its bend a triangle can keep
    float findShare(uint32_t index) {
        Vec bends[3]; // in the middle of each side
        float largest = 0.0f;
        for (int side = 0; side < 3; side++) {
            const Edge* edge = getEdge(index, side);
            if (edge == nullptr) {
                return 1.0f;
            }
            bends[side] = (edge->low + edge->high) * 0.375f;
            largest = std::max(largest, length(bends[side]));
        }
        if (largest < 1e-5f) {
            return 1.0f;
        }
        static const float kPoints[][3] = {{0.5f, 0.5f, 0.0f}, {0.0f, 0.5f, 0.5f}, {0.5f, 0.0f, 0.5f}, {0.34f, 0.33f, 0.33f},
                                           {0.6f, 0.2f, 0.2f}, {0.2f, 0.6f, 0.2f}, {0.2f, 0.2f, 0.6f}, {0.75f, 0.25f, 0.0f},
                                           {0.25f, 0.75f, 0.0f}, {0.0f, 0.75f, 0.25f}, {0.0f, 0.25f, 0.75f}, {0.25f, 0.0f, 0.75f},
                                           {0.75f, 0.0f, 0.25f}};
        const float kMargin = 1.5f; // what is above it may be flat where this is round
        struct Way {
            Vec from, way;
            Box box;
        };
        std::array<Way, std::size(kPoints)> ways;
        Box all;
        for (size_t i = 0; i < ways.size(); i++) {
            const auto& at = kPoints[i];
            Way& way = ways[i];
            way.from = corner(index, 0) * at[0] + corner(index, 1) * at[1] + corner(index, 2) * at[2];
            // About what the shader does
            way.way = (bends[0] * (at[0] * at[1]) + bends[1] * (at[1] * at[2]) + bends[2] * (at[2] * at[0])) * 4.0f * kMargin;
            for (const Vec& end : {way.from, way.from + way.way}) {
                way.box.add(end);
                all.add(end);
            }
        }
        float share = 1.0f;
        for (const uint32_t other : findOthers(index, all)) {
            for (const Way& way : ways) {
                if (way.box.touches(mBoxes[other])) {
                    share = std::min(share, cut(other, way.from, way.way));
                }
            }
        }
        return share;
    }

    // Those that come close to a box, without the triangle itself and its neighbors
    const std::vector<uint32_t>& findOthers(uint32_t index, const Box& box) {
        mOthers.clear();
        const Triangle& own = mTriangles[index];
        const auto check = [&](const std::vector<uint32_t>& others) {
            for (const uint32_t other : others) {
                if (std::exchange(mSeenBy[other], index + 1) == index + 1 || !box.touches(mBoxes[other])) {
                    continue;
                }
                const uint32_t(&place)[3] = mTriangles[other].place;
                const bool isNeighbor = std::any_of(place, place + 3, [&](uint32_t id) {
                    return id == own.place[0] || id == own.place[1] || id == own.place[2];
                });
                if (!isNeighbor) {
                    mOthers.push_back(other);
                }
            }
        };
        check(mLarge);
        const auto count = [&](float from, float to) { return (to - from) / mCell + 1.0f; };
        if (!(count(box.least.x, box.most.x) * count(box.least.y, box.most.y) * count(box.least.z, box.most.z) <=
              static_cast<float>(mCells.size()))) { // most of them would be empty
            for (const auto& [key, others] : mCells) {
                check(others);
            }
            return mOthers;
        }
        forCells(box.least, box.most, [&](const Key& key) {
            const auto found = mCells.find(key);
            if (found != mCells.end()) {
                check(found->second);
            }
        });
        return mOthers;
    }

    // Where a way goes through a triangle, or 1
    float cut(uint32_t triangle, const Vec& from, const Vec& way) const {
        const Vec &a = corner(triangle, 0), ab = corner(triangle, 1) - a, ac = corner(triangle, 2) - a;
        const Vec across = cross(way, ac);
        const float size = dot(ab, across);
        if (std::abs(size) < 1e-20f) {
            return 1.0f;
        }
        const Vec start = from - a, other = cross(start, ab);
        const float u = dot(start, across) / size, v = dot(way, other) / size, t = dot(ac, other) / size;
        return u >= 0.0f && v >= 0.0f && u + v <= 1.0f && t >= 0.0f && t < 1.0f ? t : 1.0f;
    }

    Edges& mEdges;
    const EdgesOf& mEdgesOf;
    const std::vector<Vec>& mPlaces;
    const std::vector<Triangle>& mTriangles;
    float mCell;
    std::unordered_map<Key, std::vector<uint32_t>, Hash> mCells;
    std::vector<Box> mBoxes;       // of each triangle
    std::vector<uint32_t> mSeenBy; // of each triangle: 1 + the last one that has looked at it
    std::vector<uint32_t> mOthers;
    std::vector<uint32_t> mLarge; // would be in too many cells, like a blade among small parts
};

} // namespace detail

// The sides of scenery go out so far at most, in meters. Nobody can walk on what is added, or stand on it where a hole
// gets larger.
constexpr float kMostSceneryBulge = 1.0f;

// Something small may be drawn in a larger size. `reach` is that of Result.
inline bool isScaledTooFar(float reach, float scale) { return reach * scale > 1.05f * kMostSceneryBulge; }

// `start` has the positions that the triangles name. In scenery only rings become round, and all else stays straight.
// Their sides go out farther than kMostSceneryBulge only where `isOutOfReach` says so, if there is one.
inline Result findCurves(const std::vector<Vec>& start, const std::vector<Triangle>& triangles, bool isScenery = false,
                         const IsOutOfReach& isOutOfReach = {}) {
    using namespace detail;
    Edges edges;
    edges.reserve(triangles.size() * 2);
    EdgesOf edgesOf;
    edgesOf.reserve(triangles.size());
    for (const Triangle& triangle : triangles) {
        std::array<Edge*, 3>& own = edgesOf.emplace_back();
        for (int i = 0; i < 3; i++) {
            const int next = (i + 1) % 3;
            const uint32_t a = triangle.place[i], b = triangle.place[next];
            if (a == b) {
                continue;
            }
            Edge& edge = edges[edgeKey(a, b)];
            own[i] = &edge;
            if (!triangle.isFlat) {
                edge.sides.push_back(a < b ? Side{triangle.normal[i], triangle.normal[next]}
                                           : Side{triangle.normal[next], triangle.normal[i]});
            }
            edge.isRigid |= triangle.isRigid;
            edge.isSteady |= triangle.isRigid || triangle.isSteady;
            edge.isStraight |= triangle.isStraight[i];
            if (dot(triangle.limb, triangle.limb) != 0.0f) {
                edge.limb = triangle.limb;
            }
        }
    }
    for (auto& [key, edge] : edges) {
        edge.isCrease = findCrease(edge);
    }
    straightenLongSides(edges, start);
    std::vector<Vec> places = start;
    const Rings rings(edges, places, isScenery, isScenery ? kMostSceneryBulge : 1e9f, isOutOfReach);
    for (auto& [key, edge] : edges) {
        if (dot(edge.limb, edge.limb) != 0.0f) {
            keepThickness(edge, places[key & 0xFFFFFFFF] - places[key >> 32]);
        }
        edge.isStraight |= isScenery;
        const Vec &low = places[key >> 32], &high = places[key & 0xFFFFFFFF];
        bendEdge(edge, low, high, rings.circles());
        // What is beside a ring can have a larger radius than it, longer sides, and a radius that changes
        if (isScenery && edge.circle >= 0) {
            const float bulge = findBulge(edge, high - low);
            if (bulge > 1.05f * kMostSceneryBulge &&
                !(rings.circles()[edge.circle].isLarge && isSideOutOfReach(isOutOfReach, low, high, bulge))) {
                edge.circle = -1;
                bendEdge(edge, low, high, rings.circles());
            }
        }
    }
    if (!isScenery) {
        Layers(edges, edgesOf, places, triangles).limit();
    }
    Result result;
    std::vector<float> bulges;
    bulges.reserve(edges.size());
    for (const auto& [key, edge] : edges) {
        bulges.push_back(findBulge(edge, places[key & 0xFFFFFFFF] - places[key >> 32]));
    }

    result.moves.reserve(places.size());
    for (size_t i = 0; i < places.size(); i++) {
        result.moves.push_back(places[i] - start[i]);
    }
    result.curves.reserve(triangles.size());
    for (size_t index = 0; index < triangles.size(); index++) {
        const Triangle& triangle = triangles[index];
        Curves& curves = result.curves.emplace_back();
        bool isBent = false;
        for (int i = 0; i < 3; i++) {
            const uint32_t a = triangle.place[i], b = triangle.place[(i + 1) % 3];
            if (a == b) {
                continue;
            }
            const Edge& edge = *edgesOf[index][i];
            isBent |= !isScenery || edge.circle >= 0 || dot(result.moves[a], result.moves[a]) != 0.0f;
            curves.handle[i * 2] = a < b ? edge.low : edge.high;
            curves.handle[i * 2 + 1] = a < b ? edge.high : edge.low;
            curves.reversed |= a < b ? 0u : 1u << i;
        }
        result.isBent.push_back(isBent);
    }
    if (isScenery) {
        findRegions(&result, places, triangles, edgesOf, rings.circles());
        const auto add = [&](float bulge) {
            if (bulge > 1.05f * kMostSceneryBulge) {
                result.hasLarge = true;
            } else {
                result.reach = std::max(result.reach, bulge);
            }
        };
        for (const Ring& ring : result.rings) {
            add(ring.bulge);
        }
        for (const Vec& move : result.moves) {
            add(length(move));
        }
    }
    if (!bulges.empty()) {
        const auto most = bulges.begin() + static_cast<std::ptrdiff_t>((bulges.size() - 1) * 19 / 20);
        std::nth_element(bulges.begin(), most, bulges.end());
        result.bulge = *most;
    }
    return result;
}

// As the shader has it, with 11 bits.
inline uint16_t toHalf(float value) {
    const uint16_t sign = std::signbit(value) ? 0x8000 : 0;
    const float size = std::abs(value);
    if (!(size >= 5.9604645e-8f)) {
        return sign;
    }
    if (size >= 65504.0f) {
        return sign | 0x7BFF; // the largest one
    }
    int exponent;
    std::frexp(size, &exponent); // 0.5 to 1
    exponent = std::max(exponent - 1, -14);
    const long mantissa = std::lround(std::ldexp(size, 10 - exponent)); // 1024 to 2048, or less for the smallest
    // One that is rounded up to 2048 goes on into the exponent
    return static_cast<uint16_t>(sign | (((exponent + 14) << 10) + mantissa));
}

} // namespace curved_triangles
