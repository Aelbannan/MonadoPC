/**
 * Compatibility macros and portable intrinsics for non-MWCC (PC/macOS/Linux/Android) builds.
 */

#ifndef COMPAT_H
#define COMPAT_H

#if defined(__MWERKS__)

// Keep inline assembly
#define ASM asm
#define ASM_VOLATILE asm volatile

// decltype
#define DECLTYPE(x) __decltype__(x)

// Place a symbol at a specific address
#define DECL_ADDRESS(addr) : addr

// Allow flexible arrays
#define FLEXIBLE_ARRAY(NAME) NAME[]

#else // Non-MWCC: Clang, GCC, MSVC (PC / macOS / Linux / Android)

#ifdef __cplusplus
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#else
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#endif

// C++17 removed the `register` storage class specifier.
#ifdef __cplusplus
#define register
#endif

#define ASM(...)
#define ASM_VOLATILE(...)

#ifdef __cplusplus
#define DECLTYPE(x) decltype(x)
#else
#define DECLTYPE(x) __typeof__(x)
#endif

#define DECL_ADDRESS(addr)
#define FLEXIBLE_ARRAY(NAME) NAME[]

#if !defined(_MSC_VER)
#define __declspec(...)
#endif

// Memory / allocation intrinsics
#if defined(_MSC_VER)
#include <malloc.h>
#include <intrin.h>
#define __alloca _alloca
#else
#define __alloca __builtin_alloca
#endif

#define __memclr(var, size) memset((var), 0, (size))

// Portable PowerPC math / bit intrinsics
static inline double __monado_fabs(double x) { return fabs(x); }
static inline float __monado_fabsf(float x) { return fabsf(x); }
static inline int __monado_abs(int x) { return abs(x); }
static inline long __monado_labs(long x) { return labs(x); }

static inline uint32_t __monado_cntlzw(uint32_t x) {
    if (x == 0) return 32;
#if defined(_MSC_VER)
    unsigned long idx;
    _BitScanReverse(&idx, x);
    return 31u - (uint32_t)idx;
#else
    return (uint32_t)__builtin_clz(x);
#endif
}

static inline double __monado_fsel(double a, double b, double c) {
    return a >= 0.0 ? b : c;
}

static inline double __monado_frsqrte(double x) {
    return 1.0 / sqrt(x);
}

static inline float __monado_fres(float x) {
    return 1.0f / x;
}

static inline uint32_t __monado_rotl32(uint32_t v, unsigned int sh) {
    sh &= 31u;
    return sh == 0 ? v : ((v << sh) | (v >> (32u - sh)));
}

static inline uint32_t __monado_ppc_mask(unsigned int mb, unsigned int me) {
    uint32_t m1 = 0xFFFFFFFFu >> mb;
    uint32_t m2 = 0xFFFFFFFFu << (31u - me);
    return (mb <= me) ? (m1 & m2) : (m1 | m2);
}

static inline uint32_t __monado_rlwinm(uint32_t v, unsigned int sh, unsigned int mb, unsigned int me) {
    return __monado_rotl32(v, sh) & __monado_ppc_mask(mb, me);
}

static inline uint32_t __monado_rlwimi(uint32_t dst, uint32_t src, unsigned int sh, unsigned int mb, unsigned int me) {
    uint32_t mask = __monado_ppc_mask(mb, me);
    return (dst & ~mask) | (__monado_rotl32(src, sh) & mask);
}

static inline uint16_t __monado_bswap16(uint16_t x) {
#if defined(_MSC_VER)
    return _byteswap_ushort(x);
#else
    return __builtin_bswap16(x);
#endif
}

static inline uint32_t __monado_bswap32(uint32_t x) {
#if defined(_MSC_VER)
    return _byteswap_ulong(x);
#else
    return __builtin_bswap32(x);
#endif
}

static inline uint16_t __monado_lhbrx(const void* base, intptr_t offset) {
    uint16_t v;
    memcpy(&v, (const uint8_t*)base + offset, sizeof(v));
    return __monado_bswap16(v);
}

static inline uint32_t __monado_lwbrx(const void* base, intptr_t offset) {
    uint32_t v;
    memcpy(&v, (const uint8_t*)base + offset, sizeof(v));
    return __monado_bswap32(v);
}

static inline void __monado_sthbrx(uint16_t val, void* base, intptr_t offset) {
    uint16_t v = __monado_bswap16(val);
    memcpy((uint8_t*)base + offset, &v, sizeof(v));
}

static inline void __monado_stwbrx(uint32_t val, void* base, intptr_t offset) {
    uint32_t v = __monado_bswap32(val);
    memcpy((uint8_t*)base + offset, &v, sizeof(v));
}

static inline void __monado_dcbz(void* base, intptr_t offset) {
    memset((uint8_t*)base + offset, 0, 32);
}

#define __abs(x) __monado_abs(x)
#define __labs(x) __monado_labs(x)
#define __fabs(x) __monado_fabs(x)
#define __fabsf(x) __monado_fabsf(x)
#define __fnabs(x) (-__monado_fabs(x))
#define __fnabsf(x) (-__monado_fabsf(x))
#define __cntlzw(x) __monado_cntlzw(x)
#define __fsel(a, b, c) __monado_fsel((a), (b), (c))
#define __frsqrte(x) __monado_frsqrte(x)
#define __fres(x) __monado_fres(x)
#define __fmadd(a, b, c) ((a) * (b) + (c))
#define __fmadds(a, b, c) ((float)((a) * (b) + (c)))
#define __fmsub(a, b, c) ((a) * (b) - (c))
#define __fmsubs(a, b, c) ((float)((a) * (b) - (c)))
#define __fnmadd(a, b, c) (-((a) * (b) + (c)))
#define __fnmadds(a, b, c) ((float)(-((a) * (b) + (c))))
#define __fnmsub(a, b, c) (-((a) * (b) - (c)))
#define __fnmsubs(a, b, c) ((float)(-((a) * (b) - (c))))
#define __rlwinm(v, sh, mb, me) __monado_rlwinm((v), (sh), (mb), (me))
#define __rlwimi(dst, src, sh, mb, me) __monado_rlwimi((dst), (src), (sh), (mb), (me))
#define __rlwnm(v, sh, mb, me) __monado_rlwinm((v), (sh), (mb), (me))
#define __lhbrx(base, off) __monado_lhbrx((base), (off))
#define __lwbrx(base, off) __monado_lwbrx((base), (off))
#define __sthbrx(val, base, off) __monado_sthbrx((val), (base), (off))
#define __stwbrx(val, base, off) __monado_stwbrx((val), (base), (off))
#define __dcbf(base, off) ((void)(base), (void)(off))
#define __dcbst(base, off) ((void)(base), (void)(off))
#define __dcbt(base, off) ((void)(base), (void)(off))
#define __dcbtst(base, off) ((void)(base), (void)(off))
#define __dcbz(base, off) __monado_dcbz((base), (off))
#define __sync() ((void)0)
#define __isync() ((void)0)
#define __eieio() ((void)0)
#define __strcpy(dst, src) strcpy((dst), (src))

#endif // __MWERKS__

#endif // COMPAT_H
