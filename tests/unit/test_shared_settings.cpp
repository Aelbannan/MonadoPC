// The settings that the F1 menu and the page of the game share (src/monado/config/shared_settings.cpp).

#include "monado/config.hpp"
#include "monado/graphics_presets.hpp"
#include "monado/profiles.hpp"
#include "monado/shared_settings.hpp"
#include "test_support.hpp"

#include <set>
#include <string>
#include <thread>

using namespace monado::shared_settings;
namespace config = monado::config;

namespace {

void testTable() {
    std::set<std::string> keys;
    for (const Setting& setting : getAll()) {
        CHECK_NOTE(keys.insert(setting.key).second, setting.key);
        CHECK_NOTE(setting.name != nullptr && setting.name[0] != '\0', setting.key);
        CHECK_NOTE(setting.help != nullptr && setting.help[0] != '\0', setting.key);
        CHECK_NOTE(&find(setting.key) == &setting, setting.key);
        CHECK_NOTE(setting.read() == setting.vanilla, setting.key); // nothing has changed yet
        CHECK_NOTE(setting.choices.empty() == (setting.max > setting.min), setting.key);
        if (setting.isOfEnhanced && !setting.choices.empty()) {
            // Choice-based Enhanced-only settings must default to their vanilla (off) choice.
            CHECK_NOTE(setting.vanilla == 0, setting.key);
        }
    }
    CHECK(static_cast<int>(find("graphics_preset").choices.size()) == config::GRAPHICS_PRESET_COUNT);
}

void testSteps() {
    const Setting& hud = find("hud_scale"); // 50 to 125 in steps of 5
    CHECK(getNext(hud, 100, 1) == 105);
    CHECK(getNext(hud, 100, -1) == 95);
    CHECK(getNext(hud, 102, 1) == 105);
    CHECK(getNext(hud, 102, -1) == 100);
    CHECK(getNext(hud, 123, 1) == 125);
    CHECK(getNext(hud, 125, 1) == 125);
    CHECK(getNext(hud, 50, -1) == 50);
    CHECK(format(hud, 95) == "95%");

    const Setting& prompts = find("button_prompts");
    const int last = static_cast<int>(prompts.choices.size()) - 1;
    CHECK(getNext(prompts, 0, 1) == 1);
    CHECK(getNext(prompts, last, 1) == 0);
    CHECK(getNext(prompts, 0, -1) == last);
    CHECK(format(prompts, last) == "Keyboard");

    const Setting& preset = find("graphics_preset");
    CHECK(format(preset, -1) == "Custom");
    CHECK(getNext(preset, -1, 1) == 0);
    CHECK(getNext(preset, -1, -1) == config::GRAPHICS_PRESET_COUNT - 1);
}

// Every value of every setting arrives in the configuration, but only on the thread of the window.
void testRequests() {
    for (const Setting& setting : getAll()) {
        if (setting.isOfEnhanced) {
            continue; // there is no profile here
        }
        const int count = setting.choices.empty() ? (setting.max - setting.min) / setting.step + 1
                                                  : static_cast<int>(setting.choices.size());
        for (int i = 0; i < count; i++) {
            const int value = setting.min + i * setting.step;
            const std::string note = std::string(setting.key) + " " + std::to_string(value);
            const int before = setting.read();
            int seen = -2;
            std::thread([&] {
                request(setting, value);
                seen = getValue(setting);
            }).join();
            CHECK_NOTE(setting.read() == before, note);
            CHECK_NOTE(i == 0 && &setting == &getAll()[0] ? true : seen == value, note); // at once, once there are values
            CHECK_NOTE(applyRequests(), note);
            CHECK_NOTE(setting.read() == value, note);
            CHECK_NOTE(getValue(setting) == value, note);
        }
    }
    CHECK(!applyRequests()); // nothing is left
}

void testChangesFromElsewhere() {
    const Setting& hud = find("hud_scale");
    CHECK(config::change("hud_scale", "77"));
    getValue(hud); // asks for it
    CHECK(!applyRequests());
    CHECK(getValue(hud) == 77);
}

void testOrder() {
    const Setting& mute = find("audio_mute");
    for (const int value : {1, 0, 1}) {
        request(mute, value);
    }
    CHECK(applyRequests());
    CHECK(config::get().audioMute);
}

void testEnhancedRequests() {
    test::TempDir directory;
    monado::profiles::open(directory.path());
    const auto enhanced = monado::profiles::create(monado::profiles::Mode::Enhanced);
    CHECK(enhanced && monado::profiles::select(enhanced->id));
    if (!enhanced) return;

    for (const Setting& setting : getAll()) {
        if (!setting.isOfEnhanced) {
            continue;
        }
        const int count = setting.choices.empty() ? (setting.max - setting.min) / setting.step + 1
                                                  : static_cast<int>(setting.choices.size());
        for (int i = 0; i < count; i++) {
            const int value = setting.min + i * setting.step;
            const std::string note = std::string(setting.key) + " " + std::to_string(value);
            request(setting, value);
            CHECK_NOTE(applyRequests(), note);
            CHECK_NOTE(setting.read() == value, note);
            CHECK_NOTE(getValue(setting) == value, note);
        }
    }
    CHECK(!applyRequests());
}

} // namespace

int main() {
    testTable();
    testSteps();
    testRequests();
    testChangesFromElsewhere();
    testOrder();
    testEnhancedRequests();
    return test::finish("test_shared_settings");
}
