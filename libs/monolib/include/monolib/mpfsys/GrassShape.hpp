#pragma once

#include <types.h>
#include "monolib/math/CVec3.hpp"
#include "monolib/mpfsys/MPFDrawDisplayList.hpp"

#include <array>
#include <vector>

// PC version. The setting better_grass. Gusts travel over the field, plants make way for characters and stay parted for a
// moment where they went, and grow out of the ground at the edge of their range instead of fading in. The scatter
// billboards of MPFDrawDisplayList, the clumps, also get a size and a turn of their own; the plants that the maps have in
// fixed places keep theirs.
namespace mpfsys {

// From 1 when the camera looks along the ground to 0 when it looks down. The billboards lean back there, and the straight
// edge at their roots, which others hide otherwise, must not stand out.
f32 getLevelView();

// For all plants of one view. The game's random numbers stay as they are: all of it follows from the place of a clump.
class GrassShape {
public:
    GrassShape();

    // How much of its height a clump has at this distance, from 0 at the end of the range of its slot to 1. That range
    // has the setting grass_distance in it.
    f32 getGrowth(f32 distSq) const;

    // Thread-local per-slot state for parallel scatter grass shaping against an immutable GrassShape.
    struct SlotContext;
    void initSlotContext(const MPFDrawItem& item, const MPFDrawSlot& slot, SlotContext& ctx) const;
    f32 getGrowth(f32 distSq, const SlotContext& ctx) const;
    f32 shapeToQuad(const ml::CVec3& pos, f32 growth, const SlotContext& ctx, const ml::CVec3& r0, const ml::CVec3& r1,
                    const ml::CVec3& t0, const ml::CVec3& t1, bool flipOrder, ml::CVec3* outQuad) const;

    // How the wind and the characters push a plant to the side
    struct Lean {
        f32 x = 0.0f, z = 0.0f; // of its tips, in heights of it
        f32 drop = 1.0f;        // what is left of its height
        f32 light = 1.0f;       // how much lighter a gust makes it, as a factor

        bool isNone() const { return drop == 1.0f; }
    };

    // The same for plants in fixed places, which are stiffer. `range` is how far away they end, or 0 if they do not grow.
    void setPlants(f32 height, bool canLean, f32 range);
    Lean getPlantLean(const ml::CVec3& pos) const;
    f32 getPlantGrowth(const ml::CVec3& pos) const;
    // Moves a corner above `root`, both in the world.
    void shapeTip(const Lean& lean, f32 growth, const nw4r::math::VEC3& root, nw4r::math::VEC3& tip) const;

private:
    struct Turn {
        f32 sin, cos;
    };
    // A piece of the path of a character, which pushes the grass aside. The last one of each ends at the feet.
    struct PathPiece {
        ml::CVec3 from, to;
        // Where the character went at both ends. The grass parts to the left and right of it
        f32 fromAheadX, fromAheadZ, toAheadX, toAheadZ;
        f32 fromShare, toShare; // of the push: less while the grass rises again, and while the character fades out
        f32 reach;
        u32 walker;             // the pieces of one follow each other
        f32 minX, maxX, minZ, maxZ; // precomputed XZ bounds (without softness.reach)
    };
    struct WalkerBounds {
        f32 minX, maxX, minZ, maxZ;
        u32 begin, end;
    };
public:
    struct SlotContext {
        std::vector<PathPiece> nearPaths;
        std::vector<WalkerBounds> nearWalkers;
        f32 height = 0.0f;
        f32 sizeSpread = 0.0f;
        f32 pushShare = 1.0f;
        f32 growStart = 0.0f;
        f32 growStartSq = 0.0f;
        f32 invGrowSpan = 0.0f;
        f32 range = 0.0f;
        bool canLean = false;
    };
private:
    // How much of the gusts and of the pushes plants take on. Less for stiffer ones.
    struct Softness {
        f32 gust, push;
        f32 reach; // added to that of the characters
        f32 core;  // the push is full in the inner 1 - 1 / core of the reach
    };

    Lean getLean(const ml::CVec3& pos, const std::vector<PathPiece>& paths, const std::vector<WalkerBounds>& walkers,
                 const Softness& softness, bool canLean, f32 height) const;
    // How the characters push at `pos`, to the side.
    struct Push {
        f32 x = 0.0f, z = 0.0f;
    };
    Push getPush(const ml::CVec3& pos, const std::vector<PathPiece>& paths, const std::vector<WalkerBounds>& walkers,
                 const Softness& softness, f32 height) const;
    // From 0 to 1, for a place on the ground
    f32 getGust(const ml::CVec3& pos) const;
    void findPaths();

    std::array<Turn, 32> mTurns;
    std::vector<PathPiece> mPaths;
    std::vector<WalkerBounds> mWalkers;
    // Of fixed plants (setPlants)
    f32 mHeight = 0.0f;
    f32 mGrowStart = 0.0f;
    f32 mGrowStartSq = 0.0f;
    f32 mInvGrowSpan = 0.0f;
    f32 mRange = 0.0f;
    f32 mLevelView = 1.0f;
    f32 mGustStrength = 0.0f;
    f32 mGustTimeOffset = 0.0f;
    f32 mGustLightScale = 0.0f;
    f32 mViewAwayScale = 0.0f;
    f32 mPathsMinX = 0.0f, mPathsMaxX = 0.0f, mPathsMinZ = 0.0f, mPathsMaxZ = 0.0f;
    bool mCanLean = false;
    bool mIsWindy = false;
};

} // namespace mpfsys
