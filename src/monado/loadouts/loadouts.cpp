#include "monado/loadouts.hpp"
#include "monado/gambits.hpp"

#include <memory>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace monado {
namespace loadouts {
namespace {

std::mutex gMutex;
ActiveState gActive = makeEmptyActiveState();

constexpr const char* kPresetNames[] = {
    "",             // 0: default ("Loadout N")
    "Story",        // 1
    "DPS",          // 2
    "Tank",         // 3
    "Healer",       // 4
    "Ether",        // 5
    "Agility",      // 6
    "Chain Attack", // 7
    "Topple Lock",  // 8
    "Spike Def",    // 9
    "Boss",         // 10
    "Farming",      // 11
};
constexpr int kPresetNameCount = static_cast<int>(sizeof(kPresetNames) / sizeof(kPresetNames[0]));

void appendGearJson(std::string& out, const GearLoadout& gear, bool includeName = true) {
    if (includeName && gear.presetName != 0) {
        out += "{\"n\":" + std::to_string(gear.presetName) + ",\"d\":";
    }
    out += '[';
    for (int s = 0; s < kEquipSlots; ++s) {
        if (s != 0) {
            out += ',';
        }
        const auto& slot = gear.slots[s];
        if (slot.empty()) {
            out += "null";
            continue;
        }
        out += "{\"i\":" + std::to_string(slot.slotIndex) + ",\"b\":" + std::to_string(slot.itemBits) +
               ",\"c\":" + std::to_string(slot.slotCount) + ",\"a\":" + std::to_string(slot.attrBits);
        if (slot.fixedGemBits != 0 || slot.fixedGemSlot != 0) {
            out += ",\"fb\":" + std::to_string(slot.fixedGemBits) + ",\"fs\":" + std::to_string(slot.fixedGemSlot);
        }
        bool anyGem = false;
        for (int g = 0; g < kMaxGemSlots; ++g) {
            if (!slot.gems[g].empty()) {
                anyGem = true;
                break;
            }
        }
        if (anyGem) {
            out += ",\"g\":[";
            for (int g = 0; g < kMaxGemSlots; ++g) {
                if (g != 0) {
                    out += ',';
                }
                const auto& gem = slot.gems[g];
                if (gem.empty()) {
                    out += "null";
                } else {
                    out += '[' + std::to_string(gem.slotIndex) + ',' + std::to_string(gem.itemBits) + ',' +
                           std::to_string(gem.gemBits) + ',' + std::to_string(gem.gemSlotBits) + ']';
                }
            }
            out += ']';
        }
        out += '}';
    }
    out += ']';
    if (includeName && gear.presetName != 0) {
        out += '}';
    }
}

void appendSkillJson(std::string& out, const SkillLoadout& skills, bool includeName = true) {
    out += "{\"b\":" + std::to_string(skills.activeBranch);
    if (includeName && skills.presetName != 0) {
        out += ",\"n\":" + std::to_string(skills.presetName);
    }
    out += ",\"l\":[";
    for (int r = 0; r < kLinkedChars; ++r) {
        if (r != 0) {
            out += ',';
        }
        out += '[';
        for (int e = 0; e < kLinkedEntries; ++e) {
            if (e != 0) {
                out += ',';
            }
            out += std::to_string(skills.linkedRows[r][e]);
        }
        out += ']';
    }
    out += "]}";
}

void appendArtsJson(std::string& out, const ArtsLoadout& arts, bool includeName = true) {
    if (includeName && arts.presetName != 0) {
        out += "{\"n\":" + std::to_string(arts.presetName) + ",\"d\":";
    }
    out += '[';
    for (int r = 0; r < kArtsRows; ++r) {
        if (r != 0) {
            out += ',';
        }
        out += '[';
        for (int p = 0; p < kArtsPalettes; ++p) {
            if (p != 0) {
                out += ',';
            }
            out += '[';
            for (int s = 0; s < kArtsSlots; ++s) {
                if (s != 0) {
                    out += ',';
                }
                out += std::to_string(arts.palettes[r][p][s]);
            }
            out += ']';
        }
        out += ']';
    }
    out += ']';
    if (includeName && arts.presetName != 0) {
        out += '}';
    }
}

void appendCharacterJson(std::string& out, const CharacterLoadout& ch) {
    out += "{";
    if (ch.presetName != 0) {
        out += "\"n\":" + std::to_string(ch.presetName) + ",";
    }
    out += "\"g\":";
    appendGearJson(out, ch.gear, false);
    out += ",\"s\":";
    appendSkillJson(out, ch.skills, false);
    out += ",\"a\":";
    appendArtsJson(out, ch.arts, false);
    if (ch.gambitSlot >= 0) {
        out += ",\"b\":";
        out += std::to_string(ch.gambitSlot);
    }
    out += '}';
}

class LoadoutsJsonParser {
public:
    explicit LoadoutsJsonParser(const std::string& text) : mPos(text.data()), mEnd(text.data() + text.size()) {}

    bool parse(ActiveState& out) {
        const auto stateData = std::make_unique<ActiveState>(); // too large for the stack
        ActiveState& state = *stateData;
        const bool ok = readObject([&](const std::string& charKey) {
            char* end = nullptr;
            unsigned long ch = std::strtoul(charKey.c_str(), &end, 10);
            const bool validChar =
                !charKey.empty() && end == charKey.c_str() + charKey.size() && ch < static_cast<unsigned long>(kMaxChars);
            if (!validChar) {
                return skipValue(0);
            }
            return readCharLoadouts(state[ch]);
        });
        if (!ok || peek() != '\0' || mPos != mEnd) {
            return false;
        }
        out = state;
        return true;
    }

private:
    static constexpr int kMaxDepth = 32;

    char peek() {
        while (mPos != mEnd && (*mPos == ' ' || *mPos == '\t' || *mPos == '\r' || *mPos == '\n')) {
            mPos++;
        }
        return mPos != mEnd ? *mPos : '\0';
    }

    bool accept(char c) {
        if (peek() != c) {
            return false;
        }
        mPos++;
        return true;
    }

    bool acceptLiteral(const char* lit) {
        peek();
        const size_t len = std::strlen(lit);
        if (static_cast<size_t>(mEnd - mPos) < len || std::memcmp(mPos, lit, len) != 0) {
            return false;
        }
        mPos += len;
        return true;
    }

    template <typename ReadMember> bool readObject(ReadMember readMember) {
        if (!accept('{')) {
            return false;
        }
        if (accept('}')) {
            return true;
        }
        do {
            std::string key;
            if (!readString(key) || !accept(':') || !readMember(key)) {
                return false;
            }
        } while (accept(','));
        return accept('}');
    }

    bool readUnsigned(uint32_t& out) {
        uint64_t value = 0;
        const char first = peek();
        const char* start = mPos;
        for (; mPos != mEnd && *mPos >= '0' && *mPos <= '9'; mPos++) {
            value = value * 10 + static_cast<uint64_t>(*mPos - '0');
            if (value > 0xFFFFFFFFULL) {
                return false;
            }
        }
        if (mPos == start || (first == '0' && mPos - start > 1)) {
            return false;
        }
        out = static_cast<uint32_t>(value);
        return true;
    }

    bool readSigned32(int32_t& out) {
        bool neg = false;
        if (peek() == '-') {
            neg = true;
            mPos++;
        }
        uint32_t mag = 0;
        if (!readUnsigned(mag)) {
            return false;
        }
        if (neg) {
            if (mag > 0x80000000U) {
                return false;
            }
            out = (mag == 0x80000000U) ? INT32_MIN : -static_cast<int32_t>(mag);
        } else {
            if (mag > 0x7FFFFFFFU) {
                return false;
            }
            out = static_cast<int32_t>(mag);
        }
        return true;
    }

    bool readSigned16(int16_t& out) {
        int32_t v = 0;
        if (!readSigned32(v) || v < -32768 || v > 32767) {
            return false;
        }
        out = static_cast<int16_t>(v);
        return true;
    }

    bool readString(std::string& out) {
        if (!accept('"')) {
            return false;
        }
        out.clear();
        while (mPos != mEnd) {
            char c = *mPos++;
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            if (c == '\\') {
                if (mPos == mEnd) {
                    return false;
                }
                c = *mPos++;
            }
            out += c;
        }
        return false;
    }

    bool skipValue(int depth) {
        if (depth > kMaxDepth) {
            return false;
        }
        std::string text;
        switch (peek()) {
        case '"': return readString(text);
        case '{': return readObject([&](const std::string&) { return skipValue(depth + 1); });
        case '[':
            mPos++;
            if (accept(']')) {
                return true;
            }
            do {
                if (!skipValue(depth + 1)) {
                    return false;
                }
            } while (accept(','));
            return accept(']');
        default: break;
        }
        while (mPos != mEnd && *mPos != '\0' && std::strchr("+-.0123456789abcdefghijklmnopqrstuvwxyzE", *mPos)) {
            text += *mPos++;
        }
        return !text.empty();
    }

    bool readSlotIndexKey(const std::string& key, int& slotOut) {
        char* end = nullptr;
        unsigned long idx = std::strtoul(key.c_str(), &end, 10);
        if (key.empty() || end != key.c_str() + key.size() || idx >= static_cast<unsigned long>(kSlotCount)) {
            return false;
        }
        slotOut = static_cast<int>(idx);
        return true;
    }

    bool readCharLoadouts(CharLoadouts& out) {
        return readObject([&](const std::string& key) {
            if (key == "gear") {
                return readObject([&](const std::string& slotKey) {
                    int slot = 0;
                    if (!readSlotIndexKey(slotKey, slot)) {
                        return skipValue(0);
                    }
                    if (!readGear(out.gear[slot])) {
                        return false;
                    }
                    out.gear[slot].used = true;
                    return true;
                });
            }
            if (key == "skills") {
                return readObject([&](const std::string& slotKey) {
                    int slot = 0;
                    if (!readSlotIndexKey(slotKey, slot)) {
                        return skipValue(0);
                    }
                    if (!readSkills(out.skills[slot])) {
                        return false;
                    }
                    out.skills[slot].used = true;
                    return true;
                });
            }
            if (key == "arts") {
                return readObject([&](const std::string& slotKey) {
                    int slot = 0;
                    if (!readSlotIndexKey(slotKey, slot)) {
                        return skipValue(0);
                    }
                    if (!readArts(out.arts[slot])) {
                        return false;
                    }
                    out.arts[slot].used = true;
                    return true;
                });
            }
            if (key == "character") {
                return readObject([&](const std::string& slotKey) {
                    int slot = 0;
                    if (!readSlotIndexKey(slotKey, slot)) {
                        return skipValue(0);
                    }
                    if (!readCharacter(out.character[slot])) {
                        return false;
                    }
                    out.character[slot].used = true;
                    return true;
                });
            }
            return skipValue(0);
        });
    }

    bool readGemRef(GemRef& gem) {
        gem = GemRef{};
        if (peek() == 'n') {
            return acceptLiteral("null");
        }
        if (!accept('[')) {
            return false;
        }
        int16_t idx = -1;
        uint32_t itemBits = 0;
        uint32_t gemBits = 0;
        uint32_t slotBits = 0;
        if (!readSigned16(idx) || !accept(',') || !readUnsigned(itemBits) || !accept(',') || !readUnsigned(gemBits) ||
            !accept(',') || !readUnsigned(slotBits) || slotBits > 0xFFFF || !accept(']')) {
            return false;
        }
        gem.slotIndex = idx;
        gem.itemBits = itemBits;
        gem.gemBits = gemBits;
        gem.gemSlotBits = static_cast<uint16_t>(slotBits);
        return true;
    }

    bool readEquipSlotRef(EquipSlotRef& slot) {
        slot = EquipSlotRef{};
        if (peek() == 'n') {
            return acceptLiteral("null");
        }
        return readObject([&](const std::string& key) {
            if (key == "i") {
                return readSigned16(slot.slotIndex);
            }
            if (key == "b") {
                return readUnsigned(slot.itemBits);
            }
            if (key == "c") {
                uint32_t v = 0;
                if (!readUnsigned(v) || v > 0xFF) {
                    return false;
                }
                slot.slotCount = static_cast<uint8_t>(v);
                return true;
            }
            if (key == "a") {
                uint32_t v = 0;
                if (!readUnsigned(v) || v > 0xFF) {
                    return false;
                }
                slot.attrBits = static_cast<uint8_t>(v);
                return true;
            }
            if (key == "fb") {
                return readUnsigned(slot.fixedGemBits);
            }
            if (key == "fs") {
                uint32_t v = 0;
                if (!readUnsigned(v) || v > 0xFFFF) {
                    return false;
                }
                slot.fixedGemSlot = static_cast<uint16_t>(v);
                return true;
            }
            if (key == "g") {
                if (!accept('[')) {
                    return false;
                }
                int idx = 0;
                if (!accept(']')) {
                    do {
                        GemRef gem;
                        if (!readGemRef(gem)) {
                            return false;
                        }
                        if (idx < kMaxGemSlots) {
                            slot.gems[idx] = gem;
                        }
                        idx++;
                    } while (accept(','));
                    if (!accept(']')) {
                        return false;
                    }
                }
                return true;
            }
            return skipValue(0);
        });
    }

    bool readGearArray(GearLoadout& gear) {
        if (!accept('[')) {
            return false;
        }
        int s = 0;
        if (!accept(']')) {
            do {
                EquipSlotRef ref;
                if (!readEquipSlotRef(ref)) {
                    return false;
                }
                if (s < kEquipSlots) {
                    gear.slots[s] = ref;
                }
                s++;
            } while (accept(','));
            if (!accept(']')) {
                return false;
            }
        }
        return true;
    }

    bool readGear(GearLoadout& gear) {
        gear = GearLoadout{};
        if (peek() == '{') {
            return readObject([&](const std::string& key) {
                if (key == "n") {
                    uint32_t v = 0;
                    if (!readUnsigned(v) || v >= static_cast<uint32_t>(kPresetNameCount)) {
                        return false;
                    }
                    gear.presetName = static_cast<uint8_t>(v);
                    return true;
                }
                if (key == "d") {
                    return readGearArray(gear);
                }
                return skipValue(0);
            });
        }
        return readGearArray(gear);
    }

    bool readSkills(SkillLoadout& skills) {
        skills = SkillLoadout{};
        return readObject([&](const std::string& key) {
            if (key == "n") {
                uint32_t v = 0;
                if (!readUnsigned(v) || v >= static_cast<uint32_t>(kPresetNameCount)) {
                    return false;
                }
                skills.presetName = static_cast<uint8_t>(v);
                return true;
            }
            if (key == "b") {
                int32_t branch = 0;
                if (!readSigned32(branch)) {
                    return false;
                }
                if (branch < 0 || branch >= 5) {
                    branch = 0;
                }
                skills.activeBranch = branch;
                return true;
            }
            if (key == "l") {
                if (!accept('[')) {
                    return false;
                }
                int r = 0;
                if (!accept(']')) {
                    do {
                        if (!accept('[')) {
                            return false;
                        }
                        int e = 0;
                        if (!accept(']')) {
                            do {
                                uint32_t val = 0;
                                if (!readUnsigned(val) || val > 0xFFFF) {
                                    return false;
                                }
                                if (r < kLinkedChars && e < kLinkedEntries) {
                                    skills.linkedRows[r][e] = static_cast<uint16_t>(val);
                                }
                                e++;
                            } while (accept(','));
                            if (!accept(']')) {
                                return false;
                            }
                        }
                        r++;
                    } while (accept(','));
                    if (!accept(']')) {
                        return false;
                    }
                }
                return true;
            }
            return skipValue(0);
        });
    }

    bool readArtsArray(ArtsLoadout& arts) {
        if (!accept('[')) {
            return false;
        }
        int r = 0;
        if (!accept(']')) {
            do {
                if (!accept('[')) {
                    return false;
                }
                int p = 0;
                if (!accept(']')) {
                    do {
                        if (!accept('[')) {
                            return false;
                        }
                        int s = 0;
                        if (!accept(']')) {
                            do {
                                uint32_t val = 0;
                                if (!readUnsigned(val) || val > 0xFF) {
                                    return false;
                                }
                                if (r < kArtsRows && p < kArtsPalettes && s < kArtsSlots) {
                                    arts.palettes[r][p][s] = static_cast<uint8_t>(val);
                                }
                                s++;
                            } while (accept(','));
                            if (!accept(']')) {
                                return false;
                            }
                        }
                        p++;
                    } while (accept(','));
                    if (!accept(']')) {
                        return false;
                    }
                }
                r++;
            } while (accept(','));
            if (!accept(']')) {
                return false;
            }
        }
        return true;
    }

    bool readArts(ArtsLoadout& arts) {
        arts = ArtsLoadout{};
        if (peek() == '{') {
            return readObject([&](const std::string& key) {
                if (key == "n") {
                    uint32_t v = 0;
                    if (!readUnsigned(v) || v >= static_cast<uint32_t>(kPresetNameCount)) {
                        return false;
                    }
                    arts.presetName = static_cast<uint8_t>(v);
                    return true;
                }
                if (key == "d") {
                    return readArtsArray(arts);
                }
                return skipValue(0);
            });
        }
        return readArtsArray(arts);
    }

    bool readCharacter(CharacterLoadout& ch) {
        ch = CharacterLoadout{};
        return readObject([&](const std::string& key) {
            if (key == "n") {
                uint32_t v = 0;
                if (!readUnsigned(v) || v >= static_cast<uint32_t>(kPresetNameCount)) {
                    return false;
                }
                ch.presetName = static_cast<uint8_t>(v);
                return true;
            }
            if (key == "g") {
                if (!readGear(ch.gear)) {
                    return false;
                }
                ch.gear.used = true;
                return true;
            }
            if (key == "s") {
                if (!readSkills(ch.skills)) {
                    return false;
                }
                ch.skills.used = true;
                return true;
            }
            if (key == "a") {
                if (!readArts(ch.arts)) {
                    return false;
                }
                ch.arts.used = true;
                return true;
            }
            if (key == "b") {
                uint32_t slot = 0;
                if (peek() >= '0' && peek() <= '9') {
                    if (!readUnsigned(slot)) {
                        return false;
                    }
                    if (slot < static_cast<uint32_t>(monado::gambits::kLoadoutCount)) {
                        ch.gambitSlot = static_cast<int8_t>(slot);
                    }
                    return true;
                }
                return skipValue(0);
            }
            return skipValue(0);
        });
    }

    const char* mPos;
    const char* mEnd;
};

} // namespace

bool CharLoadouts::hasAny() const {
    for (const auto& g : gear) {
        if (g.used) return true;
    }
    for (const auto& s : skills) {
        if (s.used) return true;
    }
    for (const auto& a : arts) {
        if (a.used) return true;
    }
    for (const auto& c : character) {
        if (c.used) return true;
    }
    return false;
}

ActiveState makeEmptyActiveState() {
    return ActiveState{};
}

void clearState(ActiveState& state) {
    for (auto& character : state) {
        character = {};
    }
}

void copyActiveState(ActiveState& out) {
    std::lock_guard<std::mutex> lock(gMutex);
    out = gActive;
}

bool hasAnyLoadout(const ActiveState& state) {
    for (int ch = 0; ch < kMaxChars; ++ch) {
        if (state[ch].hasAny()) {
            return true;
        }
    }
    return false;
}

void resetActiveState() {
    std::lock_guard<std::mutex> lock(gMutex);
    clearState(gActive);
}

void setActiveState(const ActiveState& state) {
    std::lock_guard<std::mutex> lock(gMutex);
    gActive = state;
}

GearLoadout getGearLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return GearLoadout{};
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive[charId].gear[slot];
}

void setGearLoadout(uint32_t charId, int slot, const GearLoadout& loadout) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const uint8_t prevName = gActive[charId].gear[slot].presetName;
    gActive[charId].gear[slot] = loadout;
    gActive[charId].gear[slot].used = true;
    if (loadout.presetName == 0 && prevName != 0) {
        gActive[charId].gear[slot].presetName = prevName;
    }
}

void clearGearLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    gActive[charId].gear[slot] = GearLoadout{};
}

SkillLoadout getSkillLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return SkillLoadout{};
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive[charId].skills[slot];
}

void setSkillLoadout(uint32_t charId, int slot, const SkillLoadout& loadout) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const uint8_t prevName = gActive[charId].skills[slot].presetName;
    gActive[charId].skills[slot] = loadout;
    gActive[charId].skills[slot].used = true;
    if (loadout.presetName == 0 && prevName != 0) {
        gActive[charId].skills[slot].presetName = prevName;
    }
}

void clearSkillLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    gActive[charId].skills[slot] = SkillLoadout{};
}

ArtsLoadout getArtsLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return ArtsLoadout{};
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive[charId].arts[slot];
}

void setArtsLoadout(uint32_t charId, int slot, const ArtsLoadout& loadout) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const uint8_t prevName = gActive[charId].arts[slot].presetName;
    gActive[charId].arts[slot] = loadout;
    gActive[charId].arts[slot].used = true;
    if (loadout.presetName == 0 && prevName != 0) {
        gActive[charId].arts[slot].presetName = prevName;
    }
}

void clearArtsLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    gActive[charId].arts[slot] = ArtsLoadout{};
}

CharacterLoadout getCharacterLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return CharacterLoadout{};
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive[charId].character[slot];
}

void setCharacterLoadout(uint32_t charId, int slot, const CharacterLoadout& loadout) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const uint8_t prevName = gActive[charId].character[slot].presetName;
    gActive[charId].character[slot] = loadout;
    gActive[charId].character[slot].used = true;
    gActive[charId].character[slot].gear.used = true;
    gActive[charId].character[slot].skills.used = true;
    gActive[charId].character[slot].arts.used = true;
    if (loadout.presetName == 0 && prevName != 0) {
        gActive[charId].character[slot].presetName = prevName;
    }
}

void clearCharacterLoadout(uint32_t charId, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    gActive[charId].character[slot] = CharacterLoadout{};
}

bool isSlotUsed(uint32_t charId, Category category, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return false;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    switch (category) {
    case Category::Gear: return gActive[charId].gear[slot].used;
    case Category::Skills: return gActive[charId].skills[slot].used;
    case Category::Arts: return gActive[charId].arts[slot].used;
    case Category::Character: return gActive[charId].character[slot].used;
    }
    return false;
}

void clearSlot(uint32_t charId, Category category, int slot) {
    switch (category) {
    case Category::Gear: clearGearLoadout(charId, slot); break;
    case Category::Skills: clearSkillLoadout(charId, slot); break;
    case Category::Arts: clearArtsLoadout(charId, slot); break;
    case Category::Character: clearCharacterLoadout(charId, slot); break;
    }
}

int getPresetNameCount() { return kPresetNameCount; }

const char* getPresetNameLabel(uint8_t presetIndex) {
    if (presetIndex >= static_cast<uint8_t>(kPresetNameCount)) {
        return "";
    }
    return kPresetNames[presetIndex];
}

uint8_t getSlotPresetName(uint32_t charId, Category category, int slot) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    switch (category) {
    case Category::Gear: return gActive[charId].gear[slot].presetName;
    case Category::Skills: return gActive[charId].skills[slot].presetName;
    case Category::Arts: return gActive[charId].arts[slot].presetName;
    case Category::Character: return gActive[charId].character[slot].presetName;
    }
    return 0;
}

void cycleSlotPresetName(uint32_t charId, Category category, int slot, int delta) {
    if (charId >= static_cast<uint32_t>(kMaxChars) || slot < 0 || slot >= kSlotCount) {
        return;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    auto step = [&](uint8_t& idx) {
        int next = (static_cast<int>(idx) + delta) % kPresetNameCount;
        if (next < 0) next += kPresetNameCount;
        idx = static_cast<uint8_t>(next);
    };
    switch (category) {
    case Category::Gear: step(gActive[charId].gear[slot].presetName); break;
    case Category::Skills: step(gActive[charId].skills[slot].presetName); break;
    case Category::Arts: step(gActive[charId].arts[slot].presetName); break;
    case Category::Character: step(gActive[charId].character[slot].presetName); break;
    }
}

std::string formatSlotTitle(uint32_t charId, Category category, int slot) {
    const uint8_t preset = getSlotPresetName(charId, category, slot);
    if (preset > 0 && preset < static_cast<uint8_t>(kPresetNameCount)) {
        return kPresetNames[preset];
    }
    return "Loadout " + std::to_string(slot + 1);
}

std::string formatGambitSlotLabel(int8_t gambitSlot) {
    if (gambitSlot == monado::gambits::kDefaultSlot) {
        return "Default";
    }
    if (gambitSlot > monado::gambits::kDefaultSlot && gambitSlot < monado::gambits::kLoadoutCount) {
        return "Loadout " + std::to_string(gambitSlot);
    }
    return "Unchanged";
}

std::string writeLoadoutsJson(const ActiveState& state) {
    std::string json = "{";
    bool firstChar = true;
    for (int ch = 0; ch < kMaxChars; ++ch) {
        const auto& cl = state[ch];
        if (!cl.hasAny()) {
            continue;
        }
        if (!firstChar) {
            json += ',';
        }
        firstChar = false;
        json += "\"" + std::to_string(ch) + "\":{";
        bool firstCat = true;

        auto writeCat = [&](const char* name, auto isUsedFn, auto appendFn) {
            bool any = false;
            for (int i = 0; i < kSlotCount; ++i) {
                if (isUsedFn(i)) {
                    any = true;
                    break;
                }
            }
            if (!any) {
                return;
            }
            if (!firstCat) {
                json += ',';
            }
            firstCat = false;
            json += std::string("\"") + name + "\":{";
            bool firstSlot = true;
            for (int i = 0; i < kSlotCount; ++i) {
                if (!isUsedFn(i)) {
                    continue;
                }
                if (!firstSlot) {
                    json += ',';
                }
                firstSlot = false;
                json += "\"" + std::to_string(i) + "\":";
                appendFn(i);
            }
            json += '}';
        };

        writeCat(
            "gear",
            [&](int i) { return cl.gear[i].used; },
            [&](int i) { appendGearJson(json, cl.gear[i]); });
        writeCat(
            "skills",
            [&](int i) { return cl.skills[i].used; },
            [&](int i) { appendSkillJson(json, cl.skills[i]); });
        writeCat(
            "arts",
            [&](int i) { return cl.arts[i].used; },
            [&](int i) { appendArtsJson(json, cl.arts[i]); });
        writeCat(
            "character",
            [&](int i) { return cl.character[i].used; },
            [&](int i) { appendCharacterJson(json, cl.character[i]); });

        json += '}';
    }
    json += '}';
    return json;
}

bool parseLoadoutsJson(const std::string& json, ActiveState& out) {
    LoadoutsJsonParser parser(json);
    return parser.parse(out);
}

} // namespace loadouts
} // namespace monado
