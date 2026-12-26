// The effects of AXFX (AXFX.h) that the SDK sources in this repository have.
// They are plain C and run unchanged. axfx_extra.cpp has the others.

#include <types.h>

#include <revolution/AX.h>
#include <revolution/AXFX.h>
#include <revolution/OS.h>

#include <math.h>
#include <string.h>

// Each file has static functions of the same names, so each gets a namespace.
// The functions of the library are extern "C" and stay global.
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXLfoTable.c"
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXSrcCoef.c"
}

namespace chorus {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXChorusExp.c"
}
} // namespace chorus

namespace chorus_dpl2 {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXChorusExpDpl2.c"
}
} // namespace chorus_dpl2

namespace delay {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXDelayExp.c"
}
} // namespace delay

namespace delay_dpl2 {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXDelayExpDpl2.c"
}
} // namespace delay_dpl2

namespace reverb_std {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXReverbStdExp.c"
}
} // namespace reverb_std

namespace reverb_std_dpl2 {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXReverbStdExpDpl2.c"
}
} // namespace reverb_std_dpl2

namespace reverb_hi_exp {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXReverbHiExp.c"
}
} // namespace reverb_hi_exp

namespace reverb_hi {
extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/axfx/AXFXReverbHi.c"
}
} // namespace reverb_hi
