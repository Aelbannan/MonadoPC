// CX (decompression): Huffman and streaming LH.
//
// CX streams are little-endian, unlike the rest of the disc: retail loads words and
// swaps them. The Huffman and LH trees address nodes relative to an aligned table, so
// positions in them are kept as indices and not as masked pointers.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include <revolution/CX.h>

#include "endian.hpp"

using namespace monado;

namespace {

enum {
    LH_ERR_UNSUPPORTED = -1,
    LH_ERR_DEST_OVERRUN = -4,
    LH_ERR_BAD_TABLE = -5,
    LH_ERR_SRC_REMAINDER = -3,
};

// Reads bits, most significant first. The unread bits live in the context between calls.
struct BitReader {
    const u8* src;
    u32 remaining;
    u32 buffer;
    u32 count;

    // Returns the next `len` (up to 32) bits, or -1 if the source ran out first.
    s64 read(u32 len) {
        u32 overflow = 0;
        while (count < len) {
            if (remaining == 0) {
                return -1;
            }
            if (count > 24) {
                overflow = buffer >> 24;
            }
            buffer = (buffer << 8) | *src++;
            remaining--;
            count += 8;
        }

        const u64 bits = (static_cast<u64>(overflow) << 32) | buffer;
        count -= len;
        return static_cast<s64>((bits >> count) & ((1ull << len) - 1));
    }
};

enum WalkResult { WALK_LEAF, WALK_NEED_DATA, WALK_BAD_TABLE };

// Walks an LH tree from `node` until a leaf, whose value goes to `value`. A node holds
// the distance to its pair of children in the low bits and two flags, telling which of
// them are leaves, in the top bits. Without enough data `node` stays where to resume.
WalkResult walkTree(BitReader& reader, const u16* table, u32 tableLen, u32 valueBits, u32& node,
                    u16& value) {
    const u32 distanceMask = (1u << (valueBits - 2)) - 1;
    const u32 leafFlag = 1u << (valueBits - 1);

    while (true) {
        const s64 bit = reader.read(1);
        if (bit < 0) {
            return WALK_NEED_DATA;
        }

        const u32 entry = table[node];
        const u32 child =
            (node & ~1u) + ((entry & distanceMask) + 1) * 2 + static_cast<u32>(bit);
        if (child >= tableLen) {
            return WALK_BAD_TABLE;
        }
        if (entry & (leafFlag >> bit)) {
            value = table[child];
            return WALK_LEAF;
        }
        node = child;
    }
}

// Reads the entries of a packed tree, `bitsLeft` bits in all, then its padding.
// Returns false if the source ran out.
bool readTable(BitReader& reader, u16* table, u32 tableLen, u32 valueBits, u32& index,
               s32& bitsLeft) {
    while (bitsLeft >= static_cast<s32>(valueBits)) {
        const s64 value = reader.read(valueBits);
        if (value < 0) {
            return false;
        }
        // Padding, or a corrupt size, can go past the end of the table.
        if (index < tableLen) {
            table[index] = static_cast<u16>(value);
        }
        index++;
        bitsLeft -= valueBits;
    }

    if (bitsLeft > 0) {
        if (reader.read(static_cast<u32>(bitsLeft)) < 0) {
            return false;
        }
        bitsLeft = 0;
    }
    return true;
}

const u32 TABLE9_LEN = sizeof(CXUncompContextLH::huffTable9) / sizeof(u16);
const u32 TABLE12_LEN = sizeof(CXUncompContextLH::huffTable12) / sizeof(u16);

} // namespace

extern "C" {

u32 CXGetUncompressedSize(const u8* src) {
    const u32 size = readLE32(src) >> 8;
    return size != 0 ? size : readLE32(src + 4);
}

void CXUncompressHuffman(const u8* src, u8* dst) {
    const u32 symbolBits = src[0] & 0xF; // 4 or 8
    const u32 symbolsPerWord = 4 + (src[0] & 7);
    u32 remaining = CXGetUncompressedSize(src);

    // The tree starts with its size, so that the root is node 1.
    const u8* tree = src + ((readLE32(src) >> 8) != 0 ? 4 : 8);
    const u8* words = tree + (tree[0] + 1) * 2;

    u32 node = 1;
    u32 output = 0;
    u32 symbols = 0;

    while (remaining > 0) {
        u32 bits = readLE32(words);
        words += 4;

        for (int i = 0; i < 32 && remaining > 0; i++, bits <<= 1) {
            const u32 bit = bits >> 31;
            const u32 entry = tree[node];
            node = (node & ~1u) + ((entry & 0x3F) + 1) * 2 + bit;
            if (((entry << bit) & 0x80) == 0) {
                continue;
            }

            // A leaf. Symbols fill the output word from the low end.
            output = (output >> symbolBits) | (static_cast<u32>(tree[node]) << (32 - symbolBits));
            node = 1;
            if (++symbols == symbolsPerWord) {
                symbols = 0;
                for (int j = 0; j < 4 && remaining > 0; j++, remaining--) {
                    *dst++ = static_cast<u8>(output >> (j * 8));
                }
            }
        }
    }
}

void CXInitUncompContextLH(CXUncompContextLH* context, void* dest) {
    context->destp = static_cast<u8*>(dest);
    context->destCount = -1;
    context->forceDestCount = 0;
    context->nodep = context->huffTable9 + 1;
    context->tableSize9 = -1;
    context->tableSize12 = -1;
    context->tableIdx = 0;
    context->stream = 0;
    context->stream_len = 0;
    context->length = 0;
    context->offset_bits = -1;
    context->headerSize = 8;
}

// Uncompresses the next `len` bytes of the stream. Returns how many bytes of output are
// still missing, or a negative error.
s32 CXReadUncompLH(CXUncompContextLH* context, const void* data, u32 len) {
    BitReader reader = {static_cast<const u8*>(data), len, context->stream, context->stream_len};

    // Keeps the state for the next call. As in retail, the check for leftover data looks
    // at the length of the whole block: callers take any result <= 0 as the end.
    auto suspend = [&]() -> s32 {
        context->stream = reader.buffer;
        context->stream_len = reader.count;
        if (context->destCount == 0 && context->forceDestCount == 0 && len > 32) {
            return LH_ERR_SRC_REMAINDER;
        }
        return context->destCount;
    };

    while (context->headerSize != 0) {
        const s64 value = reader.read(32);
        if (value < 0) {
            return suspend();
        }
        // The bits came most significant first; the header is little-endian.
        const u8 bytes[4] = {static_cast<u8>(value >> 24), static_cast<u8>(value >> 16),
                             static_cast<u8>(value >> 8), static_cast<u8>(value)};
        const u32 word = readLE32(bytes);

        if (context->headerSize == 8) {
            if ((word & 0xF0) != 0x40) {
                return LH_ERR_UNSUPPORTED;
            }
            context->destCount = static_cast<s32>(word >> 8);
            context->headerSize = 0;
            if (context->destCount == 0) {
                // A second word holds sizes that do not fit in 24 bits.
                context->destCount = -1;
                context->headerSize = 4;
            }
        } else {
            context->destCount = static_cast<s32>(word);
            context->headerSize = 0;
        }

        if (context->headerSize == 0 && context->forceDestCount > 0 &&
            context->forceDestCount < context->destCount) {
            context->destCount = context->forceDestCount;
        }
    }

    // Tree of the literals and lengths.
    if (context->tableSize9 < 0) {
        const s64 value = reader.read(16);
        if (value < 0) {
            return suspend();
        }
        const s32 words = static_cast<s32>(((value & 0xFF) << 8) | (value >> 8)) + 1;
        context->tableSize9 = words * 32 - 16;
        context->tableIdx = 1;
    }
    if (!readTable(reader, context->huffTable9, TABLE9_LEN, 9, context->tableIdx,
                   context->tableSize9)) {
        return suspend();
    }

    // Tree of the bit counts of the offsets.
    if (context->tableSize12 < 0) {
        const s64 value = reader.read(8);
        if (value < 0) {
            return suspend();
        }
        context->tableSize12 = (static_cast<s32>(value) + 1) * 32 - 8;
        context->tableIdx = 1;
    }
    if (!readTable(reader, context->huffTable12, TABLE12_LEN, 5, context->tableIdx,
                   context->tableSize12)) {
        return suspend();
    }

    // Retail checks the trees up front with CXiLHVerifyTable; walkTree checks each step.
    while (context->destCount > 0) {
        if (context->length == 0) {
            u32 node = static_cast<u32>(context->nodep - context->huffTable9);
            const WalkResult walk =
                walkTree(reader, context->huffTable9, TABLE9_LEN, 9, node, context->length);
            if (walk == WALK_BAD_TABLE) {
                return LH_ERR_BAD_TABLE;
            }
            if (walk == WALK_NEED_DATA) {
                context->nodep = context->huffTable9 + node;
                return suspend();
            }

            if (context->length < 0x100) {
                *context->destp++ = static_cast<u8>(context->length);
                context->destCount--;
                context->length = 0;
                context->nodep = context->huffTable9 + 1;
                continue;
            }
            context->nodep = context->huffTable12 + 1;
        }

        // A copy of earlier output.
        if (context->offset_bits < 0) {
            u32 node = static_cast<u32>(context->nodep - context->huffTable12);
            u16 bits;
            const WalkResult walk =
                walkTree(reader, context->huffTable12, TABLE12_LEN, 5, node, bits);
            if (walk == WALK_BAD_TABLE || (walk == WALK_LEAF && bits > 16)) {
                return LH_ERR_BAD_TABLE;
            }
            if (walk == WALK_NEED_DATA) {
                context->nodep = context->huffTable12 + node;
                return suspend();
            }
            context->offset_bits = static_cast<s8>(bits);
        }

        u32 offset = static_cast<u32>(context->offset_bits);
        if (context->offset_bits >= 2) {
            // The top bit is implied.
            const u32 lowBits = static_cast<u32>(context->offset_bits) - 1;
            const s64 value = reader.read(lowBits);
            if (value < 0) {
                return suspend();
            }
            offset = (1u << lowBits) | static_cast<u32>(value);
        }
        const u32 distance = (offset + 1) & 0xFFFF;

        s32 count = (context->length & 0xFF) + 3;
        if (context->destCount < count) {
            if (context->forceDestCount == 0) {
                return LH_ERR_DEST_OVERRUN;
            }
            count = context->destCount;
        }

        context->destCount -= count;
        // Byte by byte: the ranges overlap when the distance is short.
        for (; count > 0; count--) {
            *context->destp = *(context->destp - distance);
            context->destp++;
        }
        context->offset_bits = -1;
        context->length = 0;
        context->nodep = context->huffTable9 + 1;
    }

    return suspend();
}

} // extern "C"
