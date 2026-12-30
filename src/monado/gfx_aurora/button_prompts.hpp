#pragma once

// The pictures of buttons in the game's menus and hints: those of the player's device in the place of the
// Wii's, by the setting button_prompts. They replace the game's textures, as a texture pack does, and
// win over one.

#include <cstdint>
#include <span>

#include "../../../include/monado/config.hpp"

union SDL_Event;

namespace monado::button_prompts {

// Remembers which device was used last.
void noteEvent(const SDL_Event& event);
// Once a frame, after the events. Exchanges the pictures if the setting or the device has changed.
void update();
// The game draws for player 0 or 1 from now on, who can have another device than the other one.
void useOf(int player);
// Which prompt style the UI should display (pure read; resolves Original/Automatic to the active device without side effects).
config::ButtonPrompts getDisplayStyle();

// A file of assets/button_prompts, in a source file that the build makes.
struct Picture {
    const char* name; // such as "xbox/a"
    std::span<const uint8_t> png;
};
std::span<const Picture> getPictures();

struct DecodedPicture {
    const uint8_t* rgba = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
};
// Returns cached RGBA8 pixels for a picture in the active prompt directory (e.g. "xbox/a").
DecodedPicture getPicturePixels(const char* name);

} // namespace monado::button_prompts
