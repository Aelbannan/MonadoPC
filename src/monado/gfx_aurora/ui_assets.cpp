// See ui_assets.hpp. This file only sees Aurora's headers.

#include "ui_assets.hpp"

#include "../../../include/monado/config.hpp"
#include "../../../include/monado/disc_read.hpp"
#include "button_prompts.hpp"

#include <aurora/imgui.h>
#include <dolphin/gx.h>
#include <gfx/texture.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aurora::gx::texture {
size_t texture_source_size(u32 format, u32 width, u32 height, u32 mipCount) noexcept;
gfx::TextureHandle resolve_static_texture(const GXTexObj_& obj);
gfx::TextureHandle resolve_static_palette_texture(const GXTexObj_& obj, const GXTlutObj_& tlut);
} // namespace aurora::gx::texture

namespace monado::ui_assets {
namespace {

constexpr uint32_t kU8Magic = 0x55AA382Du;
constexpr uint32_t kTplMagic = 0x0020AF30u;
constexpr size_t kSectorSize = 2048;

// Only retain the ~22 TPLs the settings UI actually draws instead of all ~1,800 TPLs in menu.pkb.
constexpr const char* kWantedTpls[] = {
    "mf00_reg00_win03loc.tpl", "mf00_reg00_win03o.tpl",   "mf00_reg00_win03roc.tpl",
    "mf00_reg00_win03l.tpl",   "mf00_reg00_win03c.tpl",   "mf00_reg00_win03r.tpl",
    "mf00_reg00_win03luc.tpl", "mf00_reg00_win03u.tpl",   "mf00_reg00_win03ruc.tpl",
    "mf00_reg00_win01loc.tpl", "mf00_reg00_win01o.tpl",   "mf00_reg00_win01roc.tpl",
    "mf00_reg00_win01l.tpl",   "mf00_reg00_win01c.tpl",   "mf00_reg00_win01r.tpl",
    "mf00_reg00_win01luc.tpl", "mf00_reg00_win01u.tpl",   "mf00_reg00_win01ruc.tpl",
    "mf00_reg00_wintit02.tpl", "mf00_cursor01.tpl",       "mf00_com00_line01.tpl",
    "mf00_reg00_chbx.tpl",     "mf00_reg00_ch.tpl",
};

uint16_t readBE16(const uint8_t* p) {
    return static_cast<uint16_t>((uint16_t{p[0]} << 8) | uint16_t{p[1]});
}

uint32_t readBE32(const uint8_t* p) {
    return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

bool inBounds(size_t offset, size_t length, size_t total) {
    return offset <= total && length <= total - offset;
}

std::string toLower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool isPalettedFormat(uint32_t fmt) {
    return fmt == GX_TF_C4 || fmt == GX_TF_C8 || fmt == GX_TF_C14X2;
}

// Game textures resolved from Aurora's GX cache expose WGPUTextureView; guard against Null/SDLRenderer3 fallback.
bool isWebGpuImGuiBackend() {
    if (ImGui::GetCurrentContext() == nullptr) {
        return false;
    }
    const char* name = ImGui::GetIO().BackendRendererName;
    if (name == nullptr) {
        return false;
    }
    const std::string lower = toLower(name);
    return lower.find("wgpu") != std::string::npos || lower.find("webgpu") != std::string::npos;
}

struct TplEntry {
    std::vector<uint8_t> rawTpl;
    uint16_t width = 0;
    uint16_t height = 0;
    uint32_t format = 0;
    uint32_t dataOffset = 0;
    bool hasPalette = false;
    uint16_t paletteEntries = 0;
    uint32_t paletteFormat = 0;
    uint32_t paletteOffset = 0;

    GXTexObj texObj{};
    GXTlutObj tlutObj{};
    bool gxInitialized = false;
};

struct CachedPromptTexture {
    ImTextureID id = 0;
    float width = 0.0f;
    float height = 0.0f;
};

bool s_scanned = false;
std::unordered_map<std::string, TplEntry> s_tpls;
// Retain every Aurora TextureHandle ever passed to ImGui so ImGui_ImplWGPU's ImageBindGroups
// cache (keyed by WGPUTextureView pointer) never encounters a recycled pointer.
std::vector<aurora::gfx::TextureHandle> s_retainedHandles;
std::unordered_set<const void*> s_retainedSet;
std::unordered_map<std::string, CachedPromptTexture> s_promptTextures;

bool parseTplHeader(const uint8_t* data, size_t size, TplEntry& out) {
    if (size < 12 || readBE32(data) != kTplMagic) {
        return false;
    }
    const uint32_t imageCount = readBE32(data + 4);
    const size_t tableOffset = readBE32(data + 8);
    if (imageCount == 0 || !inBounds(tableOffset, 8, size)) {
        return false;
    }
    const size_t imgHeaderOff = readBE32(data + tableOffset);
    const size_t palHeaderOff = readBE32(data + tableOffset + 4);
    if (imgHeaderOff == 0 || !inBounds(imgHeaderOff, 36, size)) {
        return false;
    }
    const uint16_t height = readBE16(data + imgHeaderOff + 0);
    const uint16_t width = readBE16(data + imgHeaderOff + 2);
    const uint32_t format = readBE32(data + imgHeaderOff + 4);
    const size_t dataOff = readBE32(data + imgHeaderOff + 8);
    if (width == 0 || height == 0) {
        return false;
    }
    const size_t needed = aurora::gx::texture::texture_source_size(format, width, height, 1);
    if (needed == 0 || !inBounds(dataOff, needed, size)) {
        return false;
    }

    out.width = width;
    out.height = height;
    out.format = format;
    out.dataOffset = static_cast<uint32_t>(dataOff);
    out.hasPalette = false;

    if (isPalettedFormat(format)) {
        if (palHeaderOff == 0 || !inBounds(palHeaderOff, 12, size)) {
            return false;
        }
        const uint16_t entries = readBE16(data + palHeaderOff + 0);
        const uint32_t palFmt = readBE32(data + palHeaderOff + 4);
        const size_t palOff = readBE32(data + palHeaderOff + 8);
        if (entries == 0 || !inBounds(palOff, static_cast<size_t>(entries) * 2, size)) {
            return false;
        }
        out.hasPalette = true;
        out.paletteEntries = entries;
        out.paletteFormat = palFmt;
        out.paletteOffset = static_cast<uint32_t>(palOff);
    }
    return true;
}

void scanU8Archive(const uint8_t* base, size_t maxSize, const std::unordered_set<std::string>& wanted) {
    if (maxSize < 0x20 || readBE32(base) != kU8Magic) {
        return;
    }
    const size_t fstOffset = readBE32(base + 0x04);
    const size_t fstLength = readBE32(base + 0x08);
    const size_t dataOffset = readBE32(base + 0x0C);
    if (fstOffset < 0x20 || fstLength < 12 || !inBounds(fstOffset, fstLength, maxSize) || dataOffset > maxSize) {
        return;
    }
    const size_t entryCount = readBE32(base + fstOffset + 8);
    if (entryCount == 0 || entryCount > fstLength / 12) {
        return;
    }
    const uint8_t* fst = base + fstOffset;
    const size_t tableBytes = entryCount * 12;
    const char* strings = reinterpret_cast<const char*>(fst + tableBytes);
    const size_t stringsSize = fstLength - tableBytes;

    for (size_t i = 1; i < entryCount; ++i) {
        const uint8_t* node = fst + i * 12;
        if (node[0] != 0) {
            continue; // folder
        }
        const size_t nameOff = readBE32(node) & 0x00FFFFFFu;
        const size_t fileOff = readBE32(node + 4);
        const size_t fileSize = readBE32(node + 8);
        if (nameOff >= stringsSize || fileSize < 12 || !inBounds(fileOff, fileSize, maxSize)) {
            continue;
        }
        const char* rawName = strings + nameOff;
        if (std::memchr(rawName, '\0', stringsSize - nameOff) == nullptr) {
            continue;
        }
        const std::string lower = toLower(rawName);
        if (wanted.find(lower) == wanted.end() || s_tpls.find(lower) != s_tpls.end()) {
            continue;
        }
        TplEntry entry;
        if (!parseTplHeader(base + fileOff, fileSize, entry)) {
            continue;
        }
        entry.rawTpl.assign(base + fileOff, base + fileOff + fileSize);
        s_tpls.emplace(lower, std::move(entry));
    }
}

void initGxObjects(TplEntry& entry) {
    if (entry.gxInitialized) {
        return;
    }
    const uint8_t* pixels = entry.rawTpl.data() + entry.dataOffset;
    if (entry.hasPalette) {
        GXInitTexObjCI(&entry.texObj, const_cast<uint8_t*>(pixels), entry.width, entry.height,
                       static_cast<GXCITexFmt>(entry.format), GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT0);
        GXInitTlutObj(&entry.tlutObj, const_cast<uint8_t*>(entry.rawTpl.data() + entry.paletteOffset),
                      static_cast<GXTlutFmt>(entry.paletteFormat), entry.paletteEntries);
    } else {
        GXInitTexObj(&entry.texObj, const_cast<uint8_t*>(pixels), entry.width, entry.height,
                     static_cast<GXTexFmt>(entry.format), GX_CLAMP, GX_CLAMP, GX_FALSE);
    }
    entry.gxInitialized = true;
}

void retainHandle(const aurora::gfx::TextureHandle& handle) {
    if (!handle || !handle->sampleTextureView) {
        return;
    }
    const void* key = handle->sampleTextureView.Get();
    if (s_retainedSet.insert(key).second) {
        s_retainedHandles.push_back(handle);
    }
}

} // namespace

void ensureLoaded() {
    if (s_scanned) {
        return;
    }
    s_scanned = true;

    static constexpr const char* kMenuPkbs[] = {
        "menu/en/menu.pkb",
        "menu/jp/menu.pkb",
        "menu/de/menu.pkb",
        "menu/fr/menu.pkb",
        "menu/es/menu.pkb",
        "menu/it/menu.pkb",
    };

    std::vector<uint8_t> pkb;
    for (const char* path : kMenuPkbs) {
        if (fs::readDiscFile(path, pkb) && !pkb.empty()) {
            break;
        }
    }
    if (pkb.empty()) {
        return;
    }

    std::unordered_set<std::string> wanted;
    wanted.reserve(std::size(kWantedTpls));
    for (const char* name : kWantedTpls) {
        wanted.emplace(name);
    }

    for (size_t off = 0; off + 0x20 <= pkb.size() && s_tpls.size() < wanted.size(); off += kSectorSize) {
        if (readBE32(pkb.data() + off) == kU8Magic) {
            scanU8Archive(pkb.data() + off, pkb.size() - off, wanted);
        }
    }
}

Texture getGameTexture(const char* tplName) {
    if (tplName == nullptr || !isWebGpuImGuiBackend()) {
        return {};
    }
    ensureLoaded();
    auto it = s_tpls.find(toLower(tplName));
    if (it == s_tpls.end()) {
        return {};
    }
    TplEntry& entry = it->second;
    initGxObjects(entry);

    aurora::gfx::TextureHandle handle;
    if (entry.hasPalette) {
        handle = aurora::gx::texture::resolve_static_palette_texture(
            reinterpret_cast<const GXTexObj_&>(entry.texObj),
            reinterpret_cast<const GXTlutObj_&>(entry.tlutObj));
    } else {
        handle = aurora::gx::texture::resolve_static_texture(
            reinterpret_cast<const GXTexObj_&>(entry.texObj));
    }
    if (!handle || !handle->sampleTextureView) {
        return {};
    }
    retainHandle(handle);

    Texture out;
    out.id = reinterpret_cast<ImTextureID>(handle->sampleTextureView.Get());
    out.width = static_cast<float>(entry.width);
    out.height = static_cast<float>(entry.height);
    out.isHdReplacement = handle->isReplacement;
    return out;
}

PromptBadge getPromptBadge(PromptAction action) {
    const char* keyLabel = "";
    const char* gamepadPic = "";
    switch (action) {
    case PromptAction::PrevTab:
        keyLabel = "PgUp";
        gamepadPic = "zl";
        break;
    case PromptAction::NextTab:
        keyLabel = "PgDn";
        gamepadPic = "zr";
        break;
    case PromptAction::SwitchTab:
        keyLabel = "PgUp/PgDn";
        gamepadPic = "zl_zr";
        break;
    case PromptAction::Move:
        keyLabel = "Up/Down";
        gamepadPic = "up_down";
        break;
    case PromptAction::Change:
        keyLabel = "Left/Right";
        gamepadPic = "left_right";
        break;
    case PromptAction::Confirm:
        keyLabel = "Enter";
        gamepadPic = "b"; // bottom face button (Xbox A / PS Cross / Switch B)
        break;
    case PromptAction::Back:
        keyLabel = "Esc";
        gamepadPic = "a"; // right face button (Xbox B / PS Circle / Switch A)
        break;
    }

    const config::ButtonPrompts style = button_prompts::getDisplayStyle();
    if (style == config::ButtonPrompts::Keyboard) {
        return {{}, keyLabel};
    }

    const char* dir = style == config::ButtonPrompts::PlayStation ? "playstation/"
                      : style == config::ButtonPrompts::Switch    ? "switch/"
                                                                  : "xbox/";
    const std::string key = std::string(dir) + gamepadPic;
    auto it = s_promptTextures.find(key);
    if (it == s_promptTextures.end()) {
        const button_prompts::DecodedPicture pic = button_prompts::getPicturePixels(key.c_str());
        if (pic.rgba == nullptr || pic.width == 0 || pic.height == 0) {
            return {{}, keyLabel};
        }
        const ImTextureID id = aurora_imgui_add_texture(pic.width, pic.height, pic.rgba);
        if (id == 0) {
            return {{}, keyLabel};
        }
        it = s_promptTextures
                 .emplace(key, CachedPromptTexture{id, static_cast<float>(pic.width),
                                                   static_cast<float>(pic.height)})
                 .first;
    }

    PromptBadge out;
    out.icon.id = it->second.id;
    out.icon.width = it->second.width;
    out.icon.height = it->second.height;
    out.keyLabel = keyLabel;
    return out;
}

void shutdown() {
    s_retainedHandles.clear();
    s_retainedSet.clear();
    s_promptTextures.clear();
    s_tpls.clear();
    s_scanned = false;
}

} // namespace monado::ui_assets
