#pragma once

// What GXTexObj and GXTlutObj hold on a PC, for every graphics backend.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include <revolution/GX.h>

namespace monado {
namespace gx {

// The SDK's GXTexObjImpl has a pointer member and grows past the 32 bytes of
// GXTexObj on 64-bit hosts. This layout has no padding, because nw4r::g3d
// compares texture objects word by word.
struct TexObjData {
    u32 image[2]; // pointer, low half first
    u32 tlut;
    u16 width;
    u16 height;
    u8 format;
    u8 wrapS;
    u8 wrapT;
    u8 minFilter;
    u8 magFilter;
    u8 mipmap;
    u8 biasClamp;
    u8 edgeLod;
    u8 anisotropy;
    u8 minLod;  // 4.4 fixed point
    u8 maxLod;  // 4.4 fixed point
    s8 lodBias; // 2.5 fixed point
};
static_assert(sizeof(TexObjData) == 28);

struct TlutObjData {
    u32 lut[2]; // pointer, low half first
    u16 entries;
    u16 format;
};
static_assert(sizeof(TlutObjData) == 12);

TexObjData readTexObj(const GXTexObj* obj);
TlutObjData readTlutObj(const GXTlutObj* obj);

inline const void* unpackPointer(const u32 (&words)[2]) {
    return reinterpret_cast<const void*>(
        static_cast<uintptr_t>(words[0] | static_cast<u64>(words[1]) << 32));
}

} // namespace gx
} // namespace monado
