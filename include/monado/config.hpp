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

struct Config {
    // Where the game's files and saves are. Empty: the places that the DVD and NAND code look in.
    std::string discPath;
    std::string saveDir;

    // Of the internal picture, in multiples of the window's size in pixels. 1 to 4.
    int resolutionScale = 1;
    bool fullscreen = false;

    Controller controller = Controller::Classic;

    float audioVolume = 1.0f; // 0 to 1
    bool audioMute = false;

    // BTL_enelist1301 stores cnt_atk in 16 bits, of which the game reads the first byte. On the
    // Wii that is the high one, always 0, so these enemies never counter. True reads all 16 bits.
    bool fixCntAtkBug = false;
};

struct CommandLine {
    struct Setting {
        std::string key; // as in monado.ini
        std::string value;
    };

    std::string configPath; // empty without --config
    bool help = false;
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
// game starts its threads.
const Config& get();
void set(const Config& config);

} // namespace config
} // namespace monado
