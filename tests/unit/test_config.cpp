// monado.ini, the environment, the command line and the changes at run time (src/monado/config).

#include "monado/config.hpp"
#include "monado/graphics_presets.hpp"
#include "test_support.hpp"

#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace monado::config;

namespace {

std::map<std::string, std::string> s_environment;

const char* lookup(const char* name) {
    const auto found = s_environment.find(name);
    return found != s_environment.end() ? found->second.c_str() : nullptr;
}

const char* lookupNothing(const char*) { return nullptr; }

std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeFile(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

CommandLine parse(std::vector<const char*> arguments) {
    arguments.insert(arguments.begin(), "ReplicaMonado");
    return parseCommandLine(static_cast<int>(arguments.size()), arguments.data());
}

// Every setting but the paths, with a value that is not the default.
const struct {
    const char* key;
    const char* value;
} CHANGES[] = {
    {"resolution_scale", "3"}, {"aspect_ratio", "21:9"},   {"fullscreen", "true"},
    {"wide_targeting", "true"}, {"arachnophobia_mode", "friendly_slime"},
    {"vsync", "false"},        {"fps_mode", "uncapped"},   {"fps_overlay", "bottom-left"},
    {"timing_overlay", "true"},
    {"async_shaders", "false"}, {"fast_loading", "true"}, {"texture_packs", "true"}, {"controller", "nunchuk"},
    {"audio_volume", "0.3"},   {"audio_mute", "true"},
    {"check_for_updates", "true"}, {"grass_density", "8"}, {"grass_distance", "5"},
    {"better_grass", "true"},
    {"baked_shading", "35"}, {"baked_shading_0402", "15"}, {"scenery_shadows_0402", "true"},
    {"ambient_occlusion", "60"}, {"painted_distance", "70"}, {"haze_distance", "150"},
    {"soft_sunsets", "true"}, {"background_blur", "45"}, {"soft_far_grass", "55"},
    {"ambient_occlusion_method", "gtao"}, {"character_shadows", "real"},
    {"scenery_shadows", "true"}, {"moving_sun", "true"}, {"better_water", "true"}, {"full_reflections", "true"}, {"scenery_lamps", "true"}, {"scenery_lamp_shadows", "true"}, {"scenery_lamps_0402", "true"},
    {"glow", "40"}, {"sharpening", "30"}, {"picture_brightness", "110"}, {"picture_contrast", "120"},
    {"picture_saturation", "90"}, {"protect_dark_areas", "true"}, {"protect_vivid_colors", "true"},
    {"night_darkness", "55"}, {"open_darkness", "30"}, {"open_character_darkness", "20"}, {"blue_nights", "45"}, {"indoor_darkness", "25"}, {"darkness_0402", "35"}, {"character_darkness_0402", "15"},
    {"detailed_faces", "true"}, {"smooth_models", "true"}, {"pixel_lighting", "true"}, {"scenery_pixel_lighting", "true"},
    {"soft_highlights", "true"}, {"surface_relief", "70"}, {"metal_shine", "80"}, {"energy_lines", "60"},
    {"anisotropic_filtering", "16x"}, {"anti_aliasing", "smaa"}, {"map_distance", "3"},
    {"character_distance", "8"}, {"button_prompts", "playstation"},
    {"hud_scale", "70"}, {"diamond_arts", "true"}, {"diamond_arts_prompts", "true"}, {"chance_art_markers", "false"}, {"detailed_status_icons", "off"}, {"top_enemy_nameplate", "true"}, {"recording_height", "1440"}, {"recording_quality", "high"},
};

Config makeChanged() {
    Config config;
    for (const auto& change : CHANGES) {
        CHECK_NOTE(applySetting(config, change.key, change.value), change.key);
    }
    config.discPath = "/games/a disc = 1; #2.rvz";
    config.saveDir = " spaces at the ends ";
    config.texturePackDir = "C:\\packs\\\xC3\xA9";
    return config;
}

void checkChanged(const Config& config) {
    CHECK(config.discPath == "/games/a disc = 1; #2.rvz");
    CHECK(config.saveDir == " spaces at the ends ");
    CHECK(config.texturePackDir == "C:\\packs\\\xC3\xA9");
    CHECK(config.resolutionScale == 3);
    CHECK(config.aspectMode == AspectMode::Ultrawide);
    CHECK(config.fullscreen);
    CHECK(!config.vsync);
    CHECK(config.fpsMode == FpsMode::Uncapped);
    CHECK(config.fpsOverlay == OverlayCorner::BottomLeft);
    CHECK(!config.asyncShaders);
    CHECK(config.fastLoading);
    CHECK(config.bakedShading == 35);
    CHECK(config.mapBakedShading[monado::maps::find(402)] == 15);
    CHECK(config.mapBakedShading[monado::maps::find(401)] == -1);
    CHECK(config.mapSceneryShadows[monado::maps::find(402)] == 1);
    CHECK(config.mapSceneryShadows[monado::maps::find(401)] == -1);
    CHECK(config.ambientOcclusion == 60);
    CHECK(config.paintedDistance == 70);
    CHECK(config.hazeDistance == 150);
    CHECK(config.softSunsets);
    CHECK(config.backgroundBlur == 45);
    CHECK(config.softFarGrass == 55);
    CHECK(config.ambientOcclusionMethod == OcclusionMethod::Gtao);
    CHECK(config.characterShadows == CharacterShadows::Real);
    CHECK(config.sceneryShadows);
    CHECK(config.movingSun);
    CHECK(config.betterWater);
    CHECK(config.fullReflections);
    CHECK(config.sceneryLamps);
    CHECK(config.sceneryLampShadows);
    CHECK(config.nightDarkness == 55);
    CHECK(config.pictureFinish.glow == 40);
    CHECK(config.pictureFinish.sharpening == 30);
    CHECK(config.pictureFinish.brightness == 110);
    CHECK(config.pictureFinish.contrast == 120);
    CHECK(config.pictureFinish.saturation == 90);
    CHECK(config.pictureFinish.protectDarkAreas && config.pictureFinish.protectVividColors);
    CHECK(config.indoorDarkness == 25);
    CHECK(config.mapCharacterDarkness[monado::maps::find(402)] == 15 && config.mapCharacterDarkness[monado::maps::find(401)] == -1);
    CHECK(config.mapDarkness[monado::maps::find(402)] == 35 && config.mapDarkness[monado::maps::find(401)] == -1);
    CHECK(config.mapSceneryLamps[monado::maps::find(402)] == 1);
    CHECK(config.mapSceneryLamps[monado::maps::find(401)] == -1);
    CHECK(config.detailedFaces);
    CHECK(config.smoothModels);
    CHECK(config.pixelLighting);
    CHECK(config.sceneryPixelLighting);
    CHECK(config.softHighlights);
    CHECK(config.anisotropicFiltering == AnisotropicFiltering::X16);
    CHECK(config.antiAliasing == AntiAliasing::Smaa);
    CHECK(config.mapDistance == 3);
    CHECK(config.characterDistance == 8);
    CHECK(config.texturePacks);
    CHECK(config.controller == Controller::Nunchuk);
    CHECK(config.buttonPrompts == ButtonPrompts::PlayStation);
    CHECK(config.hudScale == 70);
    CHECK(config.diamondArts);
    CHECK(config.diamondArtsPrompts);
    CHECK(!config.chanceArtMarkers);
    CHECK(config.detailedStatusIcons == DetailedStatusIcons::Off);
    CHECK(config.topEnemyNameplate);
    CHECK(config.audioVolume == 0.3f); // to the last bit
    CHECK(config.audioMute);
    CHECK(config.recordingHeight == 1440);
    CHECK(config.recordingQuality == RecordingQuality::High);
    CHECK(config.wideTargeting);
    CHECK(config.checkForUpdates);
    CHECK(config.grassDensity == 8);
    CHECK(config.grassDistance == 5);
    CHECK(config.betterGrass);
}

// Runs first, before anything has called set().
void testDefaultsAreVanilla() {
    CHECK(isVanilla());
    CHECK(!hasUnsavedChanges());
    const Config& config = get();
    CHECK(config.resolutionScale == 1);
    CHECK(config.aspectMode == AspectMode::Vanilla);
    CHECK(config.fpsMode == FpsMode::Vanilla);
    CHECK(config.controller == Controller::Classic);
    CHECK(config.coop == Coop::Off);
    CHECK(config.buttonPrompts == ButtonPrompts::Original);
    CHECK(getCoop() == Coop::Off);
    CHECK(config.hudScale == 100);
    CHECK(getHudScale() == 1.0f);
    CHECK(!config.diamondArts);
    CHECK(!getDiamondArts());
    CHECK(!config.diamondArtsPrompts);
    CHECK(!getDiamondArtsPrompts());
    CHECK(config.chanceArtMarkers);
    CHECK(config.detailedStatusIcons == DetailedStatusIcons::Enhanced);
    CHECK(!config.topEnemyNameplate);
    CHECK(!getTopEnemyNameplate());
    CHECK(getChanceArtMarkers());
    CHECK(config.audioVolume == 1.0f);
    CHECK(config.recordingHeight == 1080);
    CHECK(config.recordingQuality == RecordingQuality::Normal);
    CHECK(config.bakedShading == 100);
    CHECK(config.ambientOcclusion == 0);
    CHECK(config.paintedDistance == 0);
    CHECK(config.hazeDistance == 100);
    CHECK(!config.softSunsets);
    CHECK(config.backgroundBlur == 0);
    CHECK(config.softFarGrass == 0);
    CHECK(config.ambientOcclusionMethod == OcclusionMethod::Standard);
    CHECK(config.characterShadows == CharacterShadows::Round);
    CHECK(!config.sceneryShadows);
    CHECK(!getSceneryShadows(0));
    CHECK(!config.movingSun);
    CHECK(!config.betterWater);
    CHECK(!config.fullReflections);
    CHECK(!getFullReflections());
    CHECK(!getBetterWater());
    CHECK(!config.sceneryLamps);
    CHECK(!config.sceneryLampShadows);
    CHECK(!getSceneryLampShadows());
    CHECK(getRemainingLight(0, false, 0) == 1.0f && getRemainingLight(0, true, 0) == 1.0f);
    CHECK(!getSceneryLamps(monado::maps::find(701)));
    CHECK(!config.detailedFaces);
    CHECK(!config.smoothModels);
    CHECK(!getDetailedFaces());
    CHECK(!config.pixelLighting);
    CHECK(!getPixelLighting());
    CHECK(!config.sceneryPixelLighting);
    CHECK(!getSceneryPixelLighting());
    CHECK(!config.softHighlights);
    CHECK(!getSoftHighlights());
    CHECK(config.anisotropicFiltering == AnisotropicFiltering::Off);
    CHECK(config.antiAliasing == AntiAliasing::Off);
    CHECK(config.mapDistance == 1);
    CHECK(config.characterDistance == 1);
    CHECK(getCharacterDistance() == 1);
    CHECK(getAntiAliasing() == AntiAliasing::Off);
    CHECK(getMapDistance() == 1);
    CHECK(getCharacterShadows() == CharacterShadows::Round);
    CHECK(getBakedShading(-1, false) == 100);
    CHECK(getAmbientOcclusion() == 0);
    CHECK(!config.texturePacks);
    CHECK(!config.wideTargeting);
    CHECK(!getWideTargeting());
    CHECK(config.pictureFinish.isVanilla() && getPictureFinish().isVanilla());
    CHECK(!config.pictureFinish.protectDarkAreas && !config.pictureFinish.protectVividColors);
    CHECK(!config.checkForUpdates);
    CHECK(config.grassDensity == 1);
    CHECK(config.grassDistance == 1);
    CHECK(!config.betterGrass);
    CHECK(!getBetterGrass());
}

void testIniRoundTrip() {
    const Config changed = makeChanged();
    Config parsed;
    Warnings warnings;
    applyIni(parsed, toIni(changed), warnings);
    CHECK(warnings.empty());
    checkChanged(parsed);
    CHECK(toIni(parsed) == toIni(changed));

    // Who plays along is for one session only
    applyIni(parsed, "second_player = keyboard\n", warnings);
    CHECK(warnings.empty() && parsed.coop == Coop::Keyboard);
    CHECK(toIni(parsed) == toIni(changed));

    Config defaults = changed;
    applyIni(defaults, toIni(Config{}), warnings);
    CHECK(warnings.empty());
    // Of older versions, which are part of the profile's mode now
    applyIni(defaults, "transmog = true\nLoadouts = true\nexpert_mode = 1\nbattle_character_swap = x\nfix_cnt_atk_bug=\n", warnings);
    CHECK(warnings.empty());
    applyIni(defaults, "transmog\n", warnings); // no setting at all
    CHECK(warnings.size() == 1);
    warnings.clear();
    CHECK(toIni(defaults) == toIni(Config{})); // so the file has every setting
}

void testFiles() {
    const test::TempDir dir;
    const std::filesystem::path path = dir.path() / "new" / "monado.ini";
    Warnings warnings;

    // The first start writes the defaults
    const Config first = load(path.u8string(), CommandLine{}, lookupNothing, warnings);
    CHECK(warnings.empty());
    CHECK(toIni(first) == toIni(Config{}));
    CHECK(readFile(path) == toIni(Config{}));

    CHECK(saveIni(path.u8string(), makeChanged()));
    checkChanged(load(path.u8string(), CommandLine{}, lookupNothing, warnings));
    CHECK(warnings.empty());

    // An existing file stays as it is, wrong lines included
    const std::string text = "\xEF\xBB\xBFresolution_scale = 2\r\n; comment\r\n[video]\r\nVSYNC=off\r\n"
                             "nonsense\r\nresolution_scale = 9\r\nno_such_key = 1\r\n";
    writeFile(path, text);
    const Config edited = load(path.u8string(), CommandLine{}, lookupNothing, warnings);
    CHECK(edited.resolutionScale == 2);
    CHECK(!edited.vsync);
    if (CHECK(warnings.size() == 3)) {
        CHECK(warnings[0].find("line 5") == 0);
    }
    CHECK(readFile(path) == text);

    // A directory is no file to write
    CHECK(!saveIni(dir.path().u8string(), Config{}));
    // No file at all
    warnings.clear();
    CHECK(toIni(load("", CommandLine{}, lookupNothing, warnings)) == toIni(Config{}));
    CHECK(warnings.empty());
}

void testBadValues() {
    const struct {
        const char* key;
        const char* value;
    } bad[] = {
        {"resolution_scale", "0"}, {"resolution_scale", "5"},   {"resolution_scale", "2x"},
        {"resolution_scale", ""},  {"audio_volume", "1.01"},    {"audio_volume", "-0.1"},
        {"audio_volume", "nan"},   {"aspect_ratio", "16:10"},   {"fullscreen", "maybe"},
        {"controller", "gamecube"}, {"second_player", "2"}, {"button_prompts", "gamecube"}, {"detailed_status_icons", "true"}, {"hud_scale", "49"}, {"hud_scale", "126"}, {"fps_mode", "59"}, {"fps_overlay", "centre"},
        {"grass_density", "0"},    {"grass_density", "9"},      {"grass_distance", "0"},
        {"grass_distance", "6"},
        {"darkness_0402", "-1"}, {"darkness_0402", "71"}, {"baked_shading_0402", "-1"}, {"baked_shading_0402", "101"}, {"baked_shading_0403", "50"},
        {"baked_shading_402", "50"}, {"baked_shading_ 402", "50"}, {"baked_shading_", "50"}, {"scenery_shadows_0402", "2"}, {"scenery_shadows_0403", "true"},
        {"scenery_lamps_0402", "2"}, {"scenery_lamps", "auto"},
        {"baked_shading", "-1"},   {"baked_shading", "101"},    {"ambient_occlusion", "101"},
        {"ambient_occlusion", "low"}, {"ambient_occlusion_method", "hbao"},
        {"character_shadows", "1"}, {"detailed_faces", "high"}, {"smooth_models", "high"},
        {"character_shadows", "1"}, {"anisotropic_filtering", "4x"}, {"anti_aliasing", "true"},
        {"map_distance", "0"},     {"map_distance", "4"},
        {"character_distance", "0"}, {"character_distance", "9"},
        {"no_such_key", "1"},
    };
    for (const auto& entry : bad) {
        Config config;
        const std::string note = std::string(entry.key) + " = " + entry.value;
        CHECK_NOTE(!applySetting(config, entry.key, entry.value), note);
        CHECK_NOTE(toIni(config) == toIni(Config{}), note);
    }
}

void testPrecedence() {
    const test::TempDir dir;
    const std::filesystem::path path = dir.path() / "monado.ini";
    writeFile(path, "disc = \"ini.rvz\"\nresolution_scale = 2\ncontroller = nunchuk\nvsync = false\n");
    s_environment = {{"MONADO_RES_SCALE", "3"}, {"MONADO_DISC_PATH", "env.rvz"},
                     {"MONADO_VSYNC", ""}, {"MONADO_AUDIO_VOLUME", "loud"}};
    Warnings warnings;

    const CommandLine none = parse({});
    CHECK(none.error.empty());
    const Config environment = load(path.u8string(), none, lookup, warnings);
    CHECK(environment.resolutionScale == 3);                 // environment > file
    CHECK(environment.discPath == "env.rvz");
    CHECK(environment.controller == Controller::Nunchuk);    // file > default
    CHECK(!environment.vsync);                               // an empty variable is not set
    CHECK(environment.audioVolume == 1.0f);                  // a wrong one is ignored
    CHECK(warnings.size() == 1);

    const CommandLine options = parse({"--res-scale", "4", "--disc=cli.rvz", "--fullscreen", "-psn_0_1"});
    CHECK(options.error.empty());
    warnings.clear();
    const Config all = load(path.u8string(), options, lookup, warnings);
    CHECK(all.resolutionScale == 4);                         // command line > environment
    CHECK(all.discPath == "cli.rvz");
    CHECK(all.fullscreen);
    CHECK(all.controller == Controller::Nunchuk);

    // A directory of files in the environment beats the disc image of the file
    s_environment = {{"MONADO_DATA_DIR", "files"}};
    CHECK(load(path.u8string(), none, lookup, warnings).discPath.empty());
    s_environment.clear();
}

void testCommandLine() {
    CHECK(parse({"--help"}).help);
    CHECK(parse({"-h"}).help);
    CHECK(parse({"--version"}).version);
    CHECK(parse({"--config", "a.ini"}).configPath == "a.ini");
    CHECK(parse({"--config=a.ini"}).configPath == "a.ini");
    CHECK(!parse({"--no-such-option"}).error.empty());
    CHECK(!parse({"--res-scale", "9"}).error.empty());
    CHECK(!parse({"--res-scale"}).error.empty());
    CHECK(!parse({"--disc", "--fullscreen"}).error.empty());
    CHECK(!parse({"--save-dir="}).error.empty());
}

void testRuntimeChanges() {
    const test::TempDir dir;
    const std::filesystem::path path = dir.path() / "monado.ini";

    // Of this run: the file's settings and those of a command line
    Config file;
    file.discPath = "file.rvz";
    file.saveDir = "saves";
    file.texturePackDir = "packs";
    Config running = file;
    running.discPath = "cli.rvz";
    set(running);
    setFile(path.u8string(), file);
    CHECK(getFilePath() == path.u8string());
    CHECK(isVanilla()); // the paths do not count

    for (const char* key : {"disc", "save_dir", "texture_pack_dir"}) {
        CHECK_NOTE(!change(key, "elsewhere"), key);
        CHECK_NOTE(!change(key, ""), key);
    }
    CHECK(!change("resolution_scale", "7"));
    CHECK(!change("no_such_key", "1"));
    CHECK(get().discPath == "cli.rvz");
    CHECK(get().saveDir == "saves");
    CHECK(get().texturePackDir == "packs");
    CHECK(!hasUnsavedChanges());
    CHECK(isVanilla());

    // Who plays along is not saved, and stays when the settings are reset
    CHECK(change("second_player", "gamepads"));
    CHECK(get().coop == Coop::Gamepads);
    CHECK(!hasUnsavedChanges());
    CHECK(isVanilla());
    resetToVanilla();
    CHECK(get().coop == Coop::Gamepads);
    CHECK(change("second_player", "off"));

    // Every other setting counts
    for (const auto& entry : CHANGES) {
        CHECK_NOTE(change(entry.key, entry.value), entry.key);
        CHECK_NOTE(!isVanilla(), entry.key);
        CHECK_NOTE(hasUnsavedChanges(), entry.key);
        resetToVanilla();
        CHECK_NOTE(isVanilla(), entry.key);
    }
    CHECK(get().discPath == "cli.rvz");
    CHECK(get().texturePackDir == "packs");

    // What the threads of the game read follows each way to change a setting
    CHECK(change("baked_shading", "40"));
    CHECK(change("ambient_occlusion", "70"));
    CHECK(getBakedShading(-1, false) == 40);
    CHECK(getAmbientOcclusion() == 70);
    CHECK(change("ambient_occlusion_method", "gtao"));
    CHECK(getAmbientOcclusionMethod() == OcclusionMethod::Gtao);
    CHECK(change("character_shadows", "real"));
    CHECK(change("anti_aliasing", "fxaa"));
    CHECK(change("fps_mode", "60"));
    CHECK(get().fpsMode == FpsMode::Sixty);
    CHECK(change("fps_mode", "60-blended"));
    CHECK(get().fpsMode == FpsMode::SixtyBlended);
    CHECK(change("fps_mode", "vanilla"));
    CHECK(change("map_distance", "2"));
    CHECK(change("character_distance", "4"));
    CHECK(getCharacterDistance() == 4);
    CHECK(getAntiAliasing() == AntiAliasing::Fxaa);
    CHECK(getMapDistance() == 2);
    CHECK(getCharacterShadows() == CharacterShadows::Real);
    // Where the scenery casts shadows there is no painted light
    const int map = monado::maps::find(2401), other = monado::maps::find(501);
    CHECK(getBakedShading(map, false) == 40 && getBakedShading(map, true) == 40);
    CHECK(change("scenery_shadows", "true"));
    CHECK(getSceneryShadows(map) && !hasSceneryShadowsIndoors(map) && !getSceneryShadows(-1));
    // The sun moves only where the scenery casts shadows
    CHECK(!getMovingSun(map) && change("moving_sun", "true") && getMovingSun(map) && !getMovingSun(-1));
    CHECK(change("scenery_shadows_2401", "false") && !getMovingSun(map) && getMovingSun(other));
    CHECK(change("scenery_shadows_2401", "auto") && change("scenery_shadows", "false") && !getMovingSun(map));
    CHECK(change("scenery_shadows", "true") && change("moving_sun", "false") && !getMovingSun(map));
    CHECK(getBakedShading(map, false) == 0 && getBakedShading(map, true) == 40);
    CHECK(getBakedShading(-1, false) == 40);
    CHECK(change("scenery_shadows_2401", "true"));
    CHECK(hasSceneryShadowsIndoors(map) && getBakedShading(map, true) == 0);
    CHECK(change("scenery_shadows_2401", "false"));
    CHECK(!getSceneryShadows(map) && getSceneryShadows(other) && getBakedShading(map, false) == 40);
    CHECK(change("scenery_shadows_2401", "true"));
    CHECK(change("scenery_shadows", "false"));
    CHECK(!getSceneryShadows(map) && !hasSceneryShadowsIndoors(map) && getBakedShading(map, true) == 40);
    CHECK(change("scenery_shadows", "true"));
    CHECK(change("baked_shading_2401", "75"));
    CHECK(getBakedShading(map, false) == 75 && getBakedShading(map, true) == 75);
    CHECK(getBakedShading(other, false) == 0);
    CHECK(change("baked_shading_2401", "Auto"));
    CHECK(getBakedShading(map, false) == 0);
    // Lamps take the place of the painted light indoors, on the maps that they are made for
    const int village = monado::maps::find(701);
    CHECK(change("scenery_shadows", "false"));
    CHECK(change("scenery_lamps", "true"));
    CHECK(getSceneryLamps(village) && !getSceneryLamps(map) && !getSceneryLamps(-1));
    CHECK(change("better_water", "true"));
    CHECK(getBetterWater());
    CHECK(change("better_water", "false"));
    CHECK(!getBetterWater());
    CHECK(getBakedShading(village, true) == 0 && getBakedShading(village, false) == 40);
    CHECK(change("baked_shading", "100"));
    CHECK(getBakedShading(village, true) == 0 && getBakedShading(village, false) == 100);
    CHECK(change("baked_shading_0701", "30"));
    CHECK(getBakedShading(village, true) == 30);
    // The village has shadows inside too, but only together with its lamps
    CHECK(change("scenery_shadows", "true"));
    CHECK(hasSceneryShadowsIndoors(village));
    const int mine = monado::maps::find(402);
    CHECK(getSceneryLamps(mine) && getBakedShading(mine, true) == 0);
    CHECK(getSceneryShadows(mine) && !hasSceneryShadowsIndoors(mine)); // the sky does not shine in
    // Not all of the painted light of this cave is from its lamps
    const int cave = monado::maps::find(201);
    CHECK(getSceneryLamps(cave) && getBakedShading(cave, true) == 55 && getBakedShading(cave, false) == 0);
    CHECK(change("baked_shading", "20") && getBakedShading(cave, true) == 20); // never more than for all
    CHECK(change("baked_shading", "100") && change("scenery_shadows_0201", "true") && getBakedShading(cave, true) == 0);
    CHECK(change("scenery_shadows_0201", "auto"));
    CHECK(change("scenery_lamps", "false"));
    CHECK(!hasSceneryShadowsIndoors(village));
    CHECK(change("scenery_lamps", "true"));
    CHECK(change("scenery_shadows", "false"));
    CHECK(change("baked_shading_0701", "auto"));
    CHECK(change("baked_shading", "40"));
    CHECK(getBakedShading(map, true) == 40);
    // Darkness follows the night outdoors and in the village, and is the same all day in caves
    const int hour = 3600;
    Config dark = get();
    dark.nightDarkness = 50;
    dark.indoorDarkness = 20;
    set(dark);
    CHECK(getRemainingLight(map, false, 0) == 0.5f && getRemainingLight(map, false, 12 * hour) == 1.0f);
    CHECK(getRemainingLight(map, false, 19 * hour) == 0.75f && getRemainingLight(map, false, 6 * hour) == 0.75f);
    CHECK(getRemainingLight(map, true, 0) == 0.8f && getRemainingLight(map, true, 12 * hour) == 0.8f);
    // The village is also darker by day with its lamps, except at its top
    CHECK(getRemainingLight(village, true, 0) == 0.5f && getRemainingLight(village, true, 12 * hour) == 0.75f);
    CHECK(getRemainingLight(village, false, 12 * hour) == 1.0f);
    CHECK(change("night_darkness", "70") && !change("night_darkness", "71") && !change("indoor_darkness", "71"));
    CHECK(getRemainingLight(map, false, 0) > 0.29f && getRemainingLight(map, true, 0) == 0.8f);
    // The mine is darker with its lamps
    const auto isNear = [](float value, float wanted) { return std::abs(value - wanted) < 0.001f; };
    CHECK(getSceneryLamps(mine) && isNear(getRemainingLight(mine, true, 0), 0.7f) && getRemainingLight(mine, false, 12 * hour) == 1.0f);
    // Two maps that are dark all day darken the characters less, the others the same
    CHECK(change("indoor_darkness", "0"));
    const int cavern = monado::maps::find(201), city = monado::maps::find(1901);
    for (const int hours : {0, 12}) {
        CHECK(isNear(getRemainingLight(cavern, true, hours * hour), 0.66f));
        CHECK(isNear(getRemainingModelLight(cavern, true, hours * hour), 0.86f));
        CHECK(isNear(getRemainingLight(city, true, hours * hour), 0.7f));
        CHECK(isNear(getRemainingModelLight(city, true, hours * hour), 0.8f));
    }
    CHECK(getRemainingModelLight(cavern, false, 12 * hour) == 1.0f);
    for (const int id : {402, 701, 2001}) {
        const int same = monado::maps::find(id);
        CHECK(getRemainingModelLight(same, true, 12 * hour) == getRemainingLight(same, true, 12 * hour));
    }
    CHECK(change("indoor_darkness", "20"));
    // Colony 9 at night, but not in its houses
    const int colony = monado::maps::find(101);
    CHECK(change("night_darkness", "0") && change("open_darkness", "70") && isNear(getRemainingLight(colony, false, 0), 0.4f));
    // Colony 6 gets there with its houses
    const int ruins = monado::maps::find(401);
    monado::maps::s_rebuilt = 0.0f;
    CHECK(isNear(getRemainingLight(ruins, false, 0), 0.75f) && isNear(getRemainingModelLight(ruins, false, 0), 1.0f - 0.25f * 35 / 60));
    monado::maps::s_rebuilt = 0.5f;
    CHECK(isNear(getRemainingLight(ruins, false, 0), 0.57f));
    monado::maps::s_rebuilt = 1.0f;
    // The characters are darkened less everywhere
    for (const int id : {101, 401, 501, 601, 1101}) {
        const int map = monado::maps::find(id);
        CHECK(isNear(getRemainingLight(map, false, 0), 0.4f) && getRemainingLight(map, false, 12 * hour) == 1.0f);
        CHECK(isNear(getRemainingModelLight(map, false, 0), 0.65f));
    }
    // Makna Forest and its characters
    const int forest = monado::maps::find(601);
    // Far from its lamps both are as dark, but never darker than close to them
    CHECK(change("open_darkness", "25") && isNear(getRemainingLight(forest, false, 0), 0.75f));
    CHECK(isNear(getRemainingLightAtLamps(forest, false, 0), 0.4f) && getRemainingLight(forest, false, 12 * hour) == 1.0f);
    CHECK(isNear(getRemainingModelLight(forest, false, 0, 0.0f), 0.75f) && isNear(getRemainingModelLight(forest, false, 0, 0.5f), 0.7f));
    CHECK(isNear(getRemainingModelLight(forest, false, 0), 0.65f) && getRemainingModelLight(forest, true, 0, 0.0f) == 0.8f);
    CHECK(change("open_character_darkness", "10") && isNear(getRemainingModelLight(forest, false, 0, 0.0f), 0.9f));
    CHECK(isNear(getRemainingLight(forest, false, 0), 0.75f) && change("open_character_darkness", "25"));
    CHECK(change("darkness_0601", "20") && isNear(getRemainingLight(forest, false, 0), 0.8f) && change("darkness_0601", "auto"));
    CHECK(getNightTint(forest, false, 0)[2] == 1.0f && change("blue_nights", "50") && getNightTint(forest, false, 0)[2] > 1.2f);
    CHECK(getNightTint(monado::maps::find(1301), false, 0)[2] == 1.0f && getNightTint(-1, false, 0)[2] > 1.2f);
    CHECK(getNightTint(forest, false, 12 * hour)[2] == 1.0f && getNightTint(forest, true, 0)[2] == 1.0f);
    // Model night tint & moonlight softening are gated by scenery_lamps, outdoor maps, and night time
    const auto fullTint = getNightTint(colony, false, 0);
    const auto openModelTint = getModelNightTint(colony, false, 0, 0.0f);
    const auto nearModelTint = getModelNightTint(colony, false, 0, 1.0f);
    CHECK(openModelTint[2] > 1.0f && openModelTint[2] < fullTint[2]);
    CHECK(nearModelTint[2] > 1.0f && nearModelTint[2] < openModelTint[2]);
    CHECK(getModelNightTint(colony, false, 12 * hour, 0.5f)[2] == 1.0f);
    CHECK(getModelNightTint(monado::maps::find(2401), false, 0, 0.0f) == getNightTint(monado::maps::find(2401), false, 0));
    CHECK(getModelMoonlightFactor(colony, false, 12 * hour, 1.0f) == 1.0f);
    CHECK(getModelMoonlightFactor(colony, true, 0, 1.0f) == 1.0f);
    CHECK(getModelMoonlightFactor(cavern, false, 0, 1.0f) == 1.0f); // closed map never dimmed as outdoor moonlight
    CHECK(getModelMoonlightFactor(colony, false, 0, 0.0f) < 1.0f);
    CHECK(getModelMoonlightFactor(colony, false, 0, 1.0f) < getModelMoonlightFactor(colony, false, 0, 0.0f));
    CHECK(change("scenery_lamps", "false"));
    CHECK(getModelNightTint(colony, false, 0, 0.0f) == fullTint && getModelNightTint(colony, false, 0, 1.0f) == fullTint);
    CHECK(getModelMoonlightFactor(colony, false, 0, 1.0f) == 1.0f);
    CHECK(change("scenery_lamps", "true"));
    CHECK(!change("blue_nights", "101") && change("blue_nights", "0") && change("open_darkness", "70"));
    CHECK(isNear(getRemainingLight(forest, false, 0), 0.4f) && isNear(getRemainingModelLight(forest, false, 0), 0.65f));
    CHECK(getRemainingModelLight(forest, false, 12 * hour) == 1.0f && getRemainingModelLight(forest, true, 0) == 0.8f);
    CHECK(isNear(getRemainingModelLight(colony, false, 0), 0.65f) && getRemainingModelLight(-1, true, 0) == 0.8f);
    CHECK(change("darkness_0601", "20") && isNear(getRemainingModelLight(forest, false, 0), 1.0f - 0.2f * 35 / 60));
    CHECK(change("character_darkness_0601", "10") && !change("character_darkness_0601", "71"));
    CHECK(isNear(getRemainingLight(forest, false, 0), 0.8f) && isNear(getRemainingModelLight(forest, false, 0), 0.9f));
    CHECK(isNear(getRemainingModelLight(forest, true, 0), 0.9f) && getRemainingLight(forest, true, 0) == 0.8f);
    CHECK(change("darkness_0601", "auto") && change("character_darkness_0601", "auto"));
    CHECK(change("scenery_lamps_0601", "false") && getRemainingModelLight(forest, false, 0) == 1.0f);
    CHECK(change("scenery_lamps_0601", "auto"));
    // A map's own value for characters is only for them, with or without lamps
    CHECK(change("character_darkness_0402", "0") && getRemainingModelLight(mine, true, 0) == 1.0f);
    CHECK(isNear(getRemainingLight(mine, true, 0), 0.7f) && change("character_darkness_0402", "auto"));
    CHECK(isNear(getRemainingModelLight(mine, true, 0), 0.7f));
    CHECK(isNear(getRemainingLight(monado::maps::find(1101), false, 0), 0.4f));
    CHECK(getRemainingLight(colony, false, 12 * hour) == 1.0f && getRemainingLight(colony, true, 0) == 0.8f);
    CHECK(change("night_darkness", "70") && isNear(getRemainingLight(colony, false, 0), 0.3f));
    CHECK(change("darkness_0101", "0") && getRemainingLight(colony, false, 0) == 1.0f && change("darkness_0101", "auto"));
    CHECK(change("indoor_darkness", "40") && isNear(getRemainingLight(mine, true, 0), 0.6f));
    CHECK(change("indoor_darkness", "20") && change("darkness_0402", "0") && getRemainingLight(mine, true, 0) == 1.0f);
    CHECK(change("darkness_0402", "auto") && change("scenery_lamps", "false") && getRemainingLight(mine, true, 0) == 0.8f);
    CHECK(change("scenery_lamps", "true"));
    // A map's own value is in the place of both
    CHECK(change("darkness_2401", "50") && !change("darkness_2401", "71"));
    CHECK(getRemainingLight(map, true, 0) == 0.5f && getRemainingLight(map, false, 0) == 0.5f);
    CHECK(getRemainingLight(map, false, 12 * hour) == 1.0f && getRemainingLight(other, true, 0) == 0.8f);
    CHECK(getRemainingLight(-1, true, 0) == 0.8f);
    CHECK(change("darkness_2401", "0") && getRemainingLight(map, true, 0) == 1.0f);
    CHECK(change("darkness_2401", "auto") && getRemainingLight(map, true, 0) == 0.8f);
    CHECK(change("scenery_lamps_0701", "false"));
    CHECK(change("scenery_lamps_2401", "true"));
    CHECK(!getSceneryLamps(village) && getSceneryLamps(map));
    CHECK(change("scenery_lamps", "false"));
    CHECK(!getSceneryLamps(map));
    CHECK(change("scenery_shadows", "true"));
    CHECK(change("detailed_faces", "true"));
    CHECK(change("smooth_models", "true") && getSmoothModels());
    CHECK(getDetailedFaces());
    CHECK(change("pixel_lighting", "true"));
    CHECK(getPixelLighting());
    CHECK(change("scenery_pixel_lighting", "true"));
    CHECK(getSceneryPixelLighting());
    CHECK(change("surface_relief", "100") && !change("surface_relief", "101") && getSurfaceRelief() == 100);
    CHECK(change("metal_shine", "50") && !change("metal_shine", "-1") && getMetalShine() == 50);
    CHECK(change("energy_lines", "100") && !change("energy_lines", "101") && getEnergyLines() == 100);
    CHECK(change("soft_highlights", "true"));
    CHECK(getSoftHighlights());
    CHECK(change("better_grass", "true"));
    CHECK(getBetterGrass());
    CHECK(change("glow", "100") && !change("glow", "101") && !change("sharpening", "-1"));
    CHECK(change("picture_contrast", "150") && !change("picture_contrast", "151") && !change("picture_saturation", "49"));
    CHECK(change("protect_dark_areas", "true") && getPictureFinish().protectDarkAreas);
    CHECK(!getPictureFinish().protectVividColors);
    CHECK(change("protect_vivid_colors", "true") && getPictureFinish().protectVividColors);
    CHECK(getPictureFinish().glow == 100 && getPictureFinish().contrast == 150);
    CHECK(change("wide_targeting", "true"));
    CHECK(getWideTargeting());
    resetToVanilla();
    CHECK(!getDetailedFaces());
    CHECK(!getPixelLighting());
    CHECK(!getSceneryPixelLighting());
    CHECK(getSurfaceRelief() == 0 && getMetalShine() == 0 && getEnergyLines() == 0);
    CHECK(!getSoftHighlights());
    CHECK(getBakedShading(-1, false) == 100);
    CHECK(getBakedShading(map, false) == 100 && getBakedShading(map, true) == 100);
    CHECK(getAmbientOcclusion() == 0);
    CHECK(getAmbientOcclusionMethod() == OcclusionMethod::Standard);
    CHECK(getCharacterShadows() == CharacterShadows::Round);
    set(running);
    CHECK(getBakedShading(-1, false) == running.bakedShading);

    // Only changes go to the file, not the command line
    CHECK(change("resolution_scale", "2"));
    CHECK(save());
    CHECK(!hasUnsavedChanges());
    Warnings warnings;
    const Config saved = load(path.u8string(), CommandLine{}, lookupNothing, warnings);
    CHECK(warnings.empty());
    CHECK(saved.resolutionScale == 2);
    CHECK(saved.discPath == "file.rvz");
    CHECK(saved.saveDir == "saves");

    // Without a file the changes stay unsaved
    setFile("", file);
    CHECK(save()); // nothing to do
    CHECK(change("vsync", "false"));
    CHECK(!save());
    CHECK(hasUnsavedChanges());
}

void testGraphicsPresets() {
    Config config;
    CHECK(findGraphicsPreset(config) == 0); // Vanilla has the defaults
    CHECK(applySetting(config, "glow", "40"));
    CHECK(applySetting(config, "resolution", "1920x1080"));
    const std::string before = toIni(config);
    for (int i = 0; i < GRAPHICS_PRESET_COUNT; i++) {
        CHECK_NOTE(applyGraphicsPreset(config, i), getGraphicsPresetName(i)); // all names and values exist
        CHECK_NOTE(findGraphicsPreset(config) == i, getGraphicsPresetName(i)); // no two are the same
    }
    CHECK(config.pictureFinish.glow == 40);
    CHECK(config.resolutionScale == AUTO_RESOLUTION_SCALE);
    config.mapDistance = 2;
    CHECK(findGraphicsPreset(config) == -1);
    CHECK(applyGraphicsPreset(config, 0));
    CHECK(toIni(config) == before);

    // In the file as well
    set(Config{});
    setFile("", Config{});
    CHECK(changeToGraphicsPreset(2));
    CHECK(findGraphicsPreset(get()) == 2);
    CHECK(hasUnsavedChanges());
    set(Config{});
    setFile("", Config{});
}

void testDrawBufferScale() {
    Config config;
    CHECK(getDrawBufferScale(config, 1) == 1);
    CHECK(getDrawBufferScale(config, 2) == 2);
    CHECK(applyGraphicsPreset(config, 1));
    CHECK(getDrawBufferScale(config, 1) == 2 && getDrawBufferScale(config, 2) == 3);
    CHECK(applyGraphicsPreset(config, 3));
    CHECK(getDrawBufferScale(config, 1) == 4 && getDrawBufferScale(config, 2) == 5);
    config.grassDistance = 2;
    CHECK(getDrawBufferScale(config, 1) == 3 && getDrawBufferScale(config, 2) == 4);
}

void testResolutionScale() {
    Config config;
    CHECK(applySetting(config, "resolution_scale", "Auto"));
    CHECK(config.resolutionScale == AUTO_RESOLUTION_SCALE);
    Config read;
    Warnings warnings;
    applyIni(read, toIni(config), warnings);
    CHECK(warnings.empty() && read.resolutionScale == AUTO_RESOLUTION_SCALE);

    CHECK(getResolutionScale(3, 3840, 2160) == 3);
    const auto automatic = [](int width, int height) { return getResolutionScale(AUTO_RESOLUTION_SCALE, width, height); };
    CHECK(automatic(640, 480) == 4);
    CHECK(automatic(1280, 720) == 3);
    CHECK(automatic(1920, 1080) == 2);
    CHECK(automatic(1920, 1200) == 2);
    CHECK(automatic(2560, 1440) == 1);
    CHECK(automatic(3440, 1440) == 1);
    CHECK(automatic(7680, 4320) == 1);
    CHECK(automatic(0, 0) >= 1); // before there is a window
}

} // namespace

int main() {
    testDefaultsAreVanilla();
    testIniRoundTrip();
    testFiles();
    testBadValues();
    testPrecedence();
    testCommandLine();
    testRuntimeChanges();
    testGraphicsPresets();
    testDrawBufferScale();
    testResolutionScale();
    return test::finish("test_config");
}
