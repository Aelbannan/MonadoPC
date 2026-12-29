// See button_prompts.hpp. This file only sees Aurora's headers.

#include "button_prompts.hpp"
#include "../../../include/monado/button_prompts.hpp"
#include "../../../include/monado/config.hpp"
#include "../ui/monado_ui.hpp"
#include "aurora_host.hpp"
#include "input_aurora.hpp"

#include <aurora/input.hpp>
#include <aurora/pad.hpp>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>

// After dolphin/gx.h, whose types it uses
#include <aurora/texture.hpp>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include <map>
#include <vector>

namespace monado::button_prompts {
namespace {

using config::ButtonPrompts;

struct Replacement {
    const char* texture; // of the game, named as in a texture pack
    const char* picture;
    const char* nunchukPicture = nullptr; // if another button stands for it in that mode
};

// The textures are mf00_com00_btn* and mf71_btl90_chn_btn* in the game's files, the same in all languages.
constexpr Replacement kReplacements[] = {
    // Of the Classic Controller
    {"tex1_24x24_1125086451759c93_1311e3cb34e288b7_8.png", "a"},
    {"tex1_24x24_5a37fc809a7e1d85_785ccb70238610d2_8.png", "b"},
    {"tex1_24x24_f8c617a7a734ba29_00b554951c55d86a_8.png", "x"},
    {"tex1_24x24_6fbfcb4c349a4b95_785ccb70238610d2_8.png", "y"},
    {"tex1_32x18_c7b481c2d1e81d16_67c4cfeccd2cdeea_8.png", "l"},
    {"tex1_32x18_9eb9891719d18333_042eff082bced8db_8.png", "r"},
    {"tex1_54x18_6994d17138d1613a_aab8496df469a933_8.png", "l_r"},
    {"tex1_28x24_417ef54a503f54f9_22989a9c3863edd7_8.png", "zl"},
    {"tex1_28x24_ddadb128a0a7918b_09f8b14806140121_8.png", "zr"},
    {"tex1_44x20_1f19a1ba0bfc99bf_353d08e531089d2b_8.png", "zl_zr"},
    {"tex1_28x28_56f8ff971ea7d7a0_c4bae9e15afcec19_8.png", "lstick"},
    {"tex1_28x28_1a6c89e2c8205fd8_5b4593ba03a25069_8.png", "rstick"},
    {"tex1_30x24_822f8b2b31de83f9_d8ba6976f8808940_8.png", "talk"},
    {"tex1_34x40_73ee2ba4f26723ef_a9e575e5a5704172_9.png", "chain"},
    {"tex1_52x52_b04cb8f9ac341300_1.png", "chain_glow"},
    // Of the Wii Remote and the Nunchuk
    {"tex1_24x24_7215ce9ae7f5eacb_00b554951c55d86a_8.png", "wii_a"},
    {"tex1_22x26_864c471edc0eee9f_389ffd41e3ae8c01_8.png", "wii_b"},
    {"tex1_24x24_2d4f9473cd327457_7be8cd7427fab4fd_8.png", "c"},
    {"tex1_26x22_df821d9c02a491f5_420d65c48ecde496_8.png", "z"},
    {"tex1_22x22_5ea4533a60599f73_0bbf4105209a2d96_8.png", "1"},
    {"tex1_22x22_52d93048d9411d7d_e7ad5878be0e6ad3_8.png", "2"},
    {"tex1_28x28_cd3a9305768df0c7_999d3f90c2b0ff72_8.png", "stick"},
    {"tex1_28x28_310bfd5b4a67dbb0_c7e7262c541143ec_9.png", "stick_up_down"},
    {"tex1_28x28_ac1ca0ff2eb1021b_fe33d5812ea4da10_9.png", "stick_left_right"},
    {"tex1_28x28_a48f59b3b4dd6d06_9dd1a82fd1042152_9.png", "stick_left"},
    {"tex1_28x28_5de2ab852737eb02_cd525bc7ff1f734b_9.png", "stick_right"},
    {"tex1_30x24_bf15dce7855cf0c5_a3c46060cd805e3c_8.png", "wii_talk"},
    {"tex1_34x40_7a04a77496067203_f66ec95cb1742f97_9.png", "wii_chain"},
    {"tex1_52x52_24fad72f66445572_1.png", "wii_chain_glow"},
    // Of both
    {"tex1_22x22_fc5ffac1d9f9dec6_b991a79c61945ef7_8.png", "plus", "wii_plus"},
    {"tex1_22x22_9c957911eabd88c6_bef2ef23599145b9_8.png", "minus", "wii_minus"},
    {"tex1_30x30_fbad1393f656bd42_84839a9dd3820971_8.png", "dpad"},
    {"tex1_28x28_165e2fc371c6d62d_b2f33f134600dfd4_9.png", "up_down"},
    {"tex1_28x28_618abbc81ab3f424_823a0e57973ae51f_9.png", "left_right"},
    {"tex1_28x28_c479c0216bdacb76_d018d23b220b3200_9.png", "up"},
    {"tex1_28x28_4253f7a8d7af1546_3ebadba04ac9525b_9.png", "down"},
    {"tex1_28x28_7410fe89fe2fd7be_4e66e00c5f401f76_9.png", "left"},
    {"tex1_28x28_4e309c0686c66d11_346420438ad18336_9.png", "right"},
};

constexpr int kPriority = 1; // texture packs have 0
constexpr int kStickThreshold = 16000; // of 32767, well above the drift of a worn stick

bool s_isKeyboardLast = false; // the device used last, if there is a gamepad too
ButtonPrompts s_shown = ButtonPrompts::Original;
ButtonPrompts s_shownSecond = ButtonPrompts::Original; // to the second player
bool s_shownNunchuk = false;
int s_viewer = 0; // the player for whom the game draws now
bool s_isVariantUsed = false;
aurora::texture::ReplacementGroup s_registered;

// Of player 0 or 1; 0 without one.
SDL_JoystickID getGamepad(int player = 0) {
    const aurora::input::SourceId source = aurora::pad::port_controller(player);
    return source != 0 ? aurora::input::gamepad_for_source(source) : 0;
}

ButtonPrompts getButtonsOf(SDL_JoystickID gamepad) {
    switch (SDL_GetGamepadTypeForID(gamepad)) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return ButtonPrompts::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return ButtonPrompts::Switch;
    default:
        return ButtonPrompts::Xbox;
    }
}

ButtonPrompts getWanted() {
    const ButtonPrompts setting = config::get().buttonPrompts;
    if (setting != ButtonPrompts::Automatic) {
        return setting;
    }
    if (input_aurora::getOverriddenDevice(0) != ButtonPrompts::Automatic) {
        return input_aurora::getOverriddenDevice(0);
    }
    const SDL_JoystickID gamepad = getGamepad();
    if (gamepad == 0) {
        s_isKeyboardLast = false; // a gamepad that is plugged in later counts at once
        return ButtonPrompts::Keyboard;
    }
    if (input_aurora::isKeyboardLent()) {
        s_isKeyboardLast = false;
    }
    return s_isKeyboardLast ? ButtonPrompts::Keyboard : getButtonsOf(gamepad);
}

ButtonPrompts getWantedOfSecond(ButtonPrompts first) {
    if (config::get().buttonPrompts != ButtonPrompts::Automatic) {
        return first;
    }
    if (input_aurora::getOverriddenDevice(1) != ButtonPrompts::Automatic) {
        return input_aurora::getOverriddenDevice(1);
    }
    if (input_aurora::isKeyboardLent()) {
        return ButtonPrompts::Keyboard;
    }
    const SDL_JoystickID gamepad = getGamepad(1);
    return gamepad != 0 ? getButtonsOf(gamepad) : first;
}

const char* getDirectory(ButtonPrompts buttons) {
    return buttons == ButtonPrompts::Xbox          ? "xbox/"
           : buttons == ButtonPrompts::PlayStation ? "playstation/"
           : buttons == ButtonPrompts::Switch      ? "switch/"
           : buttons == ButtonPrompts::Keyboard    ? "keyboard/"
                                                   : nullptr;
}

const Picture* findPicture(const std::string& name) {
    const std::span<const Picture> pictures = getPictures();
    const auto found = std::find_if(pictures.begin(), pictures.end(),
                                    [&](const Picture& picture) { return name == picture.name; });
    return found != pictures.end() ? &*found : nullptr;
}

struct Pixels {
    std::vector<uint8_t> rgba;
    uint32_t width = 0;
    uint32_t height = 0;
};

// Decoded here and kept, because Aurora would show the game's texture until it has decoded a file.
const Pixels& getPixels(const Picture& picture) {
    static std::map<const Picture*, Pixels> s_pixels;
    const auto [entry, isNew] = s_pixels.try_emplace(&picture);
    Pixels& pixels = entry->second;
    if (!isNew) {
        return pixels;
    }
    SDL_Surface* file = SDL_LoadPNG_IO(SDL_IOFromConstMem(picture.png.data(), picture.png.size()), true);
    SDL_Surface* image = file != nullptr ? SDL_ConvertSurface(file, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (image != nullptr) {
        pixels.width = static_cast<uint32_t>(image->w);
        pixels.height = static_cast<uint32_t>(image->h);
        const size_t rowSize = pixels.width * size_t{4};
        pixels.rgba.resize(rowSize * pixels.height);
        for (uint32_t y = 0; y < pixels.height; y++) {
            std::memcpy(pixels.rgba.data() + y * rowSize,
                        static_cast<const uint8_t*>(image->pixels) + y * static_cast<size_t>(image->pitch), rowSize);
        }
    } else {
        std::fprintf(stderr, "[prompts] cannot read %s: %s\n", picture.name, SDL_GetError());
    }
    SDL_DestroySurface(image);
    SDL_DestroySurface(file);
    return pixels;
}

// What the game draws from now on is for this player.
void applyVariant() {
    const bool isWanted = s_viewer == 1 && s_shownSecond != s_shown;
    if (isWanted != s_isVariantUsed) {
        s_isVariantUsed = isWanted;
        AuroraSetTextureVariant(isWanted ? 1 : 0);
    }
}

aurora::texture::RawTextureReplacement getRaw(const char* directory, const Replacement& replacement, bool nunchuk) {
    const bool isOther = nunchuk && replacement.nunchukPicture != nullptr;
    const std::string name = std::string(directory) + (isOther ? replacement.nunchukPicture : replacement.picture);
    const Picture* picture = findPicture(name);
    if (picture == nullptr) {
        std::fprintf(stderr, "[prompts] no picture %s\n", name.c_str());
        return {};
    }
    const Pixels& pixels = getPixels(*picture);
    return {.bytes = pixels.rgba, .width = pixels.width, .height = pixels.height,
            .gxFormat = GX_TF_RGBA8_PC, .label = picture->name};
}

// The pictures of the second player are a variant of those of the first one.
void show(ButtonPrompts buttons, ButtonPrompts second, bool nunchuk) {
    aurora::texture::unregister_replacements(s_registered);
    s_registered = {};
    gButtonsReplaced = buttons != ButtonPrompts::Original;
    const char* directory = getDirectory(buttons);
    if (directory == nullptr) {
        return;
    }
    for (const Replacement& replacement : kReplacements) {
        const auto key = aurora::texture::parse_replacement_filename(replacement.texture);
        const aurora::texture::RawTextureReplacement raw = getRaw(directory, replacement, nunchuk);
        if (!key || raw.bytes.empty()) {
            continue;
        }
        s_registered.registrations.push_back(
            aurora::texture::register_replacement(*key, raw, {.priority = kPriority}));
        if (second != buttons) {
            aurora::texture::register_replacement_variant(s_registered.registrations.back(), 1,
                                                          getRaw(getDirectory(second), replacement, nunchuk));
        }
    }
}

} // namespace

void noteEvent(const SDL_Event& event) {
    if (input_aurora::isJoining() || input_aurora::isJoiningButtonHeld()) {
        return;
    }
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
        if (!event.key.repeat &&
            (ui::isOpen() ? !aurora_host::isHostHotkey(event.key.scancode)
                          : input_aurora::isFirstPlayersKey(event.key.scancode))) {
            s_isKeyboardLast = true;
        }
        return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        // The Classic Controller has nothing on the mouse
        if (config::get().controller == config::Controller::Nunchuk) {
            s_isKeyboardLast = true;
        }
        return;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (event.gbutton.which == getGamepad()) {
            s_isKeyboardLast = false;
        }
        return;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(static_cast<int>(event.gaxis.value)) > kStickThreshold && event.gaxis.which == getGamepad()) {
            s_isKeyboardLast = false;
        }
        return;
    default:
        return;
    }
}

config::ButtonPrompts getDisplayStyle() {
    if (s_shown != ButtonPrompts::Original && s_shown != ButtonPrompts::Automatic) {
        return s_shown;
    }
    const SDL_JoystickID gamepad = getGamepad();
    if (gamepad == 0) {
        return ButtonPrompts::Keyboard;
    }
    return s_isKeyboardLast && !input_aurora::isKeyboardLent() ? ButtonPrompts::Keyboard : getButtonsOf(gamepad);
}

DecodedPicture getPicturePixels(const char* name) {
    if (name == nullptr) {
        return {};
    }
    const Picture* picture = findPicture(name);
    if (picture == nullptr) {
        return {};
    }
    const Pixels& pixels = getPixels(*picture);
    if (pixels.rgba.empty()) {
        return {};
    }
    return {pixels.rgba.data(), pixels.width, pixels.height};
}

void useOf(int player) {
    s_viewer = player;
    applyVariant();
}

void update() {
    const ButtonPrompts wanted = getWanted();
    const ButtonPrompts second = getWantedOfSecond(wanted);
    const bool nunchuk = config::get().controller == config::Controller::Nunchuk;
    if (wanted != s_shown || second != s_shownSecond || nunchuk != s_shownNunchuk) {
        s_shown = wanted;
        s_shownSecond = second;
        s_shownNunchuk = nunchuk;
        show(wanted, second, nunchuk);
        applyVariant();
    }
}

} // namespace monado::button_prompts
