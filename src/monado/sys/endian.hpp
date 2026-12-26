#pragma once

// Byte-wise readers for on-disc data. They work on any host byte order and on
// unaligned addresses, and never modify the source.

#include <types.h>

#include <string.h>

namespace monado {

inline u16 readBE16(const void* p) {
    const u8* b = static_cast<const u8*>(p);
    return static_cast<u16>((b[0] << 8) | b[1]);
}

inline u32 readBE32(const void* p) {
    const u8* b = static_cast<const u8*>(p);
    return (static_cast<u32>(b[0]) << 24) | (static_cast<u32>(b[1]) << 16) |
           (static_cast<u32>(b[2]) << 8) | static_cast<u32>(b[3]);
}

inline f32 readBEF32(const void* p) {
    u32 bits = readBE32(p);
    f32 value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

inline u32 readLE32(const void* p) {
    const u8* b = static_cast<const u8*>(p);
    return (static_cast<u32>(b[3]) << 24) | (static_cast<u32>(b[2]) << 16) |
           (static_cast<u32>(b[1]) << 8) | static_cast<u32>(b[0]);
}

} // namespace monado
