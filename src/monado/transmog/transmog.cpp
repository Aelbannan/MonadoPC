#include "monado/transmog.hpp"

#include "monado/profiles.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>

namespace monado {
namespace transmog {
namespace {

constexpr uint32_t kUnlocksFormatVersion = 1;

std::mutex gMutex;
ActiveState gActive = makeEmptyActiveState();
std::set<uint16_t> gUnlockedEquip;
std::set<uint16_t> gUnlockedWeapons;

// Lightweight JSON reader for the unlocks (matches save_sidecar.hpp style).
class UnlocksJsonParser {
public:
    explicit UnlocksJsonParser(const std::string& text) : mPos(text.data()), mEnd(text.data() + text.size()) {}

    bool parse(std::vector<uint16_t>& equipOut, std::vector<uint16_t>& weaponOut) {
        std::vector<uint16_t> equip;
        std::vector<uint16_t> weapons;
        uint32_t version = 0;
        bool hasVersion = false;

        const bool ok = readObject([&](const std::string& key) {
            if (key == "formatVersion") {
                hasVersion = true;
                return readUnsigned(version);
            }
            if (key == "equip") {
                return readU16Array(equip);
            }
            if (key == "weapons") {
                return readU16Array(weapons);
            }
            return skipValue(0);
        });
        if (!ok || !hasVersion || peek() != '\0' || mPos != mEnd) {
            return false;
        }
        equipOut = std::move(equip);
        weaponOut = std::move(weapons);
        return true;
    }

private:
    static constexpr int kMaxDepth = 16;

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

    bool readU16Array(std::vector<uint16_t>& out) {
        out.clear();
        if (!accept('[')) {
            return false;
        }
        if (accept(']')) {
            return true;
        }
        do {
            uint32_t val = 0;
            if (!readUnsigned(val) || val > 0xFFFF) {
                return false;
            }
            if (val != 0) {
                out.push_back(static_cast<uint16_t>(val));
            }
        } while (accept(','));
        return accept(']');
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

    const char* mPos;
    const char* mEnd;
};

} // namespace

void resetActiveState() {
    std::lock_guard<std::mutex> lock(gMutex);
    gActive = makeEmptyActiveState();
}

int16_t getSlot(uint32_t charId, uint32_t slot) {
    if (charId >= kMaxChars || slot >= kSlotCount) {
        return kUseEquipped;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive[charId][slot];
}

void setSlot(uint32_t charId, uint32_t slot, int16_t bdatRow) {
    if (charId >= kMaxChars || slot >= kSlotCount) {
        return;
    }
    if (slot == kSlotWeapon && bdatRow == kDefaultAppearance) {
        bdatRow = kUseEquipped;
    }
    if (bdatRow < kUseEquipped) {
        bdatRow = kUseEquipped;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    gActive[charId][slot] = bdatRow;
}

bool clearCharacter(uint32_t charId) {
    if (charId >= kMaxChars) {
        return false;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    bool changed = false;
    for (int16_t& slot : gActive[charId]) {
        if (slot != kUseEquipped) {
            slot = kUseEquipped;
            changed = true;
        }
    }
    return changed;
}

bool hasCharacterOverride(uint32_t charId) {
    if (charId >= kMaxChars) {
        return false;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    for (int16_t slot : gActive[charId]) {
        if (slot != kUseEquipped) {
            return true;
        }
    }
    return false;
}

ActiveState getActiveState() {
    std::lock_guard<std::mutex> lock(gMutex);
    return gActive;
}

void setActiveState(const ActiveState& state) {
    std::lock_guard<std::mutex> lock(gMutex);
    gActive = state;
    for (auto& slots : gActive) {
        for (int s = 0; s < kSlotCount; ++s) {
            if (slots[s] < kUseEquipped) {
                slots[s] = kUseEquipped;
            }
        }
        if (slots[kSlotWeapon] == kDefaultAppearance) {
            slots[kSlotWeapon] = kUseEquipped;
        }
    }
}

bool hasAnyActiveOverride(const ActiveState& state) {
    for (const auto& slots : state) {
        for (int16_t v : slots) {
            if (v != kUseEquipped) {
                return true;
            }
        }
    }
    return false;
}

uint16_t resolveArmorRow(uint32_t charId, uint32_t slot, uint16_t realRow) {
    if (!profiles::isEnhanced() || charId >= kMaxChars || slot >= kSlotWeapon) {
        return realRow;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const int16_t overrideRow = gActive[charId][slot];
    if (overrideRow == kUseEquipped) {
        return realRow;
    }
    return static_cast<uint16_t>(overrideRow);
}

uint16_t resolveWeaponRow(uint32_t charId, uint16_t realRow) {
    if (!profiles::isEnhanced() || charId >= kMaxChars) {
        return realRow;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    const int16_t overrideRow = gActive[charId][kSlotWeapon];
    if (overrideRow <= 0) {
        return realRow;
    }
    return static_cast<uint16_t>(overrideRow);
}

bool unlockEquipRow(uint16_t row) {
    if (row == 0 || !profiles::isEnhanced()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gUnlockedEquip.insert(row).second;
}

bool unlockWeaponRow(uint16_t row) {
    if (row == 0 || !profiles::isEnhanced()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    return gUnlockedWeapons.insert(row).second;
}

std::vector<uint16_t> getUnlockedEquipRows() {
    std::lock_guard<std::mutex> lock(gMutex);
    return std::vector<uint16_t>(gUnlockedEquip.begin(), gUnlockedEquip.end());
}

std::vector<uint16_t> getUnlockedWeaponRows() {
    std::lock_guard<std::mutex> lock(gMutex);
    return std::vector<uint16_t>(gUnlockedWeapons.begin(), gUnlockedWeapons.end());
}

bool isEquipRowUnlocked(uint16_t row) {
    std::lock_guard<std::mutex> lock(gMutex);
    return gUnlockedEquip.count(row) != 0;
}

bool isWeaponRowUnlocked(uint16_t row) {
    std::lock_guard<std::mutex> lock(gMutex);
    return gUnlockedWeapons.count(row) != 0;
}

void setUnlocks(const std::vector<uint16_t>& equipRows, const std::vector<uint16_t>& weaponRows) {
    std::lock_guard<std::mutex> lock(gMutex);
    gUnlockedEquip = {equipRows.begin(), equipRows.end()};
    gUnlockedWeapons = {weaponRows.begin(), weaponRows.end()};
}

std::string writeUnlocksJson(const std::vector<uint16_t>& equipRows, const std::vector<uint16_t>& weaponRows) {
    std::string json = "{\"formatVersion\":" + std::to_string(kUnlocksFormatVersion) + ",\"equip\":[";
    for (size_t i = 0; i < equipRows.size(); ++i) {
        if (i != 0) json += ',';
        json += std::to_string(equipRows[i]);
    }
    json += "],\"weapons\":[";
    for (size_t i = 0; i < weaponRows.size(); ++i) {
        if (i != 0) json += ',';
        json += std::to_string(weaponRows[i]);
    }
    json += "]}\n";
    return json;
}

bool parseUnlocksJson(const std::string& json, std::vector<uint16_t>& equipRows, std::vector<uint16_t>& weaponRows) {
    return UnlocksJsonParser(json).parse(equipRows, weaponRows);
}

} // namespace transmog
} // namespace monado
