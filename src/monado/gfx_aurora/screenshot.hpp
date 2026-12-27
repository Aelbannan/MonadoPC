#pragma once

// Saves frames as PNG files, to check the picture without a person at the screen.
//
// MONADO_SCREENSHOT_PATH=<file.png> turns it on.
// MONADO_SCREENSHOT_FRAME=N[,N...] selects the Aurora frames. The first picture that the
// game finishes from frame N on is saved. With several frames, "_N" is added to the file
// name. The default is the last frame of MONADO_AURORA_FRAMES, or frame 300.

#include <cstdint>

namespace monado {
namespace screenshot {

// Before the copy to the display, which clears the frame buffer.
bool willCapture(uint32_t frame, uint32_t frameLimit);
void capture(uint32_t frame, uint32_t frameLimit);
// Once a frame: writes the pictures that have arrived from the GPU.
void update();
// Whether a picture is still on its way.
bool isPending();

} // namespace screenshot
} // namespace monado
