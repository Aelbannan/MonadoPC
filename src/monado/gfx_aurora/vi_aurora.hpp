#pragma once

namespace monado {
namespace vi_aurora {

// Opens the first Aurora frame. The calling thread runs the window from then on,
// and all of the game's graphics commands have to come from it.
void start();

// Ends the last frame, once the game has returned.
void stop();

// GXCopyDisp is about to copy the picture and to clear the frame buffer.
void beforeDisplayCopy();
// GXCopyDisp has filled a frame buffer that is not on the screen yet.
void noteDisplayCopy();

} // namespace vi_aurora
} // namespace monado
