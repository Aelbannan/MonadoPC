// Headless AX / AXFX / MIX / AI / WENC: voices can be allocated and set up, but
// nothing is mixed and no audio frame ever elapses.
//
// The AX frame callback and the AI DMA callback are therefore stored but never
// called, and a voice that is started stays in AX_VOICE_RUN.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/AI.h>
#include <revolution/AX.h>
#include <revolution/AXFX.h>
#include <revolution/MIX.h>
#include <revolution/OS.h>
#include <revolution/WENC.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

// The SDK's own locking. A separate mutex could deadlock: callers hold the
// interrupt lock around AX calls, and voice drop callbacks take it.
class InterruptLock {
public:
    InterruptLock() : mEnabled(OSDisableInterrupts()) {}
    ~InterruptLock() { OSRestoreInterrupts(mEnabled); }
    InterruptLock(const InterruptLock&) = delete;
    InterruptLock& operator=(const InterruptLock&) = delete;

private:
    BOOL mEnabled;
};

AXVPB s_voices[AX_VOICE_MAX];
bool s_voicesReady = false;

struct AuxBus {
    AXAuxCallback callback;
    void* context;
};
AuxBus s_auxA, s_auxB, s_auxC;

std::atomic<AXOutCallback> s_frameCallback{nullptr};
std::atomic<AIDMACallback> s_dmaCallback{nullptr};

AXFXAllocHook s_fxAlloc = std::malloc;
AXFXFreeHook s_fxFree = std::free;

void setVoiceDefaults(AXVPB& vpb) {
    std::memset(&vpb.pb, 0, sizeof(vpb.pb));
    vpb.pb.state = AX_VOICE_STOP;
    vpb.sync = AX_PBSYNC_STATE | AX_PBSYNC_ITD | AX_PBSYNC_LPF | AX_PBSYNC_BIQUAD |
               AX_PBSYNC_REMOTE | AX_PBSYNC_RMTSRC | AX_PBSYNC_RMTIIR;
}

void resetVoices() {
    std::memset(s_voices, 0, sizeof(s_voices));
    for (u32 i = 0; i < AX_VOICE_MAX; i++) {
        s_voices[i].index = i;
        s_voices[i].priority = AX_PRIORITY_FREE;
        setVoiceDefaults(s_voices[i]);
    }
    s_voicesReady = true;
}

void registerAux(AuxBus& bus, AXAuxCallback callback, void* context) {
    InterruptLock lock;
    bus = {callback, context};
}

void getAux(const AuxBus& bus, AXAuxCallback* callback, void** context) {
    InterruptLock lock;
    *callback = bus.callback;
    *context = bus.context;
}

} // namespace

extern "C" {

// ---------------------------------------------------------------------------
// AI
// ---------------------------------------------------------------------------

void AIInit(void*) {}

AIDMACallback AIRegisterDMACallback(AIDMACallback callback) {
    return s_dmaCallback.exchange(callback);
}

// ---------------------------------------------------------------------------
// AX: setup and output
// ---------------------------------------------------------------------------

void AXInit(void) {
    InterruptLock lock;
    if (!s_voicesReady) {
        resetVoices();
    }
}

void AXQuit(void) {
    InterruptLock lock;
    s_voicesReady = false;
    s_auxA = s_auxB = s_auxC = {};
    s_frameCallback = nullptr;
}

AXOutCallback AXRegisterCallback(AXOutCallback callback) {
    return s_frameCallback.exchange(callback);
}

void AXSetMode(u32) {}
void AXSetMaxDspCycles(u32) {}
void AXSetMasterVolume(u16) {}
void AXSetAuxAReturnVolume(u16) {}
void AXSetAuxBReturnVolume(u16) {}
void AXSetAuxCReturnVolume(u16) {}

void AXRegisterAuxACallback(AXAuxCallback callback, void* context) {
    registerAux(s_auxA, callback, context);
}
void AXRegisterAuxBCallback(AXAuxCallback callback, void* context) {
    registerAux(s_auxB, callback, context);
}
void AXRegisterAuxCCallback(AXAuxCallback callback, void* context) {
    registerAux(s_auxC, callback, context);
}

void AXGetAuxACallback(AXAuxCallback* callback, void** context) {
    getAux(s_auxA, callback, context);
}
void AXGetAuxBCallback(AXAuxCallback* callback, void** context) {
    getAux(s_auxB, callback, context);
}
void AXGetAuxCCallback(AXAuxCallback* callback, void** context) {
    getAux(s_auxC, callback, context);
}

// The remote speaker stream never has any samples
s32 AXRmtGetSamplesLeft(void) {
    return 0;
}
s32 AXRmtGetSamples(s32, s16*, s32) {
    return 0;
}
s32 AXRmtAdvancePtr(s32) {
    return 0;
}

// ---------------------------------------------------------------------------
// AX: voices
// ---------------------------------------------------------------------------

s32 AXGetMaxVoices(void) {
    return AX_VOICE_MAX;
}

// Takes a free voice or else drops the one with the lowest priority below prio.
// Null only if every voice is in use at prio or higher, as on the Wii.
AXVPB* AXAcquireVoice(u32 prio, AXVoiceCallback callback, u32 userContext) {
    InterruptLock lock;
    if (!s_voicesReady) {
        resetVoices();
    }

    AXVPB* best = nullptr;
    for (AXVPB& vpb : s_voices) {
        if ((vpb.priority == AX_PRIORITY_FREE || vpb.priority < prio) &&
            (best == nullptr || vpb.priority < best->priority)) {
            best = &vpb;
        }
    }
    if (best == nullptr) {
        return nullptr;
    }

    if (best->priority != AX_PRIORITY_FREE && best->callback != nullptr) {
        best->callback(best);
    }

    setVoiceDefaults(*best);
    best->priority = prio;
    best->callback = callback;
    best->userContext = userContext;
    return best;
}

void AXFreeVoice(AXVPB* vpb) {
    InterruptLock lock;
    setVoiceDefaults(*vpb);
    vpb->priority = AX_PRIORITY_FREE;
    vpb->callback = nullptr;
}

void AXSetVoicePriority(AXVPB* vpb, u32 prio) {
    InterruptLock lock;
    vpb->priority = prio;
}

void AXSetVoiceState(AXVPB* vpb, u16 state) {
    InterruptLock lock;
    if (vpb->pb.state != state) {
        vpb->pb.state = state;
        vpb->sync |= AX_PBSYNC_STATE;
    }
}

void AXSetVoiceAddr(AXVPB* vpb, AXPBADDR* addr) {
    InterruptLock lock;
    vpb->pb.addr = *addr;

    if (addr->format == AX_SAMPLE_FORMAT_PCM_S16 || addr->format == AX_SAMPLE_FORMAT_PCM_S8) {
        // PCM goes through the ADPCM decoder with a fixed gain
        std::memset(&vpb->pb.adpcm, 0, sizeof(vpb->pb.adpcm));
        vpb->pb.adpcm.gain = addr->format == AX_SAMPLE_FORMAT_PCM_S16 ? 0x0800 : 0x0100;
    }

    vpb->sync &= ~(AX_PBSYNC_LOOP_FLAG | AX_PBSYNC_LOOP_ADDR | AX_PBSYNC_END_ADDR |
                   AX_PBSYNC_CURR_ADDR);
    vpb->sync |= AX_PBSYNC_ADDR | AX_PBSYNC_ADPCM;
}

// The next three are missing from the RVL_SDK headers. The signatures are those
// of AXVPB.c, which CriWare's ax_rna.c repeats.

void AXSetVoiceSrcType(AXVPB* vpb, u32 type) {
    InterruptLock lock;
    switch (type) {
    case AX_SRC_TYPE_NONE:
        vpb->pb.srcSelect = 2;
        break;
    case AX_SRC_TYPE_LINEAR:
        vpb->pb.srcSelect = 1;
        break;
    case AX_SRC_TYPE_4TAP_8K:
    case AX_SRC_TYPE_4TAP_12K:
    case AX_SRC_TYPE_4TAP_16K:
        vpb->pb.srcSelect = 0;
        vpb->pb.coefSelect = static_cast<u16>(type - AX_SRC_TYPE_4TAP_8K);
        break;
    default:
        break;
    }
    vpb->sync |= AX_PBSYNC_SELECT;
}

void AXSetVoiceSrc(AXVPB* vpb, AXPBSRC* src) {
    InterruptLock lock;
    vpb->pb.src = *src;
    vpb->sync &= ~AX_PBSYNC_SRC_RATIO;
    vpb->sync |= AX_PBSYNC_SRC;
}

void AXSetVoiceRmtOn(AXVPB* vpb, u16 on) {
    InterruptLock lock;
    vpb->pb.remote = on;
    vpb->sync |= AX_PBSYNC_REMOTE;
}

void AXGetLpfCoefs(u16 freq, u16* a, u16* b) {
    const f32 k =
        2.0f - static_cast<f32>(std::cos(2.0 * 3.14159265358979323846 * freq / AX_SAMPLE_RATE));
    const f32 r = k - static_cast<f32>(std::sqrt(k * k - 1.0f));

    *b = static_cast<u16>(32768.0f * r);
    *a = static_cast<u16>(32767 - *b);
}

// ---------------------------------------------------------------------------
// AXFX: effects that need no memory, always succeed and pass audio through
// ---------------------------------------------------------------------------

void AXFXSetHooks(AXFXAllocHook alloc, AXFXFreeHook free) {
    s_fxAlloc = alloc;
    s_fxFree = free;
}

void AXFXGetHooks(AXFXAllocHook* alloc, AXFXFreeHook* free) {
    *alloc = s_fxAlloc;
    *free = s_fxFree;
}

u32 AXFXChorusGetMemSize(const AXFX_CHORUS*) { return 0; }
BOOL AXFXChorusInit(AXFX_CHORUS*) { return TRUE; }
BOOL AXFXChorusSettings(AXFX_CHORUS*) { return TRUE; }
BOOL AXFXChorusShutdown(AXFX_CHORUS*) { return TRUE; }
void AXFXChorusCallback(void*, void*) {}

u32 AXFXChorusExpGetMemSize(const AXFX_CHORUS_EXP*) { return 0; }
BOOL AXFXChorusExpInit(AXFX_CHORUS_EXP*) { return TRUE; }
BOOL AXFXChorusExpSettingsUpdate(AXFX_CHORUS_EXP*) { return TRUE; }
void AXFXChorusExpShutdown(AXFX_CHORUS_EXP*) {}
void AXFXChorusExpCallback(AXFX_BUFFERUPDATE*, AXFX_CHORUS_EXP*) {}

u32 AXFXChorusExpGetMemSizeDpl2(const AXFX_CHORUS_EXP_DPL2*) { return 0; }
BOOL AXFXChorusExpInitDpl2(AXFX_CHORUS_EXP_DPL2*) { return TRUE; }
BOOL AXFXChorusExpSettingsUpdateDpl2(AXFX_CHORUS_EXP_DPL2*) { return TRUE; }
void AXFXChorusExpShutdownDpl2(AXFX_CHORUS_EXP_DPL2*) {}
void AXFXChorusExpCallbackDpl2(AXFX_BUFFERUPDATE_DPL2*, AXFX_CHORUS_EXP_DPL2*) {}

u32 AXFXDelayGetMemSize(const AXFX_DELAY*) { return 0; }
BOOL AXFXDelayInit(AXFX_DELAY*) { return TRUE; }
BOOL AXFXDelaySettings(AXFX_DELAY*) { return TRUE; }
void AXFXDelayShutdown(AXFX_DELAY*) {}
void AXFXDelayCallback(void*, void*) {}

u32 AXFXDelayExpGetMemSize(const AXFX_DELAY_EXP*) { return 0; }
BOOL AXFXDelayExpInit(AXFX_DELAY_EXP*) { return TRUE; }
BOOL AXFXDelayExpSettings(AXFX_DELAY_EXP*) { return TRUE; }
BOOL AXFXDelayExpSettingsUpdate(AXFX_DELAY_EXP*) { return TRUE; }
void AXFXDelayExpShutdown(AXFX_DELAY_EXP*) {}
void AXFXDelayExpCallback(AXFX_BUFFERUPDATE*, AXFX_DELAY_EXP*) {}

u32 AXFXDelayExpGetMemSizeDpl2(const AXFX_DELAY_EXP_DPL2*) { return 0; }
BOOL AXFXDelayExpInitDpl2(AXFX_DELAY_EXP_DPL2*) { return TRUE; }
BOOL AXFXDelayExpSettingsDpl2(AXFX_DELAY_EXP_DPL2*) { return TRUE; }
BOOL AXFXDelayExpSettingsUpdateDpl2(AXFX_DELAY_EXP_DPL2*) { return TRUE; }
void AXFXDelayExpShutdownDpl2(AXFX_DELAY_EXP_DPL2*) {}
void AXFXDelayExpCallbackDpl2(AXFX_BUFFERUPDATE_DPL2*, AXFX_DELAY_EXP_DPL2*) {}

u32 AXFXReverbHiGetMemSize(AXFX_REVERBHI*) { return 0; }
BOOL AXFXReverbHiInit(AXFX_REVERBHI*) { return TRUE; }
BOOL AXFXReverbHiSettings(AXFX_REVERBHI*) { return TRUE; }
BOOL AXFXReverbHiShutdown(AXFX_REVERBHI*) { return TRUE; }
void AXFXReverbHiCallback(void*, void*) {}

u32 AXFXReverbHiGetMemSizeDpl2(AXFX_REVERBHI_DPL2*) { return 0; }
BOOL AXFXReverbHiInitDpl2(AXFX_REVERBHI_DPL2*) { return TRUE; }
BOOL AXFXReverbHiSettingsDpl2(AXFX_REVERBHI_DPL2*) { return TRUE; }
BOOL AXFXReverbHiShutdownDpl2(AXFX_REVERBHI_DPL2*) { return TRUE; }
void AXFXReverbHiCallbackDpl2(void*, void*) {}

u32 AXFXReverbStdExpGetMemSize(AXFX_REVERBSTD_EXP*) { return 0; }
BOOL AXFXReverbStdExpInit(AXFX_REVERBSTD_EXP*) { return TRUE; }
BOOL AXFXReverbStdExpSettings(AXFX_REVERBSTD_EXP*) { return TRUE; }
BOOL AXFXReverbStdExpSettingsUpdate(AXFX_REVERBSTD_EXP*) { return TRUE; }
void AXFXReverbStdExpShutdown(AXFX_REVERBSTD_EXP*) {}
void AXFXReverbStdExpCallback(AXFX_BUFFERUPDATE*, AXFX_REVERBSTD_EXP*) {}

u32 AXFXReverbStdExpGetMemSizeDpl2(AXFX_REVERBSTD_EXP_DPL2*) { return 0; }
BOOL AXFXReverbStdExpInitDpl2(AXFX_REVERBSTD_EXP_DPL2*) { return TRUE; }
BOOL AXFXReverbStdExpSettingsDpl2(AXFX_REVERBSTD_EXP_DPL2*) { return TRUE; }
BOOL AXFXReverbStdExpSettingsUpdateDpl2(AXFX_REVERBSTD_EXP_DPL2*) { return TRUE; }
void AXFXReverbStdExpShutdownDpl2(AXFX_REVERBSTD_EXP_DPL2*) {}
void AXFXReverbStdExpCallbackDpl2(AXFX_BUFFERUPDATE_DPL2*, AXFX_REVERBSTD_EXP_DPL2*) {}

// ---------------------------------------------------------------------------
// MIX: only computes the volumes of an audio frame, so there is nothing to do
// ---------------------------------------------------------------------------

void MIXInit(void) {}
void MIXQuit(void) {}
void MIXInitChannel(AXVPB*, u32, s32, s32, s32, s32, s32, s32, s32) {}
void MIXReleaseChannel(AXVPB*) {}
void MIXSetInput(AXVPB*, s32) {}
void MIXSetPan(AXVPB*, s32) {}
void MIXSetFader(AXVPB*, s32) {}
void MIXUpdateSettings(void) {}
void MIXRmtSetVolumes(AXVPB*, u32, s32, s32, s32, s32, s32, s32, s32, s32) {}
void MIXRmtSetFader(AXVPB*, s32, s32) {}

// ---------------------------------------------------------------------------
// WENC: Wii remote speaker ADPCM. The output is discarded, so encode silence.
// ---------------------------------------------------------------------------

s32 WENCGetEncodeData(WENCInfo* info, u32 flag, const s16*, s32 samples, u8* adpcmData) {
    if ((flag & WENC_FLAG_USER_INFO) == 0) {
        std::memset(info, 0, sizeof(*info));
        info->dl = 127; // initial step size
    }
    std::memset(adpcmData, 0, static_cast<size_t>((samples + 1) / 2));
    return samples;
}

} // extern "C"
