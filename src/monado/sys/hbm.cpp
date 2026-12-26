// HBM (Home Button Menu): the PC port has no such menu, so these do nothing.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/HBM.h>

extern "C" {

void HBMCreate(const HBMDataInfo*) {}
void HBMDelete() {}
void HBMInit() {}

// Reports "HOME pressed again", which closes the menu at once.
// HBM_SELECT_NULL would mean "still open": CLibHbmControl would then keep the
// game paused forever behind a menu that is never drawn.
HBMSelectBtnNum HBMCalc(const HBMControllerData*) { return HBM_SELECT_HOMEBTN; }

void HBMDraw() {}

void HBMCreateSound(void*, void*, u32) {}
void HBMDeleteSound() {}
void HBMUpdateSound() {}

void HBMSetAdjustFlag(BOOL) {}

} // extern "C"
