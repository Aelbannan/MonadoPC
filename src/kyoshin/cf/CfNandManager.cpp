#include <memory>
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfCamUtil.hpp"
#include <types.h>
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include <cstring>
#include "kyoshin/cf/CfNandManager.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"
#include "kyoshin/cf/CfTFile.hpp"
#include "kyoshin/cf/Bestiary.hpp" // PC version
#include "kyoshin/cf/CameraLock.hpp" // PC version
#include "kyoshin/cf/ExpertMode.hpp" // PC version

#include "monolib/util/MemManager.hpp"
#include "monolib/nand/CNand.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/util/FixStr.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/CNandData.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/scn/CScn.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfCamBase.hpp"
#include "kyoshin/cf/CfRes.hpp"

char sNandDirEntryBuffer[0x200] __attribute__((aligned(32))); // directory listing and the per-slot save headers
CfNandPartySnapshot gCfNandPartySnapshot;
cf::CfNandManager* gpCfNandManager;
unsigned char gCfNandFileEventPending;
bool gNandInWater;
unsigned short gNandSlotsFound;  // name-guess: bit per save slot whose file is there
enum CfNandCaptureState {
    NAND_CAPTURE_IDLE = 0,
    NAND_CAPTURE_ARMED = 1,
    NAND_CAPTURE_COPIED = 2,
    NAND_CAPTURE_READY = 3
};
unsigned short gCfNandCaptureState;
unsigned short gNandIsApplying; // name-guess: a loaded save is being put into the game
// name-guess: read from the save image in CfNandSaveImage::apply, copied to PAUSE_FLAG_SAVE_EVENT and cleared by CfGameManager
// after the load
unsigned short gCfNandRestoredEventFlag;
u32 gNandDirEntryCount;  // name-guess: number of entries that nand.readdir found
u8* gpCfNandCaptureBuf;    // the thumbnail, then the screen it is made from
u8* gpCfNandCaptureScreen; // the second part

int NandCheckSave(CfNandSaveImage* image);
int NandImageMake(CfNandSaveImage* image, bool isEventSave);

class CScn;
#include "kyoshin/CGameOption.hpp"
#include "kyoshin/cf/CfSoundMan.hpp"

#ifndef __MWERKS__
#include "monado/profiles.hpp"
#include "monado/save/enhanced_save.hpp"
#include "monado/save/save_serializer.hpp"
#include "monado/save/save_sidecar.hpp"

#include <algorithm>
#include <iterator>
#endif

// Beginning of the names of the save files.
const char* sNandSaveFileStem = "monado";

void NandMakeFileName(ml::FixStr<32>& name, u8 slot);

// The files are those of the console, big-endian, and the game works on structs of the host. These functions stand
// between the two; on the console they hand the image through.
#ifdef __MWERKS__
static inline void* NandGetReadBuffer(void* payload) { return payload; }
static inline u32 NandGetReadSize(u32 size) { return size; }
static inline const void* NandGetWriteBuffer(const CfNandSaveImage* image) { return image; }
static inline const CfNandSaveImageV1* NandGetFileView(const CfNandSaveImageV1* image) { return image; }
#else
// The file being read or written. One is enough, as the requests run one after the other.
alignas(32) static u8 sNandFileBuffer[NAND_SAVE_FILE_SIZE];
// The file of an image whose CRCs are looked at.
alignas(32) static u8 sNandCrcBuffer[NAND_SAVE_FILE_SIZE];

static_assert(sizeof(CfNandSaveImage) <= NAND_SAVE_FILE_SIZE && sizeof(CfNandSaveImageV1) <= NAND_SAVE_FILE_SIZE,
              "an image fits into its file");

// A file of an Enhanced profile (enhanced_save.hpp), which has the one above in it. In a Vanilla profile only its
// beginning is looked at, to know such a file.
static u8 sNandEnhancedBuffer[monado::save::enhanced::kMaxFileSize];
static std::string sNandEnhancedFile; // being written

static_assert(monado::save::enhanced::kImageSize == NAND_SAVE_FILE_SIZE, "an image is a whole file of the console");

// A file that is too short must not be completed by the one read before. Nor by zeros: the CRC of zeros is zero, so a
// part that is missing with its CRC would pass. No CRC of 16 bits has the value that 0xFF bytes make.
static void* NandGetReadBuffer(void*) {
    std::memset(sNandFileBuffer, 0xFF, sizeof(sNandFileBuffer));
    if (monado::profiles::isEnhanced()) {
        std::memset(sNandEnhancedBuffer, 0xFF, sizeof(sNandEnhancedBuffer));
        return sNandEnhancedBuffer;
    }
    return sNandFileBuffer;
}

// An Enhanced file is always read as a whole, as its CRCs cover all of it.
static u32 NandGetReadSize(u32 size) {
    return monado::profiles::isEnhanced() ? sizeof(sNandEnhancedBuffer) : size;
}

// The version tells which of the two layouts an image has.
static const u8* NandEncodeImage(const CfNandSaveImage* image, u8* file) {
    std::memset(file, 0, NAND_SAVE_FILE_SIZE);
    if (image->version == monado::save::SAVE_VERSION_V1) {
        monado::save::serializeSaveImageV1BE(*reinterpret_cast<const CfNandSaveImageV1*>(image), file,
                                             NAND_SAVE_FILE_SIZE);
    } else {
        monado::save::serializeSaveImageBE(*image, file, NAND_SAVE_FILE_SIZE);
    }
    return file;
}

// Whether a file has the size it says and all its tag blocks. Zeros in their place have a right CRC, that of zeros.
static bool NandHasAllBlocks(const u8* file) {
    const u32 version = monado::save::getSaveVersionBE(file, NAND_SAVE_FILE_SIZE);
    auto hasTag = [file](const monado::save::SaveRegion& region) {
        const u8* block = file + region.tagOffset;
        return monado::save::loadBE<u32>(block + offsetof(CfNandSaveTagBlock, tag)) != 0 &&
               monado::save::loadBE<u32>(block + offsetof(CfNandSaveTagBlock, length)) != 0;
    };
    const bool isDummy =
        monado::save::loadBE<u32>(file + offsetof(CfNandSaveImage, magic)) == 'DMMY';
    if (version == monado::save::SAVE_VERSION_V1) {
        if (isDummy) {
            return true;
        }
        return std::all_of(std::begin(monado::save::SAVE_REGIONS_V1), std::end(monado::save::SAVE_REGIONS_V1), hasTag);
    }
    if (monado::save::loadBE<u32>(file + offsetof(CfNandSaveImage, totalSize)) != sizeof(CfNandSaveImage)) {
        return false;
    }
    // The file of an unused slot only has the first one (NandMakeDummyImage).
    if (isDummy) {
        return hasTag(monado::save::SAVE_REGIONS[0]);
    }
    return std::all_of(std::begin(monado::save::SAVE_REGIONS), std::end(monado::save::SAVE_REGIONS), hasTag);
}

static const CfNandSaveImageV1* NandGetFileView(const CfNandSaveImageV1* image) {
    return reinterpret_cast<const CfNandSaveImageV1*>(
        NandEncodeImage(reinterpret_cast<const CfNandSaveImage*>(image), sNandCrcBuffer));
}

static u32 NandTexSize(int w, int h);
void NandMakeThumbnailTex(CfNandTexBlock* block, bool isBlank);

// Whether the thumbnail of a slot is the picture that NandMakeThumbnailTex makes, with all its texels in the slot.
static bool NandHasThumbnail(const CfNandSaveBuf& slot) {
    using monado::save::loadBE;
    const u8* tex = reinterpret_cast<const u8*>(&slot.tex);
    const u8* sub = tex + offsetof(CfNandTexBlock, sub);
    const u32 texelOffset = loadBE<u32>(sub + offsetof(CfNandTexSub, offset));
    const u32 texSize = sizeof(CfNandSaveBuf) - offsetof(CfNandSaveBuf, tex);
    return loadBE<u32>(tex + offsetof(CfNandTexBlock, tag)) == 0x20AF30 &&
           loadBE<u32>(tex + offsetof(CfNandTexBlock, numDescriptors)) == 1 &&
           loadBE<u32>(tex + offsetof(CfNandTexBlock, descriptorOffset)) == 0xC &&
           loadBE<u32>(tex + offsetof(CfNandTexBlock, headerOffset)) == offsetof(CfNandTexBlock, sub) &&
           loadBE<u32>(tex + offsetof(CfNandTexBlock, clutOffset)) == 0 &&
           loadBE<u16>(sub + offsetof(CfNandTexSub, width)) == 164 &&
           loadBE<u16>(sub + offsetof(CfNandTexSub, height)) == 116 &&
           loadBE<u32>(sub + offsetof(CfNandTexSub, format)) == 4 && (texelOffset & 0x1F) == 0 &&
           texelOffset >= sizeof(CfNandTexBlock) && texelOffset <= texSize - NandTexSize(164, 116);
}

// The front part of a file of the version SAVE_VERSION_V1, in the form of the later ones. The two headers differ in one
// word, which the old one leaves unused. The slot has the same place and size in both, and is taken to have the same
// fields: the game itself never reads that of an old file. No CRC covers it, so what the list of the slots relies on is
// made safe here, and verifyBlock looks at the rest.
static void NandUpgradeSlotV1(CfNandSaveBlock& block) {
    block.headerSize = sizeof(CfNandSaveTagBlock);
    block.slot.mName[sizeof(block.slot.mName) - 1] = '\0';
    if (!NandHasThumbnail(block.slot)) {
        NandMakeThumbnailTex(&block.slot.tex, true);
    }
}

// Whether the slot of an old file can be one that the game wrote. Stands in for the CRC that it does not have; what is
// missing of a file that is too short reads as 0xFF (NandGetReadBuffer).
static bool NandIsSlotPlausibleV1(const CfNandSaveBlock& block) {
    const CfNandSaveBuf& slot = block.slot;
    // The list looks up the names of the map and the icons of the members in these tables.
    if (cf::CfBdat::getFldMapList() != nullptr && cf::CfBdat::findMapRow(slot.mMapId, slot.mAreaId) == 0) {
        return false;
    }
    BdatHeader* members = cf::CfBdat::spBtlPcListFileData;
    if (members != nullptr) {
        const int end = CBdat::getRowBase(members) + CBdat::getMaxRow(members);
        // Validate battle[3] + reserve[6] (indices 0..8); guests[3] (9..11) are FLD_npclist rows.
        for (int i = 0; i < 9; i++) {
            const int id = slot.mParty.all[i];
            if (id < 0 || id >= end) {
                return false;
            }
        }
    }
    return block.magic == 'USRD' && slot.mMonth >= 1 && slot.mMonth <= 12 && slot.mDayOfMonth >= 1 &&
           slot.mDayOfMonth <= 31 && slot.mHour < 24 && slot.mMinute < 60 && slot.mSecond < 60 &&
           slot.mPlayMinutes < 64 && slot.mScenarioCounter >= 0 && slot.mMapId != 0;
}

// Hands what was read to the request that asked for it.
static void NandDecodeFile(const CfNandEvent& request) {
    if (request.mPayload == nullptr) {
        return;
    }
    switch (request.mType) {
    case NAND_REQ_LOAD:
    case NAND_REQ_LOAD_OR_STOP:
    case NAND_REQ_CHECK_SLOT: {
        const u32 version = monado::save::getSaveVersionBE(sNandFileBuffer, sizeof(sNandFileBuffer));
        if (version == monado::save::SAVE_VERSION_V1) {
            monado::save::deserializeSaveImageV1BE(sNandFileBuffer, sizeof(sNandFileBuffer),
                                                   *static_cast<CfNandSaveImageV1*>(request.mPayload));
        } else {
            monado::save::deserializeSaveImageBE(sNandFileBuffer, sizeof(sNandFileBuffer),
                                                 *static_cast<CfNandSaveImage*>(request.mPayload));
        }
        break;
    }
    case NAND_REQ_READ_SLOT:
        monado::save::deserializeSaveBlockBE(sNandFileBuffer, sizeof(sNandFileBuffer),
                                             *static_cast<CfNandSaveBlock*>(request.mPayload));
        if (static_cast<CfNandSaveBlock*>(request.mPayload)->version == monado::save::SAVE_VERSION_V1) {
            NandUpgradeSlotV1(*static_cast<CfNandSaveBlock*>(request.mPayload));
        }
        break;
    case NAND_REQ_READ_MAGIC:
        // The payload only has room for the beginning, and only the magic is looked at.
        std::memcpy(request.mPayload, sNandFileBuffer, NAND_MAGIC_READ_SIZE);
        static_cast<CfNandSaveBlock*>(request.mPayload)->magic = monado::save::loadBE<u32>(sNandFileBuffer);
        break;
    default:
        break;
    }
}

// What belongs to the image that waits for applyPendingImage. None: the save has nothing but the image.
static std::unique_ptr<monado::save::SaveExtras> sPendingExtras;

static bool NandIsLoad(u32 type) { return type == NAND_REQ_LOAD || type == NAND_REQ_LOAD_OR_STOP; }
static bool NandIsSave(u32 type) { return type == NAND_REQ_SAVE || type == NAND_REQ_SAVE_5 || type == NAND_REQ_SAVE_38; }
static bool NandReadsSlot(u32 type) {
    return NandIsLoad(type) || type == NAND_REQ_CHECK_SLOT || type == NAND_REQ_READ_SLOT || type == NAND_REQ_READ_MAGIC;
}

// Not on the stack: with the loadouts it is large, and the stack is small on Windows and in other threads.
static std::unique_ptr<monado::save::SaveExtras> NandCollectExtras() {
    auto extras = std::make_unique<monado::save::SaveExtras>();
    extras->transmog = monado::transmog::getActiveState();
    extras->hasTransmog = monado::transmog::hasAnyActiveOverride(extras->transmog);
    extras->unlockedEquip = monado::transmog::getUnlockedEquipRows();
    extras->unlockedWeapons = monado::transmog::getUnlockedWeaponRows();
    monado::loadouts::copyActiveState(extras->loadouts);
    extras->hasLoadouts = monado::loadouts::hasAnyLoadout(extras->loadouts);
    extras->expertMode = cf::expert_mode::getState();
    extras->cameraLock = cf::camera_lock::getState();
    monado::gambits::copyActiveState(extras->gambits);
    extras->bestiary = cf::bestiary::getState();
    return extras;
}

// The profile's mode decides which format is read and written. False if the file that was read has the other format, is
// of a newer version or damaged. The file of an Enhanced profile leaves that of the console in sNandFileBuffer.
static bool NandOpenFile(const CfNandEvent& request) {
    using namespace monado::save::enhanced;
    if (!NandReadsSlot(request.mType)) {
        return true;
    }
    if (NandIsLoad(request.mType)) {
        sPendingExtras.reset();
    }
    Status status = Status::OtherFormat;
    if (monado::profiles::isEnhanced()) {
        auto extras = NandIsLoad(request.mType) ? std::make_unique<monado::save::SaveExtras>() : nullptr;
        status = decode(sNandEnhancedBuffer, sizeof(sNandEnhancedBuffer), sNandFileBuffer, extras.get());
        if (status == Status::Ok && extras != nullptr) { // reading a list leaves those of a load alone
            sPendingExtras = std::move(extras);
        }
    } else if (!isEnhancedFile(sNandFileBuffer, sizeof(sNandFileBuffer))) {
        return true;
    }
    if (status != Status::Ok) {
        OSReport("NAND: slot %d %s\n", request.mSubtype,
                 status == Status::Newer    ? "is from a newer version of the game"
                 : status == Status::Broken ? "is damaged"
                                            : "belongs to a profile of the other mode");
    }
    return status == Status::Ok;
}

static bool NandKeepsDamagedSlots() { return monado::profiles::isEnhanced(); }

// The file for a request that writes a slot. False if there is none.
static bool NandEncodeFile(const CfNandEvent& request, const CfNandSaveImage* image, const void*& file, u32& size) {
    if (image == nullptr) {
        return false;
    }
    file = NandEncodeImage(image, sNandFileBuffer);
    size = NAND_SAVE_FILE_SIZE;
    if (const auto profile = monado::profiles::getCurrent(); profile && profile->mode == monado::profiles::Mode::Enhanced) {
        const auto extras = NandIsSave(request.mType) ? NandCollectExtras() : std::make_unique<monado::save::SaveExtras>();
        sNandEnhancedFile = monado::save::enhanced::encode(sNandFileBuffer, *extras, profile->id);
        file = sNandEnhancedFile.data();
        size = static_cast<u32>(sNandEnhancedFile.size());
    }
    return size != 0;
}

#endif

// The order of the initializations is that of the members.
cf::CfNandManager::CfNandManager(CScn* scene)
    : CTTask<cf::CfNandManager>(), IWorkEvent(), IScnRender(),
      mImageBuf(nullptr) {

    mCheckResult = 0;
    mUsedSlotCount = 0;
    field_186 = 0;
    mMoveHook = nullptr;
    gpCfNandManager = this;
    gCfNandFileEventPending = 0;
    gNandInWater = false;
    gCfNandCaptureState = NAND_CAPTURE_IDLE;
    gNandIsApplying = 0;
    gpCfNandCaptureBuf = nullptr;
    gpCfNandCaptureScreen = nullptr;
    gNandSlotsFound = 0;
    mMoveHook = &CfNandManager::runQueue;
    gCfNandRestoredEventFlag = 0;
    clearPending();
}

// Unregisters the render callback, frees the capture buffer and clears the manager's global state.
cf::CfNandManager::~CfNandManager() {
    ::CScn* scn = CfRes::getScene();
    if (scn != nullptr) {
        scn->removeRenderCB(gpCfNandManager);
    }
    if (gpCfNandCaptureBuf != nullptr) {
        mtl::MemManager::deallocate(gpCfNandCaptureBuf);
        gpCfNandCaptureBuf = nullptr;
    }
    gpCfNandManager = nullptr;
    gCfNandFileEventPending = 0;
    gNandInWater = false;
    gCfNandCaptureState = NAND_CAPTURE_IDLE;
    gNandIsApplying = 0;
    gCfNandRestoredEventFlag = 0;
}

void cf::CfNandManager::Init() {
    nand.reset();
}

void cf::CfNandManager::Term() {
    if (mImageBuf != nullptr) {
        operator delete(mImageBuf);
        mImageBuf = nullptr;
    }
    gpCfNandManager = nullptr;
}

void cf::CfNandManager::Move() {
    if ((gmPauseFlags & PAUSE_FLAG_EXITING) != 0) return;
    nand.update();
    if (mMoveHook != nullptr) (this->*mMoveHook)();
}

// Where the party stood when the game was saved.
CfNandPartySnapshot* getNandPartySnapshot() {
    return &gCfNandPartySnapshot;
}

// Whether an access to the memory is running.
bool cf::CfNandManager::isQueueBusy() {
    bool busy = false;
    if (nand.mHead != nand.mTail || gCfNandFileEventPending != 0) {
        busy = true;
    }
    return busy;
}

bool cf::CfNandManager::isAtRest() {
    return gpCfNandManager != nullptr && !isQueueBusy() && gpCfNandManager->mEventQueue.empty() && gpCfNandManager->mPending.mType == 0;
}

// A place without a member gets the last position of the leader.
u16 CfNandPartySnapshot::copyParty() {
    mPartyGauge = 0;
    if (cf::CBattleManager::getInstance() != nullptr) {
        mPartyGauge = cf::CBattleManager::getInstance()->mPartyGauge.gaugeValue;
    }
    CfNandPartyEntry* entry = mEntry;
    for (int i = 0; i < 3; i++) {
        cf::CfObjectMove* player = cf::CfGameManager::getPlayer(i);
        if (player != nullptr) {
            ml::CVec3* pos = player->getPosVector();
            entry->mPos = *pos;
            entry->mAngle = player->getRotYDeg();
        } else {
            entry->mPos = gmLeaderPos;
            entry->mAngle = gmLeaderYaw;
        }
        entry++;
    }
    return OSCalcCRC16((const u8*)this, 0x34);
}

static inline f32 min(const f32& a, const f32& b) { return a <= b ? a : b; }

// Of the fourteen characters only the parts are kept that can not be worked out again.
u16 CfNandWorkBuf::pack() {
    cf::CtrlObjectParamWork* live = cf::CtrlObjectParamWork::getInstance();
    std::memcpy(this->head, live, sizeof(this->head));

    cf::CfObjectMove* player = cf::CfGameManager::getPlayer(0);
    bool hasModel = player != nullptr && player->mTarget[0] != nullptr;
    u8 inWater;
    if (hasModel) {
        inWater = player->mTarget[0]->mMoveFlags.test(cf::CActParamAnimGame::MOVE_IN_WATER);
    } else {
        inWater = 0;
    }

    for (u32 i = 0; i < 14; i++) {
        cf::CtrlObjectParamEntry* src = &live->entries[i];
        CfNandWorkEntry* out = &entry[i];
        cf::CActorStats* params = src->mParam.getCurrentStats();

        const CfNandEntryHead* head = reinterpret_cast<const CfNandEntryHead*>(src);
        out->head.mCharaId = head->mCharaId;
        out->head.mItemIds = head->mItemIds;
        out->head.mItemRows = head->mItemRows;
        out->head.items = head->items;
        out->head.stats = head->stats;
        out->head.arts = head->arts;
        out->battleParams = src->mParam.mTableStats;
        // The live values, capped by the saved maxima.
        out->battleParams.hp = min(params->hp, out->battleParams.maxHp);
        out->battleParams.tp = min(params->tp, out->battleParams.maxTp);
        out->battleParams.field_08 = min(params->field_08, out->battleParams.field_14);

        CTensionGauge tension;
        u32 usedExp = src->mParam.mUsedExp;
        u32 exp = src->mParam.mExp;
        u32 ap = src->mParam.mAp;
        tension = src->mParam.mTension;
        out->mUsedExp = usedExp;
        out->mExp = exp;
        out->mAp = ap;
        out->mTension = tension;
        out->mInWater = inWater;
        std::memset(out->tail, 0, sizeof(out->tail));
        out->kizuna.pack(&src->mSkillTable);
    }

    // The queued awards go into the tail of entry 0, at an even address.
    u8* awards = entry[0].tail;
    if (((uintptr_t)awards & 1) != 0) awards = entry[0].tail + 1;
    cf::CfGameManager::copyAwardQueue((u16*)awards);
    return OSCalcCRC16((const u8*)this, sizeof(CfNandWorkBuf));
}

// Size of the thumbnail (RGB565).
static inline u32 NandTexSize(int w, int h) {
    return GXGetTexBufferSize(w, h, GX_TF_RGB565, GX_FALSE, GX_FALSE);
}

// Makes the texture of the thumbnail: a header, then the texels at the next multiple of 32. The picture is black with
// `isBlank`, or when nothing was captured.
void NandMakeThumbnailTex(CfNandTexBlock* block, bool isBlank) {
    u32 size = NandTexSize(164, 116);
    block->tag = 0x20AF30;
    block->numDescriptors = 1;
    block->descriptorOffset = 0xC;
    block->headerOffset = (u32)((u8*)&block->sub - (u8*)block);
    block->clutOffset = 0;
    CfNandTexSub* sub = &block->sub;
    u32 payloadOffset = (u8*)(sub + 1) - (u8*)block;
    sub->width = 0xA4;
    sub->height = 0x74;
    sub->format = 4;
    if ((payloadOffset & 0x1F) != 0) {
        payloadOffset = payloadOffset + 0x20 - (payloadOffset & 0x1F);
    }
    sub->offset = payloadOffset;
    u8* payload = (u8*)block + payloadOffset;
    sub->wrapS = 0;
    sub->wrapT = 0;
    sub->minFilter = 1;
    sub->magFilter = 1;
    sub->LODBias = 0.0f;
    for (u16 i = 0; i < ARRAY_SIZE(sub->lodBytes); i++) {
        sub->lodBytes[i] = 0;
    }
    if (isBlank || gpCfNandCaptureBuf == nullptr) {
        std::memset(payload, 0, size);
    } else {
        std::memcpy(payload, gpCfNandCaptureBuf, size);
    }
#ifndef __MWERKS__
    monado::save::encodeThumbnailHeader(*block);
#endif
    DCStoreRangeNoSync(payload, size);
}

// Name of a slot's file; slot 0 is the banner. Dead-stripped from retail, only inlined: its two strings still stand in
// front of CfNandSaveImage::build's "name".
void NandMakeFileName(ml::FixStr<32>& name, u8 slot) {
    if (slot != 0) {
        name.format("%s%02d", sNandSaveFileStem, slot);
    } else {
        name = "banner.bin";
    }
}

// Fills in what the list of the slots shows; returns the CRC. A save made during an event has a black thumbnail.
u16 CfNandSaveImage::build(CfNandSaveBuf* buf, bool isEventSave) {
    std::memset(buf, 0, sizeof(CfNandSaveBuf));
    OSCalendarTime time;
    buf->mScenarioCounter = (s16)cf::CfGameManager::getStoryProgress();
    OSTicksToCalendarTime(OSGetTime(), &time);
    buf->mYear = time.year;
    buf->mMonth = time.month + 1;
    buf->mDayOfMonth = time.mday;
    buf->mSecond = time.sec;
    buf->mMinute = time.min;
    buf->mHour = time.hour;
    buf->mGameClear = (u8)getGameFlag(FLAG_GAME_CLEAR);
    buf->field10 = 0;
    u32 timer = getPlayTime();
    buf->mPlayHours = timer >> 12;
    buf->mPlayMinutes = (timer >> 6) & 0x3F;
    const cf::CtrlObjectParamWork* work = (const cf::CtrlObjectParamWork*)this->work.head;
    buf->mMapId = work->mMap.mId.mMapId;
    buf->mAreaId = work->mMap.mId.mAreaId;
    const cf::CtrlObjectParamPartyIds& ids = work->party.ids;
    int id = 0;
    int count = ARRAY_SIZE(ids.all);
    while (count--) {
        buf->mParty.all[id] = ids.all[id];
        id++;
    }
    cf::CtrlObjectParamEntry* charEntry = cf::CtrlObjectParamWork::getCharEntry((u16)buf->mParty.battle[0]);
    buf->mLevel = (u16)charEntry->getTableLevel();
    buf->mIsEventSave = isEventSave;
    const char* name = getBdatStringColumnValue(::cf::CfBdat::spBtlPcListFileData, "name", buf->mParty.battle[0]).str;
    std::memcpy(buf->mName, name, 0x20);
    NandMakeThumbnailTex(&buf->tex, isEventSave);
    return OSCalcCRC16((const u8*)buf, sizeof(CfNandSaveBuf));
}

// Fill one region's tag block: four-character tag, the fixed 0x10 block size,
// region length (tag block plus the padded data, up to the next tag) and the
// data CRC.
static inline void NandSetTag(void* dst, u32 tag, u32 dataSize, u16 crc) {
    CfNandSaveTagBlock* block = (CfNandSaveTagBlock*)dst;
    block->tag = tag;
    block->headerSize = sizeof(CfNandSaveTagBlock);
    block->length = block->headerSize + dataSize;
    block->crc = crc;
}

// name-guess: copy the shared flag buffer into its region; returns the CRC like CfNandWorkBuf::pack.
static inline u16 NandPackFlags(u8* dst) {
    u32 length = getGameFlagDataSize();
    memcpy(dst, getGameFlagData(), length);
    return OSCalcCRC16(dst, length);
}

// name-guess: the weather region, likewise.
static inline u16 NandPackWeather(CfNandSaveImage* image) {
    cf::CfNandWeatherBlock* dst = &image->wthrBlock;
    saveWeather(dst);
    dst->landmarkId = getGameFlag(FLAG_LAST_LANDMARK);
    if (dst->landmarkId == 0) {
        dst->landmarkId = cf::CfGameManager::getLastLandmarkId();
    }
    return OSCalcCRC16((const u8*)&image->wthrBlock, sizeof(cf::CfNandWeatherBlock));
}

// Makes the save image of the running game. Returns 0 when there is no buffer.
int NandImageMake(CfNandSaveImage* image, bool isEventSave) {
    if (image == nullptr) {
        return 0;
    }
    image->magic = 'USRD';
    image->headerSize = 0x10;
    image->totalSize = sizeof(CfNandSaveImage);
    image->version = 0x70002;
    u32 crc = NandPackFlags(image->flagData);
    NandSetTag(&image->flagTag, 'FLAG', 0x1220, crc);

    crc = image->work.pack();
    NandSetTag(&image->gameTag, 'GAME', 0x6C40, crc);

    CfNandProgressArea* progress = &image->progress;
    progress->playTime = getPlayTime();
    progress->playClock = gCfTPlayClock;
    progress->calendarDay = gCfTCalendarDay;
    progress->calendarYear = gCfTCalendarYear;
    crc = OSCalcCRC16((const u8*)&image->progress, sizeof(CfNandProgressArea));
    NandSetTag(&image->timeTag, 'TIME', 0x20, crc);

    crc = image->snapshot.copyParty();
    NandSetTag(&image->partyTag, 'PCPM', 0x40, crc);

    CfNandCamBlock* cam = &image->camBlock;
    cf::CfCam::getFollowDistance(&cam->mRelativePos, &cam->followDistance);
    crc = OSCalcCRC16((const u8*)&image->camBlock, sizeof(CfNandCamBlock));
    NandSetTag(&image->camTag, 'CAMD', 0x20, crc);

    memcpy(image->itemBlob, spItemBlock, sizeof(image->itemBlob));
    NandSetTag(&image->itemTag, 'ITEM', 0x12120, OSCalcCRC16(image->itemBlob, sizeof(image->itemBlob)));

    crc = NandPackWeather(image);
    NandSetTag(&image->wthrTag, 'WTHR', 0x20, crc);

    CfNandSndArea* snd = &image->sndArea;
    snd->masterVolume = cf::CfSoundMan::getMasterVolume();
    snd->seVolume = MenuSndManager::getSeOptionVolume();
    snd->bgmVolume = MenuSndManager::getBgmOptionVolume();
    snd->unused = 0;
    crc = OSCalcCRC16((const u8*)&image->sndArea, sizeof(CfNandSndArea));
    NandSetTag(&image->sndTag, 'SNDS', 0x20, crc);

    cf::CfMapMineManager::saveToRecords(image->mineRegion);
    crc = OSCalcCRC16((const u8*)image->mineRegion, sizeof(image->mineRegion));
    NandSetTag(&image->mineTag, 'MINE', 0x3A0, crc);

    crc = image->build(&image->slot, isEventSave);
    NandSetTag(&image->slotTag, 'THUM', 0xA000, crc);

    // The treasure boxes that lie on the maps.
    CfNandSaveNameTable* names = &image->names;
    reslist<cf::TboxInfo>* list = getTboxInfoList();
    memset(names, 0, sizeof(CfNandSaveNameTable));
    names->count = 0;
    for (reslist<cf::TboxInfo>::iterator it = list->begin(); it != list->end(); it++) {
        names->entries[names->count] = *it;
        names->entries[names->count].mObjectId = 0;
        names->count++;
    }
    crc = OSCalcCRC16((const u8*)&image->names, sizeof(CfNandSaveNameTable));
    NandSetTag(&image->tboxTag, 'TBOX', 0x400, crc);

    memcpy(image->optdBlob, CGameOption::getInstance(), sizeof(image->optdBlob));
    NandSetTag(&image->optdTag, 'OPTD', 0x40, OSCalcCRC16(image->optdBlob, sizeof(image->optdBlob)));
#ifndef __MWERKS__
    // The CRCs above are those of the host's bytes; the file needs those of its own.
    monado::save::updateSaveChecksums(*image, sNandCrcBuffer, sizeof(sNandCrcBuffer));
#endif
    return 1;
}

// Whether a save image is one of ours and all its CRCs are right.
int NandCheckSave(CfNandSaveImage* image) {
    if (image == nullptr) {
        return 0;
    }
    int result = 1;
    u32 version = image->version;
    if (!(version == 0x70002 || version == 0x70001 || version == 0x60002)) {
        return 0;
    }
    u32 magic = image->magic;
    if (magic != 'DMMY' && magic != 'USRD') {
        return 0;
    }
#ifndef __MWERKS__
    const u8* file = NandEncodeImage(image, sNandCrcBuffer);
    result = NandHasAllBlocks(file) && monado::save::verifySaveChecksumsBE(file, sizeof(sNandCrcBuffer));
#else
    u16 crc;
    if (version == 0x70002) {
        crc = OSCalcCRC16((const u8*)&image->slot, sizeof(CfNandSaveBuf));
        if (crc != image->slotTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16(image->flagData, getGameFlagDataSize());
        if (crc != image->flagTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16(image->work.head, 0x6C28);
        if (crc != image->gameTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->progress, 0xC);
        if (crc != image->timeTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->snapshot, 0x34);
        if (crc != image->partyTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->camBlock, 0x10);
        if (crc != image->camTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16(image->itemBlob, 0x12120);
        if (crc != image->itemTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->wthrBlock, 0x10);
        if (crc != image->wthrTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->sndArea, 0x10);
        if (crc != image->sndTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)image->mineRegion, sizeof(image->mineRegion));
        if (crc != image->mineTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16((const u8*)&image->names, 0x234);
        if (crc != image->tboxTag.crc) {
            result = 0;
        }
        crc = OSCalcCRC16(image->optdBlob, 0x40);
        if (crc != image->optdTag.crc) {
            result = 0;
        }
    } else if (version == 0x70001) {
        crc = mtl::MemManager::calculateCrc(&image->slot, sizeof(CfNandSaveBuf));
        if (crc != image->slotTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(image->flagData, getGameFlagDataSize());
        if (crc != image->flagTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(image->work.head, 0x6C28);
        if (crc != image->gameTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->progress, 0xC);
        if (crc != image->timeTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->snapshot, 0x34);
        if (crc != image->partyTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->camBlock, 0x10);
        if (crc != image->camTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(image->itemBlob, 0x12120);
        if (crc != image->itemTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->wthrBlock, 0x10);
        if (crc != image->wthrTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->sndArea, 0x10);
        if (crc != image->sndTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(image->mineRegion, sizeof(image->mineRegion));
        if (crc != image->mineTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&image->names, 0x234);
        if (crc != image->tboxTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(image->optdBlob, 0x40);
        if (crc != image->optdTag.crc) {
            result = 0;
        }
    } else {
        CfNandSaveImageV1* oldImage = (CfNandSaveImageV1*)image;
        crc = mtl::MemManager::calculateCrc(oldImage->flagData, getGameFlagDataSize());
        if (crc != oldImage->flagTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(oldImage->work.head, 0x6C28);
        if (crc != oldImage->gameTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->progress, 0xC);
        if (crc != oldImage->timeTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->snapshot, 0x34);
        if (crc != oldImage->partyTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->camBlock, 0x10);
        if (crc != oldImage->camTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->itemBlob, 0x157D0);
        if (crc != oldImage->itemTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->wthrBlock, 0x10);
        if (crc != oldImage->wthrTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->sndArea, 0x10);
        if (crc != oldImage->sndTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(oldImage->mineRegion, sizeof(oldImage->mineRegion));
        if (crc != oldImage->mineTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(&oldImage->names, 0x234);
        if (crc != oldImage->tboxTag.crc) {
            result = 0;
        }
        crc = mtl::MemManager::calculateCrc(oldImage->optdBlob, 0x40);
        if (crc != oldImage->optdTag.crc) {
            result = 0;
        }
    }
#endif
    return result;
}

// Puts the saved state into the game. Returns 0 when the image is broken; one of version 0x60002 is used all the same.
int CfNandSaveImage::apply() {
    int ok = 1;
    cf::CtrlObjectParamWork* live;
    if (version == 0x70001 || version == 0x70002) {
        int valid = NandCheckSave(this);
        if (valid == 0) {
            return 0;
        }
        u32 flagLen = getGameFlagDataSize();
        memcpy(getGameFlagData(), flagData, flagLen);
        gCfNandRestoredEventFlag = slot.mIsEventSave;
        live = cf::CtrlObjectParamWork::getInstance();
        CfNandWorkBuf* work = &this->work;
        memcpy(live, work->head, sizeof(work->head));
        for (u32 i = 1; i < 14; i++) {
            cf::CtrlObjectParamEntry* entry = &live->entries[i];
            CfNandWorkEntry* saved = &work->entry[i];
            CfNandEntryHead* dst = reinterpret_cast<CfNandEntryHead*>(entry);
            dst->mCharaId = saved->head.mCharaId;
            dst->mItemIds = saved->head.mItemIds;
            dst->mItemRows = saved->head.mItemRows;
            dst->items = saved->head.items;
            dst->stats = saved->head.stats;
            dst->arts = saved->head.arts;
            entry->mParam.mTableStats = saved->battleParams;
            *entry->mParam.getCurrentStats() = entry->mParam.mTableStats;
            entry->mParam.setExpAndAp(saved->mUsedExp, saved->mExp, saved->mAp);
            entry->mParam.mTension = saved->mTension;
            gNandInWater = gmSavedInWater = saved->mInWater != 0;
            saved->kizuna.unpack(&entry->mSkillTable);
            entry->refreshCharEntry(0);
        }
        CfNandWorkEntry* first = &work->entry[0];
        const u16* awards = (const u16*)(((uintptr_t)first->tail & 1) != 0 ? first->tail + 1 : first->tail);
        int n = 0;
        while (n < *awards && n < 16) {
            cf::CfGameManager::queueAward(*awards);
            awards++;
            n++;
        }
        CfNandProgressArea* progress = &this->progress;
        setPlayTime(&progress->playTime);
        resetPlayClock(progress->playClock);
        gCfTCalendarDay = progress->calendarDay;
        gCfTCalendarYear = progress->calendarYear;
        gCfNandPartySnapshot = snapshot;
        memcpy(spItemBlock, itemBlob, 0x12120);
        cf::CfCam::storeFollowDistance(&camBlock.mRelativePos, camBlock.followDistance);
        cf::CfNandWeatherBlock* wthr = &wthrBlock;
        loadWeather(wthr);
        cf::CfGameManager::resetSoundVolumes();
        cf::CfMapMineManager::loadFromSave(mineRegion);
        CfNandSaveNameTable* names = &this->names;
        clearTboxInfoList();
        reslist<cf::TboxInfo>* list = getTboxInfoList();
        for (u32 i = 0; i < names->count; i++) {
            list->push_back(names->entries[i]);
        }
        if (valid != 0) {
            updateConfig(optdBlob, true);
        }
        u16 landmarkId = getGameFlag(FLAG_LAST_LANDMARK);
        if (landmarkId == 0) {
            landmarkId = wthr->landmarkId;
        }
        if (landmarkId != 0) {
            cf::CfGameManager::setLastLandmarkId(landmarkId);
        }
    } else {
        CfNandSaveImageV1* oldImage = (CfNandSaveImageV1*)this;
        const CfNandSaveImageV1* file = NandGetFileView(oldImage);
        u16 crc = mtl::MemManager::calculateCrc(file->flagData, getGameFlagDataSize());
        if (crc != oldImage->flagTag.crc) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(file->work.head, 0x6C28);
        if (crc != oldImage->gameTag.crc) {
            ok = 0;
        } else if (oldImage->gameTag.length != 0x6C50) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->progress, 0xC);
        if (crc != oldImage->timeTag.crc) {
            ok = 0;
        } else if (oldImage->timeTag.length != 0x30) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->snapshot, 0x34);
        if (crc != oldImage->partyTag.crc) {
            ok = 0;
        } else if (oldImage->partyTag.length != 0x50) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->camBlock, 0x10);
        if (crc != oldImage->camTag.crc) {
            ok = 0;
        } else if (oldImage->camTag.length != 0x30) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->itemBlob, 0x157D0);
        if (crc != oldImage->itemTag.crc) {
            ok = 0;
        } else if (oldImage->itemTag.length != 0x157F0) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->wthrBlock, 0x10);
        if (crc != oldImage->wthrTag.crc) {
            ok = 0;
        } else if (oldImage->wthrTag.length != 0x30) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->sndArea, 0x10);
        if (crc != oldImage->sndTag.crc) {
            ok = 0;
        } else if (oldImage->sndTag.length != 0x30) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(file->mineRegion, sizeof(file->mineRegion));
        if (crc != oldImage->mineTag.crc) {
            ok = 0;
        } else if (oldImage->mineTag.length != 0x3B0) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(&file->names, 0x234);
        if (crc != oldImage->tboxTag.crc) {
            ok = 0;
        } else if (oldImage->tboxTag.length != 0x410) {
            ok = 0;
        }
        crc = mtl::MemManager::calculateCrc(file->optdBlob, 0x40);
        if (crc != oldImage->optdTag.crc) {
            ok = 0;
        } else if (oldImage->optdTag.length != 0x50) {
            ok = 0;
        }

        u32 flagLen = getGameFlagDataSize();
        memcpy(getGameFlagData(), oldImage->flagData, flagLen);
        live = cf::CtrlObjectParamWork::getInstance();
        CfNandWorkBuf* work = &oldImage->work;
        memcpy(live, work->head, sizeof(work->head));
        for (u32 i = 1; i < 14; i++) {
            cf::CtrlObjectParamEntry* entry = &live->entries[i];
            CfNandWorkEntry* saved = &work->entry[i];
            CfNandEntryHead* dst = reinterpret_cast<CfNandEntryHead*>(entry);
            dst->mCharaId = saved->head.mCharaId;
            dst->mItemIds = saved->head.mItemIds;
            dst->mItemRows = saved->head.mItemRows;
            dst->items = saved->head.items;
            dst->stats = saved->head.stats;
            dst->arts = saved->head.arts;
            entry->mParam.mTableStats = saved->battleParams;
            *entry->mParam.getCurrentStats() = entry->mParam.mTableStats;
            entry->mParam.setExpAndAp(saved->mUsedExp, saved->mExp, saved->mAp);
            entry->mParam.mTension = saved->mTension;
            gNandInWater = gmSavedInWater = saved->mInWater != 0;
            saved->kizuna.unpack(&entry->mSkillTable);
        }
        CfNandProgressArea* progress = &oldImage->progress;
        setPlayTime(&progress->playTime);
        resetPlayClock(progress->playClock);
        gCfTCalendarDay = progress->calendarDay;
        gCfTCalendarYear = progress->calendarYear;
        gCfNandPartySnapshot = oldImage->snapshot;

        CItemBlock* item = spItemBlock;
        CItemBlockV1* blob = &oldImage->itemBlob;
        memset(item, 0, sizeof(CItemBlock));
        memcpy(item->mHeads, blob->mHeads, sizeof(item->mHeads));
        memcpy(item->mBodies, blob->mBodies, sizeof(item->mBodies));
        memcpy(item->mArms, blob->mArms, sizeof(item->mArms));
        memcpy(item->mWaists, blob->mWaists, sizeof(item->mWaists));
        memcpy(item->mLegs, blob->mLegs, sizeof(item->mLegs));
        memcpy(item->mWeapons, blob->mWeapons, sizeof(item->mWeapons));
        memcpy(item->mCrystals, blob->mCrystals, sizeof(item->mCrystals));
        memcpy(item->mGems, blob->mGems, sizeof(item->mGems));
        memcpy(item->mArts, blob->mArts, sizeof(item->mArts));
        memcpy(item->mCollects, blob->mCollects, sizeof(item->mCollects));
        memcpy(item->mMaterials, blob->mMaterials, sizeof(item->mMaterials));
        memcpy(item->mValuables, blob->mValuables, sizeof(item->mValuables));
        memcpy(item->mSortTypes, blob->mSortTypes, sizeof(item->mSortTypes));
        item->mMoney = blob->mMoney;
        item->mCharPlaceBits = blob->mCharPlaceBits;
        item->mHeldWeapons = blob->mHeldChars;
        item->mExtraPlaces = 0;
        item->mHeldHeads = blob->mHeldChars;
        item->mHeldBodies = blob->mHeldChars;
        item->mHeldArms = blob->mHeldChars;
        item->mHeldWaists = blob->mHeldChars;
        item->mHeldLegs = blob->mHeldChars;

        CfNandCamBlock* cam = &oldImage->camBlock;
        cf::CfCam::storeFollowDistance(&cam->mRelativePos, cam->followDistance);
        loadWeather(&oldImage->wthrBlock);
        CfNandSndArea* snd = &oldImage->sndArea;
        cf::CfSoundMan::setMasterVolume(snd->masterVolume, 0.0f);
        MenuSndManager::setSeOptionVolume(snd->seVolume);
        MenuSndManager::setBgmOptionVolume(snd->bgmVolume);
        cf::CfMapMineManager::loadFromSave(oldImage->mineRegion);
        CfNandSaveNameTable* names = &oldImage->names;
        clearTboxInfoList();
        reslist<cf::TboxInfo>* list = getTboxInfoList();
        for (u32 i = 0; i < names->count; i++) {
            list->push_back(names->entries[i]);
        }
        if (ok != 0) {
            updateConfig(oldImage->optdBlob, true);
        }
    }
    return ok;
}

// Applies the image that was loaded and frees it. gNandIsApplying is set meanwhile: no awards are given.
int cf::CfNandManager::applyPendingImage() {
    CfNandSaveImage* img = gpCfNandManager->mImageBuf ? gpCfNandManager->mImageBuf : nullptr;
    if (img == nullptr) {
        return 0;
    }
    gNandIsApplying = 1;
    int result = img->apply();
    gNandIsApplying = 0;
#ifndef __MWERKS__
    if (sPendingExtras == nullptr) {
        sPendingExtras = std::make_unique<monado::save::SaveExtras>();
    }
    monado::transmog::setActiveState(sPendingExtras->transmog);
    monado::transmog::setUnlocks(sPendingExtras->unlockedEquip, sPendingExtras->unlockedWeapons);
    CItemBlock::unlockAllOwnedTransmog();
    monado::loadouts::setActiveState(sPendingExtras->loadouts);
    cf::expert_mode::setState(sPendingExtras->expertMode);
    cf::camera_lock::setState(sPendingExtras->cameraLock);
    monado::gambits::setActiveState(sPendingExtras->gambits);
    cf::bestiary::setState(sPendingExtras->bestiary);
    sPendingExtras.reset();
#endif
    CfNandSaveImage* still = gpCfNandManager->mImageBuf;
    if (still != nullptr) {
        operator delete(still);
        gpCfNandManager->mImageBuf = nullptr;
    }
    return result;
}

struct cf::SavedGame {
    CfNandSaveImage image;
    std::unique_ptr<const monado::save::SaveExtras> extras;
};

std::shared_ptr<const cf::SavedGame> cf::CfNandManager::copyGame() {
    if (!isAtRest()) {
        return nullptr;
    }
    const auto copy = std::make_shared<SavedGame>();
    std::memset(static_cast<void*>(&copy->image), 0, sizeof(copy->image));
    NandImageMake(&copy->image, true); // without a picture
    copy->image.slot.mIsEventSave = 0;
    copy->extras = NandCollectExtras();
    return copy;
}

bool cf::CfNandManager::continueCopy(const SavedGame& copy) {
    if (!isAtRest()) {
        return false;
    }
    CfNandSaveImage* image = gpCfNandManager->allocImageBuf();
    if (image == nullptr) {
        return false;
    }
    std::memcpy(static_cast<void*>(image), &copy.image, sizeof(copy.image));
    image->progress.playTime = getPlayTime();
    std::memcpy(image->optdBlob, CGameOption::getInstance(), sizeof(image->optdBlob));
    monado::save::updateSaveChecksums(*image, sNandCrcBuffer, sizeof(sNandCrcBuffer));
    sPendingExtras = std::make_unique<monado::save::SaveExtras>(*copy.extras);
    cf::CfGameManager::continueSavedGame();
    return true;
}

bool cf::CfNandManager::OnFileEvent(CEventFile* event) {
    gCfNandFileEventPending = 0;
    if (event->mResult == CBM_DONE && event->mLength != 0) {
        cf::CfGameManager::continueSavedGame();
    } else if (event->mResult == 4) {
        if (gpCfNandManager->mImageBuf != nullptr) {
            operator delete(gpCfNandManager->mImageBuf);
            gpCfNandManager->mImageBuf = nullptr;
        }
    }
    return true;
}

// Checks the front part of a save file. *ok is 0 for an unused slot too, with NAND_RESULT_NONE.
void cf::CfNandManager::verifyBlock(u16 type, u8* ok, s32* result) {
    if (*ok != 0) {
        CfNandSaveBlock* block = static_cast<CfNandSaveBlock*>(mPending.mPayload);
        if (block->magic == 'DMMY') {
            *ok = 0;
            *result = NAND_RESULT_NONE;
        } else {
            u32 version = block->version;
#ifndef __MWERKS__
            // As it was read, see NandDecodeFile.
            const CfNandSaveBuf* slot = &reinterpret_cast<const CfNandSaveBlock*>(sNandFileBuffer)->slot;
#else
            const CfNandSaveBuf* slot = &block->slot;
#endif
            if (version == 0x70002) {
                u16 crc = OSCalcCRC16((const u8*)slot, sizeof(CfNandSaveBuf));
                if (crc != block->slotTag.crc) {
                    *ok = 0;
                    *result = NAND_RESULT_BROKEN;
                }
            } else if (version == 0x70001) {
                u16 crc = mtl::MemManager::calculateCrc(slot, sizeof(CfNandSaveBuf));
                if (crc != block->slotTag.crc) {
                    *ok = 0;
                    *result = NAND_RESULT_BROKEN;
                }
#ifndef __MWERKS__
            } else if (version == monado::save::SAVE_VERSION_V1) {
                // The console's game shows such a file as an unused slot, though it can load it.
                if (!NandIsSlotPlausibleV1(*block)) {
                    *ok = 0;
                    *result = NAND_RESULT_BROKEN;
                }
#endif
            } else {
                *ok = 0;
                *result = NAND_RESULT_NONE;
#ifndef __MWERKS__
                if (NandKeepsDamagedSlots()) {
                    *result = NAND_RESULT_BROKEN; // it is no unused slot
                }
#endif
            }
        }
    }
}

// Whether the last check found enough free space.
inline bool cf::CfNandManager::isCheckOk() {
    u32 result;
    if (gpCfNandManager != nullptr) {
        result = gpCfNandManager->mCheckResult;
    } else {
        result = 0;
    }
    return result == 0;
}

// Is the slot's file in the NAND directory list (names one after the other, each with
// its terminator)? Slot 0 is the banner.
static inline bool NandListHasFile(u8 slot, const char* list) {
    const char* entry = list;
    s32 count = gNandDirEntryCount;
    ml::FixStr<32> name;
    NandMakeFileName(name, slot);
    for (s32 i = 0; i < count; i++) {
        if (std::strcmp(name.c_str(), entry) == 0) {
            return true;
        }
        u32 len = std::strlen(entry) + 1;
        entry += len;
    }
    return false;
}

void cf::CfNandManager::finishRequest() {
    u32 type = mPending.mType;
    if (type != 0) {
        bool success = false;
        if (nand.mSuccess && cf::CfNandManager::isCheckOk()) {
            success = true;
        }
        bool isRefused = false; // PC version: by the reader of the profile
#ifndef __MWERKS__
        if (success) {
            isRefused = !NandOpenFile(mPending);
            if (!isRefused) {
                NandDecodeFile(mPending);
            } else if (NandIsLoad(type)) {
                success = false;
            }
        }
#endif
        u8 ok = success;
        s32 result = NAND_RESULT_NONE;
        if (mPending.mType == NAND_REQ_READ_SLOT && isRefused) {
            ok = 0;
            result = NAND_RESULT_BROKEN;
        } else if (mPending.mType == NAND_REQ_READ_SLOT) {
            verifyBlock(type, &ok, &result);
        } else if (mPending.mType == NAND_REQ_READ_MAGIC) {
            if (success) {
                if (isRefused || static_cast<CfNandSaveBlock*>(mPending.mPayload)->magic != 'DMMY') {
                    mUsedSlotCount++;
                }
            } else {
                result = NAND_RESULT_READ_FAILED;
            }
        } else if (type == NAND_REQ_LOAD_OR_STOP) {
            if (success) {
                mPending.mCb = nullptr;
            } else {
                mEventQueue.clear();
            }
        } else if (type == NAND_REQ_FIND_FILE) {
            gNandSlotsFound = 0;
            if (success) {
                ok = NandListHasFile(mPending.mSubtype, static_cast<const char*>(mPending.mPayload));
                if (ok) {
                    gNandSlotsFound |= (u16)(1 << mPending.mSubtype);
                } else {
                    result = NAND_RESULT_NONE;
                }
            } else {
                result = NAND_RESULT_READ_FAILED;
            }
        }

        if (type == NAND_REQ_CREATE_SLOT) {
            if (ok) {
                if (mPending.mSubtype != 3) {
                    mPending.mCb = nullptr;
                }
            } else {
                mEventQueue.clear();
            }
        } else if (type == NAND_REQ_FIND_FILE) {
            if (ok) {
                mEventQueue.pop_front();
                mCheckResult = 0;
            }
        } else if (type == NAND_REQ_READ_MAGIC) {
            if (mPending.mSubtype == 3) {
                ok = mUsedSlotCount != 0;
            } else {
                mPending.mCb = nullptr;
                mCheckResult = 0;
            }
        }
        if (type == NAND_REQ_FIND_BANNER && ok) {
            mEventQueue.pop_front();
            mEventQueue.pop_front();
            mEventQueue.pop_front();
        }

        if (mPending.mCb != nullptr) {
            if (ok) {
                if (type == NAND_REQ_LOAD || type == NAND_REQ_LOAD_OR_STOP) {
                    if (NandCheckSave(static_cast<CfNandSaveImage*>(mPending.mPayload)) == 0) {
                        ok = 0;
                        result = NAND_RESULT_BROKEN;
                    }
                } else if (type == NAND_REQ_CHECK_SLOT) {
                    // PC version: the console's game deletes a slot that fails here. One that this version only cannot
                    // read stays, and so do all of an Enhanced profile. The list of the slots shows it as damaged, and
                    // the player decides.
                    if (!isRefused && !NandKeepsDamagedSlots() && NandCheckSave(static_cast<CfNandSaveImage*>(mPending.mPayload)) == 0) {
                        result = NAND_RESULT_BROKEN;
                        ok = 0;
                        mEventQueue.clear();
                    } else {
                        gNandSlotsFound |= (u16)(1 << mPending.mSubtype);
                        if (mPending.mSubtype != 3) {
                            mPending.mCb = nullptr;
                        }
                    }
                }
            } else {
                getErrorResult(type, &ok, &result);
                if (type == NAND_REQ_CHECK_SLOT && mPending.mSubtype != 3) {
                    mPending.mCb = nullptr;
                }
            }
            if (mPending.mCb != nullptr) {
                mPending.mCb(
                    mPending.mType, mPending.mSubtype, ok, result, mPending.mPayload);
            }
        }

        if (type == NAND_REQ_CHECK_SLOT || type == NAND_REQ_LOAD_BANNER || type == NAND_REQ_SAVE ||
            type == NAND_REQ_SAVE_5 || type == NAND_REQ_CREATE_SLOT || type == NAND_REQ_CLEAR_SLOT ||
            type == NAND_REQ_SAVE_38) {
            if (gpCfNandManager->mImageBuf != nullptr) {
                if (gpCfNandManager->mImageBuf != nullptr) {
                    delete gpCfNandManager->mImageBuf;
                    gpCfNandManager->mImageBuf = nullptr;
                }
            }
        }
        clearPending();
    }
}

// Why a request of a type without a branch in finishRequest has failed. `ok` is not used.
void cf::CfNandManager::getErrorResult(u32 type, u8* ok, s32* result) {
    if (type == NAND_REQ_CHECK_ALL_SPACE || type == NAND_REQ_CHECK_SPACE) {
        if ((mCheckResult & 1) || (mCheckResult & 4)) {
            *result = NAND_RESULT_NO_BLOCKS;
        } else {
            *result = NAND_RESULT_NO_FILES;
        }
    } else if (type == NAND_REQ_LOAD || type == NAND_REQ_LOAD_OR_STOP) {
        *result = NAND_RESULT_BROKEN;
    } else {
        switch (type) {
        case NAND_REQ_SAVE:
        case NAND_REQ_SAVE_5:
        case NAND_REQ_CREATE_SLOT:
        case NAND_REQ_CLEAR_SLOT:
        case NAND_REQ_SAVE_BANNER:
        case NAND_REQ_SAVE_38:
            if ((mCheckResult & 1) || (mCheckResult & 4)) {
                *result = NAND_RESULT_NO_BLOCKS;
            } else {
                *result = NAND_RESULT_NO_FILES;
            }
            break;
        case NAND_REQ_READ_SLOT:
        case NAND_REQ_CHECK_SLOT:
        case NAND_REQ_LOAD_BANNER:
        case NAND_REQ_FIND_FILE:
        case NAND_REQ_READ_MAGIC:
            break;
        default:
            if (type == NAND_REQ_REMOVE || type == NAND_REQ_REMOVE_STALE) {
                *result = NAND_RESULT_REMOVE_FAILED;
            }
            break;
        }
    }
}

// The image of an unused slot ('DMMY'). Returns 0 when there is no buffer.
static inline int NandMakeDummyImage(CfNandSaveImage* image) {
    if (image == nullptr) {
        return 0;
    }
    memset(image, 0, 0x248F0);
    image->magic = 'DMMY';
    image->headerSize = 0x10;
    image->totalSize = sizeof(CfNandSaveImage);
    image->version = 0x70002;
    u32 crc = OSCalcCRC16((const u8*)&image->slot, sizeof(CfNandSaveBuf));
    NandSetTag(&image->slotTag, 'DMMY', 0xA000, crc);
    return 1;
}

// Build an image whose slot is a valid but blank ('USRD') one. Returns 0 when
// there is no buffer.
static inline int NandMakeEmptyImage(CfNandSaveImage* image) {
    if (image == nullptr) {
        return 0;
    }
    memset(image, 0, 0x248F0);
    image->magic = 'USRD';
    image->headerSize = 0x10;
    image->totalSize = sizeof(CfNandSaveImage);
    image->version = 0x70002;
    u32 crc = OSCalcCRC16((const u8*)&image->slot, sizeof(CfNandSaveBuf));
    for (int i = 0x83; i < 0x100; i++) {
        ((u8*)image)[i] = 0xFF;
    }
    NandSetTag(&image->slotTag, 'USRD', 0xA000, crc);
    return 1;
}

// name-guess: build the two images in the manager's own buffer.
inline int cf::CfNandManager::makeDummyImage() { return NandMakeDummyImage(allocImageBuf()); }
inline int cf::CfNandManager::makeEmptyImage() { return NandMakeEmptyImage(allocImageBuf()); }

// Takes requests out of the queue until one starts an access to the memory or has to be waited for.
void cf::CfNandManager::startNextRequest() {
    while (!mEventQueue.empty()) {
        CfNandEvent event = mEventQueue.pop_front();
        mPending = event;
        u32 type = event.mType;
        u8 isEventSave = event.mFlag;
        ml::FixStr<32> fileName;
        NandMakeFileName(fileName, event.mSubtype);
        if (type == NAND_REQ_LOAD || type == NAND_REQ_CHECK_SLOT || type == NAND_REQ_LOAD_OR_STOP) {
            mPending.mPayload = gpCfNandManager->allocImageBuf();
            nand.load(fileName.c_str(), NandGetReadBuffer(mPending.mPayload), NandGetReadSize(mPending.mTag));
            return;
        }
        if (type == NAND_REQ_LOAD_BANNER || type == NAND_REQ_FIND_BANNER) {
            mPending.mPayload = gpCfNandManager->allocImageBuf();
            nand.loadBanner(mPending.mPayload, mPending.mTag);
            return;
        }
        if (type == NAND_REQ_FIND_FILE) {
            gNandDirEntryCount = 0;
            mPending.mPayload = sNandDirEntryBuffer;
            nand.readdir(sNandDirEntryBuffer, 0x200, &gNandDirEntryCount);
            return;
        }
        if (type == NAND_REQ_READ_SLOT) {
            nand.load(fileName.c_str(), NandGetReadBuffer(mPending.mPayload), NandGetReadSize(mPending.mTag));
            return;
        }
        if (type == NAND_REQ_READ_MAGIC) {
            nand.load(fileName.c_str(), NandGetReadBuffer(mPending.mPayload), NandGetReadSize(mPending.mTag));
            return;
        }
        if (type == NAND_REQ_DELAY) {
            // Delay: put the request back until its count runs out.
            if (mPending.mTag > 0) {
                mPending.mTag--;
                gpCfNandManager->mEventQueue.push_front(mPending);
            }
            clearPending();
            return;
        }
        if (type == NAND_REQ_CHECK_SPACE) {
            mCheckResult = 0;
            // Size of the file in 16 KiB NAND blocks.
            u32 mask = 0x4000 - 1;
            u32 blocks = ((mPending.mTag + mask) & ~mask) / 0x4000;
            bool canCheck = true;
            if (canCheck) {
                nand.check(blocks, 1, &mCheckResult);
            }
        } else if (type == NAND_REQ_CHECK_ALL_SPACE) {
            u32 mask = 0x4000 - 1;
            u32 blocks = ((mPending.mTag + mask) & ~mask) / 0x4000;
            // Three save slots and the banner.
            blocks = blocks * 3;
            blocks += ((0xF0C8 + mask) & ~mask) / 0x4000;
            u32 files = 4;
            if (nand.mShare) {
                files = 5;
            }
            mCheckResult = 0;
            bool canCheck = true;
            if (canCheck) {
                nand.check(blocks, files, &mCheckResult);
            }
            return;
        } else if (type == NAND_REQ_MAKE_SAVE) {
            CfNandSaveImage* image = gpCfNandManager->allocImageBuf();
            if (gCfNandCaptureState == NAND_CAPTURE_COPIED) {
                makeThumbnail();
            }
            NandImageMake(image, isEventSave != 0);
            return;
        } else if (type == NAND_REQ_MAKE_UNUSED) {
            gpCfNandManager->makeDummyImage();
            return;
        } else if (type == NAND_REQ_MAKE_BLANK) {
            gpCfNandManager->makeEmptyImage();
            return;
        } else if (type == NAND_REQ_SAVE || type == NAND_REQ_SAVE_5 || type == NAND_REQ_CREATE_SLOT ||
                   type == NAND_REQ_CLEAR_SLOT || type == NAND_REQ_SAVE_38 || type == NAND_REQ_SAVE_BANNER) {
            const void* file = nullptr;
            u32 fileSize = mPending.mTag;
#ifndef __MWERKS__
            if (type != NAND_REQ_SAVE_BANNER && cf::CfNandManager::isCheckOk() &&
                !NandEncodeFile(mPending, gpCfNandManager->getImageBuf(), file, fileSize)) {
                mCheckResult = 2; // no bit for the space: the writing failed
            }
#endif
            if (cf::CfNandManager::isCheckOk()) {
                if (type == NAND_REQ_SAVE_BANNER) {
                    nand.saveBanner(&CNandData::instance().mNandBanner);
                    return;
                }
                CfNandSaveImage* image = gpCfNandManager->getImageBuf();
                mPending.mPayload = image;
#ifdef __MWERKS__
                file = NandGetWriteBuffer(image);
#endif
                if (type == NAND_REQ_CREATE_SLOT) {
                    nand.save(fileName.c_str(), file, fileSize, nullptr, 0x34);
                } else if (type == NAND_REQ_CLEAR_SLOT && gmIsPauseMode()) {
                    nand.save(fileName.c_str(), file, fileSize, nullptr, 0x34);
                } else {
                    nand.save(fileName.c_str(), file, fileSize,
                              &CNandData::instance().mNandBanner, 0x34);
                }
                return;
            }
            u8 ok = 0;
            s32 result = mCheckResult;
            getErrorResult(type, &ok, &result);
            if (mPending.mCb != nullptr) {
                mPending.mCb(
                    mPending.mType, mPending.mSubtype, ok, result, mPending.mPayload);
            }
            clearPending();
            mEventQueue.clear();
            mCheckResult = 0;
            return;
        } else if (type == NAND_REQ_REMOVE_STALE || type == NAND_REQ_REMOVE) {
            nand.remove(fileName.c_str());
            return;
        } else if (type == NAND_REQ_14) {
            // The type is compared and nothing follows. What was set here is a guess: the constant condition of
            // NAND_REQ_CHECK_SPACE leaves the same trace.
            bool canCheck = true;
            if (canCheck) {
            }
        }
    }
}

void cf::CfNandManager::runQueue() {
    s32 busy = 0;
    if (nand.mHead != nand.mTail || gCfNandFileEventPending != 0) {
        busy = 1;
    }
    if (busy == 0) {
        finishRequest();
        startNextRequest();
    }
}

// Delete the file of a save slot.
int cf::CfNandManager::queueSlotRemove(u32 slot, CfNandCallback cb) {
    gpCfNandManager->queueEvent(nullptr, 2, nullptr, NAND_REQ_DELAY, 0, 0);
    gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_REMOVE, (u8)slot, 0);
    return 1;
}

// Saves the game into a slot; `isEventSave`: during an event. Returns 0 when that is not possible now.
int cf::CfNandManager::queueSave(int slot, CfNandCallback cb, u8 isEventSave) {
    if ((gmGameFlags & GAME_MASK_BUSY) != 0) return 0;
    gpCfNandManager->queueEvent(nullptr, 2, nullptr, NAND_REQ_DELAY, 0, 0);
    gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_MAKE_SAVE, (u8)slot, isEventSave);
    gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_FIND_FILE, (u8)slot, 0);
    gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CHECK_SPACE, (u8)slot, 0);
    gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_SAVE, (u8)slot, 0);
    return 1;
}

// Write the banner file.
int cf::CfNandManager::queueBannerSave(CfNandCallback cb) {
    gpCfNandManager->queueEvent(cb, NAND_BANNER_FILE_SIZE, nullptr, NAND_REQ_CHECK_SPACE, 0, 0);
    gpCfNandManager->queueEvent(cb, 0, nullptr, NAND_REQ_SAVE_BANNER, 0, 0);
    return 1;
}

// Write an empty file for each of the three save slots.
int cf::CfNandManager::queueSlotsCreate(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    for (u8 slot = 1; slot <= 3; slot++) {
#ifndef __MWERKS__
        // PC version: only those that queueSlotsCheck has not found. It asks for this only if the last one is missing.
        if (slot != 3 && (gNandSlotsFound & (1 << slot)) != 0) {
            continue;
        }
#endif
        gpCfNandManager->queueEvent(nullptr, 2, nullptr, NAND_REQ_DELAY, 0, 0);
        gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_MAKE_UNUSED, slot, 0);
        gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CHECK_SPACE, slot, 0);
        gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CREATE_SLOT, slot, 0);
    }
    return 1;
}

// Write an empty file over a save slot.
int cf::CfNandManager::queueSlotClear(u32 slot, CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    gpCfNandManager->queueEvent(nullptr, 2, nullptr, NAND_REQ_DELAY, 0, 0);
    gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_MAKE_UNUSED, (u8)slot, 0);
    gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_FIND_FILE, (u8)slot, 0);
    gpCfNandManager->queueEvent(nullptr, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CHECK_SPACE, (u8)slot, 0);
    gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CLEAR_SLOT, (u8)slot, 0);
    return 1;
}

// Reads what the list of the slots shows of one of them.
int cf::CfNandManager::queueSlotRead(CfNandSaveBlock* buf, int slot, CfNandCallback cb) {
    memset(buf, 0, NAND_SLOT_READ_SIZE);
    return gpCfNandManager->queueEvent(cb, NAND_SLOT_READ_SIZE, buf, NAND_REQ_READ_SLOT, (u8)slot, 0);
}

// Reads a save; applyPendingImage puts it into the game.
int cf::CfNandManager::queueLoad(int slot, CfNandCallback cb) {
    return gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_LOAD, (u8)slot, 0);
}

// Check whether there is room for the three save files and the banner.
int cf::CfNandManager::queueSpaceCheck(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CHECK_ALL_SPACE, 0, 0);
    return 1;
}

// Load the files of the three save slots and check them.
int cf::CfNandManager::queueSlotsCheck(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    gNandSlotsFound = 0;
    int result = 0;
    for (u8 slot = 1; slot <= 3; slot++) {
        result = gpCfNandManager->queueEvent(cb, NAND_SAVE_FILE_SIZE, nullptr, NAND_REQ_CHECK_SLOT, slot, 0);
    }
    return result;
}

// Load the banner file.
int cf::CfNandManager::queueBannerLoad(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    return gpCfNandManager->queueEvent(cb, NAND_BANNER_FILE_SIZE, nullptr, NAND_REQ_LOAD_BANNER, 0, 0);
}

// Deletes the files of the three save slots when there is no banner that can be read.
int cf::CfNandManager::queueStaleRemove(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
#ifndef __MWERKS__
    return 1; // PC version: no reason to lose the saves, the banner is written again (CTaskGame::moveBannerSave)
#else
    gpCfNandManager->queueEvent(cb, NAND_BANNER_FILE_SIZE, nullptr, NAND_REQ_FIND_BANNER, 0, 0);
    for (int slot = 1; slot <= 3; slot++) {
        gpCfNandManager->queueEvent(nullptr, 0, nullptr, NAND_REQ_REMOVE_STALE, slot, 0);
    }
    return 1;
#endif
}

// Finds out whether one of the three slots is used: the callback is called for the last one, with `ok` for a yes.
int cf::CfNandManager::queueSlotHeaders(CfNandCallback cb) {
    if (gpCfNandManager == nullptr) return 0;
    int result = 0;
    gpCfNandManager->mUsedSlotCount = 0;
    gpCfNandManager->field_186 = 0;
    for (int slot = 1; slot <= 3; slot++) {
        result = gpCfNandManager->queueEvent(
            cb, NAND_MAGIC_READ_SIZE, sNandDirEntryBuffer + (slot - 1) * NAND_MAGIC_READ_SIZE, NAND_REQ_READ_MAGIC,
            slot, 0);
        if (result == 0) {
            break;
        }
    }
    return result;
}

cf::CfNandManager* cf::CfNandManager::create(CProcess* parent, CScn* scene) {
    if (gpCfNandManager != nullptr) {
        return nullptr;
    }
    cf::CfNandManager* mgr = new (CWorkThreadSystem::getWorkMem()) cf::CfNandManager(scene);
    mgr->Regist(parent, false);
    return mgr;
}

bool cf::CfNandManager::hasImage() {
    return gpCfNandManager != nullptr
               ? gpCfNandManager->mImageBuf != nullptr
               : false;
}

// Round to the nearest integer, half away from zero.
static inline int NandRound(f32 v) {
    return (int)(v + (v > 0.0f ? 0.5 : -0.5));
}

// Store an RGBA8 colour as RGB565 in the picture of the save (4x4 tiles, `w` pixels wide).
static inline void NandWriteRGB565(int x, int y, u32 w, u32 c) {
    int idx = (y % 4) * 4 + ((x % 4) + ((y / 4) * (w / 4) + x / 4) * 16);
    u16 texel = ((c >> 8) & 0xF800) | ((c >> 5) & 0x7E0) | ((c >> 3) & 0x1F);
#ifndef __MWERKS__
    // Texels are big-endian for the texture decoder and in the save.
    monado::save::storeBE(gpCfNandCaptureBuf + idx * sizeof(u16), texel);
#else
    ((u16*)gpCfNandCaptureBuf)[idx] = texel;
#endif
}

// The captured EFB pixel at x, y (RGBA8: a tile holds 32 bytes of AR and 32 of GB).
static inline u32 NandReadRGBA8(int x, int y) {
    int idx = (y % 4) * 4 + ((x % 4) + ((y / 4) * (CDeviceVI::getRenderModeObj()->fbWidth / 4) + x / 4) * 16);
    u8* px = gpCfNandCaptureScreen + (idx / 16) * 64 + (idx % 16) * 2;
    return (px[0] << 24) | (px[1] << 16) | (px[32] << 8) | px[33];
}

// Shrinks the captured screen to the thumbnail (164 x 116): the nearest pixel for each of its pixels.
void cf::CfNandManager::makeThumbnail() {
    int w = 164;
    int h = 116;
    u32 size = NandTexSize(w, h);
    f32 scaleX = (f32)CDeviceVI::getRenderModeObj()->fbWidth / (f32)w;
    f32 scaleY = (f32)CDeviceVI::getRenderModeObj()->efbHeight / (f32)h;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int srcX = NandRound(x * scaleX);
            int srcY = NandRound(y * scaleY);
            u32 c = NandReadRGBA8(srcX, srcY);
            NandWriteRGB565(x, y, w, c);
        }
    }
    gCfNandCaptureState = NAND_CAPTURE_READY;
    DCFlushRange(gpCfNandCaptureBuf, size);
}

// The screen of the next frame is kept for the thumbnail.
void cf::CfNandManager::startCapture() {
    if (gpCfNandCaptureBuf == nullptr) {
        u32 size1 = NandTexSize(164, 116);
        u16 height = CDeviceVI::getRenderModeObj()->efbHeight;
        u16 width = CDeviceVI::getRenderModeObj()->fbWidth;
        u32 size2 = GXGetTexBufferSize(width, height, GX_TF_RGBA8, GX_FALSE, 0);
        u32 handle = mtl::MemManager::getHandleMEM2();
        gpCfNandCaptureBuf = (u8*)mtl::MemManager::allocate_tail(handle, size1 + size2, 0x20);
        gpCfNandCaptureScreen = gpCfNandCaptureBuf + size1;
    }
    gCfNandCaptureState = NAND_CAPTURE_ARMED;
    ::CScn* scn = CfRes::getScene();
    scn->addRenderCB(gpCfNandManager, 4, 0);
}

void cf::CfNandManager::endCapture() {
    ::CScn* scn = CfRes::getScene();
    if (scn != nullptr) {
        scn->removeRenderCB(gpCfNandManager);
    }
    if (gpCfNandCaptureBuf != nullptr) {
        mtl::MemManager::deallocate(gpCfNandCaptureBuf);
        gpCfNandCaptureBuf = nullptr;
    }
    gCfNandCaptureState = NAND_CAPTURE_IDLE;
}

// Copies the screen for the thumbnail, once.
void cf::CfNandManager::cbRenderBefore(CScn*) {
    if (gCfNandCaptureState == NAND_CAPTURE_ARMED) {
        GXSetTexCopySrc(0, 0, CDeviceVI::getRenderModeObj()->fbWidth, (u16)CDeviceVI::getRenderModeObj()->efbHeight);
        GXSetTexCopyDst(CDeviceVI::getRenderModeObj()->fbWidth, (u16)CDeviceVI::getRenderModeObj()->efbHeight, GX_TF_RGBA8, GX_FALSE);
        GXCopyTex(gpCfNandCaptureScreen, GX_FALSE);
        GXPixModeSync();
        GXInvalidateTexAll();
        u32 size1 = NandTexSize(164, 116);
        u32 size2 = GXGetTexBufferSize(CDeviceVI::getRenderModeObj()->fbWidth, (u16)CDeviceVI::getRenderModeObj()->efbHeight, GX_TF_RGBA8, GX_FALSE, 0);
        DCFlushRange(gpCfNandCaptureBuf, size1 + size2);
        gCfNandCaptureState = NAND_CAPTURE_COPIED;
    }
}

