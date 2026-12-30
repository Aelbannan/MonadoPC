#ifndef MONADO_OS_INTERNAL_HPP
#define MONADO_OS_INTERNAL_HPP

// Before the SDK, which includes it inside of extern "C"
#include <types.h>

#include <revolution/OS.h>

#include <mutex>

namespace monado {
namespace os {

constexpr u32 BUS_CLOCK = 243000000;
constexpr u32 CPU_CLOCK = 729000000;
constexpr s64 TICKS_PER_SEC = BUS_CLOCK / 4;

// The lock behind OSDisableInterrupts.
//
// A thread takes it once however deeply its calls nest, because the interrupt
// state is a flag and not a count. Waiting on a condition variable with this
// mutex therefore always releases it completely.
std::recursive_mutex& interruptMutex();

// Stops here while the current thread is suspended, and for good once it is
// cancelled. The interrupt lock must be held.
void threadSafepoint();

// For steady_frames::awaitOthers(). The interrupt lock must be held.
void noteWaiting(); // a thread has begun to wait
void noteRead(int change); // 1 for a read that goes on in the background, -1 when the game knows of its end

class InterruptLock {
public:
    InterruptLock() : mEnabled(OSDisableInterrupts()) {}
    ~InterruptLock() { OSRestoreInterrupts(mEnabled); }

    InterruptLock(const InterruptLock&) = delete;
    InterruptLock& operator=(const InterruptLock&) = delete;

private:
    BOOL mEnabled;
};

} // namespace os
} // namespace monado

#endif
