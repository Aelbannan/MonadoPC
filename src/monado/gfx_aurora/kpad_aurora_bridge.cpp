// The KPAD functions that Aurora lacks, on top of its KPADInit, KPADRead and
// WPADSetConnectCallback. The rest of KPAD, WPAD and PAD comes from Aurora.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/KPAD.h>
#include <revolution/WPAD.h>

#include "aurora_host.hpp"

#include <cstring>

namespace host = monado::aurora_host;

namespace {

// KPADReadEx results without a name in KPAD.h
constexpr s32 kReadNoData = -1;
constexpr s32 kReadNoController = -2;

// The newest sample of each channel; dev_type is only valid with the flag.
KPADStatus s_lastSamples[WPAD_MAX_CONTROLLERS];
bool s_hasLastSample[WPAD_MAX_CONTROLLERS];

} // namespace

extern "C" {

// The buffer is for raw samples, which the game does not look at.
void KPADInitEx(KPADUnifiedWpadStatus*, u32) {
    host::initPads();
}

KPADConnectCallback KPADSetConnectCallback(s32 chan, KPADConnectCallback callback) {
    return WPADSetConnectCallback(chan, callback);
}

// Aiming mode only limits what the sensor bar camera reports.
void KPADEnableAimingMode(s32) {}

s32 KPADReadEx(s32 chan, KPADStatus* samples, s32 count, KPADResult* result) {
    s32 read = 0;
    s32 error = WPAD_ERR_OK;

    if (!host::isPadConnected(chan)) {
        error = kReadNoController;
        if (chan >= 0 && chan < WPAD_MAX_CONTROLLERS) {
            s_hasLastSample[chan] = false;
        }
    } else {
        if (samples != nullptr && count > 0) {
            read = host::readPad(chan, samples, sizeof(*samples), count);
            // Samples come 200 times a second. If the game is faster than that, it would keep
            // the buttons of its last frame as newly pressed: repeat the last sample instead,
            // without its presses and releases, which the game has already seen.
            if (read > 0) {
                s_lastSamples[chan] = samples[0];
                s_hasLastSample[chan] = true;
            } else if (s_hasLastSample[chan]) {
                samples[0] = s_lastSamples[chan];
                samples[0].trig = 0;
                samples[0].release = 0;
                if (samples[0].dev_type == WPAD_DEV_CLASSIC) {
                    samples[0].ex_status.cl.trig = 0;
                    samples[0].ex_status.cl.release = 0;
                }
                read = 1;
            }
            // PC version: apply live physical R3/L3 bits after s_lastSamples repeat so s_lastSamples stays clean
            // and other held inputs are never wiped on 0-sample frames.
            if (read > 0) {
                const uint32_t extraHold = (host::isPhysicalR3Held(chan) ? 0x00010000u : 0u) |
                                           (host::isPhysicalL3Held(chan) ? 0x00020000u : 0u);
                if (extraHold != 0u) {
                    for (s32 i = 0; i < read; i++) {
                        samples[i].hold |= extraHold;
                    }
                }
            }
        }
        if (read == 0) {
            error = kReadNoData;
        }
    }

    if (result != nullptr) {
        // The enum only names 0, so a cast could not represent the errors
        static_assert(sizeof(*result) == sizeof(error));
        std::memcpy(result, &error, sizeof(error));
    }
    return read;
}

} // extern "C"
