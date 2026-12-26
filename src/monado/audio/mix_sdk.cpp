// MIX (MIX.h) is plain C on top of AX. The code of the SDK runs unchanged.

#include "ax_internal.hpp"

#include <revolution/MIX.h>
#include <revolution/OS.h>
#include <revolution/mix/MIXInternal.h>

#include <string.h>

// The tables hold negative numbers in unsigned hexadecimal, which C allows.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wc++11-narrowing"
#elif defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wnarrowing"
#endif

extern "C" {
#include "../../../libs/RVL_SDK/src/revolution/mix/mix.c"
#include "../../../libs/RVL_SDK/src/revolution/mix/remote.c"
}
