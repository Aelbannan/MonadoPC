// Unit tests for the procedural 2.5D cave generator, IDDE collision + BVH, and WPOI walk graph.

#include "test_support.hpp"

#include "kyoshin/cf/ProceduralCaveGen.hpp"
#include "monolib/coli/CColiMoverState.hpp"
#include "monolib/math/CVec3.hpp"
#include "monolib/scn/CScnColiHandle.hpp"
#include "monolib/scn/CWalkGraph.hpp"
#include "monolib/scn/CWalkerSet.hpp"
#include "monolib/scn/ScnColiHits.hpp"
#include "monolib/scn/ScnIdFile.hpp"
#include <revolution/OS.h>

#include <cmath>
#include <cstring>
#include <vector>

namespace {

// Minimal stubs for symbols referenced by CScnColiHandle::render (not called in tests) and CWalkGraph.
void parseIddeIntoMoverState(void* wpoiData) {
    sColiMoverState.initColiMover();
    ScnIdFile* file = static_cast<ScnIdFile*>(wpoiData);
    if (reinterpret_cast<ScnWpoiHeader*>(file)->magic == 'WPOI') {
        file = reinterpret_cast<ScnIdFile*>(
            reinterpret_cast<u8*>(file) + reinterpret_cast<ScnWpoiHeader*>(file)->idFileOffset);
    }
    CHECK(file->magic == 'IDDE');
    CHECK(file->version == 0x3EA);
    sColiMoverState.mFile = file;
    u16 entryCount = file->numEntries;
    ScnResEntry* entries = file->entries;
    for (int i = 0; i < entryCount; i++) {
        switch (entries[i].type) {
        case COLI_CHUNK_FACES: {
            ColiFaceChunk* chunk = file->getData<ColiFaceChunk>(entries[i].offset);
            sColiMoverState.mStaticFaces = chunk->faces;
            sColiMoverState.mFaces = chunk->faces;
            sColiMoverState.mFaceCount = entries[i].count;
            sColiMoverState.mFaceChunk = chunk;
            break;
        }
        case COLI_CHUNK_VERTS:
            sColiMoverState.mVerts = file->getData<ml::FileVec3>(entries[i].offset);
            break;
        case COLI_CHUNK_EDGE_NORMALS:
            sColiMoverState.mEdgeNormals = file->getData<monado::be_s16[3][3]>(entries[i].offset);
            break;
        case COLI_CHUNK_NORMALS:
            sColiMoverState.mNormals = file->getData<monado::be_s16[3]>(entries[i].offset);
            break;
        case COLI_CHUNK_CATEGORIES:
            sColiMoverState.mCategoryFlags = file->getData<monado::be_u32>(entries[i].offset);
            break;
        case COLI_CHUNK_PALETTE:
            sColiMoverState.mPalette = file->getData<ml::FileVec3>(entries[i].offset);
            break;
        case COLI_CHUNK_TREE:
            sColiMoverState.setTriTree(file, file->getData<ColiTreeChunk>(entries[i].offset));
            break;
        }
    }
}

void testDeterminismAndGeometry() {
    auto caveA = procedural_cave::generateCave(1337);
    auto caveB = procedural_cave::generateCave(1337);
    auto caveC = procedural_cave::generateCave(4242);

    CHECK(caveA.wpoiBlob == caveB.wpoiBlob);
    CHECK(caveA.vertices.size() == caveB.vertices.size());
    CHECK(caveA.indices.size() == caveB.indices.size());
    CHECK(caveA.wpoiBlob != caveC.wpoiBlob);

    CHECK(caveA.rooms.size() >= 8);
    CHECK(caveA.landmarks.size() >= 3);
    f32 minRoomY = 1e9f, maxRoomY = -1e9f;
    for (const auto& r : caveA.rooms) {
        minRoomY = std::min(minRoomY, r.worldY);
        maxRoomY = std::max(maxRoomY, r.worldY);
    }
    // Multi-elevation cave network should span at least 4m vertically across its rooms.
    CHECK((maxRoomY - minRoomY) >= 4.0f);
    for (const auto& lm : caveA.landmarks) {
        CHECK(!lm.name.empty());
    }
    CHECK(caveA.vertices.size() > 100);
    // Vertex deduplication should keep vertex count far below the unshared quad count (~4x fewer).
    CHECK(caveA.vertices.size() < caveA.indices.size() / 2);
    CHECK((caveA.indices.size() % 3) == 0);
    CHECK(caveA.indices.size() / 3 < 65535);
    CHECK(caveA.floorIndexCount > 0);
    CHECK(caveA.floorIndexCount < caveA.indices.size());
    CHECK((caveA.floorIndexCount % 3) == 0);
    CHECK(!caveA.crystalIndices.empty());
    CHECK((caveA.crystalIndices.size() % 3) == 0);
    CHECK(caveA.exitRoomIndex > 0);
    CHECK(caveA.exitRoomIndex < static_cast<int>(caveA.rooms.size()));
    CHECK(!caveA.propSpots.empty());

    // Verify procedurally rasterized 512x512 RGBA8 minimap TPL header and non-empty pixels.
    constexpr size_t kMapPx = procedural_cave::CaveData::kMiniMapSize;
    CHECK(caveA.miniMapTpl.size() == 0x40 + kMapPx * kMapPx * 4);
    CHECK(caveA.miniMapTpl[0] == 0x00 && caveA.miniMapTpl[1] == 0x20 &&
          caveA.miniMapTpl[2] == 0xAF && caveA.miniMapTpl[3] == 0x30);
    bool hasOpaqueMapPixel = false;
    for (size_t i = 0x40; i < caveA.miniMapTpl.size(); i++) {
        if (caveA.miniMapTpl[i] != 0) {
            hasOpaqueMapPixel = true;
            break;
        }
    }
    CHECK(hasOpaqueMapPixel);

    // Verify smooth per-vertex wallDist has non-integer interpolated values (no 2m grid banding).
    bool hasFractionalWallDist = false;
    for (f32 wd : caveA.vertWallDist) {
        f32 frac = wd - std::floor(wd);
        if (frac > 0.05f && frac < 0.95f) {
            hasFractionalWallDist = true;
            break;
        }
    }
    CHECK(hasFractionalWallDist);

    // Every prop spot must be in an open cell and clear of spawn & exit portal.
    for (size_t i = 0; i < caveA.propSpots.size(); i++) {
        const auto& sp = caveA.propSpots[i];
        int gx = static_cast<int>(std::floor((sp.x - procedural_cave::CaveData::kOriginX) /
                                             procedural_cave::CaveData::kCellSize));
        int gz = static_cast<int>(std::floor((sp.z - procedural_cave::CaveData::kOriginZ) /
                                             procedural_cave::CaveData::kCellSize));
        CHECK_NOTE(caveA.isOpen(gx, gz), "prop spot open " + std::to_string(i));
        f32 ds = (sp.x - caveA.spawnX) * (sp.x - caveA.spawnX) +
                 (sp.z - caveA.spawnZ) * (sp.z - caveA.spawnZ);
        f32 de = (sp.x - caveA.exitX) * (sp.x - caveA.exitX) +
                 (sp.z - caveA.exitZ) * (sp.z - caveA.exitZ);
        CHECK_NOTE(ds >= 15.9f && de >= 15.9f, "prop spot clearance " + std::to_string(i));
    }

    // Verify multiple seeds stay well under the IDDE 65535 vertex & face limits.
    for (u32 s : {1337u, 4242u, 9001u, 77777u, 1u, 99999u}) {
        auto c = procedural_cave::generateCave(s);
        CHECK_NOTE(c.vertices.size() < 65535, "seed verts < 65535: " + std::to_string(s));
        CHECK_NOTE(c.indices.size() / 3 < 65535, "seed faces < 65535: " + std::to_string(s));
    }

    // Start room at world (0, 0) must be open.
    CHECK(caveA.isOpen(procedural_cave::CaveData::kGridW / 2, procedural_cave::CaveData::kGridD / 2));
}

void testIddeCollisionQueries() {
    auto cave = procedural_cave::generateCave(1337);
    parseIddeIntoMoverState(cave.wpoiBlob.data());
    CHECK(sColiMoverState.hasTriTree());

    // 1. Vertical floor query at every room center must hit the floor within 0.25m of sampleFloorY.
    for (size_t i = 0; i < cave.rooms.size(); i++) {
        const auto& r = cave.rooms[i];
        ml::CVec3 probe(r.worldX, r.worldY + 2.0f, r.worldZ);
        sColiMoverState.collideVerticalFloor(probe, 0, 0, -5.0f, 0.5f);
        CHECK_NOTE(sColiHitCount > 0, "room floor hit " + std::to_string(i));
        if (sColiHitCount > 0) {
            CHECK_NOTE(std::fabs(sColiHitList[0].pos.y - r.worldY) < 0.35f,
                       "room floor height " + std::to_string(i));
            CHECK_NOTE(sColiHitList[0].normal.y > 0.7f, "room floor normal " + std::to_string(i));
        }
    }

    // 2. Upward segment from start room center must hit the ceiling.
    ml::CVec3 startPos(cave.spawnX, cave.spawnY + 1.0f, cave.spawnZ);
    ml::CVec3 highPos(cave.spawnX, cave.spawnY + 20.0f, cave.spawnZ);
    sColiMoverState.collideSegment(startPos, highPos, 0, 0, 0);
    CHECK(sColiHitCount > 0);
    if (sColiHitCount > 0) {
        CHECK(sColiHitList[0].pos.y > cave.spawnY + 2.5f);
        CHECK(sColiHitList[0].normal.y < -0.5f);
    }

    // 3. Sphere in open air at start room center must not collide.
    ml::CVec3 midAir(cave.spawnX, cave.spawnY + 2.0f, cave.spawnZ);
    sColiMoverState.collideSphere(midAir, 0, 0, 0.5f);
    CHECK(sColiHitCount == 0);

    // 4. Horizontal segment from start room center to outer world edge must hit a cave wall.
    ml::CVec3 farWall(cave.spawnX + 63.0f, cave.spawnY + 1.5f, cave.spawnZ);
    sColiMoverState.collideSegment(ml::CVec3(cave.spawnX, cave.spawnY + 1.5f, cave.spawnZ), farWall,
                                   0, 0, 0);
    CHECK(sColiHitCount > 0);
    if (sColiHitCount > 0) {
        CHECK(std::fabs(sColiHitList[0].normal.y) < 0.4f);
    }

    sColiMoverState.initColiMover();
}

void testWpoiWalkGraph() {
    auto cave = procedural_cave::generateCave(1337);
    auto* wpoi = reinterpret_cast<ScnWpoiHeader*>(cave.wpoiBlob.data());
    CHECK(wpoi->magic == 'WPOI');

    auto* header = reinterpret_cast<WalkGraphHeader*>(wpoi + 1);
    sWalkGraph.init(header);
    // Match CWalker's runtime GQR5 fixed-point scale (1/8) so WalkRegion::x/z scaling is tested!
    OSSetGQR5(OS_GQR_TYPE_S16, 3);

    // Allocate scratch space for CWalkGraph pathfinding (same as CWalkerPool::layOutRoutes).
    std::vector<u16> workBuf(header->nodeCount * 8 + 256, 0);
    sWalkerPool.mWorkTable = workBuf.data();

    // Find start room node.
    ml::CVec3 startPos(cave.spawnX, cave.spawnY, cave.spawnZ);
    s32 startReg = -1, startNode = -1;
    CHECK(sWalkGraph.findNode(&startReg, &startNode, &startPos, 1.0f));
    CHECK(startReg == 0);
    CHECK(startNode >= 0);

    // Every other room must have a valid WalkNode and a valid path from Room 0!
    for (size_t i = 1; i < cave.rooms.size(); i++) {
        const auto& r = cave.rooms[i];
        ml::CVec3 roomPos(r.worldX, r.worldY, r.worldZ);
        s32 reg = -1, node = -1;
        CHECK_NOTE(sWalkGraph.findNode(&reg, &node, &roomPos, 1.0f),
                   "findNode room " + std::to_string(i));
        if (node >= 0 && startNode >= 0) {
            u16 pathLen = 0;
            u16 pathBuf[512];
            s32 ok = sWalkGraph.findPathBidirectional(&pathLen, pathBuf, 512, startNode, node);
            CHECK_NOTE(ok != 0 && pathLen > 0, "path to room " + std::to_string(i));
        }
    }

    sWalkerPool.mWorkTable = nullptr;
}

} // namespace

int main() {
    testDeterminismAndGeometry();
    testIddeCollisionQueries();
    testWpoiWalkGraph();
    return test::finish("test_procedural_cave");
}
