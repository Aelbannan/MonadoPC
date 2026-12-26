// Headless WPAD / KPAD / PAD: one idle Classic Controller on channel 0.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/KPAD.h>
#include <revolution/PAD.h>
#include <revolution/WPAD.h>

#include <atomic>
#include <cstring>

namespace {

struct Channel {
    std::atomic<bool> connected{false};
    // The connect callback still has to be told about `connected`
    std::atomic<bool> notifyPending{false};
    std::atomic<KPADConnectCallback> connectCallback{nullptr};
    std::atomic<WPADExtensionCallback> extensionCallback{nullptr};
};

std::atomic<bool> s_initialized{false};
Channel s_channels[WPAD_MAX_CONTROLLERS];

// KPADReadEx results without a name in KPAD.h
constexpr s32 kReadNoData = -1;
constexpr s32 kReadNoController = -2;
constexpr s32 kReadNotInitialized = -5;

Channel* getChannel(s32 chan) {
    return chan >= 0 && chan < WPAD_MAX_CONTROLLERS ? &s_channels[chan] : nullptr;
}

s32 getError(s32 chan) {
    const Channel* c = getChannel(chan);
    return c != nullptr && c->connected ? WPAD_ERR_OK : WPAD_ERR_NO_CONTROLLER;
}

s32 finishCommand(s32 chan, WPADCallback callback) {
    const s32 error = getError(chan);
    if (callback != nullptr) {
        callback(chan, error);
    }
    return error;
}

} // namespace

extern "C" {

// ---------------------------------------------------------------------------
// WPAD
// ---------------------------------------------------------------------------

void WPADRegisterAllocator(WPADAllocFunc, WPADFreeFunc) {}

// Set up as soon as KPADInitEx has run: CPadManager::initialize spins on this.
WPADLibStatus WPADGetStatus(void) {
    return s_initialized ? WPAD_LIB_STATUS_3 : WPAD_LIB_STATUS_0;
}

s32 WPADProbe(s32 chan, s32* pDevType) {
    const s32 error = getError(chan);
    if (pDevType != nullptr) {
        *pDevType = error == WPAD_ERR_OK ? WPAD_DEV_CLASSIC : WPAD_DEV_NOT_FOUND;
    }
    return error;
}

void WPADDisconnect(s32 chan) {
    Channel* c = getChannel(chan);
    if (c != nullptr && c->connected.exchange(false)) {
        c->notifyPending = true;
    }
}

WPADExtensionCallback WPADSetExtensionCallback(s32 chan, WPADExtensionCallback callback) {
    Channel* c = getChannel(chan);
    return c != nullptr ? c->extensionCallback.exchange(callback) : nullptr;
}

s32 WPADGetInfoAsync(s32 chan, WPADInfo* pInfo, WPADCallback callback) {
    if (pInfo != nullptr && getError(chan) == WPAD_ERR_OK) {
        std::memset(pInfo, 0, sizeof(*pInfo));
        pInfo->attach = TRUE;
        pInfo->battery = 4; // full
        pInfo->led = 1 << chan;
    }
    return finishCommand(chan, callback);
}

void WPADControlMotor(s32, u32) {}

s32 WPADControlSpeaker(s32 chan, u32, WPADCallback callback) {
    return finishCommand(chan, callback);
}

BOOL WPADCanSendStreamData(s32) {
    return FALSE;
}

s32 WPADSendStreamData(s32 chan, void*, u16) {
    return getError(chan);
}

void WPADSetAutoSleepTime(int) {}

// ---------------------------------------------------------------------------
// KPAD
// ---------------------------------------------------------------------------

void KPADInitEx(KPADUnifiedWpadStatus*, u32) {
    if (!s_initialized.exchange(true)) {
        s_channels[WPAD_CHAN0].connected = true;
    }
}

void KPADReset(void) {}

KPADConnectCallback KPADSetConnectCallback(s32 chan, KPADConnectCallback callback) {
    Channel* c = getChannel(chan);
    if (c == nullptr) {
        return nullptr;
    }

    // CPad only counts as connected after this callback. As on the Wii it comes
    // later, not from inside this call: the next KPADReadEx makes it.
    const KPADConnectCallback old = c->connectCallback.exchange(callback);
    c->notifyPending = callback != nullptr && c->connected;
    return old;
}

s32 KPADReadEx(s32 chan, KPADStatus* status, s32 count, KPADResult* result) {
    Channel* c = getChannel(chan);

    if (c != nullptr && s_initialized && c->notifyPending.exchange(false)) {
        if (KPADConnectCallback callback = c->connectCallback) {
            callback(chan, getError(chan));
        }
    }

    s32 error = WPAD_ERR_OK;
    if (!s_initialized) {
        error = kReadNotInitialized;
    } else if (getError(chan) != WPAD_ERR_OK) {
        error = kReadNoController;
    } else if (status == nullptr || count <= 0) {
        error = kReadNoData;
    } else {
        // All sticks centered, all buttons up
        std::memset(status, 0, sizeof(*status));
        status->dev_type = WPAD_DEV_CLASSIC;
        status->wpad_err = WPAD_ERR_OK;
        status->data_format = WPAD_FMT_CLASSIC_BTN_ACC_DPD;
    }

    if (result != nullptr) {
        // The enum only names 0, so a cast could not represent the errors
        static_assert(sizeof(*result) == sizeof(error));
        std::memcpy(result, &error, sizeof(error));
    }
    return error == WPAD_ERR_OK ? 1 : 0;
}

void KPADEnableDPD(s32) {}
void KPADDisableDPD(s32) {}
void KPADEnableAimingMode(s32) {}

// ---------------------------------------------------------------------------
// PAD
// ---------------------------------------------------------------------------

void PADControlMotor(s32, u32) {}

} // extern "C"
