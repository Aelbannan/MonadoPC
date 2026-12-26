#pragma once

#include <types.h>
#include <revolution/GX.h>

// GXSetArray with the size of the array and its byte order. The graphics chip reads what the indices ask for, but a
// host uploads whole arrays, and has to know them.
namespace ml {

typedef void (*SetVertexArrayFn)(GXAttr attr, const void* base, u32 size, u8 stride, bool native);

// Set by the host's GX. Without one, setVertexArray is GXSetArray.
inline SetVertexArrayFn gpHostSetVertexArray = nullptr;

// `native`: the game made the array itself. Arrays in files are big-endian.
inline void setVertexArray(GXAttr attr, const void* base, u32 size, u8 stride, bool native = false) {
    if (gpHostSetVertexArray != nullptr) {
        gpHostSetVertexArray(attr, base, size, stride, native);
    } else {
        GXSetArray(attr, base, stride);
    }
}

} // namespace ml
