// Entry point of Replica Monado: opens the window and runs the game in it. This file
// only sees Aurora's headers.

#include "../../include/monado/config.hpp"
#include "../../include/monado/profiles.hpp"
#include "fs/host_path.hpp"
#include "fs/save_root.hpp"
#include "gfx_aurora/aurora_host.hpp"
#include "gfx_aurora/vi_aurora.hpp"
#ifdef MONADO_HAS_TEST_RPC
#include "test_rpc/test_rpc.hpp"
#endif
#include "ui/monado_ui.hpp"
#include "update/update_checker.hpp"
#include "util/crash_report.hpp"

#include <monado_version.h>

#include <aurora/aurora.h>
#include <aurora/main.h>
#include <dolphin/gx.h>
#ifdef MONADO_HAS_TEST_RPC
#include <dolphin/gx/GXAurora.h>
#endif

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#ifdef MONADO_HAS_TEST_RPC
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_video.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#ifdef MONADO_HAS_TEST_RPC
#include <vector>
#endif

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

// For std::getenv. On Windows, SDL_setenv_unsafe changes only the environment of the process, not the copy
// of the C runtime, which std::getenv reads.
void setEnvironment(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    SDL_setenv_unsafe(name, value.c_str(), 1);
#endif
}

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
        setEnvironment("MONADO_DISC_PATH", config.discPath);
    }
    if (!config.saveDir.empty()) {
        setEnvironment("MONADO_SAVE_DIR", config.saveDir);
    }
}

void openProfiles() {
    std::optional<monado::profiles::Mode> only;
#ifdef MONADO_HAS_TEST_RPC
    // Tests want one profile with all saves of their directory
    if (const char* mode = std::getenv("MONADO_TEST_PROFILE")) {
        only = std::strcmp(mode, "enhanced") == 0 ? monado::profiles::Mode::Enhanced : monado::profiles::Mode::Vanilla;
    }
#endif
    monado::profiles::open(monado::SaveRoot::get(), only);
    if (const auto profile = monado::profiles::getCurrent()) {
        monado::fs::switchSaveRoot(monado::profiles::getDirectory(profile->id));
    }
}

#ifdef MONADO_HAS_TEST_RPC
// ---------------------------------------------------------------------------
// Test RPC: what test_rpc.cpp needs of Aurora
// ---------------------------------------------------------------------------

struct Capture {
    AuroraReadbackStream stream = 0;
    uint32_t width = 0;
    uint32_t height = 0;
} s_capture;

void getWindowSize(uint32_t& width, uint32_t& height) {
    const AuroraWindowSize size = aurora_get_window_size();
    width = size.native_fb_width;
    height = size.native_fb_height;
}

void cancelCapture() {
    AuroraReadbackDestroyStream(s_capture.stream);
    s_capture = {};
}

bool beginCapture() {
    s_capture.stream = AuroraReadbackCreateStream();
    if (AuroraReadbackCaptureColor(s_capture.stream, 0, &s_capture.width, &s_capture.height) !=
        GX_TRUE) {
        cancelCapture();
        return false;
    }
    return true;
}

monado::test_rpc::Host::Capture finishCapture(const std::string& path) {
    using Result = monado::test_rpc::Host::Capture;
    std::vector<uint8_t> rgba(size_t{s_capture.width} * s_capture.height * 4);
    AuroraReadbackDest dest = {0, rgba.data(), static_cast<u32>(rgba.size()), GX_FALSE};
    AuroraReadbackGet(s_capture.stream, &dest, 1);
    if (dest.found != GX_TRUE) {
        return Result::Pending;
    }
    // The alpha of the frame buffer is not shown
    SDL_Surface* source = SDL_CreateSurfaceFrom(
        static_cast<int>(s_capture.width), static_cast<int>(s_capture.height),
        SDL_PIXELFORMAT_RGBX32, rgba.data(), static_cast<int>(s_capture.width * 4));
    SDL_Surface* rgb =
        source != nullptr ? SDL_ConvertSurface(source, SDL_PIXELFORMAT_RGB24) : nullptr;
    const bool saved = rgb != nullptr && SDL_SavePNG(rgb, path.c_str());
    SDL_DestroySurface(rgb);
    SDL_DestroySurface(source);
    cancelCapture();
    return saved ? Result::Written : Result::Failed;
}

SDL_WindowID getWindowId() {
    SDL_Window** windows = SDL_GetWindows(nullptr);
    const SDL_WindowID id = windows != nullptr && windows[0] != nullptr ? SDL_GetWindowID(windows[0]) : 0;
    SDL_free(windows);
    return id;
}

// Without it Aurora ignores text, and another window has it, or nobody while the screen is locked
void focusWindow() {
    SDL_Event event = {};
    event.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    event.window.windowID = getWindowId();
    SDL_PushEvent(&event);
}

bool pressKey(const std::string& name) {
    const SDL_Scancode scancode = SDL_GetScancodeFromName(name.c_str());
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return false;
    }
    focusWindow();
    for (const bool isDown : {true, false}) {
        SDL_Event event = {};
        event.type = isDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = getWindowId();
        event.key.scancode = scancode;
        event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
        event.key.down = isDown;
        SDL_PushEvent(&event);
    }
    return true;
}

void enterText(const std::string& text) {
    static std::string s_text; // SDL does not copy it
    s_text = text;
    SDL_Event event = {};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = getWindowId();
    event.text.text = s_text.c_str();
    SDL_PushEvent(&event);
}

// Removes "--test-rpc <endpoint>" and "--test-rpc=<endpoint>", which the other parsers do not know.
// The result is empty without the option or MONADO_TEST_RPC. False if the option has no value.
bool takeTestRpcOption(int& argc, char* argv[], std::string& endpoint) {
    const std::string option = "--test-rpc";
    if (const char* env = std::getenv("MONADO_TEST_RPC")) {
        endpoint = env;
    }
    bool valid = true;
    int kept = 0;
    for (int i = 0; i < argc; i++) {
        const std::string argument = argv[i];
        if (i > 0 && argument == option) {
            endpoint = i + 1 < argc ? argv[++i] : "";
            valid = !endpoint.empty();
        } else if (i > 0 && argument.compare(0, option.size() + 1, option + "=") == 0) {
            endpoint = argument.substr(option.size() + 1);
            valid = !endpoint.empty();
        } else {
            argv[kept++] = argv[i];
        }
    }
    argc = kept;
    argv[argc] = nullptr;
    return valid;
}
#endif

} // namespace

// aurora/main.h renames this: Aurora's own main() calls it
int main(int argc, char* argv[]) {
#ifdef MONADO_HAS_TEST_RPC
    std::string testRpcEndpoint;
    if (!takeTestRpcOption(argc, argv, testRpcEndpoint)) {
        std::fputs("ReplicaMonado: --test-rpc needs a value\n", stderr);
        return 2;
    }
#endif
    const monado::config::CommandLine commandLine = monado::config::parseCommandLine(argc, argv);
    if (!commandLine.error.empty()) {
        std::fprintf(stderr, "ReplicaMonado: %s\n\n%s", commandLine.error.c_str(),
                     monado::config::getHelpText());
        return 2;
    }
    if (commandLine.help) {
        std::fputs(monado::config::getHelpText(), stdout);
#ifdef MONADO_HAS_TEST_RPC
        std::fputs("\nFor tests: --test-rpc <port> lets a program on this computer control the game.\n",
                   stdout);
#endif
        return 0;
    }
    if (commandLine.version) {
        std::puts("Replica Monado v" MONADO_VERSION_STRING " (" MONADO_GIT_HASH ")");
        return 0;
    }

#ifdef MONADO_HAS_TEST_RPC
    // Before the window opens, so that a client can be there from the first frame on
    if (!testRpcEndpoint.empty()) {
        std::string error;
        if (!monado::test_rpc::start(testRpcEndpoint,
                                     {&getWindowSize, &beginCapture, &finishCapture, &cancelCapture,
                                      &pressKey, &enterText},
                                     error)) {
            std::fprintf(stderr, "ReplicaMonado: --test-rpc: %s\n", error.c_str());
            return 2;
        }
    }
#endif

    // Never freed: Aurora copies it, and the process ends with it
    const char* dataPath = SDL_GetPrefPath(nullptr, "ReplicaMonado");
    monado::crash_report::install(dataPath != nullptr ? std::string(dataPath) + "crashes" : std::string(),
                                  "Replica Monado v" MONADO_VERSION_STRING " (" MONADO_GIT_HASH ")");
    loadConfig(commandLine, dataPath);
    openProfiles();

    AuroraConfig config = {};
    config.appName = "Replica Monado — Xenoblade Chronicles";
    config.userPath = dataPath;
    config.cachePath = dataPath;
    config.vsync = monado::config::get().vsync;
    config.emulateXfb = true; // the game ends its frames with GXCopyDisp
    config.startFullscreen = monado::config::get().fullscreen;
    config.windowPosX = -1;
    config.windowPosY = -1;
    config.windowWidth = monado::config::get().windowWidth;
    config.windowHeight = monado::config::get().windowHeight;
    config.logCallback = &log;
    config.logLevel = LOG_INFO;
    config.imGuiInitCallback = [](const AuroraWindowSize* size) {
        monado::ui::initStyle(size->width > 0 && size->native_fb_width > 0
                                  ? static_cast<float>(size->native_fb_width) /
                                        static_cast<float>(size->width)
                                  : 1.0f);
    };
#ifdef MONADO_HAS_TEST_RPC
    config.allowCpuAdapter = !testRpcEndpoint.empty(); // CI machines have no other
    // Each short test would compile thousands of shaders that it never draws with
    const char* skipsWarmup = std::getenv("MONADO_SKIP_SHADER_WARMUP");
    config.skipPipelineWarmup = !testRpcEndpoint.empty() && skipsWarmup != nullptr && skipsWarmup[0] == '1';
#endif
    monado::aurora_host::requestShaders();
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
#ifdef MONADO_HAS_TEST_RPC
    monado::test_rpc::shutdown();
#endif
    monado::vi_aurora::stop();
    monado::audio::shutdown();

    monado::aurora_host::shutdown();
    return result;
}
