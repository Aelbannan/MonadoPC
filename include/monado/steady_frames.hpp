#pragma once

// PC version, only for test runs (MONADO_STEADY_FRAMES=1): everything takes the same number of frames each time, however
// busy the computer is. Tests run the frames as fast as they can, while files are read in real time, so a menu was open
// after 20 frames on one run and after 40 on the next.
//
// The other threads of the game (sound, streams) run by the clock as well, and a fight waits for the end of a voice.
// So they do their work at the retraces, while the game waits, one after the other: as on the console, where only one
// thread runs at a time. The sound does not go to a device then, but takes as many frames as it would there.

#include <chrono>
#include <cstdlib>

namespace monado {
namespace steady_frames {

inline bool isOn() {
    static const bool isOn = [] {
        const char* env = std::getenv("MONADO_STEADY_FRAMES");
        return env != nullptr && env[0] == '1';
    }();
    return isOn;
}

// The next retrace of a thread that OSCreateThread made. Goes on without one after `longest`, for a game that is busy
// with something else or waits for this thread. (os/thread.cpp)
void awaitTurn(std::chrono::milliseconds longest);

// Lets those threads run that wait for their turn, by priority. Returns when all threads wait for something.
void giveTurns();

// Until all other threads of the game wait for something and no file is being read. Not with the interrupt lock.
void awaitOthers();

// The sound of one retrace. (audio/ax_driver.cpp)
void playRetrace();
// A retrace is no whole number of sound frames. What was left over must not differ from one test to the next.
void restartSound();

} // namespace steady_frames
} // namespace monado
