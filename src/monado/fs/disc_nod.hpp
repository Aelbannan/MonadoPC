#pragma once

// A disc image (.rvz, .iso, .wbfs, ...) read with the nod library. Without MONADO_HAS_NOD no
// image can be opened: mount() returns false and the other functions find nothing.
//
// The image is mounted once, by the DVD code, and stays open until the process ends.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>

namespace monado::disc {

// Opens the data partition of the image. Reports why if it cannot.
bool mount(const std::filesystem::path& image);

struct Node {
    uint32_t index; // in the file system table of the disc, for read()
    bool isFolder;
    const char* name; // UTF-8, only valid during the call
    uint32_t size;    // files: the size; folders: index after the last node inside
};

// Calls `visit` for every node except the root, in the order of the table: a folder comes
// right before what it contains.
void forEachNode(const std::function<void(const Node&)>& visit);

// Reads exactly `size` bytes of a file. Any thread may call it.
bool read(uint32_t index, void* dst, size_t size, uint32_t offset);

// The main.dol of the mounted image. The data stays valid until the process ends. False if no
// image is mounted; DVDInit() mounts it.
bool getMainDol(const uint8_t** data, size_t* size);

} // namespace monado::disc
