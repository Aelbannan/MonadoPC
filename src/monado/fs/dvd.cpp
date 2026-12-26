// DVD: the disc's files, read from a disc image or from a host directory. The first of these
// that has files is used:
//
// 1. the disc image MONADO_DISC_PATH
// 2. the directory MONADO_DATA_DIR
// 3. the directory ./orig/us/files
// 4. the first disc image in ./orig/us
//
// Builds without nod (MONADO_HAS_NOD) only read directories.
//
// The source is scanned once, on first use, into a table that gives every file and
// folder its entry number. Reads finish before the call returns, "async" ones too.
//
// DVDFileInfo keeps the entry number in `offset` and owns no host resource. nw4r copies
// these structures by value and CriWare clears them with memset, so a file handle in
// them would leak or be closed twice.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/DVD.h>
#include <revolution/OS.h>

#include "disc_nod.hpp"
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
    stdfs::path path; // directory mode only
    u32 nodFstIndex;  // disc image mode only: the node in the disc's own table
    u32 parent;
    u32 size;
    bool isFolder;
    std::vector<u32> children;
};

// Entry 0 is the root. Never changes after the scan.
std::vector<Entry> sEntries;
// Whether the entries are files of the mounted disc image.
bool sIsDiscImage;
std::once_flag sScanOnce;

// Deep enough for the disc; stops at symbolic links that form a loop.
const int MAX_DEPTH = 16;

// No file on a disc is larger, and the game's sizes and offsets are signed.
const u32 MAX_FILE_SIZE = 0x7FFFFFFF;

// The disc's file table ignores case, ASCII only.
char toLower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

void toLower(std::string& name) {
    std::transform(name.begin(), name.end(), name.begin(),
                   [](char c) { return toLower(c); });
}

void scanFolder(u32 folder, int depth) {
    std::vector<Entry> found;
    std::error_code error;

    for (stdfs::directory_iterator it(sEntries[folder].path, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code entryError;
        Entry entry = {};
        entry.path = it->path();
        entry.name = entry.path.filename().u8string();
        toLower(entry.name);
        entry.parent = folder;
        entry.isFolder = it->is_directory(entryError);
        if (!entry.isFolder) {
            const auto size = it->file_size(entryError);
            if (entryError || size > MAX_FILE_SIZE) {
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

void resetEntries(const stdfs::path& rootPath) {
    Entry root = {};
    root.path = rootPath;
    root.isFolder = true;
    sEntries.clear();
    sEntries.push_back(std::move(root));
}

void reportEntries() {
    const size_t folders = std::count_if(sEntries.begin(), sEntries.end(),
                                         [](const Entry& entry) { return entry.isFolder; });
    OSReport("DVD: indexed %zu files and %zu folders\n", sEntries.size() - folders,
             folders - 1); // without the root
}

// Fills the table from a directory. False if it has no files.
bool useDirectory(const stdfs::path& path) {
    resetEntries(path);
    scanFolder(0, 0);
    if (sEntries.size() == 1) {
        return false;
    }
    OSReport("DVD: using the directory '%s'\n", path.u8string().c_str());
    reportEntries();
    return true;
}

// Fills the table from a disc image. False if it cannot be read.
bool useDiscImage(const stdfs::path& path) {
    if (!monado::disc::mount(path)) {
        return false;
    }
    resetEntries({});
    sIsDiscImage = true;

    // The open folders from the root to the current one, with the node index where each ends.
    struct OpenFolder {
        u32 entrynum;
        u32 end;
    };
    std::vector<OpenFolder> open = { { 0, 0xFFFFFFFF } };

    monado::disc::forEachNode([&](const monado::disc::Node& node) {
        while (node.index >= open.back().end) {
            open.pop_back();
        }
        if (!node.isFolder && node.size > MAX_FILE_SIZE) {
            return;
        }

        const u32 entrynum = static_cast<u32>(sEntries.size());
        const u32 parent = open.back().entrynum;
        Entry entry = {};
        entry.name = node.name;
        toLower(entry.name);
        entry.nodFstIndex = node.index;
        entry.parent = parent;
        entry.size = node.isFolder ? 0 : node.size;
        entry.isFolder = node.isFolder;
        sEntries.push_back(std::move(entry));
        sEntries[parent].children.push_back(entrynum);
        if (node.isFolder) {
            open.push_back({ entrynum, node.size });
        }
    });
    reportEntries();
    return true;
}

// The first disc image in the folder by name, or an empty path.
stdfs::path findDiscImage(const stdfs::path& folder) {
    static const char* const EXTENSIONS[] = { ".rvz", ".iso", ".wbfs", ".gcz", ".wia" };
    stdfs::path first;
    std::error_code error;

    for (stdfs::directory_iterator it(folder, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code entryError;
        std::string extension = it->path().extension().u8string();
        toLower(extension);
        if (std::find(std::begin(EXTENSIONS), std::end(EXTENSIONS), extension) !=
                std::end(EXTENSIONS) &&
            it->is_regular_file(entryError) && (first.empty() || it->path() < first)) {
            first = it->path();
        }
    }
    return first;
}

void scanSource() {
    const stdfs::path image = monado::getRootDir("MONADO_DISC_PATH", "");
    if (!image.empty() && useDiscImage(image)) {
        return;
    }

    const stdfs::path directory = monado::getRootDir("MONADO_DATA_DIR", "");
    if (!directory.empty()) {
        if (useDirectory(directory)) {
            return;
        }
        OSReport("DVD: no files in '%s' (MONADO_DATA_DIR)\n", directory.u8string().c_str());
    }

    if (useDirectory("./orig/us/files")) {
        return;
    }

    const stdfs::path found = findDiscImage("./orig/us");
    if (!found.empty() && useDiscImage(found)) {
        return;
    }

    resetEntries({});
    OSReport("DVD: no game files. Set MONADO_DISC_PATH to a disc image or MONADO_DATA_DIR to the "
             "disc's files.\n");
}

const std::vector<Entry>& getEntries() {
    std::call_once(sScanOnce, scanSource);
    return sEntries;
}

// Reads exactly `size` bytes of the file.
bool readEntry(const Entry& entry, void* dst, size_t size, s32 offset) {
    if (sIsDiscImage) {
        return monado::disc::read(entry.nodFstIndex, dst, size, static_cast<u32>(offset));
    }
    monado::FilePtr file = monado::openHostFile(entry.path, false);
    return file != nullptr && std::fseek(file.get(), offset, SEEK_SET) == 0 &&
           std::fread(dst, 1, size, file.get()) == size;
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

        if (readEntry(entry, dst, wanted, offset)) {
            memset(static_cast<u8*>(dst) + wanted, 0, size - wanted);
            setState(block, DVD_STATE_IDLE, static_cast<u32>(size));
            return size;
        }
        OSReport("DVD: cannot read %zu bytes at %d of '%s'\n", wanted, offset,
                 entry.name.c_str());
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
        toLower(name);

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
