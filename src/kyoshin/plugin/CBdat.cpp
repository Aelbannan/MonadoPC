// The loaded bdat files and the search in their columns. The name of this file is a guess.

#include "monolib/work/TaskOwner.hpp" // PC version
#include "kyoshin/plugin/ocBdat.hpp"
#include <string.h>
#ifndef __MWERKS__
#include <cstddef>
#include <monado/endian.hpp>
#include <string>
#include <unordered_map>
#endif

// name-guess: the seven loaded files
BdatNameIndexHdr* sBdatTables[CBdat::ENTRY_MENU_PAGE];
// PC version: those of a page of the main menu, for each player
ml::task_owner::PerOwner<BdatNameIndexHdr*> sPageTables[2];
#ifndef __MWERKS__
static std::unordered_map<std::string, BdatHeader*> sTableOverrides;

static BdatHeader* findTableOverride(const char* pName) {
    if (pName != nullptr && !sTableOverrides.empty()) {
        auto it = sTableOverrides.find(pName);
        if (it != sTableOverrides.end()) {
            return it->second;
        }
    }
    return nullptr;
}
#endif

static BdatNameIndexHdr*& getEntry(u32 idx) {
    return idx < CBdat::ENTRY_MENU_PAGE ? sBdatTables[idx] : sPageTables[idx - CBdat::ENTRY_MENU_PAGE].own();
}

// name-guess: the number of tables of a file, and the offset of a table from the list behind it.
static inline s32 getTableCount(const BdatNameIndexHdr* file) {
#ifdef __MWERKS__
    return file->count;
#else
    return monado::be_load<s32>(file);
#endif
}

static inline u32 getTableOffset(const u32* entry) {
#ifdef __MWERKS__
    return *entry;
#else
    return monado::be_load<u32>(entry);
#endif
}

CBdat* CBdat::getInstance() {
    static CBdat instance;
    return &instance;
}

void CBdat::clearEntries() {
    sBdatTables[0] = nullptr;
    sBdatTables[1] = nullptr;
    sBdatTables[2] = nullptr;
    sBdatTables[3] = nullptr;
    sBdatTables[4] = nullptr;
    sBdatTables[5] = nullptr;
    sBdatTables[6] = nullptr;
    for (auto& tables : sPageTables) {
        tables = ml::task_owner::PerOwner<BdatNameIndexHdr*>();
    }
    clearTableOverrides();
}

void CBdat::setBdatEntry(u32 idx, void* p) {
    BdatNameIndexHdr* file = static_cast<BdatNameIndexHdr*>(p);
    getEntry(idx) = file;
    decodeEntries(file);
}

// Forget a loaded table file.
void CBdat::clearEntry(u32 idx) {
    getEntry(idx) = nullptr;
}

BdatHeader* CBdat::findTable(BdatNameIndexHdr* file, const char* pName) {
    char* base = reinterpret_cast<char*>(file);
    s32 lo = 0;
    s32 hi = getTableCount(file);
    while (lo < hi) {
        s32 mid = (lo + hi) / 2;
        char* entry = base + getTableOffset((u32*)(base + (mid * 4 + 8)));
        BdatHeader* table = reinterpret_cast<BdatHeader*>(entry);
        s32 cmp = strcmp(entry + table->nameOff, pName);
        if (cmp < 0) {
            lo = mid + 1;
        } else if (cmp > 0) {
            hi = mid;
        } else {
            return table;
        }
    }
    return nullptr;
}

void CBdat::setTableOverride(const char* pName, BdatHeader* table) {
#ifndef __MWERKS__
    if (pName == nullptr) {
        return;
    }
    if (table == nullptr) {
        sTableOverrides.erase(pName);
    } else {
        sTableOverrides[pName] = table;
    }
#else
    (void)pName;
    (void)table;
#endif
}

void CBdat::clearTableOverrides() {
#ifndef __MWERKS__
    sTableOverrides.clear();
#endif
}

BdatHeader* CBdat::getBaseFP(const char* pName) {
    for (s32 i = 0; i < static_cast<s32>(ARRAY_SIZE(sBdatTables)); i++) {
        if (sBdatTables[i] != nullptr) {
            BdatHeader* table = findTable(sBdatTables[i], pName);
            if (table != nullptr) {
                return table;
            }
        }
    }
    return findPageTable(pName);
}

BdatHeader* CBdat::getFP(const char* pName) {
#ifndef __MWERKS__
    if (BdatHeader* overrideTable = findTableOverride(pName)) {
        return overrideTable;
    }
#endif
    return getBaseFP(pName);
}

BdatHeader* CBdat::findPageTable(const char* pName) {
    for (const auto& tables : sPageTables) {
        BdatNameIndexHdr* file = tables;
        BdatHeader* table = file != nullptr ? findTable(file, pName) : nullptr;
        if (table != nullptr) {
            return table;
        }
    }
    return nullptr;
}

BdatHeader* CBdat::getPageFP(const char* pName) {
#ifndef __MWERKS__
    if (BdatHeader* overrideTable = findTableOverride(pName)) {
        return overrideTable;
    }
#endif
    BdatHeader* table = findPageTable(pName);
    return table != nullptr ? table : getBaseFP(pName);
}

// name-guess: what lies at the offset from the start of a table.
template <typename T> static inline const T* tablePtr(const BdatHeader* bdat, u32 offset) {
    return reinterpret_cast<const T*>(reinterpret_cast<const char*>(bdat) + offset);
}

#ifndef __MWERKS__
// Size of a cell in the file, 0 for an unknown type.
static u32 getCellSize(u32 elemType) {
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

// Number of rows that are in the table. The code_mes tables of main.dol have room for 20 rows in front of the strings
// but a maxRow of 37.
static u32 getStoredRowCount(const BdatHeader* bdat) {
    u32 rows = bdat->maxRow;
    if (bdat->stride != 0 && bdat->strOff >= bdat->dataOff) {
        u32 room = (bdat->strOff - bdat->dataOff) / bdat->stride;
        if (room < rows) {
            rows = room;
        }
    }
    return rows;
}

// Reads a cell of a row that is not in the table: toRowIndex lets the row behind the last one through, and maxRow can be
// too large. The Wii reads whatever follows the rows there; those bytes are not cells and have not been converted.
// Outside the table the result is 0.
static BdatWord decodeCellPastEnd(const BdatHeader* bdat, const void* data, u32 elemType) {
    u32 size = getCellSize(elemType);
    u32 tableSize = bdat->strOff + bdat->strLen;
    if (static_cast<const char*>(data) + size > reinterpret_cast<const char*>(bdat) + tableSize) {
        return 0;
    }
    u8 cell[4] = {};
    memcpy(cell, data, size);
    if (size == 2) {
        monado::be_swap_in_place<u16>(cell);
    } else if (size == 4) {
        monado::be_swap_in_place<u32>(cell);
    }
    if (elemType == BDAT_CELL_STRING && monado::load_unaligned<u32>(cell) >= tableSize) {
        return 0; // the address lies outside the table
    }
    return CBdat::decodeValue(bdat, cell, elemType);
}
#endif

// name-guess: turns a row id into a row index; false outside the table.
static inline bool toRowIndex(const BdatHeader* bdat, s32& row) {
    s32 index = row - bdat->rowBase;
    if (bdat->maxRow < index || index < 0) {
        return false;
    }
    row = index;
    return true;
}

// name-guess: cell of a value column in the row with this index, 0 for the other columns.
static inline BdatWord readValueCell(const BdatHeader* bdat, const BdatColEntry* col, s32 row) {
    const char* base = reinterpret_cast<const char*>(bdat);
    const BdatColHdrValue* colHdr = reinterpret_cast<const BdatColHdrValue*>(base + col->colHdrRel);
    if (colHdr->type != 1) {
        return 0;
    }
    const char* data = base + bdat->dataOff;
    data += row * bdat->stride;
    data += colHdr->dataOff;
#ifndef __MWERKS__
    if (static_cast<u32>(row) >= getStoredRowCount(bdat)) {
        return decodeCellPastEnd(bdat, data, colHdr->elemType);
    }
#endif
    return CBdat::decodeValue(bdat, data, colHdr->elemType);
}

const BdatColEntry* CBdat::findColumnEntry(const BdatHeader* bdat, const char* col) {
    if (bdat == nullptr) {
        return nullptr;
    }
    u16 bucketCount = bdat->bucketCount;
#ifdef __MWERKS__
    const u16* buckets = tablePtr<u16>(bdat, bdat->hashBaseOff);
#else
    const u8* buckets = tablePtr<u8>(bdat, bdat->hashBaseOff); // may be unaligned
#endif
    int length = strlen(col);
    if (length > 8) {
        length = 8;
    }
    int hash = 0;
    for (int i = 0; i < length; i++) {
        hash = hash * 7 + static_cast<s8>(col[i]);
    }
#ifdef __MWERKS__
    u16 offset = buckets[static_cast<u32>(hash) % bucketCount];
#else
    u16 offset = monado::load_unaligned<u16>(buckets + (static_cast<u32>(hash) % bucketCount) * sizeof(u16));
#endif
    if (offset == 0) {
        return nullptr;
    }
    const BdatColEntry* entry = tablePtr<BdatColEntry>(bdat, offset);
    while (true) {
        if (strcmp(col, entry->name) == 0) {
            return entry;
        }
        offset = entry->nextOff;
        if (offset == 0) {
            break;
        }
        entry = tablePtr<BdatColEntry>(bdat, offset);
    }
    return nullptr;
}

// Cell of a value column in the row, 0 outside the table.
BdatValue getBdatStringColumnValue(const BdatHeader* bdat, const char* col, s32 index) {
    BdatValue value;
    value.word = 0;
    const BdatColEntry* colEntry = CBdat::findColumnEntry(bdat, col);
    if (colEntry == nullptr) {
        return value;
    }
    value.word = CBdat::readCell(bdat, col, colEntry, index);
    return value;
}

BdatWord CBdat::queryCell(const BdatHeader* bdat, const char* col, s32 row, s32 index) {
    if (bdat == nullptr) {
        return 0;
    }
    const BdatColEntry* colEntry = CBdat::findColumnEntry(bdat, col);
    if (colEntry == nullptr) {
        return 0;
    }
    if (bdat == nullptr) {
        return 0;
    }
    if (!toRowIndex(bdat, row)) {
        return 0;
    }
    return readBdatArrayCell(bdat, colEntry, row, index);
}

u32 CBdat::getArrayCount(const BdatHeader* bdat, const char* col) {
    if (bdat == nullptr) {
        return 0;
    }
    const BdatColEntry* colEntry = CBdat::findColumnEntry(bdat, col);
    if (colEntry == nullptr) {
        return 0;
    }
    if (bdat == nullptr) {
        return 0;
    }
    const BdatColHdrArray* colHdr = tablePtr<BdatColHdrArray>(bdat, colEntry->colHdrRel);
    if (colHdr->type != 2) {
        return 0;
    }
    return colHdr->count;
}

u32 CBdat::getMaxRow(const BdatHeader* bdat) {
    if (bdat == nullptr) {
        return 0;
    }
    return bdat->maxRow;
}

BdatWord CBdat::readCell(const BdatHeader* bdat, const char*, const BdatColEntry* col, s32 row) {
    if (bdat == nullptr) {
        return 0;
    }
    if (!toRowIndex(bdat, row)) {
        return 0;
    }
    return readValueCell(bdat, col, row);
}

u32 CBdat::getElemType(const BdatHeader* bdat, const char* col) {
    if (bdat == nullptr) {
        return 0;
    }
    const BdatColEntry* colEntry = CBdat::findColumnEntry(bdat, col);
    if (colEntry == nullptr) {
        return 0;
    }
    if (bdat == nullptr) {
        return 0;
    }
    return tablePtr<BdatColHdrValue>(bdat, colEntry->colHdrRel)->elemType;
}

u32 CBdat::getRowBase(const BdatHeader* bdat) {
    if (bdat == nullptr) {
        return 0;
    }
    return bdat->rowBase;
}

u32 CBdat::getFlagValue(const BdatHeader* bdat, const char* col1, s32 row, const char* col2) {
    if (bdat == nullptr) {
        return 0;
    }
    if (!toRowIndex(bdat, row)) {
        return 0;
    }
    const BdatColEntry* valueCol = CBdat::findColumnEntry(bdat, col1);
    if (valueCol == nullptr) {
        return 0;
    }
    const BdatColEntry* flagCol = CBdat::findColumnEntry(bdat, col2);
    if (flagCol == nullptr) {
        return 0;
    }
    const BdatColHdrFlag* flagHdr = tablePtr<BdatColHdrFlag>(bdat, flagCol->colHdrRel);
    // The flag column has to take its bits from the value column.
    do {
        if (flagHdr->type == 3) {
            u16 offset = reinterpret_cast<const char*>(valueCol) - reinterpret_cast<const char*>(bdat);
            if (offset == flagHdr->colEntryRel) {
                break;
            }
        }
        return 0;
    } while (0);
    u32 value = readValueCell(bdat, valueCol, row);
#ifndef __MWERKS__
    // The mask is applied to the BdatValue as the Wii has it, with a narrow cell in the upper bits of the word.
    u32 cellSize = getCellSize(tablePtr<BdatColHdrValue>(bdat, valueCol->colHdrRel)->elemType);
    if (cellSize != 0) {
        value <<= (4 - cellSize) * 8;
    }
#endif
    return (value & flagHdr->mask) >> flagHdr->shift;
}

// Read one BDAT column element of the given type from data,
// widening to BdatWord. A string becomes its address.
BdatWord CBdat::decodeValue(const BdatHeader* bdat, const void* data, u32 elemType) {
#ifndef __MWERKS__
    // The cells need not be aligned. Every member of BdatValue lies at its start.
    BdatValue loaded;
    loaded.word = 0;
    memcpy(&loaded, data, getCellSize(elemType));
    if (elemType == BDAT_CELL_STRING) {
        loaded.word += reinterpret_cast<uintptr_t>(bdat);
    }
    return loaded.word;
#else
    const BdatValue* cell = static_cast<const BdatValue*>(data);
    BdatValue val;
    val.word = 0;
    switch (elemType) {
    case BDAT_CELL_U8:
        val.b = cell->b;
        break;
    case BDAT_CELL_U16:
        val.h = cell->h;
        break;
    case BDAT_CELL_U32:
        val.w = cell->w;
        break;
    case BDAT_CELL_S8:
        val.b = cell->b;
        break;
    case BDAT_CELL_S16:
        val.s = cell->s;
        break;
    case BDAT_CELL_S32:
        val.w = cell->w;
        break;
    case BDAT_CELL_STRING:
        val.word = reinterpret_cast<uintptr_t>(bdat) + cell->w;
        break;
    case BDAT_CELL_FIXED:
        val.w = cell->w;
        break;
    }
    return val.word;
#endif
}

// Element `index` of an array column (column type 2) in the row; 0 outside the array.
BdatWord readBdatArrayCell(const BdatHeader* bdat, const BdatColEntry* col, s32 row, s32 index) {
    const BdatColHdrArray* colHdr = tablePtr<BdatColHdrArray>(bdat, col->colHdrRel);
    if (colHdr->type != 2) {
        return 0;
    }
    if (index < 0 || colHdr->count <= index) {
        return 0;
    }
    const char* data = tablePtr<char>(bdat, bdat->dataOff);
    data += row * bdat->stride;
    data += colHdr->dataOff;
    int elemType = colHdr->elemType;
    switch (elemType) {
    case BDAT_CELL_U8:
    case BDAT_CELL_S8:
        data += index;
        break;
    case BDAT_CELL_U16:
    case BDAT_CELL_S16:
        data += index * 2;
        break;
    case BDAT_CELL_U32:
    case BDAT_CELL_S32:
    case BDAT_CELL_STRING:
    case BDAT_CELL_FIXED:
        data += index * 4;
        break;
    default:
        break;
    }
#ifndef __MWERKS__
    if (static_cast<u32>(row) >= getStoredRowCount(bdat)) {
        return decodeCellPastEnd(bdat, data, elemType);
    }
#endif
    return CBdat::decodeValue(bdat, data, elemType);
}

// name-guess: unscramble the bytes [start, end) of a bdat table. Each byte pair
// is XORed with two running key bytes; each key byte then advances by the
// scrambled byte it just consumed.
static inline void unscramble(u8* data, int start, int end, u8 keyLo, u8 keyHi) {
    for (int pos = start; pos < end; pos += 2) {
        u8 b = data[pos];
        data[pos] = b ^ keyHi;
        keyHi += b;
        b = data[pos + 1];
        data[pos + 1] = b ^ keyLo;
        keyLo += b;
    }
}

#ifndef __MWERKS__
// Converts the header of a table from big-endian. It is not scrambled itself, but tells where the scrambled blocks are.
static void convertTableHeader(BdatHeader* table) {
    monado::be_swap_in_place<u16>(reinterpret_cast<u8*>(table) + offsetof(BdatHeader, nameOff), 9); // to scrambleKey
    monado::be_swap_in_place<u32>(reinterpret_cast<u8*>(table) + offsetof(BdatHeader, strOff), 2);  // and strLen
}

// Converts the `count` cells of a value or array column in every row.
static void convertCells(BdatHeader* table, u32 elemType, u32 cellOff, u32 count) {
    u8* row = reinterpret_cast<u8*>(table) + table->dataOff + cellOff;
    u32 cellSize = getCellSize(elemType);
    u32 rows = getStoredRowCount(table);
    for (u32 i = 0; i < rows; i++, row += table->stride) {
        if (cellSize == 2) {
            monado::be_swap_in_place<u16>(row, count);
        } else if (cellSize == 4) {
            monado::be_swap_in_place<u32>(row, count);
        }
    }
}

// Converts the hash table, the columns and the cells. The header must be converted and the table unscrambled.
static void convertTableBody(BdatHeader* table) {
    u8* base = reinterpret_cast<u8*>(table);
    u8* buckets = base + table->hashBaseOff; // may be unaligned
    monado::be_swap_in_place<u16>(buckets, table->bucketCount);
    for (u32 i = 0; i < table->bucketCount; i++) {
        // Each column is in one chain only and has its own header.
        for (u16 offset = monado::load_unaligned<u16>(buckets + i * sizeof(u16)); offset != 0;) {
            BdatColEntry* entry = reinterpret_cast<BdatColEntry*>(base + offset);
            monado::be_swap_in_place<u16>(entry, 2); // colHdrRel, nextOff
            u8* colHdr = base + entry->colHdrRel;
            switch (*colHdr) {
            case BDAT_COL_VALUE: {
                monado::be_swap_in_place<u16>(colHdr + offsetof(BdatColHdrValue, dataOff));
                const BdatColHdrValue* value = reinterpret_cast<BdatColHdrValue*>(colHdr);
                convertCells(table, value->elemType, value->dataOff, 1);
                break;
            }
            case BDAT_COL_ARRAY: {
                monado::be_swap_in_place<u16>(colHdr + offsetof(BdatColHdrArray, dataOff), 2); // and count
                const BdatColHdrArray* array = reinterpret_cast<BdatColHdrArray*>(colHdr);
                convertCells(table, array->elemType, array->dataOff, array->count);
                break;
            }
            case BDAT_COL_FLAG:
                // It has no cells, its bits belong to the value column.
                monado::be_swap_in_place<u32>(colHdr + offsetof(BdatColHdrFlag, mask));
                monado::be_swap_in_place<u16>(colHdr + offsetof(BdatColHdrFlag, colEntryRel));
                break;
            default:
                break;
            }
            offset = entry->nextOff;
        }
    }
}
#endif

// Unscramble every table of a loaded bdat file that still has
// the scrambled flag. The string block is unscrambled first, then the name/hash
// block, each starting from the complemented scramble key.
// On PC each table is also converted from big-endian, once, after it has been unscrambled.
void CBdat::decodeEntries(BdatNameIndexHdr* file) {
    u8* base = reinterpret_cast<u8*>(file);
    u32 count = getTableCount(file);
    u8* data;
    int start;
    int size;
    u32 i;
    u32* offsets;
    for (i = 0, offsets = file->offsets; i < count; offsets++, i++) {
        data = base + getTableOffset(offsets);
        BdatHeader* table = reinterpret_cast<BdatHeader*>(data);
#ifndef __MWERKS__
        if ((table->flags & BDAT_FLAG_NATIVE) != 0) {
            continue;
        }
        table->flags |= BDAT_FLAG_NATIVE;
        convertTableHeader(table);
        if ((table->flags & BDAT_FLAG_SCRAMBLED) == 0) {
            convertTableBody(table);
            continue;
        }
#else
        if ((table->flags & BDAT_FLAG_SCRAMBLED) == 0) {
            continue;
        }
#endif
        u16 key = table->scrambleKey;
        u8 seedHi = (key >> 8) & 0xFF;
        u8 seedLo = key & 0xFF;
        start = table->strOff;
        size = table->strLen;
        unscramble(data, start, start + size, ~seedLo, ~seedHi);
        start = table->nameOff;
        int end = table->hashBaseOff;
        unscramble(data, start, end, ~seedLo, ~seedHi);
        table->flags &= ~BDAT_FLAG_SCRAMBLED;
#ifndef __MWERKS__
        convertTableBody(table);
#endif
    }
}
