// DVD: the disc's files, read from a host directory (MONADO_DATA_DIR).
//
// The directory is scanned once, on first use, into a table that gives every file and
// folder its entry number. Reads finish before the call returns, "async" ones too.
//
// DVDFileInfo keeps the entry number in `offset` and owns no host resource. nw4r copies
// these structures by value and CriWare clears them with memset, so a file handle in
// them would leak or be closed twice.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/DVD.h>
#include <revolution/OS.h>

#include "host_path.hpp"

#include <algorithm>
#include <mutex>
#include <string.h>
#include <string>
#include <vector>

namespace stdfs = std::filesystem;

namespace {

struct Entry {
    std::string name; // lower case
    stdfs::path path;
    u32 parent;
    u32 size;
    bool isFolder;
    std::vector<u32> children;
};

// Entry 0 is the root. Never changes after the scan.
std::vector<Entry> sEntries;
std::once_flag sScanOnce;

// Deep enough for the disc; stops at symbolic links that form a loop.
const int MAX_DEPTH = 16;

// The disc's file table ignores case, ASCII only.
char toLower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

void scanFolder(u32 folder, int depth) {
    std::vector<Entry> found;
    std::error_code error;

    for (stdfs::directory_iterator it(sEntries[folder].path, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code entryError;
        Entry entry = {};
        entry.path = it->path();
        entry.name = entry.path.filename().u8string();
        std::transform(entry.name.begin(), entry.name.end(), entry.name.begin(), toLower);
        entry.parent = folder;
        entry.isFolder = it->is_directory(entryError);
        if (!entry.isFolder) {
            const auto size = it->file_size(entryError);
            // No file on a disc is this large, and sizes are 32-bit.
            if (entryError || size > 0x7FFFFFFF) {
                continue;
            }
            entry.size = static_cast<u32>(size);
        }
        found.push_back(std::move(entry));
    }

    // The host lists files in any order; entry numbers should not depend on it.
    std::sort(found.begin(), found.end(),
              [](const Entry& a, const Entry& b) { return a.name < b.name; });

    for (Entry& entry : found) {
        const u32 entrynum = static_cast<u32>(sEntries.size());
        const bool isFolder = entry.isFolder;
        sEntries.push_back(std::move(entry));
        sEntries[folder].children.push_back(entrynum);
        if (isFolder && depth < MAX_DEPTH) {
            scanFolder(entrynum, depth + 1);
        }
    }
}

const std::vector<Entry>& getEntries() {
    std::call_once(sScanOnce, [] {
        Entry root = {};
        root.path = monado::getRootDir("MONADO_DATA_DIR", "./orig/us/files");
        root.isFolder = true;
        const std::string name = root.path.u8string();
        sEntries.push_back(std::move(root));
        scanFolder(0, 0);
        if (sEntries.size() == 1) {
            OSReport("DVD: no files in '%s'. Set MONADO_DATA_DIR to the disc's files.\n",
                     name.c_str());
        }
    });
    return sEntries;
}

void setState(DVDCommandBlock& block, s32 state, u32 transferred) {
    block.transferSize = transferred;
    block.transferTotal = transferred;
    block.state = state;
}

bool isValidRead(const DVDFileInfo* info, s32 size, s32 offset) {
    // Sizes are multiples of 32, so a read may go past the end of the file by less than that.
    if (size >= 0 && offset >= 0 && static_cast<u32>(offset) <= info->size &&
        static_cast<s64>(offset) + size < static_cast<s64>(info->size) + 32) {
        return true;
    }
    OSReport("DVD: read of %d bytes at %d is out of the file (%u bytes)\n", size, offset,
             info->size);
    return false;
}

// Reads and leaves the outcome in the command block. Returns the transferred size, which
// counts the padding after the end of the file as the drive does, or an error.
s32 readFile(DVDFileInfo* info, void* dst, s32 size, s32 offset) {
    const std::vector<Entry>& entries = getEntries();
    DVDCommandBlock& block = info->block;

    block.addr = dst;
    block.length = static_cast<u32>(size);
    block.offset = static_cast<u32>(offset);
    setState(block, DVD_STATE_BUSY, 0);

    if (info->offset < entries.size() && !entries[info->offset].isFolder) {
        const Entry& entry = entries[info->offset];
        const size_t wanted = std::min<size_t>(size, info->size - offset);
        monado::FilePtr file = monado::openHostFile(entry.path, false);

        if (file != nullptr && std::fseek(file.get(), offset, SEEK_SET) == 0 &&
            std::fread(dst, 1, wanted, file.get()) == wanted) {
            memset(static_cast<u8*>(dst) + wanted, 0, size - wanted);
            setState(block, DVD_STATE_IDLE, static_cast<u32>(size));
            return size;
        }
        OSReport("DVD: cannot read '%s'\n", entry.path.u8string().c_str());
    }

    setState(block, DVD_STATE_FATAL, 0);
    return DVD_RESULT_FATAL_ERROR;
}

} // namespace

extern "C" {

void DVDInit(void) { getEntries(); }

s32 DVDConvertPathToEntrynum(const char* path) {
    const std::vector<Entry>& entries = getEntries();
    u32 current = 0;

    while (*path != '\0') {
        if (*path == '/') {
            current = 0;
            path++;
            continue;
        }

        size_t length = strcspn(path, "/");
        const bool isLast = path[length] == '\0';
        std::string name(path, length);
        std::transform(name.begin(), name.end(), name.begin(), toLower);

        if (name == "..") {
            current = entries[current].parent;
        } else if (name != ".") {
            const std::vector<u32>& children = entries[current].children;
            const auto found = std::find_if(children.begin(), children.end(), [&](u32 child) {
                return (isLast || entries[child].isFolder) && entries[child].name == name;
            });
            if (found == children.end()) {
                return -1;
            }
            current = *found;
        }

        path += isLast ? length : length + 1;
    }
    return static_cast<s32>(current);
}

BOOL DVDFastOpen(s32 entrynum, DVDFileInfo* info) {
    const std::vector<Entry>& entries = getEntries();
    if (entrynum < 0 || static_cast<size_t>(entrynum) >= entries.size() ||
        entries[entrynum].isFolder) {
        return FALSE;
    }

    info->offset = static_cast<u32>(entrynum);
    info->size = entries[entrynum].size;
    info->callback = nullptr;
    setState(info->block, DVD_STATE_IDLE, 0);
    return TRUE;
}

BOOL DVDOpen(const char* path, DVDFileInfo* info) {
    const s32 entrynum = DVDConvertPathToEntrynum(path);
    if (entrynum < 0) {
        OSReport("Warning: DVDOpen(): file '%s' was not found.\n", path);
        return FALSE;
    }
    return DVDFastOpen(entrynum, info);
}

BOOL DVDClose(DVDFileInfo* info) {
    DVDCancel(&info->block);
    return TRUE;
}

BOOL DVDReadAsyncPrio(DVDFileInfo* info, void* dst, s32 size, s32 offset,
                      DVDAsyncCallback callback, s32) {
    info->callback = callback;
    if (!isValidRead(info, size, offset)) {
        setState(info->block, DVD_STATE_FATAL, 0);
        return FALSE;
    }

    const s32 result = readFile(info, dst, size, offset);
    if (callback != nullptr) {
        callback(result, info);
    }
    return TRUE;
}

s32 DVDReadPrio(DVDFileInfo* info, void* dst, s32 size, s32 offset, s32) {
    if (!isValidRead(info, size, offset)) {
        setState(info->block, DVD_STATE_FATAL, 0);
        return DVD_RESULT_FATAL_ERROR;
    }
    return readFile(info, dst, size, offset);
}

// No command is ever in flight, so this only clears the error of a failed one.
s32 DVDCancel(DVDCommandBlock* block) {
    block->state = DVD_STATE_IDLE;
    return DVD_RESULT_GOOD;
}

s32 DVDGetDriveStatus(void) { return DVD_STATE_IDLE; }

s32 DVDGetCommandBlockStatus(const DVDCommandBlock* block) { return block->state; }

u32 DVDGetTransferredSize(DVDCommandBlock* block) { return block->transferTotal; }

} // extern "C"
