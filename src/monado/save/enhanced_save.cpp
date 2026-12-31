// See enhanced_save.hpp.

#include "enhanced_save.hpp"

#include "../util/crc32.hpp"

#include <cstring>
#include <map>
#include <vector>

namespace monado {
namespace save {
namespace enhanced {
namespace {

constexpr u32 makeName(const char (&name)[5]) {
    return static_cast<u32>(static_cast<u8>(name[0])) << 24 | static_cast<u32>(static_cast<u8>(name[1])) << 16 |
           static_cast<u32>(static_cast<u8>(name[2])) << 8 | static_cast<u32>(static_cast<u8>(name[3]));
}

constexpr u32 kMagic = makeName("RMES");
constexpr u32 kFormatVersion = 1;
constexpr u32 kPreview = makeName("PREV"), kGame = makeName("GAME");
constexpr u32 kTransmog = makeName("TMOG"), kUnlocks = makeName("UNLK"), kLoadouts = makeName("LOAD"),
              kExpertMode = makeName("EXPM"), kCameraLock = makeName("CMLK"), kGambits = makeName("GMBT"),
              kBestiary = makeName("BEST");
constexpr u32 kJsonVersion = 1;
constexpr u32 kImageVersion = 0x70002; // the newest that the game knows

constexpr size_t kPreviewSize = 0x9CA0; // CfNandSaveBlock
constexpr size_t kIdSize = 32;
constexpr size_t kHeaderSize = 16 + kIdSize;
constexpr size_t kEntrySize = 20;
constexpr size_t kMaxSections = 64;

u32 load32(const u8* in) {
    return static_cast<u32>(in[0]) << 24 | static_cast<u32>(in[1]) << 16 | static_cast<u32>(in[2]) << 8 | in[3];
}

void append32(std::string& out, u32 value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out += static_cast<char>(value >> shift);
    }
}

u32 getCrc(const std::string& data) { return crc32(reinterpret_cast<const u8*>(data.data()), data.size()); }

// The word after the magic number in both layouts of the image (CfNandSaveImage::version)
u32 getImageVersion(const u8* image) { return load32(image + 12); }

struct Section {
    u32 name, version;
    std::string data;
};

} // namespace

bool isEnhancedFile(const u8* file, size_t size) { return size >= 4 && load32(file) == kMagic; }

std::string encode(const u8* image, const SaveExtras& extras, const std::string& profileId) {
    const char* bytes = reinterpret_cast<const char*>(image);
    // 0: a damaged one, which has any number there and must not look like one of a newer game
    const u32 version = getImageVersion(image) <= kImageVersion ? getImageVersion(image) : 0;
    std::vector<Section> sections = {{kPreview, version, std::string(bytes, kPreviewSize)},
                                     {kGame, version, std::string(bytes + kPreviewSize, kImageSize - kPreviewSize)}};
    if (extras.hasTransmog) {
        sections.push_back({kTransmog, kJsonVersion, writeTransmogJson(extras.transmog)});
    }
    if (!extras.unlockedEquip.empty() || !extras.unlockedWeapons.empty()) {
        sections.push_back({kUnlocks, kJsonVersion, transmog::writeUnlocksJson(extras.unlockedEquip, extras.unlockedWeapons)});
    }
    if (extras.hasLoadouts) {
        sections.push_back({kLoadouts, kJsonVersion, loadouts::writeLoadoutsJson(extras.loadouts)});
    }
    if (!expert_mode::isEmpty(extras.expertMode)) {
        sections.push_back({kExpertMode, kJsonVersion, writeExpertModeJson(extras.expertMode)});
    }
    if (!camera_lock::isEmpty(extras.cameraLock)) {
        sections.push_back({kCameraLock, kJsonVersion, writeCameraLockJson(extras.cameraLock)});
    }
    if (!gambits::isEmpty(extras.gambits)) {
        sections.push_back({kGambits, kJsonVersion, gambits::writeGambitsJson(extras.gambits)});
    }
    if (!bestiary::isEmpty(extras.bestiary)) {
        sections.push_back({kBestiary, kJsonVersion, bestiary::writeJson(extras.bestiary)});
    }

    size_t offset = kHeaderSize + sections.size() * kEntrySize + 4;
    std::string table, data;
    for (const Section& section : sections) {
        append32(table, section.name);
        append32(table, section.version);
        append32(table, static_cast<u32>(offset + data.size()));
        append32(table, static_cast<u32>(section.data.size()));
        append32(table, getCrc(section.data));
        data += section.data;
    }

    std::string file;
    append32(file, kMagic);
    append32(file, kFormatVersion);
    append32(file, static_cast<u32>(offset + data.size()));
    append32(file, static_cast<u32>(sections.size()));
    std::string id = profileId.substr(0, kIdSize);
    id.resize(kIdSize, '\0');
    file += id + table;
    append32(file, getCrc(file));
    file += data;
    return file.size() <= kMaxFileSize ? file : "";
}

Status decode(const u8* file, size_t size, u8* image, SaveExtras* extras) {
    if (!isEnhancedFile(file, size)) {
        return Status::OtherFormat;
    }
    if (size < kHeaderSize) {
        return Status::Broken;
    }
    if (load32(file + 4) != kFormatVersion) {
        return load32(file + 4) > kFormatVersion ? Status::Newer : Status::Broken;
    }
    const size_t fileSize = load32(file + 8), count = load32(file + 12);
    const size_t begin = kHeaderSize + count * kEntrySize + 4;
    if (count > kMaxSections || fileSize > size || begin > fileSize ||
        load32(file + begin - 4) != crc32(file, begin - 4)) {
        return Status::Broken;
    }

    std::map<u32, Section> sections;
    bool isNewer = false;
    for (size_t i = 0; i < count; i++) {
        const u8* entry = file + kHeaderSize + i * kEntrySize;
        const u32 name = load32(entry), version = load32(entry + 4);
        const size_t offset = load32(entry + 8), length = load32(entry + 12);
        if (offset < begin || offset > fileSize || length > fileSize - offset ||
            crc32(file + offset, length) != load32(entry + 16) || sections.count(name) != 0) {
            return Status::Broken;
        }
        const bool isImage = name == kPreview || name == kGame;
        const bool isKnown = isImage || name == kTransmog || name == kUnlocks || name == kLoadouts ||
                             name == kExpertMode || name == kCameraLock || name == kGambits ||
                             name == kBestiary;
        isNewer = isNewer || !isKnown || version > (isImage ? kImageVersion : kJsonVersion);
        sections[name] = {name, version, std::string(reinterpret_cast<const char*>(file + offset), length)};
    }
    if (isNewer) {
        return Status::Newer;
    }
    if (sections[kPreview].data.size() != kPreviewSize || sections[kGame].data.size() != kImageSize - kPreviewSize) {
        return Status::Broken;
    }

    const auto result = std::make_unique<SaveExtras>(); // too large for the stack
    const auto read = [&](u32 name, auto parse) {
        const auto section = sections.find(name);
        return section == sections.end() || parse(section->second.data);
    };
    const bool isRead =
        read(kTransmog,
             [&](const std::string& json) { return result->hasTransmog = parseTransmogJson(json, result->transmog); }) &&
        read(kUnlocks,
             [&](const std::string& json) {
                 return transmog::parseUnlocksJson(json, result->unlockedEquip, result->unlockedWeapons);
             }) &&
        read(kLoadouts,
             [&](const std::string& json) {
                 return result->hasLoadouts = loadouts::parseLoadoutsJson(json, result->loadouts);
             }) &&
        read(kExpertMode, [&](const std::string& json) { return parseExpertModeJson(json, result->expertMode); }) &&
        read(kCameraLock, [&](const std::string& json) { return parseCameraLockJson(json, result->cameraLock); }) &&
        read(kGambits, [&](const std::string& json) { return gambits::parseGambitsJson(json, result->gambits); }) &&
        read(kBestiary, [&](const std::string& json) { return bestiary::parseJson(json, result->bestiary); });
    if (!isRead) {
        return Status::Broken;
    }

    std::memcpy(image, sections[kPreview].data.data(), kPreviewSize);
    std::memcpy(image + kPreviewSize, sections[kGame].data.data(), kImageSize - kPreviewSize);
    if (extras != nullptr) {
        *extras = std::move(*result);
    }
    return Status::Ok;
}

} // namespace enhanced
} // namespace save
} // namespace monado
