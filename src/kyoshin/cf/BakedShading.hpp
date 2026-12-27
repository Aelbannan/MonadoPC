#pragma once

#include <types.h>

struct MpfFileHeader;

// Maps have light and shade painted into their vertex colors: corners, the undersides of things, and
// in places the shadow of the sun. The setting baked_shading takes some of it away, by moving each
// color towards the average of its surface. Plants have the color of the ground they stand on, and
// follow it. For the PC version only.
namespace cf {
namespace baked_shading {

// The files of a map have just been unpacked, and have the colors of the disc. `mpf` can be null.
void setMap(void* map, MpfFileHeader* mpf, u32 mpfSize);

// Brings the colors of `map` up to date with the setting. True if that changed any. Does nothing for
// another map than that of setMap.
bool update(const void* map);

// Before the files of `map` are freed. Does nothing for another map than that of setMap.
void releaseMap(const void* map);

} // namespace baked_shading
} // namespace cf
