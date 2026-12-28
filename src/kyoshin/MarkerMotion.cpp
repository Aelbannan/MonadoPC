// PC version. See MarkerMotion.hpp.

#include "kyoshin/MarkerMotion.hpp"
#include "monolib/scn/DisplayMotion.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "monolib/work/PicturePair.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

using namespace ml::picture_pair;
using nw4r::math::VEC2;
using nw4r::math::VEC3;

namespace {

struct Place {
    VEC3 translate, rotate;
    VEC2 scale;
    ml::CVec3 anchor = ml::CVec3::zero;
    u32 target = 0;
    u32 update = 0;
};

struct Marker {
    const nw4r::lyt::Layout* layout;
    nw4r::lyt::Pane* pane;
    marker_motion::Space space;
    int part; // of the screen, see getPart
    Place previous, current;
    f32 speed = 0.0f;     // in the last update
    f32 lastSpeed = 0.0f; // and in the one before
    bool isShifted = false;
};
std::vector<Marker> sMarkers;

// A half of a split screen has places of its own, which the menus find out while it is drawn.
int getPart() { return CSplitScreen::isDrawing() ? 1 + CSplitScreen::getHalf() : 0; }

Place getPlace(const nw4r::lyt::Pane* pane) {
    Place place;
    place.translate = pane->GetTranslate();
    place.rotate = pane->GetRotate();
    place.scale = pane->GetScale();
    return place;
}

void setPlace(nw4r::lyt::Pane* pane, const Place& place) {
    pane->SetTranslate(place.translate);
    pane->SetRotate(place.rotate);
    pane->SetScale(place.scale);
}

f32 getStep(const Marker& marker) {
    const ml::CVec3 step = marker.current.anchor - marker.previous.anchor;
    return step.length();
}

bool isKnown(const Marker& marker) {
    return marker.current.update == gUpdateCount && marker.previous.update + 1 == gUpdateCount &&
           marker.previous.target == marker.current.target;
}

bool hasMoved(const Marker& marker) {
    return isKnown(marker) &&
           !display_motion::isJump(marker.speed, marker.lastSpeed);
}

// A closed layout may have left its address to another one, which does not have the pane
bool hasPane(nw4r::lyt::Pane* parent, const nw4r::lyt::Pane* pane) {
    if (parent == nullptr || parent == pane) {
        return parent != nullptr;
    }
    // Not std::any_of: the iterators of this list lack what the library of Linux wants
    nw4r::lyt::PaneList& children = parent->GetChildList();
    for (auto it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
        if (hasPane(&*it, pane)) {
            return true;
        }
    }
    return false;
}

f32 shiftValue(f32 current, f32 previous) { return current + gShift * (current - previous); }

// In degrees, the short way round
f32 shiftAngle(f32 current, f32 previous) {
    return current + gShift * std::remainder(current - previous, 360.0f);
}

} // namespace

void marker_motion::follow(nw4r::lyt::Layout* layout, nw4r::lyt::Pane* pane, u32 target,
                           const ml::CVec3& anchor, Space space) {
    if (gPicture == Picture::Only) {
        return;
    }
    // Those of closed menus
    sMarkers.erase(std::remove_if(sMarkers.begin(), sMarkers.end(),
                                  [](const Marker& marker) { return marker.current.update + 2 < gUpdateCount; }),
                   sMarkers.end());

    auto marker = std::find_if(sMarkers.begin(), sMarkers.end(),
                               [&](const Marker& other) {
                                   return other.layout == layout && other.pane == pane && other.part == getPart();
                               });
    if (marker == sMarkers.end()) {
        marker = sMarkers.insert(marker, Marker{layout, pane, space, getPart()});
    }
    // The places before were in other units
    if (marker->space != space) {
        *marker = Marker{layout, pane, space, getPart()};
    }
    // A menu may place the same one more than once in an update
    if (marker->current.update != gUpdateCount) {
        marker->previous = marker->current;
        marker->lastSpeed = marker->speed;
    }
    marker->current = getPlace(pane);
    marker->current.anchor = anchor;
    marker->current.target = target;
    marker->current.update = gUpdateCount;
    marker->speed = isKnown(*marker) ? getStep(*marker) : 0.0f;
}

marker_motion::Shift::Shift(const nw4r::lyt::Layout* layout) : mLayout(layout) {
    if (!display_motion::isActive()) {
        return;
    }
    for (Marker& marker : sMarkers) {
        if (marker.layout != layout || marker.part != getPart() || !hasMoved(marker) || !hasPane(layout->GetRootPane(), marker.pane)) {
            continue;
        }
        const Place &a = marker.current, &b = marker.previous;
        Place place = a;
        if (marker.space == Space::World) {
            place.translate = VEC3(shiftValue(a.translate.x, b.translate.x), shiftValue(a.translate.y, b.translate.y),
                                   shiftValue(a.translate.z, b.translate.z));
            place.rotate = VEC3(shiftAngle(a.rotate.x, b.rotate.x), shiftAngle(a.rotate.y, b.rotate.y),
                                shiftAngle(a.rotate.z, b.rotate.z));
            place.scale = VEC2(shiftValue(a.scale.x, b.scale.x), shiftValue(a.scale.y, b.scale.y));
        } else {
            ml::CVec3 step;
            if (!display_motion::getScreenStep(step, a.anchor, b.anchor)) {
                continue;
            }
            // What stands still in one direction is held at an edge, or does not follow in it
            if (a.translate.x != b.translate.x) {
                place.translate.x += step.x;
            }
            if (a.translate.y != b.translate.y) {
                place.translate.y -= step.y; // the other way up, see screenToLayoutPos
            }
        }
        setPlace(marker.pane, place);
        marker.isShifted = true;
    }
}

marker_motion::Shift::~Shift() {
    for (Marker& marker : sMarkers) {
        if (marker.layout == mLayout && marker.isShifted) {
            setPlace(marker.pane, marker.current);
            marker.isShifted = false;
        }
    }
}
