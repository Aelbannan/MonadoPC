#pragma once

// PC version. At 60 pictures a second the game still moves 30 times a second, and each of its updates is
// drawn twice. One of the two pictures shows what lies between two updates, see monolib/scn/DisplayMotion.hpp.

#include <types.h>

namespace ml {
namespace picture_pair {

enum class Picture {
    Only,  // the update is drawn once, as on the Wii
    First, // of two, right after the update
    Second // without an update before it
};

inline Picture gPicture = Picture::Only;
inline u32 gUpdateCount = 0;
// Where the picture is in time, in updates after the last one. Negative before it.
inline f32 gShift = 0.0f;

inline bool isSecond() { return gPicture == Picture::Second; }

} // namespace picture_pair
} // namespace ml
