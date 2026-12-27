// Entry point of MonadoPC: opens the window and runs the game in it. This file
// only sees Aurora's headers.

#include "../../include/monado/config.hpp"
#include "gfx_aurora/aurora_host.hpp"
#include "gfx_aurora/vi_aurora.hpp"
#include "ui/monado_ui.hpp"
#include "update/update_checker.hpp"

#include <monado_version.h>

#include <aurora/aurora.h>
#include <aurora/main.h>
#include <dolphin/gx.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <cstdio>
#include <cstdlib>
#include <string>

// The game's main(), in src/kyoshin/main.cpp
int monado_game_main();

namespace monado::audio {
void shutdown();
}

namespace {

const char* getLevelName(AuroraLogLevel level) {
    switch (level) {
    case LOG_DEBUG:
        return "debug";
    case LOG_INFO:
        return "info";
    case LOG_WARNING:
        return "warning";
    case LOG_ERROR:
        return "error";
    case LOG_FATAL:
        return "fatal";
    }
    return "?";
}

void log(AuroraLogLevel level, const char* module, const char* message, unsigned int len) {
    std::FILE* out = level >= LOG_ERROR ? stderr : stdout;
    std::fprintf(out, "[%s] %s: %.*s\n", module, getLevelName(level), static_cast<int>(len),
                 message);
    if (level == LOG_FATAL) {
        std::fflush(nullptr);
        std::abort();
    }
}

const char* getEnvironment(const char* name) { return std::getenv(name); }

void loadConfig(const monado::config::CommandLine& commandLine, const char* dataPath) {
    std::string path = commandLine.configPath;
    if (path.empty() && dataPath != nullptr) {
        path = std::string(dataPath) + "monado.ini";
    }
    monado::config::Warnings warnings;
    const monado::config::Config config =
        monado::config::load(path, commandLine, &getEnvironment, warnings);
    for (const std::string& warning : warnings) {
        std::fprintf(stderr, "[config] %s\n", warning.c_str());
    }
    monado::config::set(config);

    // For the settings window: what the file says, without the command line and the environment
    monado::config::Warnings alreadyShown;
    monado::config::setFile(path, monado::config::load(
                                      path, {}, [](const char*) -> const char* { return nullptr; },
                                      alreadyShown));

    // The DVD and NAND code reads these. No other thread runs yet.
    if (!config.discPath.empty()) {
        SDL_setenv_unsafe("MONADO_DISC_PATH", config.discPath.c_str(), 1);
    }
    if (!config.saveDir.empty()) {
        SDL_setenv_unsafe("MONADO_SAVE_DIR", config.saveDir.c_str(), 1);
    }
}

} // namespace

// aurora/main.h renames this: Aurora's own main() calls it
int main(int argc, char* argv[]) {
    const monado::config::CommandLine commandLine = monado::config::parseCommandLine(argc, argv);
    if (!commandLine.error.empty()) {
        std::fprintf(stderr, "MonadoPC: %s\n\n%s", commandLine.error.c_str(),
                     monado::config::getHelpText());
        return 2;
    }
    if (commandLine.help) {
        std::fputs(monado::config::getHelpText(), stdout);
        return 0;
    }
    if (commandLine.version) {
        std::puts("MonadoPC v" MONADO_VERSION_STRING " (" MONADO_GIT_HASH ")");
        return 0;
    }

    // Never freed: Aurora copies it, and the process ends with it
    const char* dataPath = SDL_GetPrefPath(nullptr, "MonadoPC");
    loadConfig(commandLine, dataPath);

    AuroraConfig config = {};
    config.appName = "MonadoPC — Xenoblade Chronicles";
    config.userPath = dataPath;
    config.cachePath = dataPath;
    config.vsync = monado::config::get().vsync;
    config.emulateXfb = true; // the game ends its frames with GXCopyDisp
    config.startFullscreen = monado::config::get().fullscreen;
    config.windowPosX = -1;
    config.windowPosY = -1;
    config.windowWidth = 1280;
    config.windowHeight = 720;
    config.logCallback = &log;
    config.logLevel = LOG_INFO;
    config.imGuiInitCallback = [](const AuroraWindowSize* size) {
        monado::ui::initStyle(size->width > 0 && size->native_fb_width > 0
                                  ? static_cast<float>(size->native_fb_width) /
                                        static_cast<float>(size->width)
                                  : 1.0f);
    };
    const AuroraInfo info = aurora_initialize(argc, argv, &config);
    monado::aurora_host::start(info.windowSize.native_fb_width, info.windowSize.native_fb_height,
                               dataPath);
    monado::ui::start();
    if (monado::config::get().checkForUpdates) {
        monado::update::checkNow();
    }

    // SCGetAspectRatio says 16:9, so the game's 640x456 picture is anamorphic. It is drawn as
    // large as the window; aurora_host::copyDisplay gives it its shape.
    AuroraSetViewportPolicy(AURORA_VIEWPORT_STRETCH);

    monado::vi_aurora::start();
    const int result = monado_game_main();
    monado::vi_aurora::stop();
    monado::audio::shutdown();

    monado::aurora_host::shutdown();
    return result;
}
