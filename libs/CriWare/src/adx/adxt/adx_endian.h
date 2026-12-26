#ifndef CRIWARE_ADX_ENDIAN_H
#define CRIWARE_ADX_ENDIAN_H

#include <types.h>

/* Readers for fields of sound files.  They give the same value on every host
 * and take any address.  ADX, AIFF and SPSD files are big-endian, WAV files are
 * little-endian. */

static inline u16 ADX_GetBe16(const void* ptr) {
    const u8* p = (const u8*)ptr;
    return (u16)((p[0] << 8) | p[1]);
}

static inline u32 ADX_GetBe32(const void* ptr) {
    const u8* p = (const u8*)ptr;
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static inline u16 ADX_GetLe16(const void* ptr) {
    const u8* p = (const u8*)ptr;
    return (u16)(p[0] | (p[1] << 8));
}

static inline u32 ADX_GetLe32(const void* ptr) {
    const u8* p = (const u8*)ptr;
    return p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

#endif
