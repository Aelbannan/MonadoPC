// Unit tests for the Enhanced-mode custom auras/buffs foundation (CustomStatuses + CBattleState ceilings).

#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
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

u16 readBE16(const u8* p) {
    return static_cast<u16>((static_cast<u16>(p[0]) << 8) | p[1]);
}

u32 readBE32(const u8* p) {
    return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) |
           (static_cast<u32>(p[2]) << 8) | p[3];
}

// Builds a synthetic BTL_bufflist table matching the game's columns (name, elem, icon, help)
// with `rowCount` rows starting at row ID 1.
std::vector<u8> buildSyntheticBuffList(u16 rowCount) {
    std::vector<u8> buf(sizeof(BdatHeader), 0);
    auto appendBytes = [&](const void* data, size_t n) -> u16 {
        const u16 off = static_cast<u16>(buf.size());
        const auto* p = static_cast<const u8*>(data);
        buf.insert(buf.end(), p, p + n);
        return off;
    };

    const char tableName[] = "BTL_bufflist";
    const u16 nameOff = appendBytes(tableName, sizeof(tableName));

    auto addValHdr = [&](u8 elemType, u16 dataOff) -> u16 {
        BdatColHdrValue h{BDAT_COL_VALUE, elemType, dataOff};
        return appendBytes(&h, sizeof(h));
    };

    // Row layout (stride 12):
    //   +0x00: str "name" (u32 offset)
    //   +0x04: u8  "elem"
    //   +0x06: u16 "icon"
    //   +0x08: u16 "help"
    const u16 hName = addValHdr(BDAT_CELL_STRING, 0x00);
    const u16 hElem = addValHdr(BDAT_CELL_U8, 0x04);
    const u16 hIcon = addValHdr(BDAT_CELL_U16, 0x06);
    const u16 hHelp = addValHdr(BDAT_CELL_U16, 0x08);

    constexpr u16 kBuckets = 8;
    const u16 hashBaseOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + kBuckets * sizeof(u16), 0);

    auto addColEntry = [&](const char* colName, u16 colHdrRel) {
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

    addColEntry("name", hName);
    addColEntry("elem", hElem);
    addColEntry("icon", hIcon);
    addColEntry("help", hHelp);

    while ((buf.size() & 3u) != 0) buf.push_back(0);

    constexpr u16 kStride = 12;
    const u16 rowDataOff = static_cast<u16>(buf.size());
    buf.resize(buf.size() + static_cast<size_t>(rowCount) * kStride, 0);

    const u32 strPoolOff = static_cast<u32>(buf.size());
    const char baseName[] = "VanillaBuff";
    const u32 baseNameOff = static_cast<u32>(buf.size());
    buf.insert(buf.end(), reinterpret_cast<const u8*>(baseName),
               reinterpret_cast<const u8*>(baseName) + sizeof(baseName));

    for (u16 i = 0; i < rowCount; ++i) {
        u8* row = buf.data() + rowDataOff + static_cast<size_t>(i) * kStride;
        std::memcpy(row + 0x00, &baseNameOff, sizeof(u32));
        row[0x04] = static_cast<u8>(cf::ELEMENT_FIRE);
        const u16 icon = 0x100;
        const u16 help = 7;
        std::memcpy(row + 0x06, &icon, sizeof(u16));
        std::memcpy(row + 0x08, &help, sizeof(u16));
    }

    BdatHeader hdr{};
    std::memcpy(hdr.magic, "BDAT", 4);
    hdr.flags = 0x01 | BDAT_FLAG_NATIVE;
    hdr.nameOff = nameOff;
    hdr.stride = kStride;
    hdr.hashBaseOff = hashBaseOff;
    hdr.bucketCount = kBuckets;
    hdr.dataOff = rowDataOff;
    hdr.maxRow = rowCount;
    hdr.rowBase = 1;
    hdr.strOff = strPoolOff;
    hdr.strLen = static_cast<u32>(buf.size()) - strPoolOff;
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    return buf;
}

void testBattleStateCeilingsAndSentinels() {
    CHECK(cf::BATTLE_STATUS_VANILLA_COUNT == 0x12F);
    CHECK(cf::BATTLE_STATUS_COUNT >= 0x200);
    // mStatusBits must have at least BATTLE_STATUS_COUNT bits
    CHECK(sizeof(cf::CBattleState::mStatusBits) * 8 >= cf::BATTLE_STATUS_COUNT);

    // Sentinel query IDs must sit cleanly above BATTLE_STATUS_COUNT so extended BTL_bufflist rows never collide
    CHECK(cf::BATTLE_STATUS_ANY_BUFF >= cf::BATTLE_STATUS_COUNT);
    CHECK(cf::BATTLE_STATUS_ANY_DEBUFF == cf::BATTLE_STATUS_ANY_BUFF + 1);
    CHECK(cf::BATTLE_STATUS_ANY_BUFF_EARTH - cf::BATTLE_STATUS_ANY_BUFF_FIRE ==
          cf::ELEMENT_EARTH - cf::ELEMENT_FIRE);
    CHECK(cf::BATTLE_STATUS_ANY_DEBUFF_EARTH - cf::BATTLE_STATUS_ANY_DEBUFF_FIRE ==
          cf::ELEMENT_EARTH - cf::ELEMENT_FIRE);
}

void testSpecValidation() {
    namespace cs = cf::custom_statuses;
    cs::clearAllForTests();

    // Empty key rejected
    cs::Spec s;
    CHECK(!cs::validateSpec(s));
    CHECK(!cs::registerBuiltin(s));
    CHECK(!cs::registerRuntime(s));

    // Overlong name (> kMaxNameBytes) or helpText (> kMaxHelpTextBytes) rejected
    s.key = "valid";
    s.name.assign(cs::kMaxNameBytes + 1, 'a');
    CHECK(!cs::validateSpec(s));
    s.name = "Valid";
    s.helpText.assign(cs::kMaxHelpTextBytes + 1, 'b');
    CHECK(!cs::validateSpec(s));
    s.helpText = "Help";
    CHECK(cs::validateSpec(s));

    // Effect slot bounds (-1 or 0..kMaxEffectSlotCount-1)
    s.effectSlot = -2;
    CHECK(!cs::validateSpec(s));
    s.effectSlot = cs::kMaxEffectSlotCount;
    CHECK(!cs::validateSpec(s));
    s.effectSlot = cs::kMaxEffectSlotCount - 1;
    CHECK(cs::validateSpec(s));
    s.effectSlot = -1;

    // Held + isInstantEvent disallowed
    s.kind = cs::Kind::Held;
    s.isInstantEvent = true;
    CHECK(!cs::validateSpec(s));
    s.isInstantEvent = false;
    CHECK(cs::validateSpec(s));

    // Invalid custom icon dimensions / truncated RGBA buffer rejected
    s.customIconWidth = 4;
    s.customIconHeight = 4;
    s.customIconRgba.assign(4, 0xFF); // too short (needs 64 bytes)
    CHECK(!cs::validateSpec(s));
    s.customIconWidth = cs::kMaxIconDimension + 1;
    s.customIconHeight = 4;
    CHECK(!cs::validateSpec(s));
    s.customIconWidth = 0;
    s.customIconHeight = 0;
    s.customIconRgba.clear();
    CHECK(cs::validateSpec(s));

    // SubEffect validation: must have statusId or statusKey, and statusId < BATTLE_STATUS_COUNT
    s.subEffects.push_back({});
    CHECK(!cs::validateSpec(s));
    s.subEffects[0].statusId = cf::BATTLE_STATUS_COUNT;
    CHECK(!cs::validateSpec(s));
    s.subEffects[0].statusId = 0;
    s.subEffects[0].statusKey = "other_custom";
    s.subEffects[0].interval = 2.0f;
    CHECK(cs::validateSpec(s));

    cs::clearAllForTests();
}

void testRegistrationAndBdatExtension() {
    namespace cs = cf::custom_statuses;
    cs::clearAllForTests();

    // Base table with vanilla row count (0x12E rows -> row IDs 1..0x12E, nextRowId = 0x12F)
    std::vector<u8> baseBytes = buildSyntheticBuffList(cf::BATTLE_STATUS_VANILLA_COUNT - 1);
    const auto* baseHdr = reinterpret_cast<const BdatHeader*>(baseBytes.data());

    // Short base table (< BATTLE_STATUS_VANILLA_COUNT - 1 rows) must be rejected so custom IDs
    // never land inside the vanilla range.
    std::vector<u8> shortBytes = buildSyntheticBuffList(4);
    const auto* shortHdr = reinterpret_cast<const BdatHeader*>(shortBytes.data());

    // Built-in aura referencing a second custom status via statusKey
    cs::Spec aura;
    aura.key = "focus_stance";
    aura.name = "Focus Stance";
    aura.helpText = "Boosts agility and critical rate.";
    aura.element = cf::ELEMENT_WIND;
    aura.iconId = 0;
    aura.kind = cs::Kind::Held;
    aura.effectSlot = 12;
    aura.isEnemyAura = false;
    cs::SubEffect sub1;
    sub1.statusId = cf::BATTLE_STATUS_AGI_UP;
    sub1.value = 30;
    sub1.silent = true;
    aura.subEffects.push_back(sub1);
    cs::SubEffect sub2;
    sub2.statusKey = "test_thorns";
    sub2.value = 25;
    sub2.interval = 3.0f;
    aura.subEffects.push_back(sub2);
    CHECK(cs::registerBuiltin(aura));
    // Duplicate built-in key rejected; runtime cannot overwrite built-in
    CHECK(!cs::registerBuiltin(aura));
    CHECK(!cs::registerRuntime(aura));

    // Runtime buff with tick interval
    cs::Spec buff;
    buff.key = "test_thorns";
    buff.name = "Thorns";
    buff.helpText = "Damages attackers.";
    buff.element = cf::ELEMENT_EARTH;
    buff.iconId = 0x120;
    buff.kind = cs::Kind::Buff;
    buff.defaultInterval = 2.5f;
    buff.isEnemyAura = true;
    CHECK(cs::registerRuntime(buff));

    // Unassigned id=0 lookups must never match
    cs::markHelpShown(0);
    CHECK(cs::getCustomIconTpl(0) == nullptr);
    CHECK(cs::findById(0) == nullptr);

    // Short base table rejected
    CHECK(cs::rebuildBuffListTable(shortHdr, true) == nullptr);
    CHECK(cs::getIdByKey("focus_stance") == 0);

    // Vanilla mode (enabled=false) must not extend BTL_bufflist and must leave IDs at 0
    CHECK(cs::rebuildBuffListTable(baseHdr, false) == nullptr);
    CHECK(cs::getIdByKey("focus_stance") == 0);
    CHECK(cs::getIdByKey("test_thorns") == 0);

    // Enhanced mode (enabled=true) appends rows starting at BATTLE_STATUS_VANILLA_COUNT (0x12F)
    BdatHeader* ext = cs::rebuildBuffListTable(baseHdr, true);
    CHECK(ext != nullptr);
    const u16 auraId = cs::getIdByKey("focus_stance");
    const u16 buffId = cs::getIdByKey("test_thorns");
    CHECK(auraId == cf::BATTLE_STATUS_VANILLA_COUNT);
    CHECK(buffId == cf::BATTLE_STATUS_VANILLA_COUNT + 1);

    // Verify statusKey was resolved to buffId and interval preserved
    cs::Spec copied;
    CHECK(cs::copySpecById(auraId, copied));
    CHECK(copied.subEffects.size() == 2);
    CHECK(copied.subEffects[1].statusId == buffId);
    CHECK(copied.subEffects[1].interval == 3.0f);

    // Verify BTL_bufflist columns via CBdat
    CHECK(std::strcmp(getBdatStringColumnValue(ext, "name", auraId).str, "Focus Stance") == 0);
    CHECK(getBdatStringColumnValue(ext, "elem", auraId).b == cf::ELEMENT_WIND);
    CHECK(getBdatStringColumnValue(ext, "icon", auraId).h == 0);
    // Help column MUST be 0 so FLAG_BUFF_HELP + id is never indexed into save flags
    CHECK(getBdatStringColumnValue(ext, "help", auraId).h == 0);

    CHECK(std::strcmp(getBdatStringColumnValue(ext, "name", buffId).str, "Thorns") == 0);
    CHECK(getBdatStringColumnValue(ext, "elem", buffId).b == cf::ELEMENT_EARTH);
    CHECK(getBdatStringColumnValue(ext, "icon", buffId).h == 0x120);
    CHECK(getBdatStringColumnValue(ext, "help", buffId).h == 0);

    // Verify metadata queries
    CHECK(cs::getKind(auraId) == cs::Kind::Held);
    CHECK(cs::getKind(buffId) == cs::Kind::Buff);
    CHECK(cs::getKind(999) == cs::Kind::Other);
    CHECK(cs::getEffectSlot(auraId) == 12);
    CHECK(cs::getEffectSlot(buffId) == -1);
    CHECK(cs::getDefaultInterval(buffId) == 2.5f);
    CHECK(!cs::isEnemyAura(auraId));
    CHECK(cs::isEnemyAura(buffId));

    // Verify custom help text and shown-once tracking
    CHECK(cs::hasHelpText(auraId));
    CHECK(std::strcmp(cs::getHelpText(auraId), "Boosts agility and critical rate.") == 0);
    CHECK(!cs::wasHelpShown(auraId));
    cs::markHelpShown(auraId);
    CHECK(cs::wasHelpShown(auraId));
    cs::resetHelpShown();
    CHECK(!cs::wasHelpShown(auraId));

    // clearRuntime removes runtime statuses but keeps built-in statuses
    cs::clearRuntime();
    CHECK(cs::findByKey("focus_stance") != nullptr);
    CHECK(cs::findByKey("test_thorns") == nullptr);

    cs::clearAllForTests();
}

void testRgba8TplEncodingAndRetirement() {
    namespace cs = cf::custom_statuses;
    cs::clearAllForTests();

    CHECK(cs::buildRgba8Tpl(0, 4, nullptr).empty());
    CHECK(cs::buildRgba8Tpl(4, 0, nullptr).empty());
    CHECK(cs::buildRgba8Tpl(cs::kMaxIconDimension + 1, 4, reinterpret_cast<const u8*>(1)).empty());

    // 5x5 image -> padded to 8x8 (2x2 blocks of 64 bytes = 256 bytes of pixels + 0x40 header = 320 bytes)
    std::vector<u8> rgba(5 * 5 * 4, 0);
    // Pixel (0, 0) = (R=0x11, G=0x22, B=0x33, A=0x44)
    rgba[0] = 0x11;
    rgba[1] = 0x22;
    rgba[2] = 0x33;
    rgba[3] = 0x44;
    // Pixel (4, 4) = (R=0xAA, G=0xBB, B=0xCC, A=0xDD) -> block (1,1), local (0,0)
    const size_t p44 = (4 * 5 + 4) * 4;
    rgba[p44 + 0] = 0xAA;
    rgba[p44 + 1] = 0xBB;
    rgba[p44 + 2] = 0xCC;
    rgba[p44 + 3] = 0xDD;

    std::vector<u8> tpl = cs::buildRgba8Tpl(5, 5, rgba.data());
    CHECK(tpl.size() == 0x40 + 4 * 64);
    CHECK(readBE32(tpl.data() + 0x00) == 0x0020AF30u); // TPL_VERSION
    CHECK(readBE32(tpl.data() + 0x04) == 1u);
    CHECK(readBE16(tpl.data() + 0x14) == 8u); // padded height
    CHECK(readBE16(tpl.data() + 0x16) == 8u); // padded width
    CHECK(readBE32(tpl.data() + 0x18) == 6u); // GX_TF_RGBA8
    CHECK(readBE32(tpl.data() + 0x1C) == 0x40u);

    // Block (0,0) local (0,0): AR at +0x40, GB at +0x60
    CHECK(tpl[0x40 + 0] == 0x44); // A
    CHECK(tpl[0x40 + 1] == 0x11); // R
    CHECK(tpl[0x60 + 0] == 0x22); // G
    CHECK(tpl[0x60 + 1] == 0x33); // B

    // Block (1,1) = block index 3 -> offset 0x40 + 3*64 = 0x100
    CHECK(tpl[0x100 + 0] == 0xDD); // A
    CHECK(tpl[0x100 + 1] == 0xAA); // R
    CHECK(tpl[0x120 + 0] == 0xBB); // G
    CHECK(tpl[0x120 + 1] == 0xCC); // B

    // Verify custom icon attachment and that clearing runtime statuses retires (does not free) the TPL buffer
    std::vector<u8> baseBytes = buildSyntheticBuffList(cf::BATTLE_STATUS_VANILLA_COUNT - 1);
    cs::Spec spec;
    spec.key = "custom_icon_buff";
    spec.name = "Icon Buff";
    spec.customIconWidth = 5;
    spec.customIconHeight = 5;
    spec.customIconRgba = rgba;
    CHECK(cs::registerRuntime(spec));
    CHECK(cs::rebuildBuffListTable(reinterpret_cast<const BdatHeader*>(baseBytes.data()), true) != nullptr);
    const u16 id = cs::getIdByKey("custom_icon_buff");
    CHECK(id == cf::BATTLE_STATUS_VANILLA_COUNT);
    TPLPalette* iconPtr = cs::getCustomIconTpl(id);
    CHECK(iconPtr != nullptr);
    CHECK(cs::getCustomIconTpl(1) == nullptr);

    // Clearing runtime statuses must keep the previously handed-out TPL buffer readable (no UAF)
    cs::clearRuntime();
    CHECK(cs::getCustomIconTpl(id) == nullptr);
    CHECK(readBE32(reinterpret_cast<const u8*>(iconPtr)) == 0x0020AF30u);

    cs::clearAllForTests();
}

int sStatsCalls = 0;
int sTickCalls = 0;
void onTestStats(cf::CActorParam*, const cf::CBattleStateEntry*) { ++sStatsCalls; }
void onTestTick(cf::CActorParam*, cf::CBattleStateEntry*) { ++sTickCalls; }

void testCallbacks() {
    namespace cs = cf::custom_statuses;
    cs::clearAllForTests();
    sStatsCalls = 0;
    sTickCalls = 0;

    std::vector<u8> baseBytes = buildSyntheticBuffList(cf::BATTLE_STATUS_VANILLA_COUNT - 1);
    cs::Spec spec;
    spec.key = "cb_buff";
    spec.name = "CB Buff";
    spec.onUpdateStats = &onTestStats;
    spec.onTick = &onTestTick;
    CHECK(cs::registerRuntime(spec));
    CHECK(cs::rebuildBuffListTable(reinterpret_cast<const BdatHeader*>(baseBytes.data()), true) != nullptr);
    const u16 id = cs::getIdByKey("cb_buff");

    cf::CBattleStateEntry entry{};
    entry.mId = id;
    auto* dummyActor = reinterpret_cast<cf::CActorParam*>(0x1000);
    cs::invokeUpdateStats(dummyActor, &entry);
    cs::invokeTick(dummyActor, &entry);
    CHECK(sStatsCalls == 1);
    CHECK(sTickCalls == 1);

    // Unregistered ID is a safe no-op
    entry.mId = 999;
    cs::invokeUpdateStats(dummyActor, &entry);
    cs::invokeTick(dummyActor, &entry);
    CHECK(sStatsCalls == 1);
    CHECK(sTickCalls == 1);

    cs::clearAllForTests();
}

} // namespace

int main() {
    testBattleStateCeilingsAndSentinels();
    testSpecValidation();
    testRegistrationAndBdatExtension();
    testRgba8TplEncodingAndRetirement();
    testCallbacks();
    return test::finish("custom_statuses");
}
