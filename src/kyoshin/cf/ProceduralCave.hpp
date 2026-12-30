#pragma once

#include <types.h>

struct TPLPalette;
class CScn;
namespace nw4r {
namespace g3d {
struct ResFileData;
}
} // namespace nw4r

namespace procedural_cave {

// Dedicated map ID for the procedural cave dungeon (ma2501), keeping vanilla Tephra Cave (ma0201) untouched.
constexpr u32 kMapId = 25;
constexpr u32 kAreaId = 1;
// Donor map for rock/gravel textures, .lod props, and enemy tables.
constexpr u32 kDonorMapId = 2;
constexpr u32 kDonorAreaId = 1;
// Synthetic landmark ID base for procedural cave rooms in CMenuLandTelop and CMiniMap.
constexpr u16 kLandmarkIdBase = 0xF000;

// True when this map ID is the dedicated procedural cave map (ma2501).
bool shouldReplaceMap(u32 mapId, u32 areaId);

// Sets a one-shot seed override for the next procedural cave entry and resets floor offset to 0.
void setPendingSeed(u32 seed);
// At the end of a mission: the next one begins on the first floor.
void forgetFloor();

// Redirects procedural cave map ID (25, 1) to its donor asset map (2, 1) for disc/BDAT lookups.
inline void resolveDonorMap(int& mapId, int& areaId) {
    if (shouldReplaceMap(static_cast<u32>(mapId), static_cast<u32>(areaId))) {
        mapId = static_cast<int>(kDonorMapId);
        areaId = static_cast<int>(kDonorAreaId);
    }
}

// Generates the procedural cave for this map, attaches its ScnProc renderer to `scn`,
// and returns a pointer to the combined WPOI+IDDE blob owned by the cave session.
// Returns nullptr if inactive.
void* attachMap(CScn* scn, nw4r::g3d::ResFileData* mapResData, u32 mapId, u32 areaId);

// Relocates selected Tephra Cave .lod props into the procedural cave and hides the rest.
void patchLodData(void* lodData);

// Relocates regular Tephra Cave enemy spawn points into procedural cave rooms (skipping Room 0).
void relocatePopPoints();

// Per-frame update: ensures safe Room 0 spawn, handles enemy relocation fallback,
// animates the exit warp portal, and advances to the next dungeon floor when entered.
void update();

// True while a procedural cave is currently attached to the active scene.
bool isActive();

// Returns the procedurally rasterized 512x512 RGBA8 minimap TPL for the active cave, or nullptr.
TPLPalette* getMiniMapTpl();
f32 getMiniMapScale();
f32 getMiniMapWorldSpan();

// Procedural room landmark queries for CMiniMap icons and CMenuLandTelop banners.
size_t getLandmarkCount();
bool getLandmarkInfo(size_t index, f32* outX, f32* outY, f32* outZ,
                     u8* outCategory, bool* outDiscovered, const char** outName);

// Controls visibility of the procedural cave ScnProc.
void setVisible(bool visible);

// Detaches the ScnProc and frees the cave buffers.
void release();

} // namespace procedural_cave
