#include "kyoshin/cf/ProceduralCaveGen.hpp"
#include "monado/procedural_cave_bridge.hpp"

#include <monolib/coli/CColiMoverState.hpp>
#include <monolib/scn/CWalkGraph.hpp>
#include <monolib/scn/ScnIdFile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <queue>

namespace procedural_cave {
namespace {

constexpr f32 kPi = 3.14159265358979323846f;

struct Vec3 {
    f32 x, y, z;
};

static inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline Vec3 operator*(const Vec3& a, f32 s) { return {a.x * s, a.y * s, a.z * s}; }

static inline f32 dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

static inline Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static inline Vec3 normalize3(const Vec3& v) {
    f32 len2 = dot3(v, v);
    if (len2 <= 1e-12f) {
        return {0.0f, 1.0f, 0.0f};
    }
    f32 inv = 1.0f / std::sqrt(len2);
    return {v.x * inv, v.y * inv, v.z * inv};
}

static inline f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

static inline u8 toU8(f32 v) {
    f32 c = clampf(v, 0.0f, 1.0f);
    return static_cast<u8>(c * 255.0f + 0.5f);
}

static inline s16 packNormalS16(f32 v) {
    f32 scaled = clampf(v * 16384.0f, -32767.0f, 32767.0f);
    return static_cast<s16>(std::lround(scaled));
}

// Deterministic SplitMix-based PRNG.
class Rng {
public:
    explicit Rng(u32 seed) : mState(seed ? seed : 0x9E3779B9u) {}

    u32 nextU32() {
        u64 z = (mState += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<u32>(z ^ (z >> 31));
    }

    f32 nextFloat() { return static_cast<f32>(nextU32() & 0xFFFFFFu) / static_cast<f32>(0x1000000u); }

    int nextInt(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + static_cast<int>(nextU32() % static_cast<u32>(hi - lo + 1));
    }

private:
    u64 mState;
};

// Smooth 2D value noise for floor/ceiling undulation and wall organic displacement.
static f32 hash2(int ix, int iz, u32 seed) {
    u32 h = static_cast<u32>(ix) * 374761393u + static_cast<u32>(iz) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<f32>(h & 0xFFFFu) / 65535.0f;
}

static f32 valueNoise2D(f32 x, f32 z, u32 seed) {
    int ix = static_cast<int>(std::floor(x));
    int iz = static_cast<int>(std::floor(z));
    f32 fx = x - static_cast<f32>(ix);
    f32 fz = z - static_cast<f32>(iz);
    f32 ux = fx * fx * (3.0f - 2.0f * fx);
    f32 uz = fz * fz * (3.0f - 2.0f * fz);

    f32 a = hash2(ix, iz, seed);
    f32 b = hash2(ix + 1, iz, seed);
    f32 c = hash2(ix, iz + 1, seed);
    f32 d = hash2(ix + 1, iz + 1, seed);
    f32 ab = a + (b - a) * ux;
    f32 cd = c + (d - c) * ux;
    return ab + (cd - ab) * uz;
}

static f32 fbm2D(f32 x, f32 z, u32 seed) {
    f32 sum = 0.0f;
    f32 amp = 0.5f;
    f32 freq = 1.0f;
    for (int i = 0; i < 3; i++) {
        sum += amp * (valueNoise2D(x * freq, z * freq, seed + i * 97u) * 2.0f - 1.0f);
        freq *= 2.03f;
        amp *= 0.5f;
    }
    return sum;
}

static void carveDisk(std::vector<u8>& open, int cx, int cz, f32 radius) {
    constexpr int W = CaveData::kGridW;
    constexpr int D = CaveData::kGridD;
    int r = static_cast<int>(std::ceil(radius));
    f32 r2 = radius * radius;
    for (int dz = -r; dz <= r; dz++) {
        int z = cz + dz;
        if (z < 2 || z >= D - 2) continue;
        for (int dx = -r; dx <= r; dx++) {
            int x = cx + dx;
            if (x < 2 || x >= W - 2) continue;
            if (static_cast<f32>(dx * dx + dz * dz) <= r2) {
                open[z * W + x] = 1;
            }
        }
    }
}

static void carveTunnel(std::vector<u8>& open, int x0, int z0, int x1, int z1, Rng& rng, u32 seed) {
    f32 fx0 = static_cast<f32>(x0);
    f32 fz0 = static_cast<f32>(z0);
    f32 fx1 = static_cast<f32>(x1);
    f32 fz1 = static_cast<f32>(z1);
    f32 dx = fx1 - fx0;
    f32 dz = fz1 - fz0;
    f32 len = std::sqrt(dx * dx + dz * dz);
    if (len < 0.5f) return;

    f32 px = -dz / len;
    f32 pz = dx / len;
    f32 bend = (rng.nextFloat() * 2.0f - 1.0f) * std::min(5.0f, len * 0.25f);
    int steps = std::max(4, static_cast<int>(len * 2.0f));
    for (int i = 0; i <= steps; i++) {
        f32 t = static_cast<f32>(i) / static_cast<f32>(steps);
        f32 curve = std::sin(t * kPi) * bend;
        f32 cx = fx0 + dx * t + px * curve;
        f32 cz = fz0 + dz * t + pz * curve;
        f32 radius = 1.65f + 0.42f * valueNoise2D(cx * 0.22f, cz * 0.22f, seed ^ 0x55AAu);
        carveDisk(open, static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(cz)), radius);
    }
}

// Keep only the connected component reachable from (startX, startZ).
static void pruneDisconnected(std::vector<u8>& open, int startX, int startZ) {
    constexpr int W = CaveData::kGridW;
    constexpr int D = CaveData::kGridD;
    std::vector<u8> visited(W * D, 0);
    std::queue<int> q;
    int startIdx = startZ * W + startX;
    if (!open[startIdx]) return;
    visited[startIdx] = 1;
    q.push(startIdx);

    static constexpr int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        int cx = cur % W;
        int cz = cur / W;
        for (const auto& d : kDirs) {
            int nx = cx + d[0];
            int nz = cz + d[1];
            if (nx < 0 || nx >= W || nz < 0 || nz >= D) continue;
            int nidx = nz * W + nx;
            if (open[nidx] && !visited[nidx]) {
                visited[nidx] = 1;
                q.push(nidx);
            }
        }
    }
    open.swap(visited);
}

static void computeWallDistance(const std::vector<u8>& open, std::vector<u8>& wallDist) {
    constexpr int W = CaveData::kGridW;
    constexpr int D = CaveData::kGridD;
    wallDist.assign(W * D, 0);
    std::queue<int> q;
    for (int z = 0; z < D; z++) {
        for (int x = 0; x < W; x++) {
            int idx = z * W + x;
            if (!open[idx]) {
                q.push(idx);
            } else {
                wallDist[idx] = 255;
            }
        }
    }
    static constexpr int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        int cx = cur % W;
        int cz = cur / W;
        u8 nextDist = static_cast<u8>(std::min<int>(254, wallDist[cur] + 1));
        for (const auto& d : kDirs) {
            int nx = cx + d[0];
            int nz = cz + d[1];
            if (nx < 0 || nx >= W || nz < 0 || nz >= D) continue;
            int nidx = nz * W + nx;
            if (wallDist[nidx] > nextDist) {
                wallDist[nidx] = nextDist;
                q.push(nidx);
            }
        }
    }
}

// Evaluates vertex lighting matched to vanilla Tephra Cave (ma0201) at 1x TEV scale:
// moody dark olive-grey gravel floor, dark cool slate-blue craggy walls with readable
// facet highlights, and restrained localized warm amber lantern pools.
static void shadeVertex(CaveVertex& v, f32 distWall, f32 wallBlend, bool isCeiling,
                        const std::vector<CaveLight>& lights) {
    const f32 floorR = 0.31f, floorG = 0.32f, floorB = 0.29f;
    const f32 wallR  = 0.28f, wallG  = 0.34f, wallB  = 0.42f;
    const f32 ceilR  = 0.20f, ceilG  = 0.26f, ceilB  = 0.34f;

    f32 rockR = isCeiling ? ceilR : wallR;
    f32 rockG = isCeiling ? ceilG : wallG;
    f32 rockB = isCeiling ? ceilB : wallB;

    f32 baseR = floorR + (rockR - floorR) * wallBlend;
    f32 baseG = floorG + (rockG - floorG) * wallBlend;
    f32 baseB = floorB + (rockB - floorB) * wallBlend;

    // Multi-scale rock/gravel mottling so surfaces have rich Tephra crevice contrast.
    f32 macroVar = 0.72f + 0.46f * valueNoise2D(v.x * 0.15f + v.y * 0.13f, v.z * 0.15f - v.y * 0.10f, 0xCAFEu);
    f32 detailVar = 0.85f + 0.28f * valueNoise2D(v.x * 0.48f, v.z * 0.48f + v.y * 0.41f, 0xBEEFu);
    f32 var = macroVar * detailVar;
    baseR *= var;
    baseG *= var;
    baseB *= var;

    // Subtle crevice AO along wall coves and overhangs.
    f32 ao = clampf(0.55f + 0.18f * std::min(distWall, 2.5f), 0.55f, 1.0f);

    // Craggy rock directional shading: upward rock ledges catch cool blue cavern bounce,
    // downward overhangs drop into deep charcoal shadow.
    f32 upDot = clampf(v.ny * 0.5f + 0.5f, 0.0f, 1.0f);
    f32 sideDot = clampf(v.nx * 0.45f + v.ny * 0.75f + v.nz * 0.48f, 0.0f, 1.0f);
    f32 dirShade = 0.40f + 0.40f * upDot + 0.30f * sideDot;

    f32 litR = baseR * ao * dirShade * 0.88f;
    f32 litG = baseG * ao * dirShade * 0.93f;
    f32 litB = baseB * ao * dirShade * 1.04f;

    // Point lights (restrained warm amber lanterns + soft cool blue cavern bounce).
    for (const CaveLight& l : lights) {
        f32 dx = l.x - v.x;
        f32 dy = l.y - v.y;
        f32 dz = l.z - v.z;
        f32 dist2 = dx * dx + dy * dy + dz * dz;
        f32 r2 = l.radius * l.radius;
        if (dist2 >= r2) continue;
        f32 dist = std::sqrt(dist2);
        f32 invDist = dist > 1e-4f ? (1.0f / dist) : 0.0f;
        f32 ndotl = clampf((dx * v.nx + dy * v.ny + dz * v.nz) * invDist, 0.0f, 1.0f);
        f32 wrap = 0.30f + 0.70f * ndotl;
        f32 atten = 1.0f - (dist / l.radius);
        atten = atten * atten;
        f32 contrib = atten * wrap;
        litR += baseR * l.r * contrib * 0.75f;
        litG += baseG * l.g * contrib * 0.75f;
        litB += baseB * l.b * contrib * 0.75f;
    }

    v.r = toU8(litR);
    v.g = toU8(litG);
    v.b = toU8(litB);
    v.a = toU8(wallBlend);
}

static u32 pushCaveVertex(CaveData& cave, const Vec3& pos, const Vec3& nrm,
                          f32 u, f32 v, f32 u2, f32 v2,
                          f32 distWall, f32 wallBlend, bool isCeiling) {
    u32 idx = static_cast<u32>(cave.vertices.size());
    CaveVertex cv{};
    cv.x = pos.x;
    cv.y = pos.y;
    cv.z = pos.z;
    cv.nx = nrm.x;
    cv.ny = nrm.y;
    cv.nz = nrm.z;
    cv.u = u;
    cv.v = v;
    cv.u2 = u2;
    cv.v2 = v2;
    shadeVertex(cv, distWall, wallBlend, isCeiling, cave.lights);
    cave.vertices.push_back(cv);
    return idx;
}

static void addIndexedQuad(CaveData& cave, u32 i0, u32 i1, u32 i2, u32 i3) {
    cave.indices.push_back(i0);
    cave.indices.push_back(i1);
    cave.indices.push_back(i2);
    cave.indices.push_back(i0);
    cave.indices.push_back(i2);
    cave.indices.push_back(i3);
}

// Emits a hanging craggy rock stalactite from the ceiling (part of rock mesh).
static void addStalactite(CaveData& cave, f32 x, f32 ceilY, f32 z, f32 baseRad, f32 length) {
    constexpr int kSides = 6;
    const f32 uvScale = 0.20f;
    Vec3 tip = {x, ceilY - length, z};
    for (int s = 0; s < kSides; s++) {
        f32 a0 = (2.0f * kPi * s) / kSides;
        f32 a1 = (2.0f * kPi * (s + 1)) / kSides;
        Vec3 b0 = {x + std::cos(a0) * baseRad, ceilY + 0.45f, z + std::sin(a0) * baseRad};
        Vec3 b1 = {x + std::cos(a1) * baseRad, ceilY + 0.45f, z + std::sin(a1) * baseRad};
        Vec3 n = normalize3(cross3(b1 - b0, tip - b0));
        u32 base = static_cast<u32>(cave.vertices.size());
        const Vec3 pts[3] = {b0, b1, tip};
        const f32 us[3] = {s * 0.45f, (s + 1) * 0.45f, (s + 0.5f) * 0.45f};
        const f32 vs[3] = {0.0f, 0.0f, length * uvScale};
        const f32 ds[3] = {0.7f, 0.7f, 1.4f};
        for (int i = 0; i < 3; i++) {
            pushCaveVertex(cave, pts[i], n, us[i], vs[i], us[i], vs[i], ds[i], 1.0f, true);
        }
        cave.indices.push_back(base + 0);
        cave.indices.push_back(base + 1);
        cave.indices.push_back(base + 2);
    }
}

// Emits a Tephra-style tripod work lantern (dark iron legs + glowing warm amber bulb)
// into cave.crystalVertices/Indices so warm light pools have a grounded in-world fixture.
static void addWorkLantern(CaveData& cave, f32 x, f32 floorY, f32 z) {
    auto pushTri = [&](const Vec3& a, u8 ar, u8 ag, u8 ab,
                       const Vec3& c, u8 cr, u8 cg, u8 cb,
                       const Vec3& d, u8 dr, u8 dg, u8 db) {
        u32 idx = static_cast<u32>(cave.crystalVertices.size());
        Vec3 n = normalize3(cross3(c - a, d - a));
        cave.crystalVertices.push_back({a.x, a.y, a.z, n.x, n.y, n.z, 0.0f, 0.0f, 0.0f, 0.0f, ar, ag, ab, 0xFF});
        cave.crystalVertices.push_back({c.x, c.y, c.z, n.x, n.y, n.z, 0.0f, 0.0f, 0.0f, 0.0f, cr, cg, cb, 0xFF});
        cave.crystalVertices.push_back({d.x, d.y, d.z, n.x, n.y, n.z, 0.0f, 0.0f, 0.0f, 0.0f, dr, dg, db, 0xFF});
        cave.crystalIndices.push_back(idx + 0);
        cave.crystalIndices.push_back(idx + 1);
        cave.crystalIndices.push_back(idx + 2);
    };

    const f32 topY = floorY + 1.85f;
    // 3 dark iron tripod legs.
    for (int leg = 0; leg < 3; leg++) {
        f32 ang = (2.0f * kPi * leg) / 3.0f + 0.3f;
        f32 perpX = -std::sin(ang) * 0.045f;
        f32 perpZ = std::cos(ang) * 0.045f;
        Vec3 footA = {x + std::cos(ang) * 0.42f - perpX, floorY - 0.05f, z + std::sin(ang) * 0.42f - perpZ};
        Vec3 footB = {x + std::cos(ang) * 0.42f + perpX, floorY - 0.05f, z + std::sin(ang) * 0.42f + perpZ};
        Vec3 topA = {x + std::cos(ang) * 0.08f - perpX, topY, z + std::sin(ang) * 0.08f - perpZ};
        Vec3 topB = {x + std::cos(ang) * 0.08f + perpX, topY, z + std::sin(ang) * 0.08f + perpZ};
        pushTri(footA, 45, 42, 38, topA, 68, 60, 50, topB, 68, 60, 50);
        pushTri(footA, 45, 42, 38, topB, 68, 60, 50, footB, 45, 42, 38);
        // Back face so legs are visible from all sides.
        pushTri(footB, 45, 42, 38, topB, 68, 60, 50, topA, 68, 60, 50);
        pushTri(footB, 45, 42, 38, topA, 68, 60, 50, footA, 45, 42, 38);
    }

    // Glowing warm amber glass lantern lamp on top (octahedron).
    constexpr int kSides = 6;
    const f32 bulbY = topY + 0.24f;
    const f32 bulbR = 0.19f;
    Vec3 bot = {x, topY - 0.02f, z};
    Vec3 tip = {x, topY + 0.52f, z};
    for (int s = 0; s < kSides; s++) {
        f32 a0 = (2.0f * kPi * s) / kSides;
        f32 a1 = (2.0f * kPi * (s + 1)) / kSides;
        Vec3 m0 = {x + std::cos(a0) * bulbR, bulbY, z + std::sin(a0) * bulbR};
        Vec3 m1 = {x + std::cos(a1) * bulbR, bulbY, z + std::sin(a1) * bulbR};
        pushTri(bot, 220, 155, 50, m0, 255, 228, 130, m1, 255, 228, 130);
        pushTri(m0, 255, 228, 130, tip, 255, 245, 195, m1, 255, 228, 130);
    }
}

// ============================================================================
// IDDE (collision + AABB BVH) binary serializer
// ============================================================================

struct ColiTreeNodeFile {
    u8 flags;
    u8 childCount;
    u16 pad_02;
    monado::be_u16 maxVertIdx;
    monado::be_u16 minVertIdx;
    monado::be_s32 listStart;
};
static_assert(sizeof(ColiTreeNodeFile) == 0xC);

constexpr u8 kColiTreeFaces = 2;

struct FaceBounds {
    u16 faceIdx;
    Vec3 minP;
    Vec3 maxP;
    Vec3 centroid;
};

struct BuiltBvh {
    std::vector<ColiTreeNodeFile> nodes;
    std::vector<ml::FileVec3> verts;
    std::vector<monado::be_u16> indices;
};

static u16 buildBvhRecursive(BuiltBvh& bvh, std::vector<FaceBounds>& faces, int start, int end) {
    Vec3 bMin = {std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(),
                 std::numeric_limits<f32>::max()};
    Vec3 bMax = {std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(),
                 std::numeric_limits<f32>::lowest()};
    Vec3 cMin = bMin;
    Vec3 cMax = bMax;

    for (int i = start; i < end; i++) {
        bMin.x = std::min(bMin.x, faces[i].minP.x);
        bMin.y = std::min(bMin.y, faces[i].minP.y);
        bMin.z = std::min(bMin.z, faces[i].minP.z);
        bMax.x = std::max(bMax.x, faces[i].maxP.x);
        bMax.y = std::max(bMax.y, faces[i].maxP.y);
        bMax.z = std::max(bMax.z, faces[i].maxP.z);

        cMin.x = std::min(cMin.x, faces[i].centroid.x);
        cMin.y = std::min(cMin.y, faces[i].centroid.y);
        cMin.z = std::min(cMin.z, faces[i].centroid.z);
        cMax.x = std::max(cMax.x, faces[i].centroid.x);
        cMax.y = std::max(cMax.y, faces[i].centroid.y);
        cMax.z = std::max(cMax.z, faces[i].centroid.z);
    }

    // Small epsilon pad so queries right on a plane never miss an AABB.
    constexpr f32 kPad = 0.05f;
    u16 minIdx = static_cast<u16>(bvh.verts.size());
    ml::FileVec3 fMin{};
    fMin.x = bMin.x - kPad;
    fMin.y = bMin.y - kPad;
    fMin.z = bMin.z - kPad;
    bvh.verts.push_back(fMin);

    u16 maxIdx = static_cast<u16>(bvh.verts.size());
    ml::FileVec3 fMax{};
    fMax.x = bMax.x + kPad;
    fMax.y = bMax.y + kPad;
    fMax.z = bMax.z + kPad;
    bvh.verts.push_back(fMax);

    u16 nodeIdx = static_cast<u16>(bvh.nodes.size());
    bvh.nodes.emplace_back();
    bvh.nodes[nodeIdx].pad_02 = 0;
    bvh.nodes[nodeIdx].minVertIdx = minIdx;
    bvh.nodes[nodeIdx].maxVertIdx = maxIdx;

    int count = end - start;
    if (count <= 8 || bvh.verts.size() + 4 >= 65500) {
        bvh.nodes[nodeIdx].flags = kColiTreeFaces;
        bvh.nodes[nodeIdx].childCount = 0;
        bvh.nodes[nodeIdx].listStart = static_cast<s32>(bvh.indices.size());
        monado::be_u16 cnt{};
        cnt = static_cast<u16>(count);
        bvh.indices.push_back(cnt);
        for (int i = start; i < end; i++) {
            monado::be_u16 fi{};
            fi = faces[i].faceIdx;
            bvh.indices.push_back(fi);
        }
        return nodeIdx;
    }

    f32 ex = cMax.x - cMin.x;
    f32 ey = cMax.y - cMin.y;
    f32 ez = cMax.z - cMin.z;
    int axis = 0;
    if (ey > ex && ey >= ez) axis = 1;
    else if (ez > ex && ez >= ey) axis = 2;

    int mid = start + count / 2;
    std::nth_element(faces.begin() + start, faces.begin() + mid, faces.begin() + end,
                     [axis](const FaceBounds& a, const FaceBounds& b) {
                         if (axis == 0) return a.centroid.x < b.centroid.x;
                         if (axis == 1) return a.centroid.y < b.centroid.y;
                         return a.centroid.z < b.centroid.z;
                     });

    u16 leftChild = buildBvhRecursive(bvh, faces, start, mid);
    u16 rightChild = buildBvhRecursive(bvh, faces, mid, end);

    bvh.nodes[nodeIdx].flags = 0;
    bvh.nodes[nodeIdx].childCount = 2;
    bvh.nodes[nodeIdx].listStart = static_cast<s32>(bvh.indices.size());
    monado::be_u16 c0{}, c1{};
    c0 = leftChild;
    c1 = rightChild;
    bvh.indices.push_back(c0);
    bvh.indices.push_back(c1);
    return nodeIdx;
}

static void appendBytes(std::vector<u8>& dst, const void* src, size_t size) {
    const u8* p = static_cast<const u8*>(src);
    dst.insert(dst.end(), p, p + size);
}

static void alignBuffer(std::vector<u8>& dst, size_t align) {
    while ((dst.size() % align) != 0) {
        dst.push_back(0);
    }
}

static std::vector<u8> buildIddeBlob(const CaveData& cave) {
    const u32 vertCount = static_cast<u32>(std::min<size_t>(cave.vertices.size(), 65535));
    const u32 faceCount = static_cast<u32>(std::min<size_t>(cave.indices.size() / 3, 65535));

    std::vector<ml::FileVec3> verts(vertCount);
    for (u32 i = 0; i < vertCount; i++) {
        verts[i].x = cave.vertices[i].x;
        verts[i].y = cave.vertices[i].y;
        verts[i].z = cave.vertices[i].z;
    }

    std::vector<CColiFace> faces(faceCount);
    std::vector<std::array<monado::be_s16, 3>> normals(faceCount);
    std::vector<std::array<std::array<monado::be_s16, 3>, 3>> edgeNormals(faceCount);
    std::vector<FaceBounds> bounds;
    bounds.reserve(faceCount);

    for (u32 f = 0; f < faceCount; f++) {
        u16 i0 = static_cast<u16>(std::min<u32>(cave.indices[f * 3 + 0], vertCount - 1));
        u16 i1 = static_cast<u16>(std::min<u32>(cave.indices[f * 3 + 1], vertCount - 1));
        u16 i2 = static_cast<u16>(std::min<u32>(cave.indices[f * 3 + 2], vertCount - 1));
        const Vec3 v0 = {cave.vertices[i0].x, cave.vertices[i0].y, cave.vertices[i0].z};
        const Vec3 v1 = {cave.vertices[i1].x, cave.vertices[i1].y, cave.vertices[i1].z};
        const Vec3 v2 = {cave.vertices[i2].x, cave.vertices[i2].y, cave.vertices[i2].z};

        Vec3 n = normalize3(cross3(v1 - v0, v2 - v0));
        f32 planeDist = dot3(n, v0);

        normals[f][0] = packNormalS16(n.x);
        normals[f][1] = packNormalS16(n.y);
        normals[f][2] = packNormalS16(n.z);

        // Inward edge normals in the triangle's plane: cross(N, v[(e+1)%3] - v[e]).
        const Vec3 vs[3] = {v0, v1, v2};
        for (int e = 0; e < 3; e++) {
            Vec3 edge = vs[(e + 1) % 3] - vs[e];
            Vec3 en = normalize3(cross3(n, edge));
            edgeNormals[f][e][0] = packNormalS16(en.x);
            edgeNormals[f][e][1] = packNormalS16(en.y);
            edgeNormals[f][e][2] = packNormalS16(en.z);
        }

        CColiFace& cf = faces[f];
        std::memset(&cf, 0, sizeof(cf));
        cf.planeDist = planeDist;
        cf.vertIdx[0] = i0;
        cf.vertIdx[1] = i1;
        cf.vertIdx[2] = i2;
        cf.edgeIdx = static_cast<u16>(f);
        cf.colorIdx[0] = 0;
        cf.colorIdx[1] = 0;
        cf.colorIdx[2] = 0;
        cf.scrollIdx = 0;
        cf.normalIdx = static_cast<u16>(f);
        cf.category = 0;

        FaceBounds fb{};
        fb.faceIdx = static_cast<u16>(f);
        fb.minP = {std::min({v0.x, v1.x, v2.x}), std::min({v0.y, v1.y, v2.y}), std::min({v0.z, v1.z, v2.z})};
        fb.maxP = {std::max({v0.x, v1.x, v2.x}), std::max({v0.y, v1.y, v2.y}), std::max({v0.z, v1.z, v2.z})};
        fb.centroid = {(v0.x + v1.x + v2.x) * (1.0f / 3.0f), (v0.y + v1.y + v2.y) * (1.0f / 3.0f),
                       (v0.z + v1.z + v2.z) * (1.0f / 3.0f)};
        bounds.push_back(fb);
    }

    BuiltBvh bvh;
    u16 rootNode = 0;
    if (!bounds.empty()) {
        rootNode = buildBvhRecursive(bvh, bounds, 0, static_cast<int>(bounds.size()));
    }

    // 7 chunks: FACES, VERTS, EDGE_NORMALS, NORMALS, CATEGORIES, PALETTE, TREE
    constexpr u16 kNumEntries = 7;
    std::vector<u8> out;
    out.resize(8 + kNumEntries * sizeof(ScnResEntry), 0);

    auto writeHeader = [&](const ScnResEntry* entries) {
        ScnIdFile hdr{};
        hdr.magic = 'IDDE';
        hdr.version = 0x3EA;
        hdr.numEntries = kNumEntries;
        std::memcpy(out.data(), &hdr, 8);
        std::memcpy(out.data() + 8, entries, kNumEntries * sizeof(ScnResEntry));
    };

    ScnResEntry entries[kNumEntries]{};

    // 0: COLI_CHUNK_FACES
    alignBuffer(out, 4);
    entries[0].type = COLI_CHUNK_FACES;
    entries[0].count = static_cast<u16>(faceCount);
    entries[0].offset = static_cast<u32>(out.size());
    {
        u8 faceHdr[0x20] = {};
        monado::be_u32 rootBe{};
        rootBe = rootNode;
        std::memcpy(faceHdr + 4, &rootBe, sizeof(rootBe));
        appendBytes(out, faceHdr, sizeof(faceHdr));
        if (!faces.empty()) {
            appendBytes(out, faces.data(), faces.size() * sizeof(CColiFace));
        }
    }

    // 1: COLI_CHUNK_VERTS
    alignBuffer(out, 4);
    entries[1].type = COLI_CHUNK_VERTS;
    entries[1].count = static_cast<u16>(vertCount);
    entries[1].offset = static_cast<u32>(out.size());
    if (!verts.empty()) {
        appendBytes(out, verts.data(), verts.size() * sizeof(ml::FileVec3));
    }

    // 2: COLI_CHUNK_EDGE_NORMALS
    alignBuffer(out, 4);
    entries[2].type = COLI_CHUNK_EDGE_NORMALS;
    entries[2].count = static_cast<u16>(faceCount);
    entries[2].offset = static_cast<u32>(out.size());
    if (!edgeNormals.empty()) {
        appendBytes(out, edgeNormals.data(), edgeNormals.size() * sizeof(edgeNormals[0]));
    }

    // 3: COLI_CHUNK_NORMALS
    alignBuffer(out, 4);
    entries[3].type = COLI_CHUNK_NORMALS;
    entries[3].count = static_cast<u16>(faceCount);
    entries[3].offset = static_cast<u32>(out.size());
    if (!normals.empty()) {
        appendBytes(out, normals.data(), normals.size() * sizeof(normals[0]));
    }

    // 4: COLI_CHUNK_CATEGORIES
    alignBuffer(out, 4);
    entries[4].type = COLI_CHUNK_CATEGORIES;
    entries[4].count = 1;
    entries[4].offset = static_cast<u32>(out.size());
    {
        monado::be_u32 cat0{};
        cat0 = 0;
        appendBytes(out, &cat0, sizeof(cat0));
    }

    // 5: COLI_CHUNK_PALETTE
    alignBuffer(out, 4);
    entries[5].type = COLI_CHUNK_PALETTE;
    entries[5].count = 1;
    entries[5].offset = static_cast<u32>(out.size());
    {
        ml::FileVec3 pal0{};
        pal0.x = 0.5f;
        pal0.y = 0.55f;
        pal0.z = 0.65f;
        appendBytes(out, &pal0, sizeof(pal0));
    }

    // 6: COLI_CHUNK_TREE
    alignBuffer(out, 4);
    u32 treeChunkOff = static_cast<u32>(out.size());
    entries[6].type = COLI_CHUNK_TREE;
    entries[6].count = 1;
    entries[6].offset = treeChunkOff;
    ColiTreeChunk treeHdr{};
    appendBytes(out, &treeHdr, sizeof(treeHdr));

    alignBuffer(out, 4);
    s32 nodesOff = static_cast<s32>(out.size());
    if (!bvh.nodes.empty()) {
        appendBytes(out, bvh.nodes.data(), bvh.nodes.size() * sizeof(ColiTreeNodeFile));
    }

    alignBuffer(out, 4);
    s32 vertsOff = static_cast<s32>(out.size());
    if (!bvh.verts.empty()) {
        appendBytes(out, bvh.verts.data(), bvh.verts.size() * sizeof(ml::FileVec3));
    }

    alignBuffer(out, 4);
    s32 indicesOff = static_cast<s32>(out.size());
    if (!bvh.indices.empty()) {
        appendBytes(out, bvh.indices.data(), bvh.indices.size() * sizeof(monado::be_u16));
    }

    treeHdr.pad_00 = 0;
    treeHdr.nodesOffset = nodesOff;
    treeHdr.vertsOffset = vertsOff;
    treeHdr.indicesOffset = indicesOff;
    std::memcpy(out.data() + treeChunkOff, &treeHdr, sizeof(treeHdr));

    writeHeader(entries);
    return out;
}

// ============================================================================
// WPOI (WalkGraph + wrapped IDDE) binary serializer
// ============================================================================

static std::vector<u8> buildWpoiAndIddeBlob(const CaveData& cave) {
    constexpr int W = CaveData::kGridW;
    constexpr int D = CaveData::kGridD;

    // Assign a WalkNode index to every open cell.
    std::vector<s32> cellToNode(W * D, -1);
    std::vector<WalkNode> nodes;
    nodes.reserve(W * D / 2);

    for (int cz = 0; cz < D; cz++) {
        for (int cx = 0; cx < W; cx++) {
            if (!cave.isOpen(cx, cz)) continue;
            s32 id = static_cast<s32>(nodes.size());
            cellToNode[cz * W + cx] = id;

            f32 x0 = CaveData::kOriginX + cx * CaveData::kCellSize;
            f32 z0 = CaveData::kOriginZ + cz * CaveData::kCellSize;
            f32 yCenter = 0.25f * (cave.floorAtVert(cx, cz) + cave.floorAtVert(cx + 1, cz) +
                                   cave.floorAtVert(cx, cz + 1) + cave.floorAtVert(cx + 1, cz + 1));

            WalkNode wn{};
            wn.y = yCenter;
            wn.edgeOffset = 0;
            wn.flags = 0;
            // Cell size is 2.0f -> 4 steps of 0.5f -> width = 3, depth = 3 (stored as size - 1).
            wn.width = 3;
            wn.depth = 3;
            wn.x = static_cast<s16>(std::lround(x0 * 2.0f));
            wn.z = static_cast<s16>(std::lround(z0 * 2.0f));
            nodes.push_back(wn);
        }
    }

    // Build edge pool: per-node neighbor lists + empty region link list + kd-tree leaf list.
    std::vector<monado::be_u16> edges;
    edges.reserve(nodes.size() * 5 + 16);

    static constexpr int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int cz = 0; cz < D; cz++) {
        for (int cx = 0; cx < W; cx++) {
            s32 id = cellToNode[cz * W + cx];
            if (id < 0) continue;

            u16 nbrs[4];
            u16 nbrCount = 0;
            for (const auto& d : kDirs) {
                int nx = cx + d[0];
                int nz = cz + d[1];
                if (nx < 0 || nx >= W || nz < 0 || nz >= D) continue;
                s32 nid = cellToNode[nz * W + nx];
                if (nid >= 0) {
                    nbrs[nbrCount++] = static_cast<u16>(nid);
                }
            }

            nodes[id].edgeOffset = static_cast<u32>(edges.size());
            monado::be_u16 cnt{};
            cnt = nbrCount;
            edges.push_back(cnt);
            for (u16 k = 0; k < nbrCount; k++) {
                monado::be_u16 nid{};
                nid = nbrs[k];
                edges.push_back(nid);
            }
        }
    }

    // Empty link list for region 0 (count = 0).
    u32 regionLinkListIdx = static_cast<u32>(edges.size());
    {
        monado::be_u16 zero{};
        zero = 0;
        edges.push_back(zero);
    }

    // Region tree kd-tree lists:
    // lists[0] = 1 (leaf list offset for cell 0)
    // lists[1] = 1 (count = 1 region)
    // lists[2] = 0 (region 0)
    u32 treeListBase = static_cast<u32>(edges.size());
    {
        monado::be_u16 v{};
        v = 1;
        edges.push_back(v);
        v = 1;
        edges.push_back(v);
        v = 0;
        edges.push_back(v);
    }

    // Single WalkRegion covering the entire cave.
    // WalkRegion::x/z are GQR5 fixed-point (scale 3 -> divided by 8 in CWalkGraph::findRegion).
    WalkRegion region0{};
    region0.nodeBase = 0;
    region0.nodeCount = static_cast<u16>(nodes.size());
    region0.linkList = regionLinkListIdx;
    region0.x = static_cast<s16>(std::lround(CaveData::kOriginX * 8.0f));
    region0.z = static_cast<s16>(std::lround(CaveData::kOriginZ * 8.0f));

    WalkKdSlot slots[2]{};
    // Slot 0: origin (-64, -64)
    slots[0].x = CaveData::kOriginX;
    slots[0].z = CaveData::kOriginZ;
    // Slot 1: cells-per-unit scale (1 / 128.0f)
    const f32 totalSize = CaveData::kGridW * CaveData::kCellSize;
    slots[1].x = 1.0f / totalSize;
    slots[1].z = 1.0f / totalSize;

    WalkKdNode kdNode0{};
    kdNode0.edgeBase = 0;
    kdNode0.originSlot = 0;
    kdNode0.mask = 1; // bit 0 = leaf
    kdNode0.scaleSlot = 1;
    kdNode0.cellsX = 1;
    kdNode0.cellsZ = 1;

    // Serialize WPOI header + WalkGraphHeader + tables, then append IDDE.
    std::vector<u8> out;
    out.resize(sizeof(ScnWpoiHeader) + sizeof(WalkGraphHeader), 0);
    const size_t graphBase = sizeof(ScnWpoiHeader);

    alignBuffer(out, 4);
    u32 offNodes = static_cast<u32>(out.size() - graphBase);
    if (!nodes.empty()) {
        appendBytes(out, nodes.data(), nodes.size() * sizeof(WalkNode));
    }

    alignBuffer(out, 4);
    u32 offRegions = static_cast<u32>(out.size() - graphBase);
    appendBytes(out, &region0, sizeof(region0));

    alignBuffer(out, 4);
    u32 offLinks = static_cast<u32>(out.size() - graphBase);
    u32 dummyZero = 0;
    appendBytes(out, &dummyZero, sizeof(dummyZero));

    alignBuffer(out, 4);
    u32 offEdges = static_cast<u32>(out.size() - graphBase);
    if (!edges.empty()) {
        appendBytes(out, edges.data(), edges.size() * sizeof(monado::be_u16));
    }

    alignBuffer(out, 4);
    u32 offField24 = static_cast<u32>(out.size() - graphBase);
    appendBytes(out, &dummyZero, sizeof(dummyZero));

    alignBuffer(out, 4);
    u32 offRegionTree = static_cast<u32>(out.size() - graphBase);
    WalkRegionTree rtree{};
    appendBytes(out, &rtree, sizeof(rtree));

    alignBuffer(out, 4);
    u32 offSlots = static_cast<u32>(out.size() - graphBase);
    appendBytes(out, slots, sizeof(slots));

    alignBuffer(out, 4);
    u32 offKdNodes = static_cast<u32>(out.size() - graphBase);
    appendBytes(out, &kdNode0, sizeof(kdNode0));

    rtree.pad_00 = 0;
    rtree.maxX = -CaveData::kOriginX;
    rtree.minX = CaveData::kOriginX;
    rtree.maxZ = -CaveData::kOriginZ;
    rtree.minZ = CaveData::kOriginZ;
    rtree.listBase = treeListBase;
    rtree.offSlots = offSlots;
    rtree.offNodes = offKdNodes;
    std::memcpy(out.data() + graphBase + offRegionTree, &rtree, sizeof(rtree));

    WalkGraphHeader gh{};
    gh.nodeCount = static_cast<u32>(nodes.size());
    gh.offNodes = offNodes;
    gh.regionCount = 1;
    gh.offRegions = offRegions;
    gh.linkCount = 0;
    gh.offLinks = offLinks;
    gh.edgeCount = static_cast<u32>(edges.size());
    gh.offEdges = offEdges;
    gh.pad_20 = 0;
    gh.offField24 = offField24;
    gh.offRegionTree = offRegionTree;
    gh.regionSize = totalSize;
    gh.vertClearanceMargin = 1.5f;
    std::memcpy(out.data() + graphBase, &gh, sizeof(gh));

    // Append IDDE collision blob on a 16-byte boundary.
    alignBuffer(out, 16);
    u32 idFileOffset = static_cast<u32>(out.size());
    std::vector<u8> idde = buildIddeBlob(cave);
    appendBytes(out, idde.data(), idde.size());

    ScnWpoiHeader wpoiHdr{};
    wpoiHdr.magic = 'WPOI';
    wpoiHdr.pad_04 = 0;
    wpoiHdr.idFileOffset = idFileOffset;
    std::memcpy(out.data(), &wpoiHdr, sizeof(wpoiHdr));

    return out;
}

// ============================================================================
// Procedural Minimap TPL (256x256 big-endian Wii TPL, GX_TF_RGBA8 4x4 tiled)
// ============================================================================

static void writeBE16(u8* p, u16 v) {
    p[0] = static_cast<u8>((v >> 8) & 0xFF);
    p[1] = static_cast<u8>(v & 0xFF);
}

static void writeBE32(u8* p, u32 v) {
    p[0] = static_cast<u8>((v >> 24) & 0xFF);
    p[1] = static_cast<u8>((v >> 16) & 0xFF);
    p[2] = static_cast<u8>((v >> 8) & 0xFF);
    p[3] = static_cast<u8>(v & 0xFF);
}

static std::vector<u8> buildMiniMapTpl(const CaveData& cave) {
    constexpr u32 kSize = CaveData::kMiniMapSize; // 512x512 crisp high-res minimap
    constexpr u32 kHeaderBytes = 0x40;            // 32-byte aligned pixel data offset
    constexpr u32 kPixelBytes = kSize * kSize * 4;
    std::vector<u8> out(kHeaderBytes + kPixelBytes, 0);

    // TPLPalette header (0x00..0x0B)
    writeBE32(out.data() + 0x00, 0x0020AF30u); // TPL_VERSION
    writeBE32(out.data() + 0x04, 1u);          // numDescriptors
    writeBE32(out.data() + 0x08, 0x0Cu);       // descriptorArray offset

    // TPLDescriptor 0 (0x0C..0x13)
    writeBE32(out.data() + 0x0C, 0x14u); // textureHeader offset
    writeBE32(out.data() + 0x10, 0u);    // no CLUT

    // TPLHeader (0x14..0x37)
    u8* h = out.data() + 0x14;
    writeBE16(h + 0x00, static_cast<u16>(kSize)); // height
    writeBE16(h + 0x02, static_cast<u16>(kSize)); // width
    writeBE32(h + 0x04, 6u);                      // GX_TF_RGBA8
    writeBE32(h + 0x08, kHeaderBytes);            // data offset
    writeBE32(h + 0x0C, 0u);                      // GX_CLAMP wrapS
    writeBE32(h + 0x10, 0u);                      // GX_CLAMP wrapT
    writeBE32(h + 0x14, 1u);                      // GX_LINEAR minFilter
    writeBE32(h + 0x18, 1u);                      // GX_LINEAR magFilter
    writeBE32(h + 0x1C, 0u);                      // LODBias = 0.0f

    // Bilinear sample of vertWallDist at world (wx, wz).
    auto sampleWallDist = [&](f32 wx, f32 wz) -> f32 {
        f32 gx = (wx - CaveData::kOriginX) / CaveData::kCellSize;
        f32 gz = (wz - CaveData::kOriginZ) / CaveData::kCellSize;
        int ix = std::clamp(static_cast<int>(std::floor(gx)), 0, CaveData::kGridW - 1);
        int iz = std::clamp(static_cast<int>(std::floor(gz)), 0, CaveData::kGridD - 1);
        f32 fx = clampf(gx - static_cast<f32>(ix), 0.0f, 1.0f);
        f32 fz = clampf(gz - static_cast<f32>(iz), 0.0f, 1.0f);
        f32 d00 = cave.wallDistAtVert(ix, iz);
        f32 d10 = cave.wallDistAtVert(ix + 1, iz);
        f32 d01 = cave.wallDistAtVert(ix, iz + 1);
        f32 d11 = cave.wallDistAtVert(ix + 1, iz + 1);
        f32 d0 = d00 + (d10 - d00) * fx;
        f32 d1 = d01 + (d11 - d01) * fx;
        return d0 + (d1 - d0) * fz;
    };

    // Rasterize into GX_TF_RGBA8 4x4 tiles with anti-aliased border matching vanilla Tephra Cave.
    u8* pix = out.data() + kHeaderBytes;
    constexpr u32 kTilesPerRow = kSize / 4;
    constexpr f32 kHalf = static_cast<f32>(kSize) * 0.5f;
    constexpr f32 kMetersPerPx = CaveData::kMiniMapWorldSpan / static_cast<f32>(kSize);
    for (u32 ty = 0; ty < kTilesPerRow; ty++) {
        f32 wz0 = (static_cast<f32>(ty * 4) - kHalf) * kMetersPerPx;
        f32 wz1 = (static_cast<f32>(ty * 4 + 3) - kHalf) * kMetersPerPx;
        for (u32 tx = 0; tx < kTilesPerRow; tx++) {
            f32 wx0 = (static_cast<f32>(tx * 4) - kHalf) * kMetersPerPx;
            f32 wx1 = (static_cast<f32>(tx * 4 + 3) - kHalf) * kMetersPerPx;
            // Fast tile reject: skip completely empty 4x4 tiles outside the cave.
            if (sampleWallDist(wx0, wz0) < 0.35f && sampleWallDist(wx1, wz0) < 0.35f &&
                sampleWallDist(wx0, wz1) < 0.35f && sampleWallDist(wx1, wz1) < 0.35f) {
                continue;
            }
            u8* tile = pix + (ty * kTilesPerRow + tx) * 64;
            for (u32 py = 0; py < 4; py++) {
                u32 y = ty * 4 + py;
                f32 wz = (static_cast<f32>(y) - kHalf) * kMetersPerPx;
                for (u32 px = 0; px < 4; px++) {
                    u32 x = tx * 4 + px;
                    f32 wx = (static_cast<f32>(x) - kHalf) * kMetersPerPx;

                    f32 r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
                    f32 wd = sampleWallDist(wx, wz);
                    if (wd > 0.44f) {
                        // Smooth anti-aliased outer edge [0.44..0.52] and crisp cream outline [0.50..0.64].
                        f32 outerAlpha = clampf((wd - 0.44f) / 0.08f, 0.0f, 1.0f);
                        f32 borderMix = 1.0f - clampf((wd - 0.56f) / 0.12f, 0.0f, 1.0f);
                        f32 lift = clampf((wd - 0.68f) * 0.06f, 0.0f, 0.18f);
                        f32 inR = 32.0f + lift * 45.0f;
                        f32 inG = 35.0f + lift * 45.0f;
                        f32 inB = 28.0f + lift * 36.0f;
                        f32 inA = 165.0f;

                        r = inR + (216.0f - inR) * borderMix;
                        g = inG + (206.0f - inG) * borderMix;
                        b = inB + (168.0f - inB) * borderMix;
                        a = (inA + (232.0f - inA) * borderMix) * outerAlpha;
                    }

                    // Highlight Exit Warp Portal with a glowing cyan-gold ring on the minimap.
                    f32 edx = wx - cave.exitX;
                    f32 edz = wz - cave.exitZ;
                    f32 edist = std::sqrt(edx * edx + edz * edz);
                    if (edist >= 1.6f && edist <= 3.4f) {
                        r = 95.0f; g = 235.0f; b = 255.0f; a = 255.0f;
                    } else if (edist < 1.6f) {
                        r = 255.0f; g = 230.0f; b = 130.0f; a = 240.0f;
                    }

                    u32 idx = py * 4 + px;
                    tile[idx * 2 + 0] = static_cast<u8>(clampf(a, 0.0f, 255.0f));
                    tile[idx * 2 + 1] = static_cast<u8>(clampf(r, 0.0f, 255.0f));
                    tile[32 + idx * 2 + 0] = static_cast<u8>(clampf(g, 0.0f, 255.0f));
                    tile[32 + idx * 2 + 1] = static_cast<u8>(clampf(b, 0.0f, 255.0f));
                }
            }
        }
    }

    return out;
}

// Carves a multi-lobe organic cavern (main disk + 2 offset lobes for larger rooms).
static void carveOrganicRoom(std::vector<u8>& open, int cx, int cz, int rad, Rng& rng) {
    carveDisk(open, cx, cz, static_cast<f32>(rad));
    if (rad >= 5) {
        for (int lobe = 0; lobe < 2; lobe++) {
            f32 ang = rng.nextFloat() * 2.0f * kPi;
            f32 off = static_cast<f32>(rad) * (0.45f + rng.nextFloat() * 0.25f);
            int lx = cx + static_cast<int>(std::lround(std::cos(ang) * off));
            int lz = cz + static_cast<int>(std::lround(std::sin(ang) * off));
            f32 lrad = std::max(3.0f, static_cast<f32>(rad) * (0.58f + rng.nextFloat() * 0.20f));
            carveDisk(open, lx, lz, lrad);
        }
    }
}

static std::string makeRoomLandmarkName(RoomKind kind, u32 seed, int roomIdx, Rng& rng) {
    static const char* kAdj[] = {
        "Sunken", "Gloomfang", "Whispering", "Amber", "Hollow", "Shadowed",
        "Silent", "Blighted", "Deep", "Ashen", "Crystalline", "Forgotten",
        "Mossy", "Dusk", "Echoing", "Tephra",
    };
    static const char* kGrandNouns[] = {
        "Cavern", "Hollow", "Vault", "Grotto", "Chamber", "Chasm", "Hall", "Sanctum",
    };
    static const char* kHubNouns[] = {
        "Crossing", "Junction", "Fork", "Crossroads", "Passage", "Way",
    };
    static const char* kExitNouns[] = {
        "Abyss", "Depths", "Descent", "Threshold", "Gate", "Rift",
    };
    if (kind == RoomKind::Entry) {
        return "Tephra Descent";
    }
    const char* adj = kAdj[(seed + static_cast<u32>(roomIdx) * 5u + rng.nextU32()) % std::size(kAdj)];
    const char* noun = nullptr;
    if (kind == RoomKind::Exit) {
        noun = kExitNouns[(seed + static_cast<u32>(roomIdx) * 3u) % std::size(kExitNouns)];
    } else if (kind == RoomKind::Crossroads) {
        noun = kHubNouns[(seed + static_cast<u32>(roomIdx) * 7u) % std::size(kHubNouns)];
    } else {
        noun = kGrandNouns[(seed + static_cast<u32>(roomIdx) * 11u) % std::size(kGrandNouns)];
    }
    return std::string(adj) + " " + noun;
}

} // namespace

f32 CaveData::sampleFloorY(f32 worldX, f32 worldZ) const {
    f32 gx = (worldX - kOriginX) / kCellSize;
    f32 gz = (worldZ - kOriginZ) / kCellSize;
    int ix = std::clamp(static_cast<int>(std::floor(gx)), 0, kGridW - 1);
    int iz = std::clamp(static_cast<int>(std::floor(gz)), 0, kGridD - 1);
    f32 fx = clampf(gx - static_cast<f32>(ix), 0.0f, 1.0f);
    f32 fz = clampf(gz - static_cast<f32>(iz), 0.0f, 1.0f);

    f32 y00 = floorAtVert(ix, iz);
    f32 y10 = floorAtVert(ix + 1, iz);
    f32 y01 = floorAtVert(ix, iz + 1);
    f32 y11 = floorAtVert(ix + 1, iz + 1);
    f32 y0 = y00 + (y10 - y00) * fx;
    f32 y1 = y01 + (y11 - y01) * fx;
    return y0 + (y1 - y0) * fz;
}

f32 CaveData::sampleCeilY(f32 worldX, f32 worldZ) const {
    f32 gx = (worldX - kOriginX) / kCellSize;
    f32 gz = (worldZ - kOriginZ) / kCellSize;
    int ix = std::clamp(static_cast<int>(std::floor(gx)), 0, kGridW - 1);
    int iz = std::clamp(static_cast<int>(std::floor(gz)), 0, kGridD - 1);
    f32 fx = clampf(gx - static_cast<f32>(ix), 0.0f, 1.0f);
    f32 fz = clampf(gz - static_cast<f32>(iz), 0.0f, 1.0f);

    f32 y00 = ceilAtVert(ix, iz);
    f32 y10 = ceilAtVert(ix + 1, iz);
    f32 y01 = ceilAtVert(ix, iz + 1);
    f32 y11 = ceilAtVert(ix + 1, iz + 1);
    f32 y0 = y00 + (y10 - y00) * fx;
    f32 y1 = y01 + (y11 - y01) * fx;
    return y0 + (y1 - y0) * fz;
}

CaveData generateCave(u32 seed, bool layoutOnly) {
    CaveData cave;
    cave.seed = seed;
    constexpr int W = CaveData::kGridW;
    constexpr int D = CaveData::kGridD;

    Rng rng(seed);
    cave.open.assign(W * D, 0);

    // 1. Place Room 0 (Entry Chamber) at the center (world 0, 0) so spawn is always safe and open.
    CaveRoom startRoom{};
    startRoom.cx = W / 2;
    startRoom.cz = D / 2;
    startRoom.radius = 5;
    startRoom.graphDepth = 0;
    startRoom.degree = 0;
    startRoom.kind = RoomKind::Entry;
    startRoom.baseElev = 0.0f;
    cave.rooms.push_back(startRoom);
    carveOrganicRoom(cave.open, startRoom.cx, startRoom.cz, startRoom.radius, rng);

    // 2. Place 12 additional varied rooms (grand caverns, crossroads, and alcoves) across 192x192m.
    const int targetRooms = 13;
    for (int attempt = 0; attempt < 450 && static_cast<int>(cave.rooms.size()) < targetRooms; attempt++) {
        // Mix wide grand caverns (radius 6..7) with medium chambers (4..5) and side alcoves (3..4).
        int rad = (attempt % 3 == 0) ? rng.nextInt(6, 7) : rng.nextInt(3, 5);
        int cx = rng.nextInt(rad + 5, W - rad - 6);
        int cz = rng.nextInt(rad + 5, D - rad - 6);
        bool tooClose = false;
        for (const CaveRoom& r : cave.rooms) {
            int dx = cx - r.cx;
            int dz = cz - r.cz;
            int minDist = rad + r.radius + 6;
            if (dx * dx + dz * dz < minDist * minDist) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;
        CaveRoom room{};
        room.cx = cx;
        room.cz = cz;
        room.radius = rad;
        room.graphDepth = 0;
        room.degree = 0;
        room.kind = RoomKind::GrandCavern;
        room.baseElev = 0.0f;
        cave.rooms.push_back(room);
        carveOrganicRoom(cave.open, cx, cz, rad, rng);
    }

    // 3. Connect all rooms via Prim's MST + 3 loop tunnels, tracking room adjacency & graph depth.
    const int nRooms = static_cast<int>(cave.rooms.size());
    std::vector<std::vector<int>> adj(nRooms);
    std::vector<u8> inTree(nRooms, 0);
    inTree[0] = 1;
    for (int step = 1; step < nRooms; step++) {
        int bestA = 0, bestB = 0;
        int bestDist2 = std::numeric_limits<int>::max();
        for (int a = 0; a < nRooms; a++) {
            if (!inTree[a]) continue;
            for (int b = 0; b < nRooms; b++) {
                if (inTree[b]) continue;
                int dx = cave.rooms[a].cx - cave.rooms[b].cx;
                int dz = cave.rooms[a].cz - cave.rooms[b].cz;
                int d2 = dx * dx + dz * dz;
                if (d2 < bestDist2) {
                    bestDist2 = d2;
                    bestA = a;
                    bestB = b;
                }
            }
        }
        inTree[bestB] = 1;
        adj[bestA].push_back(bestB);
        adj[bestB].push_back(bestA);
        cave.rooms[bestA].degree++;
        cave.rooms[bestB].degree++;
        carveTunnel(cave.open, cave.rooms[bestA].cx, cave.rooms[bestA].cz, cave.rooms[bestB].cx,
                    cave.rooms[bestB].cz, rng, seed + step * 31u);
    }

    // Add 3 extra loop tunnels between nearby non-adjacent rooms for exploration loops.
    for (int loop = 0; loop < 3 && nRooms >= 4; loop++) {
        int a = rng.nextInt(0, nRooms - 1);
        int bestB = -1;
        int bestDist2 = std::numeric_limits<int>::max();
        for (int b = 0; b < nRooms; b++) {
            if (b == a) continue;
            bool already = std::find(adj[a].begin(), adj[a].end(), b) != adj[a].end();
            if (already) continue;
            int dx = cave.rooms[a].cx - cave.rooms[b].cx;
            int dz = cave.rooms[a].cz - cave.rooms[b].cz;
            int d2 = dx * dx + dz * dz;
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestB = b;
            }
        }
        if (bestB >= 0) {
            adj[a].push_back(bestB);
            adj[bestB].push_back(a);
            cave.rooms[a].degree++;
            cave.rooms[bestB].degree++;
            carveTunnel(cave.open, cave.rooms[a].cx, cave.rooms[a].cz, cave.rooms[bestB].cx,
                        cave.rooms[bestB].cz, rng, seed + 500u + loop * 73u);
        }
    }

    // BFS from Room 0 to compute graph depth, assign room archetypes, and set descending elevations.
    {
        std::vector<int> dist(nRooms, -1);
        std::queue<int> q;
        dist[0] = 0;
        q.push(0);
        while (!q.empty()) {
            int u = q.front();
            q.pop();
            for (int v : adj[u]) {
                if (dist[v] < 0) {
                    dist[v] = dist[u] + 1;
                    q.push(v);
                }
            }
        }
        cave.exitRoomIndex = 0;
        int bestDepth = -1;
        int bestEuclid2 = -1;
        for (int i = 0; i < nRooms; i++) {
            cave.rooms[i].graphDepth = std::max(0, dist[i]);
            if (i == 0) {
                cave.rooms[i].baseElev = 0.0f;
            } else {
                // Descend ~2.4m per graph hop so the cave network spans ~10-15m of verticality.
                f32 jitter = (rng.nextFloat() * 2.0f - 1.0f) * 0.75f;
                cave.rooms[i].baseElev = -2.4f * static_cast<f32>(cave.rooms[i].graphDepth) + jitter;
                int dx = cave.rooms[i].cx - startRoom.cx;
                int dz = cave.rooms[i].cz - startRoom.cz;
                int d2 = dx * dx + dz * dz;
                if (cave.rooms[i].graphDepth > bestDepth ||
                    (cave.rooms[i].graphDepth == bestDepth && d2 > bestEuclid2)) {
                    bestDepth = cave.rooms[i].graphDepth;
                    bestEuclid2 = d2;
                    cave.exitRoomIndex = i;
                }
            }
        }
        for (int i = 0; i < nRooms; i++) {
            if (i == 0) {
                cave.rooms[i].kind = RoomKind::Entry;
            } else if (i == cave.exitRoomIndex) {
                cave.rooms[i].kind = RoomKind::Exit;
            } else if (cave.rooms[i].degree >= 3) {
                cave.rooms[i].kind = RoomKind::Crossroads;
            } else if (cave.rooms[i].degree <= 1) {
                cave.rooms[i].kind = RoomKind::Alcove;
            } else {
                cave.rooms[i].kind = RoomKind::GrandCavern;
            }
        }
    }

    // Carve natural rock columns inside wide caverns (away from room centers, spawn, and exit).
    computeWallDistance(cave.open, cave.wallDist);
    for (int i = 0; i < nRooms; i++) {
        const CaveRoom& r = cave.rooms[i];
        if (r.radius < 5) continue;
        int pillarsToTry = (r.radius >= 6) ? 3 : 1;
        for (int p = 0; p < pillarsToTry; p++) {
            int ox = (rng.nextInt(0, 1) ? 1 : -1) * rng.nextInt(2, 3);
            int oz = (rng.nextInt(0, 1) ? 1 : -1) * rng.nextInt(2, 3);
            int px = r.cx + ox;
            int pz = r.cz + oz;
            if (px < 3 || px >= W - 3 || pz < 3 || pz >= D - 3) continue;
            if (cave.wallDist[pz * W + px] >= 3) {
                cave.open[pz * W + px] = 0;
            }
        }
    }

    // Guarantee single connected component reachable from the start cavern.
    pruneDisconnected(cave.open, startRoom.cx, startRoom.cz);
    computeWallDistance(cave.open, cave.wallDist);

    // Compute smooth multi-elevation floor field via harmonic (Laplace) diffusion:
    // room cores are pinned to their room.baseElev, and connecting tunnels relax into
    // smooth, continuous walkable ramps between elevation tiers.
    std::vector<f32> cellElev(W * D, 0.0f);
    std::vector<u8> cellPinned(W * D, 0);
    for (const CaveRoom& r : cave.rooms) {
        int pr = std::max(1, static_cast<int>(std::floor(r.radius * 0.65f)));
        for (int dz = -pr; dz <= pr; dz++) {
            for (int dx = -pr; dx <= pr; dx++) {
                if (dx * dx + dz * dz > pr * pr) continue;
                int x = r.cx + dx;
                int z = r.cz + dz;
                if (x >= 0 && x < W && z >= 0 && z < D && cave.isOpen(x, z)) {
                    cellElev[z * W + x] = r.baseElev;
                    cellPinned[z * W + x] = 1;
                }
            }
        }
    }
    for (int iter = 0; iter < 80; iter++) {
        for (int cz = 1; cz < D - 1; cz++) {
            for (int cx = 1; cx < W - 1; cx++) {
                int idx = cz * W + cx;
                if (!cave.open[idx] || cellPinned[idx]) continue;
                f32 sum = 0.0f;
                int cnt = 0;
                if (cave.open[idx - 1]) { sum += cellElev[idx - 1]; cnt++; }
                if (cave.open[idx + 1]) { sum += cellElev[idx + 1]; cnt++; }
                if (cave.open[idx - W]) { sum += cellElev[idx - W]; cnt++; }
                if (cave.open[idx + W]) { sum += cellElev[idx + W]; cnt++; }
                if (cnt > 0) {
                    cellElev[idx] = sum / static_cast<f32>(cnt);
                }
            }
        }
    }

    // 4. Generate organic XZ vertex positions (boundary smoothing + coherent rock noise),
    //    smooth per-vertex wallDist, and floor/ceiling heightfields on (W+1)x(D+1).
    const int VW = W + 1;
    const int VD = D + 1;
    cave.vertX.resize(VW * VD, 0.0f);
    cave.vertZ.resize(VW * VD, 0.0f);
    cave.floorY.resize(VW * VD, 0.0f);
    cave.ceilY.resize(VW * VD, 6.0f);
    cave.vertWallDist.resize(VW * VD, 0.0f);

    // Initialize regular grid positions and identify boundary vertices.
    std::vector<u8> isBoundaryVert(VW * VD, 0);
    for (int vz = 0; vz < VD; vz++) {
        for (int vx = 0; vx < VW; vx++) {
            int idx = vz * VW + vx;
            cave.vertX[idx] = CaveData::kOriginX + vx * CaveData::kCellSize;
            cave.vertZ[idx] = CaveData::kOriginZ + vz * CaveData::kCellSize;

            int openCount = 0;
            int solidCount = 0;
            for (int dz = -1; dz <= 0; dz++) {
                for (int dx = -1; dx <= 0; dx++) {
                    if (cave.isOpen(vx + dx, vz + dz)) openCount++;
                    else solidCount++;
                }
            }
            if (openCount > 0 && solidCount > 0) {
                isBoundaryVert[idx] = 1;
            }
        }
    }

    // Two iterations of boundary contour Laplacian smoothing to turn jagged 90-degree
    // stair-step corners into smooth organic cave curves.
    std::vector<f32> nextX = cave.vertX;
    std::vector<f32> nextZ = cave.vertZ;
    for (int iter = 0; iter < 2; iter++) {
        for (int vz = 1; vz < VD - 1; vz++) {
            for (int vx = 1; vx < VW - 1; vx++) {
                int idx = vz * VW + vx;
                if (!isBoundaryVert[idx]) continue;

                f32 sumX = 0.0f;
                f32 sumZ = 0.0f;
                int cnt = 0;
                // Only average along actual wall edges (edges with one open and one solid side).
                // +X edge separates cell (vx, vz-1) and (vx, vz)
                if (cave.isOpen(vx, vz - 1) != cave.isOpen(vx, vz)) {
                    sumX += cave.vertX[vz * VW + (vx + 1)];
                    sumZ += cave.vertZ[vz * VW + (vx + 1)];
                    cnt++;
                }
                // -X edge separates cell (vx-1, vz-1) and (vx-1, vz)
                if (cave.isOpen(vx - 1, vz - 1) != cave.isOpen(vx - 1, vz)) {
                    sumX += cave.vertX[vz * VW + (vx - 1)];
                    sumZ += cave.vertZ[vz * VW + (vx - 1)];
                    cnt++;
                }
                // +Z edge separates cell (vx-1, vz) and (vx, vz)
                if (cave.isOpen(vx - 1, vz) != cave.isOpen(vx, vz)) {
                    sumX += cave.vertX[(vz + 1) * VW + vx];
                    sumZ += cave.vertZ[(vz + 1) * VW + vx];
                    cnt++;
                }
                // -Z edge separates cell (vx-1, vz-1) and (vx, vz-1)
                if (cave.isOpen(vx - 1, vz - 1) != cave.isOpen(vx, vz - 1)) {
                    sumX += cave.vertX[(vz - 1) * VW + vx];
                    sumZ += cave.vertZ[(vz - 1) * VW + vx];
                    cnt++;
                }

                if (cnt >= 2) {
                    f32 avgX = sumX / static_cast<f32>(cnt);
                    f32 avgZ = sumZ / static_cast<f32>(cnt);
                    nextX[idx] = cave.vertX[idx] + 0.42f * (avgX - cave.vertX[idx]);
                    nextZ[idx] = cave.vertZ[idx] + 0.42f * (avgZ - cave.vertZ[idx]);
                }
            }
        }
        cave.vertX.swap(nextX);
        cave.vertZ.swap(nextZ);
    }

    // Add coherent organic XZ rock noise and clamp displacement so quads never invert.
    constexpr f32 kMaxDisp = CaveData::kCellSize * 0.42f;
    for (int vz = 1; vz < VD - 1; vz++) {
        for (int vx = 1; vx < VW - 1; vx++) {
            int idx = vz * VW + vx;
            f32 baseX = CaveData::kOriginX + vx * CaveData::kCellSize;
            f32 baseZ = CaveData::kOriginZ + vz * CaveData::kCellSize;
            f32 amp = isBoundaryVert[idx] ? 0.56f : 0.28f;
            f32 jx = amp * fbm2D(baseX * 0.19f, baseZ * 0.19f, seed + 303u);
            f32 jz = amp * fbm2D(baseX * 0.19f, baseZ * 0.19f, seed + 404u);
            cave.vertX[idx] = clampf(cave.vertX[idx] + jx, baseX - kMaxDisp, baseX + kMaxDisp);
            cave.vertZ[idx] = clampf(cave.vertZ[idx] + jz, baseZ - kMaxDisp, baseZ + kMaxDisp);
        }
    }

    // Compute raw per-vertex wall distance, then smooth with a 3x3 box filter for band-free AO.
    std::vector<f32> rawVertWd(VW * VD, 0.0f);
    for (int vz = 0; vz < VD; vz++) {
        for (int vx = 0; vx < VW; vx++) {
            f32 dSum = 0.0f;
            int dCnt = 0;
            for (int dz = -1; dz <= 0; dz++) {
                for (int dx = -1; dx <= 0; dx++) {
                    int cx = vx + dx;
                    int cz = vz + dz;
                    if (cx >= 0 && cx < W && cz >= 0 && cz < D) {
                        dSum += static_cast<f32>(cave.wallDist[cz * W + cx]);
                        dCnt++;
                    }
                }
            }
            rawVertWd[vz * VW + vx] = dCnt > 0 ? (dSum / static_cast<f32>(dCnt)) : 0.0f;
        }
    }
    for (int vz = 0; vz < VD; vz++) {
        for (int vx = 0; vx < VW; vx++) {
            f32 sum = 0.0f;
            f32 wSum = 0.0f;
            for (int dz = -1; dz <= 1; dz++) {
                int nz = std::clamp(vz + dz, 0, VD - 1);
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = std::clamp(vx + dx, 0, VW - 1);
                    f32 w = (dx == 0 && dz == 0) ? 4.0f : ((dx == 0 || dz == 0) ? 2.0f : 1.0f);
                    sum += rawVertWd[nz * VW + nx] * w;
                    wSum += w;
                }
            }
            cave.vertWallDist[vz * VW + vx] = sum / wSum;
        }
    }

    // Compute per-vertex inward horizontal normal for boundary vertices (so 4-tier arched
    // walls and narrowed vaulted ceilings stay 100% watertight across shared corners).
    std::vector<f32> inwX(VW * VD, 0.0f);
    std::vector<f32> inwZ(VW * VD, 0.0f);
    for (int vz = 1; vz < VD - 1; vz++) {
        for (int vx = 1; vx < VW - 1; vx++) {
            int idx = vz * VW + vx;
            if (!isBoundaryVert[idx]) continue;
            f32 nx = 0.0f, nz = 0.0f;
            for (int dz = -1; dz <= 0; dz++) {
                for (int dx = -1; dx <= 0; dx++) {
                    f32 ox = (dx == 0) ? 1.0f : -1.0f;
                    f32 oz = (dz == 0) ? 1.0f : -1.0f;
                    if (cave.isOpen(vx + dx, vz + dz)) {
                        nx += ox;
                        nz += oz;
                    } else {
                        nx -= ox;
                        nz -= oz;
                    }
                }
            }
            f32 len = std::sqrt(nx * nx + nz * nz);
            if (len > 1e-4f) {
                inwX[idx] = nx / len;
                inwZ[idx] = nz / len;
            }
        }
    }

    // Floor and vaulted craggy ceiling heightfields.
    // Floor smoothly curves upward at the wall cove so there are no sharp 90-degree seams.
    std::vector<f32> ceilVertX = cave.vertX;
    std::vector<f32> ceilVertZ = cave.vertZ;
    std::vector<f32> floorBlend(VW * VD, 0.0f);

    for (int vz = 0; vz < VD; vz++) {
        for (int vx = 0; vx < VW; vx++) {
            int idx = vz * VW + vx;
            f32 wx = cave.vertX[idx];
            f32 wz = cave.vertZ[idx];
            f32 avgWallDist = cave.vertWallDist[idx];

            // Sample diffused multi-elevation room/ramp field from adjacent open cells.
            f32 elevSum = 0.0f;
            int elevCnt = 0;
            for (int dz = -1; dz <= 0; dz++) {
                for (int dx = -1; dx <= 0; dx++) {
                    int cx = vx + dx;
                    int cz = vz + dz;
                    if (cx >= 0 && cx < W && cz >= 0 && cz < D && cave.open[cz * W + cx]) {
                        elevSum += cellElev[cz * W + cx];
                        elevCnt++;
                    }
                }
            }
            f32 roomElev = (elevCnt > 0) ? (elevSum / static_cast<f32>(elevCnt)) : 0.0f;
            f32 microFloor = 0.48f * fbm2D(wx * 0.065f, wz * 0.065f, seed + 101u);
            f32 floorBase = roomElev + microFloor;

            // Gentle concave floor-to-wall cove + natural bedrock patches across the open floor
            // to break up gravel texture repetition.
            f32 cove = clampf(1.0f - avgWallDist / 1.85f, 0.0f, 1.0f);
            f32 cove2 = cove * cove;
            f32 fy = floorBase + 0.38f * cove2;
            f32 rockPatch = clampf((fbm2D(wx * 0.085f, wz * 0.085f, seed + 811u) + 0.15f) * 0.65f, 0.0f, 0.46f);
            floorBlend[idx] = std::max(0.32f * cove2, rockPatch);

            // Intimate arched tunnels (~4.2-5.4m) opening into tall vaulted caverns (~8.2-10.8m).
            f32 openFactor = clampf((avgWallDist - 0.5f) / 3.4f, 0.0f, 1.0f);
            f32 dome = 4.1f + 6.3f * std::sqrt(openFactor);
            // Bold craggy ceiling rock ribs & strata noise.
            f32 rockRough = 1.25f * fbm2D(wx * 0.16f, wz * 0.16f, seed + 202u) +
                            0.50f * fbm2D(wx * 0.36f, wz * 0.36f, seed + 255u);
            f32 cy = floorBase + std::max(3.7f, dome + rockRough);

            cave.floorY[idx] = fy;
            cave.ceilY[idx] = cy;

            // Narrow ceiling boundary vertices inward so tunnels form a real organic arch.
            if (isBoundaryVert[idx]) {
                constexpr f32 kArchTop = 1.05f;
                ceilVertX[idx] = cave.vertX[idx] + inwX[idx] * kArchTop;
                ceilVertZ[idx] = cave.vertZ[idx] + inwZ[idx] * kArchTop;
            }
        }
    }

    // Precompute smooth vertex normals for floor (+Y) and craggy ceiling (-Y).
    std::vector<Vec3> floorNormals(VW * VD, {0.0f, 1.0f, 0.0f});
    std::vector<Vec3> ceilNormals(VW * VD, {0.0f, -1.0f, 0.0f});
    for (int vz = 1; vz < VD - 1; vz++) {
        for (int vx = 1; vx < VW - 1; vx++) {
            int idx = vz * VW + vx;
            f32 dfdx = (cave.floorAtVert(vx + 1, vz) - cave.floorAtVert(vx - 1, vz)) / (2.0f * CaveData::kCellSize);
            f32 dfdz = (cave.floorAtVert(vx, vz + 1) - cave.floorAtVert(vx, vz - 1)) / (2.0f * CaveData::kCellSize);
            floorNormals[idx] = normalize3({-dfdx, 1.0f, -dfdz});

            f32 dcdx = (cave.ceilAtVert(vx + 1, vz) - cave.ceilAtVert(vx - 1, vz)) / (2.0f * CaveData::kCellSize);
            f32 dcdz = (cave.ceilAtVert(vx, vz + 1) - cave.ceilAtVert(vx, vz - 1)) / (2.0f * CaveData::kCellSize);
            ceilNormals[idx] = normalize3({dcdx, -1.0f, dcdz});
        }
    }

    // 5. Place authentic Tephra Cave lighting:
    //    - Soft cool blue-grey cavern bounce high in open caverns.
    //    - Localized warm amber work lanterns on iron tripods near cavern thresholds.
    for (size_t i = 0; i < cave.rooms.size(); i++) {
        CaveRoom& r = cave.rooms[i];
        r.worldX = CaveData::kOriginX + (r.cx + 0.5f) * CaveData::kCellSize;
        r.worldZ = CaveData::kOriginZ + (r.cz + 0.5f) * CaveData::kCellSize;
        r.worldY = cave.sampleFloorY(r.worldX, r.worldZ);

        // Cool blue-grey cavern fill (matches Tephra Cave's open chamber atmosphere).
        CaveLight cavernBounce{};
        cavernBounce.x = r.worldX;
        cavernBounce.y = r.worldY + 4.8f;
        cavernBounce.z = r.worldZ;
        if (static_cast<int>(i) == cave.exitRoomIndex && i != 0) {
            cavernBounce.r = 0.32f;
            cavernBounce.g = 0.62f;
            cavernBounce.b = 0.78f;
            cavernBounce.radius = 22.0f;
        } else {
            cavernBounce.r = 0.30f;
            cavernBounce.g = 0.42f;
            cavernBounce.b = 0.58f;
            cavernBounce.radius = 20.0f;
        }
        cave.lights.push_back(cavernBounce);

        // Place 1 grounded tripod work lantern near the edge of each cavern (just like Tephra Path).
        for (int attempt = 0; attempt < 6; attempt++) {
            f32 ang = static_cast<f32>(i) * 1.9f + attempt * 1.05f + rng.nextFloat() * 0.4f;
            f32 dist = std::max(3.2f, (r.radius - 1.4f) * CaveData::kCellSize);
            f32 lx = r.worldX + std::cos(ang) * dist;
            f32 lz = r.worldZ + std::sin(ang) * dist;
            int gx = static_cast<int>(std::floor((lx - CaveData::kOriginX) / CaveData::kCellSize));
            int gz = static_cast<int>(std::floor((lz - CaveData::kOriginZ) / CaveData::kCellSize));
            if (cave.isOpen(gx, gz) && cave.wallDist[gz * W + gx] >= 1) {
                f32 ly = cave.sampleFloorY(lx, lz);
                CaveLight lantern{};
                lantern.x = lx;
                lantern.y = ly + 2.15f;
                lantern.z = lz;
                lantern.r = 0.95f;
                lantern.g = 0.70f;
                lantern.b = 0.28f;
                lantern.radius = 11.0f;
                cave.lights.push_back(lantern);
                addWorkLantern(cave, lx, ly, lz);
                break;
            }
        }
    }

    // Populate deterministic landmarks for major rooms (Entry, Grand Caverns, Crossroads, Exit).
    for (size_t i = 0; i < cave.rooms.size() && cave.landmarks.size() < 12; i++) {
        const CaveRoom& r = cave.rooms[i];
        if (r.kind == RoomKind::Alcove && r.radius < 4) continue;
        CaveLandmark lm{};
        lm.roomIndex = static_cast<int>(i);
        lm.x = r.worldX;
        lm.y = r.worldY;
        lm.z = r.worldZ;
        lm.triggerRadius = std::max(6.0f, static_cast<f32>(r.radius) * CaveData::kCellSize * 0.85f);
        lm.category = (r.kind == RoomKind::Crossroads) ? 2 : 0; // 0 = Landmark, 2 = Area
        lm.discovered = (i == 0);
        lm.name = makeRoomLandmarkName(r.kind, seed, static_cast<int>(i), rng);
        cave.landmarks.push_back(std::move(lm));
    }

    // Record safe spawn point in Room 0 at (0, floorY, 0) and exit portal in exitRoomIndex.
    cave.spawnX = 0.0f;
    cave.spawnZ = 0.0f;
    cave.spawnY = cave.sampleFloorY(0.0f, 0.0f);

    const CaveRoom& exitRoom = cave.rooms[cave.exitRoomIndex];
    cave.exitX = exitRoom.worldX;
    cave.exitZ = exitRoom.worldZ;
    cave.exitY = exitRoom.worldY;

    if (layoutOnly) {
        return cave;
    }

    // 6. Emit watertight floor triangles [0 .. floorIndexCount), then 4-tier arched craggy
    //    cave walls, vaulted ceilings, and hanging rock stalactites.
    // zimenn_N (512x256) and ore_wall09 (1024x512) are 2:1 aspect ratio, so U scale is half V
    // scale to keep texels 1:1 square with no horizontal stretching.
    const f32 floorUvU = 0.16f;
    const f32 floorUvV = 0.32f;
    const f32 wallUvU = 0.085f;
    const f32 wallUvV = 0.17f;

    // Pass A: Deduplicated shared-vertex floor quads with domain-warped gravel UVs
    // and rotated bedrock UVs to eliminate visible texture tiling.
    constexpr u32 kInvalidIdx = 0xFFFFFFFFu;
    std::vector<u32> floorVertIdx(VW * VD, kInvalidIdx);
    auto getFloorVert = [&](int v) -> u32 {
        if (floorVertIdx[v] != kInvalidIdx) return floorVertIdx[v];
        Vec3 p = {cave.vertX[v], cave.floorY[v], cave.vertZ[v]};
        // Low-frequency organic UV warp breaks straight repeating gravel rows.
        f32 warpU = 0.42f * fbm2D(p.x * 0.075f, p.z * 0.075f, seed + 911u);
        f32 warpV = 0.42f * fbm2D(p.x * 0.075f, p.z * 0.075f, seed + 977u);
        f32 u = p.x * floorUvU + warpU;
        f32 vt = p.z * floorUvV + warpV;
        // Rotated 45-degree bedrock UVs ensure TEXMAP1 never aligns with TEXMAP0's grid.
        f32 rx = p.x * 0.7071f - p.z * 0.7071f;
        f32 rz = p.x * 0.7071f + p.z * 0.7071f;
        floorVertIdx[v] = pushCaveVertex(cave, p, floorNormals[v], u, vt,
                                         rx * wallUvU, rz * wallUvV,
                                         cave.vertWallDist[v], floorBlend[v], false);
        return floorVertIdx[v];
    };

    for (int cz = 0; cz < D; cz++) {
        for (int cx = 0; cx < W; cx++) {
            if (!cave.isOpen(cx, cz)) continue;

            int v00 = cz * VW + cx;
            int v10 = cz * VW + (cx + 1);
            int v11 = (cz + 1) * VW + (cx + 1);
            int v01 = (cz + 1) * VW + cx;

            addIndexedQuad(cave, getFloorVert(v00), getFloorVert(v01), getFloorVert(v11), getFloorVert(v10));
        }
    }
    cave.floorIndexCount = static_cast<u32>(cave.indices.size());

    // Pass B: Deduplicated vaulted ceiling + 5-tier continuous oval-arched rock walls.
    // The lower wall curves OUTWARD into the solid rock (negative inward offset) to form a
    // wide concave fillet (~28 deg -> 58 deg -> 85 deg) instead of a sharp 90 deg floor-wall crease,
    // then sweeps smoothly inward to meet the vaulted ceiling arch.
    static constexpr int kWallRings = 6;
    static constexpr f32 kT[kWallRings] = {0.0f, 0.11f, 0.28f, 0.52f, 0.78f, 1.0f};
    static constexpr f32 kProfile[kWallRings] = {0.0f, -0.62f, -0.96f, -0.82f, -0.18f, 1.05f};
    static constexpr f32 kWd[kWallRings] = {0.50f, 0.58f, 0.72f, 0.78f, 0.64f, 0.48f};
    static constexpr f32 kBlend[kWallRings] = {0.32f, 0.72f, 0.96f, 1.0f, 1.0f, 1.0f};

    auto wallRingPoint = [&](int v, int ringIdx) -> Vec3 {
        f32 fx = cave.vertX[v];
        f32 fz = cave.vertZ[v];
        f32 fy = cave.floorY[v];
        f32 cy = cave.ceilY[v];
        f32 t = kT[ringIdx];
        f32 y = fy + t * (cy - fy);

        if (ringIdx == 0) {
            return {fx, fy, fz};
        }
        if (ringIdx == kWallRings - 1) {
            return {ceilVertX[v], cy, ceilVertZ[v]};
        }

        // Bold 3D craggy rock strata displacement (zero at floor/ceiling seam for watertightness).
        f32 env = std::sin(t * kPi);
        f32 rockNoise = 0.55f * fbm2D(fx * 0.24f + y * 0.22f, fz * 0.24f - y * 0.17f, seed + 601u) +
                        0.24f * fbm2D(fx * 0.58f, fz * 0.58f + y * 0.45f, seed + 709u);
        f32 disp = clampf(kProfile[ringIdx] + env * rockNoise, -1.35f, 1.25f);

        return {
            fx + inwX[v] * disp,
            y,
            fz + inwZ[v] * disp,
        };
    };

    // Collect all directed boundary wall edges (va -> vb) and walk closed contour loops
    // to assign true Euclidean arc-length U coordinates (zero texture stretching at any angle!).
    struct WallEdge {
        int va;
        int vb;
        f32 arcA;
        f32 arcB;
        bool isLoopClose;
    };
    std::vector<WallEdge> wallEdges;
    wallEdges.reserve(W * D / 2);
    std::vector<int> firstOut(VW * VD, -1);
    std::vector<int> nextOut;

    auto addWallEdge = [&](int va, int vb) {
        int id = static_cast<int>(wallEdges.size());
        wallEdges.push_back({va, vb, 0.0f, 0.0f, false});
        nextOut.push_back(firstOut[va]);
        firstOut[va] = id;
    };

    for (int cz = 0; cz < D; cz++) {
        for (int cx = 0; cx < W; cx++) {
            if (!cave.isOpen(cx, cz)) continue;
            int v00 = cz * VW + cx;
            int v10 = cz * VW + (cx + 1);
            int v11 = (cz + 1) * VW + (cx + 1);
            int v01 = (cz + 1) * VW + cx;
            if (!cave.isOpen(cx - 1, cz)) addWallEdge(v00, v01);
            if (!cave.isOpen(cx + 1, cz)) addWallEdge(v11, v10);
            if (!cave.isOpen(cx, cz - 1)) addWallEdge(v10, v00);
            if (!cave.isOpen(cx, cz + 1)) addWallEdge(v01, v11);
        }
    }

    // Walk each connected contour chain, accumulating true Euclidean horizontal arc length.
    std::vector<u8> edgeVisited(wallEdges.size(), 0);
    std::vector<f32> vertArcU(VW * VD, -1.0f);
    for (size_t e = 0; e < wallEdges.size(); e++) {
        if (edgeVisited[e]) continue;
        int cur = static_cast<int>(e);
        f32 accum = 0.0f;
        while (cur >= 0 && !edgeVisited[cur]) {
            edgeVisited[cur] = 1;
            WallEdge& we = wallEdges[cur];
            f32 dx = cave.vertX[we.vb] - cave.vertX[we.va];
            f32 dz = cave.vertZ[we.vb] - cave.vertZ[we.va];
            f32 segLen = std::sqrt(dx * dx + dz * dz);
            we.arcA = accum;
            we.arcB = accum + segLen;
            if (vertArcU[we.va] < 0.0f) vertArcU[we.va] = we.arcA;
            // If vb already has an arcU (closing a loop), mark as loop-close so we emit
            // a clean UV-seam vertex instead of stretching backwards across the whole loop.
            if (vertArcU[we.vb] >= 0.0f && std::fabs(vertArcU[we.vb] - we.arcB) > 1e-3f) {
                we.isLoopClose = true;
            } else {
                vertArcU[we.vb] = we.arcB;
            }
            accum = we.arcB;

            int nxt = -1;
            for (int cand = firstOut[we.vb]; cand >= 0; cand = nextOut[cand]) {
                if (!edgeVisited[cand]) {
                    nxt = cand;
                    break;
                }
            }
            cur = nxt;
        }
    }

    // Precompute smooth per-vertex wall ring positions & normals so shared wall vertices are deduplicated.
    std::vector<u32> wallVertIdx(VW * VD * kWallRings, kInvalidIdx);
    auto makeWallVert = [&](int v, int ringIdx, f32 arcU, bool share) -> u32 {
        u32 slot = static_cast<u32>(v * kWallRings + ringIdx);
        if (share && wallVertIdx[slot] != kInvalidIdx) return wallVertIdx[slot];

        Vec3 p = wallRingPoint(v, ringIdx);
        Vec3 n;
        if (ringIdx == 0) {
            Vec3 pUp = wallRingPoint(v, 1);
            f32 dy = pUp.y - p.y;
            f32 dInw = (pUp.x - p.x) * inwX[v] + (pUp.z - p.z) * inwZ[v];
            Vec3 filletN = normalize3({inwX[v] * dy, -dInw, inwZ[v] * dy});
            n = normalize3(floorNormals[v] + filletN);
        } else if (ringIdx == kWallRings - 1) {
            Vec3 pDn = wallRingPoint(v, kWallRings - 2);
            f32 dy = p.y - pDn.y;
            f32 dInw = (p.x - pDn.x) * inwX[v] + (p.z - pDn.z) * inwZ[v];
            Vec3 archN = normalize3({inwX[v] * dy, -dInw, inwZ[v] * dy});
            n = normalize3(ceilNormals[v] + archN);
        } else {
            Vec3 pDn = wallRingPoint(v, ringIdx - 1);
            Vec3 pUp = wallRingPoint(v, ringIdx + 1);
            f32 dy = pUp.y - pDn.y;
            f32 dInw = (pUp.x - pDn.x) * inwX[v] + (pUp.z - pDn.z) * inwZ[v];
            n = normalize3({inwX[v] * dy, -dInw, inwZ[v] * dy});
        }

        // True Euclidean arc-length U gives exact 1:1 unstretched rock textures at every angle!
        f32 u = arcU * floorUvU;
        f32 vt = p.y * floorUvV;
        f32 wU = arcU * wallUvU;
        f32 wV = p.y * wallUvV;
        f32 blend = (ringIdx == 0) ? floorBlend[v] : kBlend[ringIdx];

        u32 idx = pushCaveVertex(cave, p, n, u, vt, wU, wV, kWd[ringIdx], blend, false);
        if (share) wallVertIdx[slot] = idx;
        return idx;
    };

    std::vector<u32> ceilVertIdx(VW * VD, kInvalidIdx);
    auto getCeilVert = [&](int v) -> u32 {
        if (ceilVertIdx[v] != kInvalidIdx) return ceilVertIdx[v];
        Vec3 c = {ceilVertX[v], cave.ceilY[v], ceilVertZ[v]};
        ceilVertIdx[v] = pushCaveVertex(cave, c, ceilNormals[v],
                                        c.x * floorUvU, c.z * floorUvV,
                                        c.x * wallUvU, c.z * wallUvV,
                                        cave.vertWallDist[v], 1.0f, true);
        return ceilVertIdx[v];
    };

    for (int cz = 0; cz < D; cz++) {
        for (int cx = 0; cx < W; cx++) {
            if (!cave.isOpen(cx, cz)) continue;
            int v00 = cz * VW + cx;
            int v10 = cz * VW + (cx + 1);
            int v11 = (cz + 1) * VW + (cx + 1);
            int v01 = (cz + 1) * VW + cx;
            // Ceiling quad (reverse winding -> normal points -Y, 100% craggy rock texture).
            addIndexedQuad(cave, getCeilVert(v00), getCeilVert(v10), getCeilVert(v11), getCeilVert(v01));
        }
    }

    // Emit 5-tier arched rock walls along every directed contour edge with unstretched arc-length UVs.
    for (const WallEdge& we : wallEdges) {
        bool shareA = (std::fabs(vertArcU[we.va] - we.arcA) < 1e-3f);
        bool shareB = !we.isLoopClose && (std::fabs(vertArcU[we.vb] - we.arcB) < 1e-3f);
        for (int k = 0; k < kWallRings - 1; k++) {
            addIndexedQuad(cave,
                           makeWallVert(we.va, k, we.arcA, shareA),
                           makeWallVert(we.va, k + 1, we.arcA, shareA),
                           makeWallVert(we.vb, k + 1, we.arcB, shareB),
                           makeWallVert(we.vb, k, we.arcB, shareB));
        }
    }

    // Pass C: Hanging ceiling stalactites in wide caverns (kept well above headroom).
    for (size_t i = 0; i < cave.rooms.size(); i++) {
        const CaveRoom& r = cave.rooms[i];
        int count = (r.radius >= 5) ? 4 : 2;
        for (int s = 0; s < count; s++) {
            f32 ang = rng.nextFloat() * 2.0f * kPi;
            f32 dist = (1.5f + rng.nextFloat() * (r.radius * 0.65f)) * CaveData::kCellSize;
            f32 sx = r.worldX + std::cos(ang) * dist;
            f32 sz = r.worldZ + std::sin(ang) * dist;
            int gx = static_cast<int>(std::floor((sx - CaveData::kOriginX) / CaveData::kCellSize));
            int gz = static_cast<int>(std::floor((sz - CaveData::kOriginZ) / CaveData::kCellSize));
            if (!cave.isOpen(gx, gz) || cave.wallDist[gz * W + gx] < 2) continue;
            f32 fy = cave.sampleFloorY(sx, sz);
            f32 cy = cave.sampleCeilY(sx, sz);
            f32 maxLen = (cy - fy) - 4.2f;
            if (maxLen < 1.2f) continue;
            f32 len = std::min(maxLen, 1.6f + rng.nextFloat() * 2.2f);
            f32 rad = 0.45f + rng.nextFloat() * 0.45f;
            addStalactite(cave, sx, cy, sz, rad, len);
        }
    }

    // 7. Collect deterministic prop placement spots (hugging walls & room edges for mushrooms/flora/rocks).
    std::vector<CavePropSpot> candidateSpots;
    for (int cz = 1; cz < D - 1; cz++) {
        for (int cx = 1; cx < W - 1; cx++) {
            if (!cave.isOpen(cx, cz)) continue;
            u8 wd = cave.wallDist[cz * W + cx];
            if (wd != 1 && wd != 2) continue;

            f32 wx = CaveData::kOriginX + (cx + 0.25f + rng.nextFloat() * 0.5f) * CaveData::kCellSize;
            f32 wz = CaveData::kOriginZ + (cz + 0.25f + rng.nextFloat() * 0.5f) * CaveData::kCellSize;

            // Keep clear of spawn and exit portal.
            f32 dsx = wx - cave.spawnX;
            f32 dsz = wz - cave.spawnZ;
            if (dsx * dsx + dsz * dsz < 16.0f) continue;
            f32 dex = wx - cave.exitX;
            f32 dez = wz - cave.exitZ;
            if (dex * dex + dez * dez < 16.0f) continue;

            // Thin out candidates so props are naturally clustered, not wall-to-wall.
            if (rng.nextFloat() > (wd == 1 ? 0.30f : 0.14f)) continue;

            CavePropSpot spot{};
            spot.x = wx;
            spot.z = wz;
            spot.y = cave.sampleFloorY(wx, wz);
            spot.yaw = rng.nextFloat() * 2.0f * kPi;
            spot.scale = 0.75f + rng.nextFloat() * 0.55f;
            spot.nearWall = (wd == 1);
            candidateSpots.push_back(spot);
        }
    }
    // Cap at 28 well-spaced prop spots deterministically (keeps cave rocky and uncluttered).
    if (candidateSpots.size() > 28) {
        for (size_t i = 0; i < 28; i++) {
            size_t j = i + (rng.nextU32() % static_cast<u32>(candidateSpots.size() - i));
            std::swap(candidateSpots[i], candidateSpots[j]);
        }
        candidateSpots.resize(28);
    }
    cave.propSpots = std::move(candidateSpots);

    // 8. Build combined WPOI + IDDE binary blob and 1024x1024 RGBA8 minimap TPL.
    cave.wpoiBlob = buildWpoiAndIddeBlob(cave);
    cave.miniMapTpl = buildMiniMapTpl(cave);
    return cave;
}

} // namespace procedural_cave

namespace monado {
namespace procedural_cave_bridge {

CaveMapPreview generatePreview(uint32_t seed) {
    procedural_cave::CaveData cave = procedural_cave::generateCave(seed, /*layoutOnly=*/true);
    CaveMapPreview out;
    out.seed = cave.seed;
    out.gridW = procedural_cave::CaveData::kGridW;
    out.gridD = procedural_cave::CaveData::kGridD;
    out.originX = procedural_cave::CaveData::kOriginX;
    out.originZ = procedural_cave::CaveData::kOriginZ;
    out.cellSize = procedural_cave::CaveData::kCellSize;
    out.exitX = cave.exitX;
    out.exitZ = cave.exitZ;
    out.roomCount = static_cast<uint32_t>(cave.rooms.size());
    out.vertCount = 0;
    out.triCount = 0;
    out.open = std::move(cave.open);
    out.wallDist = std::move(cave.wallDist);
    out.landmarks.reserve(cave.landmarks.size());
    for (const auto& lm : cave.landmarks) {
        out.landmarks.push_back({lm.x, lm.y, lm.z, lm.category, lm.name});
    }
    return out;
}

} // namespace procedural_cave_bridge
} // namespace monado
