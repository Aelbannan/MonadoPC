#pragma once

#include <types.h>
#include <monado/endian.hpp>

// Map id/collision data handed to CScnItemId (CScn::createItemId) and parsed
// by CScnColiHandle::parseChunks. The blob is either a bare "IDDE" chunk file or a
// "WPOI" file that wraps one: the WPOI header is followed by the walk-node
// config CWalkerSet::attachGraph reads, and names the offset of
// the inner IDDE file. Both stay in memory in big endian: a value converts when it is read.

// "WPOI" wrapper header (0x0C bytes); the node config follows it.
struct ScnWpoiHeader {
    monado::be_u32 magic;        // 0x00 'WPOI'
    u32 pad_04;                  // 0x04
    monado::be_u32 idFileOffset; // 0x08 offset of the wrapped "IDDE" file
};

// One entry of the IDDE chunk directory (8 bytes).
struct ScnResEntry {
    monado::be_u16 type;
    monado::be_u16 count;  // number of records in the chunk
    monado::be_u32 offset; // from the start of the IDDE file
};

// "IDDE" chunk file: header, then the chunk directory.
struct ScnIdFile {
    monado::be_u32 magic;      // 0x00 'IDDE'
    monado::be_u16 version;    // 0x04 0x3EA
    monado::be_u16 numEntries; // 0x06
    ScnResEntry entries[1];    // 0x08 numEntries entries

    // Table at an offset stored in the file. (name-guess)
    template <typename T>
    T* getData(u32 offset) {
        return (T*)((u8*)this + offset);
    }
};

static_assert(sizeof(ScnWpoiHeader) == 0xC);
static_assert(sizeof(ScnResEntry) == 0x8);
static_assert(sizeof(ScnIdFile) == 0x10);
