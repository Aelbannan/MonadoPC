#pragma once

#include <types.h>

// Settings grass_density and grass_distance, for the scatter billboards of MPFDrawDisplayList. The distance is also for
// the plants in fixed places, see MpfLayerDrawer. Both are 1 on the Wii.
namespace mpfsys {

struct GrassScale {
    s32 density = 1;  // billboards on the same ground
    s32 distance = 1; // range of the billboards and of the plants in fixed places

    bool isVanilla() const { return density == 1 && distance == 1; }
    bool operator==(const GrassScale& other) const {
        return density == other.density && distance == other.distance;
    }

    // Billboards along the side of a grid square.
    s32 scaleSide(s32 side) const;
    // Room for the placed billboards, and for the ones in view.
    u32 scaleSlotSize(u32 size) const;
    u32 scaleListSize(u32 size) const;
};

// What the player has set.
GrassScale getWantedGrassScale();

// What the current draw buffer is laid out for. It follows the setting with MpfMapPart::updateGrassScale.
extern GrassScale sGrassScale;

} // namespace mpfsys
