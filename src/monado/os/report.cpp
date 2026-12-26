// Messages and errors (OSError.h, OSContext.h, OSFatal.h).
// OSPanic is in CErrorWii.cpp: the game replaces the one of the SDK.

#include "os_internal.hpp"

#include <cstdio>
#include <cstdlib>

#if !defined(_WIN32) && !defined(__ANDROID__)
#include <csignal>
#include <execinfo.h>
#include <unistd.h>
#endif

namespace {

OSErrorHandler sErrorHandlers[OS_ERR_MAX];

#if !defined(_WIN32) && !defined(__ANDROID__)
void monadoSigUsr1Handler(int) {
    void* frames[32];
    int n = backtrace(frames, 32);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    _exit(125);
}

struct InstallDiagHandler {
    InstallDiagHandler() { std::signal(SIGUSR1, monadoSigUsr1Handler); }
} sInstallDiagHandler;
#endif

} // namespace

extern "C" {

// Exceptions that the game wants for floating point. The PC does not raise any.
u32 __OSFpscrEnableBits = 0xF8;

void OSVReport(const char* msg, va_list arg) {
    std::vfprintf(stdout, msg, arg);
    // What was printed last matters most when the process dies
    std::fflush(stdout);
}

void OSReport(const char* msg, ...) {
    va_list list;
    va_start(list, msg);
    OSVReport(msg, list);
    va_end(list);
}

void OSRegisterVersion(const char* ver) { OSReport("%s\n", ver); }

void OSFatal(GXColor, GXColor, const char* msg) {
    OSReport("%s\n", msg);
    std::abort();
}

// The handlers are kept, but no CPU exception of the host reaches them.
OSErrorHandler OSSetErrorHandler(u16 error, OSErrorHandler handler) {
    if (error >= OS_ERR_MAX) {
        return nullptr;
    }

    monado::os::InterruptLock lock;
    OSErrorHandler old = sErrorHandlers[error];
    sErrorHandlers[error] = handler;
    return old;
}

void OSDumpContext(const OSContext* ctx) {
    OSReport("------------------------- Context %p -------------------------\n",
             static_cast<const void*>(ctx));
    if (ctx == nullptr) {
        return;
    }

    for (int i = 0; i < 16; i++) {
        OSReport("r%-2d  = 0x%08x (%14d)  r%-2d  = 0x%08x (%14d)\n", i,
                 ctx->gprs[i], static_cast<s32>(ctx->gprs[i]), i + 16,
                 ctx->gprs[i + 16], static_cast<s32>(ctx->gprs[i + 16]));
    }
    OSReport("LR   = 0x%08x                   CR   = 0x%08x\n", ctx->lr,
             ctx->cr);
    OSReport("SRR0 = 0x%08x                   SRR1 = 0x%08x\n", ctx->srr0,
             ctx->srr1);
}

} // extern "C"
