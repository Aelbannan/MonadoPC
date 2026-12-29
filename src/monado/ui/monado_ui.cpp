// See monado_ui.hpp. This file only sees Aurora's headers.
//
// The settings go through monado::config by their names in monado.ini. Whoever needs one reads it
// there; aurora_host::applySettings passes on those that Aurora and SDL have to be told.

#include "monado_ui.hpp"

#include "../../../include/monado/config.hpp"
#include "../../../include/monado/graphics_presets.hpp"
#include "../gfx_aurora/aurora_host.hpp"
#include "../gfx_aurora/input_aurora.hpp"
#include "../recording/recorder.hpp"
#include "../update/update_checker.hpp"

#include <monado_version.h>

#include <imgui.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_misc.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace host = monado::aurora_host;

namespace monado {
namespace ui {
namespace {

using Clock = std::chrono::steady_clock;

// Changes are written this long after the last one, so that dragging a slider writes once.
constexpr std::chrono::milliseconds kSaveDelay{800};
constexpr std::chrono::milliseconds kFpsWindow{1000};
constexpr std::chrono::milliseconds kFpsUpdate{250};

// The note of an update goes away by itself: without a mouse nobody could dismiss it
constexpr std::chrono::seconds kBannerTime{20};

// How long the end of a recording is shown
constexpr std::chrono::seconds kRecordingNoteTime{6};

constexpr float kTextSize = 17.0f;
constexpr float kHeadingSize = 22.0f;
constexpr float kControlWidth = 400.0f;

constexpr const char* kVersion = "MonadoPC v" MONADO_VERSION_STRING " (" MONADO_GIT_HASH ")";

// The Monado: red, and the light of its glass
constexpr ImVec4 kRed = {0.80f, 0.17f, 0.20f, 1.00f};
constexpr ImVec4 kRedHovered = {0.92f, 0.27f, 0.29f, 1.00f};
constexpr ImVec4 kCyan = {0.36f, 0.84f, 0.95f, 1.00f};
constexpr ImVec4 kDim = {0.62f, 0.68f, 0.74f, 1.00f};

ImFont* s_headingFont = nullptr;

bool s_open = false;
bool s_visible = false;
bool s_menuBarShown = false;
bool s_quit = false;
int s_firstTab = -1; // to select with the next frame
bool s_updateDismissed = false;
std::optional<Clock::time_point> s_bannerShown; // for the first time
int s_lastFrame = -1; // of ImGui
uint32_t s_recordingsEnded = 0;
std::optional<Clock::time_point> s_recordingEnded; // while that is shown

Clock::time_point s_lastChange;
bool s_saveFailed = false;
bool s_coopShown = false; // the tab, in this frame

std::deque<Clock::time_point> s_gameFrames;
Clock::time_point s_fpsUpdated;
float s_fps = 0.0f;
float s_frameMs = 0.0f;

ImVec4 withAlpha(ImVec4 color, float alpha) {
    color.w = alpha;
    return color;
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

// Changes from the settings window, until applyChanges. The game draws the rest of this frame with the old values:
// more memory for drawing is only there with the next one.
std::vector<std::function<void()>> s_changes;

void change(const char* key, const std::string& value) {
    s_changes.push_back([key = std::string(key), value] { config::change(key, value); });
    s_lastChange = Clock::now();
    s_saveFailed = false;
}

void save() {
    if (config::hasUnsavedChanges() && !s_saveFailed && !config::save()) {
        s_saveFailed = true; // until the next change, not again with every frame
        std::fprintf(stderr, "[config] cannot write '%s'\n", config::getFilePath().c_str());
    }
}

void reset() {
    s_changes.push_back(config::resetToVanilla);
    host::requestFullscreen(false);
    s_lastChange = Clock::now();
    s_saveFailed = false;
}

void changeFullscreen(bool fullscreen) {
    change("fullscreen", fullscreen ? "true" : "false");
    host::requestFullscreen(fullscreen);
}

void openUrl(const std::string& url) {
    if (!SDL_OpenURL(url.c_str())) {
        std::fprintf(stderr, "[ui] cannot open %s: %s\n", url.c_str(), SDL_GetError());
    }
}

void openDirectory(const std::string& directory) {
    if (directory.empty() || !SDL_CreateDirectory(directory.c_str())) {
        std::fprintf(stderr, "[ui] no directory to open: %s\n", SDL_GetError());
        return;
    }
    std::error_code error;
    const std::u8string path =
        std::filesystem::absolute(
            std::filesystem::path(reinterpret_cast<const char8_t*>(directory.c_str())), error)
            .generic_u8string();
    if (error || path.empty()) {
        std::fprintf(stderr, "[ui] cannot resolve %s: %s\n", directory.c_str(),
                     error.message().c_str());
        return;
    }
    // Windows paths start with the letter of the drive
    const std::string url = (path.starts_with(u8'/') ? "file://" : "file:///") +
                            std::string(path.begin(), path.end());
    // Spaces are the usual case: macOS has the files in "Application Support"
    std::string escaped;
    for (const char c : url) {
        if (c == ' ' || c == '%' || c == '#' || c == '?') {
            char code[4];
            std::snprintf(code, sizeof(code), "%%%02X", static_cast<unsigned>(c));
            escaped += code;
        } else {
            escaped += c;
        }
    }
    if (!SDL_OpenURL(escaped.c_str())) {
        std::fprintf(stderr, "[ui] cannot open %s: %s\n", directory.c_str(), SDL_GetError());
    }
}

// ---------------------------------------------------------------------------
// Rows: a name and what it does on the left, the control on the right
// ---------------------------------------------------------------------------

bool beginRows(const char* id) {
    const float width = ImGui::GetContentRegionAvail().x;
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX)) {
        return false;
    }
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthFixed,
                            std::min(kControlWidth, width * 0.5f));
    return true;
}

void endRows() { ImGui::EndTable(); }

// Leaves the cursor at the control. A changed setting has its name in color.
void row(const char* name, const char* description, bool changed) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Dummy({0.0f, 1.0f});
    if (changed) {
        ImGui::TextColored(kCyan, "%s", name);
    } else {
        ImGui::TextUnformatted(name);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("%s", description);
    ImGui::PopStyleColor();
    ImGui::Dummy({0.0f, 1.0f});
    ImGui::TableNextColumn();
    ImGui::Dummy({0.0f, 1.0f});
    ImGui::SetNextItemWidth(-1.0f);
}

void percentRow(const char* label, const char* help, const char* key, int value, int max, int min = 0,
                int vanilla = 0) {
    row(label, help, value != vanilla);
    ImGui::PushID(key);
    if (ImGui::SliderInt("##percent", &value, min, max, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
        change(key, std::to_string(value));
    }
    ImGui::PopID();
}

void toggleRow(const char* name, const char* description, const char* key, bool value,
               bool vanilla) {
    row(name, description, value != vanilla);
    ImGui::PushID(key);
    // After ### is what identifies the box: the keyboard has to find it again once it has changed
    if (ImGui::Checkbox(value ? "On###box" : "Off###box", &value)) {
        change(key, value ? "true" : "false");
    }
    ImGui::PopID();
}

struct Choice {
    const char* label;
    const char* value; // in monado.ini
};

// Buttons side by side, of which `selected` is pressed. Returns another one that the player has just pressed, or -1.
template <typename GetLabel>
int buttonsRow(int count, int selected, const GetLabel& getLabel) {
    const float spacing = 4.0f;
    const float width = (ImGui::GetContentRegionAvail().x - spacing * static_cast<float>(count - 1)) /
                        static_cast<float>(count);
    int pressed = -1;
    for (int i = 0; i < count; i++) {
        if (i > 0) {
            ImGui::SameLine(0.0f, spacing);
        }
        if (i == selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, kRed);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHovered);
        }
        if (ImGui::Button(getLabel(i), {width, 0.0f}) && i != selected) {
            pressed = i;
        }
        if (i == selected) {
            ImGui::PopStyleColor(2);
        }
    }
    return pressed;
}

// A setting as a row of buttons. The first choice is the default.
template <size_t COUNT>
void choiceRow(const char* name, const char* description, const char* key,
               const Choice (&choices)[COUNT], int selected) {
    row(name, description, selected != 0);
    ImGui::PushID(key);
    const int pressed = buttonsRow(static_cast<int>(COUNT), selected, [&](int i) { return choices[i].label; });
    if (pressed >= 0) {
        change(key, choices[pressed].value);
    }
    ImGui::PopID();
}

// Brightness, contrast and color strength that go well together. The first is the default.
constexpr struct {
    const char* label;
    int brightness, contrast, saturation;
} COLOR_PRESETS[] = {{"Default", 100, 100, 100}, {"Soft", 90, 110, 105}, {"Rich", 85, 110, 110}, {"Bold", 80, 115, 115}};

// Buttons for the presets. None is pressed when the sliders are set to something else.
void colorPresetRow(const config::PictureFinish& finish) {
    constexpr int COUNT = static_cast<int>(std::size(COLOR_PRESETS));
    int selected = -1;
    for (int i = 0; i < COUNT; i++) {
        const auto& preset = COLOR_PRESETS[i];
        if (finish.brightness == preset.brightness && finish.contrast == preset.contrast &&
            finish.saturation == preset.saturation) {
            selected = i;
        }
    }
    row("Color Preset", "Sets the three sliders below: Brightness, Contrast and Color Strength.", selected != 0);
    ImGui::PushID("color_preset");
    const int pressed = buttonsRow(COUNT, selected, [](int i) { return COLOR_PRESETS[i].label; });
    if (pressed >= 0) {
        const auto& preset = COLOR_PRESETS[pressed];
        change("picture_brightness", std::to_string(preset.brightness));
        change("picture_contrast", std::to_string(preset.contrast));
        change("picture_saturation", std::to_string(preset.saturation));
    }
    ImGui::PopID();
}

// Which choice has the value of a setting, -1 for none: monado.ini also takes numbers in between.
template <size_t COUNT>
int findChoice(const Choice (&choices)[COUNT], int value) {
    for (int i = 0; i < static_cast<int>(COUNT); i++) {
        if (std::to_string(value) == choices[i].value) {
            return i;
        }
    }
    return -1;
}

// The same as a list, for choices that are too many or too long for buttons.
template <size_t COUNT>
void listRow(const char* name, const char* description, const char* key,
             const Choice (&choices)[COUNT], int selected) {
    row(name, description, selected != 0);
    ImGui::PushID(key);
    if (ImGui::BeginCombo("##list", choices[selected].label)) {
        for (int i = 0; i < static_cast<int>(COUNT); i++) {
            if (ImGui::Selectable(choices[i].label, i == selected) && i != selected) {
                change(key, choices[i].value);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
}

void heading(const char* text) {
    ImGui::Dummy({0.0f, 2.0f});
    ImGui::PushFont(s_headingFont);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

// ---------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------

constexpr struct {
    const char* label;
    int width, height;
} kWindowSizes[] = {{"1280×720 (720p)", 1280, 720},
                    {"1920×1080 (1080p)", 1920, 1080},
                    {"2560×1440 (1440p)", 2560, 1440},
                    {"3440×1440 (21:9 UW)", 3440, 1440},
                    {"3840×2160 (4K)", 3840, 2160}};
constexpr Choice kResolutions[] = {
    {"1x (Window Size)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"}, {"Auto (Up to 4K)", "auto"}};
constexpr Choice kGrassDensities[] = {
    {"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"},
    {"5x", "5"},           {"6x", "6"}, {"7x", "7"}, {"8x", "8"}};
constexpr Choice kGrassDistances[] = {{"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"}, {"5x", "5"}};
constexpr Choice kBakedShadings[] = {
    {"Vanilla", "100"}, {"75%", "75"}, {"50%", "50"}, {"25%", "25"}, {"0%", "0"}};
// Of the current map
constexpr Choice kMapSwitch[] = {{"Auto", "auto"}, {"On", "true"}, {"Off", "false"}};
constexpr Choice kMapBakedShadings[] = {{"Auto", "auto"}, {"100%", "100"}, {"75%", "75"},
                                        {"50%", "50"},    {"25%", "25"},   {"0%", "0"}};
constexpr Choice kMapDarknesses[] = {{"Auto", "auto"}, {"0%", "0"},   {"10%", "10"}, {"20%", "20"}, {"30%", "30"},
                                     {"40%", "40"},   {"50%", "50"}, {"60%", "60"}, {"70%", "70"}};
constexpr Choice kMapCharacterDarknesses[] = {{"Auto", "auto"}, {"0%", "0"},   {"15%", "15"}, {"25%", "25"},
                                              {"35%", "35"},   {"50%", "50"}, {"60%", "60"}, {"70%", "70"}};
constexpr Choice kAmbientOcclusions[] = {
    {"Off (Vanilla)", "0"}, {"Low", "35"}, {"Medium", "60"}, {"High", "100"}};
constexpr Choice kOcclusionMethods[] = {{"Standard", "standard"}, {"GTAO", "gtao"}};
constexpr Choice kCharacterShadows[] = {{"Round (Vanilla)", "round"}, {"Real Shape", "real"}};
constexpr Choice kAnisotropicFilterings[] = {{"Off (Vanilla)", "off"}, {"8x", "8x"}, {"16x", "16x"}};
constexpr Choice kAntiAliasings[] = {{"Off (Vanilla)", "off"}, {"FXAA", "fxaa"}, {"SMAA", "smaa"}};
constexpr Choice kCharacterDistances[] = {
    {"1x (Vanilla)", "1"}, {"2x", "2"}, {"4x", "4"}, {"8x", "8"}};
constexpr Choice kMapDistances[] = {{"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}};
constexpr Choice kAspects[] = {
    {"Vanilla (16:9)", "vanilla"}, {"Auto (Window, Hor+)", "auto"},
    {"21:9 Ultrawide (Hor+)", "21:9"}, {"4:3", "4:3"}};
constexpr Choice kFpsModes[] = {
    {"30 FPS (Vanilla)", "vanilla"},
    {"Uncapped / Fast", "uncapped"},
    {"60 FPS", "60"},
    {"60 FPS Blended", "60-blended"}};
constexpr Choice kCorners[] = {{"Off", "off"},
                               {"Top-Left", "top-left"},
                               {"Top-Right", "top-right"},
                               {"Bottom-Left", "bottom-left"},
                               {"Bottom-Right", "bottom-right"}};
constexpr Choice kControllers[] = {{"Classic Controller", "classic"},
                                   {"Wii Remote + Nunchuk", "nunchuk"}};
constexpr Choice kButtonPrompts[] = {{"Original (Vanilla)", "original"},
                                     {"Automatic", "auto"},
                                     {"Xbox", "xbox"},
                                     {"PlayStation", "playstation"},
                                     {"Switch", "switch"},
                                     {"Keyboard", "keyboard"}};
constexpr Choice kRecordingHeights[] = {{"720p", "720"}, {"1080p", "1080"}, {"1440p", "1440"}};
constexpr Choice kRecordingQualities[] = {{"Normal", "normal"}, {"High", "high"}};

// monado.ini and the command line also take sizes that are not in the list.
void windowSizeRow(const config::Config& c) {
    const config::Config vanilla;
    row("Window Resolution",
        host::isFullscreen() ? "Fullscreen always has the size of the screen." : "The size of the window.",
        c.windowWidth != vanilla.windowWidth || c.windowHeight != vanilla.windowHeight);
    if (host::isFullscreen()) {
        const host::PictureSize size = host::getPictureSize();
        char text[48];
        std::snprintf(text, sizeof(text), "Fullscreen: %u×%u", size.windowWidth, size.windowHeight);
        ImGui::BeginDisabled();
        if (ImGui::BeginCombo("##resolution", text)) {
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        return;
    }
    char current[48];
    std::snprintf(current, sizeof(current), "Custom (%d×%d)", c.windowWidth, c.windowHeight);
    for (const auto& size : kWindowSizes) {
        if (size.width == c.windowWidth && size.height == c.windowHeight) {
            std::snprintf(current, sizeof(current), "%s", size.label);
        }
    }
    if (ImGui::BeginCombo("##resolution", current)) {
        for (const auto& size : kWindowSizes) {
            const bool selected = size.width == c.windowWidth && size.height == c.windowHeight;
            if (ImGui::Selectable(size.label, selected) && !selected) {
                change("resolution",
                       std::to_string(size.width) + "x" + std::to_string(size.height));
            }
        }
        ImGui::EndCombo();
    }
}

void resolutionScaleRow(const config::Config& c) {
    const host::PictureSize size = host::getPictureSize();
    char help[200];
    std::snprintf(help, sizeof(help),
                  "Draws the scene in a multiple of the window's size, and shrinks it. More looks smoother and costs "
                  "more. Now %u×%u for a window of %u×%u pixels.",
                  size.width, size.height, size.windowWidth, size.windowHeight);
    listRow("Internal Resolution", help, "resolution_scale", kResolutions,
            c.resolutionScale == config::AUTO_RESOLUTION_SCALE ? static_cast<int>(std::size(kResolutions)) - 1
                                                              : c.resolutionScale - 1);
}

void graphicsPresetRow(const config::Config& c) {
    const int selected = config::findGraphicsPreset(c);
    row(selected < 0 ? "Graphics Preset: Custom" : "Graphics Preset",
        "Sets resolution, edges, distances, shadows, lamps, bluer nights and grass at once. Colors, glow, darkness, the window and the "
        "frame rate stay as they are.",
        selected != 0);
    ImGui::PushID("graphics_preset");
    const int pressed = buttonsRow(config::GRAPHICS_PRESET_COUNT, selected, config::getGraphicsPresetName);
    if (pressed >= 0) {
        s_changes.push_back([pressed] { config::changeToGraphicsPreset(pressed); });
        s_lastChange = Clock::now();
        s_saveFailed = false;
    }
    ImGui::PopID();
}

void drawGraphics(const config::Config& c) {
    heading("Quality");
    if (beginRows("quality")) {
        graphicsPresetRow(c);
        endRows();
    }

    heading("Display");
    if (beginRows("display")) {
        windowSizeRow(c);
        resolutionScaleRow(c);
        listRow("Aspect Ratio",
                "Vanilla is 16:9 as on the Wii, with black bars in other windows. Auto and 21:9 widen "
                "the view of the scene without stretching it; menus stay 16:9 in the middle. 4:3 "
                "squeezes the picture.",
                "aspect_ratio", kAspects, static_cast<int>(c.aspectMode));
        ImGui::BeginDisabled(c.aspectMode != config::AspectMode::Auto && c.aspectMode != config::AspectMode::Ultrawide);
        toggleRow("Target in the Whole Window",
                  "With Auto or 21:9, enemies and people at the sides can be selected as well. Off, only those in the "
                  "part that the Wii shows.",
                  "wide_targeting", c.wideTargeting, false);
        ImGui::EndDisabled();

        // The window decides, since F11 and the system switch it as well
        bool fullscreen = host::isFullscreen();
        row("Fullscreen", "F11 switches at any time.", fullscreen);
        if (ImGui::Checkbox(fullscreen ? "On###fullscreen" : "Off###fullscreen", &fullscreen)) {
            changeFullscreen(fullscreen);
        }

        row("HUD Size",
            "Of the health, map, button help, arts and target displays. Split screen shows them at most at 100%.",
            c.hudScale != 100);
        int hudScale = c.hudScale;
        if (ImGui::SliderInt("##hud_scale", &hudScale, 50, 125, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            change("hud_scale", std::to_string(hudScale));
        }

        toggleRow("VSync", "Waits for the screen, against tearing. Has no effect while uncapped.",
                  "vsync", c.vsync, true);
        toggleRow("Async Shaders",
                  "New objects can show up a moment late, but do not make the game stutter. Off "
                  "waits for them, so that none is ever missing from the picture.",
                  "async_shaders", c.asyncShaders, true);
        endRows();
    }

    heading("Sharpness and Distance");
    if (beginRows("sharpness")) {
        choiceRow("Anisotropic Filtering",
                  "Keeps the ground, paths and walls sharp where they are seen at an angle.",
                  "anisotropic_filtering", kAnisotropicFilterings,
                  static_cast<int>(c.anisotropicFiltering));
        choiceRow("Anti-Aliasing",
                  "Smooths the jagged edges of the scene, those of grass and leaves too. SMAA keeps more "
                  "detail than FXAA. A higher internal resolution looks best, and goes with both.",
                  "anti_aliasing", kAntiAliasings, static_cast<int>(c.antiAliasing));
        choiceRow("Map Distance",
                  "How far away the objects of the maps are drawn, and in full detail. Characters have "
                  "their own setting.",
                  "map_distance", kMapDistances, c.mapDistance - 1);
        choiceRow("Character Distance",
                  "How far away enemies and other characters appear, and how many at once. They notice "
                  "you no sooner than on the Wii.",
                  "character_distance", kCharacterDistances,
                  findChoice(kCharacterDistances, c.characterDistance));
        endRows();
    }

    heading("Light and Shade");
    if (beginRows("shading")) {
        choiceRow("Baked Shading",
                  "The light and shade that is painted into the maps, and into the plants on them. "
                  "Less of it makes every surface more even.",
                  "baked_shading", kBakedShadings, findChoice(kBakedShadings, c.bakedShading));
        choiceRow("Ambient Occlusion", "Darkens corners, creases and the ground under things.",
                  "ambient_occlusion", kAmbientOcclusions,
                  findChoice(kAmbientOcclusions, c.ambientOcclusion));
        ImGui::BeginDisabled(c.ambientOcclusion == 0);
        choiceRow("Occlusion Method",
                  "GTAO measures how much of the sky each point sees, where Standard estimates it.",
                  "ambient_occlusion_method", kOcclusionMethods,
                  static_cast<int>(c.ambientOcclusionMethod));
        ImGui::EndDisabled();
        choiceRow("Character Shadows",
                  "Real Shape has the outline of the characters, and they also shade themselves and "
                  "each other. Those far away keep a round one.",
                  "character_shadows", kCharacterShadows, static_cast<int>(c.characterShadows));
        toggleRow("Scenery Shadows",
                  "Buildings, trees and cliffs around the party cast shadows outdoors. Real sunlight takes the "
                  "place of the painted light there.",
                  "scenery_shadows", c.sceneryShadows, false);
        ImGui::BeginDisabled(!c.sceneryShadows);
        toggleRow("Moving Sun",
                  "The light of the sun and the moon moves over the sky with the time of day, and the shadows with it. "
                  "They are long in the morning and evening. Cutscenes keep their own light.",
                  "moving_sun", c.movingSun, false);
        ImGui::EndDisabled();
        toggleRow("Better Water",
                  "Clear water with waves, foam and reflections. Replaces the game's water and that "
                  "of texture packs. Only in Colony 9 and Eryth Sea.",
                  "better_water", c.betterWater, false);
        ImGui::BeginDisabled(!c.betterWater);
        toggleRow("Full Reflections",
                  "Better Water also mirrors what is outside of the picture. Draws the scenery a second time, which "
                  "costs a lot of speed.",
                  "full_reflections", c.fullReflections, false);
        ImGui::EndDisabled();
        toggleRow("Scenery Lamps",
                  "Lamps light the ground, walls and ceilings around them, in the place of the painted light there. "
                  "Not in High Entia Tomb, Memory Space, Mechonis Core and Junks. Frontier Village also has Scenery Shadows "
                  "inside then.",
                  "scenery_lamps", c.sceneryLamps, false);
        ImGui::BeginDisabled(!c.sceneryLamps);
        toggleRow("Lamp Shadows", "Characters, posts, crates and walls cast shadows from the strongest lamp nearby.",
                  "scenery_lamp_shadows", c.sceneryLampShadows, false);
        ImGui::EndDisabled();
        percentRow("Darker Nights",
                   "Less light at night, but not from lamps. Also inside Frontier Village, which is open at the top. "
                   "With Scenery Lamps at least 60% near them on maps that are outdoors, but less in Colony 6 until it is rebuilt.",
                   "night_darkness", c.nightDarkness, config::MAX_DARKNESS);
        ImGui::BeginDisabled(!c.sceneryLamps);
        percentRow("Darkness Away from Lamps",
                   "With Scenery Lamps, how dark the scenery gets at most at night where no lamp is near. "
                   "Only on maps that are outdoors.",
                   "open_darkness", c.openDarkness, config::MAX_DARKNESS, 0, config::Config{}.openDarkness);
        percentRow("Characters Away from Lamps", "The same for characters, enemies and objects.",
                   "open_character_darkness", c.openCharacterDarkness, config::MAX_DARKNESS, 0,
                   config::Config{}.openCharacterDarkness);
        ImGui::EndDisabled();
        percentRow("Bluer Nights", "Moonlight is bluer, but as bright. Lamps keep their colors. Not on Valak Mountain, where nights are yellow.", "blue_nights", c.blueNights, 100);
        percentRow("Darker Indoors", "Less light in caves and buildings, but not from lamps. "
                   "With Scenery Lamps at least 10 to 50% on most of those maps.",
                   "indoor_darkness", c.indoorDarkness, config::MAX_DARKNESS);
        endRows();
    }

    heading("Glow and Color");
    if (beginRows("finish")) {
        const config::PictureFinish& finish = c.pictureFinish;
        percentRow("Glow", "Bloom: a soft glow around lamps, flames and other lights in dark places. None in bright daylight.", "glow", finish.glow, 100);
        percentRow("Sharpening", "Brings out fine detail, also what anti-aliasing has softened.", "sharpening",
                   finish.sharpening, 100);
        const auto levelRow = [](const char* label, const char* help, const char* key, int value) {
            percentRow(label, help, key, value, config::MAX_PICTURE_LEVEL, config::MIN_PICTURE_LEVEL, 100);
        };
        colorPresetRow(finish);
        levelRow("Brightness", "Of the scene. Black and white stay as they are.", "picture_brightness", finish.brightness);
        levelRow("Contrast", "Between the dark and the bright parts of the scene.", "picture_contrast", finish.contrast);
        levelRow("Color Strength", "Paler or stronger colors.", "picture_saturation", finish.saturation);
        toggleRow("Protect Dark Areas", "Keeps detail in shadows and at night when Brightness or Contrast darkens them.",
                  "protect_dark_areas", finish.protectDarkAreas, false);
        toggleRow("Protect Vivid Colors",
                  "Color Strength above 100% then brings out dull colors more than those that are vivid already.",
                  "protect_vivid_colors", finish.protectVividColors, false);
        endRows();
    }

    if (const int map = maps::s_current; map >= 0) {
        heading((std::string("Only on This Map: ") + maps::MAPS[map].name).c_str());
        if (beginRows("map")) {
            const int shadows = c.mapSceneryShadows[map], lamps = c.mapSceneryLamps[map],
                      baked = c.mapBakedShading[map], darkness = c.mapDarkness[map],
                      characterDarkness = c.mapCharacterDarkness[map];
            const auto toChoice = [](int value) { return value < 0 ? 0 : value > 0 ? 1 : 2; };
            ImGui::BeginDisabled(!c.sceneryShadows);
            choiceRow("Scenery Shadows Here",
                      "Auto has them only outdoors, On also indoors. For while Scenery Shadows is on above.",
                      config::getMapKey("scenery_shadows", map).c_str(), kMapSwitch,
                      toChoice(shadows));
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!c.sceneryLamps);
            choiceRow("Scenery Lamps Here",
                      "Auto has them only on the maps that they are made for. For while Scenery Lamps is on above.",
                      config::getMapKey("scenery_lamps", map).c_str(), kMapSwitch, toChoice(lamps));
            ImGui::EndDisabled();
            choiceRow("Baked Shading Here",
                      "Auto has the value above, but 0% where the map has Scenery Shadows, and "
                      "at most 0 to 50% in caves and the like where it has Scenery Lamps, depending on the map.",
                      config::getMapKey("baked_shading", map).c_str(),
                      kMapBakedShadings, baked < 0 ? 0 : findChoice(kMapBakedShadings, baked));
            choiceRow("Darkness Here",
                      "Less light outdoors at night, and all day in caves and buildings. Auto has Darker Nights "
                      "and Darker Indoors from above, but with Scenery Lamps some maps get darker by themselves. "
                      "Outdoors with Scenery Lamps this is for near lamps, see Darkness Away from Lamps.",
                      config::getMapKey("darkness", map).c_str(), kMapDarknesses,
                      darkness < 0 ? 0 : findChoice(kMapDarknesses, darkness));
            choiceRow("Character Darkness Here",
                      "The same for characters, enemies and objects only. Auto is as the scenery, but less on "
                      "some maps with Scenery Lamps, so that they stay visible. Outdoors with Scenery Lamps this is "
                      "for near lamps, see Characters Away from Lamps.",
                      config::getMapKey("character_darkness", map).c_str(), kMapCharacterDarknesses,
                      characterDarkness < 0 ? 0 : findChoice(kMapCharacterDarknesses, characterDarkness));
            endRows();
        }
    }

    heading("Characters");
    if (beginRows("characters")) {
        toggleRow("Detailed Faces",
                  "The faces that the party has in cutscenes, all the time. They have more than twice "
                  "the triangles.",
                  "detailed_faces", c.detailedFaces, false);
        toggleRow("Smooth Lighting",
                  "Lights characters, enemies and objects at each pixel, not only at the corners of "
                  "their triangles.",
                  "pixel_lighting", c.pixelLighting, false);
        toggleRow("Soft Highlights",
                  "Skin and hair keep their color in strong light, where the Wii turns them white.",
                  "soft_highlights", c.softHighlights, false);
        endRows();
    }

    heading("Frame Rate");
    if (beginRows("rate")) {
        listRow("Frame Pacing",
                "60 FPS is smoother at the same speed of the game, and reacts as fast as 30. Blended "
                "never shows a movement that then does not happen, but is a 60th of a second later. "
                "Uncapped runs as fast as the PC and its screen allow, and speeds the whole game up.",
                "fps_mode", kFpsModes, static_cast<int>(c.fpsMode));

        listRow("FPS Overlay", "The game's frame rate and frame time, in a corner.", "fps_overlay",
                kCorners, static_cast<int>(c.fpsOverlay));
        endRows();
    }

    heading("Grass");
    if (beginRows("grass")) {
        listRow("Grass Density", "More of the grass and flowers that are scattered on the ground.",
                "grass_density", kGrassDensities, c.grassDensity - 1);
        choiceRow("Grass Distance",
                  "How far away grass, bushes and flowers still grow. High values together with a high density cost the most.",
                  "grass_distance", kGrassDistances, c.grassDistance - 1);
        toggleRow("Better Grass",
                  "Gusts of wind, grass that bends around characters and grows in far away instead of fading, clumps "
                  "of different sizes with darker roots, and shadows and lamp light on the grass like on the ground. The shadows are "
                  "those of Character Shadows and Scenery Shadows.",
                  "better_grass", c.betterGrass, false);
        endRows();
    }

    heading("Textures");
    if (beginRows("textures")) {
        toggleRow("Custom Texture Packs",
                  "Replaces textures with .png and .dds files that are named as in Dolphin "
                  "(tex1_...).",
                  "texture_packs", c.texturePacks, false);
        const std::string directory = host::getTexturePackDir();
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::TextWrapped("%s", directory.empty() ? "No directory" : directory.c_str());
        if (c.texturePacks) {
            ImGui::TextWrapped("%zu textures found", host::getTexturePackSize());
        }
        ImGui::PopStyleColor();
        ImGui::BeginDisabled(directory.empty());
        if (ImGui::Button("Open Folder")) {
            openDirectory(host::getTexturePackDir());
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!c.texturePacks);
        if (ImGui::Button("Reload")) {
            host::requestTexturePackReload();
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        endRows();
    }
}

void drawAudio(const config::Config& c) {
    heading("Output");
    if (beginRows("audio")) {
        row("Master Volume", "Of everything the game plays.", c.audioVolume != 1.0f);
        int percent = static_cast<int>(std::lround(c.audioVolume * 100.0f));
        if (ImGui::SliderInt("##volume", &percent, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
            char value[16];
            std::snprintf(value, sizeof(value), "%d.%02d", percent / 100, percent % 100);
            change("audio_volume", value);
        }
        toggleRow("Mute", "Keeps the volume for later.", "audio_mute", c.audioMute, false);
        endRows();
    }
}

void drawRecordingSettings(const config::Config& c) {
    heading("Video Recording");
    if (!recording::isSupported()) {
        ImGui::TextColored(kDim, "Not available on this system yet.");
        return;
    }
    const recording::Status status = recording::getStatus();
    if (beginRows("recording")) {
        ImGui::BeginDisabled(status.state != recording::State::Idle);
        choiceRow("Video Size", "Lines of the video. Never more than the game's picture has.", "recording_height",
                  kRecordingHeights, c.recordingHeight == 720 ? 0 : c.recordingHeight == 1080 ? 1 : 2);
        choiceRow("Video Quality", "High makes files twice as large.", "recording_quality", kRecordingQualities,
                  static_cast<int>(c.recordingQuality));
        ImGui::EndDisabled();
        row("Record", "Picture and sound of the game, without this window. The volume and Mute do not change it.",
            false);
        ImGui::BeginDisabled(status.state == recording::State::Saving);
        if (ImGui::Button(status.state == recording::State::Recording ? "Stop (F9)" : "Start (F9)")) {
            host::toggleRecording();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Open Folder")) {
            openDirectory(host::getRecordingDir());
        }
        endRows();
    }
}

struct Mapping {
    const char* action;
    const char* keyboard;
    const char* gamepad;
};

// From input_aurora.cpp, and Aurora's defaults for the rest. The gamepad's buttons have the names
// of an Xbox controller.
constexpr Mapping kClassicMappings[] = {
    {"Left Stick", "W A S D", "Left Stick"},
    {"Right Stick", "I J K L", "Right Stick"},
    {"D-Pad", "Arrow Keys", "D-Pad"},
    {"A", "Z / Enter", "B"},
    {"B", "X / Backspace", "A"},
    {"X", "C", "Y"},
    {"Y", "V", "X"},
    {"L / R", "Q / E", "LT / RT"},
    {"ZL / ZR", "1 / 3", "LB / RB"},
    {"+", "Space / Tab", "Menu"},
    {"-", "Minus / Left Shift", "View"},
    {"HOME", "Escape", "-"},
};
constexpr Mapping kNunchukMappings[] = {
    {"Nunchuk Stick", "W A S D", "Left Stick"},
    {"Pointer", "Mouse", "Right Stick"},
    {"D-Pad", "Arrow Keys", "D-Pad"},
    {"A", "Space / Left Click", "A"},
    {"B", "Right Click", "RT"},
    {"C / Z", "E / Left Shift", "LB / LT"},
    {"1 / 2", "1 / 2", "X / Y"},
    {"+", "Enter", "Menu"},
    {"-", "Tab", "View"},
    {"HOME", "Escape", "-"},
    {"Shake Remote", "Middle Click", "B"},
    {"Shake Nunchuk", "Q", "RB"},
};

template <size_t COUNT>
void drawMappings(const Mapping (&mappings)[COUNT]) {
    if (!ImGui::BeginTable("mappings", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                               ImGuiTableFlags_SizingStretchSame)) {
        return;
    }
    ImGui::TableSetupColumn("Game");
    ImGui::TableSetupColumn("Keyboard & Mouse");
    ImGui::TableSetupColumn("Gamepad (Xbox names)");
    ImGui::TableHeadersRow();
    for (const Mapping& mapping : mappings) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(kCyan, "%s", mapping.action);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(mapping.keyboard);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(mapping.gamepad);
    }
    ImGui::EndTable();
}

void drawControls(const config::Config& c) {
    heading("Controller");
    if (beginRows("controller")) {
        choiceRow("Controller Mode", "What the game believes is connected.", "controller",
                  kControllers, static_cast<int>(c.controller));
        listRow("Button Prompts",
                  "Whose buttons menus and hints show. Automatic follows the device that you used last. "
                  "Screenshots in the tutorials keep the buttons of the Wii.",
                  "button_prompts", kButtonPrompts, static_cast<int>(c.buttonPrompts));
        endRows();
    }
    heading("Mapping");
    if (c.controller == config::Controller::Nunchuk) {
        drawMappings(kNunchukMappings);
    } else {
        drawMappings(kClassicMappings);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("F1 or the Home button of a gamepad: settings, F9 video, F11 fullscreen, F12 screenshot. The game "
                       "gets no input while this window is open.");
    ImGui::PopStyleColor();
}

void drawCoop(const config::Config&) {
    s_coopShown = true;
    heading("Players");
    if (beginRows("players")) {
        row("Player 1", "Steers the leader of the party.", false);
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", input_aurora::getDeviceName(0).c_str());

        row("Player 2",
            "Steers the second member of the party, once there is one, with half of the screen and a camera of their "
            "own. Menus, conversations and events fill the screen.",
            false);
        if (input_aurora::isJoining()) {
            ImGui::PushStyleColor(ImGuiCol_Text, kCyan);
            ImGui::TextWrapped("Press a button on the gamepad or keyboard for Player 2");
            ImGui::PopStyleColor();
            if (input_aurora::isJoiningRefused()) {
                ImGui::PushStyleColor(ImGuiCol_Text, kRedHovered);
                ImGui::TextWrapped("Player 1 has that one. Use another device.");
                ImGui::PopStyleColor();
            }
            if (ImGui::Button("Cancel", {-1.0f, 0.0f})) {
                input_aurora::cancelJoining();
            }
        } else if (input_aurora::hasSecondPlayer()) {
            const std::string device = input_aurora::getDeviceName(1);
            ImGui::AlignTextToFramePadding();
            if (device.empty()) {
                ImGui::TextWrapped("Not connected. The computer plays until the controller is back.");
            } else {
                ImGui::TextWrapped("%s", device.c_str());
            }
            if (ImGui::Button("Remove", {-1.0f, 0.0f})) {
                s_changes.push_back(input_aurora::removeSecondPlayer);
            }
        } else if (ImGui::Button("Add Player", {-1.0f, 0.0f})) {
            input_aurora::startJoining();
        }
        endRows();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("The game goes on when this window is closed. Player 2 joins anew after each start of the game.");
    ImGui::PopStyleColor();
}

void drawFixes(const config::Config& c) {
    heading("Bugs of the Wii Version");
    if (beginRows("fixes")) {
        toggleRow("Fix Wii cnt_atk Counter Bug",
                  "Lets some enemies counterattack, as the game's data says they should. "
                  "Counts for enemies that appear from now on.",
                  "fix_cnt_atk_bug", c.fixCntAtkBug, false);
        ImGui::SameLine();
        ImGui::TextColored(kCyan, "(?)");
        if (ImGui::BeginItemTooltip()) {
            ImGui::PushTextWrapPos(440.0f);
            ImGui::TextUnformatted(
                "The table BTL_enelist1301 stores cnt_atk, the counter rate of its enemies in "
                "percent, in 16 bits. Every other table uses 8, and that is what the game reads. "
                "On the Wii it gets the high byte, which is always 0, so these enemies never "
                "counter.\n\nOn reads all 16 bits. Off plays like the Wii version.");
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        endRows();
    }

    heading("Defaults");
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("Turns every enhancement off, in all tabs. The paths of the disc, the saves "
                       "and the texture packs stay.");
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Button, kRed);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHovered);
    if (ImGui::Button("Reset All to Vanilla Defaults")) {
        reset();
    }
    ImGui::PopStyleColor(2);
}

void drawAbout(const config::Config& c) {
    heading(kVersion);
    ImGui::TextColored(kDim, "%s", update::kReleasesPage);

    heading("Updates");
    if (!update::isSupported()) {
        ImGui::TextColored(kDim, "The Android version cannot look for updates itself.");
        if (ImGui::Button("Open Releases")) {
            openUrl(update::kReleasesPage);
        }
        return;
    }
    if (beginRows("updates")) {
        toggleRow("Check for Updates",
                  "Asks GitHub for a newer version at every start. While this is off, the game only "
                  "uses the network for the button below.",
                  "check_for_updates", c.checkForUpdates, false);

        row("Latest Version", "Nothing is downloaded or installed.", false);
        const update::Status status = update::getStatus();
        const bool checking = status.state == update::State::Checking;
        ImGui::BeginDisabled(checking);
        if (ImGui::Button("Check Now")) {
            update::checkNow();
        }
        ImGui::EndDisabled();
        if (status.state == update::State::Available) {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, kRed);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHovered);
            if (ImGui::Button("Open Release")) {
                openUrl(status.url);
            }
            ImGui::PopStyleColor(2);
        }
        switch (status.state) {
        case update::State::Idle:
            ImGui::TextColored(kDim, "Not checked yet");
            break;
        case update::State::Checking:
            ImGui::TextColored(kDim, "Checking...");
            break;
        case update::State::UpToDate:
            ImGui::TextColored(kDim, "This is the latest version");
            break;
        case update::State::Available:
            ImGui::TextColored(kCyan, "Update available: v%s", status.version.c_str());
            break;
        case update::State::NoRelease:
            ImGui::TextColored(kDim, "Nothing has been released yet");
            break;
        case update::State::Failed:
            ImGui::TextColored(kRedHovered, "Failed: %s", status.error.c_str());
            break;
        }
        endRows();
    }
}

// ---------------------------------------------------------------------------
// Windows
// ---------------------------------------------------------------------------

void drawSettings(float top) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float room = display.y - top;
    ImGui::SetNextWindowPos({display.x / 2.0f, top + room / 2.0f}, ImGuiCond_Appearing,
                            {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(920.0f, display.x - 32.0f), std::min(640.0f, room - 24.0f)},
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({560.0f, 320.0f}, {FLT_MAX, FLT_MAX});

    bool open = true;
    if (ImGui::Begin("MonadoPC Settings", &open, ImGuiWindowFlags_NoCollapse)) {
        const config::Config& c = config::get();
        const float footer = ImGui::GetFrameHeightWithSpacing() + 10.0f;
        if (ImGui::BeginTabBar("tabs")) {
            int index = 0;
            const auto tab = [&](const char* name, void (*drawTab)(const config::Config&)) {
                const bool select = index++ == s_firstTab;
                if (ImGui::BeginTabItem(name, nullptr,
                                        select ? ImGuiTabItemFlags_SetSelected : 0)) {
                    // Flattened: gamepads and keys get from the tabs into it, and from there to the footer
                    if (ImGui::BeginChild(name, {0.0f, -footer}, ImGuiChildFlags_NavFlattened)) {
                        drawTab(c);
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
            };
            tab("Graphics", &drawGraphics);
            tab("Audio", &drawAudio);
            tab("Controls", &drawControls);
            tab("Co-op", &drawCoop);
            tab("Recording", &drawRecordingSettings);
            tab("Fixes & Enhancements", &drawFixes);
            tab("About & Updates", &drawAbout);
            s_firstTab = -1;
            ImGui::EndTabBar();
        }

        ImGui::Separator();
        ImGui::AlignTextToFramePadding();
        if (s_saveFailed) {
            ImGui::TextColored(kRedHovered, "Cannot write %s",
                               config::getFilePath().empty() ? "monado.ini"
                                                             : config::getFilePath().c_str());
        } else if (config::isVanilla()) {
            ImGui::TextColored(kDim, "All settings are vanilla");
        } else {
            ImGui::TextColored(kCyan, "Playing with changed settings");
            ImGui::SameLine();
            ImGui::TextColored(kDim, "%s",
                               config::hasUnsavedChanges() ? "Saving..." : "Changes save themselves");
        }
        const float width = 96.0f;
        const float closeX = ImGui::GetWindowContentRegionMax().x - width;
        const float versionX =
            closeX - ImGui::CalcTextSize(kVersion).x - ImGui::GetStyle().ItemSpacing.x;
        ImGui::SameLine();
        if (ImGui::GetCursorPosX() <= versionX) { // a narrow window has no room for it
            ImGui::SameLine(versionX);
            ImGui::TextColored(kDim, "%s", kVersion);
        }
        ImGui::SameLine(closeX);
        if (ImGui::Button("Close", {width, 0.0f})) {
            open = false;
        }
    }
    ImGui::End();
    if (!open) {
        toggle();
    }
}

// Returns its height
float drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return 0.0f;
    }
    ImGui::TextColored(kRedHovered, "MonadoPC");
    if (ImGui::MenuItem("Settings (F1)", nullptr, s_open)) {
        toggle();
    }
    if (ImGui::BeginMenu("FPS Overlay")) {
        const int corner = static_cast<int>(config::get().fpsOverlay);
        for (int i = 0; i < static_cast<int>(std::size(kCorners)); i++) {
            if (ImGui::MenuItem(kCorners[i].label, nullptr, i == corner)) {
                change("fps_overlay", kCorners[i].value);
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Take Screenshot (F12)")) {
        host::requestScreenshot();
    }
    if (recording::isSupported()) {
        const recording::State state = recording::getStatus().state;
        if (ImGui::MenuItem(state == recording::State::Recording ? "Stop Recording (F9)" : "Record Video (F9)", nullptr,
                            false, state != recording::State::Saving)) {
            host::toggleRecording();
        }
    }
    if (ImGui::MenuItem("Quit")) {
        s_quit = true;
    }
    const float height = ImGui::GetWindowSize().y;
    ImGui::EndMainMenuBar();
    return height;
}

// With the settings, or while the mouse is at the top of the window
bool wantsMenuBar() {
    if (s_open) {
        return true;
    }
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (s_menuBarShown && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        return true;
    }
    const float reach = s_menuBarShown ? ImGui::GetFrameHeight() + 6.0f : 2.0f;
    return ImGui::IsMousePosValid() && mouse.y >= 0.0f && mouse.y <= reach && mouse.x >= 0.0f &&
           mouse.x <= ImGui::GetIO().DisplaySize.x;
}

void updateFps() {
    const Clock::time_point now = Clock::now();
    if (now - s_fpsUpdated < kFpsUpdate) {
        return;
    }
    s_fpsUpdated = now;
    while (!s_gameFrames.empty() && now - s_gameFrames.front() > kFpsWindow) {
        s_gameFrames.pop_front();
    }
    s_fps = 0.0f;
    s_frameMs = 0.0f;
    if (s_gameFrames.size() >= 2) {
        const float ms = std::chrono::duration<float, std::milli>(s_gameFrames.back() -
                                                                  s_gameFrames.front())
                             .count();
        s_frameMs = ms / static_cast<float>(s_gameFrames.size() - 1);
        s_fps = s_frameMs > 0.0f ? 1000.0f / s_frameMs : 0.0f;
    }
}

void drawFps(config::OverlayCorner corner, float top) {
    using Corner = config::OverlayCorner;
    updateFps();

    const bool right = corner == Corner::TopRight || corner == Corner::BottomRight;
    const bool bottom = corner == Corner::BottomLeft || corner == Corner::BottomRight;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float margin = 12.0f;
    ImGui::SetNextWindowPos({right ? display.x - margin : margin,
                             bottom ? display.y - margin : top + margin},
                            ImGuiCond_Always, {right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f});
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 5.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.0f, 1.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##fps", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(kCyan, "%.0f FPS", s_fps);
        ImGui::SameLine();
        ImGui::TextColored(kDim, "%.1f ms", s_frameMs);
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
}

// At the bottom, where the game shows the least. Not part of the video. False if there is nothing to tell.
bool drawRecordingNote() {
    const recording::Status status = recording::getStatus();
    if (status.ended != s_recordingsEnded) {
        s_recordingsEnded = status.ended;
        s_recordingEnded = Clock::now();
    }
    if (s_recordingEnded && Clock::now() - *s_recordingEnded >= kRecordingNoteTime) {
        s_recordingEnded.reset();
    }
    const bool idle = status.state == recording::State::Idle;
    if (idle && !s_recordingEnded) {
        return false;
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x / 2.0f, display.y - 12.0f}, ImGuiCond_Always, {0.5f, 1.0f});
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 5.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.0f, 1.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##recording", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize)) {
        if (status.state == recording::State::Recording) {
            const int seconds = static_cast<int>(status.seconds);
            ImGui::TextColored(kRedHovered, "REC");
            ImGui::SameLine();
            ImGui::Text("%d:%02d", seconds / 60, seconds % 60);
            if (status.dropped != 0) {
                ImGui::SameLine();
                ImGui::TextColored(kDim, "%u frames lost", status.dropped);
            }
        } else if (status.state == recording::State::Saving) {
            ImGui::TextUnformatted("Saving the video...");
        } else if (status.error.empty()) {
            const size_t slash = status.savedPath.find_last_of("/\\");
            ImGui::Text("Saved %s", status.savedPath.c_str() + (slash == std::string::npos ? 0 : slash + 1));
        } else {
            ImGui::TextColored(kRedHovered, "Recording failed: %s", status.error.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    return true;
}

// Not while the settings are open, which show the same. False if there is nothing to tell.
bool drawUpdateBanner(float top) {
    if (s_open || s_updateDismissed) {
        return false;
    }
    const update::Status status = update::getStatus();
    if (status.state != update::State::Available) {
        return false;
    }
    if (!s_bannerShown) {
        s_bannerShown = Clock::now();
    } else if (Clock::now() - *s_bannerShown >= kBannerTime) {
        s_updateDismissed = true;
        return false;
    }
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x / 2.0f, top + 12.0f}, ImGuiCond_Always,
                            {0.5f, 0.0f});
    ImGui::SetNextWindowBgAlpha(0.85f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14.0f, 8.0f});
    if (ImGui::Begin("##update", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kCyan, "Update available: v%s", status.version.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Open Release")) {
            openUrl(status.url);
            s_updateDismissed = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Dismiss")) {
            s_updateDismissed = true;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    return true;
}

// ---------------------------------------------------------------------------
// Style
// ---------------------------------------------------------------------------

// Every system has a font that is better to read than the one in ImGui.
std::string findFont() {
    static constexpr const char* FONTS[] = {
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "/system/fonts/Roboto-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
    };
    for (const char* font : FONTS) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(font, &info) && info.type == SDL_PATHTYPE_FILE) {
            return font;
        }
    }
    return "";
}

ImFont* addFont(const std::string& path, float pixels) {
    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    if (!path.empty()) {
        if (ImFont* font = atlas.AddFontFromFileTTF(path.c_str(), pixels)) {
            return font;
        }
    }
    ImFontConfig fallback;
    fallback.SizePixels = pixels;
    return atlas.AddFontDefault(&fallback);
}

} // namespace

void initStyle(float scale) {
    if (!(scale > 0.0f)) {
        scale = 1.0f;
    }
    ImGuiIO& io = ImGui::GetIO();
    // The windows appear in their places
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    // Drawn in the pixels of the screen, and measured in the units of the window
    const std::string font = findFont();
    io.Fonts->Clear();
    io.FontDefault = addFont(font, std::round(kTextSize * scale));
    s_headingFont = addFont(font, std::round(kHeadingSize * scale));
    io.FontGlobalScale = 1.0f / scale;

    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark(&style);
    style.WindowPadding = {18.0f, 14.0f};
    style.FramePadding = {10.0f, 6.0f};
    style.CellPadding = {8.0f, 5.0f};
    style.ItemSpacing = {10.0f, 7.0f};
    style.WindowRounding = 10.0f;
    style.ChildRounding = 8.0f;
    style.FrameRounding = 6.0f;
    style.PopupRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.TabRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.ScrollbarSize = 12.0f;
    style.GrabMinSize = 18.0f;
    style.WindowBorderSize = 1.0f;
    style.WindowTitleAlign = {0.5f, 0.5f};
    style.WindowMenuButtonPosition = ImGuiDir_None;

    ImVec4* colors = style.Colors;
    const ImVec4 surface = {0.17f, 0.20f, 0.25f, 0.95f};
    const ImVec4 surfaceHovered = {0.24f, 0.29f, 0.36f, 1.00f};
    colors[ImGuiCol_Text] = {0.95f, 0.97f, 0.98f, 1.00f};
    colors[ImGuiCol_TextDisabled] = kDim;
    colors[ImGuiCol_WindowBg] = {0.05f, 0.07f, 0.10f, 0.95f};
    colors[ImGuiCol_PopupBg] = {0.07f, 0.09f, 0.13f, 0.97f};
    colors[ImGuiCol_MenuBarBg] = {0.05f, 0.07f, 0.10f, 0.85f};
    colors[ImGuiCol_TitleBg] = {0.05f, 0.07f, 0.10f, 0.95f};
    colors[ImGuiCol_TitleBgActive] = {0.24f, 0.07f, 0.10f, 0.95f};
    colors[ImGuiCol_Border] = withAlpha(kCyan, 0.22f);
    colors[ImGuiCol_Separator] = withAlpha(kCyan, 0.22f);
    colors[ImGuiCol_FrameBg] = surface;
    colors[ImGuiCol_FrameBgHovered] = surfaceHovered;
    colors[ImGuiCol_FrameBgActive] = surfaceHovered;
    colors[ImGuiCol_Button] = surface;
    colors[ImGuiCol_ButtonHovered] = surfaceHovered;
    colors[ImGuiCol_ButtonActive] = kRedHovered;
    colors[ImGuiCol_CheckMark] = kCyan;
    colors[ImGuiCol_SliderGrab] = kCyan;
    colors[ImGuiCol_SliderGrabActive] = {0.60f, 0.93f, 1.00f, 1.00f};
    colors[ImGuiCol_Header] = withAlpha(kRed, 0.55f);
    colors[ImGuiCol_HeaderHovered] = withAlpha(kRed, 0.75f);
    colors[ImGuiCol_HeaderActive] = kRed;
    colors[ImGuiCol_Tab] = withAlpha(surface, 0.60f);
    colors[ImGuiCol_TabHovered] = kRedHovered;
    colors[ImGuiCol_TabSelected] = kRed;
    colors[ImGuiCol_TabSelectedOverline] = kCyan;
    colors[ImGuiCol_TabDimmed] = withAlpha(surface, 0.60f);
    colors[ImGuiCol_TabDimmedSelected] = kRed;
    colors[ImGuiCol_TableHeaderBg] = surface;
    colors[ImGuiCol_TableBorderLight] = withAlpha(kCyan, 0.10f);
    colors[ImGuiCol_TableBorderStrong] = withAlpha(kCyan, 0.22f);
    colors[ImGuiCol_TableRowBgAlt] = {1.00f, 1.00f, 1.00f, 0.03f};
    colors[ImGuiCol_ScrollbarBg] = {0.00f, 0.00f, 0.00f, 0.00f};
    colors[ImGuiCol_ScrollbarGrab] = surfaceHovered;
    colors[ImGuiCol_ResizeGrip] = withAlpha(kCyan, 0.15f);
    colors[ImGuiCol_ResizeGripHovered] = withAlpha(kCyan, 0.45f);
    colors[ImGuiCol_ResizeGripActive] = kCyan;
    colors[ImGuiCol_NavCursor] = kCyan;
}

void start() {
    const char* show = std::getenv("MONADO_SHOW_UI");
    if (show != nullptr && show[0] >= '1' && show[0] <= '9') {
        s_open = true;
        s_firstTab = show[0] - '1';
    }
}

void draw() {
    // Aurora has no frame for ImGui while there is nothing to present to
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetFrameCount() == s_lastFrame) {
        s_visible = false;
        return;
    }
    s_lastFrame = ImGui::GetFrameCount();

    constexpr ImGuiConfigFlags navigation =
        ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    s_menuBarShown = wantsMenuBar();
    const float top = s_menuBarShown ? drawMenuBar() : 0.0f;
    s_coopShown = false;
    if (s_open) {
        drawSettings(top);
    }
    if (!s_coopShown) {
        input_aurora::cancelJoining(); // somebody went to another tab
    }
    // Only while the settings are open: ImGui would take keys from the game. Nor while the next button is that of a
    // new player.
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = s_open && !input_aurora::isJoining() ? io.ConfigFlags | navigation : io.ConfigFlags & ~navigation;

    const config::OverlayCorner corner = config::get().fpsOverlay;
    if (corner != config::OverlayCorner::Off) {
        drawFps(corner, top);
    }
    const bool banner = drawUpdateBanner(top);
    const bool recordingNote = drawRecordingNote();
    s_visible = s_menuBarShown || s_open || banner || recordingNote || corner != config::OverlayCorner::Off;

    if (config::hasUnsavedChanges() && Clock::now() - s_lastChange >= kSaveDelay) {
        save();
    }
}

void applyChanges() {
    for (const std::function<void()>& apply : std::exchange(s_changes, {})) {
        apply();
    }
}

void shutdown() {
    applyChanges();
    save();
}

bool isOpen() { return s_open; }

void toggle() {
    s_open = !s_open;
    if (!s_open) {
        input_aurora::cancelJoining();
        save();
    }
}

bool isVisible() { return s_visible; }

bool wantsQuit() { return s_quit; }

void noteGameFrame() {
    s_gameFrames.push_back(Clock::now());
    // The display may be off, and then nobody else removes them
    while (s_gameFrames.size() > 2 && s_gameFrames.back() - s_gameFrames.front() > kFpsWindow) {
        s_gameFrames.pop_front();
    }
}

} // namespace ui
} // namespace monado
