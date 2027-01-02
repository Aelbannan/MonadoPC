// See monado/config.hpp.

#include "monado/config.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace monado {
namespace config {
namespace {

namespace stdfs = std::filesystem;

// Environment variables, by the setting they override.
constexpr struct {
    const char* variable;
    const char* key;
} ENVIRONMENT[] = {
    {"MONADO_DISC_PATH", "disc"},
    {"MONADO_SAVE_DIR", "save_dir"},
    {"MONADO_RESOLUTION", "resolution"},
    {"MONADO_RES_SCALE", "resolution_scale"},
    {"MONADO_ASPECT_RATIO", "aspect_ratio"},
    {"MONADO_WIDE_TARGETING", "wide_targeting"},
    {"MONADO_ARACHNOPHOBIA_MODE", "arachnophobia_mode"},
    {"MONADO_FULLSCREEN", "fullscreen"},
    {"MONADO_VSYNC", "vsync"},
    {"MONADO_FPS_MODE", "fps_mode"},
    {"MONADO_FPS_OVERLAY", "fps_overlay"},
    {"MONADO_TIMING_OVERLAY", "timing_overlay"},
    {"MONADO_ASYNC_SHADERS", "async_shaders"},
    {"MONADO_FAST_LOADING", "fast_loading"},
    {"MONADO_BAKED_SHADING", "baked_shading"},
    {"MONADO_AMBIENT_OCCLUSION", "ambient_occlusion"},
    {"MONADO_AMBIENT_OCCLUSION_METHOD", "ambient_occlusion_method"},
    {"MONADO_PAINTED_DISTANCE", "painted_distance"},
    {"MONADO_HAZE_DISTANCE", "haze_distance"},
    {"MONADO_SOFT_SUNSETS", "soft_sunsets"},
    {"MONADO_BACKGROUND_BLUR", "background_blur"},
    {"MONADO_CHARACTER_SHADOWS", "character_shadows"},
    {"MONADO_SCENERY_SHADOWS", "scenery_shadows"},
    {"MONADO_MOVING_SUN", "moving_sun"},
    {"MONADO_BETTER_WATER", "better_water"},
    {"MONADO_FULL_REFLECTIONS", "full_reflections"},
    {"MONADO_SCENERY_LAMPS", "scenery_lamps"},
    {"MONADO_SCENERY_LAMP_SHADOWS", "scenery_lamp_shadows"},
    {"MONADO_NIGHT_DARKNESS", "night_darkness"},
    {"MONADO_INDOOR_DARKNESS", "indoor_darkness"},
    {"MONADO_OPEN_DARKNESS", "open_darkness"},
    {"MONADO_OPEN_CHARACTER_DARKNESS", "open_character_darkness"},
    {"MONADO_BLUE_NIGHTS", "blue_nights"},
    {"MONADO_SURFACE_RELIEF", "surface_relief"},
    {"MONADO_METAL_SHINE", "metal_shine"},
    {"MONADO_ENERGY_LINES", "energy_lines"},
    {"MONADO_GLOW", "glow"},
    {"MONADO_SHARPENING", "sharpening"},
    {"MONADO_PICTURE_BRIGHTNESS", "picture_brightness"},
    {"MONADO_PICTURE_CONTRAST", "picture_contrast"},
    {"MONADO_PICTURE_SATURATION", "picture_saturation"},
    {"MONADO_PROTECT_DARK_AREAS", "protect_dark_areas"},
    {"MONADO_PROTECT_VIVID_COLORS", "protect_vivid_colors"},
    {"MONADO_DETAILED_FACES", "detailed_faces"},
    {"MONADO_SMOOTH_MODELS", "smooth_models"},
    {"MONADO_PIXEL_LIGHTING", "pixel_lighting"},
    {"MONADO_SCENERY_PIXEL_LIGHTING", "scenery_pixel_lighting"},
    {"MONADO_SOFT_HIGHLIGHTS", "soft_highlights"},
    {"MONADO_ANISOTROPIC_FILTERING", "anisotropic_filtering"},
    {"MONADO_ANTI_ALIASING", "anti_aliasing"},
    {"MONADO_MAP_DISTANCE", "map_distance"},
    {"MONADO_CHARACTER_DISTANCE", "character_distance"},
    {"MONADO_TEXTURE_PACKS", "texture_packs"},
    {"MONADO_TEXTURE_PACK_DIR", "texture_pack_dir"},
    {"MONADO_GRASS_DENSITY", "grass_density"},
    {"MONADO_GRASS_DISTANCE", "grass_distance"},
    {"MONADO_BETTER_GRASS", "better_grass"},
    {"MONADO_SOFT_FAR_GRASS", "soft_far_grass"},
    {"MONADO_CONTROLLER", "controller"},
    {"MONADO_SECOND_PLAYER", "second_player"},
    {"MONADO_BUTTON_PROMPTS", "button_prompts"},
    {"MONADO_HUD_SCALE", "hud_scale"},
    {"MONADO_CAMERA_LOCK_SPEED", "camera_lock_speed"},
    {"MONADO_CAMERA_LOCK_RECENTER_SPEED", "camera_lock_recenter_speed"},
    {"MONADO_DIAMOND_ARTS", "diamond_arts"},
    {"MONADO_DIAMOND_ARTS_PROMPTS", "diamond_arts_prompts"},
    {"MONADO_CHANCE_ART_MARKERS", "chance_art_markers"},
    {"MONADO_DETAILED_STATUS_ICONS", "detailed_status_icons"},
    {"MONADO_TOP_ENEMY_NAMEPLATE", "top_enemy_nameplate"},
    {"MONADO_AUDIO_VOLUME", "audio_volume"},
    {"MONADO_AUDIO_MUTE", "audio_mute"},
    {"MONADO_CHECK_FOR_UPDATES", "check_for_updates"},
    {"MONADO_PROCEDURAL_CAVE", "procedural_cave"},
    {"MONADO_PROCEDURAL_CAVE_SEED", "procedural_cave_seed"},
};

// Options with a value.
constexpr struct {
    const char* option;
    const char* key;
} VALUE_OPTIONS[] = {
    {"--disc", "disc"},
    {"--save-dir", "save_dir"},
    {"--resolution", "resolution"},
    {"--width", "window_width"},
    {"--height", "window_height"},
    {"--res-scale", "resolution_scale"},
    {"--controller", "controller"},
};

// Values of the settings that are a choice, in the order of their enums.
constexpr const char* CONTROLLER_NAMES[] = {"classic", "nunchuk"};
constexpr const char* RECORDING_QUALITY_NAMES[] = {"normal", "high"};
constexpr const char* COOP_NAMES[] = {"off", "gamepads", "keyboard"};
constexpr const char* BUTTON_PROMPT_NAMES[] = {"original", "auto", "xbox", "playstation", "switch",
                                               "keyboard"};
constexpr const char* ASPECT_NAMES[] = {"vanilla", "auto", "21:9", "4:3"};
constexpr const char* DETAILED_STATUS_ICONS_NAMES[] = {"enhanced", "on", "off"};
constexpr const char* FPS_MODE_NAMES[] = {"vanilla", "uncapped", "60", "60-blended"};
constexpr const char* OCCLUSION_METHOD_NAMES[] = {"standard", "gtao"};
constexpr const char* CHARACTER_SHADOW_NAMES[] = {"round", "real"};
constexpr const char* ANISOTROPIC_FILTERING_NAMES[] = {"off", "8x", "16x"};
constexpr const char* ANTI_ALIASING_NAMES[] = {"off", "fxaa", "smaa"};
constexpr const char* CORNER_NAMES[] = {"off", "top-left", "top-right", "bottom-left",
                                        "bottom-right"};
constexpr const char* ARACHNOPHOBIA_MODE_NAMES[] = {"off", "hide_legs", "friendly_slime"};

// Of a window. The upper one is what graphics cards can draw to.
constexpr int kMinWindowSize = 320;
constexpr int kMaxWindowSize = 16384;

constexpr int kMaxResolutionScale = 4;
// Of the picture with AUTO_RESOLUTION_SCALE: 4K, and an eighth more for windows that are a little higher than 16:9.
constexpr double kMaxAutoPixels = 3840.0 * 2160.0 * 1.125;

constexpr float kWiiAspect = 16.0f / 9.0f;
constexpr float kUltrawideAspect = 21.0f / 9.0f;

Config s_config;
std::atomic<float> s_runtimeAspect{kWiiAspect};
// Of s_config, for the threads of the game
std::atomic<AspectMode> s_aspectMode{AspectMode::Vanilla};
std::atomic<int> s_bakedShading{Config{}.bakedShading};
// The game can ask before the first publish(): zeros would read as chosen values
struct MapValues {
    std::atomic<int> values[maps::MAP_COUNT];
    MapValues() {
        for (std::atomic<int>& value : values) {
            value.store(-1, std::memory_order_relaxed);
        }
    }
    std::atomic<int>& operator[](int map) { return values[map]; }
} s_mapBakedShading, s_mapSceneryShadows, s_mapSceneryLamps, s_mapDarkness, s_mapCharacterDarkness;
std::atomic<int> s_grassDensity{Config{}.grassDensity};
std::atomic<int> s_grassDistance{Config{}.grassDistance};
std::atomic<bool> s_betterGrass{Config{}.betterGrass};
std::atomic<int> s_ambientOcclusion{Config{}.ambientOcclusion};
std::atomic<int> s_paintedDistance{Config{}.paintedDistance};
std::atomic<int> s_hazeDistance{Config{}.hazeDistance};
std::atomic<bool> s_softSunsets{Config{}.softSunsets};
std::atomic<int> s_backgroundBlur{Config{}.backgroundBlur};
std::atomic<int> s_softFarGrass{Config{}.softFarGrass};
std::atomic<OcclusionMethod> s_ambientOcclusionMethod{Config{}.ambientOcclusionMethod};
std::atomic<CharacterShadows> s_characterShadows{Config{}.characterShadows};
std::atomic<bool> s_sceneryShadows{Config{}.sceneryShadows};
std::atomic<bool> s_movingSun{Config{}.movingSun};
std::atomic<bool> s_betterWater{Config{}.betterWater};
std::atomic<bool> s_fullReflections{Config{}.fullReflections};
std::atomic<bool> s_sceneryLamps{Config{}.sceneryLamps};
std::atomic<bool> s_canDrawSceneryLamps{true};
std::atomic<bool> s_sceneryLampShadows{Config{}.sceneryLampShadows};
std::atomic<int> s_nightDarkness{Config{}.nightDarkness};
std::atomic<int> s_indoorDarkness{Config{}.indoorDarkness};
std::atomic<int> s_openDarkness{Config{}.openDarkness};
std::atomic<int> s_openCharacterDarkness{Config{}.openCharacterDarkness};
std::atomic<int> s_blueNights{Config{}.blueNights};
std::atomic<int> s_surfaceRelief{Config{}.surfaceRelief};
std::atomic<int> s_metalShine{Config{}.metalShine};
std::atomic<int> s_energyLines{Config{}.energyLines};
std::atomic<bool> s_detailedFaces{Config{}.detailedFaces};
std::atomic<bool> s_smoothModels{Config{}.smoothModels};
std::atomic<bool> s_pixelLighting{Config{}.pixelLighting};
std::atomic<bool> s_sceneryPixelLighting{Config{}.sceneryPixelLighting};
std::atomic<bool> s_softHighlights{Config{}.softHighlights};
std::atomic<bool> s_wideTargeting{Config{}.wideTargeting};
std::atomic<ArachnophobiaMode> s_arachnophobiaMode{Config{}.arachnophobiaMode};
struct {
    std::atomic<int> glow{PictureFinish{}.glow};
    std::atomic<int> sharpening{PictureFinish{}.sharpening};
    std::atomic<int> brightness{PictureFinish{}.brightness};
    std::atomic<int> contrast{PictureFinish{}.contrast};
    std::atomic<int> saturation{PictureFinish{}.saturation};
    std::atomic<bool> protectDarkAreas{PictureFinish{}.protectDarkAreas};
    std::atomic<bool> protectVividColors{PictureFinish{}.protectVividColors};
} s_pictureFinish;
std::atomic<AntiAliasing> s_antiAliasing{Config{}.antiAliasing};
std::atomic<int> s_mapDistance{Config{}.mapDistance};
std::atomic<int> s_characterDistance{Config{}.characterDistance};
std::atomic<Coop> s_coop{Config{}.coop};
std::atomic<int> s_hudScale{Config{}.hudScale};
std::atomic<int> s_cameraLockSpeed{Config{}.cameraLockSpeed};
std::atomic<int> s_cameraLockRecenterSpeed{Config{}.cameraLockRecenterSpeed};
std::atomic<bool> s_diamondArts{Config{}.diamondArts};
std::atomic<bool> s_diamondArtsPrompts{Config{}.diamondArtsPrompts};
std::atomic<bool> s_chanceArtMarkers{Config{}.chanceArtMarkers};
std::atomic<DetailedStatusIcons> s_detailedStatusIcons{Config{}.detailedStatusIcons};
std::atomic<bool> s_topEnemyNameplate{Config{}.topEnemyNameplate};
std::atomic<bool> s_proceduralCave{Config{}.proceduralCave};
std::atomic<int> s_proceduralCaveSeed{Config{}.proceduralCaveSeed};

std::string s_filePath;
Config s_fileConfig;
bool s_unsaved = false;

// After every change of s_config.
void publish() {
    s_aspectMode.store(s_config.aspectMode, std::memory_order_relaxed);
    s_bakedShading.store(s_config.bakedShading, std::memory_order_relaxed);
    for (int i = 0; i < maps::MAP_COUNT; i++) {
        s_mapBakedShading[i].store(s_config.mapBakedShading[i], std::memory_order_relaxed);
        s_mapDarkness[i].store(s_config.mapDarkness[i], std::memory_order_relaxed);
        s_mapCharacterDarkness[i].store(s_config.mapCharacterDarkness[i], std::memory_order_relaxed);
        s_mapSceneryShadows[i].store(s_config.mapSceneryShadows[i], std::memory_order_relaxed);
        s_mapSceneryLamps[i].store(s_config.mapSceneryLamps[i], std::memory_order_relaxed);
    }
    s_grassDensity.store(s_config.grassDensity, std::memory_order_relaxed);
    s_grassDistance.store(s_config.grassDistance, std::memory_order_relaxed);
    s_betterGrass.store(s_config.betterGrass, std::memory_order_relaxed);
    s_ambientOcclusion.store(s_config.ambientOcclusion, std::memory_order_relaxed);
    s_ambientOcclusionMethod.store(s_config.ambientOcclusionMethod, std::memory_order_relaxed);
    s_paintedDistance.store(s_config.paintedDistance, std::memory_order_relaxed);
    s_hazeDistance.store(s_config.hazeDistance, std::memory_order_relaxed);
    s_softSunsets.store(s_config.softSunsets, std::memory_order_relaxed);
    s_backgroundBlur.store(s_config.backgroundBlur, std::memory_order_relaxed);
    s_softFarGrass.store(s_config.softFarGrass, std::memory_order_relaxed);
    s_characterShadows.store(s_config.characterShadows, std::memory_order_relaxed);
    s_sceneryShadows.store(s_config.sceneryShadows, std::memory_order_relaxed);
    s_movingSun.store(s_config.movingSun, std::memory_order_relaxed);
    s_betterWater.store(s_config.betterWater, std::memory_order_relaxed);
    s_fullReflections.store(s_config.fullReflections, std::memory_order_relaxed);
    s_sceneryLamps.store(s_config.sceneryLamps, std::memory_order_relaxed);
    s_sceneryLampShadows.store(s_config.sceneryLampShadows, std::memory_order_relaxed);
    s_nightDarkness.store(s_config.nightDarkness, std::memory_order_relaxed);
    s_indoorDarkness.store(s_config.indoorDarkness, std::memory_order_relaxed);
    s_openDarkness.store(s_config.openDarkness, std::memory_order_relaxed);
    s_openCharacterDarkness.store(s_config.openCharacterDarkness, std::memory_order_relaxed);
    s_blueNights.store(s_config.blueNights, std::memory_order_relaxed);
    s_surfaceRelief.store(s_config.surfaceRelief, std::memory_order_relaxed);
    s_metalShine.store(s_config.metalShine, std::memory_order_relaxed);
    s_energyLines.store(s_config.energyLines, std::memory_order_relaxed);
    s_detailedFaces.store(s_config.detailedFaces, std::memory_order_relaxed);
    s_smoothModels.store(s_config.smoothModels, std::memory_order_relaxed);
    s_pixelLighting.store(s_config.pixelLighting, std::memory_order_relaxed);
    s_sceneryPixelLighting.store(s_config.sceneryPixelLighting, std::memory_order_relaxed);
    s_softHighlights.store(s_config.softHighlights, std::memory_order_relaxed);
    s_wideTargeting.store(s_config.wideTargeting, std::memory_order_relaxed);
    s_arachnophobiaMode.store(s_config.arachnophobiaMode, std::memory_order_relaxed);
    s_pictureFinish.glow.store(s_config.pictureFinish.glow, std::memory_order_relaxed);
    s_pictureFinish.sharpening.store(s_config.pictureFinish.sharpening, std::memory_order_relaxed);
    s_pictureFinish.brightness.store(s_config.pictureFinish.brightness, std::memory_order_relaxed);
    s_pictureFinish.contrast.store(s_config.pictureFinish.contrast, std::memory_order_relaxed);
    s_pictureFinish.saturation.store(s_config.pictureFinish.saturation, std::memory_order_relaxed);
    s_pictureFinish.protectDarkAreas.store(s_config.pictureFinish.protectDarkAreas, std::memory_order_relaxed);
    s_pictureFinish.protectVividColors.store(s_config.pictureFinish.protectVividColors, std::memory_order_relaxed);
    s_antiAliasing.store(s_config.antiAliasing, std::memory_order_relaxed);
    s_mapDistance.store(s_config.mapDistance, std::memory_order_relaxed);
    s_characterDistance.store(s_config.characterDistance, std::memory_order_relaxed);
    s_coop.store(s_config.coop, std::memory_order_relaxed);
    s_hudScale.store(s_config.hudScale, std::memory_order_relaxed);
    s_cameraLockSpeed.store(s_config.cameraLockSpeed, std::memory_order_relaxed);
    s_cameraLockRecenterSpeed.store(s_config.cameraLockRecenterSpeed, std::memory_order_relaxed);
    s_diamondArts.store(s_config.diamondArts, std::memory_order_relaxed);
    s_diamondArtsPrompts.store(s_config.diamondArtsPrompts, std::memory_order_relaxed);
    s_chanceArtMarkers.store(s_config.chanceArtMarkers, std::memory_order_relaxed);
    s_detailedStatusIcons.store(s_config.detailedStatusIcons, std::memory_order_relaxed);
    s_topEnemyNameplate.store(s_config.topEnemyNameplate, std::memory_order_relaxed);
    s_proceduralCave.store(s_config.proceduralCave, std::memory_order_relaxed);
    s_proceduralCaveSeed.store(s_config.proceduralCaveSeed, std::memory_order_relaxed);
}

std::string trim(const std::string& text) {
    const char* const spaces = " \t\r\n";
    const size_t begin = text.find_first_not_of(spaces);
    if (begin == std::string::npos) {
        return "";
    }
    return text.substr(begin, text.find_last_not_of(spaces) - begin + 1);
}

std::string toLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool parseBool(const std::string& text, bool& out) {
    const std::string value = toLower(text);
    if (value == "true" || value == "1" || value == "yes" || value == "on") {
        out = true;
    } else if (value == "false" || value == "0" || value == "no" || value == "off") {
        out = false;
    } else {
        return false;
    }
    return true;
}

bool parseInt(const std::string& text, int min, int max, int& out) {
    char* end;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0' || value < min || value > max) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

// WIDTHxHEIGHT
bool parseResolution(const std::string& text, int& width, int& height) {
    const std::string value = toLower(text);
    const size_t cross = value.find('x');
    int newWidth, newHeight;
    if (cross == std::string::npos ||
        !parseInt(trim(value.substr(0, cross)), kMinWindowSize, kMaxWindowSize, newWidth) ||
        !parseInt(trim(value.substr(cross + 1)), kMinWindowSize, kMaxWindowSize, newHeight)) {
        return false;
    }
    width = newWidth;
    height = newHeight;
    return true;
}

bool parseFloat(const std::string& text, float min, float max, float& out) {
    char* end;
    const float value = std::strtof(text.c_str(), &end);
    // Written so that it is false for NaN
    if (end == text.c_str() || *end != '\0' || !(value >= min && value <= max)) {
        return false;
    }
    out = value;
    return true;
}

template <typename Enum, size_t COUNT>
bool parseName(const std::string& text, const char* const (&names)[COUNT], Enum& out) {
    const std::string value = toLower(text);
    for (size_t i = 0; i < COUNT; i++) {
        if (value == names[i]) {
            out = static_cast<Enum>(i);
            return true;
        }
    }
    return false;
}

template <typename Enum, size_t COUNT>
std::string getName(Enum value, const char* const (&names)[COUNT]) {
    return names[static_cast<size_t>(value)];
}

// The defaults, with the paths of `config`.
Config makeVanilla(const Config& config) {
    Config vanilla;
    vanilla.discPath = config.discPath;
    vanilla.saveDir = config.saveDir;
    vanilla.texturePackDir = config.texturePackDir;
    return vanilla;
}

// Leaves the paths alone, which other threads may be reading.
void copyValues(Config& to, const Config& from) {
    to.windowWidth = from.windowWidth;
    to.windowHeight = from.windowHeight;
    to.resolutionScale = from.resolutionScale;
    to.aspectMode = from.aspectMode;
    to.wideTargeting = from.wideTargeting;
    to.arachnophobiaMode = from.arachnophobiaMode;
    to.fullscreen = from.fullscreen;
    to.vsync = from.vsync;
    to.fpsMode = from.fpsMode;
    to.fpsOverlay = from.fpsOverlay;
    to.timingOverlay = from.timingOverlay;
    to.asyncShaders = from.asyncShaders;
    to.fastLoading = from.fastLoading;
    to.bakedShading = from.bakedShading;
    to.mapBakedShading = from.mapBakedShading;
    to.ambientOcclusion = from.ambientOcclusion;
    to.ambientOcclusionMethod = from.ambientOcclusionMethod;
    to.paintedDistance = from.paintedDistance;
    to.hazeDistance = from.hazeDistance;
    to.softSunsets = from.softSunsets;
    to.backgroundBlur = from.backgroundBlur;
    to.characterShadows = from.characterShadows;
    to.sceneryShadows = from.sceneryShadows;
    to.mapSceneryShadows = from.mapSceneryShadows;
    to.movingSun = from.movingSun;
    to.betterWater = from.betterWater;
    to.fullReflections = from.fullReflections;
    to.sceneryLamps = from.sceneryLamps;
    to.sceneryLampShadows = from.sceneryLampShadows;
    to.nightDarkness = from.nightDarkness;
    to.pictureFinish = from.pictureFinish;
    to.indoorDarkness = from.indoorDarkness;
    to.openDarkness = from.openDarkness;
    to.openCharacterDarkness = from.openCharacterDarkness;
    to.blueNights = from.blueNights;
    to.surfaceRelief = from.surfaceRelief;
    to.metalShine = from.metalShine;
    to.energyLines = from.energyLines;
    to.mapDarkness = from.mapDarkness;
    to.mapCharacterDarkness = from.mapCharacterDarkness;
    to.mapSceneryLamps = from.mapSceneryLamps;
    to.detailedFaces = from.detailedFaces;
    to.smoothModels = from.smoothModels;
    to.pixelLighting = from.pixelLighting;
    to.sceneryPixelLighting = from.sceneryPixelLighting;
    to.softHighlights = from.softHighlights;
    to.anisotropicFiltering = from.anisotropicFiltering;
    to.antiAliasing = from.antiAliasing;
    to.mapDistance = from.mapDistance;
    to.characterDistance = from.characterDistance;
    to.texturePacks = from.texturePacks;
    to.grassDensity = from.grassDensity;
    to.grassDistance = from.grassDistance;
    to.betterGrass = from.betterGrass;
    to.softFarGrass = from.softFarGrass;
    to.controller = from.controller;
    // Not coop: it is no setting, somebody is playing
    to.buttonPrompts = from.buttonPrompts;
    to.hudScale = from.hudScale;
    to.cameraLockSpeed = from.cameraLockSpeed;
    to.cameraLockRecenterSpeed = from.cameraLockRecenterSpeed;
    to.diamondArts = from.diamondArts;
    to.diamondArtsPrompts = from.diamondArtsPrompts;
    to.chanceArtMarkers = from.chanceArtMarkers;
    to.detailedStatusIcons = from.detailedStatusIcons;
    to.topEnemyNameplate = from.topEnemyNameplate;
    to.audioVolume = from.audioVolume;
    to.audioMute = from.audioMute;
    to.recordingHeight = from.recordingHeight;
    to.recordingQuality = from.recordingQuality;
    to.checkForUpdates = from.checkForUpdates;
    to.proceduralCave = from.proceduralCave;
    to.proceduralCaveSeed = from.proceduralCaveSeed;
}

// The index of the map in the name of a setting that begins with `prefix`, or -1.
int parseMapKey(const std::string& key, const std::string& prefix) {
    int id;
    if (key.size() != prefix.size() + 4 || key.compare(0, prefix.size(), prefix) != 0 ||
        !std::all_of(key.begin() + prefix.size(), key.end(), [](unsigned char c) { return std::isdigit(c); }) ||
        !parseInt(key.substr(prefix.size()), 0, 9999, id)) {
        return -1;
    }
    return maps::find(id);
}

// Of a map: -1 for auto, 0 or 1.
bool parseMapPercent(const std::string& value, int most, int& to) {
    if (toLower(value) == "auto") {
        to = -1;
        return true;
    }
    return parseInt(value, 0, most, to);
}

bool parseMapSwitch(const std::string& value, int& result) {
    bool enabled;
    if (toLower(value) == "auto") {
        result = -1;
    } else if (parseBool(value, enabled)) {
        result = enabled;
    } else {
        return false;
    }
    return true;
}

// Paths are written in quotes, which keep the spaces at their ends.
std::string unquote(const std::string& text) {
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        return text.substr(1, text.size() - 2);
    }
    return text;
}

std::string quotePath(const std::string& path) {
    return path.empty() ? path : '"' + path + '"';
}

std::string getMapNumber(const maps::Map& map) {
    char number[16];
    std::snprintf(number, sizeof(number), "%04d", map.id);
    return number;
}

const char* boolName(bool value) {
    return value ? "true" : "false";
}

} // namespace

std::string getMapKey(const std::string& setting, int map) {
    return setting + "_" + getMapNumber(maps::MAPS[map]);
}

bool applySetting(Config& config, const std::string& key, const std::string& value) {
    if (key == "disc") {
        config.discPath = value;
        return true;
    }
    if (key == "save_dir") {
        config.saveDir = value;
        return true;
    }
    if (key == "resolution") {
        return parseResolution(value, config.windowWidth, config.windowHeight);
    }
    // Only for --width and --height: monado.ini has them in one
    if (key == "window_width") {
        return parseInt(value, kMinWindowSize, kMaxWindowSize, config.windowWidth);
    }
    if (key == "window_height") {
        return parseInt(value, kMinWindowSize, kMaxWindowSize, config.windowHeight);
    }
    if (key == "resolution_scale") {
        if (toLower(value) == "auto") {
            config.resolutionScale = AUTO_RESOLUTION_SCALE;
            return true;
        }
        return parseInt(value, 1, kMaxResolutionScale, config.resolutionScale);
    }
    if (key == "aspect_ratio") {
        return parseName(value, ASPECT_NAMES, config.aspectMode);
    }
    if (key == "fullscreen") {
        return parseBool(value, config.fullscreen);
    }
    if (key == "vsync") {
        return parseBool(value, config.vsync);
    }
    if (key == "fps_mode") {
        return parseName(value, FPS_MODE_NAMES, config.fpsMode);
    }
    if (key == "fps_overlay") {
        return parseName(value, CORNER_NAMES, config.fpsOverlay);
    }
    if (key == "timing_overlay") {
        return parseBool(value, config.timingOverlay);
    }
    if (key == "async_shaders") {
        return parseBool(value, config.asyncShaders);
    }
    if (key == "fast_loading") {
        return parseBool(value, config.fastLoading);
    }
    // Older versions wrote this one, with its default, into every file: it is not the player's choice
    if (key == "wait_for_shaders") {
        return true;
    }
    if (key == "baked_shading") {
        return parseInt(value, 0, 100, config.bakedShading);
    }
    if (const int map = parseMapKey(key, "baked_shading_"); map >= 0) {
        return parseMapPercent(value, 100, config.mapBakedShading[map]);
    }
    if (const int map = parseMapKey(key, "darkness_"); map >= 0) {
        return parseMapPercent(value, MAX_DARKNESS, config.mapDarkness[map]);
    }
    if (const int map = parseMapKey(key, "character_darkness_"); map >= 0) {
        return parseMapPercent(value, MAX_DARKNESS, config.mapCharacterDarkness[map]);
    }
    if (const int map = parseMapKey(key, "scenery_shadows_"); map >= 0) {
        return parseMapSwitch(value, config.mapSceneryShadows[map]);
    }
    if (const int map = parseMapKey(key, "scenery_lamps_"); map >= 0) {
        return parseMapSwitch(value, config.mapSceneryLamps[map]);
    }
    if (key == "ambient_occlusion") {
        return parseInt(value, 0, 100, config.ambientOcclusion);
    }
    if (key == "ambient_occlusion_method") {
        return parseName(value, OCCLUSION_METHOD_NAMES, config.ambientOcclusionMethod);
    }
    if (key == "painted_distance") {
        return parseInt(value, 0, 100, config.paintedDistance);
    }
    if (key == "haze_distance") {
        return parseInt(value, 25, 400, config.hazeDistance);
    }
    if (key == "soft_sunsets") {
        return parseBool(value, config.softSunsets);
    }
    if (key == "background_blur") {
        return parseInt(value, 0, 100, config.backgroundBlur);
    }
    if (key == "character_shadows") {
        return parseName(value, CHARACTER_SHADOW_NAMES, config.characterShadows);
    }
    if (key == "scenery_shadows") {
        return parseBool(value, config.sceneryShadows);
    }
    if (key == "better_water") {
        return parseBool(value, config.betterWater);
    }
    if (key == "full_reflections") {
        return parseBool(value, config.fullReflections);
    }
    if (key == "moving_sun") {
        return parseBool(value, config.movingSun);
    }
    if (key == "scenery_lamps") {
        return parseBool(value, config.sceneryLamps);
    }
    if (key == "scenery_lamp_shadows") {
        return parseBool(value, config.sceneryLampShadows);
    }
    if (key == "night_darkness") {
        return parseInt(value, 0, MAX_DARKNESS, config.nightDarkness);
    }
    if (key == "open_darkness") {
        return parseInt(value, 0, MAX_DARKNESS, config.openDarkness);
    }
    if (key == "open_character_darkness") {
        return parseInt(value, 0, MAX_DARKNESS, config.openCharacterDarkness);
    }
    if (key == "surface_relief") {
        return parseInt(value, 0, 100, config.surfaceRelief);
    }
    if (key == "metal_shine") {
        return parseInt(value, 0, 100, config.metalShine);
    }
    if (key == "energy_lines") {
        return parseInt(value, 0, 100, config.energyLines);
    }
    if (key == "blue_nights") {
        return parseInt(value, 0, 100, config.blueNights);
    }
    if (key == "indoor_darkness") {
        return parseInt(value, 0, MAX_DARKNESS, config.indoorDarkness);
    }
    if (key == "glow") {
        return parseInt(value, 0, 100, config.pictureFinish.glow);
    }
    if (key == "sharpening") {
        return parseInt(value, 0, 100, config.pictureFinish.sharpening);
    }
    if (key == "picture_brightness") {
        return parseInt(value, MIN_PICTURE_LEVEL, MAX_PICTURE_LEVEL, config.pictureFinish.brightness);
    }
    if (key == "picture_contrast") {
        return parseInt(value, MIN_PICTURE_LEVEL, MAX_PICTURE_LEVEL, config.pictureFinish.contrast);
    }
    if (key == "picture_saturation") {
        return parseInt(value, MIN_PICTURE_LEVEL, MAX_PICTURE_LEVEL, config.pictureFinish.saturation);
    }
    if (key == "protect_dark_areas") {
        return parseBool(value, config.pictureFinish.protectDarkAreas);
    }
    if (key == "protect_vivid_colors") {
        return parseBool(value, config.pictureFinish.protectVividColors);
    }
    if (key == "detailed_faces") {
        return parseBool(value, config.detailedFaces);
    }
    if (key == "smooth_models") {
        return parseBool(value, config.smoothModels);
    }
    if (key == "pixel_lighting") {
        return parseBool(value, config.pixelLighting);
    }
    if (key == "scenery_pixel_lighting") {
        return parseBool(value, config.sceneryPixelLighting);
    }
    if (key == "soft_highlights") {
        return parseBool(value, config.softHighlights);
    }
    if (key == "anisotropic_filtering") {
        return parseName(value, ANISOTROPIC_FILTERING_NAMES, config.anisotropicFiltering);
    }
    if (key == "anti_aliasing") {
        return parseName(value, ANTI_ALIASING_NAMES, config.antiAliasing);
    }
    if (key == "map_distance") {
        return parseInt(value, 1, 3, config.mapDistance);
    }
    if (key == "character_distance") {
        return parseInt(value, 1, 8, config.characterDistance);
    }
    if (key == "texture_packs") {
        return parseBool(value, config.texturePacks);
    }
    if (key == "texture_pack_dir") {
        config.texturePackDir = value;
        return true;
    }
    if (key == "grass_density") {
        return parseInt(value, 1, 8, config.grassDensity);
    }
    if (key == "grass_distance") {
        return parseInt(value, 1, 5, config.grassDistance);
    }
    if (key == "better_grass") {
        return parseBool(value, config.betterGrass);
    }
    if (key == "soft_far_grass") {
        return parseInt(value, 0, 100, config.softFarGrass);
    }
    if (key == "controller") {
        return parseName(value, CONTROLLER_NAMES, config.controller);
    }
    if (key == "second_player") { // not in the file: people join in the settings window, each time anew
        return parseName(value, COOP_NAMES, config.coop);
    }
    if (key == "button_prompts") {
        return parseName(value, BUTTON_PROMPT_NAMES, config.buttonPrompts);
    }
    if (key == "hud_scale") {
        return parseInt(value, 50, 125, config.hudScale);
    }
    if (key == "camera_lock_speed") {
        return parseInt(value, 50, 200, config.cameraLockSpeed);
    }
    if (key == "camera_lock_recenter_speed") {
        return parseInt(value, 50, 200, config.cameraLockRecenterSpeed);
    }
    if (key == "diamond_arts") {
        return parseBool(value, config.diamondArts);
    }
    if (key == "diamond_arts_prompts") {
        return parseBool(value, config.diamondArtsPrompts);
    }
    if (key == "chance_art_markers") {
        return parseBool(value, config.chanceArtMarkers);
    }
    if (key == "detailed_status_icons") {
        return parseName(value, DETAILED_STATUS_ICONS_NAMES, config.detailedStatusIcons);
    }
    if (key == "top_enemy_nameplate") {
        return parseBool(value, config.topEnemyNameplate);
    }
    if (key == "audio_volume") {
        return parseFloat(value, 0.0f, 1.0f, config.audioVolume);
    }
    if (key == "audio_mute") {
        return parseBool(value, config.audioMute);
    }
    if (key == "recording_height") {
        int height;
        if (!parseInt(value, 720, 1440, height) || (height != 720 && height != 1080 && height != 1440)) {
            return false;
        }
        config.recordingHeight = height;
        return true;
    }
    if (key == "recording_quality") {
        return parseName(value, RECORDING_QUALITY_NAMES, config.recordingQuality);
    }
    if (key == "wide_targeting") {
        return parseBool(value, config.wideTargeting);
    }
    if (key == "arachnophobia_mode") {
        return parseName(value, ARACHNOPHOBIA_MODE_NAMES, config.arachnophobiaMode);
    }
    if (key == "check_for_updates") {
        return parseBool(value, config.checkForUpdates);
    }
    if (key == "procedural_cave") {
        return parseBool(value, config.proceduralCave);
    }
    if (key == "procedural_cave_seed") {
        return parseInt(value, 0, 2147483647, config.proceduralCaveSeed);
    }
    return false;
}

// Settings of older versions, which now come from the mode of the profile (profiles.hpp). Their lines are no mistakes.
static bool isRetired(const std::string& key) {
    constexpr const char* kKeys[] = {"fix_cnt_atk_bug", "transmog", "loadouts", "expert_mode", "battle_character_swap"};
    return std::find(std::begin(kKeys), std::end(kKeys), key) != std::end(kKeys);
}

void applyIni(Config& config, const std::string& text, Warnings& warnings) {
    // Some Windows editors start a file with a byte order mark
    size_t pos = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;

    for (int number = 1; pos < text.size(); number++) {
        const size_t end = std::min(text.find('\n', pos), text.size());
        const std::string line = trim(text.substr(pos, end - pos));
        pos = end + 1;

        // The names of the settings are unique, so the sections are only for the reader
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') {
            continue;
        }
        const size_t equals = line.find('=');
        const std::string key = toLower(trim(line.substr(0, equals)));
        if (equals != std::string::npos && isRetired(key)) {
            continue;
        }
        if (equals == std::string::npos || !applySetting(config, key, unquote(trim(line.substr(equals + 1))))) {
            warnings.push_back("line " + std::to_string(number) + " ignored: " + line);
        }
    }
}

void applyEnvironment(Config& config, EnvLookup lookup, Warnings& warnings) {
    const auto isSet = [lookup](const char* name) {
        const char* value = lookup(name);
        return value != nullptr && value[0] != '\0';
    };

    // The DVD code prefers a disc image to this directory, but here the image is only from the file
    if (isSet("MONADO_DATA_DIR")) {
        config.discPath.clear();
    }
    for (const auto& entry : ENVIRONMENT) {
        if (isSet(entry.variable) && !applySetting(config, entry.key, lookup(entry.variable))) {
            warnings.push_back(std::string(entry.variable) + " ignored: " + lookup(entry.variable));
        }
    }
}

CommandLine parseCommandLine(int argc, const char* const* argv) {
    CommandLine result;
    Config scratch; // to check the values

    for (int i = 1; i < argc; i++) {
        const std::string argument = argv[i];
        // Both "--option value" and "--option=value"
        const size_t equals = argument.compare(0, 2, "--") == 0 ? argument.find('=')
                                                                : std::string::npos;
        const std::string option = argument.substr(0, equals);

        if (argument == "--help" || argument == "-h") {
            result.help = true;
            continue;
        }
        if (argument == "--version") {
            result.version = true;
            continue;
        }
        if (argument == "--fullscreen") {
            result.settings.push_back({"fullscreen", "true"});
            continue;
        }
        if (argument == "--fix-wii-bugs") {
            continue; // of older versions; an Enhanced profile fixes them
        }

        const char* key = nullptr;
        for (const auto& entry : VALUE_OPTIONS) {
            if (option == entry.option) {
                key = entry.key;
            }
        }
        if (key == nullptr && option != "--config") {
            // Others are left alone: macOS and its debuggers pass some of their own, like -psn_...
            if (argument.compare(0, 2, "--") == 0) {
                result.error = "unknown option " + argument;
                return result;
            }
            continue;
        }

        std::string value;
        if (equals != std::string::npos) {
            value = argument.substr(equals + 1);
        } else if (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0) {
            value = argv[++i];
        }
        if (value.empty()) {
            result.error = option + " needs a value";
            return result;
        }
        if (key == nullptr) {
            result.configPath = value;
        } else if (applySetting(scratch, key, value)) {
            result.settings.push_back({key, value});
        } else {
            result.error = option + " does not take '" + value + "'";
            return result;
        }
    }
    return result;
}

const char* getHelpText() {
    return "Usage: ReplicaMonado [options]\n"
           "\n"
           "  --disc <path>                   disc image of the game\n"
           "  --save-dir <path>               directory of the saves\n"
           "  --config <path>                 settings file to use instead of the default monado.ini\n"
           "  --resolution <WxH>              size of the window, like 1920x1080\n"
           "  --width <n>, --height <n>       the same, one at a time\n"
           "  --res-scale <1..4|auto>         internal resolution, in multiples of the window's\n"
           "  --fullscreen                    start in fullscreen\n"
           "  --controller <classic|nunchuk>  controller that the game sees\n"
           "  --version                       show the version\n"
           "  --help                          show this text\n"
           "\n"
           "Options override environment variables, which override monado.ini.\n"
           "\n"
           "F1 opens the settings, F9 starts and stops a video, F11 switches between window and\n"
           "fullscreen, F12 saves a screenshot.\n";
}

std::string toIni(const Config& config) {
    char volume[32];
    std::snprintf(volume, sizeof(volume), "%.9g", static_cast<double>(config.audioVolume));

    std::string text;
    text += "; Settings of Replica Monado. The defaults play like the Wii version, but for\n"
            "; async_shaders.\n"
            "; Comments need a line of their own. Delete this file to get the defaults back.\n"
            "\n"
            "[paths]\n"
            "; Disc image of the game. Empty: look in ./orig/us.\n";
    text += "disc = " + quotePath(config.discPath) + "\n";
    text += "; Directory of the saves. Empty: ./saves/nand.\n";
    text += "save_dir = " + quotePath(config.saveDir) + "\n";
    text += "\n"
            "[video]\n"
            "; Size of the window: 1280x720 (default), 1920x1080 or any other.\n";
    text += "resolution = " + std::to_string(config.windowWidth) + "x" +
            std::to_string(config.windowHeight) + "\n";
    text += "; Internal resolution, in multiples of the window's: 1 (default), 2, 3, 4, or auto for the largest\n"
            "; that has no more pixels than about 4K.\n";
    text += "resolution_scale = " + (config.resolutionScale == AUTO_RESOLUTION_SCALE ? "auto" : std::to_string(config.resolutionScale)) + "\n";
    text += "; Start in fullscreen: true or false (default). F11 switches while the game runs.\n";
    text += std::string("fullscreen = ") + boolName(config.fullscreen) + "\n";
    text += "; Shape of the picture: vanilla (default, 16:9), auto (fills the window), 21:9 or 4:3.\n"
            "; auto and 21:9 show more of the scene, and keep the menus in the middle. 4:3 squeezes the\n"
            "; picture.\n";
    text += "aspect_ratio = " + getName(config.aspectMode, ASPECT_NAMES) + "\n";
    text += "; With auto or 21:9, select targets in all of the window: true, or false (default) only in the part\n"
            "; that the Wii shows.\n";
    text += std::string("wide_targeting = ") + boolName(config.wideTargeting) + "\n";
    text += "; Arachnophobia mode for Arachnos and Antols: off (default), hide_legs or friendly_slime.\n";
    text += "arachnophobia_mode = " + getName(config.arachnophobiaMode, ARACHNOPHOBIA_MODE_NAMES) + "\n";
    text += "; Wait for the screen, against tearing: true (default) or false.\n";
    text += std::string("vsync = ") + boolName(config.vsync) + "\n";
    text += "; vanilla (default, 30 pictures a second), 60 or 60-blended (60 pictures at the same speed of\n"
            "; the game: 60 reacts at once, 60-blended is a little later but never moves too far), or\n"
            "; uncapped, which speeds the whole game up.\n";
    text += "fps_mode = " + getName(config.fpsMode, FPS_MODE_NAMES) + "\n";
    text += "; Frame rate display: off (default), top-left, top-right, bottom-left or bottom-right.\n";
    text += "fps_overlay = " + getName(config.fpsOverlay, CORNER_NAMES) + "\n";
    text += "; Shows how long the CPU and the GPU work on each part of a picture: true or false (default).\n";
    text += std::string("timing_overlay = ") + boolName(config.timingOverlay) + "\n";
    text += "; Compile new shaders in the background: true (default) leaves objects out until theirs are\n"
            "; ready. false shows every object at once, as on the Wii, but can stutter the first time.\n";
    text += std::string("async_shaders = ") + boolName(config.asyncShaders) + "\n";
    text += "; Run as fast as possible behind the loading screen and the black before it: true or false (default).\n";
    text += std::string("fast_loading = ") + boolName(config.fastLoading) + "\n";
    text += "; How much is left of the light and shade that is painted into the maps, in percent: 100\n"
            "; (default) to 0, where every surface is evenly bright. Plants follow the ground they grow on.\n";
    text += "baked_shading = " + std::to_string(config.bakedShading) + "\n";
    text += "; [maps] has a value for each map.\n";
    text += "; Darken corners, creases and the ground under things, in percent: 0 (default, off) to 100.\n";
    text += "ambient_occlusion = " + std::to_string(config.ambientOcclusion) + "\n";
    text += "; How to find where it is dark: standard (default) or gtao (ground truth ambient occlusion).\n";
    text += "ambient_occlusion_method = " +
            getName(config.ambientOcclusionMethod, OCCLUSION_METHOD_NAMES) + "\n";
    text += "; Haze over the scenery far away, outdoors, in the color of the game's fog, in percent: 0 (default, off) to 100.\n";
    text += "painted_distance = " + std::to_string(config.paintedDistance) + "\n";
    text += "; With painted_distance, how far away the haze begins and thickens, in percent: 25 to 400, 100 is the default.\n";
    text += "haze_distance = " + std::to_string(config.hazeDistance) + "\n";
    text += "; Lets the brightest colors of the evening sky level off, where the Wii cuts them off: true or false (default).\n";
    text += std::string("soft_sunsets = ") + boolName(config.softSunsets) + "\n";
    text += "; Blurs what is behind the characters in the close-ups of cutscenes, in percent: 0 (default, off) to 100.\n";
    text += "background_blur = " + std::to_string(config.backgroundBlur) + "\n";
    text += "; Shadows of characters: round (default) or real, which have their shape.\n";
    text += "character_shadows = " + getName(config.characterShadows, CHARACTER_SHADOW_NAMES) + "\n";
    text += "; Shadows of the scenery around the party, outdoors: true or false (default). It\n"
            "; has real sunlight in the place of the painted light there, see [maps].\n";
    text += std::string("scenery_shadows = ") + boolName(config.sceneryShadows) + "\n";
    text += "; With scenery_shadows, the sun and the moon move over the sky, and the shadows with them: true or\n"
            "; false (default). Not in cutscenes.\n";
    text += std::string("moving_sun = ") + boolName(config.movingSun) + "\n";
    text += "; New water in the style of the game, with surf and wet sand, rivers that flow, mist where waterfalls land and\n"
            "; rings of rain, in the place of the game's and that of texture packs: true or false (default). On nearly all\n"
            "; maps.\n";
    text += std::string("better_water = ") + boolName(config.betterWater) + "\n";
    text += "; With better_water, reflections of the scenery and the sky, by drawing it a second time: true or false\n"
            "; (default). Costs a lot of speed.\n";
    text += std::string("full_reflections = ") + boolName(config.fullReflections) + "\n";
    text += "; Light the scenery with the lamps of the map, and take the painted light away in caves and the\n"
            "; like: true or false (default). Not in High Entia Tomb, Memory Space, Mechonis Core and Junks, unless\n"
            "; [maps] says otherwise.\n";
    text += std::string("scenery_lamps = ") + boolName(config.sceneryLamps) + "\n";
    text += "; With scenery_lamps, the scenery casts shadows from the strongest lamp: true or false (default).\n";
    text += std::string("scenery_lamp_shadows = ") + boolName(config.sceneryLampShadows) + "\n";
    text += "; Make nights darker, in percent: 0 (default) to 70. Not the light of lamps. Also inside\n"
            "; Frontier Village, which is open at the top. With scenery_lamps, the maps that are outdoors have\n"
            "; at least 60 near lamps, and Colony 6 less until it is rebuilt.\n";
    text += "night_darkness = " + std::to_string(config.nightDarkness) + "\n";
    text += "; The same for caves and buildings, all day.\n";
    text += "indoor_darkness = " + std::to_string(config.indoorDarkness) + "\n";
    text += "; How dark it gets at night at most far from all lamps, on maps with scenery_lamps\n";
    text += "open_darkness = " + std::to_string(config.openDarkness) + "\n";
    text += "; The same for characters, enemies and objects\n";
    text += "open_character_darkness = " + std::to_string(config.openCharacterDarkness) + "\n";
    text += "; How blue the light of the night is\n";
    text += "blue_nights = " + std::to_string(config.blueNights) + "\n";
    text += "; How rough the ground, walls and rocks are, by the light and by the depth of their textures: 0 (default) to 100.\n";
    text += "surface_relief = " + std::to_string(config.surfaceRelief) + "\n";
    text += "; How much Mechon and the metal on the maps of Mechonis shine: 0 (default) to 100.\n";
    text += "metal_shine = " + std::to_string(config.metalShine) + "\n";
    text += "; How much the light that runs along the lines on Mechon with a face glows: 0 (default) to 100.\n";
    text += "energy_lines = " + std::to_string(config.energyLines) + "\n";
    text += "; Soft glow (bloom) around lamps, flames and other lights in dark places, in percent: 0 (default) to 100.\n";
    text += "glow = " + std::to_string(config.pictureFinish.glow) + "\n";
    text += "; Sharpen the picture, in percent: 0 (default) to 100.\n";
    text += "sharpening = " + std::to_string(config.pictureFinish.sharpening) + "\n";
    text += "; Colors of the scene, not of the menus, in percent: 50 to 150, 100 is the default.\n";
    text += "picture_brightness = " + std::to_string(config.pictureFinish.brightness) + "\n";
    text += "picture_contrast = " + std::to_string(config.pictureFinish.contrast) + "\n";
    text += "picture_saturation = " + std::to_string(config.pictureFinish.saturation) + "\n";
    text += "; Keep detail in dark areas when the brightness or contrast darkens them: true or false (default).\n";
    text += std::string("protect_dark_areas = ") + boolName(config.pictureFinish.protectDarkAreas) + "\n";
    text += "; Strengthen dull colors more than vivid ones: true or false (default).\n";
    text += std::string("protect_vivid_colors = ") + boolName(config.pictureFinish.protectVividColors) + "\n";
    text += "; The faces that the party has in cutscenes, all the time: true or false (default).\n";
    text += std::string("detailed_faces = ") + boolName(config.detailedFaces) + "\n";
    text += std::string("smooth_models = ") + boolName(config.smoothModels) + "\n";
    text += "; Light characters, enemies and objects at each pixel: true, or false (default) at each corner of\n"
            "; their triangles.\n";
    text += std::string("pixel_lighting = ") + boolName(config.pixelLighting) + "\n";
    text += "; The same for the light of the sun and the moon on the scenery: true or false (default).\n";
    text += std::string("scenery_pixel_lighting = ") + boolName(config.sceneryPixelLighting) + "\n";
    text += "; Keep the color of characters in strong light: true, or false (default) as on the Wii.\n";
    text += std::string("soft_highlights = ") + boolName(config.softHighlights) + "\n";
    text += "; Sharper textures where they are seen at an angle: off (default), 8x or 16x.\n";
    text += "anisotropic_filtering = " + getName(config.anisotropicFiltering, ANISOTROPIC_FILTERING_NAMES) + "\n";
    text += "; Smooth the jagged edges of the scene: off (default), fxaa or smaa, which keeps more detail.\n";
    text += "anti_aliasing = " + getName(config.antiAliasing, ANTI_ALIASING_NAMES) + "\n";
    text += "; How far away the objects of the maps are drawn, in multiples of the Wii's: 1 (default) to 3.\n";
    text += "map_distance = " + std::to_string(config.mapDistance) + "\n";
    text += "; How far away enemies and NPCs appear, and how many at once, in multiples of the Wii's: 1\n"
            "; (default) to 8.\n";
    text += "character_distance = " + std::to_string(config.characterDistance) + "\n";
    text += "; Replace textures with .png and .dds files named as in Dolphin: true or false (default).\n";
    text += std::string("texture_packs = ") + boolName(config.texturePacks) + "\n";
    text += "; Directory of those files. Empty: texture_packs, next to the default monado.ini.\n";
    text += "texture_pack_dir = " + quotePath(config.texturePackDir) + "\n";
    text += "; Amount of scattered grass and flowers, in multiples of the Wii's: 1 (default) to 8.\n";
    text += "grass_density = " + std::to_string(config.grassDensity) + "\n";
    text += "; How far away they and other small plants grow, in multiples of the Wii's distance: 1 (default) to 5.\n";
    text += "grass_distance = " + std::to_string(config.grassDistance) + "\n";
    text += "; Better grass: gusts of wind, grass that bends around characters and grows in far away instead of fading,\n"
            "; clumps of different sizes and directions with darker roots, and real shadows and lamp light on them as on the ground:\n"
            "; true or false (default).\n";
    text += std::string("better_grass = ") + boolName(config.betterGrass) + "\n";
    text += "; With better_grass, blends its blades far away into soft patches, in percent: 0 (default, off) to 100.\n";
    text += "soft_far_grass = " + std::to_string(config.softFarGrass) + "\n";
    text += "\n"
            "[maps]\n"
            "; Values for single maps. auto (default) has scenery_shadows only outdoors, true also indoors,\n"
            "; false nowhere on the map; none has them while the setting for all, in [video], is false.\n"
            "; auto has scenery_lamps on the maps that they are made for, true on this one too, false not; again\n"
            "; only while the setting for all is true.\n"
            "; auto has the baked_shading for all, but 0 where the map has scenery_shadows, and\n"
            "; 0 to 50 indoors on most maps with scenery_lamps.\n"
            "; auto has the night_darkness and indoor_darkness for all, but some maps are darker by\n"
            "; themselves where they have scenery_lamps; 0 to 70 is in the place of both. Outdoors with\n"
            "; scenery_lamps it is the darkness near lamps: away from them it is at most open_darkness.\n"
            "; character_darkness is the same for characters, enemies and objects: auto is as the darkness\n"
            "; of the map, but less on most maps with scenery_lamps. Away from lamps it is at most\n"
            "; open_character_darkness.\n";
    for (int i = 0; i < maps::MAP_COUNT; i++) {
        const int shadows = config.mapSceneryShadows[i], lamps = config.mapSceneryLamps[i],
                  baked = config.mapBakedShading[i], darkness = config.mapDarkness[i],
                  characterDarkness = config.mapCharacterDarkness[i];
        text += std::string("; ") + maps::MAPS[i].name + "\n";
        text += getMapKey("scenery_shadows", i) + " = " + (shadows < 0 ? "auto" : boolName(shadows)) + "\n";
        text += getMapKey("scenery_lamps", i) + " = " + (lamps < 0 ? "auto" : boolName(lamps)) + "\n";
        text += getMapKey("baked_shading", i) + " = " + (baked < 0 ? "auto" : std::to_string(baked)) + "\n";
        text += getMapKey("darkness", i) + " = " + (darkness < 0 ? "auto" : std::to_string(darkness)) + "\n";
        text += getMapKey("character_darkness", i) + " = " +
                (characterDarkness < 0 ? "auto" : std::to_string(characterDarkness)) + "\n";
    }
    text += "\n"
            "[input]\n"
            "; Controller that the game sees: classic (default) or nunchuk.\n";
    text += "controller = " + getName(config.controller, CONTROLLER_NAMES) + "\n";
    text += "; Buttons in menus and hints: original (default, those of the Wii), auto (of the device used last),\n"
            "; xbox, playstation, switch or keyboard. Screenshots in the tutorials keep those of the Wii.\n";
    text += "button_prompts = " + getName(config.buttonPrompts, BUTTON_PROMPT_NAMES) + "\n";
    text += "; Size of the displays over the field in percent, 50 to 125. 100 (default) is the original size.\n";
    text += "hud_scale = " + std::to_string(config.hudScale) + "\n";
    text += "camera_lock_speed = " + std::to_string(config.cameraLockSpeed) + "\n";
    text += "camera_lock_recenter_speed = " + std::to_string(config.cameraLockRecenterSpeed) + "\n";
    text += "; Alternate Classic Controller battle scheme (L2/R2 + face buttons in diamond palette, L1/R1 target,\n"
            "; L2/R2 + D-pad party commands, R3 camera reset, L1+R1+R-stick zoom): true or false (default).\n";
    text += std::string("diamond_arts = ") + boolName(config.diamondArts) + "\n";
    text += "; Show small face-button and L2/R2 prompt icons on the diamond arts palette: true or false (default).\n";
    text += std::string("diamond_arts_prompts = ") + boolName(config.diamondArtsPrompts) + "\n";
    text += "; Mark arts whose special effect would take place now with a \"!\" on a blue badge: true (default) or false.\n";
    text += std::string("chance_art_markers = ") + boolName(config.chanceArtMarkers) + "\n";
    text += "; All buffs and debuffs of the target and the party at once, with the time that is left: enhanced (default, only\n"
            "; in Enhanced profiles), on or off (one at a time as on the Wii).\n";
    text += "detailed_status_icons = " + getName(config.detailedStatusIcons, DETAILED_STATUS_ICONS_NAMES) + "\n";
    text += "; Pin the selected enemy's nameplate to top-center and move visions to top-right: true or false (default).\n";
    text += std::string("top_enemy_nameplate = ") + boolName(config.topEnemyNameplate) + "\n";
    text += "\n"
            "[audio]\n"
            "; 0.0 to 1.0 (default).\n";
    text += std::string("audio_volume = ") + volume + "\n";
    text += "; true or false (default).\n";
    text += std::string("audio_mute = ") + boolName(config.audioMute) + "\n";
    text += "\n"
            "[recording]\n"
            "; Lines of the videos that F9 starts and stops: 720, 1080 (default) or 1440. Never more than the\n"
            "; picture of the game has.\n";
    text += "recording_height = " + std::to_string(config.recordingHeight) + "\n";
    text += "; normal (default) or high, with files twice as large.\n";
    text += "recording_quality = " + getName(config.recordingQuality, RECORDING_QUALITY_NAMES) + "\n";
    text += "\n"
            "[updates]\n"
            "; Ask GitHub for a newer release at every start: true or false (default). Nothing is\n"
            "; downloaded or installed.\n";
    text += std::string("check_for_updates = ") + boolName(config.checkForUpdates) + "\n";
    text += "\n"
            "[experimental]\n"
            "; Enables the procedural cave dungeon on Map 2501 (vanilla Tephra Cave ma0201 stays untouched).\n";
    text += std::string("procedural_cave = ") + boolName(config.proceduralCave) + "\n";
    text += "procedural_cave_seed = " + std::to_string(config.proceduralCaveSeed) + "\n";
    return text;
}

bool saveIni(const std::string& path, const Config& config) {
    const stdfs::path file = stdfs::u8path(path);
    if (file.has_parent_path()) {
        std::error_code error; // reported by the failure to open the file
        stdfs::create_directories(file.parent_path(), error);
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << toIni(config);
    out.close();
    return !out.fail();
}

Config load(const std::string& path, const CommandLine& commandLine, EnvLookup lookup,
            Warnings& warnings) {
    Config config;

    if (!path.empty()) {
        const stdfs::path file = stdfs::u8path(path);
        std::error_code error;
        const stdfs::file_type type = stdfs::symlink_status(file, error).type();
        if (type == stdfs::file_type::not_found) {
            if (!saveIni(path, config)) {
                warnings.push_back("cannot create " + path);
            }
        } else {
            std::ifstream in(file, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(in),
                                   std::istreambuf_iterator<char>()};
            if (!in.is_open() || in.bad()) {
                warnings.push_back("cannot read " + path);
            } else {
                applyIni(config, text, warnings);
            }
        }
    }

    applyEnvironment(config, lookup, warnings);
    for (const CommandLine::Setting& setting : commandLine.settings) {
        applySetting(config, setting.key, setting.value);
    }
    return config;
}

const Config& get() {
    return s_config;
}

void set(const Config& config) {
    s_config = config;
    publish();
}

int getResolutionScale(int resolutionScale, int windowWidth, int windowHeight) {
    if (resolutionScale != AUTO_RESOLUTION_SCALE) {
        return resolutionScale;
    }
    const double pixels = static_cast<double>(windowWidth) * windowHeight;
    int scale = 1;
    while (scale < kMaxResolutionScale && pixels * (scale + 1) * (scale + 1) <= kMaxAutoPixels) {
        scale++;
    }
    return scale;
}

int getDrawBufferScale(const Config& config, int players) {
    // Measured in Frontier Village, in these multiples: Vanilla 0.1, Medium 0.7, Ultra 1.1, and Ultra in a split screen
    // 1.7. Too little ends the game, so there is room for maps with more. Aurora has no more than 4 on most cards
    int scale = 1;
    scale += config.sceneryShadows || (config.sceneryLamps && config.sceneryLampShadows);
    scale += config.mapDistance > 1;
    scale += config.grassDensity * config.grassDistance * config.grassDistance > 32; // see GrassScale::scaleListSize
    return scale + (players > 1);
}

void setRuntimeAspect(float aspect) {
    if (std::isfinite(aspect) && aspect > 0.0f) {
        s_runtimeAspect.store(aspect, std::memory_order_relaxed);
    }
}

ViewExtent getViewExtent() {
    float aspect = kWiiAspect;
    const AspectMode mode = s_aspectMode.load(std::memory_order_relaxed);
    if (mode == AspectMode::Ultrawide) {
        aspect = kUltrawideAspect;
    } else if (mode == AspectMode::Auto) {
        aspect = s_runtimeAspect.load(std::memory_order_relaxed);
    }
    // Windows have whole pixels: 1366x768 is 16:9 as well
    if (std::abs(aspect / kWiiAspect - 1.0f) < 0.005f) {
        return {};
    }
    if (aspect > kWiiAspect) {
        return {aspect / kWiiAspect, 1.0f};
    }
    return {1.0f, kWiiAspect / aspect};
}

int getBakedShading(int map, bool isIndoors) {
    if (map >= 0) {
        const int own = s_mapBakedShading[map].load(std::memory_order_relaxed);
        if (own >= 0) {
            return own;
        }
    }
    // Real light takes the place of the painted one
    if (isIndoors ? hasSceneryShadowsIndoors(map) : getSceneryShadows(map)) {
        return 0;
    }
    const int forAll = s_bakedShading.load(std::memory_order_relaxed);
    return isIndoors && getSceneryLamps(map) ? std::min(forAll, maps::getLampLook(map).paintedLight) : forAll;
}

int getGrassDensity() {
    return s_grassDensity.load(std::memory_order_relaxed);
}

int getGrassDistance() {
    return s_grassDistance.load(std::memory_order_relaxed);
}

bool getBetterGrass() {
    return s_betterGrass.load(std::memory_order_relaxed);
}

int getAmbientOcclusion() {
    return s_ambientOcclusion.load(std::memory_order_relaxed);
}

OcclusionMethod getAmbientOcclusionMethod() {
    return s_ambientOcclusionMethod.load(std::memory_order_relaxed);
}

int getPaintedDistance() {
    return s_paintedDistance.load(std::memory_order_relaxed);
}

int getHazeDistance() {
    return s_hazeDistance.load(std::memory_order_relaxed);
}

bool getSoftSunsets() {
    return s_softSunsets.load(std::memory_order_relaxed);
}

int getBackgroundBlur() {
    return s_backgroundBlur.load(std::memory_order_relaxed);
}

int getSoftFarGrass() {
    return s_softFarGrass.load(std::memory_order_relaxed);
}

CharacterShadows getCharacterShadows() {
    return s_characterShadows.load(std::memory_order_relaxed);
}

bool getSceneryShadows(int map) {
    if (map < 0 || !s_sceneryShadows.load(std::memory_order_relaxed)) {
        return false;
    }
    return s_mapSceneryShadows[map].load(std::memory_order_relaxed) != 0;
}

bool hasSceneryShadowsIndoors(int map) {
    return getSceneryShadows(map) && (s_mapSceneryShadows[map].load(std::memory_order_relaxed) > 0 ||
                                      (maps::isIndoorsOpen(map) && getSceneryLamps(map)));
}

bool getMovingSun(int map) {
    return s_movingSun.load(std::memory_order_relaxed) && getSceneryShadows(map);
}

void disableSceneryLamps() {
    s_canDrawSceneryLamps.store(false, std::memory_order_relaxed);
}

bool getSceneryLamps(int map) {
    if (map < 0 || !s_canDrawSceneryLamps.load(std::memory_order_relaxed) || !s_sceneryLamps.load(std::memory_order_relaxed)) {
        return false;
    }
    const int own = s_mapSceneryLamps[map].load(std::memory_order_relaxed);
    return own < 0 ? maps::hasSceneryLamps(map) : own != 0;
}

bool getSceneryLampShadows() {
    return s_sceneryLampShadows.load(std::memory_order_relaxed);
}

// Of a map that is outdoors, with its lamps.
static int getNightDarkness(const maps::LampLook& look) {
    if (look.ruinDarkness < 0) {
        return look.darkness;
    }
    const float more = static_cast<float>(look.darkness - look.ruinDarkness);
    return look.ruinDarkness + static_cast<int>(more * maps::s_rebuilt.load(std::memory_order_relaxed) + 0.5f);
}

// Dusk is from 18 to 20 o'clock, dawn from 5 to 7.
float getNightShare(int second) {
    const float hour = static_cast<float>(second) / 3600.0f;
    return std::clamp(hour < 12.0f ? (7.0f - hour) / 2.0f : (hour - 18.0f) / 2.0f, 0.0f, 1.0f);
}

// `own` is in the place of the settings for all maps and of what the map has with its lamps, below 0 for none.
static float getRemainingLight(int map, bool isIndoors, int second, int own) {
    const bool isClosed = isIndoors && !maps::isIndoorsOpen(map);
    int percent = own;
    int lampPercent = 0; // at any time of the day
    if (percent < 0) {
        percent = (isClosed ? s_indoorDarkness : s_nightDarkness).load(std::memory_order_relaxed);
        if (getSceneryLamps(map)) {
            const maps::LampLook look = maps::getLampLook(map);
            if (look.isOutdoors && !isIndoors) {
                percent = std::max(percent, getNightDarkness(look));
            } else if (!look.isOutdoors && isIndoors) {
                lampPercent = look.darkness;
            }
        }
    }
    const float share = isClosed ? 1.0f : getNightShare(second);
    return 1.0f - 0.01f * std::max(static_cast<float>(percent) * share, static_cast<float>(lampPercent));
}

float getRemainingLightAtLamps(int map, bool isIndoors, int second) {
    return getRemainingLight(map, isIndoors, second,
                             map >= 0 ? s_mapDarkness[map].load(std::memory_order_relaxed) : -1);
}

// Far from all lamps, of what is left close to them. `darkness` is the most there, in percent.
static float getOpenLight(int map, bool isIndoors, int second, float atLamps, int darkness) {
    if (isIndoors || !maps::getLampLook(map).isOutdoors || !getSceneryLamps(map)) {
        return atLamps;
    }
    return std::max(atLamps, 1.0f - 0.01f * static_cast<float>(darkness) * getNightShare(second));
}

float getRemainingLight(int map, bool isIndoors, int second) {
    return getOpenLight(map, isIndoors, second, getRemainingLightAtLamps(map, isIndoors, second),
                        s_openDarkness.load(std::memory_order_relaxed));
}

std::array<float, 3> getNightTint(int map, bool isIndoors, int second) {
    if ((isIndoors && !maps::isIndoorsOpen(map)) || maps::hasYellowNights(map)) {
        return {1.0f, 1.0f, 1.0f};
    }
    const float share = 0.01f * static_cast<float>(s_blueNights.load(std::memory_order_relaxed)) * getNightShare(second);
    // As bright as white together
    return {1.0f - 0.25f * share, 1.0f + 0.03f * share, 1.0f + 0.5f * share};
}

std::array<float, 3> getModelNightTint(int map, bool isIndoors, int second, float closeness) {
    const std::array<float, 3> tint = getNightTint(map, isIndoors, second);
    if (!getSceneryLamps(map) || (tint[0] == 1.0f && tint[1] == 1.0f && tint[2] == 1.0f)) {
        return tint;
    }
    const float clamped = std::clamp(closeness, 0.0f, 1.0f);
    const float share = 0.65f * (1.0f - 0.65f * clamped);
    return {1.0f + (tint[0] - 1.0f) * share,
            1.0f + (tint[1] - 1.0f) * share,
            1.0f + (tint[2] - 1.0f) * share};
}

float getModelMoonlightFactor(int map, bool isIndoors, int second, float closeness) {
    if (isIndoors || !maps::getLampLook(map).isOutdoors || !getSceneryLamps(map)) {
        return 1.0f;
    }
    const float night = getNightShare(second);
    if (night <= 0.0f) {
        return 1.0f;
    }
    const float clamped = std::clamp(closeness, 0.0f, 1.0f);
    return 1.0f - 0.32f * night * (0.30f + 0.70f * clamped);
}

static float getRemainingModelLightAtLamps(int map, bool isIndoors, int second) {
    const int own = map >= 0 ? s_mapCharacterDarkness[map].load(std::memory_order_relaxed) : -1;
    if (own >= 0) {
        return getRemainingLight(map, isIndoors, second, own);
    }
    const float remaining = getRemainingLightAtLamps(map, isIndoors, second);
    const maps::LampLook look = maps::getLampLook(map);
    if (isIndoors == look.isOutdoors || look.characterDarkness < 0 || look.darkness <= 0 || !getSceneryLamps(map)) {
        return remaining;
    }
    // In proportion, also when the player has another darkness for the scenery
    return 1.0f - (1.0f - remaining) * static_cast<float>(look.characterDarkness) / static_cast<float>(look.darkness);
}

float getRemainingModelLight(int map, bool isIndoors, int second, float closeness) {
    const float atLamps = getRemainingModelLightAtLamps(map, isIndoors, second);
    const float open = getOpenLight(map, isIndoors, second, atLamps, s_openCharacterDarkness.load(std::memory_order_relaxed));
    return open + (atLamps - open) * closeness;
}

bool getDetailedFaces() {
    return s_detailedFaces.load(std::memory_order_relaxed);
}

bool getSmoothModels() {
    return s_smoothModels.load(std::memory_order_relaxed);
}

int getSurfaceRelief() {
    return s_surfaceRelief.load(std::memory_order_relaxed);
}

int getMetalShine() {
    return s_metalShine.load(std::memory_order_relaxed);
}

int getEnergyLines() {
    return s_energyLines.load(std::memory_order_relaxed);
}

bool getSceneryPixelLighting() {
    return s_sceneryPixelLighting.load(std::memory_order_relaxed);
}

bool getPixelLighting() {
    return s_pixelLighting.load(std::memory_order_relaxed);
}

PictureFinish getPictureFinish() {
    PictureFinish finish;
    finish.glow = s_pictureFinish.glow.load(std::memory_order_relaxed);
    finish.sharpening = s_pictureFinish.sharpening.load(std::memory_order_relaxed);
    finish.brightness = s_pictureFinish.brightness.load(std::memory_order_relaxed);
    finish.contrast = s_pictureFinish.contrast.load(std::memory_order_relaxed);
    finish.saturation = s_pictureFinish.saturation.load(std::memory_order_relaxed);
    finish.protectDarkAreas = s_pictureFinish.protectDarkAreas.load(std::memory_order_relaxed);
    finish.protectVividColors = s_pictureFinish.protectVividColors.load(std::memory_order_relaxed);
    return finish;
}

bool getWideTargeting() {
    return s_wideTargeting.load(std::memory_order_relaxed);
}

ArachnophobiaMode getArachnophobiaMode() {
    return s_arachnophobiaMode.load(std::memory_order_relaxed);
}

bool getBetterWater() {
    return s_betterWater.load(std::memory_order_relaxed);
}

bool getFullReflections() {
    return s_fullReflections.load(std::memory_order_relaxed);
}

bool getSoftHighlights() {
    return s_softHighlights.load(std::memory_order_relaxed);
}

AntiAliasing getAntiAliasing() {
    return s_antiAliasing.load(std::memory_order_relaxed);
}

int getMapDistance() {
    return s_mapDistance.load(std::memory_order_relaxed);
}

int getCharacterDistance() {
    return s_characterDistance.load(std::memory_order_relaxed);
}

Coop getCoop() {
    return s_coop.load(std::memory_order_relaxed);
}

float getHudScale() {
    return static_cast<float>(s_hudScale.load(std::memory_order_relaxed)) / 100.0f;
}

float getCameraLockSpeed() {
    return static_cast<float>(s_cameraLockSpeed.load(std::memory_order_relaxed)) / 100.0f;
}

float getCameraLockRecenterSpeed() {
    return static_cast<float>(s_cameraLockRecenterSpeed.load(std::memory_order_relaxed)) / 100.0f;
}

bool getDiamondArts() {
    return s_diamondArts.load(std::memory_order_relaxed);
}

bool getDiamondArtsPrompts() {
    return s_diamondArtsPrompts.load(std::memory_order_relaxed);
}

bool getChanceArtMarkers() {
    return s_chanceArtMarkers.load(std::memory_order_relaxed);
}

DetailedStatusIcons getDetailedStatusIcons() {
    return s_detailedStatusIcons.load(std::memory_order_relaxed);
}

bool getTopEnemyNameplate() {
    return s_topEnemyNameplate.load(std::memory_order_relaxed);
}

bool getProceduralCave() {
    return s_proceduralCave.load(std::memory_order_relaxed);
}

int getProceduralCaveSeed() {
    return s_proceduralCaveSeed.load(std::memory_order_relaxed);
}

void setFile(const std::string& path, const Config& contents) {
    s_filePath = path;
    s_fileConfig = contents;
    s_unsaved = false;
}

const std::string& getFilePath() {
    return s_filePath;
}

bool change(const std::string& key, const std::string& value) {
    if (key == "disc" || key == "save_dir" || key == "texture_pack_dir") {
        return false;
    }
    if (!applySetting(s_config, key, value)) {
        return false;
    }
    publish();
    if (key == "second_player") {
        return true; // nothing to save
    }
    applySetting(s_fileConfig, key, value);
    s_unsaved = true;
    return true;
}

void resetToVanilla() {
    copyValues(s_config, Config{});
    publish();
    copyValues(s_fileConfig, Config{});
    s_unsaved = true;
}

bool isVanilla() {
    return toIni(s_config) == toIni(makeVanilla(s_config));
}

bool hasUnsavedChanges() {
    return s_unsaved;
}

bool save() {
    if (!s_unsaved) {
        return true;
    }
    if (s_filePath.empty() || !saveIni(s_filePath, s_fileConfig)) {
        return false;
    }
    s_unsaved = false;
    return true;
}

} // namespace config
} // namespace monado
