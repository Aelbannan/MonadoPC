#include <nw4r/ut.h>

#include <monado/arena.hpp>
#include <revolution/OS.h>

#include <cstdlib>

namespace nw4r {
namespace ut {

bool IsValidBinaryFile(const BinaryFileHeader* pHeader, u32 signature,
                       u16 version, u16 minBlocks) {
    if (pHeader->signature != signature) {
        return false;
    }

    if (pHeader->byteOrder != NW4R_BYTEORDER_NATIVE) {
        return false;
    }

    if (pHeader->version != version) {
        return false;
    }

    if (pHeader->fileSize <
        sizeof(BinaryFileHeader) + (minBlocks * sizeof(BinaryBlockHeader))) {
        return false;
    }

    if (pHeader->dataBlocks < minBlocks) {
        return false;
    }

    return true;
}

/******************************************************************************
 *
 * ResPtr (ut_ResEndian.h)
 *
 ******************************************************************************/
u32 EncodeResPtr(const void* pPtr) {
    if (pPtr == NULL) {
        return 0;
    }

    if (!monado::arena::contains(pPtr)) {
        OSReport("nw4r: %p is not in the arena, it cannot be stored in a "
                 "resource file\n",
                 pPtr);
        std::abort();
    }

    return monado::arena::toPhysical(pPtr);
}

void* DecodeResPtr(u32 addr) {
    return monado::arena::toCached(addr);
}

} // namespace ut
} // namespace nw4r
