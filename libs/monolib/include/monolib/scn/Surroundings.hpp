#pragma once

#include <types.h>

// What models of metal reflect: a small blurry picture of the scenery around them, all the way round. Only a host has it.
// All sides are drawn in one frame when the place is new, then renewed one side at a time in each picture of the game.
namespace ml {

constexpr int SURROUNDINGS_SIDES = 6; // as in a cube map: +X, -X, +Y, -Y, +Z and -Z of the world

// What is drawn between these is that side, without fog, 90 degrees wide and mirrored from left to right by the host.
// `isNew` forgets the picture of another place. If the first returns false the second must not be called. The caller
// sets everything of GX afterwards that it needs. Null for a host without it.
inline bool (*gpHostBeginSurroundings)(int side, bool isNew) = nullptr;
inline bool (*gpHostEndSurroundings)() = nullptr;

// Before the reflections are drawn: the turn from the view to the world, or null if no model of metal is near.
inline void (*gpHostShowSurroundings)(const f32 (*toWorld)[3]) = nullptr;

} // namespace ml
