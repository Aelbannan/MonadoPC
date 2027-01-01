#include "kyoshin/cf/CustomStatuses.hpp"

#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace cf::custom_statuses {
namespace {

constexpr u32 kMaxStatusId = cf::BATTLE_STATUS_COUNT - 1;
constexpr size_t kMaxCustomStatuses = cf::BATTLE_STATUS_COUNT - cf::BATTLE_STATUS_VANILLA_COUNT;
constexpr s32 kNoIndex = -1;

std::vector<RegisteredStatus> sStatuses;
std::vector<u8> sExtendedBuffList;
// Keeps replaced/cleared icon TPL buffers alive so HUD TexMap raw pixel pointers never dangle.
std::vector<std::vector<u8>> sRetiredIconTpls;
std::array<s32, cf::BATTLE_STATUS_COUNT> sIdToIndex = [] {
    std::array<s32, cf::BATTLE_STATUS_COUNT> a{};
    a.fill(kNoIndex);
    return a;
}();

void rebuildIdIndex() {
    sIdToIndex.fill(kNoIndex);
    for (size_t i = 0; i < sStatuses.size(); ++i) {
        const u16 id = sStatuses[i].id;
        if (id >= cf::BATTLE_STATUS_VANILLA_COUNT && id < cf::BATTLE_STATUS_COUNT) {
            sIdToIndex[id] = static_cast<s32>(i);
        }
    }
}

void retireIconTpl(std::vector<u8>& tpl) {
    if (!tpl.empty()) {
        sRetiredIconTpls.push_back(std::move(tpl));
        tpl.clear();
    }
}

void writeBE16(u8* p, u16 v) {
    p[0] = static_cast<u8>((v >> 8) & 0xFF);
    p[1] = static_cast<u8>(v & 0xFF);
}

void writeBE32(u8* p, u32 v) {
    p[0] = static_cast<u8>((v >> 24) & 0xFF);
    p[1] = static_cast<u8>((v >> 16) & 0xFF);
    p[2] = static_cast<u8>((v >> 8) & 0xFF);
    p[3] = static_cast<u8>(v & 0xFF);
}

void buildIconIfPresent(RegisteredStatus& entry) {
    retireIconTpl(entry.customIconTpl);
    const Spec& s = entry.spec;
    if (s.customIconWidth == 0 || s.customIconHeight == 0) {
        return;
    }
    const size_t expectedBytes =
        static_cast<size_t>(s.customIconWidth) * static_cast<size_t>(s.customIconHeight) * 4u;
    if (s.customIconRgba.size() < expectedBytes) {
        return;
    }
    entry.customIconTpl = buildRgba8Tpl(s.customIconWidth, s.customIconHeight, s.customIconRgba.data());
}

} // namespace

std::vector<u8> buildRgba8Tpl(u16 width, u16 height, const u8* rgba) {
    if (width == 0 || height == 0 || width > kMaxIconDimension || height > kMaxIconDimension || rgba == nullptr) {
        return {};
    }

    const size_t blocksW = (static_cast<size_t>(width) + 3u) / 4u;
    const size_t blocksH = (static_cast<size_t>(height) + 3u) / 4u;
    const size_t paddedW = blocksW * 4u;
    const size_t paddedH = blocksH * 4u;

    constexpr size_t kHeaderBytes = 0x40; // 32-byte aligned pixel data offset
    const size_t pixelBytes = blocksW * blocksH * 64u;
    std::vector<u8> out(kHeaderBytes + pixelBytes, 0);

    // TPLPalette header (0x00..0x0B)
    writeBE32(out.data() + 0x00, 0x0020AF30u); // TPL_VERSION
    writeBE32(out.data() + 0x04, 1u);          // numDescriptors
    writeBE32(out.data() + 0x08, 0x0Cu);       // descriptorArray offset

    // TPLDescriptor 0 (0x0C..0x13)
    writeBE32(out.data() + 0x0C, 0x14u); // textureHeader offset
    writeBE32(out.data() + 0x10, 0u);    // no CLUT

    // TPLHeader (0x14..0x37)
    u8* h = out.data() + 0x14;
    writeBE16(h + 0x00, static_cast<u16>(paddedH)); // height
    writeBE16(h + 0x02, static_cast<u16>(paddedW)); // width
    writeBE32(h + 0x04, 6u);                        // GX_TF_RGBA8
    writeBE32(h + 0x08, static_cast<u32>(kHeaderBytes)); // data offset
    writeBE32(h + 0x0C, 0u);                        // GX_CLAMP wrapS
    writeBE32(h + 0x10, 0u);                        // GX_CLAMP wrapT
    writeBE32(h + 0x14, 1u);                        // GX_LINEAR minFilter
    writeBE32(h + 0x18, 1u);                        // GX_LINEAR magFilter
    writeBE32(h + 0x1C, 0u);                        // LODBias = 0.0f

    // Tile straight RGBA8 into Wii GX_TF_RGBA8 4x4 blocks:
    //   bytes  0..31: 16 (A, R) pairs
    //   bytes 32..63: 16 (G, B) pairs
    u8* dst = out.data() + kHeaderBytes;
    for (size_t by = 0; by < blocksH; ++by) {
        for (size_t bx = 0; bx < blocksW; ++bx) {
            u8* ar = dst;
            u8* gb = dst + 32;
            for (size_t ty = 0; ty < 4; ++ty) {
                const size_t y = by * 4u + ty;
                for (size_t tx = 0; tx < 4; ++tx) {
                    const size_t x = bx * 4u + tx;
                    u8 r = 0, g = 0, b = 0, a = 0;
                    if (x < width && y < height) {
                        const size_t srcOff = (y * width + x) * 4u;
                        r = rgba[srcOff + 0];
                        g = rgba[srcOff + 1];
                        b = rgba[srcOff + 2];
                        a = rgba[srcOff + 3];
                    }
                    *ar++ = a;
                    *ar++ = r;
                    *gb++ = g;
                    *gb++ = b;
                }
            }
            dst += 64;
        }
    }

    return out;
}

bool validateSpec(const Spec& spec) {
    if (spec.key.empty() || spec.name.size() > kMaxNameBytes || spec.helpText.size() > kMaxHelpTextBytes) {
        return false;
    }
    if (spec.effectSlot < -1 || spec.effectSlot >= kMaxEffectSlotCount) {
        return false;
    }
    if (spec.kind == Kind::Held && spec.isInstantEvent) {
        return false;
    }
    if (spec.defaultInterval < 0.0f) {
        return false;
    }
    const bool hasAnyIconField =
        spec.customIconWidth != 0 || spec.customIconHeight != 0 || !spec.customIconRgba.empty();
    if (hasAnyIconField) {
        if (spec.customIconWidth == 0 || spec.customIconHeight == 0 ||
            spec.customIconWidth > kMaxIconDimension || spec.customIconHeight > kMaxIconDimension) {
            return false;
        }
        const size_t expectedBytes =
            static_cast<size_t>(spec.customIconWidth) * static_cast<size_t>(spec.customIconHeight) * 4u;
        if (spec.customIconRgba.size() < expectedBytes) {
            return false;
        }
    }
    for (const auto& sub : spec.subEffects) {
        if (sub.statusId >= cf::BATTLE_STATUS_COUNT || sub.interval < 0.0f) {
            return false;
        }
        if (sub.statusId == 0 && sub.statusKey.empty()) {
            return false;
        }
    }
    return true;
}

bool registerBuiltin(Spec spec) {
    if (!validateSpec(spec) || sStatuses.size() >= kMaxCustomStatuses) {
        return false;
    }
    for (const auto& existing : sStatuses) {
        if (existing.spec.key == spec.key) {
            return false;
        }
    }
    RegisteredStatus entry;
    entry.isBuiltin = true;
    entry.spec = std::move(spec);
    buildIconIfPresent(entry);
    sStatuses.push_back(std::move(entry));
    rebuildIdIndex();
    return true;
}

bool registerRuntime(Spec spec) {
    if (!validateSpec(spec)) {
        return false;
    }
    for (auto& existing : sStatuses) {
        if (existing.spec.key == spec.key) {
            if (existing.isBuiltin) {
                return false;
            }
            existing.spec = std::move(spec);
            existing.helpShown = false;
            buildIconIfPresent(existing);
            return true;
        }
    }
    if (sStatuses.size() >= kMaxCustomStatuses) {
        return false;
    }
    RegisteredStatus entry;
    entry.isBuiltin = false;
    entry.spec = std::move(spec);
    buildIconIfPresent(entry);
    sStatuses.push_back(std::move(entry));
    rebuildIdIndex();
    return true;
}

bool unregisterRuntime(const std::string& key) {
    for (auto it = sStatuses.begin(); it != sStatuses.end(); ++it) {
        if (!it->isBuiltin && it->spec.key == key) {
            retireIconTpl(it->customIconTpl);
            sStatuses.erase(it);
            rebuildIdIndex();
            return true;
        }
    }
    return false;
}

void clearRuntime() {
    for (auto& s : sStatuses) {
        if (!s.isBuiltin) {
            retireIconTpl(s.customIconTpl);
        }
    }
    sStatuses.erase(
        std::remove_if(sStatuses.begin(), sStatuses.end(),
                       [](const RegisteredStatus& s) { return !s.isBuiltin; }),
        sStatuses.end());
    rebuildIdIndex();
    resetHelpShown();
}

void clearAllForTests() {
    sStatuses.clear();
    sExtendedBuffList.clear();
    sRetiredIconTpls.clear();
    sIdToIndex.fill(kNoIndex);
}

BdatHeader* rebuildBuffListTable(const BdatHeader* baseBuffList, bool enabled) {
    sExtendedBuffList.clear();
    for (auto& s : sStatuses) {
        s.id = 0;
    }
    sIdToIndex.fill(kNoIndex);

    if (!enabled || baseBuffList == nullptr || sStatuses.empty()) {
        return nullptr;
    }

    monado::bdat::TableExtender ext(baseBuffList);
    if (!ext.isValid()) {
        return nullptr;
    }

    // Refuse to extend a base table whose nextRowId() falls inside the vanilla status range,
    // which would cause custom IDs to collide with vanilla semantics and bypass >= VANILLA_COUNT hooks.
    if (ext.nextRowId() < cf::BATTLE_STATUS_VANILLA_COUNT) {
        return nullptr;
    }

    const s32 templateRow = static_cast<s32>(CBdat::getRowBase(baseBuffList));

    for (auto& entry : sStatuses) {
        if (ext.nextRowId() > kMaxStatusId) {
            break;
        }
        auto row = ext.addRowFrom(templateRow);
        if (!row.isValid()) {
            break;
        }
        entry.id = static_cast<u16>(row.rowId());
        row.setString("name", entry.spec.name.c_str())
            .setU8("elem", entry.spec.element)
            .setU16("icon", entry.spec.iconId)
            .setU16("help", 0); // Custom help text is routed via CSysWinBuff/CMenuUpdate to avoid FLAG_BUFF_HELP overflow
    }

    sExtendedBuffList = ext.build();
    if (sExtendedBuffList.empty()) {
        for (auto& s : sStatuses) {
            s.id = 0;
        }
        return nullptr;
    }

    // Resolve any SubEffect::statusKey references now that all custom IDs are assigned.
    for (auto& entry : sStatuses) {
        for (auto& sub : entry.spec.subEffects) {
            if (!sub.statusKey.empty()) {
                sub.statusId = getIdByKey(sub.statusKey);
            }
        }
    }

    rebuildIdIndex();
    return reinterpret_cast<BdatHeader*>(sExtendedBuffList.data());
}

const RegisteredStatus* findById(u32 id) {
    if (id < cf::BATTLE_STATUS_VANILLA_COUNT || id >= cf::BATTLE_STATUS_COUNT) {
        return nullptr;
    }
    const s32 idx = sIdToIndex[id];
    if (idx < 0 || static_cast<size_t>(idx) >= sStatuses.size()) {
        return nullptr;
    }
    return &sStatuses[static_cast<size_t>(idx)];
}

const RegisteredStatus* findByKey(const std::string& key) {
    for (const auto& s : sStatuses) {
        if (s.spec.key == key) {
            return &s;
        }
    }
    return nullptr;
}

u16 getIdByKey(const std::string& key) {
    const RegisteredStatus* s = findByKey(key);
    return s != nullptr ? s->id : 0;
}

bool copySpecById(u32 id, Spec& outSpec) {
    const RegisteredStatus* s = findById(id);
    if (s == nullptr) {
        return false;
    }
    outSpec = s->spec;
    return true;
}

const std::vector<RegisteredStatus>& getAll() {
    return sStatuses;
}

Kind getKind(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr ? s->spec.kind : Kind::Other;
}

bool isInstantEvent(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr && s->spec.isInstantEvent;
}

s32 getEffectSlot(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr ? s->spec.effectSlot : -1;
}

f32 getDefaultInterval(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr ? s->spec.defaultInterval : 0.0f;
}

bool isEnemyAura(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr && s->spec.isEnemyAura;
}

bool hasHelpText(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr && !s->spec.helpText.empty();
}

const char* getHelpText(u32 id) {
    const RegisteredStatus* s = findById(id);
    if (s == nullptr || s->spec.helpText.empty()) {
        return "";
    }
    return s->spec.helpText.c_str();
}

bool wasHelpShown(u32 id) {
    const RegisteredStatus* s = findById(id);
    return s != nullptr && s->helpShown;
}

void markHelpShown(u32 id) {
    if (id < cf::BATTLE_STATUS_VANILLA_COUNT || id >= cf::BATTLE_STATUS_COUNT) {
        return;
    }
    const s32 idx = sIdToIndex[id];
    if (idx >= 0 && static_cast<size_t>(idx) < sStatuses.size()) {
        sStatuses[static_cast<size_t>(idx)].helpShown = true;
    }
}

void resetHelpShown() {
    for (auto& s : sStatuses) {
        s.helpShown = false;
    }
}

TPLPalette* getCustomIconTpl(u32 id) {
    if (id < cf::BATTLE_STATUS_VANILLA_COUNT || id >= cf::BATTLE_STATUS_COUNT) {
        return nullptr;
    }
    const s32 idx = sIdToIndex[id];
    if (idx < 0 || static_cast<size_t>(idx) >= sStatuses.size()) {
        return nullptr;
    }
    auto& tpl = sStatuses[static_cast<size_t>(idx)].customIconTpl;
    return !tpl.empty() ? reinterpret_cast<TPLPalette*>(tpl.data()) : nullptr;
}

void invokeUpdateStats(cf::CActorParam* actor, const cf::CBattleStateEntry* entry) {
    if (actor == nullptr || entry == nullptr) {
        return;
    }
    const RegisteredStatus* s = findById(entry->mId);
    const UpdateStatsFn fn = s != nullptr ? s->spec.onUpdateStats : nullptr;
    if (fn != nullptr) {
        fn(actor, entry);
    }
}

void invokeTick(cf::CActorParam* actor, cf::CBattleStateEntry* entry) {
    if (actor == nullptr || entry == nullptr) {
        return;
    }
    const RegisteredStatus* s = findById(entry->mId);
    const TickFn fn = s != nullptr ? s->spec.onTick : nullptr;
    if (fn != nullptr) {
        fn(actor, entry);
    }
}

} // namespace cf::custom_statuses
