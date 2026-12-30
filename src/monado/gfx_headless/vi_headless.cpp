// Headless VI: a virtual display that retraces as fast as the main loop asks.
//
// Only one thread makes retraces happen: the first to call VIInit, which runs
// the frame loop. Others (CriWare has two that loop on VIWaitForRetrace) wait
// for the retraces of that thread, or else they would run the display clock
// away from the game.
//
// MONADO_HEADLESS_FRAMES=N (N > 0) ends the process with exit code 0 once N
// retraces have happened, so that automated smoke tests terminate.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/OS.h>
#include <revolution/VI.h>
#include "monolib/work/PicturePair.hpp"
#include "../../../include/monado/steady_frames.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace {

// Nothing raises a retrace interrupt here, but CDeviceVI::endFrame busy-waits
// on VIGetRetraceCount until enough of them have passed. After this many reads
// in a row without other VI activity, the reader is taken to be such a loop
// and a retrace happens. Counting reads keeps runs independent of the clock.
constexpr u32 kPollsPerRetrace = 1024;

// How long other threads wait for a retrace before they go on without one. On
// the Wii the display never stops, so they must not hang while the main thread
// is busy or waits for them to end.
constexpr std::chrono::milliseconds kMaxWait{17};
// With steady frames each time without a retrace can change what happens, so only if the game would hang
constexpr std::chrono::milliseconds kMaxSteadyWait{2000};

struct RetraceSignal {
    std::mutex mutex;
    std::condition_variable condition;
};

RetraceSignal& retraceSignal() {
    // Never destroyed: threads still wait on it while the process exits
    static RetraceSignal& signal = *new RetraceSignal;
    return signal;
}

// Identifies a thread by the address of a thread-local
thread_local char t_threadTag;
std::atomic<const char*> s_displayThread{nullptr};

std::atomic<s32> s_retraceCount{0};
std::atomic<u32> s_polls{0};
std::atomic<VIRetraceCallback> s_preCallback{nullptr};
std::atomic<VIRetraceCallback> s_postCallback{nullptr};
std::atomic<u32> s_flushCount{0};
std::atomic_flag s_exiting = ATOMIC_FLAG_INIT;
thread_local bool t_inRetrace = false;

std::atomic<VIScanMode> s_scanMode{VI_SCANMODE_PROG};

// Whether the caller is the thread that makes retraces happen. The role goes to
// the first thread that asks.
bool isDisplayThread() {
    const char* expected = nullptr;
    return s_displayThread.compare_exchange_strong(expected, &t_threadTag) ||
           expected == &t_threadTag;
}

s32 frameLimit() {
    static const s32 limit = [] {
        const char* env = std::getenv("MONADO_HEADLESS_FRAMES");
        const long value = env != nullptr ? std::strtol(env, nullptr, 10) : 0;
        return value > 0 && value <= INT32_MAX ? static_cast<s32>(value) : 0;
    }();
    return limit;
}

// Without static destructors, as other threads still use the objects.
[[noreturn]] void exitNow() {
    std::fflush(nullptr);
    std::_Exit(0);
}

void retrace() {
    // The callbacks run as interrupt handlers on the Wii
    const BOOL enabled = OSDisableInterrupts();

    s_polls = 0;
    s32 count;
    {
        std::lock_guard lock(retraceSignal().mutex);
        count = ++s_retraceCount;
    }

    t_inRetrace = true;
    if (VIRetraceCallback cb = s_preCallback) {
        cb(static_cast<u32>(count));
    }
    if (VIRetraceCallback cb = s_postCallback) {
        cb(static_cast<u32>(count));
    }
    t_inRetrace = false;

    OSRestoreInterrupts(enabled);
    if (monado::steady_frames::isOn()) {
        monado::steady_frames::awaitOthers(); // what the game has given them to do since the last one
        monado::steady_frames::playRetrace();
        monado::steady_frames::giveTurns();
    }
    retraceSignal().condition.notify_all();

    const s32 limit = frameLimit();
    if (limit > 0 && count >= limit && !s_exiting.test_and_set()) {
        std::printf("[monado] headless run finished: %d retraces, %u VI flushes "
                    "(MONADO_HEADLESS_FRAMES=%d)\n",
                    count, s_flushCount.load(), limit);
        exitNow();
    }
}

void awaitRetrace() {
    if (monado::steady_frames::isOn()) {
        monado::steady_frames::awaitTurn(kMaxSteadyWait);
        return;
    }
    const s32 start = s_retraceCount;
    {
        RetraceSignal& signal = retraceSignal();
        std::unique_lock lock(signal.mutex);
        signal.condition.wait_for(lock, kMaxWait, [&] { return s_retraceCount != start; });
    }
    // A thread that was suspended or cancelled meanwhile stops here
    OSRestoreInterrupts(OSDisableInterrupts());
}

} // namespace

extern "C" {

void VIInit(void) {
    isDisplayThread();
}

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback callback) {
    return s_preCallback.exchange(callback);
}

VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback callback) {
    return s_postCallback.exchange(callback);
}

void VIWaitForRetrace(void) {
    if (!isDisplayThread()) {
        awaitRetrace();
        return;
    }

    // The Wii sleeps here, which lets other threads run
    std::this_thread::yield();
    retrace();
}

s32 VIGetRetraceCount(void) {
    if (!t_inRetrace && isDisplayThread() && ++s_polls >= kPollsPerRetrace) {
        std::this_thread::yield();
        retrace();
    }
    return s_retraceCount;
}

void VIConfigure(const GXRenderModeObj* rmo) {
    s_scanMode = static_cast<VIScanMode>(VI_TVMODE_SCANMODE(rmo->viTVmode));
}

void VIFlush(void) {
    s_polls = 0;
    const u32 flushes = ++s_flushCount;
    // As in vi_aurora.cpp, each of two pictures is shown for one retrace, and CDeviceVI does not wait for it
    if (ml::picture_pair::gPicture != ml::picture_pair::Picture::Only && !t_inRetrace && isDisplayThread()) {
        retrace();
    }
    const s32 limit = frameLimit();
    if (limit > 0 && static_cast<s32>(flushes) >= limit && !s_exiting.test_and_set()) {
        std::printf("[monado] headless run finished: %d retraces, %u VI flushes "
                    "(MONADO_HEADLESS_FRAMES=%d)\n",
                    s_retraceCount.load(), flushes, limit);
        exitNow();
    }
}

void VISetNextFrameBuffer(void*) {}
void VISetBlack(BOOL) {}

u32 VIGetNextField(void) {
    return static_cast<u32>(s_retraceCount + 1) & 1;
}

// Progressive until VIConfigure selects something else, to match the DTV status
VIScanMode VIGetScanMode(void) {
    return s_scanMode;
}

} // extern "C"
