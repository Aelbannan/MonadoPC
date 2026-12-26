// Mutexes (OSMutex.h). They are recursive and know the thread that owns them.
// The owner does not inherit the priority of the threads that wait: priorities
// do not decide which native thread runs.

#include "os_internal.hpp"

using monado::os::InterruptLock;

namespace {

void acquire(OSMutex* mutex, OSThread* thread) {
    mutex->thread = thread;
    mutex->lock = 1;

    OSMutexQueue& owned = thread->mutexQueue;
    mutex->prev = owned.tail;
    mutex->next = nullptr;
    (owned.tail != nullptr ? owned.tail->next : owned.head) = mutex;
    owned.tail = mutex;
}

void release(OSMutex* mutex) {
    OSMutexQueue& owned = mutex->thread->mutexQueue;
    (mutex->prev != nullptr ? mutex->prev->next : owned.head) = mutex->next;
    (mutex->next != nullptr ? mutex->next->prev : owned.tail) = mutex->prev;

    mutex->thread = nullptr;
    mutex->lock = 0;
    OSWakeupThread(&mutex->queue);
}

} // namespace

extern "C" {

void OSInitMutex(OSMutex* mutex) {
    OSInitThreadQueue(&mutex->queue);
    mutex->thread = nullptr;
    mutex->lock = 0;
}

BOOL OSTryLockMutex(OSMutex* mutex) {
    OSThread* thread = OSGetCurrentThread();
    InterruptLock lock;

    if (mutex->thread == nullptr) {
        acquire(mutex, thread);
        return TRUE;
    }
    if (mutex->thread == thread) {
        mutex->lock++;
        return TRUE;
    }
    return FALSE;
}

void OSLockMutex(OSMutex* mutex) {
    OSThread* thread = OSGetCurrentThread();
    InterruptLock lock;

    while (!OSTryLockMutex(mutex)) {
        thread->mutex = mutex;
        OSSleepThread(&mutex->queue);
        thread->mutex = nullptr;
    }
}

void OSUnlockMutex(OSMutex* mutex) {
    OSThread* thread = OSGetCurrentThread();
    InterruptLock lock;

    if (mutex->thread == thread && --mutex->lock == 0) {
        release(mutex);
    }
}

void __OSUnlockAllMutex(OSThread* thread) {
    InterruptLock lock;

    while (thread->mutexQueue.head != nullptr) {
        release(thread->mutexQueue.head);
    }
}

} // extern "C"
