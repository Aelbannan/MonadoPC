#pragma once

#include <types.h>

struct MpfFileHeader;

// Maps have light and shade painted into their vertex colors: corners, the undersides of things, and
// in places the shadow of the sun. The setting baked_shading takes some of it away, by moving each
// color towards the average brightness of its surface and of those next to it. Each map can have its own value. Plants
// have the color of the ground they stand on, and follow it.
//
// Where all of it is gone and the scenery casts shadows, the ground outdoors has the light of the game's sun, which
// otherwise only shines on trees, rocks and the like. For the PC version only.
namespace cf {
namespace baked_shading {

// The files of a map have just been unpacked, and have the colors of the disc. `mpf` can be null.
void setMap(u32 mapId, u32 areaId, void* map, MpfFileHeader* mpf, u32 mpfSize);

// Brings the colors and lights of `map` up to date with the settings. True if that changed any. Does nothing for
// another map than that of setMap. Needs the ground of the map (its IdItem), to tell what is indoors.
bool update(const void* map);

// Before the files of `map` are freed. Does nothing for another map than that of setMap.
void releaseMap(const void* map);

} // namespace baked_shading
} // namespace cf
