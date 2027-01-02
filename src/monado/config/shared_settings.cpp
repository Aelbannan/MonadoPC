#include "monado/shared_settings.hpp"

#include "monado/config.hpp"
#include "monado/graphics_presets.hpp"
#include "monado/profiles.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

namespace monado {
namespace shared_settings {
namespace {

template <bool profiles::Options::*OPTION>
int readOption() {
    return profiles::getOptions().*OPTION ? 1 : 0;
}

template <bool profiles::Options::*OPTION>
void writeOption(int value) {
    if (const auto profile = profiles::getCurrent()) {
        profiles::Options options = profile->options;
        options.*OPTION = value != 0;
        profiles::setOptions(profile->id, options);
    }
}

std::vector<const char*> getPresetNames() {
    std::vector<const char*> names;
    for (int preset = 0; preset < config::GRAPHICS_PRESET_COUNT; preset++) {
        names.push_back(config::getGraphicsPresetName(preset));
    }
    return names;
}

std::vector<const char*> getPromptNames() {
    std::vector<const char*> names;
    for (const Choice& choice : kButtonPrompts) {
        names.push_back(choice.label);
    }
    return names;
}

std::vector<const char*> getArachnophobiaNames() {
    std::vector<const char*> names;
    for (const Choice& choice : kArachnophobiaModes) {
        names.push_back(choice.label);
    }
    return names;
}

std::mutex s_mutex; // for these
std::vector<int> s_values; // of the last picture that somebody wanted them for, by the place in getAll()
std::vector<std::pair<size_t, int>> s_requests;
bool s_areWanted = false;

size_t getIndex(const Setting& setting) { return static_cast<size_t>(&setting - getAll().data()); }

} // namespace

const std::vector<Setting>& getAll() {
    static const std::vector<const char*> toggle = {"Off", "On"};
    static const std::vector<Setting> settings = {
        {"graphics_preset", "Graphics Preset",
         "Sets resolution, edges, distances, shadows, lamps, bluer nights and grass at once. Colors, glow, darkness, "
         "the window and the frame rate stay as they are.",
         getPresetNames(), 0, 0, 1, 0, false, [] { return config::findGraphicsPreset(config::get()); },
         [](int value) { config::changeToGraphicsPreset(value); }},
        {"hud_scale", "HUD Size",
         "Of the health, map, button help, arts and target displays. Split screen shows them at most at 100%.", {}, 50, 125, 5,
         100, false, [] { return config::get().hudScale; },
         [](int value) { config::change("hud_scale", std::to_string(value)); }},
        {"button_prompts", "Button Prompts",
         "Whose buttons menus and hints show. Automatic follows the device that you used last. Screenshots in the tutorials "
         "keep the buttons of the Wii.",
         getPromptNames(), 0, 0, 1, 0, false, [] { return static_cast<int>(config::get().buttonPrompts); },
         [](int value) { config::change("button_prompts", kButtonPrompts[value].value); }},
        {"audio_volume", "Master Volume", "Volume of everything the game plays.", {}, 0, 100, 5, 100, false,
         [] { return static_cast<int>(std::lround(config::get().audioVolume * 100.0f)); },
         [](int value) {
             char text[16];
             std::snprintf(text, sizeof(text), "%d.%02d", value / 100, value % 100);
             config::change("audio_volume", text);
         }},
        {"audio_mute", "Mute", "Mutes all audio while keeping the volume level for later.", toggle, 0, 0, 1, 0, false,
         [] { return config::get().audioMute ? 1 : 0; },
         [](int value) { config::change("audio_mute", value != 0 ? "true" : "false"); }},
        {"arachnophobia_mode", "Arachnophobia Mode",
         "Makes Arachnos, Arachno Queens, Antols and Antol Kings less creepy. Hide Legs removes their legs; Friendly Slime "
         "replaces them with a walking slime.",
         getArachnophobiaNames(), 0, 0, 1, 0, false,
         [] { return static_cast<int>(config::get().arachnophobiaMode); },
         [](int value) { config::change("arachnophobia_mode", kArachnophobiaModes[value].value); }},
        {"quest_exp", "Keep Quest EXP in Reserve",
         "On: EXP from quests, landmarks and achievements goes into the reserve, and Expert Mode in the System menu raises "
         "levels with it. Off: it counts at once. Saved in the profile.",
         toggle, 0, 0, 1, 0, true, readOption<&profiles::Options::keepsRewards>,
         writeOption<&profiles::Options::keepsRewards>},
        {"level_cap", "Story Boss Level Cap",
         "On: nobody gets beyond the level of the next story boss. EXP beyond that goes into the reserve, for Expert Mode in "
         "the System menu after the boss. Who is above that level keeps it. Off: no limit. Saved in the profile.",
         toggle, 0, 0, 1, 0, true, readOption<&profiles::Options::hasBossLevelCap>,
         writeOption<&profiles::Options::hasBossLevelCap>},
        {"camera_lock_speed", "Lock Tracking Speed",
         "How fast the locked camera turns and tilts to follow the targeted enemy. Toggle lock with both target buttons + R3.",
         {}, 50, 200, 25, 100, true, [] { return config::get().cameraLockSpeed; },
         [](int value) { config::change("camera_lock_speed", std::to_string(value)); }},
        {"camera_lock_recenter_speed", "Lock Recenter Speed",
         "How quickly the locked camera glides back onto the targeted enemy after nudging it with the right stick.",
         {}, 50, 200, 25, 100, true, [] { return config::get().cameraLockRecenterSpeed; },
         [](int value) { config::change("camera_lock_recenter_speed", std::to_string(value)); }},
    };
    return settings;
}

const Setting& find(const char* key) {
    for (const Setting& setting : getAll()) {
        if (std::strcmp(setting.key, key) == 0) {
            return setting;
        }
    }
    std::fprintf(stderr, "[config] there is no shared setting '%s'\n", key);
    std::abort();
}

std::string format(const Setting& setting, int value) {
    if (setting.choices.empty()) {
        return std::to_string(value) + "%";
    }
    return value >= 0 && value < static_cast<int>(setting.choices.size()) ? setting.choices[value] : "Custom";
}

int getNext(const Setting& setting, int value, int direction) {
    if (setting.choices.empty()) {
        // monado.ini takes numbers in between: from those to the next step
        const int below = value - value % setting.step;
        const int next = direction > 0 ? below + setting.step : below == value ? value - setting.step : below;
        return std::clamp(next, setting.min, setting.max);
    }
    const int count = static_cast<int>(setting.choices.size());
    if (value < 0) {
        return direction > 0 ? 0 : count - 1;
    }
    return (value + direction + count) % count;
}

int getValue(const Setting& setting) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_areWanted = true;
    return s_values.empty() ? setting.vanilla : s_values[getIndex(setting)];
}

void request(const Setting& setting, int value) {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_requests.emplace_back(getIndex(setting), value);
    if (!s_values.empty()) {
        s_values[getIndex(setting)] = value;
    }
}

bool applyRequests() {
    std::vector<std::pair<size_t, int>> requests;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_requests.empty() && !s_areWanted) {
            return false; // nobody looks
        }
        requests.swap(s_requests);
    }
    for (const auto& [index, value] : requests) {
        getAll()[index].write(value);
    }
    std::vector<int> values;
    for (const Setting& setting : getAll()) {
        values.push_back(setting.read());
    }
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_requests.empty()) { // else they would seem to jump back for one picture
        s_values = std::move(values);
        s_areWanted = false;
    }
    return !requests.empty();
}

} // namespace shared_settings
} // namespace monado
