#include "crash_report.hpp"

#ifndef _WIN32

namespace monado::crash_report {
void install(const std::string&, const std::string&) {}
} // namespace monado::crash_report

#else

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
    // First the dump, and nothing from the heap for it: the thread that crashed may have it locked. The rest depends on
    // more that the crash may have broken
    static wchar_t dumpPath[1200];
    _snwprintf_s(dumpPath, _TRUNCATE, L"%ls\\ReplicaMonado-%04d%02d%02d-%02d%02d%02d-%lu.dmp", s_directory, now.wYear,
                 now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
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

    std::FILE* report = _wfopen(stdfs::path(dumpPath).replace_extension(L".txt").c_str(), L"w");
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
    std::fprintf(stderr, "%s %s\n", hasDump ? "Crash dump:" : "No crash dump could be written to",
                 stdfs::path(dumpPath).u8string().c_str());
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

} // namespace monado::crash_report

#endif
