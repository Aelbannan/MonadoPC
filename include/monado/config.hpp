#pragma once

// The settings of the PC version: monado.ini, environment variables and the command line.
// Every default is the behavior of the Wii version.
//
// Usable from every part of the project: only needs the standard library.

#include <string>
#include <vector>

namespace monado {
namespace config {

enum class Controller { Classic, Nunchuk };

// The shape of the picture in the window; what is left of the window stays black. The game
// always draws for 16:9, so the other shapes stretch its picture. Auto fills the window.
enum class AspectMode { Vanilla, Auto, Ultrawide, Standard };

// Uncapped runs the game as fast as the PC can. The game counts time in frames, so all of it
// speeds up, not only the picture.
enum class FpsMode { Vanilla, Uncapped };

enum class OverlayCorner { Off, TopLeft, TopRight, BottomLeft, BottomRight };

struct Config {
    // Where the game's files and saves are. Empty: the places that the DVD and NAND code look in.
    std::string discPath;
    std::string saveDir;

    // Of the internal picture, in multiples of the window's size in pixels. 1 to 4.
    int resolutionScale = 1;
    AspectMode aspectMode = AspectMode::Vanilla;
    bool fullscreen = false;
    bool vsync = true;
    FpsMode fpsMode = FpsMode::Vanilla;
    OverlayCorner fpsOverlay = OverlayCorner::Off;
    // The first draw with a new shader waits until it is compiled. Objects are then never missing
    // from the picture, as on the Wii, but the game can stutter. False leaves such draws out.
    bool waitForShaders = true;

    // Replaces the game's textures with the .png and .dds files of a directory, which are named
    // as in Dolphin. An empty path stands for texture_packs in the directory of the user's files.
    bool texturePacks = false;
    std::string texturePackDir;

    Controller controller = Controller::Classic;

    float audioVolume = 1.0f; // 0 to 1
    bool audioMute = false;

    // BTL_enelist1301 stores cnt_atk in 16 bits, of which the game reads the first byte. On the
    // Wii that is the high one, always 0, so these enemies never counter. True reads all 16 bits.
    bool fixCntAtkBug = false;

    // Asks GitHub for a newer release when the game starts. Without it the game never uses the
    // network by itself.
    bool checkForUpdates = false;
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
