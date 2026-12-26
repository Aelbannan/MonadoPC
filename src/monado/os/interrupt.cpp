// Interrupts (OSInterrupt.h) as one lock for the whole process.

#include "os_internal.hpp"

namespace {

// Whether the current thread holds the lock.
thread_local bool tDisabled = false;

} // namespace

std::recursive_mutex& monado::os::interruptMutex() {
    // Never destroyed: threads still use it while the process exits.
    static std::recursive_mutex& mutex = *new std::recursive_mutex;
    return mutex;
}

extern "C" {

// These return whether interrupts were enabled before the call, like the SDK.

BOOL OSDisableInterrupts(void) {
    if (tDisabled) {
        return FALSE;
    }

    monado::os::interruptMutex().lock();
    tDisabled = true;
    monado::os::threadSafepoint();
    return TRUE;
}

BOOL OSEnableInterrupts(void) {
    if (!tDisabled) {
        return TRUE;
    }

    monado::os::threadSafepoint();
    tDisabled = false;
    monado::os::interruptMutex().unlock();
    return FALSE;
}

BOOL OSRestoreInterrupts(BOOL status) {
    return status ? OSEnableInterrupts() : OSDisableInterrupts();
}

} // extern "C"
