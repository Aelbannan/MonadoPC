#pragma once

// The surface of lakes and seas. See monolib/scn/WaterHost.hpp. Only for the files that see Aurora's headers.

#include "../../../include/monado/water_view.hpp"
#include "normalized_view.hpp"

#include <span>

namespace monado {
namespace water {

// Once, after aurora_initialize.
void start();
// Once the render thread is done.
void shutdown();

// Draws triangles with these points of the world over what is drawn so far, each kind of water after the ones before
// it. False if it cannot.
bool draw(const host::NormalizedView& picture, std::span<const WaterView> kinds, std::span<const WaterPoint> points);

// Draws the mist of the waterfalls of the last draw(), after what is transparent: the falls would cover it.
void drawMist();

// What GX draws between these goes into the mirrored picture for the next draw(), unless the first returns false. The
// size is that of the picture, from 0 to 1 of the frame buffer. Sets the projection and the viewport of GX.
bool beginMirror(float width, float height, const WaterMirror& mirror);
void endMirror();

// The same for the water of the game itself. `projection` is [0][0], [1][1], [2][2] and [2][3] of that of the scene.
bool beginOriginal(float width, float height, const float (&projection)[4]);
void endOriginal();

// Drops what the next draw() would have taken.
void forgetPictures();

} // namespace water
} // namespace monado
