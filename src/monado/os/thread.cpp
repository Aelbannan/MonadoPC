// Threads (OSThread.h) on native threads.
//
// The fields of OSThread and OSThreadQueue are used as on the console and the
// interrupt lock protects them. What differs from the console:
//
// - Threads run at the same time. A priority only orders the threads that wait
//   in a queue; it does not keep other threads from running.
// - A thread that another thread suspends or cancels stops the next time it
//   takes or releases the interrupt lock, which nearly every OS call does. Code
//   that never calls the OS is not stopped.
// - A thread that ends in the middle of its function (OSExitThread,
//   OSCancelThread) jumps back to threadMain, so that the native thread ends
//   too. The jump destroys nothing on its stack, as on the console, except on
//   Windows, where longjmp may run destructors. An exception would not get past
//   the destructor of InterruptLock. Threads that OSCreateThread did not make
//   have no threadMain to go back to and are parked for good.

#include "os_internal.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <thread>
#include <unordered_map>

using monado::os::InterruptLock;
using monado::os::interruptMutex;

namespace {

struct ThreadExit {};

struct NativeThread {
    OSThread* thread = nullptr; // not valid anymore once finished is set
    OSThreadFunc func = nullptr;
    void* arg = nullptr;
    std::condition_variable_any wake;
    bool started = false;
    bool finished = false; // `wake` is notified when this is set, too
    // What OSJoinThread hands out; OSThread::val has no room for a pointer.
    void* exitValue = reinterpret_cast<void*>(~uintptr_t{0});
};

using ThreadMap = std::unordered_map<OSThread*, std::shared_ptr<NativeThread>>;

// Never destroyed: threads still use it while the process exits.
ThreadMap& threadMap() {
    static ThreadMap& map = *new ThreadMap;
    return map;
}

thread_local NativeThread* tCurrent = nullptr;
thread_local bool tExiting = false;

std::atomic<s32> sSchedulerDisabled(0);

NativeThread* findNative(OSThread* thread) {
    auto it = threadMap().find(thread);
    return it != threadMap().end() ? it->second.get() : nullptr;
}

void initThread(OSThread* thread, s32 prio, u16 flags) {
    std::memset(thread, 0, sizeof(OSThread));
    thread->state = OS_THREAD_STATE_READY;
    thread->flags = flags;
    thread->priority = prio;
    thread->base = prio;
    thread->val = 0xFFFFFFFF;
}

// Gives an OSThread to a thread that OSCreateThread did not make: the main
// thread, or one of the host's.
NativeThread* adoptCurrentThread() {
    // Lives as long as the process, as other threads may keep the pointer.
    struct Adopted {
        OSThread thread;
        u32 stackEnd = OS_THREAD_STACK_MAGIC;
    };
    Adopted* adopted = new Adopted;
    initThread(&adopted->thread, 16, OS_THREAD_DETACHED);
    adopted->thread.state = OS_THREAD_STATE_RUNNING;
    adopted->thread.stackBegin = &adopted->stackEnd;
    adopted->thread.stackEnd = &adopted->stackEnd;

    auto native = std::make_shared<NativeThread>();
    native->thread = &adopted->thread;
    native->started = true;

    InterruptLock lock;
    threadMap()[native->thread] = native;
    tCurrent = native.get();
    return tCurrent;
}

NativeThread* currentNative() {
    return tCurrent != nullptr ? tCurrent : adoptCurrentThread();
}

// Ends the current thread, which is finished. The interrupt lock is held.
[[noreturn]] void leaveThread(NativeThread* native) {
    if (native->func == nullptr) {
        for (;;) {
            native->wake.wait(interruptMutex());
        }
    }
    // Keep tCurrent set while unwinding so RAII destructors (e.g. AutoLock<OSMutex>)
    // do not re-adopt a new thread; tExiting suppresses further safepoints.
    tExiting = true;
    throw ThreadExit{};
}

// Waits until the current thread may run. The interrupt lock is released
// meanwhile. Does not return if the thread is finished.
void waitUntilRunnable(NativeThread* native) {
    native->wake.wait(interruptMutex(), [native] {
        return native->finished ||
               (native->thread->suspend <= 0 &&
                native->thread->state != OS_THREAD_STATE_SLEEPING);
    });
    if (native->finished) {
        leaveThread(native);
    }
    native->thread->state = OS_THREAD_STATE_RUNNING;
}

// Queues are sorted by priority, first come first served.
void enqueue(OSThreadQueue* queue, OSThread* thread) {
    OSThread* next = queue->head;
    while (next != nullptr && next->priority <= thread->priority) {
        next = next->next;
    }
    OSThread* prev = next != nullptr ? next->prev : queue->tail;

    thread->queue = queue;
    thread->prev = prev;
    thread->next = next;
    (prev != nullptr ? prev->next : queue->head) = thread;
    (next != nullptr ? next->prev : queue->tail) = thread;
}

void dequeue(OSThread* thread) {
    OSThreadQueue* queue = thread->queue;
    OSThread* prev = thread->prev;
    OSThread* next = thread->next;

    (prev != nullptr ? prev->next : queue->head) = next;
    (next != nullptr ? next->prev : queue->tail) = prev;
    thread->queue = nullptr;
    thread->prev = nullptr;
    thread->next = nullptr;
}

// Ends a thread for the game. Whoever joins it may reuse the OSThread as soon
// as the interrupt lock is released.
void finishThread(OSThread* thread, void* val) {
    if (thread->flags & OS_THREAD_DETACHED) {
        thread->state = OS_THREAD_STATE_EXITED;
    } else {
        thread->state = OS_THREAD_STATE_MORIBUND;
        thread->val = static_cast<u32>(reinterpret_cast<uintptr_t>(val));
    }

    __OSUnlockAllMutex(thread);
    OSWakeupThread(&thread->joinQueue);

    if (NativeThread* native = findNative(thread)) {
        native->finished = true;
        native->exitValue = val;
        // It may be asleep or suspended, and now has to end
        native->wake.notify_all();
        // A thread of threadMain holds its own reference. For an adopted one, the
        // map has the only reference. One that can be joined stays in the map until
        // then, for its exit value.
        if (native->func != nullptr && (thread->flags & OS_THREAD_DETACHED)) {
            threadMap().erase(thread);
        }
    }
}

void runThread(NativeThread* native) {
    tCurrent = native;
    tExiting = false;
    try {
        // Leaves if the thread was cancelled before it got here
        OSDisableInterrupts();
        native->thread->state = OS_THREAD_STATE_RUNNING;
        OSEnableInterrupts();

        void* val = native->func(native->arg);

        OSDisableInterrupts();
        finishThread(native->thread, val);
    } catch (const ThreadExit&) {
        // Unwound cleanly; OSEnableInterrupts below releases the lock if still held.
    }
    tCurrent = nullptr;
    tExiting = false;
    OSEnableInterrupts();
}

void threadMain(std::shared_ptr<NativeThread> native) { runThread(native.get()); }

} // namespace

void monado::os::threadSafepoint() {
    if (tExiting) {
        return;
    }
    NativeThread* native = tCurrent;
    if (native != nullptr &&
        (native->finished || native->thread->suspend > 0)) {
        waitUntilRunnable(native);
    }
}

extern "C" {

void OSInitThreadQueue(OSThreadQueue* queue) {
    queue->head = nullptr;
    queue->tail = nullptr;
}

OSThread* OSGetCurrentThread(void) { return currentNative()->thread; }

BOOL OSIsThreadTerminated(OSThread* thread) {
    InterruptLock lock;
    return thread->state == OS_THREAD_STATE_EXITED ||
           thread->state == OS_THREAD_STATE_MORIBUND;
}

// Only counts: a native thread cannot keep the others from running.
s32 OSDisableScheduler(void) { return sSchedulerDisabled.fetch_add(1); }
s32 OSEnableScheduler(void) { return sSchedulerDisabled.fetch_sub(1); }

void OSYieldThread(void) {
    // Taking the lock is a point where the thread can be suspended
    { InterruptLock lock; }
    std::this_thread::yield();
}

// Can be suspended before and after the sleep, not during it.
void OSSleepTicks(s64 ticks) {
    { InterruptLock lock; }
    if (ticks > 0) {
        std::this_thread::sleep_for(
            std::chrono::duration<double>(static_cast<double>(ticks) / OS_TIME_SPEED));
    }
    { InterruptLock lock; }
}

BOOL OSCreateThread(OSThread* thread, OSThreadFunc func, void* funcArg,
                    void* stackBegin, u32 stackSize, s32 prio, u16 flags) {
    if (prio < OS_PRIORITY_MIN || prio > OS_PRIORITY_MAX) {
        return FALSE;
    }

    auto native = std::make_shared<NativeThread>();
    native->thread = thread;
    native->func = func;
    native->arg = funcArg;

    InterruptLock lock;

    // The memory may still belong to a thread that never ended
    if (NativeThread* old = findNative(thread)) {
        old->finished = true;
        old->wake.notify_all();
    }

    initThread(thread, prio, flags & OS_THREAD_DETACHED);
    thread->suspend = 1;

    // The native thread has a stack of its own. The game only looks at the
    // magic number at the end of this one.
    thread->stackBegin = static_cast<u32*>(stackBegin);
    thread->stackEnd =
        reinterpret_cast<u32*>(static_cast<u8*>(stackBegin) - stackSize);
    *thread->stackEnd = OS_THREAD_STACK_MAGIC;

    threadMap()[thread] = native;
    return TRUE;
}

void OSExitThread(OSThread* val) {
    NativeThread* native = currentNative();

    OSDisableInterrupts();
    finishThread(native->thread, val);
    leaveThread(native);
}

void OSCancelThread(OSThread* thread) {
    InterruptLock lock;

    switch (thread->state) {
    case OS_THREAD_STATE_READY:
    case OS_THREAD_STATE_RUNNING:
        break;
    case OS_THREAD_STATE_SLEEPING:
        dequeue(thread);
        break;
    default:
        return;
    }

    const bool isCurrent = tCurrent != nullptr && tCurrent->thread == thread;
    // As if it returned the value that OSCreateThread sets
    finishThread(thread, reinterpret_cast<void*>(~uintptr_t{0}));
    if (isCurrent) {
        leaveThread(tCurrent);
    }
}

BOOL OSJoinThread(OSThread* thread, void* val) {
    InterruptLock lock;

    if (!(thread->flags & OS_THREAD_DETACHED) &&
        thread->state != OS_THREAD_STATE_MORIBUND &&
        thread->state != OS_THREAD_STATE_EXITED &&
        thread->joinQueue.head == nullptr) {
        OSSleepThread(&thread->joinQueue);
    }

    if (thread->state != OS_THREAD_STATE_MORIBUND) {
        return FALSE;
    }

    NativeThread* native = findNative(thread);
    if (val != nullptr) {
        *static_cast<void**>(val) =
            native != nullptr ? native->exitValue
                              : reinterpret_cast<void*>(static_cast<uintptr_t>(thread->val));
    }
    if (native != nullptr && native->func != nullptr) {
        threadMap().erase(thread);
    }
    thread->state = OS_THREAD_STATE_EXITED;
    return TRUE;
}

s32 OSResumeThread(OSThread* thread) {
    InterruptLock lock;

    const s32 suspend = thread->suspend;
    if (suspend <= 0) {
        thread->suspend = 0;
        return suspend;
    }

    if (--thread->suspend == 0) {
        std::shared_ptr<NativeThread> native;
        auto it = threadMap().find(thread);
        if (it != threadMap().end()) {
            native = it->second;
        }

        // One that was cancelled before it started never does
        if (native != nullptr && !native->finished) {
            if (native->started) {
                native->wake.notify_all();
            } else {
                native->started = true;
                std::thread(threadMain, native).detach();
            }
        }
    }
    return suspend;
}

s32 OSSuspendThread(OSThread* thread) {
    InterruptLock lock;

    const s32 suspend = thread->suspend++;

    // Another thread stops by itself, at its next safepoint
    if (tCurrent != nullptr && tCurrent->thread == thread) {
        monado::os::threadSafepoint();
    }
    return suspend;
}

void OSSleepThread(OSThreadQueue* queue) {
    NativeThread* native = currentNative();
    InterruptLock lock;

    native->thread->state = OS_THREAD_STATE_SLEEPING;
    enqueue(queue, native->thread);
    waitUntilRunnable(native);
}

void OSWakeupThread(OSThreadQueue* queue) {
    InterruptLock lock;

    while (OSThread* thread = queue->head) {
        dequeue(thread);
        thread->state = OS_THREAD_STATE_READY;
        if (NativeThread* native = findNative(thread)) {
            native->wake.notify_all();
        }
    }
}

BOOL OSSetThreadPriority(OSThread* thread, s32 prio) {
    if (prio < OS_PRIORITY_MIN || prio > OS_PRIORITY_MAX) {
        return FALSE;
    }

    InterruptLock lock;
    thread->base = prio;
    thread->priority = prio;

    if (thread->state == OS_THREAD_STATE_SLEEPING) {
        OSThreadQueue* queue = thread->queue;
        dequeue(thread);
        enqueue(queue, thread);
    }
    return TRUE;
}

s32 OSGetThreadPriority(OSThread* thread) { return thread->base; }

} // extern "C"
