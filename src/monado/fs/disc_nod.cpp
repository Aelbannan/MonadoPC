#include "disc_nod.hpp"

#include <types.h>

#include <revolution/OS.h>

#ifdef MONADO_HAS_NOD
#include <nod.h>

#include <mutex>
#endif

namespace monado::disc {

#ifdef MONADO_HAS_NOD

namespace {

// Guards every use of the handles. Do not call the OS functions of the game while it is held,
// except OSReport: a thread can be suspended in them and would keep the others from reading.
std::mutex sMutex;

// Both stay open: the partition reads through the disc, and main.dol belongs to the partition.
NodHandle* sDisc = nullptr;
NodHandle* sPartition = nullptr;

const char* getError() {
    const char* message = nod_error_message();
    return message != nullptr ? message : "unknown error";
}

uint32_t visitNode(uint32_t index, NodNodeKind kind, const char* name, uint32_t size,
                   void* userData) {
    const auto& visit = *static_cast<const std::function<void(const Node&)>*>(userData);
    visit(Node{ index, kind == NOD_NODE_KIND_DIRECTORY, name, size });
    return index + 1;
}

// nod_read may return less than asked for before the end of the file.
bool readFully(NodHandle* file, uint8_t* dst, size_t size) {
    while (size > 0) {
        const int64_t count = nod_read(file, dst, size);
        if (count <= 0) {
            return false;
        }
        dst += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

} // namespace

bool mount(const std::filesystem::path& image) {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sPartition != nullptr) {
        return false;
    }

    const std::string path = image.u8string();
    NodHandle* disc = nullptr;
    NodHandle* partition = nullptr;
    if (nod_disc_open(path.c_str(), nullptr, &disc) != NOD_RESULT_OK) {
        OSReport("DVD: cannot open the disc image '%s': %s\n", path.c_str(), getError());
        return false;
    }
    if (nod_disc_open_partition_kind(disc, NOD_PARTITION_KIND_DATA, nullptr, &partition) !=
        NOD_RESULT_OK) {
        OSReport("DVD: no data partition in '%s': %s\n", path.c_str(), getError());
        nod_free(disc);
        return false;
    }

    sDisc = disc;
    sPartition = partition;

    NodDiscHeader header;
    if (nod_disc_header(disc, &header) == NOD_RESULT_OK) {
        OSReport("DVD: mounted '%s' (%.6s, revision %d)\n", path.c_str(), header.game_id,
                 header.disc_version);
    }
    return true;
}

void forEachNode(const std::function<void(const Node&)>& visit) {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sPartition != nullptr) {
        nod_partition_iterate_fst(sPartition, &visitNode,
                                  const_cast<std::function<void(const Node&)>*>(&visit));
    }
}

bool read(uint32_t index, void* dst, size_t size, uint32_t offset) {
    std::lock_guard<std::mutex> lock(sMutex);
    if (sPartition == nullptr) {
        return false;
    }

    NodHandle* file = nullptr;
    if (nod_partition_open_file(sPartition, index, &file) != NOD_RESULT_OK) {
        OSReport("DVD: cannot open file %u of the disc image: %s\n", index, getError());
        return false;
    }
    const bool success = nod_seek(file, offset, 0) == static_cast<int64_t>(offset) &&
                         readFully(file, static_cast<uint8_t*>(dst), size);
    if (!success) {
        OSReport("DVD: cannot read file %u of the disc image: %s\n", index, getError());
    }
    nod_free(file);
    return success;
}

bool getMainDol(const uint8_t** data, size_t* size) {
    std::lock_guard<std::mutex> lock(sMutex);
    NodPartitionMeta meta;
    // The bytes belong to the partition, which keeps them in memory.
    if (sPartition == nullptr || nod_partition_meta(sPartition, &meta) != NOD_RESULT_OK ||
        meta.raw_dol.data == nullptr) {
        return false;
    }
    *data = meta.raw_dol.data;
    *size = meta.raw_dol.size;
    return true;
}

#else

bool mount(const std::filesystem::path& image) {
    OSReport("DVD: cannot open '%s': this build cannot read disc images\n",
             image.u8string().c_str());
    return false;
}

void forEachNode(const std::function<void(const Node&)>&) {}

bool read(uint32_t, void*, size_t, uint32_t) { return false; }

bool getMainDol(const uint8_t**, size_t*) { return false; }

#endif

} // namespace monado::disc
