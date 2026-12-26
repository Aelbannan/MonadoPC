#pragma once

// Converts save images between the structs the game works on and the bytes of a file of the console: big-endian, with
// the bitfields filled from the most significant bit. Such a file is interchangeable with the console's own.
//
// In both forms every field has the same offset and size (asserted below). A conversion therefore copies the whole
// image and then converts every field wider than a byte where it stands. What is left, padding included, passes
// through unchanged: the CRCs of a file cover it too.
//
// The CRCs in the tag blocks are always those of the file's bytes, also in the structs: updateSaveChecksums fills them
// in and verifySaveChecksumsBE tests them. A conversion does not touch their values.
//
// The thumbnail (CfNandSaveBuf::tex and what follows it) is a TPL file inside the save. TPLGet and the texture decoder
// read such files as they are, so it is big-endian in the structs as well; see encodeThumbnailHeader.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <types.h>

#include "kyoshin/CGameOption.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CfNandManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "monolib/util/MemManager.hpp"

#include <revolution/OS.h>

#include <cstddef>
#include <cstring>
#include <type_traits>

namespace monado {
namespace save {

const u32 SAVE_VERSION = 0x70002;
const u32 SAVE_VERSION_OLD_CRC = 0x70001; // the same layout, but the CRCs are those of MemManager::calculateCrc
const u32 SAVE_VERSION_V1 = 0x60002;      // CfNandSaveImageV1, also with the CRCs of MemManager::calculateCrc

// The layout of the file. ---------------------------------------------------------------------------------------------

#define MONADO_SAVE_OFFSET(type, member, offset) \
    static_assert(offsetof(type, member) == (offset), #type "::" #member " is not where the console has it")
#define MONADO_SAVE_SIZE(type, size) \
    static_assert(sizeof(type) == (size), #type " does not have the size it has on the console")

MONADO_SAVE_SIZE(CfNandSaveTagBlock, 0x10);
MONADO_SAVE_SIZE(CfNandTexBlock, 0x38);
MONADO_SAVE_SIZE(CfNandSaveBuf, 0x9C80);
MONADO_SAVE_SIZE(CfNandSaveBlock, 0x9CA0);
MONADO_SAVE_SIZE(CfNandWorkEntry, 0x304);
MONADO_SAVE_SIZE(CfNandWorkBuf, 0x6C28);
MONADO_SAVE_SIZE(CfNandProgressArea, 0xC);
MONADO_SAVE_SIZE(CfNandPartySnapshot, 0x34);
MONADO_SAVE_SIZE(CfNandCamBlock, 0x10);
MONADO_SAVE_SIZE(CItemData, 0x34);
MONADO_SAVE_SIZE(CItemBlock, 0x12120);
MONADO_SAVE_SIZE(CItemBlockV1, 0x157D0);
MONADO_SAVE_SIZE(cf::CfNandWeatherBlock, 0x10);
MONADO_SAVE_SIZE(CfNandSndArea, 0x10);
MONADO_SAVE_SIZE(MineSaveRecord, 0x6);
MONADO_SAVE_SIZE(CfNandSaveNameTable, 0x234);
MONADO_SAVE_SIZE(CGameOption, 0x40);
MONADO_SAVE_SIZE(CfNandSaveImage, 0x248F0);
MONADO_SAVE_SIZE(CfNandSaveImageV1, 0x27FB0);

MONADO_SAVE_OFFSET(CfNandSaveBuf, mParty, 0x14);
MONADO_SAVE_OFFSET(CfNandSaveBuf, mName, 0x44);
MONADO_SAVE_OFFSET(CfNandSaveBuf, mLevel, 0x64);
MONADO_SAVE_OFFSET(CfNandSaveBuf, tex, 0x80);
MONADO_SAVE_OFFSET(CfNandSaveImage, slot, 0x20);
MONADO_SAVE_OFFSET(CfNandSaveImage, flagTag, 0xA020);
MONADO_SAVE_OFFSET(CfNandSaveImage, gameTag, 0xB250);
MONADO_SAVE_OFFSET(CfNandSaveImage, timeTag, 0x11EA0);
MONADO_SAVE_OFFSET(CfNandSaveImage, partyTag, 0x11ED0);
MONADO_SAVE_OFFSET(CfNandSaveImage, camTag, 0x11F20);
MONADO_SAVE_OFFSET(CfNandSaveImage, itemTag, 0x11F50);
MONADO_SAVE_OFFSET(CfNandSaveImage, wthrTag, 0x24080);
MONADO_SAVE_OFFSET(CfNandSaveImage, sndTag, 0x240B0);
MONADO_SAVE_OFFSET(CfNandSaveImage, mineTag, 0x240E0);
MONADO_SAVE_OFFSET(CfNandSaveImage, tboxTag, 0x24490);
MONADO_SAVE_OFFSET(CfNandSaveImage, optdTag, 0x248A0);
MONADO_SAVE_OFFSET(CfNandWorkEntry, battleParams, 0x17C);
MONADO_SAVE_OFFSET(CfNandWorkEntry, kizuna, 0x1F4);
MONADO_SAVE_OFFSET(CfNandWorkEntry, mUsedExp, 0x2A0);
MONADO_SAVE_OFFSET(CfNandWorkEntry, mTension, 0x2AC);
MONADO_SAVE_OFFSET(CfNandWorkEntry, tail, 0x2C1);
// CfNandWorkBuf::head is a copy of what stands in front of the entries.
MONADO_SAVE_OFFSET(cf::CtrlObjectParamWork, mActiveQuest, 0x50);
MONADO_SAVE_OFFSET(cf::CtrlObjectParamWork, party, 0x1F98);
MONADO_SAVE_OFFSET(cf::CtrlObjectParamWork, eventTable, 0x3890);
MONADO_SAVE_OFFSET(cf::CtrlObjectParamWork, entries, 0x41F0);
MONADO_SAVE_OFFSET(CItemBlock, mCrystals, 0xC6A8);
MONADO_SAVE_OFFSET(CItemBlock, mHeldGems, 0x11AB8);
MONADO_SAVE_OFFSET(CItemBlock, mMoney, 0x120E8);
MONADO_SAVE_OFFSET(CItemBlock, mHeldLegs, 0x1211C);

#undef MONADO_SAVE_OFFSET
#undef MONADO_SAVE_SIZE

// The bitfields as words of the console, whose compiler gives the first field the highest bits. ------------------------

inline u32 packBits(const CItemWord& v) {
    return (u32)v.mId << 20 | (u32)v.mKind << 16 | (u32)v.mRow << 5 | (u32)v.mRank << 2 | (u32)v.mRarity;
}
inline void unpackBits(CItemWord& v, u32 bits) {
    v.mId = bits >> 20;
    v.mKind = bits >> 16 & 0xF;
    v.mRow = bits >> 5 & 0x7FF;
    v.mRank = bits >> 2 & 0x7;
    v.mRarity = bits & 0x3;
}

inline u32 packBits(const CItemRecWord& v) {
    return (u32)v.mId << 21 | (u32)v.mValue << 10 | (u32)v.mRank << 7 | (u32)v.mRate;
}
inline void unpackBits(CItemRecWord& v, u32 bits) {
    v.mId = bits >> 21;
    v.mValue = bits >> 10 & 0x7FF;
    v.mRank = bits >> 7 & 0x7;
    v.mRate = bits & 0x7F;
}

inline u16 packBits(const CItemSlotFlags& v) { return (u16)(v.mId << 4 | v.mGroup << 1 | v.mEnabled); }
inline void unpackBits(CItemSlotFlags& v, u16 bits) {
    v.mId = bits >> 4;
    v.mGroup = bits >> 1 & 0x7;
    v.mEnabled = bits & 0x1;
}

inline u16 packBits(const CItemCylinder& v) { return (u16)(v.mIsCylinder << 15 | v.mEnemyId); }
inline void unpackBits(CItemCylinder& v, u16 bits) {
    v.mIsCylinder = bits >> 15;
    v.mEnemyId = bits & 0x7FFF;
}

inline u8 packBits(const CItemAttr& v) { return (u8)(v.mAtr << 2 | v.mState); }
inline void unpackBits(CItemAttr& v, u8 bits) {
    v.mAtr = bits >> 2;
    v.mState = bits & 0x3;
}

// The two directions. --------------------------------------------------------------------------------------------------

template <typename U> inline void storeBE(u8* out, U value) {
    for (size_t i = 0; i < sizeof(U); i++) {
        out[i] = (u8)(value >> (8 * (sizeof(U) - 1 - i)));
    }
}

template <typename U> inline U loadBE(const u8* in) {
    U value = 0;
    for (size_t i = 0; i < sizeof(U); i++) {
        value = (U)(value << 8 | in[i]);
    }
    return value;
}

template <size_t Size> struct WordOf;
template <> struct WordOf<2> { typedef u16 type; };
template <> struct WordOf<4> { typedef u32 type; };

// Struct to file. Both were copied before, so only the named fields are written.
class FileWriter {
public:
    FileWriter(const void* host, u8* file) : mHost(static_cast<const u8*>(host)), mFile(file) {}

    // Numbers of two or four bytes. Floats go through their bits, which keeps every value.
    template <typename T> void number(const T& field) {
        typename WordOf<sizeof(T)>::type word;
        std::memcpy(&word, &field, sizeof(word));
        storeBE(at(&field), word);
    }
    template <typename T> void bits(const T& field) {
        auto word = packBits(field);
        static_assert(sizeof(word) == sizeof(T), "a bitfield struct is one word");
        storeBE(at(&field), word);
    }

private:
    u8* at(const void* field) const { return mFile + (static_cast<const u8*>(field) - mHost); }

    const u8* mHost;
    u8* mFile;
};

// File to struct.
class FileReader {
public:
    FileReader(const u8* file, void* host) : mFile(file), mHost(static_cast<const u8*>(host)) {}

    template <typename T> void number(T& field) {
        const auto word = loadBE<typename WordOf<sizeof(T)>::type>(at(&field));
        std::memcpy(&field, &word, sizeof(word));
    }
    template <typename T> void bits(T& field) {
        typedef decltype(packBits(field)) Word;
        static_assert(sizeof(Word) == sizeof(T), "a bitfield struct is one word");
        unpackBits(field, loadBE<Word>(at(&field)));
    }

private:
    const u8* at(const void* field) const { return mFile + (static_cast<const u8*>(field) - mHost); }

    const u8* mFile;
    const u8* mHost;
};

// The fields. The functions below serve both directions: `io` is a FileWriter with const structs or a FileReader. ------

template <typename Io, typename... T> void numbers(Io& io, T&... fields) { (io.number(fields), ...); }

template <typename Io, typename T, size_t N> void numberArray(Io& io, T (&fields)[N]) {
    for (T& field : fields) {
        io.number(field);
    }
}

// A field of a struct that the save declares as plain bytes. Constant like the bytes.
template <typename T, typename Byte> auto& viewAs(Byte* bytes) {
    typedef typename std::conditional<std::is_const<Byte>::value, const T, T>::type View;
    return *reinterpret_cast<View*>(bytes);
}

template <typename Io, typename Tag> void convertTag(Io& io, Tag& tag) {
    numbers(io, tag.tag, tag.length, tag.headerSize, tag.crc);
}

template <typename Io, typename Vec> void convertVec(Io& io, Vec& vec) { numbers(io, vec.x, vec.y, vec.z); }

template <typename Io, typename Slot> void convertSlot(Io& io, Slot& slot) {
    numbers(io, slot.mScenarioCounter, slot.mYear, slot.mMonth, slot.mPlayHours, slot.mPlayMinutes, slot.mMapId,
            slot.pad_12, slot.mLevel);
    numberArray(io, slot.mParty.all);
}

// The flags are bits, bytes and halfwords inside words (CfGameFlags::mapIndex shifts them out), so the words count.
template <typename Io, typename Byte> void convertFlags(Io& io, Byte* flagData) {
    const size_t FLAG_WORDS = 0x1214 / 4;
    numberArray(io, viewAs<u32[FLAG_WORDS]>(flagData));
}

template <typename Io, typename Byte> void convertWorkHead(Io& io, Byte* head) {
    typedef cf::CtrlObjectParamWork Work;
    for (size_t offset : {offsetof(Work, mMap), offsetof(Work, mPrevMap)}) {
        auto& map = viewAs<cf::CtrlObjectParamMap>(head + offset);
        numbers(io, map.mId.mAreaId, map.mId.mMapId);
    }
    io.number(viewAs<u32>(head + offsetof(Work, field_48)));
    io.number(viewAs<u16>(head + offsetof(Work, mActiveQuest)));
    io.number(viewAs<s16>(head + offsetof(Work, field_52)));
    io.number(viewAs<s16>(head + offsetof(Work, field_54)));
    io.number(viewAs<s16>(head + offsetof(Work, field_56)));
    // The quest conditions and the two bit sets behind the party are bytes.
    auto& party = viewAs<cf::CtrlObjectParamSlots>(head + offsetof(Work, party));
    numberArray(io, party.ids.all);
    numberArray(io, party.field_34);
    auto& events = viewAs<CEventDataTable>(head + offsetof(Work, eventTable));
    for (auto& weapons : events.mWeapons) {
        numberArray(io, weapons);
    }
    numberArray(io, events.mClock);
}

template <typename Io, typename Entry> void convertWorkEntry(Io& io, Entry& entry, bool hasAwards) {
    auto& head = entry.head;
    io.number(head.mCharaId);
    numberArray(io, head.mItemIds.ids);
    numberArray(io, head.mItemRows.ids);
    io.number(head.gap1A);
    numberArray(io, head.items.items);
    for (auto& item : head.stats.stats) {
        numbers(io, item.hitRangeNear, item.hitRangeFar, item.speed, item.dmgLow, item.dmgHi, item.attLev,
                item.evaRate, item.grdRate, item.armPhy, item.armEth, item.armType, item.flag);
    }
    // The arts table is bytes: CtrlObjectParamArtsState::mPair only copies two of them.

    auto& stats = entry.battleParams;
    numbers(io, stats.level, stats.hp, stats.field_08, stats.tp, stats.maxHp, stats.field_14, stats.maxTp, stats.str,
            stats.agi, stats.eth, stats.dmgLow, stats.dmgHi, stats.atkPhy, stats.armPhy, stats.atkEth, stats.armEth,
            stats.field_34, stats.evasion, stats.critRate, stats.critRateEth, stats.delay, stats.hitRangeNear,
            stats.hitRangeFar, stats.attackAngle, stats.field_50, stats.speedRate);
    numbers(io, stats.elemPhx, stats.elemEth, stats.elemRes4, stats.elemRes5, stats.elemRes6, stats.elemRes7,
            stats.elemRes8, stats.elemRes9, stats.flags.flags);

    auto& skills = entry.kizuna;
    io.number(skills.mLinkPoints);
    // CActorSkillSave::pack copies the five words of CActorParamSkillTable::mRowSp.
    numberArray(io, viewAs<s32[5]>(skills.mRowSp));
    io.number(skills.mActiveSlot);

    numbers(io, entry.mUsedExp, entry.mExp, entry.mAp, entry.mTension.mValue, entry.mTension.mLevel,
            entry.mTension.mTimer, entry.mTension.mScale);

    // CfNandWorkBuf::pack puts the award ids at the first even address, up to the end of the struct.
    if (hasAwards) {
        static_assert(offsetof(CfNandWorkEntry, tail) % 2 == 1, "the award ids start at tail[1]");
        numberArray(io, viewAs<u16[(sizeof(entry.tail) - 1) / 2]>(&entry.tail[1]));
    }
}

template <typename Io, typename Work> void convertWork(Io& io, Work& work) {
    convertWorkHead(io, work.head);
    for (size_t i = 0; i < ARRAY_SIZE(work.entry); i++) {
        convertWorkEntry(io, work.entry[i], i == 0);
    }
}

template <typename Io, typename Progress> void convertProgress(Io& io, Progress& progress) {
    // CfPlayTime places its bitfields the same way in the word on every host.
    numbers(io, progress.playTime, progress.playClock, progress.calendarDay, progress.calendarYear);
}

template <typename Io, typename Party> void convertParty(Io& io, Party& party) {
    for (auto& entry : party.mEntry) {
        convertVec(io, entry.mPos);
        io.number(entry.mAngle);
    }
    io.number(party.mPartyGauge);
}

template <typename Io, typename Camera> void convertCamera(Io& io, Camera& camera) {
    convertVec(io, camera.mRelativePos);
    io.number(camera.followDistance);
}

// What all items start with. The records are only as long as their kind needs, so this may be all there is.
template <typename Io, typename Item> void convertItemHead(Io& io, Item& item) {
    io.bits(item.mWord);
    io.number(item.mAge);
    io.bits(item.mAttr);
}

template <typename Io, typename Gem> void convertGemRecord(Io& io, Gem& gem) {
    io.bits(gem.mWord);
    io.bits(gem.mSlot);
}

// A weapon or a piece of armour.
template <typename Io, typename Item> void convertEquip(Io& io, Item& item) {
    convertItemHead(io, item);
    for (auto& gem : item.mGems) {
        convertGemRecord(io, gem);
    }
    numberArray(io, item.mEntries);
}

template <typename Io, typename Item, size_t N> void convertEquipList(Io& io, Item (&items)[N]) {
    for (Item& item : items) {
        convertEquip(io, item);
    }
}

template <size_t Stride, typename Io, typename Byte, size_t N> void convertPlainList(Io& io, Byte (&list)[N]) {
    static_assert(N % Stride == 0, "whole records");
    for (size_t i = 0; i < N; i += Stride) {
        convertItemHead(io, viewAs<CItemData>(&list[i]));
    }
}

template <typename Io, typename Byte, size_t N> void convertGemList(Io& io, Byte (&list)[N]) {
    static_assert(N % 0x10 == 0, "whole records");
    for (size_t i = 0; i < N; i += 0x10) {
        auto& item = viewAs<CItemData>(&list[i]);
        convertItemHead(io, item);
        convertGemRecord(io, item.mGem);
    }
}

template <typename Io, typename Byte, size_t N> void convertCrystalList(Io& io, Byte (&list)[N]) {
    static_assert(N % 0x1C == 0, "whole records");
    for (size_t i = 0; i < N; i += 0x1C) {
        auto& item = viewAs<CItemData>(&list[i]);
        convertItemHead(io, item);
        for (auto& skill : item.mCrystal.mSkills) {
            io.bits(skill);
        }
        io.number(item.mCrystal.mDropRow);
        io.bits(item.mCylinder);
        io.number(item.pad_1A);
    }
}

// The lists that the two versions of the item block have in common.
template <typename Io, typename Block> void convertItemLists(Io& io, Block& block) {
    convertEquipList(io, block.mHeads);
    convertEquipList(io, block.mBodies);
    convertEquipList(io, block.mArms);
    convertEquipList(io, block.mWaists);
    convertEquipList(io, block.mLegs);
    convertEquipList(io, block.mWeapons);
    convertCrystalList(io, block.mCrystals);
    convertGemList(io, block.mGems);
    convertPlainList<8>(io, block.mArts);
    convertPlainList<8>(io, block.mCollects);
    convertPlainList<8>(io, block.mMaterials);
    convertPlainList<8>(io, block.mValuables);
    io.number(block.mMoney);
    numberArray(io, block.mSortTypes);
    io.number(block.mCharPlaceBits);
}

template <typename Io, typename Block> void convertItems(Io& io, Block& block) {
    convertItemLists(io, block);
    for (auto& gem : block.mHeldGems) {
        convertGemList(io, gem);
    }
    numbers(io, block.mHeldWeapons, block.mExtraPlaces, block.mHeldHeads, block.mHeldBodies, block.mHeldArms,
            block.mHeldWaists, block.mHeldLegs);
}

template <typename Io, typename Block> void convertItemsV1(Io& io, Block& block) {
    convertItemLists(io, block);
    io.number(block.mHeldChars);
}

// Everything behind the item block, the same in both versions.
template <typename Io, typename Image> void convertTail(Io& io, Image& image) {
    convertTag(io, image.wthrTag);
    numbers(io, image.wthrBlock.timer, image.wthrBlock.weather, image.wthrBlock.wind, image.wthrBlock.mapId,
            image.wthrBlock.mapSub, image.wthrBlock.area, image.wthrBlock.landmarkId);
    convertTag(io, image.sndTag);
    numbers(io, image.sndArea.masterVolume, image.sndArea.seVolume, image.sndArea.bgmVolume, image.sndArea.unused);
    convertTag(io, image.mineTag);
    for (auto& mine : image.mineRegion) {
        io.number(mine.mTimer);
    }
    convertTag(io, image.tboxTag);
    io.number(image.names.count);
    for (auto& box : image.names.entries) {
        io.number(box.mObjectId);
        convertVec(io, box.mPos);
        numbers(io, box.mRotY, box.mRank, box.mRow);
    }
    // The options (CGameOption) are bytes.
    convertTag(io, image.optdTag);
}

// Everything from the flags to the camera, the same in both versions.
template <typename Io, typename Image> void convertMiddle(Io& io, Image& image) {
    convertTag(io, image.flagTag);
    convertFlags(io, image.flagData);
    convertTag(io, image.gameTag);
    convertWork(io, image.work);
    convertTag(io, image.timeTag);
    convertProgress(io, image.progress);
    convertTag(io, image.partyTag);
    convertParty(io, image.snapshot);
    convertTag(io, image.camTag);
    convertCamera(io, image.camBlock);
    convertTag(io, image.itemTag);
}

template <typename Io, typename Image> void convertImage(Io& io, Image& image) {
    numbers(io, image.magic, image.totalSize, image.headerSize, image.version);
    convertTag(io, image.slotTag);
    convertSlot(io, image.slot);
    convertMiddle(io, image);
    convertItems(io, viewAs<CItemBlock>(image.itemBlob));
    convertTail(io, image);
}

// The slot of the old version has no CRC and nothing reads it: its bytes stay as they are.
template <typename Io, typename Image> void convertImageV1(Io& io, Image& image) {
    numbers(io, image.magic, image.totalSize, image.pad_08, image.version);
    convertTag(io, image.slotTag);
    convertMiddle(io, image);
    convertItemsV1(io, image.itemBlob);
    convertTail(io, image);
}

// The conversions. They return false when the buffer is too small. ------------------------------------------------------

inline bool serializeSaveImageBE(const CfNandSaveImage& in, u8* outBuf, size_t outSize) {
    if (outBuf == nullptr || outSize < sizeof(in)) {
        return false;
    }
    std::memcpy(outBuf, &in, sizeof(in));
    FileWriter io(&in, outBuf);
    convertImage(io, in);
    return true;
}

inline bool deserializeSaveImageBE(const u8* inBuf, size_t inSize, CfNandSaveImage& out) {
    if (inBuf == nullptr || inSize < sizeof(out)) {
        return false;
    }
    std::memcpy(static_cast<void*>(&out), inBuf, sizeof(out));
    FileReader io(inBuf, &out);
    convertImage(io, out);
    return true;
}

// The same for the version SAVE_VERSION_V1.
inline bool serializeSaveImageV1BE(const CfNandSaveImageV1& in, u8* outBuf, size_t outSize) {
    if (outBuf == nullptr || outSize < sizeof(in)) {
        return false;
    }
    std::memcpy(outBuf, &in, sizeof(in));
    FileWriter io(&in, outBuf);
    convertImageV1(io, in);
    return true;
}

inline bool deserializeSaveImageV1BE(const u8* inBuf, size_t inSize, CfNandSaveImageV1& out) {
    if (inBuf == nullptr || inSize < sizeof(out)) {
        return false;
    }
    std::memcpy(static_cast<void*>(&out), inBuf, sizeof(out));
    FileReader io(inBuf, &out);
    convertImageV1(io, out);
    return true;
}

// The same for the front part of a file, which the list of the slots shows.
template <typename Io, typename Block> void convertBlock(Io& io, Block& block) {
    numbers(io, block.magic, block.totalSize, block.headerSize, block.version);
    convertTag(io, block.slotTag);
    convertSlot(io, block.slot);
}

inline bool serializeSaveBlockBE(const CfNandSaveBlock& in, u8* outBuf, size_t outSize) {
    if (outBuf == nullptr || outSize < sizeof(in)) {
        return false;
    }
    std::memcpy(outBuf, &in, sizeof(in));
    FileWriter io(&in, outBuf);
    convertBlock(io, in);
    return true;
}

inline bool deserializeSaveBlockBE(const u8* inBuf, size_t inSize, CfNandSaveBlock& out) {
    if (inBuf == nullptr || inSize < sizeof(out)) {
        return false;
    }
    std::memcpy(static_cast<void*>(&out), inBuf, sizeof(out));
    FileReader io(inBuf, &out);
    convertBlock(io, out);
    return true;
}

// The version of a file, 0 when it is too short for one.
inline u32 getSaveVersionBE(const u8* file, size_t size) {
    return size < 0x10 ? 0 : loadBE<u32>(file + offsetof(CfNandSaveImage, version));
}

// Turns the header of a thumbnail made with host numbers into that of a TPL file. Its texels are up to the caller.
inline void encodeThumbnailHeader(CfNandTexBlock& block) {
    const CfNandTexBlock host = block;
    FileWriter io(&host, reinterpret_cast<u8*>(&block));
    numbers(io, host.tag, host.numDescriptors, host.descriptorOffset, host.headerOffset, host.clutOffset);
    const CfNandTexSub& sub = host.sub;
    numbers(io, sub.height, sub.width, sub.format, sub.offset, sub.wrapS, sub.wrapT, sub.minFilter, sub.magFilter,
            sub.LODBias);
}

// The CRCs. ------------------------------------------------------------------------------------------------------------

// A part of the file with a CRC. The CRC covers less than CfNandSaveTagBlock::length says, which counts the tag block
// and the padding too.
struct SaveRegion {
    u32 tagOffset;
    u32 dataOffset;
    u32 dataSize;
};

#define MONADO_SAVE_REGION(type, tag, data, size) {offsetof(type, tag), offsetof(type, data), size}
#define MONADO_SAVE_REGIONS_FROM_FLAGS(type) \
    MONADO_SAVE_REGION(type, flagTag, flagData, 0x1214), \
    MONADO_SAVE_REGION(type, gameTag, work, sizeof(CfNandWorkBuf)), \
    MONADO_SAVE_REGION(type, timeTag, progress, sizeof(CfNandProgressArea)), \
    MONADO_SAVE_REGION(type, partyTag, snapshot, sizeof(CfNandPartySnapshot)), \
    MONADO_SAVE_REGION(type, camTag, camBlock, sizeof(CfNandCamBlock)), \
    MONADO_SAVE_REGION(type, itemTag, itemBlob, sizeof(type::itemBlob)), \
    MONADO_SAVE_REGION(type, wthrTag, wthrBlock, sizeof(cf::CfNandWeatherBlock)), \
    MONADO_SAVE_REGION(type, sndTag, sndArea, sizeof(CfNandSndArea)), \
    MONADO_SAVE_REGION(type, mineTag, mineRegion, sizeof(type::mineRegion)), \
    MONADO_SAVE_REGION(type, tboxTag, names, sizeof(CfNandSaveNameTable)), \
    MONADO_SAVE_REGION(type, optdTag, optdBlob, sizeof(type::optdBlob))

const SaveRegion SAVE_REGIONS[12] = {
    MONADO_SAVE_REGION(CfNandSaveImage, slotTag, slot, sizeof(CfNandSaveBuf)),
    MONADO_SAVE_REGIONS_FROM_FLAGS(CfNandSaveImage),
};
const SaveRegion SAVE_REGIONS_V1[11] = {
    MONADO_SAVE_REGIONS_FROM_FLAGS(CfNandSaveImageV1),
};

#undef MONADO_SAVE_REGIONS_FROM_FLAGS
#undef MONADO_SAVE_REGION

// CRC of a part of a file, by the function of its version.
inline u16 calculateSaveCrc(u32 version, const void* data, u32 size) {
    if (version == SAVE_VERSION) {
        return OSCalcCRC16(static_cast<const u8*>(data), size);
    }
    return mtl::MemManager::calculateCrc(data, size);
}

// Whether all CRCs of a file are right. False too for a version the game does not know and for a file that is too short.
inline bool verifySaveChecksumsBE(const u8* file, size_t size) {
    const u32 version = getSaveVersionBE(file, size);
    const SaveRegion* regions = SAVE_REGIONS;
    size_t regionCount = ARRAY_SIZE(SAVE_REGIONS);
    size_t imageSize = sizeof(CfNandSaveImage);
    if (version == SAVE_VERSION_V1) {
        regions = SAVE_REGIONS_V1;
        regionCount = ARRAY_SIZE(SAVE_REGIONS_V1);
        imageSize = sizeof(CfNandSaveImageV1);
    } else if (version != SAVE_VERSION && version != SAVE_VERSION_OLD_CRC) {
        return false;
    }
    if (size < imageSize) {
        return false;
    }
    for (size_t i = 0; i < regionCount; i++) {
        const u32 stored = loadBE<u32>(file + regions[i].tagOffset + offsetof(CfNandSaveTagBlock, crc));
        if (calculateSaveCrc(version, file + regions[i].dataOffset, regions[i].dataSize) != stored) {
            return false;
        }
    }
    return true;
}

// Sets the CRCs of an image to those of its file. `scratch` has room for the file.
inline bool updateSaveChecksums(CfNandSaveImage& image, u8* scratch, size_t scratchSize) {
    if (!serializeSaveImageBE(image, scratch, scratchSize)) {
        return false;
    }
    for (const SaveRegion& region : SAVE_REGIONS) {
        auto& tag = viewAs<CfNandSaveTagBlock>(reinterpret_cast<u8*>(&image) + region.tagOffset);
        tag.crc = calculateSaveCrc(image.version, scratch + region.dataOffset, region.dataSize);
    }
    return true;
}

} // namespace save
} // namespace monado
