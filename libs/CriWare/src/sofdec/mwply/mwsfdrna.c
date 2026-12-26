// Sound volume of the SFD output.
// libs/CriWare/src/sofdec/mwply/mwsfdrna.c

#include <types.h>
#include "mwsfd_types.h"
#include "../sfdcore/sfd/sfd_api.h"

void MWSFRNA_SetOutVol(MWSFDPLY* self, s32 vol) { SFD_SetOutVol(self->sfd, vol); }

s32 MWSFRNA_GetOutVol(MWSFDPLY* self) { return SFD_GetOutVol(self->sfd); }
