#pragma once

// A small JSON file beside each save, "monado01.mpc.json" beside "monado01", for what the console's format has no room
// for. The save never depends on it: one without it, such as a save from a console or from Dolphin, is complete, and a
// broken one counts as missing. The game does not see these files, as their names are too long for the console.
//
// MONADO_SAVE_SIDECAR=0 turns them off.

// First, as the SDK headers include it (and with it C++ headers) inside extern "C".
#include <memory>
#include <types.h>

#include <revolution/NAND.h>

#include "monado/expert_mode.hpp"
#include "monado/fs/host_path.hpp"
#include "monado/loadouts.hpp"
#include "monado/transmog.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace monado {
namespace save {

const u32 SIDECAR_FORMAT_VERSION = 1;

#if defined(VERSION_EU)
#define MONADO_SAVE_REGION_NAME "EU"
#elif defined(VERSION_JP)
#define MONADO_SAVE_REGION_NAME "JP"
#else
#define MONADO_SAVE_REGION_NAME "US"
#endif

// What this port saves beyond the console's image
struct SaveExtras {
    u32 formatVersion = SIDECAR_FORMAT_VERSION;
    std::string region = MONADO_SAVE_REGION_NAME;
    bool hasTransmog = false;
    monado::transmog::ActiveState transmog = monado::transmog::makeEmptyActiveState();
    std::vector<u16> unlockedEquip, unlockedWeapons; // appearances; not in a sidecar
    bool hasLoadouts = false;
    monado::loadouts::ActiveState loadouts{};
    monado::expert_mode::State expertMode{};
};

// The overridden slots of each character
inline std::string writeTransmogJson(const monado::transmog::ActiveState& state) {
    std::string json = "{";
    bool firstChar = true;
    for (int ch = 0; ch < monado::transmog::kMaxChars; ++ch) {
        const auto& slots = state[ch];
        bool any = false;
        for (int16_t v : slots) {
            if (v != monado::transmog::kUseEquipped) {
                any = true;
                break;
            }
        }
        if (!any) {
            continue;
        }
        if (!firstChar) {
            json += ',';
        }
        firstChar = false;
        json += "\"" + std::to_string(ch) + "\":[";
        for (int s = 0; s < monado::transmog::kSlotCount; ++s) {
            if (s != 0) {
                json += ',';
            }
            json += std::to_string(slots[s]);
        }
        json += ']';
    }
    return json + '}';
}

// By character: the reserve of EXP and the highest level
inline std::string writeExpertModeJson(const monado::expert_mode::State& state) {
    std::string json = "{";
    bool isFirst = true;
    for (int ch = 0; ch < monado::expert_mode::kMaxCharacters; ++ch) {
        const auto& character = state[ch];
        if (monado::expert_mode::isEmpty(character)) {
            continue;
        }
        json += (isFirst ? "\"" : ",\"") + std::to_string(ch) + "\":[" + std::to_string(character.reserve) + "," +
                std::to_string(character.highestLevel) + "]";
        isFirst = false;
    }
    return json + '}';
}

inline std::string writeSidecarJson(const SaveExtras& sidecar) {
    std::string json = "{\"formatVersion\":" + std::to_string(sidecar.formatVersion) + ",\"region\":\"";
    for (const char c : sidecar.region) {
        char escaped[8];
        if (c == '"' || c == '\\') {
            json += '\\';
            json += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            json += escaped;
        } else {
            json += c;
        }
    }
    json += "\"";
    if (sidecar.hasTransmog && monado::transmog::hasAnyActiveOverride(sidecar.transmog)) {
        json += ",\"transmog\":" + writeTransmogJson(sidecar.transmog);
    }
    if (sidecar.hasLoadouts && monado::loadouts::hasAnyLoadout(sidecar.loadouts)) {
        json += ",\"loadouts\":";
        json += monado::loadouts::writeLoadoutsJson(sidecar.loadouts);
    }
    if (!monado::expert_mode::isEmpty(sidecar.expertMode)) {
        json += ",\"expertMode\":" + writeExpertModeJson(sidecar.expertMode);
    }
    return json + "}\n";
}

// Reads one JSON object. Members it does not know are skipped, whatever they hold.
class SidecarParser {
public:
    explicit SidecarParser(const std::string& text) : mPos(text.data()), mEnd(text.data() + text.size()) {}

    // `out` changes only on success. The format version is required.
    bool parse(SaveExtras& out) {
        const auto resultData = std::make_unique<SaveExtras>(); // too large for the stack
        SaveExtras& result = *resultData;
        bool hasVersion = false;
        const bool ok = readObject([&](const std::string& key) {
            if (key == "formatVersion") {
                hasVersion = true;
                return readUnsigned(result.formatVersion);
            }
            if (key == "region") {
                return readString(result.region);
            }
            if (key == "transmog") {
                result.hasTransmog = true;
                return readTransmog(result.transmog);
            }
            if (key == "loadouts") {
                return readLoadouts(result.loadouts, result.hasLoadouts);
            }
            if (key == "expertMode") {
                return readExpertMode(result.expertMode);
            }
            return skipValue(0);
        });
        if (!ok || !hasVersion || !isAtEnd()) {
            return false;
        }
        out = result;
        return true;
    }

    // Only that member, in a text of its own
    bool parseTransmog(monado::transmog::ActiveState& state) { return readTransmog(state) && isAtEnd(); }
    bool parseExpertMode(monado::expert_mode::State& state) { return readExpertMode(state) && isAtEnd(); }

private:
    static const int MAX_DEPTH = 32;

    bool isAtEnd() { return peek() == '\0' && mPos == mEnd; }

    // The next character that is not white space, '\0' at the end.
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

    bool readSigned16(int16_t& out) {
        bool neg = false;
        if (peek() == '-') {
            neg = true;
            mPos++;
        }
        u32 mag = 0;
        if (!readUnsigned(mag)) {
            return false;
        }
        if (neg) {
            if (mag > 32768) {
                return false;
            }
            out = static_cast<int16_t>(-static_cast<int32_t>(mag));
        } else {
            if (mag > 32767) {
                return false;
            }
            out = static_cast<int16_t>(mag);
        }
        return true;
    }

    bool readTransmog(monado::transmog::ActiveState& state) {
        state = monado::transmog::makeEmptyActiveState();
        return readObject([&](const std::string& charKey) {
            char* end = nullptr;
            unsigned long ch = std::strtoul(charKey.c_str(), &end, 10);
            const bool validChar =
                !charKey.empty() && end == charKey.c_str() + charKey.size() && ch < monado::transmog::kMaxChars;
            if (!accept('[')) {
                return false;
            }
            int slot = 0;
            if (!accept(']')) {
                do {
                    int16_t val = monado::transmog::kUseEquipped;
                    if (!readSigned16(val)) {
                        return false;
                    }
                    if (validChar && slot < monado::transmog::kSlotCount) {
                        if (val < monado::transmog::kUseEquipped) {
                            val = monado::transmog::kUseEquipped;
                        }
                        if (slot == monado::transmog::kSlotWeapon && val == monado::transmog::kDefaultAppearance) {
                            val = monado::transmog::kUseEquipped;
                        }
                        state[ch][slot] = val;
                    }
                    slot++;
                } while (accept(','));
                if (!accept(']')) {
                    return false;
                }
            }
            return true;
        });
    }

    bool readLoadouts(monado::loadouts::ActiveState& state, bool& hasLoadouts) {
        peek();
        const char* start = mPos;
        if (!skipValue(0)) {
            return false;
        }
        if (monado::loadouts::parseLoadoutsJson(std::string(start, mPos), state)) {
            hasLoadouts = true;
        } else {
            monado::loadouts::clearState(state);
            hasLoadouts = false;
        }
        return true;
    }

    bool readExpertMode(monado::expert_mode::State& state) {
        state = {};
        return readObject([&](const std::string& charKey) {
            char* end = nullptr;
            const unsigned long ch = std::strtoul(charKey.c_str(), &end, 10);
            const bool isValid = !charKey.empty() && *end == '\0' && ch < state.size();
            u32 values[2] = {};
            if (!accept('[')) {
                return false;
            }
            if (!accept(']')) {
                size_t count = 0;
                do {
                    u32 value = 0;
                    if (!readUnsigned(value)) {
                        return false;
                    }
                    if (count < 2) {
                        values[count++] = value;
                    }
                } while (accept(','));
                if (!accept(']')) {
                    return false;
                }
            }
            if (isValid) {
                state[ch].reserve = std::min(values[0], monado::expert_mode::kMaxReserve);
                state[ch].highestLevel = static_cast<u8>(std::min<u32>(values[1], monado::expert_mode::kMaxLevel));
            }
            return true;
        });
    }

    bool readUnsigned(u32& out) {
        u64 value = 0;
        const char first = peek();
        const char* start = mPos;
        for (; mPos != mEnd && *mPos >= '0' && *mPos <= '9'; mPos++) {
            value = value * 10 + (*mPos - '0');
            if (value > 0xFFFFFFFF) {
                return false;
            }
        }
        if (mPos == start || (first == '0' && mPos - start > 1)) {
            return false;
        }
        out = static_cast<u32>(value);
        return true;
    }

    // "\u" escapes are only decoded for ASCII; others become a question mark.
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
            if (c == '\\' && !readEscape(c)) {
                return false;
            }
            out += c;
        }
        return false;
    }

    bool readEscape(char& out) {
        if (mPos == mEnd) {
            return false;
        }
        const char c = *mPos++;
        const char* const names = "\"\\/bfnrt";
        const char* const values = "\"\\/\b\f\n\r\t";
        if (const char* name = c != '\0' ? std::strchr(names, c) : nullptr) {
            out = values[name - names];
            return true;
        }
        if (c != 'u' || mEnd - mPos < 4) {
            return false;
        }
        u32 code = 0;
        for (int i = 0; i < 4; i++) {
            const char digit = *mPos++;
            code <<= 4;
            if (digit >= '0' && digit <= '9') {
                code |= digit - '0';
            } else if ((digit | 0x20) >= 'a' && (digit | 0x20) <= 'f') {
                code |= (digit | 0x20) - 'a' + 10;
            } else {
                return false;
            }
        }
        out = code < 0x80 ? static_cast<char>(code) : '?';
        return true;
    }

    bool skipValue(int depth) {
        if (depth > MAX_DEPTH) {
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
        // A number, true, false or null. Their spelling does not matter, as the value is not used.
        while (mPos != mEnd && *mPos != '\0' && std::strchr("+-.0123456789abcdefghijklmnopqrstuvwxyzE", *mPos)) {
            text += *mPos++;
        }
        return !text.empty();
    }

    const char* mPos;
    const char* mEnd;
};

inline bool parseSidecarJson(const std::string& json, SaveExtras& out) { return SidecarParser(json).parse(out); }

inline bool parseTransmogJson(const std::string& json, monado::transmog::ActiveState& out) {
    return SidecarParser(json).parseTransmog(out);
}
inline bool parseExpertModeJson(const std::string& json, monado::expert_mode::State& out) {
    return SidecarParser(json).parseExpertMode(out);
}

inline bool isSidecarEnabled() {
    const char* value = std::getenv("MONADO_SAVE_SIDECAR");
    return value == nullptr || std::strcmp(value, "0") != 0;
}

// `saveName` is the name of the save file, such as "monado01".
inline std::filesystem::path getSidecarPath(const char* saveName) {
    char home[FS_MAX_PATH];
    NANDGetHomeDir(home);
    return SaveRoot::get() / (home + 1) / (std::string(saveName) + ".mpc.json");
}

inline bool saveSidecar(const char* saveName, const SaveExtras& sidecar) {
    return writeHostFile(getSidecarPath(saveName), writeSidecarJson(sidecar));
}

// False when there is no sidecar or none that can be read; `out` keeps its values then.
inline bool loadSidecar(const std::filesystem::path& path, SaveExtras& out) {
    const size_t MAX_SIZE = 0x100000;
    const FilePtr file = openHostFile(path, false);
    if (file == nullptr) {
        return false;
    }
    std::string json(MAX_SIZE + 1, '\0');
    json.resize(std::fread(&json[0], 1, json.size(), file.get()));
    return json.size() <= MAX_SIZE && parseSidecarJson(json, out);
}

inline bool loadSidecar(const char* saveName, SaveExtras& out) { return loadSidecar(getSidecarPath(saveName), out); }

inline void removeSidecar(const char* saveName) {
    std::error_code error;
    std::filesystem::remove(getSidecarPath(saveName), error);
}

} // namespace save
} // namespace monado
