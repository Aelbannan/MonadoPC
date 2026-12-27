#include "sj_crs.h"
#include <revolution/os/OSInterrupt.h>

volatile int sjcrs_lvl = 0;
int sjcrs_msk = 0;
volatile int sj_init_count[2] = {0};

void SJCRS_Init(void){
    sj_init_count[0]++;
    if (sj_init_count[0] == 1){
        sjcrs_lvl = 0;
    }
}

void SJCRS_Finish(void){
    sj_init_count[0]--;
    if (sj_init_count[0] == 0){
        sjcrs_lvl = 0;
    }
}

void SJCRS_Lock(void){
#ifdef __MWERKS__
    if (!sjcrs_lvl){
        sjcrs_msk = OSDisableInterrupts();
    }
    sjcrs_lvl++;
#else
    BOOL msk = OSDisableInterrupts();
    if (sjcrs_lvl == 0) {
        sjcrs_msk = msk;
    }
    sjcrs_lvl++;
#endif
}

void SJCRS_Unlock(void){
#ifdef __MWERKS__
    sjcrs_lvl--;
    if (!sjcrs_lvl){
        OSRestoreInterrupts(sjcrs_msk);
    }
#else
    if (sjcrs_lvl > 0) {
        sjcrs_lvl--;
        if (sjcrs_lvl == 0) {
            OSRestoreInterrupts(sjcrs_msk);
        }
    }
#endif
}
