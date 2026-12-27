// The save files of the console (src/monado/save/save_serializer.hpp) and the bitfields of the items in them.
//
// CfNandManager.cpp builds and checks the images in functions of its own, which need the whole game; the images here
// are made by hand.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include "monado/save/save_serializer.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace monado::save;

namespace {

typedef std::vector<u8> Bytes; // has exactly the size asked for, so ASan sees every byte too many

const u32 MAGIC_USED = 0x55535244;   // USRD
const u32 MAGIC_UNUSED = 0x444D4D59; // DMMY

struct Free {
    void operator()(void* p) const { std::free(p); }
};
// The images are data and their constructors belong to the game, so they are only memory here.
template <typename Image> using ImagePtr = std::unique_ptr<Image, Free>;
template <typename Image> ImagePtr<Image> makeImage() {
    return ImagePtr<Image>(static_cast<Image*>(std::calloc(1, sizeof(Image))));
}

// Bytes without a pattern that a wrong conversion could keep. The same on every run.
void fillWithNoise(void* data, size_t size) {
    u32 state = 0x12345678;
    for (size_t i = 0; i < size; i++) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        static_cast<u8*>(data)[i] = static_cast<u8>(state >> 24);
    }
}

bool hasBytes(const Bytes& file, size_t offset, std::initializer_list<u8> expected) {
    return offset + expected.size() <= file.size() &&
           std::equal(expected.begin(), expected.end(), file.begin() + static_cast<std::ptrdiff_t>(offset));
}

// Bitfields --------------------------------------------------------------------------------------

template <typename Word, typename Fields> Word bitsOf(const Fields& fields) {
    static_assert(sizeof(Word) == sizeof(Fields), "a bitfield struct is one word");
    Word word;
    std::memcpy(&word, &fields, sizeof(word));
    return word;
}

// `set` sets one field of an otherwise empty struct to its largest value, which has to be `mask` in the word of the
// host, in packBits and back.
template <typename Word, typename Fields, typename Set> void checkField(const char* name, Word mask, const Set& set) {
    Fields fields;
    std::memset(static_cast<void*>(&fields), 0, sizeof(fields));
    set(fields);
    CHECK_NOTE(bitsOf<Word>(fields) == mask, name);
    CHECK_NOTE(packBits(fields) == mask, name);

    Fields unpacked;
    std::memset(static_cast<void*>(&unpacked), 0, sizeof(unpacked));
    unpackBits(unpacked, mask);
    CHECK_NOTE(bitsOf<Word>(unpacked) == mask, name);
}

template <typename Word, typename Fields> void checkWords() {
    for (u32 i = 0; i < 0x10000; i++) {
        const Word word = static_cast<Word>(sizeof(Word) == 4 ? i * 0x9E3779B1u : i);
        Fields fields;
        std::memset(static_cast<void*>(&fields), 0, sizeof(fields));
        unpackBits(fields, word);
        if (packBits(fields) != word || bitsOf<Word>(fields) != word) {
            CHECK_NOTE(false, "word " + std::to_string(word));
            return;
        }
    }
    CHECK(true);
}

#define CHECK_FIELD(type, word, field, max, mask) \
    checkField<word, type>(#type "::" #field, mask, [](type& v) { v.field = max; })

void testBitfields() {
    CHECK_FIELD(CItemWord, u32, mId, 0xFFF, 0xFFF00000u);
    CHECK_FIELD(CItemWord, u32, mKind, 0xF, 0x000F0000u);
    CHECK_FIELD(CItemWord, u32, mRow, 0x7FF, 0x0000FFE0u);
    CHECK_FIELD(CItemWord, u32, mRank, 0x7, 0x0000001Cu);
    CHECK_FIELD(CItemWord, u32, mRarity, 0x3, 0x00000003u);

    CHECK_FIELD(CItemRecWord, u32, mId, 0x7FF, 0xFFE00000u);
    CHECK_FIELD(CItemRecWord, u32, mValue, 0x7FF, 0x001FFC00u);
    CHECK_FIELD(CItemRecWord, u32, mRank, 0x7, 0x00000380u);
    CHECK_FIELD(CItemRecWord, u32, mRate, 0x7F, 0x0000007Fu);

    CHECK_FIELD(CItemSlotFlags, u16, mId, 0xFFF, 0xFFF0);
    CHECK_FIELD(CItemSlotFlags, u16, mGroup, 0x7, 0x000E);
    CHECK_FIELD(CItemSlotFlags, u16, mEnabled, 0x1, 0x0001);

    CHECK_FIELD(CItemCylinder, u16, mIsCylinder, 0x1, 0x8000);
    CHECK_FIELD(CItemCylinder, u16, mEnemyId, 0x7FFF, 0x7FFF);

    CHECK_FIELD(CItemAttr, u8, mAtr, 0x3F, 0xFC);
    CHECK_FIELD(CItemAttr, u8, mState, 0x3, 0x03);

    checkWords<u32, CItemWord>();
    checkWords<u32, CItemRecWord>();
    checkWords<u16, CItemSlotFlags>();
    checkWords<u16, CItemCylinder>();
    checkWords<u8, CItemAttr>();
}

// Images -----------------------------------------------------------------------------------------

template <typename Block> void fillKnownItems(Block& block) {
    CItemData& head = block.mHeads[0];
    head.mWord.mId = 0x123;
    head.mWord.mKind = 0x4;
    head.mWord.mRow = 0x2B3;
    head.mWord.mRank = 5;
    head.mWord.mRarity = 2;
    head.mAge = 0x0102;
    head.mNum = 99;
    head.mAttr.mAtr = 0x2A;
    head.mAttr.mState = 1;
    head.mGems[0].mSlot.mId = 0xABC;
    head.mGems[0].mSlot.mGroup = 5;
    head.mGems[0].mSlot.mEnabled = 1;
    head.mEntries[3] = -2;
    block.mMoney = 999999999; // 0x3B9AC9FF
}

// What the file has for them, with the item block at `items` and the money at `money`.
void checkKnownItems(const Bytes& file, size_t items, size_t money) {
    CHECK(hasBytes(file, items, {0x12, 0x34, 0x56, 0x76, 0x01, 0x02, 99, 0xA9}));
    CHECK(hasBytes(file, items + 0xC, {0xAB, 0xCB}));
    CHECK(hasBytes(file, items + 0x2E, {0xFF, 0xFE}));
    CHECK(hasBytes(file, money, {0x3B, 0x9A, 0xC9, 0xFF}));
}

void testKnownBytes() {
    const auto image = makeImage<CfNandSaveImage>();
    image->magic = MAGIC_USED;
    image->totalSize = sizeof(CfNandSaveImage);
    image->headerSize = 0x10;
    image->version = SAVE_VERSION;
    image->slotTag.crc = 0xBEEF;
    image->slot.mScenarioCounter = -2;
    image->slot.mMinute = 59;
    image->slot.mYear = 2010;
    image->slot.mLevel = 0x0163;
    std::strcpy(image->slot.mName, "Shulk");
    image->progress.playTime = 0x01020304;
    image->camBlock.followDistance = 1.5f;
    fillKnownItems(viewAs<CItemBlock>(image->itemBlob));
    image->names.entries[19].mRow = 0x0A0B;
    image->optdBlob[0] = 7;

    Bytes file(sizeof(CfNandSaveImage));
    CHECK(file.size() == 0x248F0);
    CHECK(serializeSaveImageBE(*image, file.data(), file.size()));
    CHECK(hasBytes(file, 0, {'U', 'S', 'R', 'D', 0x00, 0x02, 0x48, 0xF0, 0, 0, 0, 0x10, 0x00, 0x07, 0x00, 0x02}));
    CHECK(hasBytes(file, 0x1C, {0x00, 0x00, 0xBE, 0xEF}));
    CHECK(hasBytes(file, 0x20, {0xFF, 0xFE, 59, 0, 0x07, 0xDA}));
    CHECK(hasBytes(file, 0x64, {'S', 'h', 'u', 'l', 'k', 0}));
    CHECK(hasBytes(file, 0x84, {0x01, 0x63}));
    CHECK(hasBytes(file, 0x11EB0, {1, 2, 3, 4}));
    CHECK(hasBytes(file, 0x11F3C, {0x3F, 0xC0, 0x00, 0x00}));
    checkKnownItems(file, 0x11F60, 0x11F60 + 0x120E8);
    CHECK(hasBytes(file, 0x244A0 + 4 + 19 * 0x1C + 0x18, {0x0A, 0x0B}));
    CHECK(hasBytes(file, 0x248B0, {7}));
    CHECK(getSaveVersionBE(file.data(), file.size()) == SAVE_VERSION);

    // The front part alone, as the list of the slots reads it
    const auto block = makeImage<CfNandSaveBlock>();
    const Bytes front(file.begin(), file.begin() + sizeof(CfNandSaveBlock));
    CHECK(deserializeSaveBlockBE(front.data(), front.size(), *block));
    CHECK(block->magic == MAGIC_USED);
    CHECK(block->version == SAVE_VERSION);
    CHECK(block->slot.mYear == 2010);
    CHECK(block->slot.mLevel == 0x0163);
    Bytes again(front.size());
    CHECK(serializeSaveBlockBE(*block, again.data(), again.size()));
    CHECK(again == front);

    const auto old = makeImage<CfNandSaveImageV1>();
    old->magic = MAGIC_USED;
    old->version = SAVE_VERSION_V1;
    fillKnownItems(old->itemBlob);
    old->itemBlob.mHeldChars = 0x11223344;
    Bytes oldFile(sizeof(CfNandSaveImageV1));
    CHECK(oldFile.size() == 0x27FB0);
    CHECK(serializeSaveImageV1BE(*old, oldFile.data(), oldFile.size()));
    CHECK(hasBytes(oldFile, 0, {'U', 'S', 'R', 'D'}));
    CHECK(hasBytes(oldFile, 0xC, {0x00, 0x06, 0x00, 0x02}));
    checkKnownItems(oldFile, 0x11F60, 0x11F60 + 0x157A8);
    CHECK(hasBytes(oldFile, 0x11F60 + 0x157CC, {0x11, 0x22, 0x33, 0x44}));
    CHECK(getSaveVersionBE(oldFile.data(), oldFile.size()) == SAVE_VERSION_V1);
}

// No byte gets lost, in either direction and whatever is in the fields, NaNs included.
template <typename Image, typename Write, typename Read>
void checkRoundTrip(const char* name, const Write& write, const Read& read) {
    const auto image = makeImage<Image>();
    fillWithNoise(image.get(), sizeof(Image));
    Bytes file(sizeof(Image));
    CHECK_NOTE(write(*image, file.data(), file.size()), name);
    CHECK_NOTE(std::memcmp(file.data(), image.get(), file.size()) != 0, name);

    const auto result = makeImage<Image>();
    CHECK_NOTE(read(file.data(), file.size(), *result), name);
    CHECK_NOTE(std::memcmp(result.get(), image.get(), sizeof(Image)) == 0, name);

    Bytes again(sizeof(Image));
    CHECK_NOTE(write(*result, again.data(), again.size()), name);
    CHECK_NOTE(again == file, name);

    // Buffers that are too small are left alone
    Bytes small(sizeof(Image) - 1, 0xCD);
    CHECK_NOTE(!write(*image, small.data(), small.size()), name);
    CHECK_NOTE(small == Bytes(sizeof(Image) - 1, 0xCD), name);
    CHECK_NOTE(!write(*image, nullptr, sizeof(Image)), name);
    for (const size_t size : {size_t{0}, size_t{1}, size_t{0x10}, sizeof(Image) / 2, sizeof(Image) - 1}) {
        const Bytes cut(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size));
        CHECK_NOTE(!read(cut.data(), cut.size(), *result), name + (" cut off at " + std::to_string(size)));
    }
    CHECK_NOTE(!read(nullptr, sizeof(Image), *result), name);
    CHECK_NOTE(std::memcmp(result.get(), image.get(), sizeof(Image)) == 0, name);
}

void testRoundTrips() {
    checkRoundTrip<CfNandSaveImage>("V2", serializeSaveImageBE, deserializeSaveImageBE);
    checkRoundTrip<CfNandSaveImageV1>("V1", serializeSaveImageV1BE, deserializeSaveImageV1BE);
    checkRoundTrip<CfNandSaveBlock>("block", serializeSaveBlockBE, deserializeSaveBlockBE);
}

// CRCs -------------------------------------------------------------------------------------------

// The CRC of the old versions takes its bytes as signed numbers (MemManager::calculateCrc): one from 0x80 on overwrites
// what came before it. Only without such bytes does it notice every change.
void clearHighBits(void* data, size_t size) {
    for (size_t i = 0; i < size; i++) {
        static_cast<u8*>(data)[i] &= 0x7F;
    }
}

// Every CRC has to notice a change at both ends of its region and of itself, and none anything else.
template <size_t N> void checkRegions(const char* name, Bytes file, const SaveRegion (&regions)[N]) {
    const auto isValid = [&file] { return verifySaveChecksumsBE(file.data(), file.size()); };
    if (!CHECK_NOTE(isValid(), name)) {
        return;
    }
    std::set<u32> tags;
    for (const SaveRegion& region : regions) {
        const std::string note = std::string(name) + ", region at " + std::to_string(region.dataOffset);
        CHECK_NOTE(region.dataOffset == region.tagOffset + 0x10, note);
        CHECK_NOTE(region.dataOffset + region.dataSize <= file.size(), note);
        tags.insert(region.tagOffset);
        for (const u32 offset : {region.dataOffset, region.dataOffset + region.dataSize - 1, region.tagOffset + 0xC,
                                 region.tagOffset + 0xF}) {
            file[offset] ^= 0x40;
            CHECK_NOTE(!isValid(), note + ", byte " + std::to_string(offset));
            file[offset] ^= 0x40;
        }
        file[region.tagOffset] ^= 0x40; // the name of the region has no CRC
        CHECK_NOTE(isValid(), note);
        file[region.tagOffset] ^= 0x40;
    }
    CHECK_NOTE(tags.size() == N, name);

    for (const size_t size : {size_t{0}, size_t{0xF}, size_t{0x10}, size_t{0x20}, size_t{0xA020}, file.size() - 1}) {
        const Bytes cut(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size));
        CHECK_NOTE(!verifySaveChecksumsBE(cut.data(), cut.size()),
                   name + (" cut off at " + std::to_string(size)));
    }
    file[0xF] ^= 0x08; // a version that the game does not know
    CHECK_NOTE(!isValid(), name);
}

void testChecksums() {
    // The published check values of CRC-16/ARC and CRC-16/XMODEM
    const char* const digits = "123456789";
    CHECK(calculateSaveCrc(SAVE_VERSION, digits, 9) == 0xBB3D);
    CHECK(calculateSaveCrc(SAVE_VERSION_OLD_CRC, digits, 9) == 0x31C3);
    CHECK(calculateSaveCrc(SAVE_VERSION_V1, digits, 9) == 0x31C3);

    CHECK(std::size(SAVE_REGIONS) == 12);
    CHECK(std::size(SAVE_REGIONS_V1) == 11);
    for (const u32 version : {SAVE_VERSION, SAVE_VERSION_OLD_CRC}) {
        const auto image = makeImage<CfNandSaveImage>();
        fillWithNoise(image.get(), sizeof(CfNandSaveImage));
        if (version != SAVE_VERSION) {
            clearHighBits(image.get(), sizeof(CfNandSaveImage));
        }
        image->version = version;
        Bytes file(sizeof(CfNandSaveImage));
        CHECK(!updateSaveChecksums(*image, file.data(), file.size() - 1));
        CHECK(updateSaveChecksums(*image, file.data(), file.size()));
        CHECK(serializeSaveImageBE(*image, file.data(), file.size()));
        checkRegions(version == SAVE_VERSION ? "V2" : "V2 with the old CRC", file, SAVE_REGIONS);
    }

    const auto old = makeImage<CfNandSaveImageV1>();
    fillWithNoise(old.get(), sizeof(CfNandSaveImageV1));
    clearHighBits(old.get(), sizeof(CfNandSaveImageV1));
    old->version = SAVE_VERSION_V1;
    Bytes file(sizeof(CfNandSaveImageV1));
    CHECK(serializeSaveImageV1BE(*old, file.data(), file.size()));
    CHECK(!verifySaveChecksumsBE(file.data(), file.size()));
    for (const SaveRegion& region : SAVE_REGIONS_V1) {
        storeBE<u32>(&file[region.tagOffset + 0xC],
                     mtl::MemManager::calculateCrc(&file[region.dataOffset], region.dataSize));
    }
    checkRegions("V1", file, SAVE_REGIONS_V1);
}

// The file of an unused slot, as NandMakeDummyImage makes it: only the first tag block, and zeros.
void testUnusedSlot() {
    const auto image = makeImage<CfNandSaveImage>();
    image->magic = MAGIC_UNUSED;
    image->totalSize = sizeof(CfNandSaveImage);
    image->headerSize = 0x10;
    image->version = SAVE_VERSION;
    image->slotTag.tag = MAGIC_UNUSED;
    image->slotTag.length = 0xA000;
    image->slotTag.headerSize = 0x10;
    Bytes file(sizeof(CfNandSaveImage));
    CHECK(serializeSaveImageBE(*image, file.data(), file.size()));
    CHECK(hasBytes(file, 0, {'D', 'M', 'M', 'Y', 0x00, 0x02, 0x48, 0xF0, 0, 0, 0, 0x10, 0x00, 0x07, 0x00, 0x02,
                             'D', 'M', 'M', 'Y', 0x00, 0x00, 0xA0, 0x00, 0, 0, 0, 0x10, 0, 0, 0, 0}));
    CHECK(std::all_of(file.begin() + 0x20, file.end(), [](u8 byte) { return byte == 0; }));
    CHECK(verifySaveChecksumsBE(file.data(), file.size())); // the CRC of zeros is zero

    const auto result = makeImage<CfNandSaveImage>();
    CHECK(deserializeSaveImageBE(file.data(), file.size(), *result));
    CHECK(std::memcmp(result.get(), image.get(), sizeof(CfNandSaveImage)) == 0);
    const auto block = makeImage<CfNandSaveBlock>();
    CHECK(deserializeSaveBlockBE(file.data(), file.size(), *block));
    CHECK(block->magic == MAGIC_UNUSED);
    CHECK(block->slotTag.length == 0xA000);

    const auto old = makeImage<CfNandSaveImageV1>();
    old->magic = MAGIC_UNUSED;
    old->version = SAVE_VERSION_V1;
    Bytes oldFile(sizeof(CfNandSaveImageV1));
    CHECK(serializeSaveImageV1BE(*old, oldFile.data(), oldFile.size()));
    CHECK(hasBytes(oldFile, 0, {'D', 'M', 'M', 'Y'}));
    CHECK(verifySaveChecksumsBE(oldFile.data(), oldFile.size()));
    const auto oldResult = makeImage<CfNandSaveImageV1>();
    CHECK(deserializeSaveImageV1BE(oldFile.data(), oldFile.size(), *oldResult));
    CHECK(std::memcmp(oldResult.get(), old.get(), sizeof(CfNandSaveImageV1)) == 0);
}

} // namespace

int main() {
    testBitfields();
    testKnownBytes();
    testRoundTrips();
    testChecksums();
    testUnusedSlot();
    return test::finish("test_save_and_items");
}
