#pragma once

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>

namespace monado {

// The directory named by the environment variable, or `fallback` if it is unset or empty.
inline std::filesystem::path getRootDir(const char* variable, const char* fallback) {
    const char* value = std::getenv(variable);
    return std::filesystem::path(value != nullptr && value[0] != '\0' ? value : fallback);
}

struct FileCloser {
    void operator()(std::FILE* file) const { std::fclose(file); }
};
using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

// `update` opens an existing file for writing too. Neither mode creates or truncates.
inline FilePtr openHostFile(const std::filesystem::path& path, bool update) {
#ifdef _WIN32
    return FilePtr(_wfopen(path.c_str(), update ? L"r+b" : L"rb"));
#else
    return FilePtr(std::fopen(path.c_str(), update ? "r+b" : "rb"));
#endif
}

} // namespace monado
