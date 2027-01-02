// Generic runtime BDAT table extension (kyoshin/plugin/BdatExtend + CBdat overrides).

#include "kyoshin/cf/EnhancedBdat.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "test_support.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace {

u32 hashColName(const char* name, u16 bucketCount) {
    int len = static_cast<int>(std::strlen(name));
    if (len > 8) len = 8;
    int h = 0;
    for (int i = 0; i < len; ++i) {
        h = h * 7 + static_cast<s8>(name[i]);
    }
    return static_cast<u32>(h) % bucketCount;
}

// Builds a valid native BDAT table in memory with value, array, string, and flag columns.
struct SyntheticTable {
    std::vector<u8> bytes;

    BdatHeader* header() { return reinterpret_cast<BdatHeader*>(bytes.data()); }
};

SyntheticTable buildSyntheticTable() {
    // Layout:
    //   0x00..0x20 : BdatHeader
    //   table name : "TST_table\0"
    //   column headers (value / array / flag)
    //   hash buckets (8 x u16)
    //   column entries (chained in hash buckets)
    //   row data (2 rows, stride 32 bytes):
    //     +0x00: u8  "u8_col"   (with flag "hi_nibble" mask=0xF0000000 shift=28)
    //     +0x01: s8  "s8_col"
    //     +0x02: u16 "u16_col"
    //     +0x04: s16 "s16_col"
    //     +0x06: u16 "arr_u16"[2] (4 bytes: +0x06..+0x09)
    //     +0x0C: u32 "u32_col"
    //     +0x10: s32 "s32_col"
    //     +0x14: str "name"     (u32 offset)
    //     +0x18: str "tags"[2]  (8 bytes: +0x18..+0x1F)
    //   string pool: "alpha\0beta\0t0\0t1\0"

    std::vector<u8> buf(sizeof(BdatHeader), 0);
    auto appendBytes = [&](const void* data, size_t n) -> u16 {
        const u16 off = static_cast<u16>(buf.size());
        const auto* p = static_cast<const u8*>(data);
        buf.insert(buf.end(), p, p + n);
        return off;
    };

    const char tableName[] = "TST_table";
    const u16 nameOff = appendBytes(tableName, sizeof(tableName));

    auto addValHdr = [&](u8 elemType, u16 dataOff) -> u16 {
        BdatColHdrValue h{BDAT_COL_VALUE, elemType, dataOff};
        return appendBytes(&h, sizeof(h));
    };
    auto addArrHdr = [&](u8 elemType, u16 dataOff, u16 count) -> u16 {
        BdatColHdrArray h{BDAT_COL_ARRAY, elemType, dataOff, count};
        return appendBytes(&h, sizeof(h));
    };

    const u16 hU8 = addValHdr(BDAT_CELL_U8, 0x00);
    const u16 hS8 = addValHdr(BDAT_CELL_S8, 0x01);
    const u16 hU16 = addValHdr(BDAT_CELL_U16, 0x02);
    const u16 hS16 = addValHdr(BDAT_CELL_S16, 0x04);
    const u16 hArrU16 = addArrHdr(BDAT_CELL_U16, 0x06, 2);
    const u16 hU32 = addValHdr(BDAT_CELL_U32, 0x0C);
    const u16 hS32 = addValHdr(BDAT_CELL_S32, 0x10);
    const u16 hName = addValHdr(BDAT_CELL_STRING, 0x14);
    const u16 hTags = addArrHdr(BDAT_CELL_STRING, 0x18, 2);

    // Reserve flag header (we'll patch colEntryRel once u8_col entry offset is known).
    BdatColHdrFlag flagHdr{BDAT_COL_FLAG, 28, 0xF0000000u, 0};
    const u16 hFlag = appendBytes(&flagHdr, sizeof(flagHdr));

    constexpr u16 kBuckets = 8;
    const u16 hashBaseOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kBuckets * sizeof(u16), 0);

    auto addColEntry = [&](const char* colName, u16 colHdrRel) -> u16 {
        const u32 b = hashColName(colName, kBuckets);
        u16 prevHead = 0;
        std::memcpy(&prevHead, buf.data() + hashBaseOff + b * 2, sizeof(u16));

        const u16 entryOff = static_cast<u16>(buf.size());
        const size_t nameLen = std::strlen(colName) + 1;
        buf.resize(buf.size() + 4 + nameLen, 0);
        std::memcpy(buf.data() + entryOff, &colHdrRel, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 2, &prevHead, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 4, colName, nameLen);

        std::memcpy(buf.data() + hashBaseOff + b * 2, &entryOff, sizeof(u16));
        return entryOff;
    };

    const u16 eU8 = addColEntry("u8_col", hU8);
    addColEntry("s8_col", hS8);
    addColEntry("u16_col", hU16);
    addColEntry("s16_col", hS16);
    addColEntry("arr_u16", hArrU16);
    addColEntry("u32_col", hU32);
    addColEntry("s32_col", hS32);
    addColEntry("name", hName);
    addColEntry("tags", hTags);
    addColEntry("hi_nibble", hFlag);

    // Patch flagHdr.colEntryRel -> eU8.
    std::memcpy(buf.data() + hFlag + offsetof(BdatColHdrFlag, colEntryRel), &eU8, sizeof(u16));

    // Align row data to 4 bytes.
    while ((buf.size() & 3u) != 0) buf.push_back(0);

    constexpr u16 kStride = 32;
    constexpr u16 kRows = 2;
    constexpr u16 kRowBase = 1;
    const u16 dataOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kRows * kStride, 0);

    const u32 strOff = static_cast<u32>(buf.size());
    auto appendStr = [&](const char* s) -> u32 {
        const u32 off = static_cast<u32>(buf.size());
        const size_t n = std::strlen(s) + 1;
        buf.insert(buf.end(), reinterpret_cast<const u8*>(s), reinterpret_cast<const u8*>(s) + n);
        return off;
    };

    const u32 sAlpha = appendStr("alpha");
    const u32 sBeta = appendStr("beta");
    const u32 sT0 = appendStr("t0");
    const u32 sT1 = appendStr("t1");
    const u32 strLen = static_cast<u32>(buf.size()) - strOff;

    // Populate row 1 (index 0) and row 2 (index 1).
    auto writeRow = [&](u32 idx, u8 u8v, s8 s8v, u16 u16v, s16 s16v, u16 a0, u16 a1, u32 u32v, s32 s32v,
                        u32 nameStr, u32 tag0, u32 tag1) {
        u8* r = buf.data() + dataOff + idx * kStride;
        std::memcpy(r + 0x00, &u8v, 1);
        std::memcpy(r + 0x01, &s8v, 1);
        std::memcpy(r + 0x02, &u16v, 2);
        std::memcpy(r + 0x04, &s16v, 2);
        std::memcpy(r + 0x06, &a0, 2);
        std::memcpy(r + 0x08, &a1, 2);
        std::memcpy(r + 0x0C, &u32v, 4);
        std::memcpy(r + 0x10, &s32v, 4);
        std::memcpy(r + 0x14, &nameStr, 4);
        std::memcpy(r + 0x18, &tag0, 4);
        std::memcpy(r + 0x1C, &tag1, 4);
    };

    writeRow(0, 0xA5, -12, 1000, -500, 11, 22, 0x12345678u, -99999, sAlpha, sT0, sT1);
    writeRow(1, 0x37, 42, 2000, 777, 33, 44, 0xCAFEBABEu, 123456, sBeta, sT1, sT0);

    BdatHeader hdr{};
    std::memcpy(hdr.magic, "BDAT", 4);
    hdr.flags = 0x01 | BDAT_FLAG_NATIVE;
    hdr.nameOff = nameOff;
    hdr.stride = kStride;
    hdr.hashBaseOff = hashBaseOff;
    hdr.bucketCount = kBuckets;
    hdr.dataOff = dataOff;
    hdr.maxRow = kRows;
    hdr.rowBase = kRowBase;
    hdr.strOff = strOff;
    hdr.strLen = strLen;
    std::memcpy(buf.data(), &hdr, sizeof(hdr));

    return {std::move(buf)};
}

void testExtendPreservesAndAppendsRows() {
    SyntheticTable orig = buildSyntheticTable();
    const BdatHeader* base = orig.header();

    CHECK(CBdat::getRowBase(base) == 1);
    CHECK(CBdat::getMaxRow(base) == 2);
    CHECK(std::strcmp(getBdatStringColumnValue(base, "name", 1).asStr(), "alpha") == 0);
    CHECK(std::strcmp(getBdatStringColumnValue(base, "name", 2).asStr(), "beta") == 0);

    monado::bdat::TableExtender ext(base);
    CHECK(ext.isValid());
    CHECK(ext.storedRowCount() == 2);
    CHECK(ext.nextRowId() == 3);

    // Row 3: brand new row with all types + flag + arrays + strings.
    auto r3 = ext.addRow();
    CHECK(r3.rowId() == 3);
    r3.setU8("u8_col", 0x05)
        .setFlag("u8_col", "hi_nibble", 0xC)
        .setS8("s8_col", -50)
        .setU16("u16_col", 3456)
        .setS16("s16_col", -1234)
        .setArrayU16("arr_u16", 0, 55)
        .setArrayU16("arr_u16", 1, 66)
        .setU32("u32_col", 0xDEADBEEFu)
        .setS32("s32_col", -777777)
        .setString("name", "Cancel Power")
        .setArrayString("tags", 0, "fire")
        .setArrayString("tags", 1, "weapon");

    // Row 4: copied from row 1 with only name and u16_col overridden.
    auto r4 = ext.addRowFrom(1);
    CHECK(r4.rowId() == 4);
    r4.setString("name", "Cancel Recast").setU16("u16_col", 4567);

    std::vector<u8> built = ext.build();
    CHECK(!built.empty());
    const BdatHeader* extended = reinterpret_cast<const BdatHeader*>(built.data());

    CHECK(CBdat::getRowBase(extended) == 1);
    CHECK(CBdat::getMaxRow(extended) == 4);

    // Original rows still intact and strings properly relocated.
    CHECK(getBdatStringColumnValue(extended, "u8_col", 1).b == 0xA5);
    CHECK(CBdat::getFlagValue(extended, "u8_col", 1, "hi_nibble") == 0xA);
    CHECK(getBdatStringColumnValue(extended, "s8_col", 1).sb == -12);
    CHECK(getBdatStringColumnValue(extended, "u16_col", 1).h == 1000);
    CHECK(getBdatStringColumnValue(extended, "s16_col", 1).s == -500);
    CHECK(CBdat::queryCell(extended, "arr_u16", 1, 0) == 11);
    CHECK(CBdat::queryCell(extended, "arr_u16", 1, 1) == 22);
    CHECK(getBdatStringColumnValue(extended, "u32_col", 1).w == 0x12345678u);
    CHECK(static_cast<s32>(getBdatStringColumnValue(extended, "s32_col", 1).w) == -99999);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 1).asStr(), "alpha") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 1, 0)), "t0") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 1, 1)), "t1") == 0);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 2).asStr(), "beta") == 0);

    // Row 3 checks.
    CHECK(getBdatStringColumnValue(extended, "u8_col", 3).b == 0xC5);
    CHECK(CBdat::getFlagValue(extended, "u8_col", 3, "hi_nibble") == 0xC);
    CHECK(getBdatStringColumnValue(extended, "s8_col", 3).sb == -50);
    CHECK(getBdatStringColumnValue(extended, "u16_col", 3).h == 3456);
    CHECK(getBdatStringColumnValue(extended, "s16_col", 3).s == -1234);
    CHECK(CBdat::queryCell(extended, "arr_u16", 3, 0) == 55);
    CHECK(CBdat::queryCell(extended, "arr_u16", 3, 1) == 66);
    CHECK(getBdatStringColumnValue(extended, "u32_col", 3).w == 0xDEADBEEFu);
    CHECK(static_cast<s32>(getBdatStringColumnValue(extended, "s32_col", 3).w) == -777777);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 3).asStr(), "Cancel Power") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 3, 0)), "fire") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 3, 1)), "weapon") == 0);

    // Row 4 (templated from row 1) checks.
    CHECK(getBdatStringColumnValue(extended, "u8_col", 4).b == 0xA5);
    CHECK(getBdatStringColumnValue(extended, "u16_col", 4).h == 4567);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 4).asStr(), "Cancel Recast") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 4, 0)), "t0") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 4, 1)), "t1") == 0);
}

void testEditExistingAndAppendedRows() {
    SyntheticTable orig = buildSyntheticTable();
    monado::bdat::TableExtender ext(orig.header());
    CHECK(ext.isValid());

    // Out-of-range edits return an invalid builder and safely no-op.
    CHECK(!ext.editRow(0).isValid());
    CHECK(!ext.editRow(3).isValid());
    ext.editRow(99).setU16("u16_col", 9999).setString("name", "ignored");

    // Edit existing row 1: change scalar, flag, array elem, and one string while leaving tags[1] untouched.
    auto e1 = ext.editRow(1);
    CHECK(e1.isValid());
    CHECK(e1.rowId() == 1);
    e1.setU16("u16_col", 4321)
        .setFlag("u8_col", "hi_nibble", 0x7)
        .setArrayU16("arr_u16", 1, 88)
        .setString("name", "alpha_edited")
        .setArrayString("tags", 0, "t0_edited");

    // Append row 3, then edit it via editRow(3).
    auto r3 = ext.addRowFrom(2);
    CHECK(r3.isValid());
    CHECK(r3.rowId() == 3);
    auto e3 = ext.editRow(3);
    CHECK(e3.isValid());
    e3.setS16("s16_col", -321).setString("name", "beta_clone");

    std::vector<u8> built = ext.build();
    CHECK(!built.empty());
    const BdatHeader* extended = reinterpret_cast<const BdatHeader*>(built.data());

    CHECK(CBdat::getMaxRow(extended) == 3);

    // Row 1 edited fields updated; untouched fields and untouched string (tags[1]) preserved and relocated.
    CHECK(getBdatStringColumnValue(extended, "u8_col", 1).b == 0x75);
    CHECK(CBdat::getFlagValue(extended, "u8_col", 1, "hi_nibble") == 0x7);
    CHECK(getBdatStringColumnValue(extended, "s8_col", 1).sb == -12);
    CHECK(getBdatStringColumnValue(extended, "u16_col", 1).h == 4321);
    CHECK(CBdat::queryCell(extended, "arr_u16", 1, 0) == 11);
    CHECK(CBdat::queryCell(extended, "arr_u16", 1, 1) == 88);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 1).asStr(), "alpha_edited") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 1, 0)), "t0_edited") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 1, 1)), "t1") == 0);

    // Row 2 untouched.
    CHECK(getBdatStringColumnValue(extended, "u16_col", 2).h == 2000);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 2).asStr(), "beta") == 0);

    // Row 3 edited after addRowFrom(2).
    CHECK(getBdatStringColumnValue(extended, "u16_col", 3).h == 2000);
    CHECK(getBdatStringColumnValue(extended, "s16_col", 3).s == -321);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 3).asStr(), "beta_clone") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 3, 0)), "t1") == 0);
}

void testCopyFromEditedAndAddedRows() {
    SyntheticTable orig = buildSyntheticTable();
    monado::bdat::TableExtender ext(orig.header());

    // Edit row 1, then copy from edited row 1 into new row 3.
    ext.editRow(1).setU16("u16_col", 7777).setString("name", "edited_alpha");
    auto r3 = ext.addRow();
    // Set a string before copyFromRow, then overwrite via copyFromRow(1) to verify stale pending strings are dropped.
    r3.setString("name", "stale_name").setArrayString("tags", 1, "stale_tag").copyFromRow(1);
    CHECK(r3.rowId() == 3);

    // Copy from newly added row 3 into row 4 and override one field.
    auto r4 = ext.addRowFrom(3);
    CHECK(r4.rowId() == 4);
    r4.setArrayString("tags", 0, "r4_tag0");

    // Create row 5 with an unset string cell (tags[1]), then copy row 5 into existing row 2.
    // The unset cell must resolve to "" rather than offset 0 ("BDAT").
    auto r5 = ext.addRow();
    CHECK(r5.rowId() == 5);
    r5.setU16("u16_col", 5555).setString("name", "added_partial").setArrayString("tags", 0, "only_t0");
    ext.editRow(2).copyFromRow(5);

    std::vector<u8> built = ext.build();
    CHECK(!built.empty());
    const BdatHeader* extended = reinterpret_cast<const BdatHeader*>(built.data());

    CHECK(getBdatStringColumnValue(extended, "u16_col", 2).h == 5555);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 2).asStr(), "added_partial") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 2, 0)), "only_t0") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 2, 1)), "") == 0);

    CHECK(getBdatStringColumnValue(extended, "u16_col", 3).h == 7777);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 3).asStr(), "edited_alpha") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 3, 0)), "t0") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 3, 1)), "t1") == 0);

    CHECK(getBdatStringColumnValue(extended, "u16_col", 4).h == 7777);
    CHECK(std::strcmp(getBdatStringColumnValue(extended, "name", 4).asStr(), "edited_alpha") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 4, 0)), "r4_tag0") == 0);
    CHECK(std::strcmp(reinterpret_cast<const char*>(CBdat::queryCell(extended, "tags", 4, 1)), "t1") == 0);
}

std::vector<u8> wrapSingleTableAsBdatFile(const std::vector<u8>& tableBytes) {
    // BdatNameIndexHdr stays big-endian on PC: {s32 count=1, u32 fileSize, u32 offsets[0]=12}.
    const u32 headerSize = 12;
    const u32 totalSize = headerSize + static_cast<u32>(tableBytes.size());
    std::vector<u8> file(totalSize, 0);
    auto writeBE32 = [&](size_t off, u32 v) {
        file[off + 0] = static_cast<u8>((v >> 24) & 0xFF);
        file[off + 1] = static_cast<u8>((v >> 16) & 0xFF);
        file[off + 2] = static_cast<u8>((v >> 8) & 0xFF);
        file[off + 3] = static_cast<u8>(v & 0xFF);
    };
    writeBE32(0, 1);
    writeBE32(4, totalSize);
    writeBE32(8, headerSize);
    std::memcpy(file.data() + headerSize, tableBytes.data(), tableBytes.size());
    return file;
}

void testOverrideRegistry() {
    SyntheticTable orig = buildSyntheticTable();
    std::vector<u8> pageFile = wrapSingleTableAsBdatFile(orig.bytes);
    BdatHeader* pageTable = reinterpret_cast<BdatHeader*>(pageFile.data() + 12);

    monado::bdat::TableExtender ext(orig.header());
    ext.addRow().setString("name", "Extra");
    std::vector<u8> built = ext.build();
    BdatHeader* extended = reinterpret_cast<BdatHeader*>(built.data());

    CBdat::clearTableOverrides();
    CBdat::clearEntry(CBdat::ENTRY_MENU_PAGE);
    CHECK(CBdat::getFP("TST_table") == nullptr);
    CHECK(CBdat::getPageFP("TST_table") == nullptr);

    // Load TST_table into ENTRY_MENU_PAGE and verify an override beats the loaded page table.
    CBdat::setBdatEntry(CBdat::ENTRY_MENU_PAGE, pageFile.data());
    CHECK(CBdat::getPageFP("TST_table") == pageTable);
    CHECK(CBdat::getBaseFP("TST_table") == pageTable);

    CBdat::setTableOverride("TST_table", extended);
    CHECK(CBdat::getFP("TST_table") == extended);
    CHECK(CBdat::getPageFP("TST_table") == extended);
    CHECK(CBdat::getBaseFP("TST_table") == pageTable);

    CBdat::clearTableOverrides();
    CHECK(CBdat::getFP("TST_table") == pageTable);
    CHECK(CBdat::getPageFP("TST_table") == pageTable);

    CBdat::clearEntry(CBdat::ENTRY_MENU_PAGE);
    CHECK(CBdat::getFP("TST_table") == nullptr);
    CHECK(CBdat::getPageFP("TST_table") == nullptr);
}

SyntheticTable buildSyntheticPassiveSkillTable(bool includeCriticalDrain = true) {
    // Minimal BTL_PSVskill with u8 "skill" column for 3 rows (rowBase = 1):
    //   row 1: skill = 0x10 (unrelated)
    //   row 2: skill = SKILL_CRITICAL_HEALS (0x45) when includeCriticalDrain, else 0x15
    //   row 3: skill = 0x20 (unrelated)
    std::vector<u8> buf(sizeof(BdatHeader), 0);
    auto appendBytes = [&](const void* data, size_t n) -> u16 {
        const u16 off = static_cast<u16>(buf.size());
        const auto* p = static_cast<const u8*>(data);
        buf.insert(buf.end(), p, p + n);
        return off;
    };

    const char tableName[] = "BTL_PSVskill";
    const u16 nameOff = appendBytes(tableName, sizeof(tableName));

    BdatColHdrValue hSkill{BDAT_COL_VALUE, BDAT_CELL_U8, 0x00};
    const u16 hSkillOff = appendBytes(&hSkill, sizeof(hSkill));

    constexpr u16 kBuckets = 4;
    const u16 hashBaseOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kBuckets * sizeof(u16), 0);

    const char colName[] = "skill";
    const u32 bucket = hashColName(colName, kBuckets);
    const u16 entryOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + 4 + sizeof(colName), 0);
    std::memcpy(buf.data() + entryOff, &hSkillOff, sizeof(u16));
    std::memcpy(buf.data() + entryOff + 4, colName, sizeof(colName));
    std::memcpy(buf.data() + hashBaseOff + bucket * 2, &entryOff, sizeof(u16));

    const u16 dataOff = static_cast<u16>(buf.size());
    const u8 row2Skill = includeCriticalDrain ? static_cast<u8>(cf::SKILL_CRITICAL_HEALS) : static_cast<u8>(0x15);
    const u8 rows[3] = {0x10, row2Skill, 0x20};
    buf.insert(buf.end(), rows, rows + 3);

    const u32 strOff = static_cast<u32>(buf.size());
    buf.push_back('\0');

    BdatHeader hdr{};
    std::memcpy(hdr.magic, "BDAT", 4);
    hdr.flags = BDAT_FLAG_NATIVE;
    hdr.nameOff = nameOff;
    hdr.stride = 1;
    hdr.hashBaseOff = hashBaseOff;
    hdr.bucketCount = kBuckets;
    hdr.dataOff = dataOff;
    hdr.maxRow = 3;
    hdr.rowBase = 1;
    hdr.strOff = strOff;
    hdr.strLen = 1;
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    return SyntheticTable{std::move(buf)};
}

SyntheticTable buildSyntheticPassiveSkillHelpTable() {
    // Minimal MNU_PSskil with u8 "type" (+0x00) and string "help" (+0x04), stride 8, 3 rows (rowBase = 1).
    std::vector<u8> buf(sizeof(BdatHeader), 0);
    auto appendBytes = [&](const void* data, size_t n) -> u16 {
        const u16 off = static_cast<u16>(buf.size());
        const auto* p = static_cast<const u8*>(data);
        buf.insert(buf.end(), p, p + n);
        return off;
    };

    const char tableName[] = "MNU_PSskil";
    const u16 nameOff = appendBytes(tableName, sizeof(tableName));

    BdatColHdrValue hType{BDAT_COL_VALUE, BDAT_CELL_U8, 0x00};
    BdatColHdrValue hHelp{BDAT_COL_VALUE, BDAT_CELL_STRING, 0x04};
    const u16 hTypeOff = appendBytes(&hType, sizeof(hType));
    const u16 hHelpOff = appendBytes(&hHelp, sizeof(hHelp));

    constexpr u16 kBuckets = 4;
    const u16 hashBaseOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kBuckets * sizeof(u16), 0);

    auto addCol = [&](const char* colName, u16 colHdrRel) {
        const u32 b = hashColName(colName, kBuckets);
        u16 prevHead = 0;
        std::memcpy(&prevHead, buf.data() + hashBaseOff + b * 2, sizeof(u16));
        const u16 entryOff = static_cast<u16>(buf.size());
        const size_t nameLen = std::strlen(colName) + 1;
        buf.resize(buf.size() + 4 + nameLen, 0);
        std::memcpy(buf.data() + entryOff, &colHdrRel, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 2, &prevHead, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 4, colName, nameLen);
        std::memcpy(buf.data() + hashBaseOff + b * 2, &entryOff, sizeof(u16));
    };
    addCol("type", hTypeOff);
    addCol("help", hHelpOff);

    const u16 dataOff = static_cast<u16>(buf.size());
    constexpr u16 kStride = 8;
    buf.resize(buf.size() + 3 * kStride, 0);

    const u32 strOff = static_cast<u32>(buf.size());
    auto addStr = [&](const char* s) -> u32 {
        const u32 off = static_cast<u32>(buf.size());
        const size_t n = std::strlen(s) + 1;
        buf.insert(buf.end(), reinterpret_cast<const u8*>(s), reinterpret_cast<const u8*>(s) + n);
        return off;
    };
    const u32 s1 = addStr("First skill help.");
    const u32 s2 = addStr("Restores 2% HP on a critical hit.");
    const u32 s3 = addStr("Third skill help.");

    const u32 helps[3] = {s1, s2, s3};
    const u8 types[3] = {1, 2, 1};
    for (int i = 0; i < 3; ++i) {
        buf[dataOff + i * kStride] = types[i];
        std::memcpy(buf.data() + dataOff + i * kStride + 4, &helps[i], sizeof(u32));
    }

    BdatHeader hdr{};
    std::memcpy(hdr.magic, "BDAT", 4);
    hdr.flags = BDAT_FLAG_NATIVE;
    hdr.nameOff = nameOff;
    hdr.stride = kStride;
    hdr.hashBaseOff = hashBaseOff;
    hdr.bucketCount = kBuckets;
    hdr.dataOff = dataOff;
    hdr.maxRow = 3;
    hdr.rowBase = 1;
    hdr.strOff = strOff;
    hdr.strLen = static_cast<u32>(buf.size()) - strOff;
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    return SyntheticTable{std::move(buf)};
}

void testPatchPassiveSkillHelpTable() {
    SyntheticTable psv = buildSyntheticPassiveSkillTable();
    SyntheticTable psvNoMatch = buildSyntheticPassiveSkillTable(/*includeCriticalDrain=*/false);
    SyntheticTable help = buildSyntheticPassiveSkillHelpTable();

    // Null tables and tables without SKILL_CRITICAL_HEALS return empty.
    CHECK(cf::enhanced_bdat::patchPassiveSkillHelpTable(nullptr, psv.header(), /*enhanced=*/true).empty());
    CHECK(cf::enhanced_bdat::patchPassiveSkillHelpTable(help.header(), nullptr, /*enhanced=*/true).empty());
    CHECK(cf::enhanced_bdat::patchPassiveSkillHelpTable(help.header(), psvNoMatch.header(), /*enhanced=*/true).empty());

    // Vanilla mode returns empty (no override).
    CHECK(cf::enhanced_bdat::patchPassiveSkillHelpTable(help.header(), psv.header(), /*enhanced=*/false).empty());

    // Enhanced mode edits only the Critical Drain row (row 2) and preserves neighboring rows.
    std::vector<u8> patchedBytes =
        cf::enhanced_bdat::patchPassiveSkillHelpTable(help.header(), psv.header(), /*enhanced=*/true);
    CHECK(!patchedBytes.empty());
    if (patchedBytes.empty()) {
        return;
    }
    const BdatHeader* patched = reinterpret_cast<const BdatHeader*>(patchedBytes.data());

    CHECK(std::strcmp(getBdatStringColumnValue(patched, "help", 1).asStr(), "First skill help.") == 0);
    CHECK(std::strcmp(getBdatStringColumnValue(patched, "help", 2).asStr(),
                      cf::enhanced_bdat::kCriticalDrainEnhancedHelp) == 0);
    CHECK(std::strcmp(getBdatStringColumnValue(patched, "help", 3).asStr(), "Third skill help.") == 0);
    CHECK(getBdatStringColumnValue(patched, "type", 1).b == 1);
    CHECK(getBdatStringColumnValue(patched, "type", 2).b == 2);
    CHECK(getBdatStringColumnValue(patched, "type", 3).b == 1);
}

// A minimal table with a u8, a second column of one or two bytes, a u16 if it has a name, and 3 rows (rowBase = 1).
SyntheticTable buildSyntheticValueTable(const char* tableName, const char* valueName, const u8 (&values)[3],
                                        const char* typeName, BdatCellType typeCell, const u16 (&types)[3],
                                        const char* costName = nullptr, const u16 (&costs)[3] = {0, 0, 0}) {
    std::vector<u8> buf(sizeof(BdatHeader), 0);
    auto appendBytes = [&](const void* data, size_t n) -> u16 {
        const u16 off = static_cast<u16>(buf.size());
        const auto* p = static_cast<const u8*>(data);
        buf.insert(buf.end(), p, p + n);
        return off;
    };

    const u16 nameOff = appendBytes(tableName, std::strlen(tableName) + 1);

    BdatColHdrValue hValue{BDAT_COL_VALUE, BDAT_CELL_U8, 0x00};
    BdatColHdrValue hType{BDAT_COL_VALUE, static_cast<u8>(typeCell), 0x02};
    const u16 hValueOff = appendBytes(&hValue, sizeof(hValue));
    const u16 hTypeOff = appendBytes(&hType, sizeof(hType));
    BdatColHdrValue hCost{BDAT_COL_VALUE, BDAT_CELL_U16, 0x04};
    const u16 hCostOff = appendBytes(&hCost, sizeof(hCost));

    constexpr u16 kBuckets = 4;
    const u16 hashBaseOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kBuckets * sizeof(u16), 0);

    auto addCol = [&](const char* colName, u16 colHdrRel) {
        const u32 b = hashColName(colName, kBuckets);
        u16 prevHead = 0;
        std::memcpy(&prevHead, buf.data() + hashBaseOff + b * 2, sizeof(u16));
        const u16 entryOff = static_cast<u16>(buf.size());
        const size_t nameLen = std::strlen(colName) + 1;
        buf.resize(buf.size() + 4 + nameLen, 0);
        std::memcpy(buf.data() + entryOff, &colHdrRel, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 2, &prevHead, sizeof(u16));
        std::memcpy(buf.data() + entryOff + 4, colName, nameLen);
        std::memcpy(buf.data() + hashBaseOff + b * 2, &entryOff, sizeof(u16));
    };
    addCol(valueName, hValueOff);
    addCol(typeName, hTypeOff);
    if (costName != nullptr) addCol(costName, hCostOff);

    const u16 dataOff = static_cast<u16>(buf.size());
    constexpr u16 kStride = 6;
    buf.resize(buf.size() + 3 * kStride, 0);

    const u32 strOff = static_cast<u32>(buf.size());
    for (int i = 0; i < 3; ++i) {
        buf[dataOff + i * kStride] = values[i];
        std::memcpy(buf.data() + dataOff + i * kStride + 2, &types[i], sizeof(u16));
        std::memcpy(buf.data() + dataOff + i * kStride + 4, &costs[i], sizeof(u16));
    }
    buf.push_back(0); // no strings

    BdatHeader hdr{};
    std::memcpy(hdr.magic, "BDAT", 4);
    hdr.flags = BDAT_FLAG_NATIVE;
    hdr.nameOff = nameOff;
    hdr.stride = kStride;
    hdr.hashBaseOff = hashBaseOff;
    hdr.bucketCount = kBuckets;
    hdr.dataOff = dataOff;
    hdr.maxRow = 3;
    hdr.rowBase = 1;
    hdr.strOff = strOff;
    hdr.strLen = static_cast<u32>(buf.size()) - strOff;
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    return SyntheticTable{std::move(buf)};
}

void testPatchPoisonArts() {
    SyntheticTable arts = buildSyntheticValueTable(
        "pc_arts", "st_val", {20, 100, 60}, "st_type", BDAT_CELL_U16,
        {cf::BATTLE_STATUS_DOT_A, cf::BATTLE_STATUS_DOT_D, cf::BATTLE_STATUS_DOT_C});
    CHECK(cf::enhanced_bdat::patchPoisonArts(nullptr, /*enhanced=*/true).empty());
    CHECK(cf::enhanced_bdat::patchPoisonArts(arts.header(), /*enhanced=*/false).empty());

    // Only poison gets weaker, not the other damage over time.
    std::vector<u8> bytes = cf::enhanced_bdat::patchPoisonArts(arts.header(), /*enhanced=*/true);
    CHECK(!bytes.empty());
    if (bytes.empty()) return;
    const BdatHeader* patched = reinterpret_cast<const BdatHeader*>(bytes.data());
    CHECK(getBdatStringColumnValue(patched, "st_val", 1).b == 20);
    CHECK(getBdatStringColumnValue(patched, "st_val", 2).b == 75);
    CHECK(getBdatStringColumnValue(patched, "st_val", 3).b == 60);
    CHECK(getBdatStringColumnValue(patched, "st_type", 2).h == cf::BATTLE_STATUS_DOT_D);
}

void testPatchChainSkills() {
    SyntheticTable skills = buildSyntheticValueTable(
        "BTL_PSVskill", "val1", {5, 5, 15}, "skill", BDAT_CELL_U8,
        {cf::SKILL_CRITICAL_HEALS, cf::SKILL_CHAIN_CHANCE_UP, cf::SKILL_CHAIN_CHANCE_UP},
        "point_SP", {14, 14, 45});
    CHECK(cf::enhanced_bdat::patchChainSkills(nullptr, /*enhanced=*/true).empty());
    CHECK(cf::enhanced_bdat::patchChainSkills(skills.header(), /*enhanced=*/false).empty());

    // Ties of Friendship gives as much as Chain of Friendship, and other skills stay as they are.
    std::vector<u8> bytes = cf::enhanced_bdat::patchChainSkills(skills.header(), /*enhanced=*/true);
    CHECK(!bytes.empty());
    if (bytes.empty()) return;
    const BdatHeader* patched = reinterpret_cast<const BdatHeader*>(bytes.data());
    CHECK(getBdatStringColumnValue(patched, "val1", 1).b == 5);
    CHECK(getBdatStringColumnValue(patched, "val1", 2).b == 15);
    CHECK(getBdatStringColumnValue(patched, "val1", 3).b == 15);
    // It costs more coins for that, and Chain of Friendship as much as before.
    CHECK(getBdatStringColumnValue(patched, "point_SP", 1).h == 14);
    CHECK(getBdatStringColumnValue(patched, "point_SP", 2).h == 35);
    CHECK(getBdatStringColumnValue(patched, "point_SP", 3).h == 45);
}

} // namespace

int main() {
    testExtendPreservesAndAppendsRows();
    testEditExistingAndAppendedRows();
    testCopyFromEditedAndAddedRows();
    testOverrideRegistry();
    testPatchPassiveSkillHelpTable();
    testPatchPoisonArts();
    testPatchChainSkills();
    return test::finish("bdat_extend");
}
