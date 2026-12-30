#pragma once

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>

namespace monado {

// The directory named by the environment variable, or `fallback` if it is unset or empty.
inline std::filesystem::path getRootDir(const char* variable, const char* fallback) {
    const char* value = std::getenv(variable);
    return std::filesystem::path(value != nullptr && value[0] != '\0' ? value : fallback);
}

// Where the save files are: those of the current profile, or MONADO_SAVE_DIR as long as nobody has called
// fs::switchSaveRoot. Any thread may ask.
class SaveRoot {
public:
    static std::filesystem::path get() {
        SaveRoot& root = instance();
        std::lock_guard<std::mutex> lock(root.mMutex);
        return root.mPath.empty() ? getRootDir("MONADO_SAVE_DIR", "./saves/nand") : root.mPath;
    }
    // Only for switchSaveRoot and tests: open files stay where they are
    static void set(const std::filesystem::path& path) {
        SaveRoot& root = instance();
        std::lock_guard<std::mutex> lock(root.mMutex);
        root.mPath = path;
    }

private:
    static SaveRoot& instance() {
        static SaveRoot root;
        return root;
    }
    std::mutex mMutex;
    std::filesystem::path mPath;
};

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

// In one step, so that a crash leaves the old file or the new one.
inline bool writeHostFile(const std::filesystem::path& path, const std::string& data) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
#ifdef _WIN32
    FilePtr file(_wfopen(temporary.c_str(), L"wb"));
#else
    FilePtr file(std::fopen(temporary.c_str(), "wb"));
#endif
    if (file == nullptr) {
        return false;
    }
    const bool isWritten = std::fwrite(data.data(), 1, data.size(), file.get()) == data.size();
    const bool isClosed = std::fclose(file.release()) == 0;
    std::error_code error;
    if (isWritten && isClosed) {
        std::filesystem::rename(temporary, path, error);
        if (!error) {
            return true;
        }
    }
    std::filesystem::remove(temporary, error);
    return false;
}

} // namespace monado
