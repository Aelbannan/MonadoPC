#pragma once

// Procedural 2.5D cave generator + WPOI/IDDE collision & walk-graph serializer.
// Asset-free: can be compiled and tested directly in unit tests without the game runtime.

#include <types.h>
#include <cstdint>
#include <string>
#include <vector>

namespace procedural_cave {

struct CaveVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    f32 u, v;   // Floor gravel UV (TEXCOORD0)
    f32 u2, v2; // Wall/ceiling craggy rock UV (TEXCOORD1)
    u8 r, g, b, a; // RGB = vertex lighting, A = floor(0) to rock wall(255) blend
};

struct CaveLight {
    f32 x, y, z;
    f32 r, g, b;
    f32 radius;
};

enum class RoomKind : u8 {
    Entry = 0,
    GrandCavern = 1,
    Crossroads = 2,
    Alcove = 3,
    Exit = 4,
};

struct CaveRoom {
    int cx, cz;
    int radius;
    int graphDepth;
    int degree;
    RoomKind kind;
    f32 baseElev;
    f32 worldX, worldY, worldZ;
};

struct CaveLandmark {
    int roomIndex;
    f32 x, y, z;
    f32 triggerRadius;
    u8 category; // 0 = Landmark, 1 = Secret, 2 = Area (matches CMenuLandTelop::LandCategory)
    bool discovered;
    std::string name;
};

struct CavePropSpot {
    f32 x, y, z;
    f32 yaw;
    f32 scale;
    bool nearWall;
};

struct CaveData {
    static constexpr int kGridW = 96;
    static constexpr int kGridD = 96;
    static constexpr f32 kCellSize = 2.0f;
    static constexpr f32 kOriginX = -0.5f * kGridW * kCellSize; // -96.0f
    static constexpr f32 kOriginZ = -0.5f * kGridD * kCellSize; // -96.0f
    static constexpr u32 kMiniMapSize = 1024;
    static constexpr f32 kMiniMapScale = 0.85f;      // layout-px zoom scale for CMiniMap icons
    static constexpr f32 kMiniMapWorldSpan = 217.6f; // meters spanned by the 1024x1024 minimap TPL

    u32 seed = 0;

    // Open/walkable grid (kGridW * kGridD, row-major [cz * kGridW + cx]).
    std::vector<u8> open;
    // Distance in cells to nearest solid wall (0 for solid cells, >= 1 for open).
    std::vector<u8> wallDist;

    // Vertex-grid positions, heights, and smoothed wall distance ((kGridW + 1) * (kGridD + 1)).
    std::vector<f32> vertX;
    std::vector<f32> vertZ;
    std::vector<f32> floorY;
    std::vector<f32> ceilY;
    std::vector<f32> vertWallDist;

    std::vector<CaveRoom> rooms;
    std::vector<CaveLandmark> landmarks;
    std::vector<CaveLight> lights;
    std::vector<CavePropSpot> propSpots;

    // Safe spawn point inside Room 0 (at world X=0, Z=0).
    f32 spawnX = 0.0f;
    f32 spawnY = 0.0f;
    f32 spawnZ = 0.0f;

    // Exit portal in the room farthest from Room 0.
    int exitRoomIndex = 0;
    f32 exitX = 0.0f;
    f32 exitY = 0.0f;
    f32 exitZ = 0.0f;

    // Visual + collision rock mesh (deduplicated shared vertices, u32 visual indices).
    // Indices [0 .. floorIndexCount) are floor triangles; [floorIndexCount .. indices.size())
    // are wall, ceiling, and stalactite triangles.
    std::vector<CaveVertex> vertices;
    std::vector<u32> indices; // triangles: 3 indices per face
    u32 floorIndexCount = 0;

    // Grounded tripod work lanterns (visual only, drawn after rock).
    std::vector<CaveVertex> crystalVertices;
    std::vector<u32> crystalIndices;

    // Combined big-endian WPOI + IDDE binary blob ready for CScnItemId and CWalkerSet.
    std::vector<u8> wpoiBlob;

    // Procedurally rasterized 256x256 big-endian Wii TPL (GX_TF_RGBA8) minimap texture.
    std::vector<u8> miniMapTpl;

    bool isOpen(int cx, int cz) const {
        if (cx < 0 || cx >= kGridW || cz < 0 || cz >= kGridD) {
            return false;
        }
        return open[cz * kGridW + cx] != 0;
    }

    f32 xAtVert(int vx, int vz) const {
        return vertX[vz * (kGridW + 1) + vx];
    }

    f32 zAtVert(int vx, int vz) const {
        return vertZ[vz * (kGridW + 1) + vx];
    }

    f32 floorAtVert(int vx, int vz) const {
        return floorY[vz * (kGridW + 1) + vx];
    }

    f32 ceilAtVert(int vx, int vz) const {
        return ceilY[vz * (kGridW + 1) + vx];
    }

    f32 wallDistAtVert(int vx, int vz) const {
        return vertWallDist[vz * (kGridW + 1) + vx];
    }

    f32 sampleFloorY(f32 worldX, f32 worldZ) const;
    f32 sampleCeilY(f32 worldX, f32 worldZ) const;
};

// Generates the 2.5D cave layout, visual/collision mesh, prop spots, and combined WPOI+IDDE blob.
// When layoutOnly is true, skips mesh/IDDE/WPOI/TPL generation (fast UI preview).
CaveData generateCave(u32 seed, bool layoutOnly = false);

} // namespace procedural_cave
