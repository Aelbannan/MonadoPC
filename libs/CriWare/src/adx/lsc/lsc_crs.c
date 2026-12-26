// Link stream controller: critical sections.
// libs/CriWare/src/adx/lsc/lsc_crs.c

#include <types.h>
#include "lsc.h"
#include "../svm/svm.h"

/* svm.c */

void LSC_Enter(void) {}

void LSC_Leave(void) {}

void LSC_LockCrs(s32* crs) { SVM_Lock(); }

void LSC_UnlockCrs(s32* crs) { SVM_Unlock(); }
