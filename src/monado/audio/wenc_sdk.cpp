// WENC (WENC.h), the encoder for the speaker of the Wii Remote, is plain C. The
// code of the SDK runs unchanged.

#include <types.h>

#include <revolution/WENC.h>

#include <stdlib.h>
#include <string.h>

extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/wenc/wenc.c"
}
