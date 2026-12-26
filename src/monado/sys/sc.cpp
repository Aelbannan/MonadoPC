// SC (Wii system configuration): fixed settings of a wide-screen, progressive,
// 60 Hz, stereo console set to English.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/SC.h>

extern "C" {

void SCInit(void) {}

u32 SCCheckStatus(void) { return SC_STATUS_OK; }

u8 SCGetLanguage(void) { return SC_LANG_EN; }

u8 SCGetAspectRatio(void) { return SC_ASPECT_WIDE; }

u8 SCGetProgressiveMode(void) { return SC_PROGRESSIVE; }

u8 SCGetEuRgb60Mode(void) { return SC_EURGB_60_HZ; }

u8 SCGetSoundMode(void) { return SC_SND_STEREO; }

} // extern "C"
