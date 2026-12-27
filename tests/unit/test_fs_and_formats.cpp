// Files of the disc, all made up here: U8 archives (src/monado/fs/arc.cpp), the headers of the packs
// (CWorkSystemPack.cpp) and plain files (DvdFileStream on src/monado/fs/dvd.cpp). And the strings that the game puts
// paths together with (FixStr, ConsoleFormat).

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include "monolib/core/CPackItem.hpp"
#include "monolib/util/FixStr.hpp"
#include "test_support.hpp"

#include <nw4r/ut.h>
#include <revolution/ARC.h>
#include <revolution/DVD.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

typedef std::vector<u8> Bytes; // has exactly the size asked for, so ASan sees every byte too many

void appendBE(Bytes& out, u32 value, int size) {
    for (int i = size - 1; i >= 0; i--) {
        out.push_back(static_cast<u8>(value >> (8 * i)));
    }
}

void setBE32(Bytes& out, size_t offset, u32 value) {
    for (size_t i = 0; i < 4; i++) {
        out[offset + i] = static_cast<u8>(value >> (24 - 8 * i));
    }
}

// U8 archives ------------------------------------------------------------------------------------

struct Node {
    bool isFolder;
    const char* name;
    u32 parent;       // of a folder
    u32 next;         // of a folder: the entry after its last one
    const char* data; // of a file
};

Bytes makeArchive(const std::vector<Node>& nodes) {
    std::string names;
    std::vector<u32> nameOffsets;
    for (const Node& node : nodes) {
        nameOffsets.push_back(static_cast<u32>(names.size()));
        names += node.name;
        names += '\0';
    }
    const u32 tableSize = static_cast<u32>(nodes.size() * 12 + names.size());
    const u32 dataStart = (0x20 + tableSize + 31) & ~31u;

    Bytes out;
    std::string data;
    appendBE(out, 0x55AA382D, 4);
    appendBE(out, 0x20, 4);
    appendBE(out, tableSize, 4);
    appendBE(out, dataStart, 4);
    out.resize(0x20);
    for (size_t i = 0; i < nodes.size(); i++) {
        const Node& node = nodes[i];
        appendBE(out, (node.isFolder ? 0x01000000u : 0u) | nameOffsets[i], 4);
        appendBE(out, node.isFolder ? node.parent : dataStart + static_cast<u32>(data.size()), 4);
        appendBE(out, node.isFolder ? node.next : static_cast<u32>(std::strlen(node.data)), 4);
        data += node.isFolder ? "" : node.data;
    }
    out.insert(out.end(), names.begin(), names.end());
    out.resize(dataStart);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

std::vector<std::string> listFolder(ARCHandle& archive, const char* path) {
    std::vector<std::string> names;
    ARCDir dir;
    if (!CHECK_NOTE(ARCOpenDir(&archive, path, &dir), path)) {
        return names;
    }
    ARCDirEntry entry;
    while (names.size() < 100 && ARCReadDir(&dir, &entry)) {
        CHECK_NOTE(ARCConvertPathToEntrynum(&archive, path) < static_cast<s32>(entry.entryNum), entry.name);
        names.push_back(std::string(entry.name) + (entry.isDir ? "/" : ""));
    }
    CHECK_NOTE(!ARCReadDir(&dir, &entry), path);
    CHECK(ARCCloseDir(&dir));
    return names;
}

void testArchive() {
    // The game's archives have all of their files in a folder "." of the root
    Bytes file = makeArchive({
        {true, "", 0, 9, nullptr},           // 0
        {true, ".", 0, 8, nullptr},          // 1
        {false, "a.txt", 0, 0, "first"},     // 2
        {true, "Sub", 1, 7, nullptr},        // 3
        {false, "b.bin", 0, 0, "second"},    // 4
        {true, "deep", 3, 7, nullptr},       // 5
        {false, "c.bin", 0, 0, "third"},     // 6
        {false, "sub.txt", 0, 0, "fourth"},  // 7
        {false, "after.txt", 0, 0, "fifth"}, // 8: beside the "." folder
    });
    ARCHandle archive;
    if (!CHECK(ARCInitHandle(file.data(), &archive))) {
        return;
    }
    CHECK(archive.entryNum == 9);

    const struct {
        const char* path;
        s32 entrynum;
    } paths[] = {
        {"a.txt", 2},      {"/a.txt", 2},         {"./a.txt", 2},      {"A.TXT", 2},       {"sub", 3},
        {"sub/", 3},       {"sub/b.bin", 4},      {"/SUB/B.BIN", 4},   {"sub/./b.bin", 4}, {"sub/deep/c.bin", 6},
        {"sub.txt", 7},    {"after.txt", 8},      {"/", 0},            {".", 0},           {"", 0},
        {"..", 0},         {"sub/deep/..", 3},    {"sub/deep/../b.bin", 4},
        {"b.bin", -1},     {"a.tx", -1},          {"a.txt2", -1},      {"a.txt/b.bin", -1}, {"su/b.bin", -1},
        {"sub/a.txt", -1}, {"sub/after.txt", -1}, {"none/b.bin", -1},
    };
    for (const auto& entry : paths) {
        CHECK_NOTE(ARCConvertPathToEntrynum(&archive, entry.path) == entry.entrynum, entry.path);
    }

    typedef std::vector<std::string> Names;
    CHECK((listFolder(archive, "/") == Names{"a.txt", "Sub/", "sub.txt", "after.txt"}));
    CHECK((listFolder(archive, "sub") == Names{"b.bin", "deep/"}));
    CHECK((listFolder(archive, "sub/deep") == Names{"c.bin"}));
    ARCDir dir;
    CHECK(!ARCOpenDir(&archive, "a.txt", &dir));
    CHECK(!ARCOpenDir(&archive, "none", &dir));

    ARCFileInfo info;
    if (CHECK(ARCOpen(&archive, "sub/deep/c.bin", &info))) {
        CHECK(std::string(static_cast<char*>(ARCGetStartAddrInMem(&info)), ARCGetLength(&info)) == "third");
    }
    CHECK(!ARCOpen(&archive, "sub", &info));
    CHECK(!ARCFastOpen(&archive, -1, &info));
    CHECK(!ARCFastOpen(&archive, 9, &info));

    CHECK(ARCChangeDir(&archive, "sub"));
    CHECK(ARCConvertPathToEntrynum(&archive, "b.bin") == 4);
    CHECK(ARCConvertPathToEntrynum(&archive, "/a.txt") == 2);
    CHECK(!ARCChangeDir(&archive, "b.bin"));

    // Folders that claim more than there is, or that do not get past themselves
    setBE32(file, 0x20 + 5 * 12 + 8, 0xFFFFFFFF);
    CHECK((listFolder(archive, "/sub/deep") == Names{"c.bin", "sub.txt", "after.txt"}));
    setBE32(file, 0x20 + 5 * 12 + 8, 0);
    CHECK(listFolder(archive, "/sub/deep").empty());
    CHECK(ARCConvertPathToEntrynum(&archive, "/none") == -1);

    // Not an archive
    Bytes bad = file;
    bad[0] ^= 1;
    CHECK(!ARCInitHandle(bad.data(), &archive));
    bad = file;
    setBE32(bad, 0x20 + 8, 0); // no entries
    CHECK(!ARCInitHandle(bad.data(), &archive));
    setBE32(bad, 0x20 + 8, 0x10000); // more than the table has room for
    CHECK(!ARCInitHandle(bad.data(), &archive));
    bad = file;
    setBE32(bad, 4, 4); // the table inside the header
    CHECK(!ARCInitHandle(bad.data(), &archive));
}

// Pack headers -----------------------------------------------------------------------------------

struct PackFile {
    u32 hashLow;
    u32 hashHigh;
    u16 sectorCount;
    u32 sector;
};

const size_t PKH_FILE_SIZE_AT = 0xC;
const size_t PKH_FILES_AT = 0x10;
const size_t PKH_HASH_BITS_AT = 0x34;
const size_t PKH_TABLES_AT = 0x78;

// `hashBits` are the bits of a name, counted from its last character, that make up the hash.
Bytes makePackHeader(const std::vector<PackFile>& files, const std::vector<u8>& hashBits, bool hasSectors) {
    Bytes out;
    appendBE(out, 0x00FE1200, 4);
    appendBE(out, 2, 4);
    appendBE(out, PKH_TABLES_AT, 4);
    appendBE(out, 0, 4); // the size, below
    appendBE(out, static_cast<u32>(files.size()), 4);
    out.resize(PKH_HASH_BITS_AT);
    appendBE(out, static_cast<u32>(hashBits.size()), 4);
    out.insert(out.end(), hashBits.begin(), hashBits.end());
    out.resize(PKH_TABLES_AT);
    for (const PackFile& file : files) {
        appendBE(out, file.hashLow, 4);
        appendBE(out, file.hashHigh, 4);
    }
    for (const PackFile& file : files) {
        appendBE(out, file.sectorCount, 2);
    }
    if (hasSectors) {
        for (const PackFile& file : files) {
            appendBE(out, file.sector, 4);
        }
    }
    setBE32(out, PKH_FILE_SIZE_AT, static_cast<u32>(out.size()));
    return out;
}

std::vector<u8> firstBits(int count) {
    std::vector<u8> bits;
    for (int i = 0; i < count; i++) {
        bits.push_back(static_cast<u8>(i));
    }
    return bits;
}

const int PARTITION = 7;

// A pack whose header lies in an archive, as CPackItem::update leaves it.
struct Pack {
    CPackItem item{"test.pkh", PARTITION, -1};

    explicit Pack(Bytes& file) {
        item.mPackHeaderExternal = true;
        item.mPackHeader = reinterpret_cast<PackHeader*>(file.data());
        item.mWorkPackDataSize = static_cast<u32>(file.size());
        item.setupHashTable();
    }

    bool isLoaded() const { return item.mPackHeader != nullptr && !item.mFileReadFailed; }

    // Finds the file with this place, size and first sector. Nothing for the index -1.
    void checkFile(const std::string& name, int index, u32 count, u32 sector) {
        const char* path = nullptr;
        u32 outSector = 0;
        u32 outIndex = 0;
        u32 outCount = 0;
        const bool found = item.lookupFile(name.c_str(), &path, &outSector, &outIndex, &outCount);
        CHECK_NOTE(found == (index >= 0), name);
        if (found && index >= 0) {
            CHECK_NOTE(path == item.mPkbFilename.c_str(), name);
            CHECK_NOTE(outIndex == static_cast<u32>(index), name);
            CHECK_NOTE(outCount == count, name);
            CHECK_NOTE(outSector == sector, name);
        }
    }
};

void checkRejected(Bytes file, const std::string& note) {
    const Bytes before = file;
    Pack pack(file);
    CHECK_NOTE(!pack.isLoaded(), note);
    CHECK_NOTE(pack.item.mFileReadFailed, note);
    CHECK_NOTE(file == before, note);
    pack.checkFile("a", -1, 0, 0);
}

void testPackHeader() {
    // Of names with one character these bits are the whole character. An odd number of files puts the sectors at an
    // address that is no multiple of four.
    const std::vector<PackFile> three = {{'a', 0, 0x0102, 0x00010203}, {'b', 0, 3, 0x80000001}, {'c', 0, 0xFFFF, 0}};
    const Bytes valid = makePackHeader(three, firstBits(8), true);
    {
        Bytes file = valid;
        for (int pass = 0; pass < 2; pass++) { // a header in an archive stays there, converted, for the next CPackItem
            Pack pack(file);
            if (CHECK(pack.isLoaded())) {
                CHECK(pack.item.mPackHeader->mFiles == 3);
                CHECK(pack.item.mPackHeader->mHashValTableLength == 8);
                pack.checkFile("a", 0, 0x0102, 0x00010203);
                pack.checkFile("b", 1, 3, 0x80000001);
                pack.checkFile("c", 2, 0xFFFF, 0);
                pack.checkFile("d", -1, 0, 0);
                pack.checkFile("", -1, 0, 0);
            }
        }
        CHECK(file != valid);
        // Converted and then cut off
        file.pop_back();
        checkRejected(file, "converted");
    }
    {
        // Without sectors: the pack is a partition of CRI
        Bytes file = makePackHeader(three, firstBits(8), false);
        Pack pack(file);
        CHECK(pack.isLoaded());
        CHECK(pack.item.mFileSectors == nullptr);
        pack.checkFile("b", 1, 3, PARTITION);
    }
    {
        // Enough files for the binary search, sorted by the upper half first
        std::vector<PackFile> many;
        for (u32 i = 0; i < 26; i++) {
            many.push_back({(u32{'a'} << 24) | (u32{'b'} << 16) | (u32{'c'} << 8) | 'd', 'A' + i,
                            static_cast<u16>(i + 1), i * 100});
        }
        Bytes file = makePackHeader(many, firstBits(40), true);
        Pack pack(file);
        CHECK(pack.isLoaded());
        for (int i = 0; i < 26; i++) {
            pack.checkFile(std::string(1, static_cast<char>('A' + i)) + "abcd", i, static_cast<u32>(i + 1),
                           static_cast<u32>(i * 100));
        }
        pack.checkFile("@abcd", -1, 0, 0);
        pack.checkFile("[abcd", -1, 0, 0);
        pack.checkFile("Aabce", -1, 0, 0);
        pack.checkFile("abcd", -1, 0, 0);
    }
    {
        Bytes file = makePackHeader({}, firstBits(8), true); // no files at all is no error
        Pack pack(file);
        CHECK(pack.isLoaded());
        pack.checkFile("a", -1, 0, 0);
    }

    for (size_t size = 1; size < valid.size(); size++) {
        checkRejected(Bytes(valid.begin(), valid.begin() + static_cast<std::ptrdiff_t>(size)),
                      "cut off at " + std::to_string(size));
    }
    const struct {
        const char* note;
        size_t offset;
        u32 value;
    } bad[] = {
        {"magic", 0, 0x00FE1201},
        {"larger than the file", PKH_FILE_SIZE_AT, static_cast<u32>(valid.size() + 1)},
        {"one file too many", PKH_FILES_AT, 4},
        {"far too many files", PKH_FILES_AT, 0xFFFFFFFF},
        {"too many bits", PKH_HASH_BITS_AT, 0x41},
        {"far too many bits", PKH_HASH_BITS_AT, 0xFFFFFFFF},
    };
    for (const auto& entry : bad) {
        Bytes file = valid;
        setBE32(file, entry.offset, entry.value);
        checkRejected(file, entry.note);
    }
    // Tables of 4 GB, whose size in 32 bits is 4 bytes, and no sectors that would be too many
    Bytes huge = makePackHeader(three, firstBits(8), false);
    setBE32(huge, PKH_FILES_AT, 0x1999999A);
    setBE32(huge, PKH_FILE_SIZE_AT, PKH_TABLES_AT);
    checkRejected(huge, "tables of 4 GB");
}

// Files ------------------------------------------------------------------------------------------

void setEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str()); // an empty value removes it
#else
    setenv(name, value.c_str(), 1);
#endif
}

u8 byteAt(size_t offset) { return static_cast<u8>(offset * 7 + 1); }

// Reads all of a file in pieces of `piece` bytes. The drive only reads multiples of 32, so the last piece goes on after
// the end of the file, with zeros here, but the position stops at the end.
void checkStream(const char* path, u32 fileSize, u32 piece) {
    const std::string note = std::string(path) + " by " + std::to_string(piece);
    const s32 entrynum = DVDConvertPathToEntrynum(path);
    if (!CHECK_NOTE(entrynum >= 0, note)) {
        return;
    }
    nw4r::ut::DvdFileStream stream(entrynum);
    CHECK_NOTE(stream.GetSize() == fileSize, note);
    CHECK_NOTE(stream.Tell() == 0, note);

    const u32 padded = (fileSize + 31) & ~31u;
    alignas(32) u8 buffer[0x100];
    u32 position = 0;
    while (position < padded) {
        const u32 expected = std::min(piece, padded - position);
        std::memset(buffer, 0xCC, sizeof(buffer));
        CHECK_NOTE(stream.Peek(buffer, piece) == static_cast<s32>(expected), note);
        CHECK_NOTE(stream.Tell() == position, note);
        if (!CHECK_NOTE(stream.Read(buffer, piece) == static_cast<s32>(expected), note)) {
            return;
        }
        bool isRight = true;
        for (u32 i = 0; i < sizeof(buffer); i++) {
            const u32 offset = position + i;
            isRight = isRight && buffer[i] == (i >= expected ? 0xCC : offset < fileSize ? byteAt(offset) : 0);
        }
        CHECK_NOTE(isRight, note + " at " + std::to_string(position));
        position += expected;
        CHECK_NOTE(stream.Tell() == std::min(position, fileSize), note);
    }

    // The end stays the end
    std::memset(buffer, 0xCC, sizeof(buffer));
    for (int i = 0; i < 2; i++) {
        CHECK_NOTE(stream.Read(buffer, piece) == 0, note);
        CHECK_NOTE(stream.Peek(buffer, piece) == 0, note);
    }
    CHECK_NOTE(buffer[0] == 0xCC, note);
    CHECK_NOTE(stream.Tell() == fileSize, note);

    if (fileSize >= 32) {
        stream.Seek(32, nw4r::ut::FileStream::SEEK_ORIGIN_BEG);
        CHECK_NOTE(stream.Tell() == 32, note);
        CHECK_NOTE(stream.Read(buffer, 32) == static_cast<s32>(std::min(32u, padded - 32)), note);
        stream.Seek(1000, nw4r::ut::FileStream::SEEK_ORIGIN_CUR);
        CHECK_NOTE(stream.Tell() == fileSize, note);
    }
}

void testFiles() {
    // Also keeps the test away from a disc image that this computer may have. Before the first call of the DVD
    // functions, which look for their files only once.
    const test::TempDir dir;
    setEnvironment("MONADO_DISC_PATH", "");
    setEnvironment("MONADO_DATA_DIR", dir.path().string());

    const u32 sizes[] = {0, 1, 31, 32, 33, 64, 100, 255};
    std::filesystem::create_directories(dir.path() / "Data");
    for (const u32 size : sizes) {
        std::ofstream out(dir.path() / "Data" / (std::to_string(size) + ".bin"), std::ios::binary);
        for (u32 i = 0; i < size; i++) {
            out.put(static_cast<char>(byteAt(i)));
        }
    }

    for (const u32 size : sizes) {
        for (const u32 piece : {32u, 64u, 0x100u}) {
            checkStream(("/data/" + std::to_string(size) + ".BIN").c_str(), size, piece);
        }
    }
    CHECK(DVDConvertPathToEntrynum("/data/none.bin") == -1);
    CHECK(DVDConvertPathToEntrynum("/data/../data/./32.bin") == DVDConvertPathToEntrynum("data/32.bin"));

    DVDFileInfo info;
    alignas(32) u8 buffer[0x40];
    CHECK(!DVDFastOpen(-1, &info));
    CHECK(!DVDFastOpen(DVDConvertPathToEntrynum("/data"), &info));
    if (CHECK(DVDOpen("/data/33.bin", &info))) {
        CHECK(DVDReadPrio(&info, buffer, 64, 0, 2) == 64);
        CHECK(DVDReadPrio(&info, buffer, 64, 32, 2) < 0); // a whole block after the end
        CHECK(DVDReadPrio(&info, buffer, 32, 64, 2) < 0);
        CHECK(DVDClose(&info));
    }
}

// Strings ----------------------------------------------------------------------------------------

void testStrings() {
    // sprintf is ml::consoleSprintf here, as in the game
    char buffer[64];
    const char* const null = nullptr;
    char* const mutableNull = nullptr;
    CHECK(sprintf(buffer, "[%s]", null) == 2);
    CHECK(std::string(buffer) == "[]");
    CHECK(sprintf(buffer, "[%s|%s|%d|%.1f]", mutableNull, "x", -5, 2.5) == 11);
    CHECK(std::string(buffer) == "[|x|-5|2.5]");
    sprintf(buffer, "[%s%4s]", nullptr, null);
    CHECK(std::string(buffer) == "[    ]");
    sprintf(buffer, "100%%");
    CHECK(std::string(buffer) == "100%");

    ml::FixStr<32> str;
    CHECK(str.empty());
    CHECK(str.size() == 0);
    str.format("%s/%s%02d.%s", "dir", null, 7, "bin");
    CHECK(str == "dir/07.bin");
    CHECK(str.size() == 10);
    str.format("%s", null);
    CHECK(str.empty());

    str = "map/ma01/ma01.arc";
    CHECK(str.size() == 17);
    CHECK(str.find("ma01") == 4);
    CHECK(str.find("ma01", 5) == 9);
    CHECK(str.find("none") == ml::FixStr<32>::npos);
    CHECK(str.rfind("ma01") == 9);
    CHECK(str.rfind(".") == 13);
    CHECK(str.rfind("none") == ml::FixStr<32>::npos);
    CHECK(str.substr(4, 4) == "ma01");
    CHECK(str.substr(4, 4).size() == 4);
    CHECK(str.substr(9) == "ma01.arc");
    str.slice(8);
    CHECK(str == "map/ma01");
    CHECK(str.size() == 8);
    str.slice(20);
    CHECK(str.size() == 8);
    str += ".brres";
    str.append_back("!");
    CHECK(str == "map/ma01.brres!");
    CHECK(str.size() == 15);
    CHECK(str != "map/ma01");
    CHECK(str + "?" == "map/ma01.brres!?");
    const ml::FixStr<32> copy = str;
    CHECK(copy == str.c_str());
    CHECK(copy.size() == 15);

    // The longest that fits
    ml::FixStr<16> full;
    full.format("%s", "123456789012345");
    CHECK(full.size() == 15);
    CHECK(full == "123456789012345");
}

} // namespace

int main() {
    testArchive();
    testPackHeader();
    testFiles();
    testStrings();
    return test::finish("test_fs_and_formats");
}
