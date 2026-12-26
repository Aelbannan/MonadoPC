#include <types.h>
#include "../sj/sj_crs.h"
#include "rna_crs.h"

void GCRNA_LockCs(void) { SJCRS_Lock(); }

void GCRNA_UnlockCs(void) { SJCRS_Unlock(); }
