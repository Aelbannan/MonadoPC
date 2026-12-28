#pragma once

// PC version. Moves what the menus put over characters and places, like HP bars and damage numbers, to
// where it is in a picture between two updates. See monolib/scn/DisplayMotion.hpp.

#include <types.h>
#include "monolib/math/CVec3.hpp"
#include <nw4r/lyt.h>

namespace marker_motion {

enum class Space {
    Screen, // in units of the layout
    World
};

// After an update has put a pane of a layout to `anchor`, a place in the world. `target` tells what that
// belongs to: with another one it has not moved there.
void follow(nw4r::lyt::Layout* layout, nw4r::lyt::Pane* pane, u32 target, const ml::CVec3& anchor, Space space);
inline void follow(nw4r::lyt::Layout* layout, u32 target, const ml::CVec3& anchor, Space space = Space::Screen) {
    follow(layout, layout->GetRootPane(), target, anchor, space);
}

// The panes of a layout are moved for as long as this lives.
class Shift {
public:
    explicit Shift(const nw4r::lyt::Layout* layout);
    ~Shift();
    Shift(const Shift&) = delete;
    Shift& operator=(const Shift&) = delete;

private:
    const nw4r::lyt::Layout* mLayout;
};

} // namespace marker_motion
