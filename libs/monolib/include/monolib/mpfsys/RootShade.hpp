#pragma once

#include <types.h>

namespace mpfsys {

// PC version. The setting better_grass: while this lives, billboards are darker at their roots, by a ramp in a second TEV
// stage. For materials with one stage and one texture coordinate. Does nothing while the setting is off,
// or if it is not wanted.
class RootShade {
public:
    explicit RootShade(bool isWanted = true);
    ~RootShade();
    RootShade(const RootShade&) = delete;
    RootShade& operator=(const RootShade&) = delete;

    // Before the billboards that have these at their corners. Their picture can be a part of a texture, and hang upside
    // down: the first is at the roots, the second above it.
    void setTexCoords(const u8 (&texCoords)[4]) const;

private:
    const bool mIsOn;
    const bool mIsMark; // while the plants are marked, see monolib/scn/PlantMarks.hpp: the ramp goes into the marks
};

} // namespace mpfsys
