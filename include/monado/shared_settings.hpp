#pragma once

// The settings that are in both the F1 menu and the game's own menu (CMenuEnhancements): their names, texts and choices.
//
// The page of the game runs on its own thread, but only the thread of the window may change settings (config.hpp). So it
// asks for a change, which takes effect before the next picture.

#include <string>
#include <vector>

namespace monado {
namespace shared_settings {

struct Choice {
    const char* label;
    const char* value; // in monado.ini
};

inline constexpr Choice kButtonPrompts[] = {{"Original (Vanilla)", "original"}, {"Automatic", "auto"}, {"Xbox", "xbox"},
                                            {"PlayStation", "playstation"},     {"Switch", "switch"},  {"Keyboard", "keyboard"}};

inline constexpr Choice kArachnophobiaModes[] = {
    {"Off", "off"}, {"Hide Legs", "hide_legs"}, {"Friendly Slime", "friendly_slime"}};

struct Setting {
    const char* key; // in monado.ini, or in the file of the profile
    const char* name;
    const char* help;
    std::vector<const char*> choices; // the value is a place in here, or -1 for none of them. Empty: it is in percent
    int min, max, step;
    int vanilla;
    bool isOfEnhanced; // only an Enhanced profile has it
    int (*read)(); // both only on the thread of the window
    void (*write)(int value);
};

const std::vector<Setting>& getAll();
const Setting& find(const char* key); // has to be one of them

std::string format(const Setting& setting, int value);
// The one before (-1) or after it (1). Choices go around, and percentages stop at their ends.
int getNext(const Setting& setting, int value, int direction);

// Any thread. The value of the last picture, or one that was asked for since.
int getValue(const Setting& setting);
void request(const Setting& setting, int value);

// Before each picture, on the thread of the window. Whether something has changed.
bool applyRequests();

} // namespace shared_settings
} // namespace monado
