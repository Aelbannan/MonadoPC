// NAND: the console's internal storage, kept in a host directory (that of the profile, see save_root.hpp).
//
// The game sees the console's paths ("/title/.../data/name", "/tmp/name"); the host
// directory holds the same tree. "Async" calls do their work at once and invoke the
// callback before they return. As on the console, they return an error only for a request
// that cannot be issued; the outcome of the work goes to the callback alone.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/NAND.h>
#include <revolution/OS.h>

#include "host_path.hpp"
#include "save_root.hpp"

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <string.h>
#include <string>
#include <optional>
#include <vector>

namespace stdfs = std::filesystem;

namespace {

const size_t MAX_NAME = 12;
const u32 BLOCK_SIZE = 0x4000;

// The title's data directory; the last number is the game ID in ASCII ("SX4E").
#if defined(VERSION_EU)
#define HOME_DIR "/title/00010000/53583450/data"
#elif defined(VERSION_JP)
#define HOME_DIR "/title/00010000/5358344a/data"
#else
#define HOME_DIR "/title/00010000/53583445/data"
#endif

struct OpenFile {
    monado::FilePtr file;
    std::string path;
    u8 access;
};

struct State {
    stdfs::path root;
    std::string currentDir = HOME_DIR;
    std::vector<OpenFile> files; // indexed by NANDFileInfo::fd

    State() : root(monado::SaveRoot::get()) { prepare(); }

    void prepare() const {
        // Only a directory that has held our saves before may be cleaned: a wrong
        // MONADO_SAVE_DIR must not cost the player files that are not ours.
        std::error_code homeError;
        if (stdfs::is_directory(root / (HOME_DIR + 1), homeError)) {
            clearTmp();
        }

        // The console's system creates these.
        for (const char* dir : {HOME_DIR, "/tmp"}) {
            std::error_code error;
            stdfs::create_directories(root / (dir + 1), error);
            if (error) {
                OSReport("NAND: cannot create '%s': %s\n",
                         (root / (dir + 1)).u8string().c_str(), error.message().c_str());
            }
        }
    }

    // The console empties "/tmp" when it starts. A file left there by a run that was killed
    // makes the game's next NANDCreate of it fail, and with it all saving.
    void clearTmp() const {
        const stdfs::path tmp = root / "tmp";
        std::error_code error;
        // The system's own /tmp, or a link to somewhere else, is not the save directory's.
        const stdfs::path absolute = stdfs::absolute(tmp, error).lexically_normal();
        if (error || absolute.parent_path() == absolute.root_path() ||
            stdfs::symlink_status(tmp, error).type() != stdfs::file_type::directory) {
            return;
        }

        std::vector<stdfs::path> files;
        for (stdfs::directory_iterator it(tmp, error), end; !error && it != end;
             it.increment(error)) {
            // The game only makes plain files here; anything else stays.
            std::error_code statusError;
            if (it->symlink_status(statusError).type() == stdfs::file_type::regular) {
                files.push_back(it->path());
            }
        }
        for (const stdfs::path& file : files) {
            if (!stdfs::remove(file, error)) {
                OSReport("NAND: cannot delete '%s': %s\n", file.u8string().c_str(),
                         error.message().c_str());
            }
        }
    }

    stdfs::path toHost(const std::string& path) const {
        return path == "/" ? root : root / stdfs::u8path(path.substr(1));
    }

    bool hasOpenFiles() const {
        return std::any_of(files.begin(), files.end(), [](const OpenFile& f) { return f.file != nullptr; });
    }

    bool isInUse(const std::string& path) const {
        const std::string prefix = path + "/";
        return std::any_of(files.begin(), files.end(), [&](const OpenFile& f) {
            return f.file != nullptr &&
                   (f.path == path || f.path.compare(0, prefix.size(), prefix) == 0);
        });
    }

    OpenFile* find(const NANDFileInfo* info) {
        if (info->fd < 0 || static_cast<size_t>(info->fd) >= files.size() ||
            files[info->fd].file == nullptr) {
            return nullptr;
        }
        return &files[info->fd];
    }
};

// Never held during a callback: those may issue the next request.
std::mutex sMutex;

std::optional<State> sState; // from the first use on, so that nothing is made in a directory that is never used

State& getState() {
    if (!sState) {
        sState.emplace();
    }
    return *sState;
}

s32 toResult(const std::error_code& error) {
    if (!error) return NAND_RESULT_OK;
    if (error == std::errc::no_such_file_or_directory) return NAND_RESULT_NOEXISTS;
    if (error == std::errc::not_a_directory) return NAND_RESULT_NOEXISTS;
    if (error == std::errc::file_exists) return NAND_RESULT_EXISTS;
    if (error == std::errc::directory_not_empty) return NAND_RESULT_NOTEMPTY;
    if (error == std::errc::no_space_on_device) return NAND_RESULT_MAXBLOCKS;
    if (error == std::errc::permission_denied || error == std::errc::read_only_file_system) {
        return NAND_RESULT_ACCESS;
    }
    return NAND_RESULT_UNKNOWN;
}

// Makes a path absolute and removes ".", ".." and extra slashes; ".." stops at the root.
// Fails for paths that the console rejects before it issues a request.
s32 resolve(const State& state, const char* path, std::string& out) {
    if (path == nullptr || path[0] == '\0') {
        return NAND_RESULT_INVALID;
    }

    std::string full = path[0] == '/' ? path : state.currentDir + "/" + path;
    // These would mean something else to a Windows host.
    if (full.find_first_of("\\:") != std::string::npos) {
        return NAND_RESULT_INVALID;
    }

    out.clear();
    for (size_t pos = 0; pos < full.size();) {
        const size_t end = std::min(full.find('/', pos), full.size());
        const std::string part = full.substr(pos, end - pos);
        pos = end + 1;
        if (part == "..") {
            out.erase(out.empty() ? 0 : out.rfind('/'));
        } else if (!part.empty() && part != ".") {
            out += "/" + part;
        }
    }
    if (out.empty()) {
        out = "/";
    }

    // The caller's buffers have this size.
    if (out.size() >= FS_MAX_PATH) {
        return NAND_RESULT_INVALID;
    }
    // Belongs to the system.
    if (out.compare(0, 8, "/shared2") == 0) {
        return NAND_RESULT_ACCESS;
    }
    return NAND_RESULT_OK;
}

s32 finish(s32 result, NANDAsyncCallback callback, NANDCommandBlock* block) {
    block->callback = callback;
    if (callback != nullptr) {
        callback(result, block);
    }
    return NAND_RESULT_OK;
}

// Resolves the path, does the work under the lock, then reports through the callback.
template <typename Work>
s32 runOnPath(const char* path, NANDAsyncCallback callback, NANDCommandBlock* block, Work work) {
    s32 result;
    {
        std::lock_guard<std::mutex> lock(sMutex);
        State& state = getState();
        std::string absPath;
        result = resolve(state, path, absPath);
        if (result != NAND_RESULT_OK) {
            return result;
        }
        result = work(state, absPath);
    }
    return finish(result, callback, block);
}

s32 openFile(State& state, const std::string& path, NANDFileInfo* info, u8 mode) {
    if (mode < NAND_ACCESS_READ || mode > NAND_ACCESS_RW) {
        return NAND_RESULT_INVALID;
    }

    const stdfs::path host = state.toHost(path);
    std::error_code error;
    const stdfs::file_status status = stdfs::status(host, error);
    if (!stdfs::exists(status)) {
        return NAND_RESULT_NOEXISTS;
    }
    if (!stdfs::is_regular_file(status)) {
        return NAND_RESULT_INVALID;
    }

    monado::FilePtr file = monado::openHostFile(host, (mode & NAND_ACCESS_WRITE) != 0);
    if (file == nullptr) {
        return NAND_RESULT_ACCESS;
    }

    auto slot = std::find_if(state.files.begin(), state.files.end(),
                             [](const OpenFile& f) { return f.file == nullptr; });
    if (slot == state.files.end()) {
        slot = state.files.emplace(slot);
    }
    slot->file = std::move(file);
    slot->path = path;
    slot->access = mode;

    info->fd = static_cast<s32>(slot - state.files.begin());
    info->stage = 2;
    info->mark = 1;
    return NAND_RESULT_OK;
}

s32 closeFile(NANDFileInfo* info) {
    std::lock_guard<std::mutex> lock(sMutex);
    OpenFile* open = getState().find(info);
    if (open == nullptr) {
        return NAND_RESULT_INVALID;
    }
    info->stage = 7;
    info->mark = 2;
    return std::fclose(open->file.release()) == 0 ? NAND_RESULT_OK : NAND_RESULT_UNKNOWN;
}

s32 getLength(std::FILE* file) {
    const long pos = std::ftell(file);
    if (pos < 0 || std::fseek(file, 0, SEEK_END) != 0) {
        return NAND_RESULT_UNKNOWN;
    }
    const long length = std::ftell(file);
    if (length < 0 || std::fseek(file, pos, SEEK_SET) != 0) {
        return NAND_RESULT_UNKNOWN;
    }
    return static_cast<s32>(length);
}

s32 readLength(const NANDFileInfo* info, u32* out) {
    std::lock_guard<std::mutex> lock(sMutex);
    OpenFile* open = getState().find(info);
    if (open == nullptr) {
        return NAND_RESULT_INVALID;
    }
    const s32 length = getLength(open->file.get());
    if (length < 0) {
        return length;
    }
    if (out != nullptr) {
        *out = static_cast<u32>(length);
    }
    return NAND_RESULT_OK;
}

s32 readFile(const NANDFileInfo* info, void* buf, u32 len) {
    std::lock_guard<std::mutex> lock(sMutex);
    OpenFile* open = getState().find(info);
    if (open == nullptr) {
        return NAND_RESULT_INVALID;
    }
    if (!(open->access & NAND_ACCESS_READ)) {
        return NAND_RESULT_ACCESS;
    }

    std::FILE* file = open->file.get();
    // C requires a seek when a stream turns from writing to reading.
    std::fseek(file, 0, SEEK_CUR);
    std::clearerr(file);
    const size_t count = std::fread(buf, 1, len, file);
    return std::ferror(file) ? NAND_RESULT_UNKNOWN : static_cast<s32>(count);
}

s32 writeFile(const NANDFileInfo* info, const void* buf, u32 len) {
    std::lock_guard<std::mutex> lock(sMutex);
    OpenFile* open = getState().find(info);
    if (open == nullptr) {
        return NAND_RESULT_INVALID;
    }
    if (!(open->access & NAND_ACCESS_WRITE)) {
        return NAND_RESULT_ACCESS;
    }

    std::FILE* file = open->file.get();
    std::fseek(file, 0, SEEK_CUR);
    // Flush at once, so that a full disk fails this call and not a later one.
    if (std::fwrite(buf, 1, len, file) != len || std::fflush(file) != 0) {
        return toResult(std::error_code(errno, std::generic_category())) == NAND_RESULT_MAXBLOCKS
                   ? NAND_RESULT_MAXBLOCKS
                   : NAND_RESULT_UNKNOWN;
    }
    return static_cast<s32>(len);
}

s32 seekFile(const NANDFileInfo* info, s32 offset, NANDSeekMode whence) {
    std::lock_guard<std::mutex> lock(sMutex);
    OpenFile* open = getState().find(info);
    if (open == nullptr) {
        return NAND_RESULT_INVALID;
    }

    std::FILE* file = open->file.get();
    const s32 length = getLength(file);
    if (length < 0) {
        return length;
    }

    s64 pos = offset;
    switch (whence) {
    case NAND_SEEK_BEG: break;
    case NAND_SEEK_CUR: pos += std::ftell(file); break;
    case NAND_SEEK_END: pos += length; break;
    default: return NAND_RESULT_INVALID;
    }
    // Unlike the host, the console does not seek past the end.
    if (pos < 0 || pos > length) {
        return NAND_RESULT_INVALID;
    }
    return std::fseek(file, static_cast<long>(pos), SEEK_SET) == 0 ? static_cast<s32>(pos)
                                                                 : NAND_RESULT_UNKNOWN;
}

// Whether the entry can be on a console: this keeps files of the host's own, such as
// ".DS_Store", out of the game's lists, whose slots only fit names of this length.
bool isNandName(const std::string& name) { return name.size() <= MAX_NAME && name[0] != '.'; }

s32 readDir(State& state, const std::string& path, char* nameList, u32* num) {
    const stdfs::path host = state.toHost(path);
    std::error_code error;
    const stdfs::file_status status = stdfs::status(host, error);
    if (!stdfs::exists(status)) {
        return NAND_RESULT_NOEXISTS;
    }
    if (!stdfs::is_directory(status)) {
        return NAND_RESULT_INVALID;
    }

    std::vector<std::string> names;
    for (stdfs::directory_iterator it(host, error), end; !error && it != end;
         it.increment(error)) {
        const std::string name = it->path().filename().u8string();
        if (isNandName(name)) {
            names.push_back(name);
        }
    }
    if (error) {
        return toResult(error);
    }

    // With a list, `num` holds its room on entry. The names are packed one after another.
    if (nameList != nullptr) {
        std::sort(names.begin(), names.end());
        if (names.size() > *num) {
            names.resize(*num);
        }
        for (const std::string& name : names) {
            memcpy(nameList, name.c_str(), name.size() + 1);
            nameList += name.size() + 1;
        }
    }
    *num = static_cast<u32>(names.size());
    return NAND_RESULT_OK;
}

// Adds up the blocks and the entries of a directory, itself included.
void addUsage(const stdfs::path& dir, u32& blocks, u32& inodes) {
    std::error_code error;
    if (!stdfs::is_directory(dir, error)) {
        return;
    }
    inodes++;
    for (stdfs::recursive_directory_iterator it(dir, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code entryError;
        inodes++;
        if (it->is_regular_file(entryError)) {
            const auto size = it->file_size(entryError);
            if (!entryError) {
                blocks += static_cast<u32>((size + BLOCK_SIZE - 1) / BLOCK_SIZE);
            }
        }
    }
}

void storeBE16(u8* out, u16 value) {
    out[0] = static_cast<u8>(value >> 8);
    out[1] = static_cast<u8>(value);
}

void storeBE32(u8* out, u32 value) {
    storeBE16(out, static_cast<u16>(value >> 16));
    storeBE16(out + 2, static_cast<u16>(value));
}

// Writes a text of the banner as UTF-16BE. wchar_t is wider on most hosts: the caller
// passes u16 arrays through a cast, so read them as such.
void writeBannerText(u8* dst, const wchar_t* text) {
    const u8* src = reinterpret_cast<const u8*>(text);
    for (int i = 0; i < NAND_BANNER_TITLE_MAX; i++) {
        u16 unit;
        memcpy(&unit, src + i * sizeof(unit), sizeof(unit));
        if (i == 0 && unit == 0) {
            storeBE16(dst, ' ');
        }
        if (unit == 0) {
            break;
        }
        storeBE16(dst + i * sizeof(unit), unit);
    }
}

} // namespace

bool monado::fs::switchSaveRoot(const stdfs::path& directory) {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sState && sState->hasOpenFiles()) {
        return false;
    }
    monado::SaveRoot::set(directory);
    sState.emplace();
    return true;
}

extern "C" {

s32 NANDOpen(const char* path, NANDFileInfo* info, u8 mode) {
    std::lock_guard<std::mutex> lock(sMutex);
    State& state = getState();
    std::string absPath;
    const s32 result = resolve(state, path, absPath);
    return result != NAND_RESULT_OK ? result : openFile(state, absPath, info, mode);
}

s32 NANDOpenAsync(const char* path, NANDFileInfo* info, u8 mode, NANDAsyncCallback callback,
                  NANDCommandBlock* block) {
    block->info = info;
    return runOnPath(path, callback, block, [&](State& state, const std::string& absPath) {
        return openFile(state, absPath, info, mode);
    });
}

s32 NANDClose(NANDFileInfo* info) {
    return info->mark == 1 ? closeFile(info) : static_cast<s32>(NAND_RESULT_INVALID);
}

s32 NANDCloseAsync(NANDFileInfo* info, NANDAsyncCallback callback, NANDCommandBlock* block) {
    if (info->mark != 1) {
        return NAND_RESULT_INVALID;
    }
    block->info = info;
    return finish(closeFile(info), callback, block);
}

s32 NANDRead(NANDFileInfo* info, void* buf, u32 len) { return readFile(info, buf, len); }

s32 NANDReadAsync(NANDFileInfo* info, void* buf, u32 len, NANDAsyncCallback callback,
                  NANDCommandBlock* block) {
    return finish(readFile(info, buf, len), callback, block);
}

s32 NANDWrite(NANDFileInfo* info, const void* buf, u32 len) { return writeFile(info, buf, len); }

s32 NANDWriteAsync(NANDFileInfo* info, const void* buf, u32 len, NANDAsyncCallback callback,
                   NANDCommandBlock* block) {
    return finish(writeFile(info, buf, len), callback, block);
}

s32 NANDSeek(NANDFileInfo* info, s32 offset, NANDSeekMode whence) {
    return seekFile(info, offset, whence);
}

s32 NANDGetLength(NANDFileInfo* info, u32* length) { return readLength(info, length); }

// Despite its name this gives the length of the file: retail stores the length through
// `pos`, and the game uses it to tell whether the file is empty.
s32 NANDTellAsync(NANDFileInfo* info, u32* pos, NANDAsyncCallback callback,
                  NANDCommandBlock* block) {
    return finish(readLength(info, pos), callback, block);
}

s32 NANDCreateAsync(const char* path, u8 perm, u8, NANDAsyncCallback callback,
                    NANDCommandBlock* block) {
    if (!(perm & NAND_PERM_RUSR)) {
        return NAND_RESULT_INVALID;
    }
    return runOnPath(path, callback, block, [](State& state, const std::string& absPath) -> s32 {
        const stdfs::path host = state.toHost(absPath);
        std::error_code error;
        if (stdfs::exists(host, error)) {
            return NAND_RESULT_EXISTS;
        }
        if (!stdfs::is_directory(host.parent_path(), error)) {
            return NAND_RESULT_NOEXISTS;
        }
#ifdef _WIN32
        monado::FilePtr file(_wfopen(host.c_str(), L"wb"));
#else
        monado::FilePtr file(std::fopen(host.c_str(), "wb"));
#endif
        return file != nullptr ? NAND_RESULT_OK : NAND_RESULT_ACCESS;
    });
}

s32 NANDCreateDirAsync(const char* path, u8 perm, u8, NANDAsyncCallback callback,
                       NANDCommandBlock* block) {
    if (!(perm & NAND_PERM_RUSR)) {
        return NAND_RESULT_INVALID;
    }
    return runOnPath(path, callback, block, [](State& state, const std::string& absPath) -> s32 {
        std::error_code error;
        if (stdfs::create_directory(state.toHost(absPath), error)) {
            return NAND_RESULT_OK;
        }
        return error ? toResult(error) : static_cast<s32>(NAND_RESULT_EXISTS);
    });
}

// Deletes a file, or a directory with everything in it.
s32 NANDDeleteAsync(const char* path, NANDAsyncCallback callback, NANDCommandBlock* block) {
    return runOnPath(path, callback, block, [](State& state, const std::string& absPath) -> s32 {
        if (absPath == "/") {
            return NAND_RESULT_ACCESS;
        }
        if (state.isInUse(absPath)) {
            return NAND_RESULT_OPENFD;
        }
        std::error_code error;
        const auto removed = stdfs::remove_all(state.toHost(absPath), error);
        if (error) {
            return toResult(error);
        }
        return removed != 0 ? NAND_RESULT_OK : NAND_RESULT_NOEXISTS;
    });
}

// Moves into the directory `to`, under the same name, over any file already there.
s32 NANDMoveAsync(const char* from, const char* to, NANDAsyncCallback callback,
                  NANDCommandBlock* block) {
    s32 result;
    {
        std::lock_guard<std::mutex> lock(sMutex);
        State& state = getState();
        std::string absFrom;
        std::string absTo;
        result = resolve(state, from, absFrom);
        if (result == NAND_RESULT_OK) {
            result = resolve(state, to, absTo);
        }
        if (result == NAND_RESULT_OK && absFrom == "/") {
            result = NAND_RESULT_INVALID;
        }
        if (result != NAND_RESULT_OK) {
            return result;
        }

        const std::string target =
            (absTo == "/" ? "" : absTo) + absFrom.substr(absFrom.rfind('/'));
        if (state.isInUse(absFrom) || state.isInUse(target)) {
            result = NAND_RESULT_OPENFD;
        } else {
            std::error_code error;
            stdfs::rename(state.toHost(absFrom), state.toHost(target), error);
            result = toResult(error);
        }
    }
    return finish(result, callback, block);
}

s32 NANDReadDirAsync(const char* path, char* nameList, u32* num, NANDAsyncCallback callback,
                     NANDCommandBlock* block) {
    return runOnPath(path, callback, block, [&](State& state, const std::string& absPath) {
        return readDir(state, absPath, nameList, num);
    });
}

s32 NANDChangeDirAsync(const char* path, NANDAsyncCallback callback, NANDCommandBlock* block) {
    return runOnPath(path, callback, block, [](State& state, const std::string& absPath) -> s32 {
        u32 num = 0;
        const s32 result = readDir(state, absPath, nullptr, &num);
        if (result == NAND_RESULT_OK) {
            state.currentDir = absPath;
        }
        return result;
    });
}

s32 NANDGetHomeDir(char* out) {
    strcpy(out, HOME_DIR);
    return NAND_RESULT_OK;
}

s32 NANDGetCurrentDir(char* out) {
    std::lock_guard<std::mutex> lock(sMutex);
    strcpy(out, getState().currentDir.c_str());
    return NAND_RESULT_OK;
}

// Applies the console's limits, on the title's own data and on all user data.
s32 NANDCheckAsync(u32 neededBlocks, u32 neededFiles, u32* answer, NANDAsyncCallback callback,
                   NANDCommandBlock* block) {
    u32 homeBlocks = 0;
    u32 homeInodes = 0;
    u32 userBlocks = 0;
    u32 userInodes = 0;
    {
        std::lock_guard<std::mutex> lock(sMutex);
        const State& state = getState();
        addUsage(state.toHost(HOME_DIR), homeBlocks, homeInodes);
        for (const char* dir :
             {"/meta", "/ticket", "/title/00010000", "/title/00010001", "/title/00010003",
              "/title/00010004", "/title/00010005", "/title/00010006", "/title/00010007",
              "/shared2/title"}) {
            addUsage(state.toHost(dir), userBlocks, userInodes);
        }
    }

    *answer = 0;
    if (homeBlocks + neededBlocks > 0x400) *answer |= NAND_CHECK_TOO_MANY_APP_BLOCKS;
    if (homeInodes + neededFiles > 0x21) *answer |= NAND_CHECK_TOO_MANY_APP_FILES;
    if (userBlocks + neededBlocks > 0x4400) *answer |= NAND_CHECK_TOO_MANY_USER_BLOCKS;
    if (userInodes + neededFiles > 0xFA0) *answer |= NAND_CHECK_TOO_MANY_USER_FILES;
    return finish(NAND_RESULT_OK, callback, block);
}

// The first NAND call does the same, for a game that never calls this.
s32 NANDInit(void) {
    std::lock_guard<std::mutex> lock(sMutex);
    getState();
    return NAND_RESULT_OK;
}

// Makes the bytes of a banner.bin, big-endian and at the console's offsets, because the
// game writes the struct to the file as it is. The members of NANDBanner cannot be used:
// with a wider wchar_t they stand elsewhere. CNBanner::load fills in the rest.
void NANDInitBanner(NANDBanner* banner, u32 flags, const wchar_t* title,
                    const wchar_t* subtitle) {
    memset(banner, 0, sizeof(NANDBanner));
    u8* file = reinterpret_cast<u8*>(banner);
    storeBE32(file, 0x5749424E); // "WIBN"
    storeBE32(file + 0x4, flags);
    writeBannerText(file + 0x20, title);
    writeBannerText(file + 0x60, subtitle);
}

} // extern "C"
