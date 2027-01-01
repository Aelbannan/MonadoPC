#include "kyoshin/plugin/BdatExtend.hpp"

#include <algorithm>
#include <cstring>
#include <monado/endian.hpp>

namespace monado::bdat {

namespace {

u32 cellByteSize(u32 elemType) {
    switch (elemType) {
    case BDAT_CELL_U8:
    case BDAT_CELL_S8:
        return 1;
    case BDAT_CELL_U16:
    case BDAT_CELL_S16:
        return 2;
    case BDAT_CELL_U32:
    case BDAT_CELL_S32:
    case BDAT_CELL_STRING:
    case BDAT_CELL_FIXED:
        return 4;
    default:
        return 0;
    }
}

u32 computeStoredRowCount(const BdatHeader* bdat) {
    u32 rows = bdat->maxRow;
    if (bdat->stride != 0 && bdat->strOff >= bdat->dataOff) {
        u32 room = (bdat->strOff - bdat->dataOff) / bdat->stride;
        if (room < rows) {
            rows = room;
        }
    }
    return rows;
}

template <typename T>
const T* ptrAt(const BdatHeader* bdat, u32 offset) {
    return reinterpret_cast<const T*>(reinterpret_cast<const u8*>(bdat) + offset);
}

} // namespace

TableExtender::TableExtender(const BdatHeader* source) {
    if (source == nullptr) {
        return;
    }
    if (std::memcmp(source->magic, "BDAT", 4) != 0) {
        return;
    }
    if ((source->flags & BDAT_FLAG_NATIVE) == 0 || source->stride == 0) {
        return;
    }
    if (source->strOff < source->dataOff) {
        return;
    }
    const u32 stored = computeStoredRowCount(source);
    if (source->maxRow > stored) {
        // Reject tables with virtual rows past strOff (e.g. code_mes) rather than shrinking maxRow.
        return;
    }
    mSource = source;
    mStride = source->stride;
    mStoredRows = stored;
    collectStringColumns();
}

void TableExtender::collectStringColumns() {
    if (mSource == nullptr || mSource->bucketCount == 0) {
        return;
    }
    const u8* buckets = ptrAt<u8>(mSource, mSource->hashBaseOff); // may be unaligned, like the packed column structs
    for (u16 b = 0; b < mSource->bucketCount; ++b) {
        u16 offset = monado::load_unaligned<u16>(buckets + b * sizeof(u16));
        while (offset != 0) {
            const BdatColEntry* entry = ptrAt<BdatColEntry>(mSource, offset);
            const u8* colHdr = ptrAt<u8>(mSource, entry->colHdrRel);
            const u8 colType = colHdr[0];
            if (colType == BDAT_COL_VALUE) {
                const auto* hdr = reinterpret_cast<const BdatColHdrValue*>(colHdr);
                if (hdr->elemType == BDAT_CELL_STRING && hdr->dataOff + 4u <= mStride) {
                    mStringCells.push_back({hdr->dataOff, 1});
                }
            } else if (colType == BDAT_COL_ARRAY) {
                const auto* hdr = reinterpret_cast<const BdatColHdrArray*>(colHdr);
                if (hdr->elemType == BDAT_CELL_STRING && hdr->dataOff + static_cast<u32>(hdr->count) * 4u <= mStride) {
                    mStringCells.push_back({hdr->dataOff, hdr->count});
                }
            }
            offset = entry->nextOff;
        }
    }
}

u32 TableExtender::nextRowId() const {
    if (!isValid()) {
        return 0;
    }
    return static_cast<u32>(mSource->rowBase) + mStoredRows + static_cast<u32>(mNewRows.size());
}

TableExtender::RowBuilder TableExtender::addRow() {
    if (!isValid()) {
        return RowBuilder(*this, RowBuilder::kInvalidRowIndex, 0);
    }
    const u32 id = nextRowId();
    const size_t absIdx = static_cast<size_t>(mStoredRows) + mNewRows.size();
    mNewRows.emplace_back(mStride, 0);
    return RowBuilder(*this, absIdx, id);
}

TableExtender::RowBuilder TableExtender::addRowFrom(s32 templateRowId) {
    RowBuilder builder = addRow();
    builder.copyFromRow(templateRowId);
    return builder;
}

TableExtender::RowBuilder TableExtender::editRow(s32 rowId) {
    if (!isValid()) {
        return RowBuilder(*this, RowBuilder::kInvalidRowIndex, 0);
    }
    const s32 index = rowId - static_cast<s32>(mSource->rowBase);
    const size_t totalRows = static_cast<size_t>(mStoredRows) + mNewRows.size();
    if (index < 0 || static_cast<size_t>(index) >= totalRows) {
        return RowBuilder(*this, RowBuilder::kInvalidRowIndex, 0);
    }
    const size_t absIdx = static_cast<size_t>(index);
    if (absIdx < mStoredRows && mEditedRows.find(absIdx) == mEditedRows.end()) {
        const u8* srcRow = reinterpret_cast<const u8*>(mSource) + mSource->dataOff + absIdx * mStride;
        mEditedRows.emplace(absIdx, std::vector<u8>(srcRow, srcRow + mStride));
    }
    return RowBuilder(*this, absIdx, static_cast<u32>(rowId));
}

u8* TableExtender::rowData(size_t absRowIndex) {
    if (absRowIndex == RowBuilder::kInvalidRowIndex) {
        return nullptr;
    }
    if (absRowIndex < mStoredRows) {
        auto it = mEditedRows.find(absRowIndex);
        return it != mEditedRows.end() ? it->second.data() : nullptr;
    }
    const size_t newIdx = absRowIndex - mStoredRows;
    if (newIdx < mNewRows.size()) {
        return mNewRows[newIdx].data();
    }
    return nullptr;
}

void TableExtender::recordString(size_t absRowIndex, u32 cellOffsetInRow, const char* str) {
    const char* safe = str != nullptr ? str : "";
    for (auto& existing : mPendingStrings) {
        if (existing.absRowIndex == absRowIndex && existing.cellOffsetInRow == cellOffsetInRow) {
            existing.text = safe;
            return;
        }
    }
    mPendingStrings.push_back({absRowIndex, cellOffsetInRow, std::string(safe)});
}

TableExtender::RowBuilder& TableExtender::RowBuilder::copyFromRow(s32 srcRowId) {
    u8* dst = mOwner.rowData(mAbsRowIndex);
    if (dst == nullptr || !mOwner.isValid()) {
        return *this;
    }
    const s32 index = srcRowId - static_cast<s32>(mOwner.mSource->rowBase);
    const size_t totalRows = static_cast<size_t>(mOwner.mStoredRows) + mOwner.mNewRows.size();
    if (index < 0 || static_cast<size_t>(index) >= totalRows) {
        return *this;
    }
    const size_t srcAbsIdx = static_cast<size_t>(index);
    if (srcAbsIdx == mAbsRowIndex) {
        return *this;
    }

    // Drop any previously recorded pending strings for the destination row so stale strings cannot survive.
    mOwner.mPendingStrings.erase(
        std::remove_if(mOwner.mPendingStrings.begin(), mOwner.mPendingStrings.end(),
                       [&](const PendingString& ps) { return ps.absRowIndex == mAbsRowIndex; }),
        mOwner.mPendingStrings.end());

    const u8* srcRow = mOwner.rowData(srcAbsIdx);
    if (srcRow == nullptr && srcAbsIdx < mOwner.mStoredRows) {
        srcRow = reinterpret_cast<const u8*>(mOwner.mSource) + mOwner.mSource->dataOff +
                 srcAbsIdx * mOwner.mStride;
    }
    if (srcRow == nullptr) {
        return *this;
    }
    std::memcpy(dst, srcRow, mOwner.mStride);

    // Capture any existing strings from the source row (when sourced from an original or edited existing row).
    // When copying from a newly added row, default all string cells to "" so unset cells never read offset 0 ("BDAT")
    // when copied into an existing row.
    if (srcAbsIdx < mOwner.mStoredRows) {
        const u32 oldStrOff = mOwner.mSource->strOff;
        const u32 oldStrEnd = oldStrOff + mOwner.mSource->strLen;
        for (const auto& sc : mOwner.mStringCells) {
            for (u32 elem = 0; elem < sc.count; ++elem) {
                const u32 cellOff = sc.offsetInRow + elem * 4u;
                u32 strOff = 0;
                std::memcpy(&strOff, srcRow + cellOff, sizeof(u32));
                if (strOff >= oldStrOff && strOff < oldStrEnd) {
                    const char* text = reinterpret_cast<const char*>(mOwner.mSource) + strOff;
                    mOwner.recordString(mAbsRowIndex, cellOff, text);
                }
            }
        }
    } else {
        for (const auto& sc : mOwner.mStringCells) {
            for (u32 elem = 0; elem < sc.count; ++elem) {
                const u32 cellOff = sc.offsetInRow + elem * 4u;
                mOwner.recordString(mAbsRowIndex, cellOff, "");
            }
        }
    }

    // Also copy any pending strings recorded on the source row (for edited existing rows or newly added rows).
    std::vector<std::pair<u32, std::string>> srcPending;
    for (const auto& ps : mOwner.mPendingStrings) {
        if (ps.absRowIndex == srcAbsIdx) {
            srcPending.emplace_back(ps.cellOffsetInRow, ps.text);
        }
    }
    for (const auto& sp : srcPending) {
        mOwner.recordString(mAbsRowIndex, sp.first, sp.second.c_str());
    }
    return *this;
}

bool TableExtender::RowBuilder::setScalar(const char* col, const void* bytes, u32 byteCount) {
    u8* dst = mOwner.rowData(mAbsRowIndex);
    if (dst == nullptr || !mOwner.isValid() || col == nullptr) {
        return false;
    }
    const BdatColEntry* entry = CBdat::findColumnEntry(mOwner.mSource, col);
    if (entry == nullptr) {
        return false;
    }
    const BdatColHdrValue* hdr = ptrAt<BdatColHdrValue>(mOwner.mSource, entry->colHdrRel);
    if (hdr->type != BDAT_COL_VALUE) {
        return false;
    }
    const u32 elemSize = cellByteSize(hdr->elemType);
    if (elemSize == 0 || elemSize != byteCount || hdr->dataOff + elemSize > mOwner.mStride) {
        return false;
    }
    std::memcpy(dst + hdr->dataOff, bytes, elemSize);
    return true;
}

bool TableExtender::RowBuilder::setArrayScalar(const char* col, u32 index, const void* bytes, u32 byteCount) {
    u8* dst = mOwner.rowData(mAbsRowIndex);
    if (dst == nullptr || !mOwner.isValid() || col == nullptr) {
        return false;
    }
    const BdatColEntry* entry = CBdat::findColumnEntry(mOwner.mSource, col);
    if (entry == nullptr) {
        return false;
    }
    const BdatColHdrArray* hdr = ptrAt<BdatColHdrArray>(mOwner.mSource, entry->colHdrRel);
    if (hdr->type != BDAT_COL_ARRAY || index >= hdr->count) {
        return false;
    }
    const u32 elemSize = cellByteSize(hdr->elemType);
    const u32 off = hdr->dataOff + index * elemSize;
    if (elemSize == 0 || elemSize != byteCount || off + elemSize > mOwner.mStride) {
        return false;
    }
    std::memcpy(dst + off, bytes, elemSize);
    return true;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setU8(const char* col, u8 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setU16(const char* col, u16 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setU32(const char* col, u32 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setS8(const char* col, s8 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setS16(const char* col, s16 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setS32(const char* col, s32 val) {
    setScalar(col, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setString(const char* col, const char* str) {
    if (!isValid() || col == nullptr) {
        return *this;
    }
    const BdatColEntry* entry = CBdat::findColumnEntry(mOwner.mSource, col);
    if (entry == nullptr) {
        return *this;
    }
    const BdatColHdrValue* hdr = ptrAt<BdatColHdrValue>(mOwner.mSource, entry->colHdrRel);
    if (hdr->type != BDAT_COL_VALUE || hdr->elemType != BDAT_CELL_STRING || hdr->dataOff + 4u > mOwner.mStride) {
        return *this;
    }
    mOwner.recordString(mAbsRowIndex, hdr->dataOff, str);
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setArrayU8(const char* col, u32 index, u8 val) {
    setArrayScalar(col, index, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setArrayU16(const char* col, u32 index, u16 val) {
    setArrayScalar(col, index, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setArrayU32(const char* col, u32 index, u32 val) {
    setArrayScalar(col, index, &val, sizeof(val));
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setArrayString(const char* col, u32 index, const char* str) {
    if (!isValid() || col == nullptr) {
        return *this;
    }
    const BdatColEntry* entry = CBdat::findColumnEntry(mOwner.mSource, col);
    if (entry == nullptr) {
        return *this;
    }
    const BdatColHdrArray* hdr = ptrAt<BdatColHdrArray>(mOwner.mSource, entry->colHdrRel);
    if (hdr->type != BDAT_COL_ARRAY || hdr->elemType != BDAT_CELL_STRING || index >= hdr->count) {
        return *this;
    }
    const u32 off = hdr->dataOff + index * 4u;
    if (off + 4u > mOwner.mStride) {
        return *this;
    }
    mOwner.recordString(mAbsRowIndex, off, str);
    return *this;
}

TableExtender::RowBuilder& TableExtender::RowBuilder::setFlag(const char* valueCol, const char* flagCol, u32 val) {
    u8* dst = mOwner.rowData(mAbsRowIndex);
    if (dst == nullptr || !mOwner.isValid() || valueCol == nullptr || flagCol == nullptr) {
        return *this;
    }
    const BdatColEntry* valueEntry = CBdat::findColumnEntry(mOwner.mSource, valueCol);
    const BdatColEntry* flagEntry = CBdat::findColumnEntry(mOwner.mSource, flagCol);
    if (valueEntry == nullptr || flagEntry == nullptr) {
        return *this;
    }
    const BdatColHdrValue* valHdr = ptrAt<BdatColHdrValue>(mOwner.mSource, valueEntry->colHdrRel);
    const BdatColHdrFlag* flagHdr = ptrAt<BdatColHdrFlag>(mOwner.mSource, flagEntry->colHdrRel);
    if (valHdr->type != BDAT_COL_VALUE || flagHdr->type != BDAT_COL_FLAG) {
        return *this;
    }
    const u32 elemSize = cellByteSize(valHdr->elemType);
    if (elemSize == 0 || valHdr->dataOff + elemSize > mOwner.mStride) {
        return *this;
    }
    u32 raw = 0;
    std::memcpy(&raw, dst + valHdr->dataOff, elemSize);
    const u32 shiftUp = (4u - elemSize) * 8u;
    u32 widened = raw << shiftUp;
    widened = (widened & ~flagHdr->mask) | ((val << flagHdr->shift) & flagHdr->mask);
    raw = widened >> shiftUp;
    std::memcpy(dst + valHdr->dataOff, &raw, elemSize);
    return *this;
}

std::vector<u8> TableExtender::build() const {
    if (!isValid()) {
        return {};
    }

    const u32 totalRows = mStoredRows + static_cast<u32>(mNewRows.size());
    if (totalRows > 0xFFFFu) {
        return {};
    }

    const u32 dataOff = mSource->dataOff;
    const u32 oldStrOff = mSource->strOff;
    const u32 oldStrLen = mSource->strLen;
    const u32 oldRowsBytes = mStoredRows * mStride;
    const u32 newRowsBytes = static_cast<u32>(mNewRows.size()) * mStride;
    const u32 newStrOff = dataOff + oldRowsBytes + newRowsBytes;
    const u32 strDelta = newStrOff - oldStrOff;

    // Build appended string pool: start with a single shared empty string so any unset
    // string cell in new rows resolves safely to "".
    std::vector<u8> extraStrings;
    const u32 emptyStrRelOff = 0;
    extraStrings.push_back(0);

    std::vector<u32> pendingRelOffsets;
    pendingRelOffsets.reserve(mPendingStrings.size());
    for (const auto& ps : mPendingStrings) {
        if (ps.text.empty()) {
            pendingRelOffsets.push_back(emptyStrRelOff);
        } else {
            pendingRelOffsets.push_back(static_cast<u32>(extraStrings.size()));
            extraStrings.insert(extraStrings.end(), ps.text.begin(), ps.text.end());
            extraStrings.push_back(0);
        }
    }

    const u32 newStrLen = oldStrLen + static_cast<u32>(extraStrings.size());
    const size_t totalSize = static_cast<size_t>(newStrOff) + static_cast<size_t>(newStrLen);

    std::vector<u8> out(totalSize, 0);
    const u8* srcBytes = reinterpret_cast<const u8*>(mSource);

    // 1. Copy header, table name, column headers, and hash buckets.
    std::memcpy(out.data(), srcBytes, dataOff);

    // 2. Copy existing rows, then apply any edited existing rows.
    if (oldRowsBytes > 0) {
        std::memcpy(out.data() + dataOff, srcBytes + dataOff, oldRowsBytes);
    }
    for (const auto& kv : mEditedRows) {
        std::memcpy(out.data() + dataOff + kv.first * mStride, kv.second.data(), mStride);
    }

    // 3. Copy appended rows.
    for (size_t i = 0; i < mNewRows.size(); ++i) {
        std::memcpy(out.data() + dataOff + oldRowsBytes + i * mStride, mNewRows[i].data(), mStride);
    }

    // 4. Copy original string pool and append new strings.
    if (oldStrLen > 0) {
        std::memcpy(out.data() + newStrOff, srcBytes + oldStrOff, oldStrLen);
    }
    std::memcpy(out.data() + newStrOff + oldStrLen, extraStrings.data(), extraStrings.size());

    // 5. Relocate string offsets in original rows.
    const u32 oldStrEnd = oldStrOff + oldStrLen;
    for (u32 r = 0; r < mStoredRows; ++r) {
        u8* rowPtr = out.data() + dataOff + static_cast<size_t>(r) * mStride;
        for (const auto& sc : mStringCells) {
            for (u32 elem = 0; elem < sc.count; ++elem) {
                const u32 cellOff = sc.offsetInRow + elem * 4u;
                u32 off = 0;
                std::memcpy(&off, rowPtr + cellOff, sizeof(u32));
                if (off >= oldStrOff && off < oldStrEnd) {
                    off += strDelta;
                    std::memcpy(rowPtr + cellOff, &off, sizeof(u32));
                }
            }
        }
    }

    // 6. Initialize all string cells in new rows to point to the empty string, then apply pending strings.
    const u32 emptyStrAbsOff = newStrOff + oldStrLen + emptyStrRelOff;
    for (size_t i = 0; i < mNewRows.size(); ++i) {
        u8* rowPtr = out.data() + dataOff + oldRowsBytes + i * mStride;
        for (const auto& sc : mStringCells) {
            for (u32 elem = 0; elem < sc.count; ++elem) {
                const u32 cellOff = sc.offsetInRow + elem * 4u;
                std::memcpy(rowPtr + cellOff, &emptyStrAbsOff, sizeof(u32));
            }
        }
    }
    for (size_t i = 0; i < mPendingStrings.size(); ++i) {
        const auto& ps = mPendingStrings[i];
        u8* rowPtr = out.data() + dataOff + ps.absRowIndex * mStride;
        const u32 absOff = newStrOff + oldStrLen + pendingRelOffsets[i];
        std::memcpy(rowPtr + ps.cellOffsetInRow, &absOff, sizeof(u32));
    }

    // 7. Patch header metadata.
    auto* hdr = reinterpret_cast<BdatHeader*>(out.data());
    hdr->maxRow = static_cast<u16>(totalRows);
    hdr->strOff = newStrOff;
    hdr->strLen = newStrLen;

    return out;
}

} // namespace monado::bdat
