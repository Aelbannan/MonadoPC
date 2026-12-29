#pragma once

// Game UI textures (from menu.pkb, resolved through Aurora so HD texture packs apply)
// and semantic controller/keyboard prompt badges, exposed for monado_ui.cpp.

#include <imgui.h>

#include <cstdint>

namespace monado::ui_assets {

struct Texture {
    ImTextureID id = 0;
    float width = 0.0f;  // original logical width (from TPL or prompt PNG)
    float height = 0.0f; // original logical height
    bool isHdReplacement = false;

    explicit operator bool() const { return id != 0 && width > 0.0f && height > 0.0f; }
};

enum class PromptAction {
    PrevTab,
    NextTab,
    SwitchTab,
    Move,
    Change,
    Confirm,
    Back,
};

struct PromptBadge {
    Texture icon;            // non-empty for gamepad styles (Xbox / PlayStation / Switch)
    const char* keyLabel = ""; // menu keycap text for Keyboard mode or fallback
};

// Loads the needed UI TPL textures from the disc's menu.pkb (once, lazily).
void ensureLoaded();

// Returns a game UI texture by its TPL filename (e.g. "mf00_cursor01.tpl"), resolved through
// Aurora's static texture cache so HD texture pack overrides automatically apply and live-reload.
Texture getGameTexture(const char* tplName);

// Returns a semantic prompt badge (gamepad icon or keyboard keycap label) matching the active device.
PromptBadge getPromptBadge(PromptAction action);

// Releases all retained GPU handles on shutdown.
void shutdown();

} // namespace monado::ui_assets
