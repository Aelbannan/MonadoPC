// The caches (OSCache.h) and the CPU (PPCArch.h). The caches of the host are
// coherent, so only the functions that also move data do anything.

// Before the SDK, which includes it inside of extern "C"
#include <types.h>

#include <revolution/BASE.h>
#include <revolution/OS.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr u32 BLOCK_SIZE = 32;

// The register for the length holds 7 bits, and 0 stands for 128.
size_t blockBytes(u32 blocks) {
    return static_cast<size_t>(blocks != 0 ? blocks : 128) * BLOCK_SIZE;
}

} // namespace

extern "C" {

void DCInvalidateRange(const void*, u32) {}
void DCFlushRange(const void*, u32) {}
void DCStoreRange(const void*, u32) {}
void DCFlushRangeNoSync(const void*, u32) {}
void DCStoreRangeNoSync(const void*, u32) {}

void DCZeroRange(const void* buf, u32 len) {
    std::memset(const_cast<void*>(buf), 0, len);
}

void LCEnable(void) {}
void LCDisable(void) {}

void LCLoadBlocks(void* dst, const void* src, u32 blocks) {
    std::memcpy(dst, src, blockBytes(blocks));
}

void LCStoreBlocks(void* dst, const void* src, u32 blocks) {
    std::memcpy(dst, src, blockBytes(blocks));
}

// Returns the number of transfers, of up to 128 blocks each.
u32 LCStoreData(void* dst, const void* src, u32 len) {
    std::memcpy(dst, src, len);
    const u32 blocks = (len + BLOCK_SIZE - 1) / BLOCK_SIZE;
    return (blocks + 127) / 128;
}

// The transfers above are done when they return.
u32 LCQueueLength(void) { return 0; }
void LCQueueWait(u32) {}

void PPCSync(void) { std::atomic_thread_fence(std::memory_order_seq_cst); }

// The console hangs here. The PC stops, so that a debugger or a crash report
// shows where.
void PPCHalt(void) {
    std::fflush(nullptr);
    std::abort();
}

} // extern "C"
