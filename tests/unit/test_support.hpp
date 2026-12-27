#pragma once

// The few things that the unit tests share. Not assert(): release builds leave it out.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace test {

// Threads of the tests check too
inline std::atomic<int> s_checks{0};
inline std::atomic<int> s_failures{0};

inline bool check(bool passed, const char* expression, const std::string& note, const char* file, int line) {
    s_checks++;
    if (!passed) {
        s_failures++;
        std::printf("%s:%d: FAILED: %s%s%s\n", file, line, expression, note.empty() ? "" : " -- ", note.c_str());
    }
    return passed;
}

// For the end of main().
inline int finish(const char* name) {
    std::printf("%s: %d checks, %d failed\n", name, s_checks.load(), s_failures.load());
    return s_failures == 0 && s_checks > 0 ? 0 : 1;
}

// A new directory that is gone with the object.
class TempDir {
public:
    TempDir() {
        std::random_device random;
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        mPath = std::filesystem::temp_directory_path() /
                ("monado_test_" + std::to_string(random()) + "_" + std::to_string(time));
        std::filesystem::create_directories(mPath);
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(mPath, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return mPath; }

private:
    std::filesystem::path mPath;
};

} // namespace test

// Both go on after a failure and return whether the check passed. NOTE says which case of a loop it was.
#define CHECK(expression) ::test::check(static_cast<bool>(expression), #expression, "", __FILE__, __LINE__)
#define CHECK_NOTE(expression, note) \
    ::test::check(static_cast<bool>(expression), #expression, note, __FILE__, __LINE__)
