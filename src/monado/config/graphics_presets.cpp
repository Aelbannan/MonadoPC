// See monado/graphics_presets.hpp.

#include "monado/graphics_presets.hpp"

namespace monado {
namespace config {
namespace {

// To change a preset, change its values here. To add a setting to the presets, add a line with its name and values as
// in monado.ini. Vanilla has to have the defaults. test_config finds names and values that do not exist.
//
// Not here: what is a matter of taste (glow, sharpening, colors, blurred backgrounds, darkness but not bluer nights, baked shading, the moving sun) or belongs to
// the player's screen and files (window, aspect ratio, frame rate, HUD size, texture packs).
constexpr const char* PRESET_NAMES[GRAPHICS_PRESET_COUNT] = {"Vanilla", "Medium", "High", "Ultra"};
constexpr struct {
    const char* key;
    const char* values[GRAPHICS_PRESET_COUNT];
} PRESET_SETTINGS[] = {
    // clang-format off
    //                            Vanilla     Medium      High        Ultra
    {"resolution_scale",         {"1",        "1",        "1",        "auto"}},
    {"anti_aliasing",            {"off",      "fxaa",     "smaa",     "smaa"}},
    {"anisotropic_filtering",    {"off",      "8x",       "16x",      "16x"}},
    {"ambient_occlusion",        {"0",        "0",        "60",       "100"}},
    {"ambient_occlusion_method", {"standard", "standard", "standard", "gtao"}},
    {"painted_distance",         {"0",        "0",        "100",      "100"}},
    {"soft_sunsets",             {"false",    "false",    "true",     "true"}},
    {"character_shadows",        {"round",    "real",     "real",     "real"}},
    {"scenery_shadows",          {"false",    "true",     "true",     "true"}},
    {"scenery_lamps",            {"false",    "true",     "true",     "true"}},
    {"scenery_lamp_shadows",     {"false",    "true",     "true",     "true"}},
    {"blue_nights",              {"0",        "50",       "50",       "50"}},
    {"pixel_lighting",           {"false",    "true",     "true",     "true"}},
    {"scenery_pixel_lighting",   {"false",    "false",    "true",     "true"}},
    {"surface_relief",           {"0",        "0",        "100",      "100"}},
    {"metal_shine",              {"0",        "0",        "0",        "100"}},
    {"energy_lines",             {"0",        "0",        "100",      "100"}},
    {"soft_highlights",          {"false",    "true",     "true",     "true"}},
    {"detailed_faces",           {"false",    "false",    "true",     "true"}},
    {"smooth_models",            {"false",    "false",    "true",     "true"}},
    {"map_distance",             {"1",        "1",        "2",        "3"}},
    {"character_distance",       {"1",        "1",        "2",        "4"}},
    {"grass_density",            {"1",        "1",        "2",        "4"}},
    {"grass_distance",           {"1",        "1",        "2",        "5"}},
    {"better_grass",             {"false",    "false",    "true",     "true"}},
    {"soft_far_grass",           {"0",        "0",        "70",       "70"}},
    {"better_water",             {"false",    "false",    "true",     "true"}},
    {"full_reflections",         {"false",    "false",    "false",    "true"}},
    // clang-format on
};

} // namespace

const char* getGraphicsPresetName(int preset) {
    return PRESET_NAMES[preset];
}

bool applyGraphicsPreset(Config& config, int preset) {
    bool isValid = true;
    for (const auto& setting : PRESET_SETTINGS) {
        isValid &= applySetting(config, setting.key, setting.values[preset]);
    }
    return isValid;
}

int findGraphicsPreset(const Config& config) {
    const std::string current = toIni(config);
    for (int i = 0; i < GRAPHICS_PRESET_COUNT; i++) {
        Config preset = config;
        applyGraphicsPreset(preset, i);
        if (toIni(preset) == current) {
            return i;
        }
    }
    return -1;
}

bool changeToGraphicsPreset(int preset) {
    bool isValid = true;
    for (const auto& setting : PRESET_SETTINGS) {
        isValid &= change(setting.key, setting.values[preset]);
    }
    return isValid;
}

} // namespace config
} // namespace monado
