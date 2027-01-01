#pragma once

// PC version. Reads the display lists of draw objects.

#include "LODObjectDraw.hpp"
#include "monolib/lod/LODManager.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace LOD {

// How a vertex lies in a display list. See sLodVtxLayoutTable.
struct BatchLayout {
    bool isKnown, hasNormals, hasColors;
    u32 indexSize;
    u32 positionOffset, normalOffset, colorOffset; // the indices. Only one that moves with several matrices has any
                                                   // byte in front of that of its position
    u32 stride;

    explicit BatchLayout(const LodBatchCommand& batch) {
        const u32 layout = batch.mVtxLayout >> 1 & 0x1F;
        isKnown = layout != 6 && layout <= 12;
        hasNormals = (layout >= 2 && layout <= 5) || layout >= 9;
        hasColors = layout == 1 || layout == 3 || layout == 5 || layout == 8 || layout == 10 || layout == 12;
        indexSize = (batch.mVtxLayout & 1) + 1;
        positionOffset = layout >= 7 ? 1 : 0; // behind the index of the matrix
        normalOffset = positionOffset + indexSize;
        colorOffset = positionOffset + indexSize * (hasNormals ? 2 : 1);
        stride = positionOffset + indexSize * (1 + hasNormals + hasColors + (batch.mVtxLayout >> 8));
    }
    u32 readIndex(const u8* vertex, u32 offset) const {
        return indexSize == 1 ? vertex[offset] : vertex[offset] << 8 | vertex[offset + 1];
    }
};

struct BatchCorner : LODManager::Corner {
    const u8* data; // where the display list has it
};

// The triangles of a display list, in the space of its object. Empty if they have another format.
std::vector<BatchCorner> readBatch(LodDrawObject* object, const LodBatchCommand& batch, const u8* fileColors);

// With zeros at the end, which do nothing. At least one
inline std::vector<LODManager::ListPart> makeListParts(const std::vector<u8>& list) {
    const size_t size = sizeof(LODManager::ListPart);
    std::vector<LODManager::ListPart> parts(std::max<size_t>((list.size() + size - 1) / size, 1));
    if (!list.empty()) {
        std::memcpy(parts.data(), list.data(), list.size());
    }
    return parts;
}

} // namespace LOD
