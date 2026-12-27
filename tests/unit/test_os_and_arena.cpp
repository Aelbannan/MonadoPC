// The console's memory (src/monado/os/arena.cpp) and its threads (src/monado/os/thread.cpp).

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include "monado/arena.hpp"
#include "test_support.hpp"

#include <revolution/OS.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

namespace arena = monado::arena;

namespace {

// The arena --------------------------------------------------------------------------------------

void* at(uintptr_t offset) { return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(arena::base()) + offset); }

void testArena() {
    const u32 mem1 = arena::MEM1_SIZE;
    const u32 mem2 = arena::MEM2_OFFSET;
    const u32 total = arena::TOTAL_SIZE;

    CHECK(monadoCachedToPhysical(nullptr) == 0);
    CHECK(monadoPhysicalToCached(0) == nullptr);

    // Inside, up to the first and the last byte of each region
    for (const u32 offset : {1u, arena::MEM1_RESERVED, 0x123457u, mem1 - 1, mem2, mem2 + 1, mem2 + 0x7654321u, total - 1}) {
        const std::string note = std::to_string(offset);
        CHECK_NOTE(monadoCachedToPhysical(at(offset)) == offset, note);
        CHECK_NOTE(monadoPhysicalToCached(offset) == at(offset), note);
        CHECK_NOTE(arena::contains(at(offset)), note);
    }
    CHECK(monadoCachedToPhysical(at(0)) == 0);

    // The end of a region is the end of a range, but there is nothing to read
    for (const u32 offset : {mem1, total}) {
        const std::string note = std::to_string(offset);
        CHECK_NOTE(monadoCachedToPhysical(at(offset)) == offset, note);
        CHECK_NOTE(monadoPhysicalToCached(offset) == nullptr, note);
        CHECK_NOTE(!arena::contains(at(offset)), note);
    }

    // The hole and what is around the block
    int local = 0;
    for (void* outside : {at(mem1 + 1), at(mem2 - 1), at(uintptr_t{total} + 1), at(~uintptr_t{0}),
                          static_cast<void*>(&local)}) {
        CHECK(monadoCachedToPhysical(outside) == 0);
        CHECK(!arena::contains(outside));
    }
    for (const u32 address : {mem1 + 1, mem2 - 1, total + 1, 0x80000000u, 0xFFFFFFFFu}) {
        CHECK_NOTE(monadoPhysicalToCached(address) == nullptr, std::to_string(address));
    }

    // The memory is there, and the SDK's functions lead to it
    for (const u32 offset : {arena::MEM1_RESERVED, mem1 - 1, mem2, total - 1}) {
        volatile u8* byte = static_cast<u8*>(OSPhysicalToCached(offset));
        CHECK(*byte == 0);
        *byte = 0x5A;
        CHECK(*static_cast<u8*>(at(offset)) == 0x5A);
        *byte = 0;
        CHECK(OSCachedToPhysical(at(offset)) == reinterpret_cast<void*>(uintptr_t{offset}));
    }
    CHECK(OSGetMEM1ArenaLo() == at(arena::MEM1_RESERVED));
    CHECK(OSGetMEM1ArenaHi() == at(mem1));
    CHECK(OSGetMEM2ArenaLo() == at(mem2));
    CHECK(OSGetMEM2ArenaHi() == at(total));
}

// Threads ----------------------------------------------------------------------------------------

const uintptr_t WIDE = static_cast<uintptr_t>(0x123456789ABCDEF0ull);
const uintptr_t CANCELLED = ~uintptr_t{0};

template <typename Condition> bool waitFor(const Condition& condition) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

// A thread with its stack, and what the functions below tell about it. Lives until the process ends, because the
// native thread can still be running when OSJoinThread returns.
struct Thread {
    OSThread thread;
    alignas(32) u8 stack[0x1000];
    OSThreadQueue queue;
    OSMutex mutex;
    std::atomic<int> started{0};
    std::atomic<int> unwound{0};
    std::atomic<int> returned{0};

    static Thread& create(OSThreadFunc func, u16 flags = 0) {
        static std::unique_ptr<Thread> all[16];
        static size_t count = 0;
        if (count == std::size(all)) {
            std::abort();
        }
        Thread& self = *(all[count++] = std::make_unique<Thread>());
        OSInitThreadQueue(&self.queue);
        OSInitMutex(&self.mutex);
        CHECK(OSCreateThread(&self.thread, func, &self, self.stack + sizeof(self.stack), sizeof(self.stack), 16, flags));
        return self;
    }

    bool isSleeping() {
        const BOOL enabled = OSDisableInterrupts();
        const bool result = thread.state == OS_THREAD_STATE_SLEEPING;
        OSRestoreInterrupts(enabled);
        return result;
    }

    uintptr_t join() {
        void* value = nullptr;
        CHECK(OSJoinThread(&thread, &value));
        return reinterpret_cast<uintptr_t>(value);
    }
};

struct CountUnwound {
    Thread& thread;
    ~CountUnwound() { thread.unwound++; }
};

struct LockMutex {
    OSMutex& mutex;
    explicit LockMutex(OSMutex& m) : mutex(m) { OSLockMutex(&mutex); }
    ~LockMutex() { OSUnlockMutex(&mutex); }
};

void* returnWide(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    self.started++;
    CHECK(OSGetCurrentThread() == &self.thread);
    return reinterpret_cast<void*>(WIDE);
}

void exitDeep(Thread& self, int depth) {
    CountUnwound count{self};
    if (depth > 0) {
        exitDeep(self, depth - 1);
    } else {
        // The SDK of this project declares the exit value as an OSThread*
        OSExitThread(reinterpret_cast<OSThread*>(WIDE));
    }
    self.returned++;
}

void* exitInside(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    exitDeep(self, 4);
    self.returned++;
    return nullptr;
}

void* cancelSelf(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    CountUnwound count{self};
    OSCancelThread(&self.thread);
    self.returned++;
    return nullptr;
}

void* sleepWithMutex(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    CountUnwound count{self};
    LockMutex lock(self.mutex);
    self.started++;
    OSSleepThread(&self.queue);
    self.returned++;
    return reinterpret_cast<void*>(WIDE);
}

void* spin(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    CountUnwound count{self};
    self.started++;
    for (;;) {
        OSYieldThread();
    }
}

// Like the safe thread of the ADX library
void* sleepOften(void* arg) {
    Thread& self = *static_cast<Thread*>(arg);
    CountUnwound count{self};
    for (;;) {
        self.started++;
        OSSleepTicks(OS_MSEC_TO_TICKS(1));
    }
}

void testSleepTicks() {
    using clock = std::chrono::steady_clock;
    auto start = clock::now();
    OSSleepTicks(OS_MSEC_TO_TICKS(20));
    CHECK(clock::now() - start >= std::chrono::milliseconds(19));
    start = clock::now();
    OSSleepTicks(0);
    OSSleepTicks(-OS_SEC_TO_TICKS(s64{60}));
    CHECK(clock::now() - start < std::chrono::seconds(30));

    Thread& self = Thread::create(sleepOften);
    OSResumeThread(&self.thread);
    CHECK(waitFor([&] { return self.started >= 3; }));
    OSSuspendThread(&self.thread);
    // Several sleeps later it stands still
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const int count = self.started;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(self.started == count);
    OSResumeThread(&self.thread);
    CHECK(waitFor([&] { return self.started > count; }));
    OSCancelThread(&self.thread);
    CHECK(self.join() == CANCELLED);
    CHECK(waitFor([&] { return self.unwound == 1; }));
}

void testJoin() {
    // One that has ended before the join, and one that most likely has not
    Thread& early = Thread::create(returnWide);
    CHECK(early.started == 0); // it starts suspended
    CHECK(*early.thread.stackEnd == OS_THREAD_STACK_MAGIC);
    CHECK(!OSIsThreadTerminated(&early.thread));
    CHECK(OSResumeThread(&early.thread) == 1);
    CHECK(waitFor([&] { return OSIsThreadTerminated(&early.thread) != FALSE; }));
    CHECK(early.join() == WIDE); // all 64 bits
    CHECK(early.started == 1);
    CHECK(!OSJoinThread(&early.thread, nullptr)); // only once

    Thread& late = Thread::create(sleepWithMutex);
    OSResumeThread(&late.thread);
    CHECK(waitFor([&] { return late.isSleeping(); }));
    std::thread waker([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        OSWakeupThread(&late.queue);
    });
    CHECK(late.join() == WIDE);
    waker.join();
    CHECK(late.returned == 1);

    Thread& detached = Thread::create(returnWide, OS_THREAD_DETACHED);
    OSResumeThread(&detached.thread);
    CHECK(waitFor([&] { return OSIsThreadTerminated(&detached.thread) != FALSE; }));
    void* value = &value;
    CHECK(!OSJoinThread(&detached.thread, &value));
    CHECK(value == &value);

    OSThread thread;
    u8 stack[64];
    CHECK(!OSCreateThread(&thread, returnWide, nullptr, stack + sizeof(stack), sizeof(stack), OS_PRIORITY_MAX + 1, 0));
    CHECK(!OSCreateThread(&thread, returnWide, nullptr, stack + sizeof(stack), sizeof(stack), OS_PRIORITY_MIN - 1, 0));
}

void testExit() {
    Thread& thread = Thread::create(exitInside);
    OSResumeThread(&thread.thread);
    CHECK(thread.join() == WIDE);
    CHECK(waitFor([&] { return thread.unwound == 5; })); // the destructors of every frame
    CHECK(thread.returned == 0);
}

void testCancel() {
    Thread& self = Thread::create(cancelSelf);
    OSResumeThread(&self.thread);
    CHECK(self.join() == CANCELLED);
    CHECK(waitFor([&] { return self.unwound == 1; }));
    CHECK(self.returned == 0);

    Thread& sleeping = Thread::create(sleepWithMutex);
    OSResumeThread(&sleeping.thread);
    CHECK(waitFor([&] { return sleeping.isSleeping(); }));
    CHECK(!OSTryLockMutex(&sleeping.mutex));
    OSCancelThread(&sleeping.thread);
    CHECK(sleeping.queue.head == nullptr);
    CHECK(sleeping.join() == CANCELLED);
    CHECK(waitFor([&] { return sleeping.unwound == 1; }));
    CHECK(sleeping.returned == 0);
    CHECK(OSTryLockMutex(&sleeping.mutex)); // it no longer belongs to the thread
    OSUnlockMutex(&sleeping.mutex);

    Thread& running = Thread::create(spin);
    OSResumeThread(&running.thread);
    CHECK(waitFor([&] { return running.started == 1; }));
    OSCancelThread(&running.thread);
    CHECK(running.join() == CANCELLED);
    CHECK(waitFor([&] { return running.unwound == 1; }));

    // Before it ever ran
    Thread& unborn = Thread::create(returnWide);
    OSCancelThread(&unborn.thread);
    OSResumeThread(&unborn.thread);
    CHECK(unborn.join() == CANCELLED);
    CHECK(unborn.started == 0);

    // No thread has taken the interrupt lock with it: this one would wait for ever
    CHECK(OSDisableInterrupts());
    CHECK(!OSEnableInterrupts());
    Thread& after = Thread::create(returnWide);
    OSResumeThread(&after.thread);
    CHECK(after.join() == WIDE);
}

} // namespace

int main() {
    static_assert(sizeof(void*) == 8, "the exit values of the tests have 64 bits");
    testArena();
    testJoin();
    testExit();
    testCancel();
    testSleepTicks();
    return test::finish("test_os_and_arena");
}
