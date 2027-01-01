// See input_aurora.hpp. This file only sees Aurora's headers.

#include "input_aurora.hpp"

#include "../../../include/monado/config.hpp"
#include "../ui/monado_ui.hpp"

#include <aurora/input.hpp>
#include <aurora/pad.hpp>
#include <aurora/wpad.h>
#include <aurora/wpad.hpp>
#include <dolphin/pad.h>
#include <revolution/kpad.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace monado {
namespace input_aurora {
namespace {

using aurora::binding::Binding;
using aurora::binding::ControlId;
using aurora::binding::PhysicalInput;
using aurora::input::SourceId;

struct Press {
    ControlId classic;
    ControlId core; // for the Nunchuk; may be invalid
    uint32_t begin;
    uint32_t end;
    bool down = false;
    bool isR3 = false;
    bool isL3 = false;
};

std::vector<Press> s_script;
aurora::binding::ProducerId s_producer = aurora::binding::kInvalidProducerId;

struct PlayerOverride {
    Override input;
    bool changed = false;
    bool syncActive = false;
    bool hasConnectedOnce = false;
    uint32_t prevClHold = 0;
    uint32_t prevCoreHold = 0;
    uint32_t pendingClTrig = 0;
    uint32_t pendingClRelease = 0;
    uint32_t pendingCoreTrig = 0;
    uint32_t pendingCoreRelease = 0;
    bool edgesPending = false;
};
PlayerOverride s_overrides[kPlayers];

struct Button {
    std::string_view name;
    ControlId classic;
    ControlId core; // for the Nunchuk; may be invalid
    uint32_t clMask;
    uint32_t coreMask;
};

bool s_initialized = false;
std::optional<config::Controller> s_controller; // that the game sees
config::Coop s_coop = config::Coop::Off; // that the ports are set up for
bool s_isKeyboardLent = false; // to the second player

SourceId s_secondGamepad = aurora::input::kInvalidSourceId; // that they have joined with
std::optional<aurora::pad::ControllerIdentity> s_secondIdentity;
SourceId s_firstGamepad = aurora::input::kInvalidSourceId; // of the first player while that one is there
bool s_isJoining = false;
bool s_isJoiningRefused = false;
// What has ended it, by joining or cancelling, while it is held: a button of a gamepad, or a key (gamepad 0)
std::optional<std::pair<SourceId, int>> s_heldButton;
SourceId s_lastGamepad = aurora::input::kInvalidSourceId; // used last; none for the keyboard or the mouse
SourceId s_askingGamepad = aurora::input::kInvalidSourceId; // the same for who has asked to add a player

Binding bindKey(ControlId target, SDL_Scancode key, float scale = 1.0f) {
    Binding binding;
    binding.input.control = PhysicalInput::Key{key};
    binding.target = target;
    binding.scale = scale;
    return binding;
}

// Aurora has no keys for the Classic Controller, only for the Wii Remote and the Nunchuk.
// Its gamepad bindings cover all three.
void bindKeyboard() {
    // Also installs Aurora's own defaults, which these add to
    const aurora::wpad::Controls& c = aurora::wpad::controls();
    const auto& cl = c.cl;

    std::vector<Binding> keys = {
        bindKey(cl.up, SDL_SCANCODE_UP),
        bindKey(cl.down, SDL_SCANCODE_DOWN),
        bindKey(cl.left, SDL_SCANCODE_LEFT),
        bindKey(cl.right, SDL_SCANCODE_RIGHT),
        bindKey(cl.leftY, SDL_SCANCODE_W, 1.0f),
        bindKey(cl.leftY, SDL_SCANCODE_S, -1.0f),
        bindKey(cl.leftX, SDL_SCANCODE_A, -1.0f),
        bindKey(cl.leftX, SDL_SCANCODE_D, 1.0f),
        bindKey(cl.rightY, SDL_SCANCODE_I, 1.0f),
        bindKey(cl.rightY, SDL_SCANCODE_K, -1.0f),
        bindKey(cl.rightX, SDL_SCANCODE_J, -1.0f),
        bindKey(cl.rightX, SDL_SCANCODE_L, 1.0f),
        bindKey(cl.a, SDL_SCANCODE_Z),
        bindKey(cl.a, SDL_SCANCODE_RETURN),
        bindKey(cl.b, SDL_SCANCODE_X),
        bindKey(cl.b, SDL_SCANCODE_BACKSPACE),
        bindKey(cl.x, SDL_SCANCODE_C),
        bindKey(cl.y, SDL_SCANCODE_V),
        bindKey(cl.l, SDL_SCANCODE_Q),
        bindKey(cl.triggerL, SDL_SCANCODE_Q),
        bindKey(cl.r, SDL_SCANCODE_E),
        bindKey(cl.triggerR, SDL_SCANCODE_E),
        bindKey(cl.zl, SDL_SCANCODE_1),
        bindKey(cl.zr, SDL_SCANCODE_3),
        bindKey(cl.plus, SDL_SCANCODE_SPACE),
        bindKey(cl.plus, SDL_SCANCODE_TAB),
        bindKey(cl.minus, SDL_SCANCODE_MINUS),
        bindKey(cl.minus, SDL_SCANCODE_LSHIFT),
        bindKey(cl.home, SDL_SCANCODE_ESCAPE),
        // The game reads HOME from the Wii Remote as well. Aurora has it on Backspace, which
        // is B here.
        bindKey(c.home, SDL_SCANCODE_ESCAPE),
    };
    aurora::pad::set_default_keyboard_bindings(0, std::move(keys));
}

// The Home button of a gamepad opens the settings, so it is not that of the Wii as well. A default of Aurora can only be
// replaced, hence one that never gives anything.
void freeHomeButton() {
    const aurora::wpad::Controls& c = aurora::wpad::controls();
    std::vector<Binding> bindings;
    for (const ControlId target : {c.home, c.cl.home}) {
        Binding binding;
        binding.input.control = PhysicalInput::GamepadButton{SDL_GAMEPAD_BUTTON_GUIDE};
        binding.target = target;
        binding.scale = 0.0f;
        bindings.push_back(binding);
    }
    aurora::pad::set_default_controller_bindings(std::move(bindings));
}

// All keys go to the second player, or come back.
void lendKeyboard(bool isLent) {
    using aurora::pad::ProfileTarget;
    static aurora::pad::Profile s_ownKeys;
    const ProfileTarget first = ProfileTarget::keyboard(0);
    const ProfileTarget second = ProfileTarget::keyboard(1);
    if (isLent) {
        s_ownKeys = *aurora::pad::profile(first);
        std::vector<Binding> keys;
        for (ControlId control = 1; aurora::binding::describe_control(control) != nullptr; control++) {
            for (Binding& key : aurora::pad::bindings_for_control(first, control)) {
                keys.push_back(std::move(key));
            }
        }
        aurora::pad::reset_to_defaults(second);
        aurora::pad::set_default_keyboard_bindings(1, std::move(keys));
        aurora::pad::clear_bindings(first);
    } else {
        aurora::pad::clear_bindings(second);
        aurora::pad::reset_to_defaults(first);
        for (const auto& [control, keys] : s_ownKeys.bindings) {
            aurora::pad::set_binding(first, control, keys);
        }
    }
    s_isKeyboardLent = isLent;
}

void giveSecondGamepad(SourceId gamepad) {
    s_secondGamepad = gamepad;
    s_secondIdentity = aurora::pad::controller_identity(gamepad);
    aurora::pad::set_port_controller(1, gamepad);
    aurora::pad::set_port_auto(0); // the first player may have had it
}

// When the second player's gamepad is unplugged Aurora would give them another one of the same kind, even that of the
// first player. Only one that is plugged in after that is theirs again.
void followSecondGamepad() {
    if (s_coop != config::Coop::Gamepads || !s_secondIdentity) {
        return;
    }
    if (aurora::pad::controller_identity(s_secondGamepad)) {
        if (aurora::pad::port_controller(1) == s_secondGamepad) { // Aurora may move the others before it has removed theirs
            s_firstGamepad = aurora::pad::port_controller(0);
        }
        return;
    }
    for (const aurora::input::InputSource& source : aurora::input::sources()) {
        if (source.id != s_firstGamepad && aurora::pad::controller_identity(source.id) == s_secondIdentity) {
            giveSecondGamepad(source.id);
            return;
        }
    }
    if (aurora::pad::port_preference(1).state != aurora::pad::PortAssignment::None) {
        aurora::pad::clear_port(1);
        aurora::pad::set_port_auto(0);
    }
}

} // namespace

// Port 1 belongs to the second player.
void updatePlayers() {
    if (!s_initialized) {
        return;
    }
    const config::Coop coop = config::get().coop;
    if (s_coop != coop) {
        const bool wasOff = s_coop == config::Coop::Off;
        s_coop = coop;
        if (coop == config::Coop::Gamepads) {
            if (aurora::pad::controller_identity(s_secondGamepad)) {
                giveSecondGamepad(s_secondGamepad);
            } else if (!s_secondIdentity) {
                aurora::pad::set_port_auto(1); // nobody has joined, it comes from the environment or a test: any
            }
        } else {
            s_secondGamepad = aurora::input::kInvalidSourceId;
            s_secondIdentity.reset();
            aurora::pad::clear_port(1);
            aurora::pad::set_port_auto(0);
        }
        if (wasOff) {
            // The game has switched it off (CfPadTask::update)
            aurora_wpad_reconnect(1);
        }
    }
    followSecondGamepad();
    // Without a gamepad the first player keeps the keyboard
    const bool isLent = coop == config::Coop::Keyboard && aurora::pad::port_controller(0) != 0;
    if (s_isKeyboardLent != isLent) {
        lendKeyboard(isLent);
    }
}

namespace {

constexpr uint32_t kKpadHoldR3Bit = 0x00010000u; // PC version: carried in KPADStatus::hold bit 16
constexpr uint32_t kKpadHoldL3Bit = 0x00020000u; // PC version: carried in KPADStatus::hold bit 17
bool s_r3Held[kPlayers] = {};
SourceId s_r3Source[kPlayers] = {};
bool s_r3KeyHeld = false; // keyboard R fallback for Classic players in diamond_arts mode
bool s_r3ScriptHeld = false; // MONADO_INPUT_SCRIPT "r3" press
bool s_l3Held[kPlayers] = {};
SourceId s_l3Source[kPlayers] = {};
bool s_l3PendingPress[kPlayers] = {}; // latched so quick taps between KPAD polls are not dropped
bool s_l3KeyHeld = false; // keyboard Left Ctrl fallback for L3 sprint toggle
bool s_l3KeyPendingPress = false;
bool s_l3ScriptHeld = false; // MONADO_INPUT_SCRIPT "l3" press

const std::array<Button, 17>& getButtons() {
    static const std::array<Button, 17> buttons = [] {
        const aurora::wpad::Controls& c = aurora::wpad::controls();
        return std::array<Button, 17>{{
            {"a", c.cl.a, c.a, WPAD_CL_BUTTON_A, WPAD_BUTTON_A},
            {"b", c.cl.b, c.b, WPAD_CL_BUTTON_B, WPAD_BUTTON_B},
            {"x", c.cl.x, c.one, WPAD_CL_BUTTON_X, WPAD_BUTTON_1},
            {"y", c.cl.y, c.two, WPAD_CL_BUTTON_Y, WPAD_BUTTON_2},
            {"plus", c.cl.plus, c.plus, WPAD_CL_BUTTON_PLUS, WPAD_BUTTON_PLUS},
            {"minus", c.cl.minus, c.minus, WPAD_CL_BUTTON_MINUS, WPAD_BUTTON_MINUS},
            {"home", c.cl.home, c.home, WPAD_CL_BUTTON_HOME, WPAD_BUTTON_HOME},
            {"l", c.cl.l, c.fs.c, WPAD_CL_TRIGGER_L, WPAD_BUTTON_C},
            {"r", c.cl.r, c.fs.z, WPAD_CL_TRIGGER_R, WPAD_BUTTON_Z},
            {"zl", c.cl.zl, 0, WPAD_CL_TRIGGER_ZL, 0},
            {"zr", c.cl.zr, 0, WPAD_CL_TRIGGER_ZR, 0},
            {"r3", 0, 0, 0, kKpadHoldR3Bit},
            {"l3", 0, 0, 0, kKpadHoldL3Bit},
            {"up", c.cl.up, c.up, WPAD_CL_BUTTON_UP, WPAD_BUTTON_UP},
            {"down", c.cl.down, c.down, WPAD_CL_BUTTON_DOWN, WPAD_BUTTON_DOWN},
            {"left", c.cl.left, c.left, WPAD_CL_BUTTON_LEFT, WPAD_BUTTON_LEFT},
            {"right", c.cl.right, c.right, WPAD_CL_BUTTON_RIGHT, WPAD_BUTTON_RIGHT},
        }};
    }();
    return buttons;
}

void parseScript() {
    const char* env = std::getenv("MONADO_INPUT_SCRIPT");
    if (env == nullptr) {
        return;
    }
    std::string_view rest = env;
    while (!rest.empty()) {
        const std::string item(rest.substr(0, rest.find(',')));
        rest.remove_prefix(std::min(item.size() + 1, rest.size()));

        unsigned frame = 0, held = 8;
        char name[8] = "";
        bool known = false;
        if (std::sscanf(item.c_str(), "%u:%7[a-z0-9]:%u", &frame, name, &held) >= 2) {
            for (const Button& button : getButtons()) {
                if (button.name == name) {
                    s_script.push_back(
                        {button.classic, button.core, frame, frame + held, false, button.name == "r3", button.name == "l3"});
                    known = true;
                }
            }
        }
        if (!known) {
            std::fprintf(stderr, "[input] MONADO_INPUT_SCRIPT: cannot read '%s'\n", item.c_str());
        }
    }
}

// To the game a change looks like plugging in another extension.
void updateController() {
    const config::Controller controller = config::get().controller;
    if (s_controller == controller) {
        return;
    }
    s_controller = controller;
    const bool nunchuk = controller == config::Controller::Nunchuk;
    for (int32_t chan = 0; chan < WPAD_MAX_CONTROLLERS; chan++) {
        aurora_wpad_set_device(chan, nunchuk ? WPAD_DEV_FREESTYLE : WPAD_DEV_CLASSIC);
    }
}

bool isGameInputBlocked() { return ui::isOpen(); }

void computeOverrideMasks(const Override& input, uint32_t& clHold, uint32_t& coreHold) {
    clHold = 0;
    coreHold = 0;
    if (isGameInputBlocked()) {
        return;
    }
    for (const Button& button : getButtons()) {
        if (std::find(input.buttons.begin(), input.buttons.end(), button.name) != input.buttons.end()) {
            clHold |= button.clMask;
            coreHold |= button.coreMask;
        }
    }
}

void updateOverride(int player) {
    PlayerOverride& override = s_overrides[player];
    const Override& input = override.input;
    if (player != 0 && override.changed) {
        // Keeps the controller plugged in while nothing is held
        static const PADStatus sIdle = {};
        if (input.connected) {
            PADSetVirtualStatus(player, &sIdle);
        } else {
            PADClearVirtualStatus(player);
        }
    }
    override.changed = false;
    if (!override.syncActive) {
        return;
    }
    uint32_t clHold = 0;
    uint32_t coreHold = 0;
    computeOverrideMasks(input, clHold, coreHold);
    override.pendingClTrig |= clHold & ~override.prevClHold;
    override.pendingClRelease |= override.prevClHold & ~clHold;
    override.pendingCoreTrig |= coreHold & ~override.prevCoreHold;
    override.pendingCoreRelease |= override.prevCoreHold & ~coreHold;
    override.prevClHold = clHold;
    override.prevCoreHold = coreHold;
    override.edgesPending = true;
}

} // namespace

bool isFirstPlayersKey(int scancode) {
    using aurora::pad::ProfileTarget;
    for (ControlId control = 1; aurora::binding::describe_control(control) != nullptr; control++) {
        for (const Binding& binding : aurora::pad::bindings_for_control(ProfileTarget::keyboard(0), control)) {
            const auto* key = binding.input.control.get_if<PhysicalInput::Key>();
            if (key != nullptr && key->scancode == scancode) {
                return true;
            }
        }
    }
    return false;
}

bool isKeyboardLent() { return s_isKeyboardLent; }

void startJoining() {
    s_isJoining = true;
    s_isJoiningRefused = false;
    s_askingGamepad = s_lastGamepad;
}

void cancelJoining() { s_isJoining = false; }

bool isJoining() { return s_isJoining; }

bool isJoiningButtonHeld() {
    if (s_heldButton && s_heldButton->first != aurora::input::kInvalidSourceId &&
        !aurora::pad::controller_identity(s_heldButton->first)) {
        s_heldButton.reset(); // unplugged
    }
    return s_heldButton.has_value();
}

bool isJoiningRefused() { return s_isJoiningRefused; }

bool hasSecondPlayer() { return config::get().coop != config::Coop::Off; }

void removeSecondPlayer() { config::change("second_player", "off"); }

std::string getDeviceName(int player) {
    const SourceId gamepad = aurora::pad::port_controller(player);
    if (gamepad != aurora::input::kInvalidSourceId) {
        const auto identity = aurora::pad::controller_identity(gamepad);
        const std::string name = identity && !identity->name.empty() ? identity->name : "Gamepad";
        return player == 0 && !s_isKeyboardLent ? name + " or keyboard" : name;
    }
    const bool hasKeyboard = s_isKeyboardLent ? player == 1 : player == 0;
    return hasKeyboard ? "Keyboard" : "";
}

namespace {

void join(SourceId gamepad) {
    const bool isKeyboard = gamepad == aurora::input::kInvalidSourceId;
    // The keyboard is free while the first player has a gamepad, and that gamepad while they do not use it
    s_isJoiningRefused = isKeyboard ? aurora::pad::port_controller(0) == aurora::input::kInvalidSourceId
                                    : gamepad == s_askingGamepad;
    if (s_isJoiningRefused) {
        return;
    }
    s_isJoining = false;
    s_secondGamepad = gamepad;
    s_secondIdentity = aurora::pad::controller_identity(gamepad); // it may be gone before updatePlayers
    config::change("second_player", isKeyboard ? "keyboard" : "gamepads");
}

} // namespace

void noteEvent(const SDL_Event& event) {
    const bool wasJoining = s_isJoining;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
        if (event.key.repeat || (event.key.scancode >= SDL_SCANCODE_F1 && event.key.scancode <= SDL_SCANCODE_F12)) {
            return;
        }
        if (event.key.scancode == SDL_SCANCODE_R) {
            s_r3KeyHeld = true;
        }
        if (event.key.scancode == SDL_SCANCODE_LCTRL) {
            s_l3KeyHeld = true;
            if (!isGameInputBlocked()) {
                s_l3KeyPendingPress = true;
            }
        }
        s_lastGamepad = aurora::input::kInvalidSourceId;
        if (s_isJoining && event.key.scancode == SDL_SCANCODE_ESCAPE) {
            cancelJoining();
        } else if (s_isJoining) {
            join(aurora::input::kInvalidSourceId);
        }
        if (wasJoining && !s_isJoining) {
            s_heldButton = std::pair(aurora::input::kInvalidSourceId, static_cast<int>(event.key.scancode));
        }
        return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        s_lastGamepad = aurora::input::kInvalidSourceId;
        return;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        const SourceId gamepad = aurora::input::source_for_gamepad(event.gbutton.which);
        if (gamepad == aurora::input::kInvalidSourceId) { // unplugged since
            return;
        }
        s_lastGamepad = gamepad;
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
            for (int player = 0; player < kPlayers; player++) {
                if (aurora::pad::port_controller(player) == gamepad) {
                    s_r3Held[player] = true;
                    s_r3Source[player] = gamepad;
                }
            }
        }
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
            for (int player = 0; player < kPlayers; player++) {
                if (aurora::pad::port_controller(player) == gamepad) {
                    s_l3Held[player] = true;
                    s_l3Source[player] = gamepad;
                    if (!isGameInputBlocked()) {
                        s_l3PendingPress[player] = true;
                    }
                }
            }
        }
        // Also closes them while somebody is to join, unless it is the first press of another gamepad
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE && (!s_isJoining || gamepad == s_askingGamepad)) {
            ui::toggle();
        } else if (s_isJoining && gamepad == s_askingGamepad && event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) {
            cancelJoining();
        } else if (s_isJoining) {
            join(gamepad);
        }
        if (wasJoining && !s_isJoining) {
            s_heldButton = std::pair(gamepad, static_cast<int>(event.gbutton.button));
        }
        return;
    }
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode == SDL_SCANCODE_R) {
            s_r3KeyHeld = false;
        }
        if (event.key.scancode == SDL_SCANCODE_LCTRL) {
            s_l3KeyHeld = false;
        }
        if (s_heldButton == std::pair(aurora::input::kInvalidSourceId, static_cast<int>(event.key.scancode))) {
            s_heldButton.reset();
        }
        return;
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        const SourceId gamepad = aurora::input::source_for_gamepad(event.gbutton.which);
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
            for (int player = 0; player < kPlayers; player++) {
                if (s_r3Source[player] == gamepad || aurora::pad::port_controller(player) == gamepad) {
                    s_r3Held[player] = false;
                    s_r3Source[player] = aurora::input::kInvalidSourceId;
                }
            }
        }
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
            for (int player = 0; player < kPlayers; player++) {
                if (s_l3Source[player] == gamepad || aurora::pad::port_controller(player) == gamepad) {
                    s_l3Held[player] = false;
                    s_l3Source[player] = aurora::input::kInvalidSourceId;
                }
            }
        }
        if (s_heldButton && s_heldButton->first == gamepad &&
            s_heldButton->second == event.gbutton.button) {
            s_heldButton.reset();
        }
        return;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        const SourceId gamepad = aurora::input::source_for_gamepad(event.gdevice.which);
        for (int player = 0; player < kPlayers; player++) {
            if (s_r3Held[player] &&
                (s_r3Source[player] == gamepad || !aurora::pad::controller_identity(s_r3Source[player]))) {
                s_r3Held[player] = false;
                s_r3Source[player] = aurora::input::kInvalidSourceId;
            }
            if (s_l3Held[player] &&
                (s_l3Source[player] == gamepad || !aurora::pad::controller_identity(s_l3Source[player]))) {
                s_l3Held[player] = false;
                s_l3Source[player] = aurora::input::kInvalidSourceId;
                s_l3PendingPress[player] = false;
            }
        }
        return;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        s_heldButton.reset(); // the release may never come
        s_r3KeyHeld = false;
        s_l3KeyHeld = false;
        s_l3KeyPendingPress = false;
        for (int player = 0; player < kPlayers; player++) {
            s_r3Held[player] = false;
            s_r3Source[player] = aurora::input::kInvalidSourceId;
            s_l3Held[player] = false;
            s_l3Source[player] = aurora::input::kInvalidSourceId;
            s_l3PendingPress[player] = false;
        }
        return;
    default:
        return;
    }
}

bool isButton(const std::string& name) {
    const auto& buttons = getButtons();
    return std::any_of(buttons.begin(), buttons.end(),
                       [&](const Button& button) { return button.name == name; });
}

config::ButtonPrompts getOverriddenDevice(int player) { return s_overrides[player].input.device; }

void setOverride(int player, const Override* input) {
    if (player < 0 || player >= kPlayers) {
        return;
    }
    PlayerOverride& override = s_overrides[player];
    // The second controller stays unplugged until a test uses it
    if (player != 0 && input == nullptr && !override.hasConnectedOnce) {
        return;
    }
    const bool wasConnected = override.input.connected;
    const config::ButtonPrompts lastDevice = override.input.device;
    override.input = input != nullptr ? *input : Override();
    if (input == nullptr) {
        override.input.connected = wasConnected;
    } else {
        override.syncActive = true;
        if (player != 0) {
            override.hasConnectedOnce = true;
        }
    }
    if (override.input.device == config::ButtonPrompts::Automatic) {
        override.input.device = lastDevice; // it stays, as the controller does
    }
    override.changed = true;
}

void clearOverrides() {
    for (int player = 0; player < kPlayers; player++) {
        PlayerOverride& override = s_overrides[player];
        override.input = Override();
        override.syncActive = false;
        override.prevClHold = 0;
        override.prevCoreHold = 0;
        override.pendingClTrig = 0;
        override.pendingClRelease = 0;
        override.pendingCoreTrig = 0;
        override.pendingCoreRelease = 0;
        override.edgesPending = false;
        if (player != 0 && override.hasConnectedOnce) {
            override.input.connected = false;
            override.changed = true;
            override.hasConnectedOnce = false;
        }
    }
}

bool isPhysicalR3Held(int32_t chan) {
    if (chan < 0 || chan >= kPlayers || !config::getDiamondArts() || isGameInputBlocked()) {
        return false;
    }
    if (s_r3Held[chan]) {
        if (s_r3Source[chan] == aurora::input::kInvalidSourceId ||
            aurora::pad::port_controller(chan) != s_r3Source[chan]) {
            s_r3Held[chan] = false;
            s_r3Source[chan] = aurora::input::kInvalidSourceId;
        }
    }
    const bool keyForChan = s_r3KeyHeld && (s_isKeyboardLent ? chan == 1 : chan == 0);
    const bool scriptForChan = (chan == 0) && s_r3ScriptHeld;
    return s_r3Held[chan] || keyForChan || scriptForChan;
}

bool isPhysicalL3Held(int32_t chan) {
    if (chan < 0 || chan >= kPlayers) {
        return false;
    }
    const bool keyOwner = s_isKeyboardLent ? (chan == 1) : (chan == 0);
    if (isGameInputBlocked()) {
        s_l3PendingPress[chan] = false;
        if (keyOwner) {
            s_l3KeyPendingPress = false;
        }
        return false;
    }
    if (s_l3Held[chan]) {
        if (s_l3Source[chan] == aurora::input::kInvalidSourceId ||
            aurora::pad::port_controller(chan) != s_l3Source[chan]) {
            s_l3Held[chan] = false;
            s_l3Source[chan] = aurora::input::kInvalidSourceId;
            s_l3PendingPress[chan] = false;
        }
    }
    const bool pending = s_l3PendingPress[chan] || (keyOwner && s_l3KeyPendingPress);
    s_l3PendingPress[chan] = false;
    if (keyOwner) {
        s_l3KeyPendingPress = false;
    }
    const bool keyForChan = s_l3KeyHeld && keyOwner;
    const bool scriptForChan = (chan == 0) && s_l3ScriptHeld;
    return s_l3Held[chan] || keyForChan || scriptForChan || pending;
}

int32_t applyOverrideToKpad(int32_t chan, void* samples, size_t stride, int32_t count, int32_t capacity) {
    if (chan < 0 || chan >= kPlayers || samples == nullptr || capacity <= 0) {
        return count;
    }
    PlayerOverride& override = s_overrides[chan];
    if (!override.syncActive) {
        return count;
    }
    if (chan != 0 && !override.input.connected) {
        return count;
    }
    const bool blocked = isGameInputBlocked();
    const float lx = blocked ? 0.0f : override.input.leftStick[0];
    const float ly = blocked ? 0.0f : override.input.leftStick[1];
    const float rx = blocked ? 0.0f : override.input.rightStick[0];
    const float ry = blocked ? 0.0f : override.input.rightStick[1];
    const uint32_t clHold = blocked ? 0 : override.prevClHold;
    const uint32_t coreHold = blocked ? 0 : override.prevCoreHold;
    const bool hasInput = clHold != 0 || coreHold != 0 || lx != 0.0f || ly != 0.0f || rx != 0.0f || ry != 0.0f;
    // Leave idle frames without pending edges alone so real controllers keep using KPADReadEx's repeat path.
    if (!hasInput && !override.edgesPending) {
        return count;
    }
    const bool nunchuk = config::get().controller == config::Controller::Nunchuk;
    if (count == 0) {
        KPADStatus synth = {};
        synth.dev_type = nunchuk ? WPAD_DEV_FREESTYLE : WPAD_DEV_CLASSIC;
        synth.wpad_err = WPAD_ERR_OK;
        synth.data_format = nunchuk ? WPAD_FMT_FREESTYLE_ACC_DPD : WPAD_FMT_CLASSIC_ACC_DPD;
        std::memset(samples, 0, stride);
        std::memcpy(samples, &synth, std::min(stride, sizeof(synth)));
        count = 1;
    }

    KPADStatus sample = {};
    std::memcpy(&sample, samples, std::min(stride, sizeof(sample)));
    const uint32_t clTrig = !blocked ? override.pendingClTrig : 0;
    const uint32_t clRelease = !blocked ? override.pendingClRelease : 0;
    const uint32_t coreTrig = !blocked ? override.pendingCoreTrig : 0;
    const uint32_t coreRelease = !blocked ? override.pendingCoreRelease : 0;
    override.pendingClTrig = 0;
    override.pendingClRelease = 0;
    override.pendingCoreTrig = 0;
    override.pendingCoreRelease = 0;
    override.edgesPending = false;

    // The game goes by what is held, and reads it only every second frame: a press that is over by then counts as held
    // for this one time.
    sample.hold |= coreHold | coreTrig;
    sample.trig |= coreTrig;
    sample.release |= coreRelease;
    if (sample.dev_type == WPAD_DEV_CLASSIC) {
        sample.ex_status.cl.hold |= clHold | clTrig;
        sample.ex_status.cl.trig |= clTrig;
        sample.ex_status.cl.release |= clRelease;
        if (lx != 0.0f || ly != 0.0f) {
            sample.ex_status.cl.lstick.x = lx;
            sample.ex_status.cl.lstick.y = ly;
        }
        if (rx != 0.0f || ry != 0.0f) {
            sample.ex_status.cl.rstick.x = rx;
            sample.ex_status.cl.rstick.y = ry;
        }
        if (clHold & WPAD_CL_TRIGGER_L) {
            sample.ex_status.cl.ltrigger = 1.0f;
        }
        if (clHold & WPAD_CL_TRIGGER_R) {
            sample.ex_status.cl.rtrigger = 1.0f;
        }
    } else if (sample.dev_type == WPAD_DEV_FREESTYLE) {
        if (lx != 0.0f || ly != 0.0f) {
            sample.ex_status.fs.stick.x = lx;
            sample.ex_status.fs.stick.y = ly;
        }
    }
    std::memcpy(samples, &sample, std::min(stride, sizeof(sample)));
    return count;
}

void init() {
    if (s_initialized) {
        return;
    }
    s_initialized = true;

    bindKeyboard();
    freeHomeButton();
    updateController();
    parseScript();
}

void update(uint32_t frame) {
    if (!s_initialized) {
        return;
    }
    updateController();
    // Aurora lets go of what is held, and does not report it again until it is pressed anew.
    // test_rpc overrides check the same isGameInputBlocked() helper in applyOverrideToKpad.
    PADBlockInput(isGameInputBlocked());
    for (int player = 0; player < kPlayers; player++) {
        updateOverride(player);
    }

    if (s_script.empty()) {
        return;
    }
    aurora::binding::State& state = aurora::pad::gameplay_state(0);
    if (s_producer == aurora::binding::kInvalidProducerId) {
        s_producer = state.add_producer();
    }
    bool anyScriptR3 = false;
    bool anyScriptL3 = false;
    for (Press& press : s_script) {
        const bool down = frame >= press.begin && frame < press.end;
        if (down != press.down) {
            press.down = down;
            if (!press.isR3 && !press.isL3) {
                state.set_value(s_producer, press.classic, down ? 1.0f : 0.0f);
                if (press.core != aurora::binding::kInvalidControlId) {
                    state.set_value(s_producer, press.core, down ? 1.0f : 0.0f);
                }
            }
        }
        if (press.isR3 && press.down) {
            anyScriptR3 = true;
        }
        if (press.isL3 && press.down) {
            anyScriptL3 = true;
        }
    }
    s_r3ScriptHeld = anyScriptR3;
    s_l3ScriptHeld = anyScriptL3;
}

} // namespace input_aurora
} // namespace monado
