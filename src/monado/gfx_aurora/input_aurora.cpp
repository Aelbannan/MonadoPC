// See input_aurora.hpp. This file only sees Aurora's headers.

#include "input_aurora.hpp"

#include "../../../include/monado/config.hpp"
#include "../ui/monado_ui.hpp"

#include <aurora/pad.hpp>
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

Override s_override;
bool s_overrideChanged = false;
aurora::binding::ProducerId s_overrideProducer = aurora::binding::kInvalidProducerId;

struct Button {
    std::string_view name;
    ControlId classic;
    ControlId core; // for the Nunchuk; may be invalid
};

bool s_initialized = false;
std::optional<config::Controller> s_controller; // that the game sees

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

void updateOverride() {
    const bool isEmpty = s_override.buttons.empty() && s_override.leftStick[0] == 0.0f &&
                         s_override.leftStick[1] == 0.0f && s_override.rightStick[0] == 0.0f &&
                         s_override.rightStick[1] == 0.0f;
    if (isEmpty && !s_overrideChanged) {
        return;
    }
    s_overrideChanged = false;

    aurora::binding::State& state = aurora::pad::gameplay_state(0);
    if (s_overrideProducer == aurora::binding::kInvalidProducerId) {
        s_overrideProducer = state.add_producer();
    }
    // Every frame, because Aurora forgets the values when something blocks the input
    for (const Button& button : getButtons()) {
        const bool down = std::find(s_override.buttons.begin(), s_override.buttons.end(),
                                    button.name) != s_override.buttons.end();
        state.set_value(s_overrideProducer, button.classic, down ? 1.0f : 0.0f);
        state.set_value(s_overrideProducer, button.core, down ? 1.0f : 0.0f);
    }
    const aurora::wpad::Controls& c = aurora::wpad::controls();
    state.set_value(s_overrideProducer, c.cl.leftX, s_override.leftStick[0]);
    state.set_value(s_overrideProducer, c.cl.leftY, s_override.leftStick[1]);
    state.set_value(s_overrideProducer, c.fs.stickX, s_override.leftStick[0]);
    state.set_value(s_overrideProducer, c.fs.stickY, s_override.leftStick[1]);
    state.set_value(s_overrideProducer, c.cl.rightX, s_override.rightStick[0]);
    state.set_value(s_overrideProducer, c.cl.rightY, s_override.rightStick[1]);
}

} // namespace

bool isButton(const std::string& name) {
    const auto& buttons = getButtons();
    return std::any_of(buttons.begin(), buttons.end(),
                       [&](const Button& button) { return button.name == name; });
}

void setOverride(const Override* input) {
    s_override = input != nullptr ? *input : Override();
    s_overrideChanged = true;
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
    // Aurora lets go of what is held, and does not report it again until it is pressed anew.
    // This also blocks MONADO_INPUT_SCRIPT and test_rpc.
    PADBlockInput(ui::isOpen());
    updateOverride();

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
