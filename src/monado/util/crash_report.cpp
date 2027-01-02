#include "crash_report.hpp"

#if defined(__ANDROID__)

namespace monado::crash_report {
void install(const std::string&, const std::string&) {}
std::string getDirectory() { return {}; }
void installThreadStack() {}
} // namespace monado::crash_report

#elif defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <system_error>
#include <vector>

namespace monado::crash_report {
namespace {

namespace stdfs = std::filesystem;

constexpr size_t kKeptReports = 10;
constexpr int kFrames = 48;
constexpr int kFramesInLog = 10; // the tests show the last 15 lines of the log
constexpr DWORD kTimeout = 30000;

// Plain arrays, which are still there when something crashes at the very end of the program
wchar_t s_directory[1024] = {};
char s_version[128] = {};
wchar_t s_symbolPath[MAX_PATH] = {};
HANDLE s_crashed = nullptr;
HANDLE s_written = nullptr;
std::atomic<bool> s_isCrashing = false;
// Copies, as the originals are gone when the crashed thread has waited for too long
EXCEPTION_RECORD s_record = {};
CONTEXT s_context = {};
EXCEPTION_POINTERS s_exception = {&s_record, &s_context};
std::atomic<DWORD> s_threadId = 0;
DWORD s_reporterId = 0;
HANDLE s_thread = nullptr;

void print(std::FILE* report, bool isInLog, const char* format, ...) {
    char line[1024];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (report != nullptr) {
        std::fputs(line, report);
    }
    if (isInLog) {
        std::fputs(line, stderr);
    }
}

void printFrame(std::FILE* report, int number, DWORD64 address) {
    const HANDLE process = GetCurrentProcess();
    // A return address is that of the next instruction, which can belong to another line or function
    const DWORD64 lookup = number > 0 ? address - 1 : address;

    char module[MAX_PATH] = "?";
    const DWORD64 base = SymGetModuleBase64(process, lookup);
    if (base != 0) {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(reinterpret_cast<HMODULE>(base), path, MAX_PATH);
        const char* name = std::strrchr(path, '\\');
        std::snprintf(module, sizeof(module), "%s", name != nullptr ? name + 1 : path);
    }

    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512] = {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 511;
    DWORD64 offset = 0;
    const bool hasName = SymFromAddr(process, lookup, &offset, symbol) != FALSE;
    IMAGEHLP_LINE64 line = {};
    line.SizeOfStruct = sizeof(line);
    DWORD column = 0;
    const bool hasLine = SymGetLineFromAddr64(process, lookup, &column, &line) != FALSE;

    char place[600] = "";
    if (hasLine) {
        std::snprintf(place, sizeof(place), " (%s:%lu)", line.FileName, line.LineNumber);
    }
    print(report, number < kFramesInLog, "  %2d %s+0x%llx %s%s\n", number, module,
          static_cast<unsigned long long>(address - base), hasName ? symbol->Name : "", place);
}

void printStack(std::FILE* report) {
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
    SymInitializeW(process, s_symbolPath, TRUE);

    CONTEXT context = s_context; // StackWalk64 changes it
    STACKFRAME64 frame = {};
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
#if defined(_M_ARM64)
    constexpr DWORD machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context.Pc;
    frame.AddrFrame.Offset = context.Fp;
    frame.AddrStack.Offset = context.Sp;
#else
    constexpr DWORD machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
#endif
    for (int i = 0; i < kFrames; i++) {
        if (!StackWalk64(machine, process, s_thread, &frame, &context, nullptr, SymFunctionTableAccess64,
                         SymGetModuleBase64, nullptr) ||
            frame.AddrPC.Offset == 0) {
            break;
        }
        printFrame(report, i, frame.AddrPC.Offset);
    }
}

void writeReport() {
    SYSTEMTIME now;
    GetLocalTime(&now);
    // Use static buffers with no heap allocations: the crashed thread may hold or have corrupted the heap.
    static wchar_t basePath[1180];
    static wchar_t dumpPath[1200];
    static wchar_t textPath[1200];
    _snwprintf_s(basePath, _TRUNCATE, L"%ls\\ReplicaMonado-%04d%02d%02d-%02d%02d%02d-%lu", s_directory, now.wYear,
                 now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
    _snwprintf_s(dumpPath, _TRUNCATE, L"%ls.dmp", basePath);
    _snwprintf_s(textPath, _TRUNCATE, L"%ls.txt", basePath);
    CreateDirectoryW(s_directory, nullptr);
    bool hasDump = false;
    const HANDLE file = CreateFileW(dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION information = {s_threadId, &s_exception, FALSE};
        const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo |
                                                     MiniDumpWithUnloadedModules);
        hasDump = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &information, nullptr,
                                    nullptr) != FALSE;
        CloseHandle(file);
    }

    std::FILE* report = _wfopen(textPath, L"w");
    const EXCEPTION_RECORD& record = s_record;
    print(report, true, "CRASH: %s, exception 0x%08lx", s_version, record.ExceptionCode);
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
        const ULONG_PTR access = record.ExceptionInformation[0];
        print(report, true, " %s address 0x%llx", access == 0 ? "reading" : access == 1 ? "writing" : "executing",
              static_cast<unsigned long long>(record.ExceptionInformation[1]));
    }
    print(report, true, ", thread %lu\n", s_threadId.load());
    printStack(report);
    if (report != nullptr) {
        std::fclose(report);
    }
    static char dumpPathUtf8[2400];
    const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, dumpPath, -1, dumpPathUtf8,
                                            static_cast<int>(sizeof(dumpPathUtf8)), nullptr, nullptr);
    std::fprintf(stderr, "%s %s\n", hasDump ? "Crash dump:" : "No crash dump could be written to",
                 utf8Len > 0 ? dumpPathUtf8 : "<path>");
    std::fflush(stderr);
}

// A thread of its own, as the one that crashed may have no stack left
DWORD WINAPI waitForCrash(void*) {
    WaitForSingleObject(s_crashed, INFINITE);
    writeReport();
    SetEvent(s_written);
    return 0;
}

void report(EXCEPTION_POINTERS* exception) {
    if (s_isCrashing.exchange(true)) {
        if (GetCurrentThreadId() == s_threadId) {
            return;
        }
        if (GetCurrentThreadId() == s_reporterId) {
            SetEvent(s_written); // the report itself crashed: what there is has to do
        }
        Sleep(INFINITE); // the thread that crashed first ends the process, with its exit code
    }
    s_record = *exception->ExceptionRecord;
    s_context = *exception->ContextRecord;
    s_threadId = GetCurrentThreadId();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_thread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    SetEvent(s_crashed);
    WaitForSingleObject(s_written, kTimeout);
}

LONG WINAPI onException(EXCEPTION_POINTERS* exception) {
    report(exception);
    return EXCEPTION_CONTINUE_SEARCH; // the exit code stays, and Windows may write its own report too
}

// For what ends the program without an exception that the filter would see
void reportHere(DWORD code) {
    CONTEXT context;
    RtlCaptureContext(&context);
    EXCEPTION_RECORD record = {};
    record.ExceptionCode = code;
#if defined(_M_ARM64)
    record.ExceptionAddress = reinterpret_cast<void*>(context.Pc);
#else
    record.ExceptionAddress = reinterpret_cast<void*>(context.Rip);
#endif
    EXCEPTION_POINTERS exception = {&record, &context};
    report(&exception);
}

void onAbort(int) { reportHere(static_cast<DWORD>(STATUS_FATAL_APP_EXIT)); } // also std::terminate()

// Of the functions of the C library. Ends as without this handler
void onInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    reportHere(static_cast<DWORD>(STATUS_STACK_BUFFER_OVERRUN));
    __fastfail(FAST_FAIL_INVALID_ARG);
}

void deleteOldReports() {
    std::vector<stdfs::path> reports; // without .dmp or .txt: one of the two can be missing
    std::error_code error;
    for (stdfs::directory_iterator it(s_directory, error), end; !error && it != end; it.increment(error)) {
        const std::wstring name = it->path().filename().wstring();
        const stdfs::path extension = it->path().extension();
        if (name.rfind(L"ReplicaMonado-", 0) == 0 && (extension == L".dmp" || extension == L".txt")) {
            reports.push_back(it->path().parent_path() / it->path().stem());
        }
    }
    std::sort(reports.begin(), reports.end()); // the names begin with the time
    reports.erase(std::unique(reports.begin(), reports.end()), reports.end());
    for (size_t i = 0; i + kKeptReports < reports.size(); i++) {
        stdfs::remove(reports[i].wstring() + L".dmp", error);
        stdfs::remove(reports[i].wstring() + L".txt", error);
    }
}

} // namespace

void install(const std::string& directory, const std::string& version) {
    if (s_crashed != nullptr) {
        return;
    }
    stdfs::path path = stdfs::u8path(directory);
    if (const wchar_t* other = _wgetenv(L"MONADO_CRASH_DIR")) { // getenv would lose letters that are not in the code page
        path = other;
    }
    if (path.empty() || path.wstring().size() >= std::size(s_directory)) {
        return;
    }
    std::wcscpy(s_directory, path.c_str());
    std::error_code error;
    stdfs::create_directories(path.parent_path(), error); // the last one only for a crash
    std::snprintf(s_version, sizeof(s_version), "%s", version.c_str());
    GetModuleFileNameW(nullptr, s_symbolPath, MAX_PATH);
    if (wchar_t* name = std::wcsrchr(s_symbolPath, L'\\')) {
        *name = L'\0';
    }
    // That directory only, and no symbol server: a crash must not go online
    deleteOldReports();

    s_crashed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s_written = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE thread = CreateThread(nullptr, 0, &waitForCrash, nullptr, 0, &s_reporterId);
    if (s_crashed == nullptr || s_written == nullptr || thread == nullptr) {
        return;
    }
    CloseHandle(thread);
    ULONG stackLeft = 32 * 1024; // of this thread, for the filter after a stack overflow
    SetThreadStackGuarantee(&stackLeft);
    SetUnhandledExceptionFilter(&onException);
    std::signal(SIGABRT, &onAbort);
    _set_invalid_parameter_handler(&onInvalidParameter);
}

std::string getDirectory() {
    if (s_directory[0] == L'\0') {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, s_directory, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s_directory, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

void installThreadStack() {
    if (s_crashed == nullptr) {
        return;
    }
    ULONG stackLeft = 32 * 1024;
    SetThreadStackGuarantee(&stackLeft);
}

} // namespace monado::crash_report

#else // POSIX (macOS, Linux)

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <iterator>
#include <pthread.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <vector>

#if defined(__APPLE__) || defined(__GLIBC__)
#include <execinfo.h>
#define MONADO_HAS_BACKTRACE 1
#else
#define MONADO_HAS_BACKTRACE 0
#endif

namespace monado::crash_report {
namespace {

namespace stdfs = std::filesystem;

constexpr size_t kKeptReports = 10;
constexpr int kFrames = 48;
constexpr int kFramesInLog = 10;
constexpr size_t kAltStackSize = 64 * 1024;

constexpr int kHandledSignals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP};

// Plain static storage so it remains valid even during late teardown crashes.
char s_directory[1024] = {};
char s_version[128] = {};
alignas(16) char s_altStack[kAltStackSize] = {};
std::atomic<bool> s_installed{false};
std::atomic<bool> s_isCrashing{false};
std::atomic<uintptr_t> s_crashingThread{0};

// Async-signal-safe write helpers.
void writeAll(int fd, const char* data, size_t len) {
    while (len > 0) {
        const ssize_t written = write(fd, data, len);
        if (written > 0) {
            data += written;
            len -= static_cast<size_t>(written);
        } else if (written < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

void appendStr(char* buf, size_t cap, size_t& pos, const char* s) {
    while (*s != '\0' && pos + 1 < cap) {
        buf[pos++] = *s++;
    }
    if (cap > 0) {
        buf[pos] = '\0';
    }
}

void appendUInt(char* buf, size_t cap, size_t& pos, uint64_t value, int minDigits = 1) {
    char digits[32];
    int count = 0;
    do {
        digits[count++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    } while (value > 0 && count < static_cast<int>(sizeof(digits)));
    while (count < minDigits && count < static_cast<int>(sizeof(digits))) {
        digits[count++] = '0';
    }
    while (count > 0 && pos + 1 < cap) {
        buf[pos++] = digits[--count];
    }
    if (cap > 0) {
        buf[pos] = '\0';
    }
}

void appendInt(char* buf, size_t cap, size_t& pos, int64_t value) {
    if (value < 0) {
        appendStr(buf, cap, pos, "-");
        // Avoid signed overflow on INT64_MIN.
        const uint64_t mag = static_cast<uint64_t>(-(value + 1)) + 1;
        appendUInt(buf, cap, pos, mag);
    } else {
        appendUInt(buf, cap, pos, static_cast<uint64_t>(value));
    }
}

void appendHex(char* buf, size_t cap, size_t& pos, uintptr_t value) {
    static constexpr char kHex[] = "0123456789abcdef";
    char digits[20];
    int count = 0;
    do {
        digits[count++] = kHex[value & 0xF];
        value >>= 4;
    } while (value > 0 && count < static_cast<int>(sizeof(digits)));
    appendStr(buf, cap, pos, "0x");
    while (count > 0 && pos + 1 < cap) {
        buf[pos++] = digits[--count];
    }
    if (cap > 0) {
        buf[pos] = '\0';
    }
}

void appendUtcTimestamp(char* buf, size_t cap, size_t& pos, time_t epoch) {
    int64_t sec = static_cast<int64_t>(epoch);
    int64_t days = sec / 86400;
    int64_t rem = sec % 86400;
    if (rem < 0) {
        rem += 86400;
        days -= 1;
    }
    const uint64_t hour = static_cast<uint64_t>(rem / 3600);
    const uint64_t minute = static_cast<uint64_t>((rem % 3600) / 60);
    const uint64_t second = static_cast<uint64_t>(rem % 60);

    // Howard Hinnant's civil-from-days algorithm (pure integer math, async-signal-safe).
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const uint64_t doe = static_cast<uint64_t>(z - era * 146097);
    const uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = static_cast<int64_t>(yoe) + era * 400;
    const uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const uint64_t mp = (5 * doy + 2) / 153;
    const uint64_t d = doy - (153 * mp + 2) / 5 + 1;
    const uint64_t m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2 ? 1 : 0);

    appendUInt(buf, cap, pos, static_cast<uint64_t>(y > 0 ? y : 0), 4);
    appendUInt(buf, cap, pos, m, 2);
    appendUInt(buf, cap, pos, d, 2);
    appendStr(buf, cap, pos, "-");
    appendUInt(buf, cap, pos, hour, 2);
    appendUInt(buf, cap, pos, minute, 2);
    appendUInt(buf, cap, pos, second, 2);
}

const char* signalName(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS:  return "SIGBUS";
    case SIGILL:  return "SIGILL";
    case SIGFPE:  return "SIGFPE";
    case SIGTRAP: return "SIGTRAP";
    default:      return "UNKNOWN";
    }
}

void resetSignalsToDefault() {
    struct sigaction dfl = {};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    for (const int sig : kHandledSignals) {
        sigaction(sig, &dfl, nullptr);
    }
}

void onSignal(int sig, siginfo_t* info, void*) {
    const uintptr_t self = reinterpret_cast<uintptr_t>(pthread_self());
    if (s_isCrashing.exchange(true, std::memory_order_acq_rel)) {
        // Wait briefly for the first crashing thread to publish its ID so we can tell recursion
        // apart from a second thread crashing concurrently.
        uintptr_t owner = s_crashingThread.load(std::memory_order_acquire);
        for (int spin = 0; owner == 0 && spin < 10000; ++spin) {
            owner = s_crashingThread.load(std::memory_order_acquire);
        }
        if (owner == self) {
            resetSignalsToDefault();
            sigset_t unblock;
            sigemptyset(&unblock);
            sigaddset(&unblock, sig);
            sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
            raise(sig);
            _exit(128 + sig);
        }
        // Another thread is already writing the crash report; wait until the process ends.
        for (;;) {
            pause();
        }
    }
    s_crashingThread.store(self, std::memory_order_release);

    const pid_t pid = getpid();
    const time_t now = time(nullptr);

    char reportPath[1200];
    size_t pathLen = 0;
    reportPath[0] = '\0';
    appendStr(reportPath, sizeof(reportPath), pathLen, s_directory);
    if (pathLen > 0 && reportPath[pathLen - 1] != '/') {
        appendStr(reportPath, sizeof(reportPath), pathLen, "/");
    }
    appendStr(reportPath, sizeof(reportPath), pathLen, "ReplicaMonado-");
    appendUtcTimestamp(reportPath, sizeof(reportPath), pathLen, now);
    appendStr(reportPath, sizeof(reportPath), pathLen, "-");
    appendUInt(reportPath, sizeof(reportPath), pathLen, static_cast<uint64_t>(pid));
    appendStr(reportPath, sizeof(reportPath), pathLen, ".txt");

    mkdir(s_directory, 0755);
    const int fd = open(reportPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    char header[512];
    size_t headerLen = 0;
    header[0] = '\0';
    appendStr(header, sizeof(header), headerLen, "CRASH: ");
    appendStr(header, sizeof(header), headerLen, s_version);
    appendStr(header, sizeof(header), headerLen, ", signal ");
    appendInt(header, sizeof(header), headerLen, sig);
    appendStr(header, sizeof(header), headerLen, " (");
    appendStr(header, sizeof(header), headerLen, signalName(sig));
    appendStr(header, sizeof(header), headerLen, ")");
    if (info != nullptr) {
        appendStr(header, sizeof(header), headerLen, ", code ");
        appendInt(header, sizeof(header), headerLen, info->si_code);
        if (sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGFPE || sig == SIGTRAP) {
            appendStr(header, sizeof(header), headerLen, ", address ");
            appendHex(header, sizeof(header), headerLen, reinterpret_cast<uintptr_t>(info->si_addr));
        }
    }
    appendStr(header, sizeof(header), headerLen, ", pid ");
    appendUInt(header, sizeof(header), headerLen, static_cast<uint64_t>(pid));
    appendStr(header, sizeof(header), headerLen, "\nBacktrace:\n");

    if (fd >= 0) {
        writeAll(fd, header, headerLen);
    }
    writeAll(STDERR_FILENO, header, headerLen);

#if MONADO_HAS_BACKTRACE
    void* frames[kFrames];
    const int count = backtrace(frames, kFrames);
    if (fd >= 0 && count > 0) {
        backtrace_symbols_fd(frames, count, fd);
    }
    const int stderrCount = count < kFramesInLog ? count : kFramesInLog;
    if (stderrCount > 0) {
        backtrace_symbols_fd(frames, stderrCount, STDERR_FILENO);
    }
#endif

    if (fd >= 0) {
        close(fd);
    }

    char footer[1280];
    size_t footerLen = 0;
    footer[0] = '\0';
    appendStr(footer, sizeof(footer), footerLen,
              fd >= 0 ? "Crash report: " : "No crash report could be written to ");
    appendStr(footer, sizeof(footer), footerLen, reportPath);
    appendStr(footer, sizeof(footer), footerLen, "\n");
    writeAll(STDERR_FILENO, footer, footerLen);

    resetSignalsToDefault();
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, sig);
    sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
    raise(sig);
    _exit(128 + sig);
}

void deleteOldReports() {
    std::vector<stdfs::path> reports;
    std::error_code error;
    for (stdfs::directory_iterator it(s_directory, error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.rfind("ReplicaMonado-", 0) == 0 && it->path().extension() == ".txt") {
            reports.push_back(it->path());
        }
    }
    std::sort(reports.begin(), reports.end()); // names start with the timestamp
    for (size_t i = 0; i + kKeptReports < reports.size(); i++) {
        stdfs::remove(reports[i], error);
    }
}

} // namespace

void install(const std::string& directory, const std::string& version) {
    if (s_installed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    std::string chosen = directory;
    if (const char* other = std::getenv("MONADO_CRASH_DIR"); other != nullptr && other[0] != '\0') {
        chosen = other;
    }
    if (chosen.empty() || chosen.size() >= sizeof(s_directory)) {
        s_installed.store(false, std::memory_order_release);
        return;
    }
    std::memcpy(s_directory, chosen.data(), chosen.size() + 1);
    std::snprintf(s_version, sizeof(s_version), "%s", version.c_str());

    std::error_code error;
    const stdfs::path path(chosen);
    if (path.has_parent_path()) {
        stdfs::create_directories(path.parent_path(), error); // the leaf dir is created on crash
    }
    deleteOldReports();

#if MONADO_HAS_BACKTRACE
    // Warm up libunwind / backtrace before any crash so lazy loader locks are not touched in the handler.
    void* warmup[1];
    (void)backtrace(warmup, 1);
#endif

    stack_t alt = {};
    alt.ss_sp = s_altStack;
    alt.ss_size = sizeof(s_altStack);
    alt.ss_flags = 0;
    sigaltstack(&alt, nullptr);

    struct sigaction action = {};
    action.sa_sigaction = &onSignal;
    sigemptyset(&action.sa_mask);
    // Keep the handler installed until the report is finished so concurrent crashing threads do not
    // hit SIG_DFL and kill the process mid-report.
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (const int sig : kHandledSignals) {
        sigaction(sig, &action, nullptr);
    }
}

std::string getDirectory() { return s_directory; }

void installThreadStack() {
    struct ThreadAltStack {
        void* memory = nullptr;

        void ensure() {
            if (memory != nullptr) {
                return;
            }
            stack_t current = {};
            if (sigaltstack(nullptr, &current) == 0 && !(current.ss_flags & SS_DISABLE)) {
                return; // this thread already has an alternate stack (e.g. main thread)
            }
            memory = std::malloc(kAltStackSize);
            if (memory == nullptr) {
                return;
            }
            stack_t alt = {};
            alt.ss_sp = memory;
            alt.ss_size = kAltStackSize;
            alt.ss_flags = 0;
            if (sigaltstack(&alt, nullptr) != 0) {
                std::free(memory);
                memory = nullptr;
            }
        }

        ~ThreadAltStack() {
            if (memory != nullptr) {
                stack_t disable = {};
                disable.ss_flags = SS_DISABLE;
                sigaltstack(&disable, nullptr);
                std::free(memory);
            }
        }
    };
    thread_local ThreadAltStack t_altStack;
    t_altStack.ensure();
}

} // namespace monado::crash_report

#endif
