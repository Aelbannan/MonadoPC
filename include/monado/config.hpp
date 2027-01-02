#pragma once

// The settings of the PC version: monado.ini, environment variables and the command line.
// Every default is the behavior of the Wii version, but for asyncShaders.
//
// Usable from every part of the project: only needs the standard library.

#include <array>
#include <string>
#include <vector>

#include "maps.hpp"

namespace monado {
namespace config {

enum class Controller { Classic, Nunchuk };

// The shape of the picture in the window; what is left of the window stays black. Auto fills the
// window. Auto and Ultrawide show more of the scene instead of stretching it, and keep the menus in
// a 16:9 area in the middle. Standard still squeezes the picture, which is made for 16:9.
// Enhanced: on in Enhanced profiles, off in Vanilla ones
enum class DetailedStatusIcons { Enhanced, On, Off };
enum class AspectMode { Vanilla, Auto, Ultrawide, Standard };

// Uncapped runs the game as fast as the PC can. The game counts time in frames, so all of it
// speeds up, not only the picture. Sixty draws each update of the game twice, the second time with
// everything moved on by half an update. SixtyBlended draws what is halfway to the new update first.
enum class FpsMode { Vanilla, Uncapped, Sixty, SixtyBlended };

// How ambient occlusion is found. Standard adds up what rises over a surface, Gtao (ground truth
// ambient occlusion) measures how much of the sky each point sees.
enum class OcclusionMethod { Standard, Gtao };

// The shadows under characters. Round is the blob of the Wii, Real has their shape.
enum class CharacterShadows { Round, Real };

// How many samples textures get that are seen at an angle. Off is the game's own choice.
enum class AnisotropicFiltering { Off, X8, X16 };

// How jagged edges are blended in the finished picture of the scene, before the menus are drawn over it.
enum class AntiAliasing { Off, Fxaa, Smaa };

enum class RecordingQuality { Normal, High };

// Who steers the second member of the party. Off is the computer, as on the Wii. Gamepads is a second person
// with a second gamepad; Keyboard one with the keyboard, while the first person has the only gamepad.
enum class Coop { Off, Gamepads, Keyboard };

// Whose buttons the game shows in its menus and hints. Original are those of the Wii, Automatic those of the
// device that was used last.
enum class ButtonPrompts { Original, Automatic, Xbox, PlayStation, Switch, Keyboard };

enum class OverlayCorner { Off, TopLeft, TopRight, BottomLeft, BottomRight };

// Makes spider-like enemies (Arachnos, Arachno Queens, Antols, Antol Kings) less creepy.
// HideLegs collapses their leg bones cleanly; FriendlySlime replaces them with a painterly slime on two short legs.
enum class ArachnophobiaMode { Off, HideLegs, FriendlySlime };

// Changes to the finished picture of the scene, not to the menus. In percent.
constexpr int MIN_PICTURE_LEVEL = 50;
constexpr int MAX_PICTURE_LEVEL = 150;
struct PictureFinish {
    int glow = 0; // these from 0 to 100
    int sharpening = 0;
    int brightness = 100; // these from MIN_PICTURE_LEVEL to MAX_PICTURE_LEVEL
    int contrast = 100;
    int saturation = 100;
    bool protectDarkAreas = false;   // from getting too dark by the brightness and contrast
    bool protectVividColors = false; // from getting too strong by the saturation

    // Both protections do nothing on their own.
    bool isVanilla() const {
        return glow == 0 && sharpening == 0 && brightness == 100 && contrast == 100 && saturation == 100;
    }
};

// Of nightDarkness and indoorDarkness. The lamps brighten the picture of the scenery, which has too few shades beyond.
constexpr int MAX_DARKNESS = 70;

// Stands for the largest multiple with about as many pixels as 4K, see getResolutionScale.
constexpr int AUTO_RESOLUTION_SCALE = 0;

struct Config {
    // Settings of single maps, by the index in maps::MAPS. -1 stands for automatic.
    struct MapValues : std::array<int, maps::MAP_COUNT> {
        MapValues() { fill(-1); }
    };

    // Where the game's files and saves are. Empty: the places that the DVD and NAND code look in.
    std::string discPath;
    std::string saveDir;

    // Of the window when it is not fullscreen, in the units of the system.
    int windowWidth = 1280;
    int windowHeight = 720;
    // Of the internal picture, in multiples of the window's size in pixels. 1 to 4, or AUTO_RESOLUTION_SCALE.
    int resolutionScale = 1;
    AspectMode aspectMode = AspectMode::Vanilla;
    // With an aspectMode that shows more than the Wii: can targets be selected in all of the window? On the Wii,
    // and by default, only in its picture.
    bool wideTargeting = false;
    // Active in both Vanilla and Enhanced profiles. See ArachnophobiaMode.
    ArachnophobiaMode arachnophobiaMode = ArachnophobiaMode::Off;
    bool fullscreen = false;
    bool vsync = true;
    FpsMode fpsMode = FpsMode::Vanilla;
    OverlayCorner fpsOverlay = OverlayCorner::Off;
    bool timingOverlay = false; // what takes time, see timings.hpp
    // Leaves draws with a new shader out until it is compiled, so the game does not stutter. False
    // waits for it: objects are then never missing from the picture, as on the Wii.
    bool asyncShaders = true;
    bool fastLoading = false; // see fast_loading.hpp
    // How much is left of the light and shade that is painted into the colors of the maps, in
    // percent. 100 is the picture of the Wii, 0 gives each surface one brightness.
    int bakedShading = 100;
    MapValues mapBakedShading; // see getBakedShading
    // Darkens corners, creases and the ground under things. In percent, 0 is off.
    int ambientOcclusion = 0;
    OcclusionMethod ambientOcclusionMethod = OcclusionMethod::Standard;
    // Haze over the scenery far away, outdoors, in the color of the game's fog. In percent, 0 is off.
    int paintedDistance = 0;
    // How far away that haze begins and thickens, in percent of its usual distance: 25 to 400.
    int hazeDistance = 100;
    // Lets the brightest colors of the evening sky level off, where the Wii cuts them off into one flat yellow.
    bool softSunsets = false;
    // Of what is behind the characters, while a cutscene shows a face up close. In percent, 0 is off.
    int backgroundBlur = 0;
    CharacterShadows characterShadows = CharacterShadows::Round;
    AnisotropicFiltering anisotropicFiltering = AnisotropicFiltering::Off;
    AntiAliasing antiAliasing = AntiAliasing::Off;
    // How far away the objects of the maps are drawn, in multiples of the Wii's: 1 to 3.
    int mapDistance = 1;
    // How far away enemies and NPCs appear, and how many at once, in multiples of the Wii's: 1 to 8.
    int characterDistance = 1;

    // Shadows of the scenery outdoors, for a few hundred meters, and the light of the game's sun on the ground where its painted light is gone.
    // The Wii only has painted ones there.
    bool sceneryShadows = false;
    MapValues mapSceneryShadows; // 0 or 1, see hasSceneryShadowsIndoors
    // With sceneryShadows, moves the light of the sun and the moon over the sky with the time of day. The Wii's never moves.
    bool movingSun = false;
    // Draws the lakes, rivers and seas anew in the style of the game, with surf, wet sand, froth and mist. Neither the
    // game's textures nor those of a pack are in it.
    bool betterWater = false;
    // With betterWater, draws the scenery a second time for its reflections. Without, it has none.
    bool fullReflections = false;
    // Lights the scenery with the lamps of the map, at each pixel, and takes the light painted into it away indoors. On
    // the Wii they only light characters and objects.
    bool sceneryLamps = false;
    MapValues mapSceneryLamps; // 0 or 1. Automatic: only on maps::hasSceneryLamps
    // Lets the scenery cast shadows from the strongest lamp of sceneryLamps.
    bool sceneryLampShadows = false;
    // How much darker the light of the sky is at night, and all light but that of lamps indoors. In percent up to
    // MAX_DARKNESS, 0 is as on the Wii.
    int nightDarkness = 0;
    PictureFinish pictureFinish;
    int indoorDarkness = 0;
    // At night, of what is far from all lamps, on maps with them. It is never more than the darkness of the map
    int openDarkness = 25;
    int openCharacterDarkness = 25; // the same for characters, enemies and objects
    int blueNights = 0; // percent
    // How deep the surfaces of the scenery seem, from their textures, and how much metal shines on the maps of Mechonis. Percent
    int surfaceRelief = 0;
    int metalShine = 0;
    int energyLines = 0; // on Mechon with a face, percent
    MapValues mapDarkness; // in the place of both
    MapValues mapCharacterDarkness; // the same for characters, enemies and objects only
    // Gives the party the faces of the cutscenes all the time. The Wii shows simpler ones elsewhere.
    bool detailedFaces = false;
    bool smoothModels = false; // curved triangles, see monolib/scn/CurvedTriangles.hpp
    // Lights characters at each pixel, not at each corner of their triangles.
    bool pixelLighting = false;
    // The same for the light of the sun and the moon on the scenery.
    bool sceneryPixelLighting = false;
    // Lets the light on characters level off towards white, where the Wii cuts it off.
    bool softHighlights = false;

    // Replaces the game's textures with the .png and .dds files of a directory, which are named
    // as in Dolphin. An empty path stands for texture_packs in the directory of the user's files.
    bool texturePacks = false;
    std::string texturePackDir;

    // Of the grass and flowers that the game scatters around the camera, in multiples of the Wii's:
    // how many there are on the same ground (1 to 8), and how far away they still grow (1 to 3).
    int grassDensity = 1;
    int grassDistance = 1;
    // Gives that grass darker roots, clumps that do not all face the same way, and real shadows like the ground's.
    bool betterGrass = false;
    // With betterGrass, blends its blades far away into soft patches. In percent, 0 is off.
    int softFarGrass = 0;

    Controller controller = Controller::Classic;
    Coop coop = Coop::Off;
    ButtonPrompts buttonPrompts = ButtonPrompts::Original;
    int hudScale = 100; // in percent, 50 to 125: the size of the displays over the field
    int cameraLockSpeed = 100; // in percent, 50 to 200: Enhanced locked camera tracking speed
    int cameraLockRecenterSpeed = 100; // in percent, 50 to 200: Enhanced locked camera nudge recenter speed
    // Alternate Classic Controller battle scheme: L2/R2 + face buttons cast arts arranged in two
    // diamonds around the talent slot, L1/R1 target, L2/R2 + D-pad issue party orders, R3 resets
    // camera, and L1+R1+R-stick zooms. Off plays like the Wii.
    bool diamondArts = false;
    // Shows small face-button icons on each diamond slot and L2/R2 in the center of each diamond
    // when diamondArts is enabled.
    bool diamondArtsPrompts = false;
    // Marks the arts in the palette whose special effect would take place now with a "!" on a blue badge.
    bool chanceArtMarkers = true;
    DetailedStatusIcons detailedStatusIcons = DetailedStatusIcons::Enhanced; // all buffs and debuffs at once, with their time
    // Pins the selected enemy's nameplate to top-center (XC:DE style) and moves visions to a compact top-right stack.
    bool topEnemyNameplate = false;

    float audioVolume = 1.0f; // 0 to 1
    bool audioMute = false;

    // Of videos, which start with F9. No larger than the game's picture.
    int recordingHeight = 1080; // 720, 1080 or 1440
    RecordingQuality recordingQuality = RecordingQuality::Normal;

    // Asks GitHub for a newer release when the game starts. Without it the game never uses the
    // network by itself.
    bool checkForUpdates = false;

    // Experimental: enables procedural cave dungeon on dedicated Map 2501 (Tephra Cave ma0201 stays untouched).
    bool proceduralCave = false;
    int proceduralCaveSeed = 1337;
};

struct CommandLine {
    struct Setting {
        std::string key; // as in monado.ini
        std::string value;
    };

    std::string configPath; // empty without --config
    bool help = false;
    bool version = false;
    std::vector<Setting> settings;
    std::string error; // not empty if the command line is wrong
};

using Warnings = std::vector<std::string>;
using EnvLookup = const char* (*)(const char* name);

// The name in monado.ini of a setting of one map: getMapKey("baked_shading", 4) is baked_shading_0402.
std::string getMapKey(const std::string& setting, int map);
// Sets one setting by its name in monado.ini. False if there is no such setting or if it does not
// take this value, and then `config` stays as it was.
bool applySetting(Config& config, const std::string& key, const std::string& value);

// Applies the text of an INI file. Lines that make no sense are skipped with a warning.
void applyIni(Config& config, const std::string& text, Warnings& warnings);
void applyEnvironment(Config& config, EnvLookup lookup, Warnings& warnings);
CommandLine parseCommandLine(int argc, const char* const* argv);
const char* getHelpText();

// A commented INI file with these values.
std::string toIni(const Config& config);
// Replaces the file, with the comments of toIni. Creates its directory.
bool saveIni(const std::string& path, const Config& config);

// Command line > environment > INI file > defaults. Creates the INI file with the defaults if it
// does not exist, and never changes one that does. An empty `path` stands for no file.
Config load(const std::string& path, const CommandLine& commandLine, EnvLookup lookup,
            Warnings& warnings);

// The settings of this process: the defaults until set() is called, which has to happen before the
// game starts its threads. After that only the thread of the window changes them, with the
// functions below, and those leave the paths alone.
const Config& get();
void set(const Config& config);

// The multiple that a resolutionScale stands for in a window of this size in pixels, at least 1.
int getResolutionScale(int resolutionScale, int windowWidth, int windowHeight);

// How much memory for vertices, uniforms and such a frame can need with these settings, in multiples of what the Wii's
// picture gets. The most is in the first picture of a map, which draws all shadow maps at once.
int getDrawBufferScale(const Config& config, int players);

// --- Wider and higher views ---

// How much more of the scene the picture shows than the Wii's 16:9 one, in each direction. One of
// them is always 1, and both are for Vanilla and Standard. A perspective projection has its scale
// divided by these. So has a projection of menus, which keeps those in the middle 16:9 of the picture.
struct ViewExtent {
    float x = 1.0f;
    float y = 1.0f;
};

// Any thread may call these two. The aspect is width / height of the window in pixels, for Auto,
// which is 16:9 until the first call. Values that are not a shape are ignored.
void setRuntimeAspect(float aspect);
ViewExtent getViewExtent();

// The settings of these names, for any thread.
// These are for one map, by its index in maps::MAPS or -1. A map can have its own values.
// Automatic: 0 on surfaces outdoors where the scenery casts shadows, and at most 50 indoors where it has the light of
// lamps. The painted shade would come on top of them, and can contradict them.
int getBakedShading(int map, bool isIndoors);
// Off everywhere while scenery_shadows is false.
bool getSceneryShadows(int map);
// Whether the map has them indoors too. Automatic: only where the sky shines in and the lamps give light in the shade.
bool hasSceneryShadowsIndoors(int map);
// Off everywhere while moving_sun is false, and where the map has no scenery_shadows.
bool getMovingSun(int map);
// Off everywhere while scenery_lamps is false.
bool getSceneryLamps(int map);
// For good, on a graphics card that cannot draw them: the map then keeps its painted light.
void disableSceneryLamps();
bool getSceneryLampShadows();
// What is left of the light of the sky, or indoors, at that second of the day.
float getRemainingLight(int map, bool isIndoors, int second);
// The same close to a lamp, which can be less.
float getRemainingLightAtLamps(int map, bool isIndoors, int second);
// How much of the night has set in at that second of the day, 0 in daytime to 1 at night.
float getNightShare(int second);
// What each of the three colors of that light is multiplied with, for bluer nights that are as bright.
std::array<float, 3> getNightTint(int map, bool isIndoors, int second);
// Night tint for characters/models: equals getNightTint unless scenery_lamps is on for the map, in which case it is
// softened and neutralized near warm lamps.
std::array<float, 3> getModelNightTint(int map, bool isIndoors, int second, float closeness = 1.0f);
// Directional moonlight multiplier for characters/models at night on outdoor maps with scenery_lamps, 1.0 otherwise.
float getModelMoonlightFactor(int map, bool isIndoors, int second, float closeness = 1.0f);
// The same for characters, enemies and objects, which can be darkened less than the scenery. `closeness` is that to a lamp,
// 0 to 1: away from all of them they have a darkness of their own.
float getRemainingModelLight(int map, bool isIndoors, int second, float closeness = 1.0f);
int getGrassDensity();
int getGrassDistance();
bool getBetterGrass();
int getAmbientOcclusion();
OcclusionMethod getAmbientOcclusionMethod();
int getPaintedDistance();
int getHazeDistance();
bool getSoftSunsets();
int getBackgroundBlur();
int getSoftFarGrass();
CharacterShadows getCharacterShadows();
bool getDetailedFaces();
bool getSmoothModels();
bool getPixelLighting();
bool getSceneryPixelLighting();
int getSurfaceRelief();
int getMetalShine();
int getEnergyLines();
bool getSoftHighlights();
bool getBetterWater();
bool getFullReflections();
bool getWideTargeting();
ArachnophobiaMode getArachnophobiaMode();
PictureFinish getPictureFinish();
AntiAliasing getAntiAliasing();
int getMapDistance();
int getCharacterDistance();
Coop getCoop();
float getHudScale(); // 1 is the Wii's
float getCameraLockSpeed(); // 0.5 to 2.0 (1.0 is default)
float getCameraLockRecenterSpeed(); // 0.5 to 2.0 (1.0 is default)
bool getDiamondArts();
bool getDiamondArtsPrompts();
bool getChanceArtMarkers();
DetailedStatusIcons getDetailedStatusIcons();
bool getTopEnemyNameplate();
bool getProceduralCave();
int getProceduralCaveSeed();

// --- Changes while the game runs ---

// The file that save() writes, and what is in it. These are not the settings of get(): the command
// line and the environment only count for this run and must not end up in the file.
void setFile(const std::string& path, const Config& contents);
const std::string& getFilePath();

// Changes one setting for this run and for the file. False like applySetting.
bool change(const std::string& key, const std::string& value);
// Every setting but the paths gets its default back.
void resetToVanilla();
bool isVanilla();

// Whether change() or resetToVanilla() did something that save() has not written yet.
bool hasUnsavedChanges();
// Writes the file if there are unsaved changes. False if that failed; the changes stay unsaved.
bool save();

} // namespace config
} // namespace monado
