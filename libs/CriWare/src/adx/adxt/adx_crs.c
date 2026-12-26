// adx_crs.c - critical section of the ADXT library

#include <types.h>
#include "../svm/svm.h"

s32 adxcrs_lvl = 0; /* name from the JP map */
volatile s32 adxcrs_init_count = 0;

void ADXCRS_Init(void) {
    ++adxcrs_init_count;
    if (adxcrs_init_count == 1) {
        adxcrs_lvl = 0;
    }
}

void ADXCRS_Finish(void) {
    --adxcrs_init_count;
    if (adxcrs_init_count == 0) {
        adxcrs_lvl = 0;
    }
}

void ADXCRS_Lock(void) {
    SVM_Lock();
}

void ADXCRS_Unlock(void) {
    SVM_Unlock();
}

#ifdef TARGET_PC
/* On the console the servers run to their end at a higher priority, so a function of the library never meets one that
 * is half done. Host threads run side by side: the functions have to take the lock. It may be taken more than once. */
void ADXCRS_Enter() { SVM_Lock(); }

void ADXCRS_Leave() { SVM_Unlock(); }
#else
void ADXCRS_Enter() {}

void ADXCRS_Leave() {}
#endif
