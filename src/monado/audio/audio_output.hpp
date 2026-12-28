#ifndef MONADO_AUDIO_OUTPUT_HPP
#define MONADO_AUDIO_OUTPUT_HPP

// The playback device of the host. This header has no types of the SDK or of
// SDL, so that the two never meet in one file.
//
// Two files implement it, and a target links one of them:
//   output_sdl3.cpp  the default playback device, through SDL3
//   output_null.cpp  no device; for targets that do not link SDL

#include <cstdint>

namespace monado {
namespace audio {

constexpr int OUTPUT_CHANNELS = 2;

// Opens the default device for interleaved 16-bit stereo. The host converts to
// the rate of the device. False if there is none.
bool openOutput(int sampleRate);

// Safe to call from any thread, also while another one pushes.
void closeOutput();

// Sample frames that the device has not taken yet, or -1 if none is open.
int queuedOutputFrames();

void pushOutput(const std::int16_t* samples, int frames);

// Gets everything that the game plays, before the volume and also without a device, on the audio
// thread. `delay` is when the samples belong, in nanoseconds from now: they are mixed in bursts, so it
// evens out how full the queue of the device is. 0 is a full queue, less is earlier. Null for nobody. The old one may still be running when this returns.
using OutputTap = void (*)(const std::int16_t* samples, int frames, int sampleRate, std::int64_t delay);
void setOutputTap(OutputTap tap); // ax_driver.cpp

} // namespace audio
} // namespace monado

#endif
