// See input_aurora.hpp. This file only sees Aurora's headers.

#include "input_aurora.hpp"

#include "../../../include/monado/config.hpp"
#include "../ui/monado_ui.hpp"

#include <aurora/pad.hpp>
#include <aurora/wpad.h>
#include <aurora/wpad.hpp>
#include <dolphin/pad.h>

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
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

struct Press {
    ControlId classic;
    ControlId core; // for the Nunchuk; may be invalid
    uint32_t begin;
    uint32_t end;
    bool down = false;
};

std::vector<Press> s_script;
aurora::binding::ProducerId s_producer = aurora::binding::kInvalidProducerId;

struct PlayerOverride {
    Override input;
    bool changed = false;
    aurora::binding::ProducerId producer = aurora::binding::kInvalidProducerId;
};
PlayerOverride s_overrides[kPlayers];

struct Button {
    std::string_view name;
    ControlId classic;
    ControlId core; // for the Nunchuk; may be invalid
};

bool s_initialized = false;
std::optional<config::Controller> s_controller; // that the game sees
config::Coop s_coop = config::Coop::Off; // that the ports are set up for
bool s_isKeyboardLent = false; // to the second player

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

// Port 1 belongs to the second player.
void updateCoop() {
    const config::Coop coop = config::get().coop;
    if (s_coop != coop) {
        const bool wasOff = s_coop == config::Coop::Off;
        s_coop = coop;
        if (coop == config::Coop::Gamepads) {
            aurora::pad::set_port_auto(1);
        } else {
            aurora::pad::clear_port(1);
        }
        if (wasOff) {
            // The game has switched it off (CfPadTask::update)
            aurora_wpad_reconnect(1);
        }
    }
    // Without a gamepad the first player keeps the keyboard
    const bool isLent = coop == config::Coop::Keyboard && aurora::pad::port_controller(0) != 0;
    if (s_isKeyboardLent != isLent) {
        lendKeyboard(isLent);
    }
}

const std::array<Button, 15>& getButtons() {
    static const std::array<Button, 15> buttons = [] {
        const aurora::wpad::Controls& c = aurora::wpad::controls();
        return std::array<Button, 15>{{
            {"a", c.cl.a, c.a},          {"b", c.cl.b, c.b},          {"x", c.cl.x, c.one},
            {"y", c.cl.y, c.two},        {"plus", c.cl.plus, c.plus}, {"minus", c.cl.minus, c.minus},
            {"home", c.cl.home, c.home}, {"l", c.cl.l, c.fs.c},       {"r", c.cl.r, c.fs.z},
            {"zl", c.cl.zl, 0},          {"zr", c.cl.zr, 0},          {"up", c.cl.up, c.up},
            {"down", c.cl.down, c.down}, {"left", c.cl.left, c.left}, {"right", c.cl.right, c.right},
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
        if (std::sscanf(item.c_str(), "%u:%7[a-z]:%u", &frame, name, &held) >= 2) {
            for (const Button& button : getButtons()) {
                if (button.name == name) {
                    s_script.push_back({button.classic, button.core, frame, frame + held});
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

void updateOverride(int player) {
    PlayerOverride& override = s_overrides[player];
    const Override& input = override.input;
    const bool isEmpty = input.buttons.empty() && input.leftStick[0] == 0.0f && input.leftStick[1] == 0.0f &&
                         input.rightStick[0] == 0.0f && input.rightStick[1] == 0.0f;
    if (player != 0 && override.changed) {
        // Keeps the controller plugged in while nothing is held
        static const PADStatus sIdle = {};
        if (input.connected) {
            PADSetVirtualStatus(player, &sIdle);
        } else {
            PADClearVirtualStatus(player);
        }
    }
    if (isEmpty && !override.changed) {
        return;
    }
    override.changed = false;

    aurora::binding::State& state = aurora::pad::gameplay_state(player);
    if (override.producer == aurora::binding::kInvalidProducerId) {
        override.producer = state.add_producer();
    }
    // Every frame, because Aurora forgets the values when something blocks the input
    for (const Button& button : getButtons()) {
        const bool down = std::find(input.buttons.begin(), input.buttons.end(), button.name) !=
                          input.buttons.end();
        state.set_value(override.producer, button.classic, down ? 1.0f : 0.0f);
        state.set_value(override.producer, button.core, down ? 1.0f : 0.0f);
    }
    const aurora::wpad::Controls& c = aurora::wpad::controls();
    state.set_value(override.producer, c.cl.leftX, input.leftStick[0]);
    state.set_value(override.producer, c.cl.leftY, input.leftStick[1]);
    state.set_value(override.producer, c.fs.stickX, input.leftStick[0]);
    state.set_value(override.producer, c.fs.stickY, input.leftStick[1]);
    state.set_value(override.producer, c.cl.rightX, input.rightStick[0]);
    state.set_value(override.producer, c.cl.rightY, input.rightStick[1]);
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

bool isButton(const std::string& name) {
    const auto& buttons = getButtons();
    return std::any_of(buttons.begin(), buttons.end(),
                       [&](const Button& button) { return button.name == name; });
}

void setOverride(int player, const Override* input) {
    PlayerOverride& override = s_overrides[player];
    // The second controller stays unplugged until a test uses it
    if (player != 0 && input == nullptr && override.producer == aurora::binding::kInvalidProducerId) {
        return;
    }
    const bool wasConnected = override.input.connected;
    override.input = input != nullptr ? *input : Override();
    if (input == nullptr) {
        override.input.connected = wasConnected;
    }
    override.changed = true;
}

void init() {
    if (s_initialized) {
        return;
    }
    s_initialized = true;

    bindKeyboard();
    updateController();
    parseScript();
}

void update(uint32_t frame) {
    if (!s_initialized) {
        return;
    }
    updateController();
    updateCoop();
    // Aurora lets go of what is held, and does not report it again until it is pressed anew.
    // This also blocks MONADO_INPUT_SCRIPT and test_rpc.
    PADBlockInput(ui::isOpen());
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
    for (Press& press : s_script) {
        const bool down = frame >= press.begin && frame < press.end;
        if (down != press.down) {
            press.down = down;
            state.set_value(s_producer, press.classic, down ? 1.0f : 0.0f);
            if (press.core != aurora::binding::kInvalidControlId) {
                state.set_value(s_producer, press.core, down ? 1.0f : 0.0f);
            }
        }
    }
}

} // namespace input_aurora
} // namespace monado
