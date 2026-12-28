#pragma once

// The pictures of buttons in the game's menus and hints: those of the player's device in the place of the
// Wii's, by the setting button_prompts. They replace the game's textures, as a texture pack does, and
// win over one.

#include <cstdint>
#include <span>

union SDL_Event;

namespace monado::button_prompts {

// Remembers which device was used last.
void noteEvent(const SDL_Event& event);
// Once a frame, after the events. Exchanges the pictures if the setting or the device has changed.
void update();

// A file of assets/button_prompts, in a source file that the build makes.
struct Picture {
    const char* name; // such as "xbox/a"
    std::span<const uint8_t> png;
};
std::span<const Picture> getPictures();

} // namespace monado::button_prompts
