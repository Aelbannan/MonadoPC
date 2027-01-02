// Crashes copies of itself in different ways and looks at the reports that they leave.

#include "monado/util/crash_report.hpp"
#include "test_support.hpp"

#include <cstdio>

#if defined(__ANDROID__)
int main() { return 0; }
#elif defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace stdfs = std::filesystem;

__declspec(noinline) void writeToNowhere() { *reinterpret_cast<volatile int*>(0x10) = 1; }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winfinite-recursion"
__declspec(noinline) int useAllStack(volatile int* last) {
    volatile int data[1000] = {*last};
    return useAllStack(data) + data[0];
}
#pragma clang diagnostic pop

__declspec(noinline) int breakDown(const std::string& how, const std::string& directory) {
    monado::crash_report::install(directory, "version of the test");
    volatile int zero = 0;
    if (how == "access") writeToNowhere();
    if (how == "stack") return useAllStack(&zero);
    if (how == "threads") { // all at once: one report, and no thread waits for ever
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; i++) threads.emplace_back(&writeToNowhere);
        for (std::thread& thread : threads) thread.join();
    }
    if (how == "abort") std::abort();
    if (how == "invalid") strcpy_s(nullptr, 0, "");
    if (how == "throw") throw std::runtime_error("nobody catches it");
    return 0; // "none"
}

static std::string read(const stdfs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

static std::vector<stdfs::path> find(const stdfs::path& directory, const char* extension) {
    std::vector<stdfs::path> found;
    std::error_code error;
    for (const auto& entry : stdfs::directory_iterator(directory, error)) {
        if (entry.path().extension() == extension) found.push_back(entry.path());
    }
    return found;
}

static DWORD runCopy(const char* how, const stdfs::path& directory) {
    wchar_t program[MAX_PATH];
    GetModuleFileNameW(nullptr, program, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(program) + L"\" " + stdfs::path(how).wstring() + L" \"" + directory.wstring() + L"\"";
    STARTUPINFOW startup = {sizeof(startup)};
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(program, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return 1;
    DWORD code = STILL_ACTIVE;
    if (WaitForSingleObject(process.hProcess, 90000) != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 99);
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code;
}

int wmain(int argc, wchar_t* argv[]) {
    if (argc == 3) {
        const auto directory = stdfs::path(argv[2]).u8string(); // another type in C++20
        return breakDown(stdfs::path(argv[1]).string(), std::string(directory.begin(), directory.end()));
    }
    // What Git Bash does to all programs that it starts, and they to theirs: Windows writes no dump then
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const stdfs::path root = stdfs::temp_directory_path() / (L"monado_crash_\u00e9\u3042_" + std::to_wstring(GetCurrentProcessId()));

    const struct { const char* how; const char* code; const char* function; bool isCode; } kCrashes[] = {
        {"access", "0xc0000005 writing address 0x10", "writeToNowhere", true},
        {"stack", "0xc00000fd", "useAllStack", true},
        {"abort", "0x40000015", "breakDown", false},
        {"throw", "0xe06d7363", "breakDown", true},
        {"invalid", "0xc0000409", "breakDown", true},
        {"threads", "0xc0000005 writing address 0x10", "writeToNowhere", true},
    };
    for (const auto& kind : kCrashes) {
        const stdfs::path directory = root / kind.how;
        const DWORD code = runCopy(kind.how, directory);
        CHECK_NOTE(code != 0 && code != 99, kind.how);
        if (kind.isCode) CHECK_NOTE(code == std::stoul(std::string(kind.code).substr(0, 10), nullptr, 16), kind.how);
        const auto dumps = find(directory, ".dmp"), reports = find(directory, ".txt");
        CHECK_NOTE(dumps.size() == 1 && read(dumps[0]).compare(0, 4, "MDMP") == 0, kind.how);
        CHECK_NOTE(reports.size() == 1, kind.how);
        if (reports.size() != 1) continue;
        const std::string text = read(reports[0]);
        CHECK_NOTE(text.find("version of the test") != std::string::npos, kind.how);
        CHECK_NOTE(text.find(kind.code) != std::string::npos, kind.how);
        // Without a .pdb there are only addresses
        wchar_t program[MAX_PATH];
        GetModuleFileNameW(nullptr, program, MAX_PATH);
        if (stdfs::exists(stdfs::path(program).replace_extension(".pdb"))) {
            CHECK_NOTE(text.find(kind.function) != std::string::npos, kind.how);
        }
        if (test::s_failures != 0) std::fputs(text.c_str(), stderr);
    }

    // The variable goes before the directory of the program
    SetEnvironmentVariableW(L"MONADO_CRASH_DIR", (root / L"other\u3042").c_str());
    CHECK(runCopy("access", root / "unused") != 0);
    SetEnvironmentVariableW(L"MONADO_CRASH_DIR", nullptr);
    CHECK(find(root / L"other\u3042", ".dmp").size() == 1 && !stdfs::exists(root / "unused"));

    // A start deletes all but the 10 newest reports, and nothing else
    const stdfs::path old = root / "old";
    stdfs::create_directories(old);
    for (int i = 10; i < 23; i++) {
        for (const char* extension : {".dmp", ".txt"}) {
            std::ofstream(old / ("ReplicaMonado-202701" + std::to_string(i) + "-120000-1" + extension)) << "old";
        }
    }
    std::ofstream(old / "another.dmp") << "not ours";
    std::ofstream(old / "ReplicaMonado-20270101-120000-1.txt") << "its dump could not be written";
    CHECK(runCopy("none", old) == 0);
    CHECK(find(old, ".dmp").size() == 11 && find(old, ".txt").size() == 10);
    CHECK(stdfs::exists(old / "another.dmp") && stdfs::exists(old / "ReplicaMonado-20270122-120000-1.dmp"));
    CHECK(!stdfs::exists(old / "ReplicaMonado-20270112-120000-1.dmp") && stdfs::exists(old / "ReplicaMonado-20270113-120000-1.dmp"));

    std::error_code error;
    stdfs::remove_all(root, error);
    return test::finish("test_crash_report");
}

#else // POSIX (macOS, Linux)

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace stdfs = std::filesystem;

__attribute__((noinline)) void writeToNowhere() { *reinterpret_cast<volatile int*>(0x10) = 1; }

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winfinite-recursion"
__attribute__((noinline)) int useAllStack(volatile int* last) {
    volatile int data[1000] = {*last};
    return useAllStack(data) + data[0];
}
#pragma clang diagnostic pop

__attribute__((noinline)) int breakDown(const std::string& how, const std::string& directory) {
    monado::crash_report::install(directory, "version of the test");
    if (how == "check_dir") {
        return monado::crash_report::getDirectory() == directory ? 0 : 2;
    }
    volatile int zero = 0;
    if (how == "access") writeToNowhere();
    if (how == "stack") return useAllStack(&zero);
    if (how == "worker_stack") {
        std::thread worker([] {
            monado::crash_report::installThreadStack();
            volatile int z = 0;
            useAllStack(&z);
        });
        worker.join();
    }
    if (how == "threads") {
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; i++) threads.emplace_back(&writeToNowhere);
        for (std::thread& thread : threads) thread.join();
    }
    if (how == "abort") std::abort();
    if (how == "bus") std::raise(SIGBUS);
    if (how == "ill") std::raise(SIGILL);
    if (how == "fpe") std::raise(SIGFPE);
    if (how == "trap") std::raise(SIGTRAP);
    return 0; // "none"
}

static std::string read(const stdfs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

static std::vector<stdfs::path> find(const stdfs::path& directory, const char* extension) {
    std::vector<stdfs::path> found;
    std::error_code error;
    for (const auto& entry : stdfs::directory_iterator(directory, error)) {
        if (entry.path().extension() == extension) found.push_back(entry.path());
    }
    return found;
}

static int runCopy(const char* argv0, const char* how, const stdfs::path& directory) {
    const pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        const std::string dirStr = directory.string();
        execl(argv0, argv0, how, dirStr.c_str(), nullptr);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    return status;
}

int main(int argc, char* argv[]) {
    if (argc == 3) {
        return breakDown(argv[1], argv[2]);
    }
    const stdfs::path root = stdfs::temp_directory_path() / ("monado_crash_" + std::to_string(getpid()));

    const struct {
        const char* how;
        int signal;
        int altSignal;
        const char* name;
        const char* altName;
    } kCrashes[] = {
        {"access", SIGSEGV, 0, "SIGSEGV", nullptr},
        {"stack", SIGSEGV, SIGBUS, "SIGSEGV", "SIGBUS"},
        {"worker_stack", SIGSEGV, SIGBUS, "SIGSEGV", "SIGBUS"},
        {"abort", SIGABRT, 0, "SIGABRT", nullptr},
        {"bus", SIGBUS, 0, "SIGBUS", nullptr},
        {"ill", SIGILL, 0, "SIGILL", nullptr},
        {"fpe", SIGFPE, 0, "SIGFPE", nullptr},
        {"trap", SIGTRAP, 0, "SIGTRAP", nullptr},
        {"threads", SIGSEGV, 0, "SIGSEGV", nullptr},
    };
    for (const auto& kind : kCrashes) {
        const stdfs::path directory = root / kind.how;
        const int status = runCopy(argv[0], kind.how, directory);
        const bool sigOk = WIFSIGNALED(status) &&
                           (WTERMSIG(status) == kind.signal ||
                            (kind.altSignal != 0 && WTERMSIG(status) == kind.altSignal));
        CHECK_NOTE(sigOk, kind.how);
        const auto reports = find(directory, ".txt");
        CHECK_NOTE(reports.size() == 1, kind.how);
        if (reports.size() != 1) continue;
        const std::string text = read(reports[0]);
        CHECK_NOTE(text.find("version of the test") != std::string::npos, kind.how);
        const bool nameOk = text.find(kind.name) != std::string::npos ||
                            (kind.altName != nullptr && text.find(kind.altName) != std::string::npos);
        CHECK_NOTE(nameOk, kind.how);
        CHECK_NOTE(text.find("Backtrace:") != std::string::npos, kind.how);
        if (test::s_failures != 0) std::fputs(text.c_str(), stderr);
    }

    // getDirectory() returns the installed directory.
    {
        const int status = runCopy(argv[0], "check_dir", root / "dir_check");
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }

    // MONADO_CRASH_DIR overrides the directory passed to install().
    const stdfs::path overrideDir = root / "other";
    setenv("MONADO_CRASH_DIR", overrideDir.c_str(), 1);
    const int overrideStatus = runCopy(argv[0], "abort", root / "unused");
    unsetenv("MONADO_CRASH_DIR");
    CHECK(WIFSIGNALED(overrideStatus) && WTERMSIG(overrideStatus) == SIGABRT);
    CHECK(find(overrideDir, ".txt").size() == 1 && !stdfs::exists(root / "unused"));

    // install() deletes all but the 10 newest ReplicaMonado-*.txt reports, and nothing else.
    const stdfs::path old = root / "old";
    stdfs::create_directories(old);
    for (int i = 10; i < 23; i++) {
        std::ofstream(old / ("ReplicaMonado-202701" + std::to_string(i) + "-120000-1.txt")) << "old";
    }
    std::ofstream(old / "another.txt") << "not ours";
    const int cleanStatus = runCopy(argv[0], "none", old);
    CHECK(WIFEXITED(cleanStatus) && WEXITSTATUS(cleanStatus) == 0);
    CHECK(find(old, ".txt").size() == 11);
    CHECK(stdfs::exists(old / "another.txt") && stdfs::exists(old / "ReplicaMonado-20270122-120000-1.txt"));
    CHECK(!stdfs::exists(old / "ReplicaMonado-20270112-120000-1.txt") &&
          stdfs::exists(old / "ReplicaMonado-20270113-120000-1.txt"));

    std::error_code error;
    stdfs::remove_all(root, error);
    return test::finish("test_crash_report");
}
#endif
