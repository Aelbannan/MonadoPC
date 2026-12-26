#ifndef CRIWARE_SOFDEC_UTY_H
#define CRIWARE_SOFDEC_UTY_H

#include <types.h>

/* Small functions all Sofdec libraries use */

/* memcpyd.c, memsetd.c: num counts words */
void UTY_MemcpyDword(volatile void* dst, const volatile void* src, u32 num);
void UTY_MemsetDword(void* dst, u32 val, u32 num);

/* mcp_not.c */
void MEM_Copy(void* dst, const void* src, u32 size);

/* Words of the stream and of pictures are big-endian. On the console that is a
 * plain access; the host versions give the same result for any byte order. */
#ifdef __MWERKS__
#define UTY_GetBe32(p)      (*(p))
#define UTY_PutBe32(p, val) (*(p) = (val))
#else
static inline u32 UTY_GetBe32(const u32* p) {
    const u8* b = (const u8*)p;
    return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
}
static inline void UTY_PutBe32(u32* p, u32 val) {
    u8* b = (u8*)p;
    b[0] = (u8)(val >> 24);
    b[1] = (u8)(val >> 16);
    b[2] = (u8)(val >> 8);
    b[3] = (u8)val;
}
#endif

/* cmptime.c, muldiv.c, muldivr.c */
s32 UTY_CmpTime(s32 time1, s32 unit1, s32 time2, s32 unit2);
s32 UTY_MulDiv(s32 a, s32 b, s32 c);           /* a * b / c */
s64 UTY_MulDivRound64(s64 a, s64 b, s64 c);    /* rounded */

/* uty_tmr.c */
void UTY_InitTmr(s32 ch);
void UTY_FinishTmr(void);
u64 UTY_GetTmr(void);                          /* 0 if the timer does not run */
u64 UTY_GetTmrUnit(void);                      /* ticks in a second */
s32 UTY_IsTmrVoid(void);

#endif
