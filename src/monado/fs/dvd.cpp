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
// folder its entry number.
//
// DVDReadPrio reads on the calling thread. DVDReadAsyncPrio leaves the read to one worker thread,
// which takes them one after another, as the drive does: unpacking a disc image takes long enough
// to be seen in the picture. The interrupt lock guards the queue and the command blocks, and the
// callbacks run under it like the interrupt handlers they are on the Wii.
//
// DVDFileInfo keeps the entry number in `offset` and owns no host resource. nw4r copies
// these structures by value and CriWare clears them with memset, so a file handle in
// them would leak or be closed twice.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/DVD.h>
#include <revolution/OS.h>

#include "../os/os_internal.hpp"
#include "../../../include/monado/disc_read.hpp"
#include "disc_nod.hpp"
#include "host_path.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

namespace stdfs = std::filesystem;

using monado::os::InterruptLock;

namespace {

std::atomic<u32> s_readDelay{0}; // in ms
std::atomic<u32> s_delayedReads{0};

struct Entry {
    std::string name; // lower case
    stdfs::path path; // directory mode only
    u32 nodFstIndex;  // disc image mode only: the node in the disc's own table
    u32 parent;
    u32 size;
    bool isFolder;
    std::vector<u32> children;
};

// Entry 0 is the root. Never changes after the scan. Never destroyed: the worker thread may still
// read while the process exits.
std::vector<Entry>& sEntries = *new std::vector<Entry>;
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

// The interrupt lock must be held. DVDGetTransferredSize stays at 0 until the caller knows the new
// state, see DVDGetCommandBlockStatus.
void setState(DVDCommandBlock& block, s32 state, u32 transferred) {
    block.transferSize = transferred;
    block.transferTotal = 0;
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

// Reads `size` bytes, of which those after the end of the file are zero. Gives up between two
// chunks once `isCanceled` says so. The interrupt lock must not be held.
enum class ReadResult { Done, Failed, Canceled };

template <typename IsCanceled>
ReadResult readFile(u32 entrynum, u32 fileSize, u8* dst, s32 size, s32 offset,
                    IsCanceled&& isCanceled) {
    // Another thread that reads from the disc image waits for no more than this
    const size_t CHUNK_SIZE = 512 * 1024;

    const std::vector<Entry>& entries = getEntries();
    if (entrynum >= entries.size() || entries[entrynum].isFolder) {
        return ReadResult::Failed;
    }
    const Entry& entry = entries[entrynum];
    const size_t wanted = std::min<size_t>(size, fileSize - offset);

    for (size_t done = 0; done < wanted;) {
        if (isCanceled()) {
            return ReadResult::Canceled;
        }
        const size_t chunk = std::min(CHUNK_SIZE, wanted - done);
        if (!readEntry(entry, dst + done, chunk, offset + static_cast<s32>(done))) {
            OSReport("DVD: cannot read %zu bytes at %d of '%s'\n", wanted, offset,
                     entry.name.c_str());
            return ReadResult::Failed;
        }
        done += chunk;
    }
    memset(dst + wanted, 0, size - wanted);
    return ReadResult::Done;
}

void beginCommand(DVDFileInfo* info, void* dst, s32 size, s32 offset, s32 state) {
    DVDCommandBlock& block = info->block;
    block.addr = dst;
    block.length = static_cast<u32>(size);
    block.offset = static_cast<u32>(offset);
    setState(block, state, 0);
}

// The interrupt lock guards all of it.
struct AsyncReads {
    std::deque<DVDFileInfo*> waiting;
    DVDFileInfo* current = nullptr; // the one the worker reads
    bool cancelCurrent = false;
    bool hasWorker = false;
    std::condition_variable_any added;
    OSThreadQueue ended = {}; // threads in DVDCancel
};

AsyncReads& asyncReads() {
    // Never destroyed, like sEntries
    static AsyncReads& reads = *new AsyncReads;
    return reads;
}

// Leaves the outcome of an async read in its command block and tells the game. The interrupt lock
// is held. The game may free or reuse `info` in the callback.
void endAsyncRead(DVDFileInfo* info, ReadResult result) {
    const s32 size = static_cast<s32>(info->block.length);
    s32 value = size;
    switch (result) {
    case ReadResult::Done:
        setState(info->block, DVD_STATE_IDLE, static_cast<u32>(size));
        break;
    case ReadResult::Failed:
        setState(info->block, DVD_STATE_FATAL, 0);
        value = DVD_RESULT_FATAL_ERROR;
        break;
    case ReadResult::Canceled:
        setState(info->block, DVD_STATE_CANCELED, 0);
        value = DVD_RESULT_CANCELED;
        break;
    }
    if (info->callback != nullptr) {
        info->block.transferTotal = info->block.transferSize;
        info->callback(value, info);
    }
    monado::os::noteRead(-1);
}

void runAsyncReads() {
    AsyncReads& reads = asyncReads();
    InterruptLock lock;
    for (;;) {
        while (reads.waiting.empty()) {
            reads.added.wait(monado::os::interruptMutex());
        }
        DVDFileInfo* info = reads.waiting.front();
        reads.waiting.pop_front();
        reads.current = info;
        reads.cancelCurrent = false;
        info->block.state = DVD_STATE_BUSY;

        // `info` belongs to the game: not used without the lock
        const DVDFileInfo copy = *info;
        OSEnableInterrupts();
        if (const u32 delay = s_readDelay.load(std::memory_order_relaxed); delay != 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            s_delayedReads++;
        }
        const ReadResult result = readFile(
            copy.offset, copy.size, static_cast<u8*>(copy.block.addr),
            static_cast<s32>(copy.block.length), static_cast<s32>(copy.block.offset), [&reads] {
                InterruptLock cancelLock;
                return reads.cancelCurrent;
            });
        OSDisableInterrupts();

        // A cancel that came too late for the read still has to be answered with one
        reads.current = nullptr;
        endAsyncRead(info, reads.cancelCurrent ? ReadResult::Canceled : result);
        reads.cancelCurrent = false;
        OSWakeupThread(&reads.ended);
    }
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
    InterruptLock lock;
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
    InterruptLock lock;
    info->callback = callback;
    if (!isValidRead(info, size, offset)) {
        setState(info->block, DVD_STATE_FATAL, 0);
        return FALSE;
    }
    if (size == 0) {
        beginCommand(info, dst, 0, offset, DVD_STATE_IDLE);
        setState(info->block, DVD_STATE_IDLE, 0);
        info->block.transferTotal = 0;
        if (callback != nullptr) {
            callback(0, info);
        }
        return TRUE;
    }

    // In the order of the calls: everything in the game asks with the same priority
    AsyncReads& reads = asyncReads();
    beginCommand(info, dst, size, offset, DVD_STATE_WAITING);
    reads.waiting.push_back(info);
    monado::os::noteRead(1);
    if (!reads.hasWorker) {
        reads.hasWorker = true;
        std::thread(runAsyncReads).detach();
    }
    reads.added.notify_one();
    return TRUE;
}

s32 DVDReadPrio(DVDFileInfo* info, void* dst, s32 size, s32 offset, s32) {
    {
        InterruptLock lock;
        if (!isValidRead(info, size, offset)) {
            setState(info->block, DVD_STATE_FATAL, 0);
            return DVD_RESULT_FATAL_ERROR;
        }
        beginCommand(info, dst, size, offset, DVD_STATE_BUSY);
    }

    const ReadResult result = readFile(info->offset, info->size, static_cast<u8*>(dst), size,
                                       offset, [] { return false; });

    InterruptLock lock;
    if (result != ReadResult::Done) {
        setState(info->block, DVD_STATE_FATAL, 0);
        return DVD_RESULT_FATAL_ERROR;
    }
    setState(info->block, DVD_STATE_IDLE, static_cast<u32>(size));
    info->block.transferTotal = info->block.transferSize;
    return size;
}

// Returns once nothing writes to the buffer of the read anymore. If no read is in flight this only
// clears the error of a failed one.
s32 DVDCancel(DVDCommandBlock* block) {
    InterruptLock lock;
    AsyncReads& reads = asyncReads();
    DVDFileInfo* info = reinterpret_cast<DVDFileInfo*>(block); // its first member

    const auto found = std::find(reads.waiting.begin(), reads.waiting.end(), info);
    if (found != reads.waiting.end()) {
        reads.waiting.erase(found);
        endAsyncRead(info, ReadResult::Canceled);
    } else if (reads.current == info) {
        reads.cancelCurrent = true;
        while (reads.current == info && reads.cancelCurrent) {
            OSSleepThread(&reads.ended);
        }
    } else {
        block->state = DVD_STATE_IDLE;
    }
    return DVD_RESULT_GOOD;
}

s32 DVDGetDriveStatus(void) {
    InterruptLock lock;
    AsyncReads& reads = asyncReads();
    return (reads.current != nullptr || !reads.waiting.empty()) ? DVD_STATE_BUSY : DVD_STATE_IDLE;
}

// CDeviceFileDvd::finishRead asks for the state and then for the transferred size, and takes a
// complete size with an earlier state for an error. A read that ends between the two calls would
// look like that, so its size only shows once this function has told that it ended.
s32 DVDGetCommandBlockStatus(const DVDCommandBlock* block) {
    InterruptLock lock;
    const s32 state = block->state;
    if (state != DVD_STATE_BUSY && state != DVD_STATE_WAITING) {
        const_cast<DVDCommandBlock*>(block)->transferTotal = block->transferSize;
    }
    return state;
}

u32 DVDGetTransferredSize(DVDCommandBlock* block) {
    InterruptLock lock;
    return block->transferTotal;
}

} // extern "C"

namespace monado::fs {

bool readDiscFile(const char* path, std::vector<uint8_t>& out) {
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    const s32 entrynum = DVDConvertPathToEntrynum(path);
    if (entrynum < 0) {
        return false;
    }
    const std::vector<Entry>& entries = getEntries();
    const Entry& entry = entries[static_cast<size_t>(entrynum)];
    if (entry.isFolder || entry.size == 0) {
        return false;
    }
    out.resize(entry.size);
    if (!readEntry(entry, out.data(), entry.size, 0)) {
        out.clear();
        return false;
    }
    return true;
}

} // namespace monado::fs

void monado::fs::setReadDelay(uint32_t milliseconds) { s_readDelay = milliseconds; }
uint32_t monado::fs::getDelayedReads() { return s_delayedReads; }
