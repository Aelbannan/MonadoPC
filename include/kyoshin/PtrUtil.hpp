#pragma once

#include <types.h>

// Address of a temporary, for a call that takes a pointer: `f(tempPtr(CVec3(...)))`. MWCC accepts `&CVec3(...)`,
// standard C++ does not. The temporary lives until the end of the full expression, so do not store the result.
template <typename T>
inline T* tempPtr(const T& value) {
    return const_cast<T*>(&value);
}

// Whether a pointer is aligned and can be an address of an object. On the Wii that is a range check against main
// memory (MEM1 and MEM2). Other hosts have no fixed range, there only null and the never mapped low pages are refused.
inline bool isObjectAddress(const void* p) {
    uintptr_t address = reinterpret_cast<uintptr_t>(p);
#ifdef __MWERKS__
    return (address & 3) == 0 && address >= 0x80000000u && address < 0x93800000u;
#else
    return (address & 3) == 0 && address >= 0x1000u;
#endif
}
