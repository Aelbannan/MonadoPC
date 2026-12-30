// Drives the mixer (AX.h, AI.h).
//
// One thread stands in for the audio interface of the console, which asks for
// a frame every 3 ms. With a device it keeps a few frames queued there, so the
// device sets the pace. Without one it follows the clock, and the game runs the
// same but silent.
//
// MONADO_AUDIO_NULL=1 never opens a device.
//
// With steady frames there is neither a thread nor a device: each retrace asks for its part of the frames.

#include "ax_internal.hpp"

#include "audio_output.hpp"

#include "../os/os_internal.hpp"
#include "../../../include/monado/retrace.hpp"
#include "../../../include/monado/steady_frames.hpp"

#include <revolution/AI.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

using monado::os::InterruptLock;

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto FRAME_TIME = std::chrono::milliseconds(3);

// What the device has to bridge while the game holds the interrupt lock: 48 ms
constexpr int QUEUE_FRAMES = AX_SAMPLES_PER_FRAME * 16;

// A device that takes nothing for this long is gone or paused. The game waits
// for its sounds, so it must go on without the device.
constexpr auto STALL_TIME = std::chrono::milliseconds(250);

bool sInitialized; // protected by the interrupt lock
AIDMACallback sDmaCallback;

// Counts AXInit and AXQuit, so that a thread notices that it is not wanted
// anymore. Nobody has to wait for it, which the interrupt lock would not allow.
std::atomic<u32> sGeneration;

std::chrono::nanoseconds sDue{0}; // with steady frames, only for the thread of the retraces

std::atomic<monado::audio::OutputTap> sOutputTap{nullptr};

// `queued` is how much the device had left before these. They are heard after that, but the constant part of
// this wait, a full queue, is left out: the pictures do not wait for it.
void tapOutput(const s16* samples, int queued) {
    if (const monado::audio::OutputTap tap = sOutputTap) {
        const int early = queued >= 0 && queued < QUEUE_FRAMES ? QUEUE_FRAMES - queued : 0;
        tap(samples, AX_SAMPLES_PER_FRAME, AX_SAMPLE_RATE, -std::int64_t{1000000000} * early / AX_SAMPLE_RATE);
    }
}

bool isNullRequested() {
    const char* value = std::getenv("MONADO_AUDIO_NULL");
    return value != nullptr && *value != '\0' && std::strcmp(value, "0") != 0;
}

// False if the thread has to end.
bool renderNext(u32 generation, s16* samples) {
    InterruptLock lock;
    if (generation != sGeneration) {
        return false;
    }
    monado::audio::renderFrame(samples);
    if (sDmaCallback != nullptr) {
        sDmaCallback();
    }
    return true;
}

void audioMain(u32 generation) {
    using namespace monado::audio;

    s16 samples[AX_SAMPLES_PER_FRAME * OUTPUT_CHANNELS];
    Clock::time_point next = Clock::now();
    Clock::time_point lastPush = next;

    while (generation == sGeneration) {
        const Clock::time_point now = Clock::now();
        const int queued = queuedOutputFrames();

        if (queued >= 0 && queued < QUEUE_FRAMES) {
            if (!renderNext(generation, samples)) {
                break;
            }
            pushOutput(samples, AX_SAMPLES_PER_FRAME);
            tapOutput(samples, queued);
            lastPush = now;
            next = now + FRAME_TIME;
        } else if (queued >= 0 && now - lastPush < STALL_TIME) {
            next = now + FRAME_TIME;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else if (now < next) {
            std::this_thread::sleep_until(next);
        } else {
            if (!renderNext(generation, samples)) {
                break;
            }
            tapOutput(samples, queued);
            // Catches up on short delays, but not after a long stop
            next = now - next > STALL_TIME ? now + FRAME_TIME
                                           : next + FRAME_TIME;
        }
    }
}

// The first owner of the DMA callback. Others that hook it call the previous
// one, as nw4r does without a check, so there has to be one.
void ignoreDma() {}

} // namespace

namespace monado {
namespace audio {

void setOutputTap(OutputTap tap) { sOutputTap = tap; }

void shutdown() {
    {
        InterruptLock lock;
        sGeneration++;
        sInitialized = false;
    }
    closeOutput();
}

} // namespace audio
} // namespace monado

void monado::steady_frames::restartSound() { sDue = std::chrono::nanoseconds(0); }

void monado::steady_frames::playRetrace() {
    s16 samples[AX_SAMPLES_PER_FRAME * audio::OUTPUT_CHANNELS];
    for (sDue += std::chrono::nanoseconds(RETRACE_PERIOD_NS); sDue >= FRAME_TIME; sDue -= FRAME_TIME) {
        bool isInitialized;
        u32 generation;
        {
            InterruptLock lock;
            isInitialized = sInitialized;
            generation = sGeneration;
        }
        if (isInitialized && renderNext(generation, samples)) {
            tapOutput(samples, -1);
            awaitOthers(); // the sound thread answers each frame
        }
    }
}

extern "C" {

void AXInit(void) {
    u32 generation;
    {
        InterruptLock lock;
        if (sInitialized) {
            return;
        }
        sInitialized = true;
        monado::audio::resetVoices();
        monado::audio::resetMixer();
        sDmaCallback = ignoreDma;
        generation = ++sGeneration;
    }

    static const bool registered = std::atexit(monado::audio::shutdown) == 0;
    (void)registered;

    if (monado::steady_frames::isOn()) {
        return;
    }
    if (!isNullRequested()) {
        monado::audio::openOutput(AX_SAMPLE_RATE);
    }
    std::thread(audioMain, generation).detach();
}

void AXInitEx(u32) {
    AXInit();
}

void AXQuit(void) {
    monado::audio::shutdown();
}

BOOL AXIsInit(void) {
    InterruptLock lock;
    return sInitialized;
}

void AIInit(void*) {}

AIDMACallback AIRegisterDMACallback(AIDMACallback callback) {
    InterruptLock lock;
    const AIDMACallback old = sDmaCallback;
    sDmaCallback = callback;
    return old;
}

} // extern "C"
