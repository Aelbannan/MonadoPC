// Crashes copies of itself in different ways and looks at the reports that they leave.

#include "monado/util/crash_report.hpp"
#include "test_support.hpp"

#include <cstdio>

#ifndef _WIN32
int main() { return 0; } // the reports are only for Windows
#else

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
#endif
