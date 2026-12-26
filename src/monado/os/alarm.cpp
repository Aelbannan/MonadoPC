// Alarms (OSAlarm.h). One thread stands in for the decrementer interrupt: it
// sleeps until the first alarm is due and calls the handler with interrupts
// disabled. After OSCancelAlarm returns, the handler is not running anymore.

#include "os_internal.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <thread>

using monado::os::InterruptLock;
using monado::os::interruptMutex;
using monado::os::TICKS_PER_SEC;

namespace {

// Protected by the interrupt lock
OSAlarmQueue sQueue; // sorted by the time the alarms are due
bool sThreadStarted;
bool sStopped;

// Never destroyed: the thread still uses it while the process exits.
std::condition_variable_any& queueChanged() {
    static std::condition_variable_any& cond = *new std::condition_variable_any;
    return cond;
}

// OSCreateAlarm does not clear the links, so they do not tell.
bool isQueued(const OSAlarm* alarm) {
    for (const OSAlarm* it = sQueue.head; it != nullptr; it = it->next) {
        if (it == alarm) {
            return true;
        }
    }
    return false;
}

void removeAlarm(OSAlarm* alarm) {
    (alarm->prev != nullptr ? alarm->prev->next : sQueue.head) = alarm->next;
    (alarm->next != nullptr ? alarm->next->prev : sQueue.tail) = alarm->prev;
    alarm->prev = nullptr;
    alarm->next = nullptr;
}

void insertAlarm(OSAlarm* alarm) {
    OSAlarm* next = sQueue.head;
    while (next != nullptr && next->end <= alarm->end) {
        next = next->next;
    }
    OSAlarm* prev = next != nullptr ? next->prev : sQueue.tail;

    alarm->prev = prev;
    alarm->next = next;
    (prev != nullptr ? prev->next : sQueue.head) = alarm;
    (next != nullptr ? next->prev : sQueue.tail) = alarm;
}

// The first time of a periodic alarm that is still ahead.
s64 nextPeriod(const OSAlarm* alarm) {
    const s64 now = OSGetTime();
    if (alarm->start >= now) {
        return alarm->start;
    }
    return alarm->start +
           ((now - alarm->start) / alarm->period + 1) * alarm->period;
}

void waitTicks(s64 ticks) {
    // In steps of a minute at most, so that the multiplication cannot overflow
    const s64 step = std::min(ticks, 60 * TICKS_PER_SEC);
    const s64 nsec = step * 8000 / (TICKS_PER_SEC / 125000) + 1;
    queueChanged().wait_for(interruptMutex(), std::chrono::nanoseconds(nsec));
}

void alarmMain() {
    static OSContext context;

    OSDisableInterrupts();
    while (!sStopped) {
        OSAlarm* alarm = sQueue.head;
        if (alarm == nullptr) {
            queueChanged().wait(interruptMutex());
            continue;
        }

        const s64 left = alarm->end - OSGetTime();
        if (left > 0) {
            waitTicks(left);
            continue;
        }

        OSAlarmHandler handler = alarm->handler;
        removeAlarm(alarm);
        if (alarm->period > 0) {
            alarm->end = nextPeriod(alarm);
            insertAlarm(alarm);
        } else {
            alarm->handler = nullptr;
        }

        // The handler may cancel, set or free the alarm
        if (handler != nullptr) {
            handler(alarm, &context);
        }

        // Let other threads in between two alarms
        OSEnableInterrupts();
        OSDisableInterrupts();
    }
    OSEnableInterrupts();
}

// The handlers must not run while the game's objects are being destroyed.
void stopAlarms() {
    InterruptLock lock;
    sStopped = true;
    queueChanged().notify_all();
}

void startAlarm(OSAlarm* alarm, OSAlarmHandler handler) {
    alarm->handler = handler;
    insertAlarm(alarm);

    if (!sThreadStarted) {
        sThreadStarted = true;
        std::atexit(stopAlarms);
        std::thread(alarmMain).detach();
    }
    queueChanged().notify_all();
}

} // namespace

extern "C" {

void OSCreateAlarm(OSAlarm* alarm) {
    alarm->handler = nullptr;
    alarm->tag = 0;
}

void OSSetAlarm(OSAlarm* alarm, s64 tick, OSAlarmHandler handler) {
    InterruptLock lock;
    OSCancelAlarm(alarm);

    alarm->period = 0;
    alarm->end = OSGetTime() + tick;
    startAlarm(alarm, handler);
}

// tick is the time of the first alarm, not a delay.
void OSSetPeriodicAlarm(OSAlarm* alarm, s64 tick, s64 period,
                        OSAlarmHandler handler) {
    InterruptLock lock;
    OSCancelAlarm(alarm);

    alarm->period = period;
    alarm->start = tick;
    alarm->end = period > 0 ? nextPeriod(alarm) : tick;
    startAlarm(alarm, handler);
}

void OSCancelAlarm(OSAlarm* alarm) {
    InterruptLock lock;
    if (isQueued(alarm)) {
        removeAlarm(alarm);
    }
    alarm->handler = nullptr;
}

void OSSetAlarmUserData(OSAlarm* alarm, void* userData) {
    alarm->userData = userData;
}

void* OSGetAlarmUserData(const OSAlarm* alarm) { return alarm->userData; }

} // extern "C"
