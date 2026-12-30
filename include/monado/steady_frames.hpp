#pragma once

// PC version, only for test runs (MONADO_STEADY_FRAMES=1): everything takes the same number of frames each time, however
// busy the computer is. Tests run the frames as fast as they can, while files are read in real time, so a menu was open
// after 20 frames on one run and after 40 on the next.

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

} // namespace steady_frames
} // namespace monado
