#pragma once

#include <types.h>
#include <monado/endian.hpp>
#include <revolution/os/OSFastCast.h>

// Fast cast of s16 fixed-point numbers through GQR5, whose scale (fraction bits) the collision, LOD,
// map and walk code changes around its queries. Same form as the SDK's OSSetGQR6/7, which its
// header stops at.

#ifdef __MWERKS__

static inline void OSSetGQR5(register u32 type, register u32 scale) {
    register u32 val = ((scale << 8 | type) << 16) | ((scale << 8) | type);

    ASM (mtspr 0x395, val )
}

static inline f32 GQR5_S16ToF32(const s16* in) {
    return __OSs16tof32((s16*)in);
}

#else

// What a load through GQR5 multiplies by. Like the register, every thread has its own.
inline thread_local f32 gGQR5LoadScale = 1.0f;

// `scale` is the register's six-bit field: signed, -32 to 31. Only s16 is used.
static inline void OSSetGQR5(u32 type, u32 scale) {
    (void)type;
    int bits = (int)(scale & 0x3F);
    if (bits >= 32) {
        bits -= 64;
    }
    gGQR5LoadScale = std::ldexp(1.0f, -bits);
}

static inline f32 GQR5_S16ToF32(const s16* in) {
    return (f32)*in * gGQR5LoadScale;
}

// For a number in a file, which stays in big endian.
static inline f32 GQR5_S16ToF32(const monado::be_s16* in) {
    return (f32)in->get() * gGQR5LoadScale;
}

#endif
