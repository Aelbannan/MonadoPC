#ifndef MONADO_ARENA_HPP
#define MONADO_ARENA_HPP

// The console's memory as one block of host memory.
//
// An offset into the block is the console's physical address: MEM1 is at 0 and
// MEM2 at 0x10000000. Offsets therefore fit the 32-bit fields of the console's
// data, wherever the host puts the block. The hole between the two regions is
// reserved but not accessible.
//
// OSAddress.h defines OSCachedToPhysical / OSPhysicalToCached as inline
// functions, so they cannot be replaced at link time: on the PC they have to
// forward to the two C functions below.

#include <types.h>

#ifdef __cplusplus
extern "C" {
#endif

// Physical address of a pointer into the arena. NULL gives 0. A pointer that
// is not in the arena has no physical address: it is reported and gives 0.
u32 monadoCachedToPhysical(const void* ptr);

// Pointer to a physical address. 0 gives NULL, and so does an address outside
// of MEM1 and MEM2, which is also reported.
void* monadoPhysicalToCached(u32 addr);

// The 16 KB that stand in for the locked cache at 0xE0000000.
void* monadoLockedCacheBase(void);

#ifdef __cplusplus
}

namespace monado {
namespace arena {

constexpr u32 MEM1_SIZE = 128u * 1024 * 1024;
constexpr u32 MEM2_OFFSET = 0x10000000;
constexpr u32 MEM2_SIZE = 256u * 1024 * 1024;
constexpr u32 TOTAL_SIZE = MEM2_OFFSET + MEM2_SIZE;

// The console keeps the globals of its OS here. Because the space is reserved,
// offset 0 is never handed out and can mean NULL.
constexpr u32 MEM1_RESERVED = 0x4000;

// Start of the block. The first call allocates it.
u8* base();

// Whether the pointer is into MEM1 or MEM2.
bool contains(const void* ptr);

inline u32 toPhysical(const void* ptr) { return monadoCachedToPhysical(ptr); }

template <typename T = void>
inline T* toCached(u32 addr) {
    return static_cast<T*>(monadoPhysicalToCached(addr));
}

} // namespace arena
} // namespace monado
#endif

#endif
