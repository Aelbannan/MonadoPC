#pragma once

#include <types.h>
#include "monolib/math/CVec3.hpp"
#include "monolib/mpfsys/MPFDrawDisplayList.hpp"

#include <array>
#include <vector>

// PC version. The setting better_grass, for the scatter billboards of MPFDrawDisplayList: each clump gets a size and a
// turn of its own, gusts travel over the field, clumps lean away from characters, and grow out of the ground at the edge
// of their range instead of fading in.
namespace mpfsys {

// From 1 when the camera looks along the ground to 0 when it looks down. The billboards lean back there, and the straight
// edge at their roots, which others hide otherwise, must not stand out.
f32 getLevelView();

// For all clumps of one view. The game's random numbers stay as they are: all of it follows from the place of a clump.
class GrassShape {
public:
    GrassShape();

    // Before the clumps of a slot.
    void setSlot(const MPFDrawItem& item, const MPFDrawSlot& slot);
    // How much of its height a clump has at this distance, from 0 at the end of the range of its slot to 1. That range
    // has the setting grass_distance in it.
    f32 getGrowth(f32 distSq) const;
    // Changes the corners, which are relative to the place of the clump: two at the roots, then those above them.
    // Returns how much lighter a gust makes it, as a factor.
    f32 shape(const ml::CVec3& pos, f32 growth, ml::CVec3 (&corners)[4]) const;

private:
    struct Turn {
        f32 sin, cos;
    };
    // Something that pushes the grass aside
    struct Walker {
        ml::CVec3 feet;
        f32 reach;
        f32 share; // less while it fades out
    };

    // From 0 to 1, for a place on the ground
    f32 getGust(const ml::CVec3& pos) const;
    void findWalkers();

    std::array<Turn, 32> mTurns;
    std::vector<Walker> mWalkers;
    // Of the current slot
    std::vector<Walker> mNearWalkers;
    f32 mHeight = 0.0f;
    f32 mSizeSpread = 0.0f;
    f32 mGrowStart = 0.0f;
    f32 mRange = 0.0f;
    bool mCanLean = false;
};

} // namespace mpfsys
