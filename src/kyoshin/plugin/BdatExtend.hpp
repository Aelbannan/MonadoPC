#pragma once

#include <types.h>
#include "kyoshin/plugin/ocBdat.hpp"

#include <string>
#include <vector>

namespace monado::bdat {

// Builds an extended copy of any loaded native BDAT table with additional rows
// and appended string pool entries. Original rows and string offsets are preserved
// and relocated automatically.
class TableExtender {
public:
    class RowBuilder {
    public:
        RowBuilder(TableExtender& owner, size_t rowIndex, u32 rowId)
            : mOwner(owner), mRowIndex(rowIndex), mRowId(rowId) {}

        u32 rowId() const { return mRowId; }

        // Copies all raw cell bytes (and string pool entries) from an existing row in the source table.
        RowBuilder& copyFromRow(s32 srcRowId);

        RowBuilder& setU8(const char* col, u8 val);
        RowBuilder& setU16(const char* col, u16 val);
        RowBuilder& setU32(const char* col, u32 val);
        RowBuilder& setS8(const char* col, s8 val);
        RowBuilder& setS16(const char* col, s16 val);
        RowBuilder& setS32(const char* col, s32 val);
        RowBuilder& setString(const char* col, const char* str);

        RowBuilder& setArrayU8(const char* col, u32 index, u8 val);
        RowBuilder& setArrayU16(const char* col, u32 index, u16 val);
        RowBuilder& setArrayU32(const char* col, u32 index, u32 val);
        RowBuilder& setArrayString(const char* col, u32 index, const char* str);

        RowBuilder& setFlag(const char* valueCol, const char* flagCol, u32 val);

    private:
        bool setScalar(const char* col, const void* bytes, u32 byteCount);
        bool setArrayScalar(const char* col, u32 index, const void* bytes, u32 byteCount);

        TableExtender& mOwner;
        size_t mRowIndex;
        u32 mRowId;
    };

    explicit TableExtender(const BdatHeader* source);

    bool isValid() const { return mSource != nullptr && mStride > 0; }
    u32 storedRowCount() const { return mStoredRows; }
    u32 nextRowId() const;

    RowBuilder addRow();
    RowBuilder addRowFrom(s32 templateRowId);

    // Produces a self-contained native BDAT image (BdatHeader at offset 0).
    // Returns an empty vector if the source table was invalid.
    std::vector<u8> build() const;

private:
    struct PendingString {
        size_t rowIndex;
        u32 cellOffsetInRow;
        std::string text;
    };

    struct StringCellDesc {
        u32 offsetInRow;
        u32 count; // 1 for value column, >1 for string array
    };

    void collectStringColumns();
    void recordString(size_t rowIndex, u32 cellOffsetInRow, const char* str);

    const BdatHeader* mSource = nullptr;
    u32 mStride = 0;
    u32 mStoredRows = 0;
    std::vector<StringCellDesc> mStringCells;
    std::vector<std::vector<u8>> mNewRows;
    std::vector<PendingString> mPendingStrings;
};

} // namespace monado::bdat
