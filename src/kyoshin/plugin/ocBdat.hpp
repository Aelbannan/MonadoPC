#pragma once

#include <types.h>
#include "monolib/vm/yvm2.h"

struct BdatHeader;

// Type of a cell in a bdat table. name-guess
enum BdatCellType {
    BDAT_CELL_NONE = 0,
    BDAT_CELL_U8 = 1,
    BDAT_CELL_U16 = 2,
    BDAT_CELL_U32 = 3,
    BDAT_CELL_S8 = 4,
    BDAT_CELL_S16 = 5,
    BDAT_CELL_S32 = 6,
    BDAT_CELL_STRING = 7, // offset in the table
    BDAT_CELL_FIXED = 8 // VM_TYPE_FIXED of the scripts
};

// Type of a column, the first byte of its header. name-guess
enum BdatColType {
    BDAT_COL_VALUE = 1,
    BDAT_COL_ARRAY = 2,
    BDAT_COL_FLAG = 3
};

// Bits of BdatHeader::flags; bit 0 is set in every file on the disc. name-guess
enum BdatTableFlag {
    BDAT_FLAG_SCRAMBLED = 0x02,
    BDAT_FLAG_NATIVE = 0x80 // PC only: the table has been converted to the byte order of the host
};

// A cell as an integer that can also hold the address of a string.
typedef uintptr_t BdatWord;

// A cell as getBdatStringColumnValue returns it, one BdatWord. Narrow columns are its first byte or halfword (b, h, s).
union BdatValue {
    BdatWord word; // the whole value, wide enough for str
    u32 w;
    u16 h;
    s16 s;
    u8 b;
    s8 sb;
    char* str;

    // name-guess: the byte column by reference, it is then read in front of a following call
    // (CfMapItemManager::updateMapItems).
    const u8& asU8() const { return b; }
    // name-guess: the signed byte and the string column by value.
    s8 asS8() const { return sb; }
    char* asStr() const { return str; }
};

#pragma pack(push, 1)

// Fixed header at the start of every bdat table.
struct BdatHeader {
    char magic[4];    // +0x00: "BDAT"
    u8 flags;         // +0x04: BdatTableFlag
    u8 pad_05;        // +0x05
    u16 nameOff;      // +0x06: table name; the scrambled name/hash block
                      //        runs from here to hashBaseOff
    u16 stride;       // +0x08: row stride in bytes
    u16 hashBaseOff;  // +0x0A: offset from table start to hash bucket table
    u16 bucketCount;  // +0x0C: number of hash buckets
    u16 dataOff;      // +0x0E: offset from table start to row data
    u16 maxRow;       // +0x10: maximum valid row index
    u16 rowBase;      // +0x12: minimum valid row index (rowBase)
    u16 pad_14;       // +0x14
    u16 scrambleKey;  // +0x16: seed of both scrambled blocks
    u32 strOff;       // +0x18: scrambled string block offset
    u32 strLen;       // +0x1C: scrambled string block length
};

// Column entry in bdat hash chain.
struct BdatColEntry {
    u16 colHdrRel;    // +0x00: relative offset to column header (from table start)
    u16 nextOff;      // +0x02: next entry offset (0 = end of chain)
    char name[1];     // +0x04: null-terminated name (variable length)
};

// Column header for type 1 (value).
struct BdatColHdrValue {
    u8 type;          // +0x00: 1
    u8 elemType;      // +0x01: element type enum
    u16 dataOff;      // +0x02: column data offset within row
};

// Column header for type 2 (array).
struct BdatColHdrArray {
    u8 type;          // +0x00: 2
    u8 elemType;      // +0x01: element type
    u16 dataOff;      // +0x02: column data offset within row
    u16 count;        // +0x04: array element count
};

// Column header for type 3 (flag).
struct BdatColHdrFlag {
    u8 type;          // +0x00: 3
    u8 shift;         // +0x01: right-shift amount
    u32 mask;         // +0x02: bitmask
    u16 colEntryRel;  // +0x06: relative offset to the value column entry
};

// A loaded file: the number of its tables and their offsets from the start of the file.
// On PC this header stays big-endian, see getTableCount and getTableOffset; only the tables are converted.
struct BdatNameIndexHdr {
    s32 count;       // +0x00
    u32 fileSize;    // +0x04
    u32 offsets[];   // +0x08 (flexible array of u32 table offsets)
};

#pragma pack(pop)

// The loaded files. They are statics of the file, so no function uses the instance; most callers fetch it all the same.
class CBdat {
public:
    CBdat() {}
    static CBdat* getInstance(); // name-guess

    // Table with the name in one of the registered files, NULL if there is none.
    static BdatHeader* getFP(const char* pName);
    // PC version: table lookup ignoring runtime overrides, and override registry for extended tables.
    static BdatHeader* getBaseFP(const char* pName);
    static void setTableOverride(const char* pName, BdatHeader* table);
    static void clearTableOverrides();

    // The same in one file.
    static BdatHeader* findTable(BdatNameIndexHdr* file, const char* pName);

    // PC version: the texts of a page of the main menu, see KyoshinHeap::getPageBdatBuffer. Each player has their own.
    static constexpr u32 ENTRY_MENU_PAGE = 7;
    static constexpr u32 ENTRY_MENU_PAGE_MES = 8; // bdat_menu_mes for a page that needs two files
    // As getFP, but first in the files of the page: a window of another player may have the same table, and closes earlier.
    static BdatHeader* getPageFP(const char* pName);
    static BdatHeader* findPageTable(const char* pName); // only in those

    static void clearEntries();
    static void setBdatEntry(u32, void*);
    static void clearEntry(u32 idx);

    // Raw-table queries; `bdat` is a loaded table image (BdatHeader at +0).
    static void decodeEntries(BdatNameIndexHdr* file);
    static BdatWord decodeValue(const BdatHeader* bdat, const void* data, u32 type);
    static const BdatColEntry* findColumnEntry(const BdatHeader* bdat, const char* col);
    static BdatWord queryCell(const BdatHeader* bdat, const char* col, s32 row, s32 index);
    static u32 getArrayCount(const BdatHeader* bdat, const char* col);
    static BdatWord readCell(const BdatHeader* bdat, const char* col, const BdatColEntry* colEntry, s32 row);
    static u32 getElemType(const BdatHeader* bdat, const char* col);
    static u32 getFlagValue(const BdatHeader* bdat, const char* col1, s32 row, const char* col2);

    // First row id of a table and its number of rows (0 without a table).
    static u32 getMaxRow(const BdatHeader* bdat);
    static u32 getRowBase(const BdatHeader* bdat);
};


// Value of a column. Callers take the byte or halfword they want of the result.
BdatValue getBdatStringColumnValue(const BdatHeader* bdat, const char* col, s32 index);
BdatWord readBdatArrayCell(const BdatHeader* bdat, const BdatColEntry* col, s32 row, s32 index);
void writeBdatVmArg(VMArg* out, BdatValue* value, u32 type);
int getVal(VMThread* pThread, BdatHeader* bdat);
int getArrayVal(VMThread* pThread, BdatHeader* bdat);

void ocBdatRegist();
