// ENC (text encoding): UTF-8 to UTF-16 in host byte order.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/ENC.h>

namespace {

// Decodes a sequence of `size` bytes. Returns 0 if it is malformed.
u32 decodeUtf8(const u8* src, s32 size) {
    static const u8 leadMask[] = {0, 0x7F, 0x1F, 0x0F, 0x07};
    u32 value = src[0] & leadMask[size];
    for (s32 i = 1; i < size; i++) {
        // A terminator also fails this test, so it is never read past.
        if ((src[i] & 0xC0) != 0x80) {
            return 0;
        }
        value = (value << 6) | (src[i] & 0x3F);
    }
    return value;
}

} // namespace

extern "C" {

// Lengths are in code units. A null `srcLength` (or a negative one) means that the
// text ends at its terminator; a null `dest` only measures. The terminator is not
// written. On return the lengths hold what was consumed and produced.
ENCResult ENCConvertStringUtf8ToUtf16(u16* dest, u32* destLength, const u8* src, u32* srcLength) {
    if (src == nullptr || destLength == nullptr) {
        if (destLength != nullptr) *destLength = 0;
        if (srcLength != nullptr) *srcLength = 0;
        return ENC_ERR_INVALID_PARAM;
    }

    const s32 srcMax = srcLength != nullptr ? static_cast<s32>(*srcLength) : -1;
    const bool srcBounded = srcMax >= 0;
    const s32 destMax = static_cast<s32>(*destLength);
    s32 srcPos = 0;
    s32 destPos = 0;
    ENCResult result = ENC_OK;

    // Skip the byte order mark.
    if ((!srcBounded || srcMax >= 3) && src[0] == 0xEF && src[1] == 0xBB && src[2] == 0xBF) {
        srcPos = 3;
    }

    while ((!srcBounded || srcPos < srcMax) && src[srcPos] != 0) {
        const u8 lead = src[srcPos];
        s32 srcSize;

        if (dest != nullptr && destPos >= destMax) {
            result = ENC_ERR_NO_BUF_LEFT;
            break;
        }

        if (lead < 0x80) {
            srcSize = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            srcSize = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            srcSize = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            srcSize = 4;
        } else {
            result = ENC_ERR_INVALID_FORMAT;
            break;
        }

        // A character cut off by the end of the source ends the text without an error.
        if (srcBounded && srcMax - srcPos < srcSize) {
            break;
        }

        const u32 value = decodeUtf8(src + srcPos, srcSize);
        if (value == 0) {
            result = ENC_ERR_INVALID_FORMAT;
            break;
        }

        const s32 destSize = srcSize == 4 ? 2 : 1;
        if (dest != nullptr) {
            if (destMax - destPos < destSize) {
                result = ENC_ERR_NO_BUF_LEFT;
                break;
            }
            if (destSize == 1) {
                dest[destPos] = static_cast<u16>(value);
            } else {
                dest[destPos] = static_cast<u16>((value >> 10) + 0xD7C0);
                dest[destPos + 1] = static_cast<u16>((value & 0x3FF) + 0xDC00);
            }
        }

        srcPos += srcSize;
        destPos += destSize;
    }

    if (srcLength != nullptr) *srcLength = static_cast<u32>(srcPos);
    *destLength = static_cast<u32>(destPos);
    return result;
}

} // extern "C"
