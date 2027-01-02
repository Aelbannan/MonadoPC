// See monado_ui.hpp. This file only sees Aurora's headers.
//
// The settings go through monado::config by their names in monado.ini. Whoever needs one reads it
// there; aurora_host::applySettings passes on those that Aurora and SDL have to be told.

#include "monado_ui.hpp"
#include "ui_font.hpp"

#include "../../../include/monado/timings.hpp"
#include "../../../include/monado/config.hpp"
#include "../../../include/monado/graphics_presets.hpp"
#include "../../../include/monado/procedural_cave_bridge.hpp"
#include "../../../include/monado/profiles.hpp"
#include "../../../include/monado/shared_settings.hpp"
#include "../gfx_aurora/aurora_host.hpp"
#include "../gfx_aurora/input_aurora.hpp"
#include "../gfx_aurora/ui_assets.hpp"
#include "../recording/recorder.hpp"
#include "../update/update_checker.hpp"
#include "../util/crash_report.hpp"

#include <monado_version.h>

#include <imgui.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_misc.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace host = monado::aurora_host;

namespace monado {
namespace ui {
namespace {

using Clock = std::chrono::steady_clock;

// Changes are written this long after the last one, so that dragging a slider writes once.
constexpr std::chrono::milliseconds kSaveDelay{800};
constexpr std::chrono::milliseconds kFpsWindow{1000};
constexpr std::chrono::milliseconds kFpsUpdate{250};

// The note of an update goes away by itself: without a mouse nobody could dismiss it
constexpr std::chrono::seconds kBannerTime{20};

// How long the end of a recording is shown
constexpr std::chrono::seconds kRecordingNoteTime{6};

constexpr float kTextSize = 17.5f;
constexpr float kSmallTextSize = 15.0f;
constexpr float kHeadingSize = 20.0f;
constexpr float kTitleSize = 23.0f;
constexpr float kRowHeight = 36.0f;

constexpr const char* kVersion = "Replica Monado v" MONADO_VERSION_STRING " (" MONADO_GIT_HASH ")";

// Xenoblade Chronicles UI palette: warm stone/bronze frames, parchment-cream text, lime-green cursor
constexpr ImVec4 kText = {0.96f, 0.94f, 0.89f, 1.00f};
constexpr ImVec4 kDim = {0.68f, 0.65f, 0.58f, 1.00f};
constexpr ImVec4 kGold = {0.86f, 0.75f, 0.48f, 1.00f};
constexpr ImVec4 kGoldSoft = {0.72f, 0.63f, 0.42f, 1.00f};
constexpr ImVec4 kLime = {0.48f, 0.89f, 0.24f, 1.00f};
constexpr ImVec4 kLimeGlow = {0.58f, 0.96f, 0.32f, 1.00f};
constexpr ImVec4 kRed = {0.82f, 0.22f, 0.22f, 1.00f};
constexpr ImVec4 kRedHovered = {0.93f, 0.31f, 0.30f, 1.00f};
constexpr ImVec4 kCyan = {0.45f, 0.86f, 0.95f, 1.00f};
constexpr ImVec4 kPanelBg = {0.11f, 0.10f, 0.09f, 0.92f};
constexpr ImVec4 kInnerBg = {0.07f, 0.07f, 0.06f, 0.78f};
constexpr ImVec4 kBronzeBorder = {0.62f, 0.54f, 0.38f, 0.85f};

ImFont* s_smallFont = nullptr;
ImFont* s_headingFont = nullptr;
ImFont* s_titleFont = nullptr;

bool s_open = false;
bool s_visible = false;
bool s_menuBarShown = false;
bool s_quit = false;
int s_activeTab = 0;
bool s_focusFirstRow = false;
bool s_updateDismissed = false;
std::optional<Clock::time_point> s_bannerShown; // for the first time
int s_lastFrame = -1; // of ImGui
uint32_t s_recordingsEnded = 0;
std::optional<Clock::time_point> s_recordingEnded; // while that is shown

Clock::time_point s_lastChange;
bool s_saveFailed = false;
bool s_coopShown = false; // the tab, in this frame
bool s_wasJoining = false; // until the button that has ended it is let go

bool s_isRenaming = false; // the profile
bool s_focusName = false; // the text field
bool s_focusNameRow = false; // the row again, once the field is gone
char s_profileName[profiles::kMaxNameLength + 1] = "";

std::string s_infoTitle;
std::string s_infoDesc;
bool s_anyRowFocusedThisFrame = false;

std::deque<Clock::time_point> s_gameFrames;
Clock::time_point s_fpsUpdated;
float s_fps = 0.0f;
float s_frameMs = 0.0f;

ImVec4 withAlpha(ImVec4 color, float alpha) {
    color.w = alpha;
    return color;
}

ImU32 toU32(const ImVec4& color) { return ImGui::ColorConvertFloat4ToU32(color); }

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

// Changes from the settings window, until applyChanges. The game draws the rest of this frame with the old values:
// more memory for drawing is only there with the next one.
std::vector<std::function<void()>> s_changes;

void change(const char* key, const std::string& value) {
    s_changes.push_back([key = std::string(key), value] { config::change(key, value); });
    s_lastChange = Clock::now();
    s_saveFailed = false;
}

void change(const shared_settings::Setting& setting, int value) {
    s_changes.push_back([&setting, value] { setting.write(value); });
    s_lastChange = Clock::now();
    s_saveFailed = false;
}

void save() {
    if (config::hasUnsavedChanges() && !s_saveFailed && !config::save()) {
        s_saveFailed = true; // until the next change, not again with every frame
        std::fprintf(stderr, "[config] cannot write '%s'\n", config::getFilePath().c_str());
    }
}

void reset() {
    s_changes.push_back(config::resetToVanilla);
    host::requestFullscreen(false);
    s_lastChange = Clock::now();
    s_saveFailed = false;
}

void changeFullscreen(bool fullscreen) {
    change("fullscreen", fullscreen ? "true" : "false");
    host::requestFullscreen(fullscreen);
}

void openUrl(const std::string& url) {
    if (!SDL_OpenURL(url.c_str())) {
        std::fprintf(stderr, "[ui] cannot open %s: %s\n", url.c_str(), SDL_GetError());
    }
}

void openDirectory(const std::string& directory) {
    if (directory.empty() || !SDL_CreateDirectory(directory.c_str())) {
        std::fprintf(stderr, "[ui] no directory to open: %s\n", SDL_GetError());
        return;
    }
    std::error_code error;
    const std::u8string path =
        std::filesystem::absolute(
            std::filesystem::path(reinterpret_cast<const char8_t*>(directory.c_str())), error)
            .generic_u8string();
    if (error || path.empty()) {
        std::fprintf(stderr, "[ui] cannot resolve %s: %s\n", directory.c_str(),
                     error.message().c_str());
        return;
    }
    // Windows paths start with the letter of the drive
    const std::string url = (path.starts_with(u8'/') ? "file://" : "file:///") +
                            std::string(path.begin(), path.end());
    // Spaces are the usual case: macOS has the files in "Application Support"
    std::string escaped;
    for (const char c : url) {
        if (c == ' ' || c == '%' || c == '#' || c == '?') {
            char code[4];
            std::snprintf(code, sizeof(code), "%%%02X", static_cast<unsigned>(c));
            escaped += code;
        } else {
            escaped += c;
        }
    }
    if (!SDL_OpenURL(escaped.c_str())) {
        std::fprintf(stderr, "[ui] cannot open %s: %s\n", directory.c_str(), SDL_GetError());
    }
}

// ---------------------------------------------------------------------------
// Game UI Asset Drawing Helpers (with HD texture pack support via ui_assets)
// ---------------------------------------------------------------------------

// Draws a 9-slice Xenoblade window frame from game TPL textures (e.g. "mf00_reg00_win03" or "mf00_reg00_win01").
// Returns true if game textures were available and drawn.
bool drawGameNineSlice(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* prefix, float cornerSize,
                       ImU32 tint) {
    const std::string p(prefix);
    const auto tl = ui_assets::getGameTexture((p + "loc.tpl").c_str());
    const auto t = ui_assets::getGameTexture((p + "o.tpl").c_str());
    const auto tr = ui_assets::getGameTexture((p + "roc.tpl").c_str());
    const auto l = ui_assets::getGameTexture((p + "l.tpl").c_str());
    const auto c = ui_assets::getGameTexture((p + "c.tpl").c_str());
    const auto r = ui_assets::getGameTexture((p + "r.tpl").c_str());
    const auto bl = ui_assets::getGameTexture((p + "luc.tpl").c_str());
    const auto b = ui_assets::getGameTexture((p + "u.tpl").c_str());
    const auto br = ui_assets::getGameTexture((p + "ruc.tpl").c_str());
    if (!tl || !t || !tr || !l || !c || !r || !bl || !b || !br) {
        return false;
    }

    const float w = max.x - min.x;
    const float h = max.y - min.y;
    const float cs = std::min({cornerSize, w * 0.5f, h * 0.5f});
    const float x0 = min.x, x1 = min.x + cs, x2 = max.x - cs, x3 = max.x;
    const float y0 = min.y, y1 = min.y + cs, y2 = max.y - cs, y3 = max.y;

    dl->AddImage(tl.id, {x0, y0}, {x1, y1}, {0, 0}, {1, 1}, tint);
    dl->AddImage(t.id, {x1, y0}, {x2, y1}, {0, 0}, {1, 1}, tint);
    dl->AddImage(tr.id, {x2, y0}, {x3, y1}, {0, 0}, {1, 1}, tint);

    dl->AddImage(l.id, {x0, y1}, {x1, y2}, {0, 0}, {1, 1}, tint);
    dl->AddImage(c.id, {x1, y1}, {x2, y2}, {0, 0}, {1, 1}, tint);
    dl->AddImage(r.id, {x2, y1}, {x3, y2}, {0, 0}, {1, 1}, tint);

    dl->AddImage(bl.id, {x0, y2}, {x1, y3}, {0, 0}, {1, 1}, tint);
    dl->AddImage(b.id, {x1, y2}, {x2, y3}, {0, 0}, {1, 1}, tint);
    dl->AddImage(br.id, {x2, y2}, {x3, y3}, {0, 0}, {1, 1}, tint);
    return true;
}

// Draws a Xenoblade arrow icon (mf00_cursor01.tpl). `left` flips it horizontally.
void drawArrowIcon(ImDrawList* dl, ImVec2 center, float height, bool left, ImU32 tint) {
    const auto arrow = ui_assets::getGameTexture("mf00_cursor01.tpl");
    if (arrow) {
        const float aspect = arrow.width / arrow.height;
        const float w = height * aspect;
        const ImVec2 p0{center.x - w * 0.5f, center.y - height * 0.5f};
        const ImVec2 p1{center.x + w * 0.5f, center.y + height * 0.5f};
        // mf00_cursor01 points left by default; flip UVs for right arrow
        const ImVec2 uv0 = left ? ImVec2{0.0f, 0.0f} : ImVec2{1.0f, 0.0f};
        const ImVec2 uv1 = left ? ImVec2{1.0f, 1.0f} : ImVec2{0.0f, 1.0f};
        dl->AddImage(arrow.id, p0, p1, uv0, uv1, tint);
        return;
    }
    // Fallback triangle
    const float r = height * 0.38f;
    if (left) {
        dl->AddTriangleFilled({center.x - r, center.y}, {center.x + r * 0.6f, center.y - r},
                              {center.x + r * 0.6f, center.y + r}, tint);
    } else {
        dl->AddTriangleFilled({center.x + r, center.y}, {center.x - r * 0.6f, center.y - r},
                              {center.x - r * 0.6f, center.y + r}, tint);
    }
}

void drawPromptBadge(ui_assets::PromptAction action, float iconHeight = 20.0f) {
    const ui_assets::PromptBadge badge = ui_assets::getPromptBadge(action);
    if (badge.icon) {
        const float w = iconHeight * (badge.icon.width / badge.icon.height);
        ImGui::Image(badge.icon.id, {w, iconHeight});
        return;
    }
    // Keyboard keycap pill
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 tsz = ImGui::CalcTextSize(badge.keyLabel);
    const float padX = 7.0f;
    const float pillW = tsz.x + padX * 2.0f;
    const float pillH = iconHeight;
    ImGui::Dummy({pillW, pillH});
    dl->AddRectFilled(pos, {pos.x + pillW, pos.y + pillH}, toU32({0.18f, 0.16f, 0.13f, 0.95f}), 4.0f);
    dl->AddRect(pos, {pos.x + pillW, pos.y + pillH}, toU32(kGold), 4.0f, 0, 1.0f);
    dl->AddText({pos.x + padX, pos.y + (pillH - tsz.y) * 0.5f}, toU32(kGold), badge.keyLabel);
}

// ---------------------------------------------------------------------------
// Controller-Friendly Xenoblade Setting Rows
// ---------------------------------------------------------------------------

void setInfo(const char* title, const char* description) {
    s_infoTitle = title != nullptr ? title : "";
    s_infoDesc = description != nullptr ? description : "";
    s_anyRowFocusedThisFrame = true;
}

void heading(const char* text) {
    ImGui::Dummy({0.0f, 6.0f});
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float availW = ImGui::GetContentRegionAvail().x;

    ImGui::PushFont(s_headingFont);
    ImGui::TextColored(kGold, "%s", text);
    ImGui::PopFont();

    const float lineY = ImGui::GetCursorScreenPos().y - 2.0f;
    const auto lineTex = ui_assets::getGameTexture("mf00_com00_line01.tpl");
    if (lineTex) {
        dl->AddImage(lineTex.id, {pos.x, lineY}, {pos.x + availW, lineY + 4.0f}, {0, 0}, {1, 1},
                     toU32(withAlpha(kGold, 0.65f)));
    } else {
        dl->AddLine({pos.x, lineY + 1.0f}, {pos.x + availW, lineY + 1.0f},
                    toU32(withAlpha(kGold, 0.45f)), 1.5f);
    }
    ImGui::Dummy({0.0f, 4.0f});
}

struct RowInteraction {
    bool focused = false;
    bool hovered = false;
    bool active = false;
    bool stepLeft = false;
    bool stepRight = false;
    bool activate = false;
    ImVec2 min{};
    ImVec2 max{};
    ImVec2 ctrlMin{};
    ImVec2 ctrlMax{};
};

// Base unified focusable row: Up/Down moves between rows, Left/Right adjusts value, A/Enter/Click activates.
RowInteraction beginSettingRow(const char* id, const char* name, const char* description, bool changed,
                               bool disabled = false) {
    RowInteraction out;
    ImGui::PushID(id);
    if (disabled) {
        ImGui::BeginDisabled();
    }

    const float availW = ImGui::GetContentRegionAvail().x;
    const float rowH = kRowHeight;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    out.min = pos;
    out.max = {pos.x + availW, pos.y + rowH};

    const float ctrlW = std::min(340.0f, availW * 0.44f);
    out.ctrlMin = {out.max.x - ctrlW - 10.0f, pos.y + 4.0f};
    out.ctrlMax = {out.max.x - 10.0f, out.max.y - 4.0f};

    if (s_focusFirstRow && !disabled) {
        ImGui::SetWindowFocus();
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
        s_focusFirstRow = false;
    }

    const bool clicked = ImGui::InvisibleButton("##row", {availW, rowH}, ImGuiButtonFlags_EnableNav);
    if (ImGui::IsItemFocused()) {
        ImGui::SetItemDefaultFocus();
    }
    out.hovered = ImGui::IsItemHovered();
    out.focused = ImGui::IsItemFocused();
    out.active = out.focused || out.hovered;

    if (out.active && !disabled) {
        setInfo(name, description);
    }

    if (!disabled) {
        if (out.focused) {
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft, true)) {
                out.stepLeft = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight, true)) {
                out.stepRight = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
                out.activate = true;
            }
        }
        if (clicked) {
            out.activate = true;
        }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Subtle alternating row backdrop
    const bool highlight = out.active && !disabled;
    if (highlight) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.0f);
        const ImVec4 bg = withAlpha(kLime, 0.10f + 0.05f * pulse);
        const ImVec4 border = withAlpha(kLimeGlow, 0.78f + 0.22f * pulse);
        dl->AddRectFilled(out.min, out.max, toU32(bg), 5.0f);
        dl->AddRect(out.min, out.max, toU32(border), 5.0f, 0, 2.0f);
    } else {
        dl->AddRectFilled(out.min, out.max, toU32({1.0f, 1.0f, 1.0f, 0.025f}), 4.0f);
        dl->AddLine({out.min.x + 8.0f, out.max.y}, {out.max.x - 8.0f, out.max.y},
                    toU32({0.62f, 0.54f, 0.38f, 0.14f}), 1.0f);
    }

    // Label on the left
    const ImVec4 labelColor = disabled ? withAlpha(kDim, 0.55f)
                              : changed ? kCyan
                              : highlight ? ImVec4{1.0f, 1.0f, 0.96f, 1.0f}
                                          : kText;
    const float textY = pos.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f;
    dl->AddText({pos.x + 14.0f, textY}, toU32(labelColor), name);

    if (disabled) {
        ImGui::EndDisabled();
    }
    ImGui::PopID();
    return out;
}

void drawValueBox(ImDrawList* dl, const RowInteraction& row, const char* valueText, bool showArrows,
                  bool disabled) {
    const bool highlight = row.active && !disabled;
    const ImVec4 boxBg = highlight ? ImVec4{0.08f, 0.11f, 0.07f, 0.88f} : ImVec4{0.06f, 0.06f, 0.05f, 0.65f};
    const ImVec4 boxBorder = highlight ? withAlpha(kLime, 0.65f) : withAlpha(kBronzeBorder, 0.45f);
    dl->AddRectFilled(row.ctrlMin, row.ctrlMax, toU32(boxBg), 4.0f);
    dl->AddRect(row.ctrlMin, row.ctrlMax, toU32(boxBorder), 4.0f, 0, 1.2f);

    const float midY = (row.ctrlMin.y + row.ctrlMax.y) * 0.5f;
    if (showArrows) {
        const ImU32 arrowCol = toU32(disabled ? withAlpha(kDim, 0.35f)
                                     : highlight ? kLimeGlow
                                                 : withAlpha(kGold, 0.65f));
        drawArrowIcon(dl, {row.ctrlMin.x + 16.0f, midY}, 16.0f, true, arrowCol);
        drawArrowIcon(dl, {row.ctrlMax.x - 16.0f, midY}, 16.0f, false, arrowCol);
    }

    const ImVec2 sz = ImGui::CalcTextSize(valueText);
    const float tx = (row.ctrlMin.x + row.ctrlMax.x - sz.x) * 0.5f;
    const float ty = midY - sz.y * 0.5f;
    const ImU32 textCol = toU32(disabled ? withAlpha(kDim, 0.55f) : kText);
    dl->AddText({tx, ty}, textCol, valueText);
}

// Checks if the user clicked the left or right half of the value box with the mouse.
void applyMouseArrowClick(RowInteraction& row) {
    if (!row.activate || !row.hovered || !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        return;
    }
    const float mx = ImGui::GetIO().MousePos.x;
    const float midX = (row.ctrlMin.x + row.ctrlMax.x) * 0.5f;
    if (mx >= row.ctrlMin.x && mx < midX) {
        row.stepLeft = true;
        row.activate = false;
    } else if (mx >= midX && mx <= row.ctrlMax.x) {
        row.stepRight = true;
        row.activate = false;
    }
}

// Shared slider row for percentage settings and Master Volume. Returns the updated value.
int sliderRow(const char* id, const char* label, const char* help, int value, int min, int max, int vanilla,
              int step = 5, bool disabled = false) {
    RowInteraction row = beginSettingRow(id, label, help, value != vanilla, disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    int newValue = value;
    const ImVec2 barMin{row.ctrlMin.x + 32.0f, row.ctrlMin.y + 6.0f};
    const ImVec2 barMax{row.ctrlMax.x - 76.0f, row.ctrlMax.y - 6.0f};
    if (!disabled && row.hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float mx = ImGui::GetIO().MousePos.x;
        if (mx >= barMin.x && mx <= barMax.x) {
            const float t = std::clamp((mx - barMin.x) / std::max(1.0f, barMax.x - barMin.x), 0.0f, 1.0f);
            newValue = static_cast<int>(std::lround(min + t * (max - min)));
        }
    }
    if (!disabled) {
        if (row.stepLeft) {
            newValue = std::max(min, value - step);
        } else if (row.stepRight) {
            newValue = std::min(max, value + step);
        }
        if (row.activate && row.hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            const float mx = ImGui::GetIO().MousePos.x;
            if (mx >= row.ctrlMin.x && mx < barMin.x) {
                newValue = std::max(min, value - step);
            } else if (mx > barMax.x && mx <= row.ctrlMax.x) {
                newValue = std::min(max, value + step);
            }
        }
    }

    const bool highlight = row.active && !disabled;
    const ImVec4 boxBg = highlight ? ImVec4{0.08f, 0.11f, 0.07f, 0.88f} : ImVec4{0.06f, 0.06f, 0.05f, 0.65f};
    const ImVec4 boxBorder = highlight ? withAlpha(kLime, 0.65f) : withAlpha(kBronzeBorder, 0.45f);
    dl->AddRectFilled(row.ctrlMin, row.ctrlMax, toU32(boxBg), 4.0f);
    dl->AddRect(row.ctrlMin, row.ctrlMax, toU32(boxBorder), 4.0f, 0, 1.2f);

    const float midY = (row.ctrlMin.y + row.ctrlMax.y) * 0.5f;
    const ImU32 arrowCol = toU32(disabled ? withAlpha(kDim, 0.35f) : highlight ? kLimeGlow : withAlpha(kGold, 0.65f));
    drawArrowIcon(dl, {row.ctrlMin.x + 15.0f, midY}, 15.0f, true, arrowCol);
    drawArrowIcon(dl, {row.ctrlMax.x - 15.0f, midY}, 15.0f, false, arrowCol);

    const float frac = max > min ? std::clamp(static_cast<float>(newValue - min) / static_cast<float>(max - min), 0.0f, 1.0f) : 0.0f;
    dl->AddRectFilled(barMin, barMax, toU32({0.18f, 0.17f, 0.15f, 0.90f}), 3.0f);
    const float fillX = barMin.x + (barMax.x - barMin.x) * frac;
    if (fillX > barMin.x) {
        dl->AddRectFilled(barMin, {fillX, barMax.y},
                          toU32(disabled ? withAlpha(kDim, 0.4f) : highlight ? kLime : kGold), 3.0f);
    }
    dl->AddRect(barMin, barMax, toU32(withAlpha(kBronzeBorder, 0.5f)), 3.0f);

    char pct[16];
    std::snprintf(pct, sizeof(pct), "%d%%", newValue);
    const ImVec2 sz = ImGui::CalcTextSize(pct);
    dl->AddText({barMax.x + 8.0f, midY - sz.y * 0.5f}, toU32(disabled ? withAlpha(kDim, 0.55f) : kText), pct);
    return newValue;
}

void percentRow(const char* label, const char* help, const char* key, int value, int max, int min = 0,
                int vanilla = 0, int step = 5, bool disabled = false) {
    const int next = sliderRow(key, label, help, value, min, max, vanilla, step, disabled);
    if (next != value) {
        change(key, std::to_string(next));
    }
}

void drawToggleVisual(ImDrawList* dl, const RowInteraction& row, bool value, bool disabled) {
    const bool highlight = row.active && !disabled;
    const ImVec4 boxBg = highlight ? ImVec4{0.08f, 0.11f, 0.07f, 0.88f} : ImVec4{0.06f, 0.06f, 0.05f, 0.65f};
    const ImVec4 boxBorder = highlight ? withAlpha(kLime, 0.65f) : withAlpha(kBronzeBorder, 0.45f);
    dl->AddRectFilled(row.ctrlMin, row.ctrlMax, toU32(boxBg), 4.0f);
    dl->AddRect(row.ctrlMin, row.ctrlMax, toU32(boxBorder), 4.0f, 0, 1.2f);

    const float midY = (row.ctrlMin.y + row.ctrlMax.y) * 0.5f;
    const float boxSize = 18.0f;
    const ImVec2 cbMin{row.ctrlMin.x + 14.0f, midY - boxSize * 0.5f};
    const ImVec2 cbMax{cbMin.x + boxSize, cbMin.y + boxSize};
    const auto cbTex = ui_assets::getGameTexture("mf00_reg00_chbx.tpl");
    const auto chkTex = ui_assets::getGameTexture("mf00_reg00_ch.tpl");
    if (cbTex) {
        dl->AddImage(cbTex.id, cbMin, cbMax, {0, 0}, {1, 1},
                     toU32(disabled ? withAlpha(kDim, 0.45f) : kGold));
        if (value && chkTex) {
            dl->AddImage(chkTex.id, {cbMin.x - 1.0f, cbMin.y - 3.0f}, {cbMax.x + 2.0f, cbMax.y + 1.0f},
                         {0, 0}, {1, 1}, toU32(disabled ? withAlpha(kDim, 0.5f) : kLimeGlow));
        }
    } else {
        dl->AddRectFilled(cbMin, cbMax, toU32(value ? kLime : ImVec4{0.18f, 0.17f, 0.15f, 1.0f}), 3.0f);
        dl->AddRect(cbMin, cbMax, toU32(kGold), 3.0f);
    }

    const char* label = value ? "On" : "Off";
    const ImVec2 sz = ImGui::CalcTextSize(label);
    const ImU32 textCol = toU32(disabled ? withAlpha(kDim, 0.55f) : value ? kLimeGlow : kDim);
    dl->AddText({(row.ctrlMin.x + row.ctrlMax.x - sz.x) * 0.5f, midY - sz.y * 0.5f}, textCol, label);
}

void toggleRow(const char* name, const char* description, const char* key, bool value, bool vanilla,
               bool disabled = false) {
    RowInteraction row = beginSettingRow(key, name, description, value != vanilla, disabled);
    if (!disabled && (row.activate || row.stepLeft || row.stepRight)) {
        value = !value;
        change(key, value ? "true" : "false");
    }
    drawToggleVisual(ImGui::GetWindowDrawList(), row, value, disabled);
}

using shared_settings::Choice;

template <size_t COUNT>
void cycleRow(const char* name, const char* description, const char* key,
              const Choice (&choices)[COUNT], int selected, bool disabled = false) {
    RowInteraction row = beginSettingRow(key, name, description, selected != 0, disabled);
    applyMouseArrowClick(row);
    const int count = static_cast<int>(COUNT);
    int next = selected;
    if (!disabled) {
        if (row.stepLeft) {
            next = (selected <= 0 ? count - 1 : selected - 1);
        } else if (row.stepRight || row.activate) {
            next = (selected < 0 || selected >= count - 1) ? 0 : selected + 1;
        }
        if (next != selected && next >= 0 && next < count) {
            change(key, choices[next].value);
            selected = next;
        }
    }
    const char* text = (selected >= 0 && selected < count) ? choices[selected].label : "Custom";
    drawValueBox(ImGui::GetWindowDrawList(), row, text, true, disabled);
}

template <size_t COUNT>
void choiceRow(const char* name, const char* description, const char* key,
               const Choice (&choices)[COUNT], int selected, bool disabled = false) {
    cycleRow(name, description, key, choices, selected, disabled);
}

template <size_t COUNT>
void listRow(const char* name, const char* description, const char* key,
             const Choice (&choices)[COUNT], int selected, bool disabled = false) {
    cycleRow(name, description, key, choices, selected, disabled);
}

bool actionRow(const char* id, const char* name, const char* description, const char* buttonLabel,
               bool danger = false, bool disabled = false) {
    RowInteraction row = beginSettingRow(id, name, description, false, disabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool highlight = row.active && !disabled;
    const ImVec4 bg = disabled ? ImVec4{0.10f, 0.10f, 0.09f, 0.45f}
                      : danger ? (highlight ? kRedHovered : kRed)
                               : (highlight ? withAlpha(kLime, 0.28f) : ImVec4{0.18f, 0.16f, 0.13f, 0.85f});
    const ImVec4 border = disabled ? withAlpha(kDim, 0.3f)
                          : danger ? kRedHovered
                                   : (highlight ? kLimeGlow : kBronzeBorder);
    dl->AddRectFilled(row.ctrlMin, row.ctrlMax, toU32(bg), 4.0f);
    dl->AddRect(row.ctrlMin, row.ctrlMax, toU32(border), 4.0f, 0, 1.4f);

    const ImVec2 sz = ImGui::CalcTextSize(buttonLabel);
    const float midY = (row.ctrlMin.y + row.ctrlMax.y) * 0.5f;
    dl->AddText({(row.ctrlMin.x + row.ctrlMax.x - sz.x) * 0.5f, midY - sz.y * 0.5f},
                toU32(disabled ? withAlpha(kDim, 0.55f) : kText), buttonLabel);
    return !disabled && row.activate;
}

void infoValueRow(const char* id, const char* name, const char* description, const char* valueText,
                  const ImVec4& valueColor = kText) {
    RowInteraction row = beginSettingRow(id, name, description, false, false);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float midY = (row.ctrlMin.y + row.ctrlMax.y) * 0.5f;
    const ImVec2 sz = ImGui::CalcTextSize(valueText);
    dl->AddText({row.ctrlMax.x - sz.x - 6.0f, midY - sz.y * 0.5f}, toU32(valueColor), valueText);
}

// Brightness, contrast and color strength that go well together. The first is the default.
constexpr struct {
    const char* label;
    int brightness, contrast, saturation;
} COLOR_PRESETS[] = {{"Default", 100, 100, 100}, {"Soft", 90, 110, 105}, {"Rich", 85, 110, 110}, {"Bold", 80, 115, 115}};

void colorPresetRow(const config::PictureFinish& finish) {
    constexpr int COUNT = static_cast<int>(std::size(COLOR_PRESETS));
    int selected = -1;
    for (int i = 0; i < COUNT; i++) {
        const auto& preset = COLOR_PRESETS[i];
        if (finish.brightness == preset.brightness && finish.contrast == preset.contrast &&
            finish.saturation == preset.saturation) {
            selected = i;
        }
    }
    RowInteraction row = beginSettingRow(
        "color_preset", "Color Preset",
        "Sets the three sliders below: Brightness, Contrast and Color Strength.", selected != 0);
    applyMouseArrowClick(row);
    int pressed = -1;
    if (row.stepLeft) {
        pressed = selected <= 0 ? COUNT - 1 : selected - 1;
    } else if (row.stepRight || row.activate) {
        pressed = (selected < 0 || selected >= COUNT - 1) ? 0 : selected + 1;
    }
    if (pressed >= 0) {
        const auto& preset = COLOR_PRESETS[pressed];
        change("picture_brightness", std::to_string(preset.brightness));
        change("picture_contrast", std::to_string(preset.contrast));
        change("picture_saturation", std::to_string(preset.saturation));
        selected = pressed;
    }
    drawValueBox(ImGui::GetWindowDrawList(), row, selected >= 0 ? COLOR_PRESETS[selected].label : "Custom",
                 true, false);
}

// Which choice has the value of a setting, -1 for none: monado.ini also takes numbers in between.
template <size_t COUNT>
int findChoice(const Choice (&choices)[COUNT], int value) {
    for (int i = 0; i < static_cast<int>(COUNT); i++) {
        if (std::to_string(value) == choices[i].value) {
            return i;
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------

constexpr struct {
    const char* label;
    int width, height;
} kWindowSizes[] = {{"1280×720 (720p)", 1280, 720},
                    {"1920×1080 (1080p)", 1920, 1080},
                    {"2560×1440 (1440p)", 2560, 1440},
                    {"3440×1440 (21:9 UW)", 3440, 1440},
                    {"3840×2160 (4K)", 3840, 2160}};
constexpr Choice kResolutions[] = {
    {"1x (Window Size)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"}, {"Auto (Up to 4K)", "auto"}};
constexpr Choice kGrassDensities[] = {
    {"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"},
    {"5x", "5"},           {"6x", "6"}, {"7x", "7"}, {"8x", "8"}};
constexpr Choice kGrassDistances[] = {{"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"}, {"5x", "5"}};
constexpr Choice kBakedShadings[] = {
    {"Vanilla", "100"}, {"75%", "75"}, {"50%", "50"}, {"25%", "25"}, {"0%", "0"}};
// Of the current map
constexpr Choice kMapSwitch[] = {{"Auto", "auto"}, {"On", "true"}, {"Off", "false"}};
constexpr Choice kMapBakedShadings[] = {{"Auto", "auto"}, {"100%", "100"}, {"75%", "75"},
                                        {"50%", "50"},    {"25%", "25"},   {"0%", "0"}};
constexpr Choice kMapDarknesses[] = {{"Auto", "auto"}, {"0%", "0"},   {"10%", "10"}, {"20%", "20"}, {"30%", "30"},
                                     {"40%", "40"},   {"50%", "50"}, {"60%", "60"}, {"70%", "70"}};
constexpr Choice kMapCharacterDarknesses[] = {{"Auto", "auto"}, {"0%", "0"},   {"15%", "15"}, {"25%", "25"},
                                              {"35%", "35"},   {"50%", "50"}, {"60%", "60"}, {"70%", "70"}};
constexpr Choice kAmbientOcclusions[] = {
    {"Off (Vanilla)", "0"}, {"Low", "35"}, {"Medium", "60"}, {"High", "100"}};
constexpr Choice kOcclusionMethods[] = {{"Standard", "standard"}, {"GTAO", "gtao"}};
constexpr Choice kCharacterShadows[] = {{"Round (Vanilla)", "round"}, {"Real Shape", "real"}};
constexpr Choice kAnisotropicFilterings[] = {{"Off (Vanilla)", "off"}, {"8x", "8x"}, {"16x", "16x"}};
constexpr Choice kAntiAliasings[] = {{"Off (Vanilla)", "off"}, {"FXAA", "fxaa"}, {"SMAA", "smaa"}};
constexpr Choice kCharacterDistances[] = {
    {"1x (Vanilla)", "1"}, {"2x", "2"}, {"4x", "4"}, {"8x", "8"}};
constexpr Choice kMapDistances[] = {{"1x (Vanilla)", "1"}, {"2x", "2"}, {"3x", "3"}};
constexpr Choice kDetailedStatusIcons[] = {{"In Enhanced Profiles", "enhanced"}, {"On", "on"}, {"Off (Vanilla)", "off"}};
constexpr Choice kAspects[] = {
    {"Vanilla (16:9)", "vanilla"}, {"Auto (Window, Hor+)", "auto"},
    {"21:9 Ultrawide (Hor+)", "21:9"}, {"4:3", "4:3"}};
constexpr Choice kFpsModes[] = {
    {"30 FPS (Vanilla)", "vanilla"},
    {"Uncapped / Fast", "uncapped"},
    {"60 FPS", "60"},
    {"60 FPS Blended", "60-blended"}};
constexpr Choice kCorners[] = {{"Off", "off"},
                               {"Top-Left", "top-left"},
                               {"Top-Right", "top-right"},
                               {"Bottom-Left", "bottom-left"},
                               {"Bottom-Right", "bottom-right"}};
constexpr Choice kControllers[] = {{"Classic Controller", "classic"},
                                   {"Wii Remote + Nunchuk", "nunchuk"}};
constexpr Choice kRecordingHeights[] = {{"720p", "720"}, {"1080p", "1080"}, {"1440p", "1440"}};
constexpr Choice kRecordingQualities[] = {{"Normal", "normal"}, {"High", "high"}};

void windowSizeRow(const config::Config& c) {
    const config::Config vanilla;
    const bool isFs = host::isFullscreen();
    RowInteraction row = beginSettingRow(
        "resolution", "Window Resolution",
        isFs ? "Fullscreen always uses the native size of the display." : "The size of the game window.",
        c.windowWidth != vanilla.windowWidth || c.windowHeight != vanilla.windowHeight, isFs);
    if (isFs) {
        const host::PictureSize size = host::getPictureSize();
        char text[48];
        std::snprintf(text, sizeof(text), "Fullscreen: %u×%u", size.windowWidth, size.windowHeight);
        drawValueBox(ImGui::GetWindowDrawList(), row, text, false, true);
        return;
    }

    constexpr int COUNT = static_cast<int>(std::size(kWindowSizes));
    int selected = -1;
    char current[48];
    std::snprintf(current, sizeof(current), "Custom (%d×%d)", c.windowWidth, c.windowHeight);
    for (int i = 0; i < COUNT; i++) {
        if (kWindowSizes[i].width == c.windowWidth && kWindowSizes[i].height == c.windowHeight) {
            selected = i;
            std::snprintf(current, sizeof(current), "%s", kWindowSizes[i].label);
        }
    }
    applyMouseArrowClick(row);
    int next = selected;
    if (row.stepLeft) {
        next = selected <= 0 ? COUNT - 1 : selected - 1;
    } else if (row.stepRight || row.activate) {
        next = (selected < 0 || selected >= COUNT - 1) ? 0 : selected + 1;
    }
    if (next != selected && next >= 0 && next < COUNT) {
        change("resolution",
               std::to_string(kWindowSizes[next].width) + "x" + std::to_string(kWindowSizes[next].height));
        std::snprintf(current, sizeof(current), "%s", kWindowSizes[next].label);
    }
    drawValueBox(ImGui::GetWindowDrawList(), row, current, true, false);
}

void resolutionScaleRow(const config::Config& c) {
    const host::PictureSize size = host::getPictureSize();
    char help[200];
    std::snprintf(help, sizeof(help),
                  "Draws the scene in a multiple of the window's size, and shrinks it. More looks smoother and costs "
                  "more. Now %u×%u for a window of %u×%u pixels.",
                  size.width, size.height, size.windowWidth, size.windowHeight);
    listRow("Internal Resolution", help, "resolution_scale", kResolutions,
            c.resolutionScale == config::AUTO_RESOLUTION_SCALE ? static_cast<int>(std::size(kResolutions)) - 1
                                                              : c.resolutionScale - 1);
}

void graphicsPresetRow(const config::Config& c) {
    const int selected = config::findGraphicsPreset(c);
    RowInteraction row = beginSettingRow(
        "graphics_preset", selected < 0 ? "Graphics Preset: Custom" : "Graphics Preset",
        shared_settings::find("graphics_preset").help, selected != 0);
    applyMouseArrowClick(row);
    int next = -1;
    if (row.stepLeft) {
        next = selected <= 0 ? config::GRAPHICS_PRESET_COUNT - 1 : selected - 1;
    } else if (row.stepRight || row.activate) {
        next = (selected < 0 || selected >= config::GRAPHICS_PRESET_COUNT - 1) ? 0 : selected + 1;
    }
    if (next >= 0) {
        change(shared_settings::find("graphics_preset"), next);
    }
    const char* text = selected >= 0 ? config::getGraphicsPresetName(selected) : "Custom";
    drawValueBox(ImGui::GetWindowDrawList(), row, text, true, false);
}

void drawGraphics(const config::Config& c) {
    heading("Quality");
    graphicsPresetRow(c);

    heading("Display");
    windowSizeRow(c);
    resolutionScaleRow(c);
    listRow("Aspect Ratio",
            "Vanilla is 16:9 as on the Wii, with black bars in other windows. Auto and 21:9 widen "
            "the view of the scene without stretching it; menus stay 16:9 in the middle. 4:3 "
            "squeezes the picture.",
            "aspect_ratio", kAspects, static_cast<int>(c.aspectMode));
    toggleRow("Target in the Whole Window",
              "With Auto or 21:9, enemies and people at the sides can be selected as well. Off, only those in the "
              "part that the Wii shows.",
              "wide_targeting", c.wideTargeting, false,
              c.aspectMode != config::AspectMode::Auto && c.aspectMode != config::AspectMode::Ultrawide);

    {
        bool fullscreen = host::isFullscreen();
        RowInteraction row = beginSettingRow("fullscreen", "Fullscreen", "F11 switches at any time.", fullscreen);
        if (row.activate || row.stepLeft || row.stepRight) {
            fullscreen = !fullscreen;
            changeFullscreen(fullscreen);
        }
        drawToggleVisual(ImGui::GetWindowDrawList(), row, fullscreen, false);
    }

    const shared_settings::Setting& hud = shared_settings::find("hud_scale");
    percentRow(hud.name, hud.help, hud.key, c.hudScale, hud.max, hud.min, hud.vanilla, hud.step);
    toggleRow("Chance Art Markers",
              "Marks arts with a \"!\" on a blue badge while their special effect would take place, like Back Slash behind an enemy.",
              "chance_art_markers", c.chanceArtMarkers, true);
    listRow("Detailed Status Icons",
            "Shows all buffs and debuffs of the target and the party at once, and how much of their time is left. Off shows "
            "them one at a time, as on the Wii.",
            "detailed_status_icons", kDetailedStatusIcons, static_cast<int>(c.detailedStatusIcons));
    toggleRow("Top Enemy Nameplate",
              "Pins the selected enemy's name, level, HP bar and statuses to the top center, and moves active visions to "
              "a compact top-right stack.",
              "top_enemy_nameplate", c.topEnemyNameplate, false);
    toggleRow("VSync", "Waits for the screen, against tearing. Has no effect while uncapped.",
              "vsync", c.vsync, true);
    toggleRow("Async Shaders",
              "New objects can show up a moment late, but do not make the game stutter. Off "
              "waits for them, so that none is ever missing from the picture.",
              "async_shaders", c.asyncShaders, true);

    heading("Sharpness and Distance");
    choiceRow("Anisotropic Filtering",
              "Keeps the ground, paths and walls sharp where they are seen at an angle.",
              "anisotropic_filtering", kAnisotropicFilterings,
              static_cast<int>(c.anisotropicFiltering));
    choiceRow("Anti-Aliasing",
              "Smooths the jagged edges of the scene, those of grass and leaves too. SMAA keeps more "
              "detail than FXAA. A higher internal resolution looks best, and goes with both.",
              "anti_aliasing", kAntiAliasings, static_cast<int>(c.antiAliasing));
    choiceRow("Map Distance",
              "How far away the objects of the maps are drawn, and in full detail. Characters have "
              "their own setting.",
              "map_distance", kMapDistances, c.mapDistance - 1);
    choiceRow("Character Distance",
              "How far away enemies and other characters appear, and how many at once. They notice "
              "you no sooner than on the Wii.",
              "character_distance", kCharacterDistances,
              findChoice(kCharacterDistances, c.characterDistance));

    heading("Light and Shade");
    choiceRow("Baked Shading",
              "The light and shade that is painted into the maps, and into the plants on them. "
              "Less of it makes every surface more even.",
              "baked_shading", kBakedShadings, findChoice(kBakedShadings, c.bakedShading));
    choiceRow("Ambient Occlusion", "Darkens corners, creases and the ground under things.",
              "ambient_occlusion", kAmbientOcclusions,
              findChoice(kAmbientOcclusions, c.ambientOcclusion));
    choiceRow("Occlusion Method",
              "GTAO measures how much of the sky each point sees, where Standard estimates it.",
              "ambient_occlusion_method", kOcclusionMethods,
              static_cast<int>(c.ambientOcclusionMethod), c.ambientOcclusion == 0);
    percentRow("Painted Distance",
               "Scenery far away gets paler and takes on the color of the air, as in a painting. Only outdoors, and "
               "less where the game has fog of its own.",
               "painted_distance", c.paintedDistance, 100);
    percentRow("Haze Distance",
               "How far away the haze of Painted Distance begins and thickens. Less brings it closer.",
               "haze_distance", c.hazeDistance, 400, 25, 100, 25, c.paintedDistance == 0);
    toggleRow("Soft Sunsets",
              "The brightest part of the evening sky keeps its colors. On the Wii it is one flat yellow near the horizon.",
              "soft_sunsets", c.softSunsets, false);
    percentRow("Background Blur",
               "Softens what is behind the characters when a cutscene shows a face up close.",
               "background_blur", c.backgroundBlur, 100);
    choiceRow("Character Shadows",
              "Real Shape has the outline of the characters, and they also shade themselves and "
              "each other. Those far away keep a round one.",
              "character_shadows", kCharacterShadows, static_cast<int>(c.characterShadows));
    toggleRow("Scenery Shadows",
              "Buildings, trees and cliffs around the party cast shadows outdoors. Real sunlight takes the "
              "place of the painted light there.",
              "scenery_shadows", c.sceneryShadows, false);
    toggleRow("Smooth Scenery Lighting",
              "Lights the scenery at each pixel, not only at the corners of its triangles. A small difference, most "
              "of it on round objects. Most ground and cliffs only have such light with Scenery Shadows.",
              "scenery_pixel_lighting", c.sceneryPixelLighting, false);
    percentRow("Surface Relief",
               "Makes the ground, walls and rocks look less flat. Gaps between stones seem deep, and have shadows from the "
               "sun.",
               "surface_relief", c.surfaceRelief, 100);
    percentRow("Metal Shine",
               "Mechon shine like metal. So do Sword Valley, Galahad Fortress and the maps of Mechonis, where metal without "
               "rust also mirrors what is in the picture.",
               "metal_shine", c.metalShine, 100);
    percentRow("Energy Lines",
               "The light that runs along the lines on Mechon with a face is brighter, and glows.",
               "energy_lines", c.energyLines, 100);
    toggleRow("Moving Sun",
              "The light of the sun and the moon moves over the sky with the time of day, and the shadows with it. "
              "They are long in the morning and evening. Cutscenes keep their own light.",
              "moving_sun", c.movingSun, false, !c.sceneryShadows);
    toggleRow("Better Water",
              "New water in the style of the game: clear shallows, waves, surf that leaves wet sand, rivers that "
              "flow, and mist below waterfalls. Replaces the game's water and that of texture packs.",
              "better_water", c.betterWater, false);
    toggleRow("Water Reflections",
              "Better Water mirrors the scenery and the sky. Draws the scenery a second time, which costs a lot of "
              "speed.",
              "full_reflections", c.fullReflections, false, !c.betterWater);
    toggleRow("Scenery Lamps",
              "Lamps light the ground, walls and ceilings around them, in the place of the painted light there. "
              "Not in High Entia Tomb, Memory Space, Mechonis Core and Junks. Frontier Village also has Scenery "
              "Shadows inside then.",
              "scenery_lamps", c.sceneryLamps, false);
    toggleRow("Lamp Shadows", "Characters, posts, crates and walls cast shadows from the strongest lamp nearby.",
              "scenery_lamp_shadows", c.sceneryLampShadows, false, !c.sceneryLamps);
    percentRow("Darker Nights",
               "Less light at night, but not from lamps. Also inside Frontier Village, which is open at the top. "
               "With Scenery Lamps at least 60% near them on maps that are outdoors, but less in Colony 6 until it "
               "is rebuilt.",
               "night_darkness", c.nightDarkness, config::MAX_DARKNESS);
    percentRow("Darkness Away from Lamps",
               "With Scenery Lamps, how dark the scenery gets at most at night where no lamp is near. "
               "Only on maps that are outdoors.",
               "open_darkness", c.openDarkness, config::MAX_DARKNESS, 0, config::Config{}.openDarkness, 5, !c.sceneryLamps);
    percentRow("Characters Away from Lamps", "The same for characters, enemies and objects.",
               "open_character_darkness", c.openCharacterDarkness, config::MAX_DARKNESS, 0,
               config::Config{}.openCharacterDarkness, 5, !c.sceneryLamps);
    percentRow("Bluer Nights",
               "Moonlight is bluer, but as bright. Lamps keep their colors. Not on Valak Mountain, where nights are "
               "yellow.",
               "blue_nights", c.blueNights, 100);
    percentRow("Darker Indoors",
               "Less light in caves and buildings, but not from lamps. "
               "With Scenery Lamps at least 10 to 50% on most of those maps.",
               "indoor_darkness", c.indoorDarkness, config::MAX_DARKNESS);

    heading("Glow and Color");
    {
        const config::PictureFinish& finish = c.pictureFinish;
        percentRow("Glow", "Bloom: a soft glow around lamps, flames and other lights in dark places. None in bright daylight.",
                   "glow", finish.glow, 100);
        percentRow("Sharpening", "Brings out fine detail, also what anti-aliasing has softened.",
                   "sharpening", finish.sharpening, 100);
        colorPresetRow(finish);
        percentRow("Brightness", "Of the scene. Black and white stay as they are.", "picture_brightness",
                   finish.brightness, config::MAX_PICTURE_LEVEL, config::MIN_PICTURE_LEVEL, 100);
        percentRow("Contrast", "Between the dark and the bright parts of the scene.", "picture_contrast",
                   finish.contrast, config::MAX_PICTURE_LEVEL, config::MIN_PICTURE_LEVEL, 100);
        percentRow("Color Strength", "Paler or stronger colors.", "picture_saturation",
                   finish.saturation, config::MAX_PICTURE_LEVEL, config::MIN_PICTURE_LEVEL, 100);
        toggleRow("Protect Dark Areas", "Keeps detail in shadows and at night when Brightness or Contrast darkens them.",
                  "protect_dark_areas", finish.protectDarkAreas, false);
        toggleRow("Protect Vivid Colors",
                  "Color Strength above 100% then brings out dull colors more than those that are vivid already.",
                  "protect_vivid_colors", finish.protectVividColors, false);
    }

    if (const int map = maps::s_current; map >= 0) {
        heading((std::string("Only on This Map: ") + maps::MAPS[map].name).c_str());
        const int shadows = c.mapSceneryShadows[map], lamps = c.mapSceneryLamps[map],
                  baked = c.mapBakedShading[map], darkness = c.mapDarkness[map],
                  characterDarkness = c.mapCharacterDarkness[map];
        const auto toChoice = [](int value) { return value < 0 ? 0 : value > 0 ? 1 : 2; };
        choiceRow("Scenery Shadows Here",
                  "Auto has them only outdoors, On also indoors. For while Scenery Shadows is on above.",
                  config::getMapKey("scenery_shadows", map).c_str(), kMapSwitch, toChoice(shadows),
                  !c.sceneryShadows);
        choiceRow("Scenery Lamps Here",
                  "Auto has them only on the maps that they are made for. For while Scenery Lamps is on above.",
                  config::getMapKey("scenery_lamps", map).c_str(), kMapSwitch, toChoice(lamps), !c.sceneryLamps);
        choiceRow("Baked Shading Here",
                  "Auto has the value above, but 0% where the map has Scenery Shadows, and "
                  "at most 0 to 50% in caves and the like where it has Scenery Lamps, depending on the map.",
                  config::getMapKey("baked_shading", map).c_str(),
                  kMapBakedShadings, baked < 0 ? 0 : findChoice(kMapBakedShadings, baked));
        choiceRow("Darkness Here",
                  "Less light outdoors at night, and all day in caves and buildings. Auto has Darker Nights "
                  "and Darker Indoors from above, but with Scenery Lamps some maps get darker by themselves. "
                  "Outdoors with Scenery Lamps this is for near lamps, see Darkness Away from Lamps.",
                  config::getMapKey("darkness", map).c_str(), kMapDarknesses,
                  darkness < 0 ? 0 : findChoice(kMapDarknesses, darkness));
        choiceRow("Character Darkness Here",
                  "The same for characters, enemies and objects only. Auto is as the scenery, but less on "
                  "some maps with Scenery Lamps, so that they stay visible. Outdoors with Scenery Lamps this is "
                  "for near lamps, see Characters Away from Lamps.",
                  config::getMapKey("character_darkness", map).c_str(), kMapCharacterDarknesses,
                  characterDarkness < 0 ? 0 : findChoice(kMapCharacterDarknesses, characterDarkness));
    }

    heading("Characters");
    toggleRow("Detailed Faces",
              "The faces that the party has in cutscenes, all the time. They have more than twice the triangles.",
              "detailed_faces", c.detailedFaces, false);
    toggleRow("Smooth Models",
              "Rounds off characters, enemies and objects, whose corners show from close by. Steps, platforms and pillars "
              "of the map become round if they have only a few straight sides.",
              "smooth_models", c.smoothModels, false);
    toggleRow("Smooth Lighting",
              "Lights characters, enemies and objects at each pixel, not only at the corners of their triangles.",
              "pixel_lighting", c.pixelLighting, false);
    toggleRow("Soft Highlights",
              "Bright surfaces, skin and hair keep their color and detail in strong light, where the Wii turns them white.",
              "soft_highlights", c.softHighlights, false);

    heading("Frame Rate");
    listRow("Frame Pacing",
            "60 FPS is smoother at the same speed of the game, and reacts as fast as 30. Blended "
            "never shows a movement that then does not happen, but is a 60th of a second later. "
            "Uncapped runs as fast as the PC and its screen allow, and speeds the whole game up.",
            "fps_mode", kFpsModes, static_cast<int>(c.fpsMode));
    listRow("FPS Overlay", "The game's frame rate and frame time, in a corner.", "fps_overlay",
            kCorners, static_cast<int>(c.fpsOverlay));
    toggleRow("Timing Overlay", "How long the CPU and the GPU work on each part of a picture, the slowest first.",
              "timing_overlay", c.timingOverlay, false);
    toggleRow("Fast Loading", "Shorter loading screens. Everything else keeps its speed.", "fast_loading", c.fastLoading, false);

    heading("Grass");
    listRow("Grass Density", "More of the grass and flowers that are scattered on the ground.",
            "grass_density", kGrassDensities, c.grassDensity - 1);
    choiceRow("Grass Distance",
              "How far away grass, bushes and flowers still grow. High values together with a high density cost the most.",
              "grass_distance", kGrassDistances, c.grassDistance - 1);
    toggleRow("Better Grass",
              "Gusts of wind, grass that bends around characters and grows in far away instead of fading, clumps "
              "of different sizes with darker roots, and shadows and lamp light on the grass like on the ground.",
              "better_grass", c.betterGrass, false);
    percentRow("Soft Far Grass",
               "Blends the blades of Better Grass that are far away into soft patches of color. With a higher Grass "
               "Distance it starts further away.",
               "soft_far_grass", c.softFarGrass, 100, 0, 0, 5, !c.betterGrass);

    heading("Textures");
    toggleRow("Custom Texture Packs",
              "Replaces textures with .png and .dds files that are named as in Dolphin (tex1_...). "
              "Also upgrades the UI textures in this settings menu.",
              "texture_packs", c.texturePacks, false);
    const std::string directory = host::getTexturePackDir();
    char packInfo[128];
    if (c.texturePacks) {
        std::snprintf(packInfo, sizeof(packInfo), "%zu textures loaded", host::getTexturePackSize());
    } else {
        std::snprintf(packInfo, sizeof(packInfo), "Disabled");
    }
    if (actionRow("open_tex_dir", "Texture Pack Folder",
                  directory.empty() ? "No directory configured." : directory.c_str(), "Open Folder", false,
                  directory.empty())) {
        openDirectory(directory);
    }
    if (actionRow("reload_tex", "Reload Texture Packs", packInfo, "Reload", false,
                  directory.empty() || !c.texturePacks)) {
        host::requestTexturePackReload();
    }
}

void drawAudio(const config::Config& c) {
    heading("Output");
    const shared_settings::Setting& volume = shared_settings::find("audio_volume");
    const int before = volume.read();
    const int percent = sliderRow(volume.key, volume.name, volume.help, before, volume.min, volume.max, volume.vanilla, volume.step);
    if (percent != before) {
        change(volume, percent);
    }

    const shared_settings::Setting& mute = shared_settings::find("audio_mute");
    toggleRow(mute.name, mute.help, mute.key, c.audioMute, mute.vanilla != 0);
}

void drawRecordingSettings(const config::Config& c) {
    heading("Video Recording");
    if (!recording::isSupported()) {
        ImGui::TextColored(kDim, "Not available on this system yet.");
        return;
    }
    const recording::Status status = recording::getStatus();
    const bool busy = status.state != recording::State::Idle;
    choiceRow("Video Size", "Lines of the video. Never more than the game's picture has.", "recording_height",
              kRecordingHeights, c.recordingHeight == 720 ? 0 : c.recordingHeight == 1080 ? 1 : 2, busy);
    choiceRow("Video Quality", "High makes files twice as large.", "recording_quality", kRecordingQualities,
              static_cast<int>(c.recordingQuality), busy);
    if (actionRow("rec_toggle", "Record Video",
                  "Records picture and sound of the game, without this window. Volume and Mute do not affect it.",
                  status.state == recording::State::Recording ? "Stop (F9)" : "Start (F9)",
                  status.state == recording::State::Recording, status.state == recording::State::Saving)) {
        host::toggleRecording();
    }
    if (actionRow("rec_folder", "Recordings Folder", host::getRecordingDir().c_str(), "Open Folder", false,
                  host::getRecordingDir().empty())) {
        openDirectory(host::getRecordingDir());
    }
}

struct Mapping {
    const char* action;
    const char* keyboard;
    const char* gamepad;
};

constexpr Mapping kClassicMappings[] = {
    {"Left Stick", "W A S D", "Left Stick"},
    {"Right Stick", "I J K L", "Right Stick"},
    {"D-Pad", "Arrow Keys", "D-Pad"},
    {"A", "Z / Enter", "B"},
    {"B", "X / Backspace", "A"},
    {"X", "C", "Y"},
    {"Y", "V", "X"},
    {"L / R", "Q / E", "LT / RT"},
    {"ZL / ZR", "1 / 3", "LB / RB"},
    {"+", "Space / Tab", "Menu"},
    {"-", "Minus / Left Shift", "View"},
    {"HOME", "Escape", "-"},
    {"Sprint (Enhanced)", "Left Ctrl", "L3"},
};
constexpr Mapping kNunchukMappings[] = {
    {"Nunchuk Stick", "W A S D", "Left Stick"},
    {"Pointer", "Mouse", "Right Stick"},
    {"D-Pad", "Arrow Keys", "D-Pad"},
    {"A", "Space / Left Click", "A"},
    {"B", "Right Click", "RT"},
    {"C / Z", "E / Left Shift", "LB / LT"},
    {"1 / 2", "1 / 2", "X / Y"},
    {"+", "Enter", "Menu"},
    {"-", "Tab", "View"},
    {"HOME", "Escape", "-"},
    {"Shake Remote", "Middle Click", "B"},
    {"Shake Nunchuk", "Q", "RB"},
    {"Sprint (Enhanced)", "Left Ctrl", "L3"},
};

template <size_t COUNT>
void drawMappings(const Mapping (&mappings)[COUNT]) {
    if (!ImGui::BeginTable("mappings", 3,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                               ImGuiTableFlags_SizingStretchSame)) {
        return;
    }
    ImGui::TableSetupColumn("Game");
    ImGui::TableSetupColumn("Keyboard & Mouse");
    ImGui::TableSetupColumn("Gamepad (Xbox names)");
    ImGui::TableHeadersRow();
    for (const Mapping& mapping : mappings) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(kGold, "%s", mapping.action);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(mapping.keyboard);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(mapping.gamepad);
    }
    ImGui::EndTable();
}

void drawControls(const config::Config& c) {
    heading("Controller");
    choiceRow("Controller Mode", "What controller the game believes is connected.", "controller",
              kControllers, static_cast<int>(c.controller));
    const shared_settings::Setting& prompts = shared_settings::find("button_prompts");
    listRow(prompts.name, prompts.help, prompts.key, shared_settings::kButtonPrompts, static_cast<int>(c.buttonPrompts));
    toggleRow("Diamond Arts Controls",
              "Alternate Classic Controller battle controls: L2/R2 + face buttons cast arts arranged in two "
              "diamonds, A uses the talent slot (D-pad Up/Down switches mode), L1/R1 target, L2/R2 + D-pad "
              "issue party commands, R3 resets camera, and L1+R1 + R-stick zooms. Menus stay vanilla.",
              "diamond_arts", c.diamondArts, false, c.controller != config::Controller::Classic);
    toggleRow("Diamond Arts Button Prompts",
              "Shows small face-button icons on each diamond slot and L2/R2 in the center of each diamond.",
              "diamond_arts_prompts", c.diamondArtsPrompts, false,
              !c.diamondArts || c.controller != config::Controller::Classic);

    heading("Mapping");
    if (c.controller == config::Controller::Nunchuk) {
        drawMappings(kNunchukMappings);
    } else {
        drawMappings(kClassicMappings);
    }
    ImGui::Dummy({0.0f, 4.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("F1 or the Home button of a gamepad: settings, F9 video, F11 fullscreen, F12 screenshot. "
                       "The game gets no input while this window is open.");
    ImGui::PopStyleColor();
}

void drawCoop(const config::Config&) {
    s_coopShown = true;
    heading("Players");
    infoValueRow("p1", "Player 1", "Steers the leader of the party.", input_aurora::getDeviceName(0).c_str(), kGold);

    const bool isJoining = input_aurora::isJoining() || input_aurora::isJoiningButtonHeld();
    if (s_wasJoining && !isJoining) {
        s_focusFirstRow = true;
    }
    s_wasJoining = isJoining;

    if (input_aurora::isJoining()) {
        const char* help = input_aurora::isJoiningRefused()
                               ? "Player 1 has that device. Press a button on another gamepad or keyboard."
                               : "Press a button on the gamepad or keyboard for Player 2.";
        if (actionRow("p2_cancel", "Player 2: Waiting for Input...", help, "Cancel", true)) {
            input_aurora::cancelJoining();
        }
    } else if (input_aurora::hasSecondPlayer()) {
        const std::string device = input_aurora::getDeviceName(1);
        const char* desc = device.empty()
                               ? "Not connected. The computer plays until the controller is back."
                               : device.c_str();
        if (actionRow("p2_remove", "Player 2", desc, "Remove Player 2", true)) {
            s_changes.push_back(input_aurora::removeSecondPlayer);
        }
    } else {
        if (actionRow("p2_add", "Player 2",
                      "Steers the second member of the party with half of the screen and a camera of their own. "
                      "Conversations and shops stay in the half of whoever has them, menus and events fill the screen.",
                      "Add Player 2")) {
            input_aurora::startJoining();
        }
    }
    ImGui::Dummy({0.0f, 6.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("The game resumes when this window is closed. Player 2 joins anew after each start of the game.");
    ImGui::PopStyleColor();
}

void drawProfile() {
    heading("Profile");
    const std::optional<profiles::Profile> profile = profiles::getCurrent();
    if (!profile) {
        infoValueRow("profile", "Profile", "The title screen asks for one.", "None", kDim);
        return;
    }
    infoValueRow("profile_mode", "Mode",
                 profile->mode == profiles::Mode::Enhanced
                     ? "With appearances, loadouts, Expert Mode, Time Attack through the portal at Leg Pass in Tephra Cave, changing "
                       "the character in a fight, and enemies that counterattack as intended. The mode was chosen when the profile was made, and stays."
                     : "Plays by the rules of the Wii. The mode was chosen when the profile was made, and stays. Profiles on the "
                       "title screen makes an Enhanced copy.",
                 profiles::getModeName(profile->mode));
    if (std::exchange(s_focusNameRow, false)) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
    }
    const RowInteraction row = beginSettingRow("profile_name", "Name", "Press Enter to change it with the keyboard.", false);
    if (row.activate && !s_isRenaming) {
        s_isRenaming = s_focusName = true;
        std::snprintf(s_profileName, sizeof(s_profileName), "%s", profile->name.c_str());
        return;
    }
    if (!s_isRenaming) {
        const ImVec2 size = ImGui::CalcTextSize(profile->name.c_str());
        ImGui::GetWindowDrawList()->AddText(
            {row.ctrlMax.x - size.x - 6.0f, (row.ctrlMin.y + row.ctrlMax.y - size.y) * 0.5f}, toU32(kText), profile->name.c_str());
        return;
    }
    const ImVec2 next = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({row.ctrlMin.x, row.ctrlMin.y + 1.0f});
    ImGui::SetNextItemWidth(row.ctrlMax.x - row.ctrlMin.x);
    const bool isFirstFrame = std::exchange(s_focusName, false);
    if (isFirstFrame) {
        ImGui::SetKeyboardFocusHere();
    }
    const bool isDone = ImGui::InputText("##profile_name_text", s_profileName, sizeof(s_profileName),
                                         ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (isDone) {
        profiles::rename(profile->id, s_profileName);
    }
    if (isDone || (!isFirstFrame && ImGui::IsItemDeactivated())) { // Escape and a click elsewhere leave the old name
        s_isRenaming = false;
        s_focusNameRow = !ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    }
    ImGui::SetCursorScreenPos(next);
    ImGui::Dummy({0.0f, 0.0f});
}

void drawExpertMode(const profiles::Profile& profile) {
    heading("Expert Mode");
    for (const auto& [key, isOn] : {std::pair("quest_exp", profile.options.keepsRewards),
                                    std::pair("level_cap", profile.options.hasBossLevelCap)}) {
        const shared_settings::Setting& setting = shared_settings::find(key);
        const RowInteraction row = beginSettingRow(setting.key, setting.name, setting.help, isOn);
        const bool isChanging = row.activate || row.stepLeft || row.stepRight;
        if (isChanging) {
            change(setting, !isOn);
        }
        drawToggleVisual(ImGui::GetWindowDrawList(), row, isOn != isChanging, false);
    }
}

void drawProfileTab(const config::Config& c) {
    drawProfile();

    // Read once: another thread may change to another profile
    if (const auto profile = profiles::getCurrent(); profile && profile->mode == profiles::Mode::Enhanced) {
        drawExpertMode(*profile);
        heading("Locked Camera");
        const shared_settings::Setting& lockSpeed = shared_settings::find("camera_lock_speed");
        percentRow(lockSpeed.name, lockSpeed.help, lockSpeed.key, c.cameraLockSpeed, lockSpeed.max, lockSpeed.min,
                   lockSpeed.vanilla, lockSpeed.step);
        const shared_settings::Setting& recenterSpeed = shared_settings::find("camera_lock_recenter_speed");
        percentRow(recenterSpeed.name, recenterSpeed.help, recenterSpeed.key, c.cameraLockRecenterSpeed,
                   recenterSpeed.max, recenterSpeed.min, recenterSpeed.vanilla, recenterSpeed.step);
    }

    heading("Accessibility");
    const shared_settings::Setting& arachno = shared_settings::find("arachnophobia_mode");
    listRow(arachno.name, arachno.help, arachno.key, shared_settings::kArachnophobiaModes,
            static_cast<int>(c.arachnophobiaMode));

    heading("Defaults");
    if (actionRow("reset_vanilla", "Reset All to Vanilla Defaults",
                  "Turns every setting off, in all tabs. The profile and the paths of the disc, the saves and the texture packs stay.",
                  "Reset to Vanilla", true)) {
        reset();
    }
}

void drawAbout(const config::Config& c) {
    heading(kVersion);
    infoValueRow("releases_url", "Releases Page", update::kReleasesPage, "GitHub", kDim);
    const std::string crashDir = crash_report::getDirectory();
    if (!crashDir.empty()) {
        if (actionRow("crash_folder", "Crash Reports", crashDir.c_str(), "Open Crashes Folder")) {
            openDirectory(crashDir);
        }
    }

    heading("Updates");
    if (!update::isSupported()) {
        if (actionRow("open_releases", "Updates", "The Android version cannot look for updates itself.",
                      "Open Releases")) {
            openUrl(update::kReleasesPage);
        }
        return;
    }
    toggleRow("Check for Updates",
              "Asks GitHub for a newer version at every start. While this is off, the game only uses the network for Check Now.",
              "check_for_updates", c.checkForUpdates, false);

    const update::Status status = update::getStatus();
    const bool checking = status.state == update::State::Checking;
    const char* statusDesc = "Nothing is downloaded or installed automatically.";
    std::string statusText;
    ImVec4 statusCol = kDim;
    switch (status.state) {
    case update::State::Idle: statusText = "Not checked yet"; break;
    case update::State::Checking: statusText = "Checking..."; break;
    case update::State::UpToDate: statusText = "Up to date"; statusCol = kLimeGlow; break;
    case update::State::Available: statusText = "Update available: v" + status.version; statusCol = kCyan; break;
    case update::State::NoRelease: statusText = "No release yet"; break;
    case update::State::Failed: statusText = "Failed: " + status.error; statusCol = kRedHovered; break;
    }
    infoValueRow("update_status", "Update Status", statusDesc, statusText.c_str(), statusCol);
    if (actionRow("check_now", "Check for New Version", statusDesc, checking ? "Checking..." : "Check Now",
                  false, checking)) {
        update::checkNow();
    }
    if (status.state == update::State::Available) {
        if (actionRow("open_release", "Download Page", status.url.c_str(), "Open Release", true)) {
            openUrl(status.url);
        }
    }
}

void drawCaveMapCard(const procedural_cave_bridge::CaveMapPreview& map, float cardSize, int cardIdx,
                     uint32_t& outTeleportSeed, bool& outTeleport) {
    ImGui::PushID(cardIdx);
    ImGui::BeginGroup();

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + cardSize, p0.y + cardSize);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Dark map panel backdrop + subtle border.
    dl->AddRectFilled(p0, p1, IM_COL32(14, 16, 20, 255), 4.0f);
    dl->AddRect(p0, p1, IM_COL32(72, 78, 86, 220), 4.0f, 0, 1.0f);

    if (map.gridW > 0 && map.gridD > 0 &&
        map.open.size() == static_cast<size_t>(map.gridW * map.gridD)) {
        const float cellPx = cardSize / static_cast<float>(map.gridW);
        const ImU32 colInterior = IM_COL32(44, 48, 40, 235);
        const ImU32 colCenter = IM_COL32(58, 62, 52, 240);
        const ImU32 colBorder = IM_COL32(218, 208, 172, 235);

        for (int cz = 0; cz < map.gridD; cz++) {
            for (int cx = 0; cx < map.gridW; cx++) {
                const size_t idx = static_cast<size_t>(cz * map.gridW + cx);
                if (!map.open[idx]) continue;
                const uint8_t wd = map.wallDist[idx];
                const ImU32 col = (wd <= 1) ? colBorder : ((wd >= 4) ? colCenter : colInterior);
                const float x0 = p0.x + cx * cellPx;
                const float y0 = p0.y + cz * cellPx;
                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + cellPx + 0.5f, y0 + cellPx + 0.5f), col);
            }
        }

        const float worldSpan = map.gridW * map.cellSize;
        auto toScreen = [&](float wx, float wz) -> ImVec2 {
            float nx = (wx - map.originX) / worldSpan;
            float nz = (wz - map.originZ) / worldSpan;
            return ImVec2(p0.x + nx * cardSize, p0.y + nz * cardSize);
        };

        // Exit Warp Portal marker (glowing cyan-gold ring).
        ImVec2 exitPt = toScreen(map.exitX, map.exitZ);
        dl->AddCircleFilled(exitPt, 4.5f, IM_COL32(255, 230, 130, 240));
        dl->AddCircle(exitPt, 6.0f, IM_COL32(95, 235, 255, 255), 16, 2.0f);

        // Room landmarks (gold pins + compact names).
        for (size_t i = 0; i < map.landmarks.size(); i++) {
            const auto& lm = map.landmarks[i];
            ImVec2 pt = toScreen(lm.x, lm.z);
            dl->AddCircleFilled(pt, 3.0f, IM_COL32(255, 240, 180, 245));
            if (i < 5) {
                char lbl[64];
                std::snprintf(lbl, sizeof(lbl), "%s (%.0fm)", lm.name.c_str(), lm.y);
                dl->AddText(ImVec2(pt.x + 5.0f, pt.y - 6.0f), IM_COL32(225, 232, 240, 230), lbl);
            }
        }
    }

    // Header overlay with seed & layout stats.
    char hdr[96];
    std::snprintf(hdr, sizeof(hdr), "Seed %u  (%u rooms, %zu landmarks)", map.seed, map.roomCount,
                  map.landmarks.size());
    dl->AddRectFilled(ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x - 4.0f, p0.y + 22.0f),
                      IM_COL32(10, 12, 16, 190), 3.0f);
    dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), IM_COL32(235, 224, 185, 255), hdr);

    ImGui::InvisibleButton("map_canvas", ImVec2(cardSize, cardSize));
    if (ImGui::IsItemClicked()) {
        outTeleportSeed = map.seed;
        outTeleport = true;
    }
    if (ImGui::IsItemHovered()) {
        dl->AddRect(p0, p1, IM_COL32(110, 225, 255, 230), 4.0f, 0, 2.0f);
        ImGui::SetTooltip("Click to teleport to Seed %u (Map 2501)", map.seed);
    }

    char btn[48];
    std::snprintf(btn, sizeof(btn), "Teleport (Seed %u)", map.seed);
    if (ImGui::Button(btn, ImVec2(cardSize, 0.0f))) {
        outTeleportSeed = map.seed;
        outTeleport = true;
    }

    ImGui::EndGroup();
    ImGui::PopID();
}

void drawDebug(const config::Config& c) {
    static uint32_t s_previewSeeds[4] = {1337u, 4242u, 9001u, 77777u};
    static procedural_cave_bridge::CaveMapPreview s_previews[4];
    static bool s_previewsReady = false;
    static uint32_t s_rngState = 0x51A7BEEFu;

    auto rebuildPreviews = [&]() {
        for (int i = 0; i < 4; i++) {
            s_previews[i] = procedural_cave_bridge::generatePreview(s_previewSeeds[i]);
        }
        s_previewsReady = true;
    };
    if (!s_previewsReady) {
        rebuildPreviews();
    }

    heading("Procedural Cave Dungeon (Map 2501)");
    toggleRow("Enable Procedural Cave",
              "Enables the procedural cave dungeon on Map 2501 while keeping vanilla Tephra Cave (201) untouched.",
              "procedural_cave", c.proceduralCave, false);

    uint32_t currentSeed = (c.proceduralCaveSeed > 0) ? static_cast<uint32_t>(c.proceduralCaveSeed) : 0u;
    char tpDesc[128];
    if (currentSeed == 0) {
        std::snprintf(tpDesc, sizeof(tpDesc),
                      "Teleports the party straight into Map 2501 with a fresh random seed.");
    } else {
        std::snprintf(tpDesc, sizeof(tpDesc),
                      "Teleports the party straight into Map 2501 using seed %u (0 in config = random per run).",
                      currentSeed);
    }
    if (actionRow("tp_proc_cave", "Teleport to Procedural Cave", tpDesc, "Teleport Now")) {
        procedural_cave_bridge::requestTeleport(currentSeed);
        toggle(); // close settings so the warp begins immediately
        return;
    }

    heading("Seed Map Explorer (Click Any Map to Teleport)");
    if (ImGui::Button("Randomize 4 Seeds")) {
        for (int i = 0; i < 4; i++) {
            s_rngState = s_rngState * 1664525u + 1013904223u;
            s_previewSeeds[i] = 100u + (s_rngState % 99900u);
        }
        rebuildPreviews();
    }
    ImGui::SameLine();
    if (ImGui::Button("Next 4 Seeds")) {
        uint32_t base = s_previewSeeds[3] + 1u;
        for (int i = 0; i < 4; i++) {
            s_previewSeeds[i] = base + static_cast<uint32_t>(i);
        }
        rebuildPreviews();
    }
    ImGui::SameLine();
    if (ImGui::Button("Default Seeds")) {
        s_previewSeeds[0] = 1337u;
        s_previewSeeds[1] = 4242u;
        s_previewSeeds[2] = 9001u;
        s_previewSeeds[3] = 77777u;
        rebuildPreviews();
    }

    ImGui::Dummy({0.0f, 6.0f});
    const float availW = ImGui::GetContentRegionAvail().x;
    const float gap = 12.0f;
    const float cardSize = std::clamp((availW - gap) * 0.5f, 180.0f, 290.0f);

    uint32_t teleportSeed = 0;
    bool doTeleport = false;
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 2; col++) {
            if (col > 0) ImGui::SameLine(0.0f, gap);
            const int idx = row * 2 + col;
            drawCaveMapCard(s_previews[idx], cardSize, idx, teleportSeed, doTeleport);
        }
        if (row == 0) ImGui::Dummy({0.0f, 8.0f});
    }

    if (doTeleport) {
        procedural_cave_bridge::requestTeleport(teleportSeed);
        toggle();
    }
}

// ---------------------------------------------------------------------------
// Main Xenoblade-Styled Settings Window
// ---------------------------------------------------------------------------

struct TabDef {
    const char* name;
    void (*draw)(const config::Config&);
};

constexpr TabDef kTabs[] = {
    {"Graphics", &drawGraphics},
    {"Audio", &drawAudio},
    {"Controls", &drawControls},
    {"Co-op", &drawCoop},
    {"Recording", &drawRecordingSettings},
    {"Profile", &drawProfileTab},
    {"Debug", &drawDebug},
    {"About", &drawAbout},
};
constexpr int kTabCount = static_cast<int>(std::size(kTabs));

void drawSettings(float top) {
    // Handle global controller/keyboard shortcuts BEFORE SetNextWindow* so closing never leaks
    // window size constraints onto subsequent ImGui windows (such as the FPS overlay).
    const bool joining = input_aurora::isJoining() || input_aurora::isJoiningButtonHeld();
    if (!joining) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || ImGui::IsKeyPressed(ImGuiKey_PageUp, false)) {
            s_isRenaming = false;
            s_activeTab = (s_activeTab + kTabCount - 1) % kTabCount;
            s_focusFirstRow = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) {
            s_isRenaming = false;
            s_activeTab = (s_activeTab + 1) % kTabCount;
            s_focusFirstRow = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            if (s_isRenaming) {
                s_isRenaming = false;
                s_focusName = false;
                s_focusNameRow = true;
            } else {
                toggle();
                return;
            }
        } else if (!s_isRenaming && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            toggle();
            return;
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        input_aurora::cancelJoining();
    }

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float room = display.y - top;
    const float winW = std::min(960.0f, display.x - 36.0f);
    const float winH = std::min(680.0f, room - 28.0f);

    ImGui::SetNextWindowPos({display.x * 0.5f, top + room * 0.5f}, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({winW, winH}, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints({620.0f, 380.0f}, {display.x - 16.0f, room - 16.0f});

    ImGui::PushStyleColor(ImGuiCol_WindowBg, {0.0f, 0.0f, 0.0f, 0.0f});
    ImGui::PushStyleColor(ImGuiCol_Border, {0.0f, 0.0f, 0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {24.0f, 18.0f});

    bool open = true;
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar;
    if (ImGui::Begin("Replica Monado Settings", &open, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        const ImVec2 winMax{winPos.x + winSize.x, winPos.y + winSize.y};

        // Backdrop + Xenoblade 9-slice frame (automatically uses HD texture pack if enabled)
        dl->AddRectFilled({winPos.x + 6.0f, winPos.y + 6.0f}, {winMax.x - 6.0f, winMax.y - 6.0f},
                          toU32(kPanelBg), 10.0f);
        const bool hasFrame = drawGameNineSlice(dl, winPos, winMax, "mf00_reg00_win03", 46.0f,
                                                toU32({0.95f, 0.92f, 0.86f, 0.94f}));
        if (!hasFrame) {
            dl->AddRect(winPos, winMax, toU32(kBronzeBorder), 10.0f, 0, 2.5f);
            dl->AddRect({winPos.x + 4.0f, winPos.y + 4.0f}, {winMax.x - 4.0f, winMax.y - 4.0f},
                        toU32(withAlpha(kGold, 0.35f)), 8.0f, 0, 1.0f);
        }

        // Header bar with Xenoblade title plate
        const ImVec2 headerPos = ImGui::GetCursorScreenPos();
        const float availW = ImGui::GetContentRegionAvail().x;
        const auto titlePlate = ui_assets::getGameTexture("mf00_reg00_wintit02.tpl");
        const float titleH = 38.0f;
        const float titleW = 280.0f;
        if (titlePlate) {
            dl->AddImage(titlePlate.id, headerPos, {headerPos.x + titleW, headerPos.y + titleH},
                         {0, 0}, {1, 1}, toU32({1.0f, 1.0f, 1.0f, 0.96f}));
        } else {
            dl->AddRectFilled(headerPos, {headerPos.x + titleW, headerPos.y + titleH},
                              toU32({0.20f, 0.18f, 0.14f, 0.95f}), 18.0f);
            dl->AddRect(headerPos, {headerPos.x + titleW, headerPos.y + titleH}, toU32(kGold), 18.0f, 0, 1.5f);
        }
        ImGui::PushFont(s_titleFont);
        const char* titleText = "Replica Monado Settings";
        const ImVec2 tsz = ImGui::CalcTextSize(titleText);
        dl->AddText({headerPos.x + (titleW - tsz.x) * 0.5f + 6.0f, headerPos.y + (titleH - tsz.y) * 0.5f},
                    toU32({0.14f, 0.11f, 0.08f, 0.95f}), titleText);
        dl->AddText({headerPos.x + (titleW - tsz.x) * 0.5f + 5.0f, headerPos.y + (titleH - tsz.y) * 0.5f - 1.0f},
                    toU32(titlePlate ? ImVec4{0.62f, 0.28f, 0.10f, 1.0f} : kGold), titleText);
        ImGui::PopFont();

        // Version + Close button on right of header
        const float closeW = 76.0f;
        const ImVec2 verSize = ImGui::CalcTextSize(kVersion);
        dl->AddText({headerPos.x + availW - closeW - verSize.x - 14.0f,
                     headerPos.y + (titleH - verSize.y) * 0.5f},
                    toU32(hasFrame ? ImVec4{0.20f, 0.17f, 0.13f, 0.92f} : kGold), kVersion);
        ImGui::SetCursorScreenPos({headerPos.x + availW - closeW, headerPos.y + 4.0f});
        ImGui::PushStyleColor(ImGuiCol_Button, {0.22f, 0.19f, 0.15f, 0.90f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHovered);
        if (ImGui::Button("Close", {closeW, titleH - 8.0f})) {
            open = false;
        }
        ImGui::PopStyleColor(2);
        ImGui::SetCursorScreenPos({headerPos.x, headerPos.y + titleH + 10.0f});

        // Controller-friendly Tab Strip with Prev/Next Tab prompt badges
        {
            const float tabBarH = 34.0f;
            const ImVec2 tabStart = ImGui::GetCursorScreenPos();
            const ui_assets::PromptBadge prevBadge = ui_assets::getPromptBadge(ui_assets::PromptAction::PrevTab);
            const float promptPad = prevBadge.icon ? 36.0f : 56.0f;
            const float tabsTotalW = std::max(1.0f, availW - promptPad * 2.0f);
            const float tabSpacing = 5.0f;
            const float usableW = std::max(1.0f, tabsTotalW - tabSpacing * (kTabCount - 1));
            const float equalTabW = usableW / static_cast<float>(kTabCount);

            float labelW[kTabCount] = {};
            float maxLabelW = 0.0f;
            for (int i = 0; i < kTabCount; ++i) {
                labelW[i] = ImGui::CalcTextSize(kTabs[i].name).x;
                maxLabelW = std::max(maxLabelW, labelW[i]);
            }
            const bool useCompact = maxLabelW + 10.0f > equalTabW;
            if (useCompact) {
                ImGui::PushFont(s_smallFont);
                for (int i = 0; i < kTabCount; ++i) {
                    labelW[i] = ImGui::CalcTextSize(kTabs[i].name).x;
                }
            }

            float tabWidths[kTabCount] = {};
            if (!useCompact) {
                for (int i = 0; i < kTabCount; ++i) {
                    tabWidths[i] = equalTabW;
                }
            } else {
                float sumLabelW = 0.0f;
                for (int i = 0; i < kTabCount; ++i) {
                    sumLabelW += labelW[i];
                }
                const float extra = usableW - sumLabelW;
                if (extra >= 0.0f) {
                    const float padEach = extra / static_cast<float>(kTabCount);
                    for (int i = 0; i < kTabCount; ++i) {
                        tabWidths[i] = labelW[i] + padEach;
                    }
                } else {
                    const float scale = usableW / std::max(1.0f, sumLabelW);
                    for (int i = 0; i < kTabCount; ++i) {
                        tabWidths[i] = labelW[i] * scale;
                    }
                }
            }

            ImGui::SetCursorScreenPos({tabStart.x + 2.0f, tabStart.y + (tabBarH - 22.0f) * 0.5f});
            if (!useCompact) ImGui::PushFont(s_smallFont);
            drawPromptBadge(ui_assets::PromptAction::PrevTab, 22.0f);
            if (!useCompact) ImGui::PopFont();

            float x = tabStart.x + promptPad;
            for (int i = 0; i < kTabCount; ++i) {
                const float tabW = tabWidths[i];
                const ImVec2 p0{x, tabStart.y};
                const ImVec2 p1{x + tabW, tabStart.y + tabBarH};
                ImGui::SetCursorScreenPos(p0);
                ImGui::PushID(i);
                const bool clicked = ImGui::InvisibleButton("##tab", {tabW, tabBarH}, ImGuiButtonFlags_EnableNav);
                const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
                ImGui::PopID();
                if (clicked && s_activeTab != i) {
                    s_isRenaming = false;
                    s_activeTab = i;
                    s_focusFirstRow = true;
                }
                const bool selected = (i == s_activeTab);
                const ImVec4 bg = selected ? ImVec4{0.34f, 0.29f, 0.18f, 0.95f}
                                  : hovered ? ImVec4{0.22f, 0.20f, 0.16f, 0.85f}
                                            : ImVec4{0.12f, 0.11f, 0.09f, 0.75f};
                const ImVec4 border = selected ? kLime : withAlpha(kBronzeBorder, hovered ? 0.8f : 0.4f);
                dl->AddRectFilled(p0, p1, toU32(bg), 5.0f);
                dl->AddRect(p0, p1, toU32(border), 5.0f, 0, selected ? 1.8f : 1.0f);
                if (selected) {
                    dl->AddRectFilled({p0.x + 6.0f, p1.y - 3.0f}, {p1.x - 6.0f, p1.y}, toU32(kLimeGlow), 1.5f);
                }
                const ImVec2 lsz = ImGui::CalcTextSize(kTabs[i].name);
                const float maxTextW = std::max(1.0f, tabW - 6.0f);
                const float baseFontSize = ImGui::GetFontSize();
                const float fontSize = lsz.x > maxTextW ? baseFontSize * (maxTextW / lsz.x) : baseFontSize;
                const float drawW = lsz.x > maxTextW ? maxTextW : lsz.x;
                const float drawH = lsz.y * (fontSize / baseFontSize);
                dl->AddText(ImGui::GetFont(), fontSize,
                            {x + (tabW - drawW) * 0.5f, tabStart.y + (tabBarH - drawH) * 0.5f},
                            toU32(selected ? ImVec4{1.0f, 0.99f, 0.92f, 1.0f} : kDim), kTabs[i].name);
                x += tabW + tabSpacing;
            }

            ImGui::SetCursorScreenPos({tabStart.x + availW - promptPad + 6.0f, tabStart.y + (tabBarH - 22.0f) * 0.5f});
            if (!useCompact) ImGui::PushFont(s_smallFont);
            drawPromptBadge(ui_assets::PromptAction::NextTab, 22.0f);
            if (!useCompact) ImGui::PopFont();
            if (useCompact) {
                ImGui::PopFont();
            }
            ImGui::SetCursorScreenPos({tabStart.x, tabStart.y + tabBarH + 10.0f});
        }

        // Scrollable Settings Body
        const float infoBoxH = 82.0f;
        const float footerH = 34.0f;
        const float bottomReserve = infoBoxH + footerH + 18.0f;

        s_anyRowFocusedThisFrame = false;
        const config::Config& c = config::get();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, kInnerBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.0f, 8.0f});
        if (ImGui::BeginChild("settings_body", {0.0f, -bottomReserve},
                              ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened)) {
            kTabs[s_activeTab].draw(c);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        if (!s_anyRowFocusedThisFrame) {
            s_infoTitle.clear();
            s_infoDesc.clear();
        }

        // Dedicated Xenoblade-style Description Box (like txt_comment in COption)
        ImGui::Dummy({0.0f, 4.0f});
        const ImVec2 infoPos = ImGui::GetCursorScreenPos();
        const ImVec2 infoMax{infoPos.x + availW, infoPos.y + infoBoxH};
        if (!drawGameNineSlice(dl, infoPos, infoMax, "mf00_reg00_win01", 16.0f,
                               toU32({0.22f, 0.20f, 0.18f, 0.94f}))) {
            dl->AddRectFilled(infoPos, infoMax, toU32({0.08f, 0.08f, 0.07f, 0.92f}), 6.0f);
            dl->AddRect(infoPos, infoMax, toU32(withAlpha(kBronzeBorder, 0.75f)), 6.0f, 0, 1.2f);
        } else {
            dl->AddRectFilled({infoPos.x + 5.0f, infoPos.y + 5.0f}, {infoMax.x - 5.0f, infoMax.y - 5.0f},
                              toU32({0.08f, 0.07f, 0.06f, 0.86f}), 4.0f);
        }
        dl->PushClipRect({infoPos.x + 6.0f, infoPos.y + 4.0f}, {infoMax.x - 6.0f, infoMax.y - 4.0f}, true);
        ImGui::SetCursorScreenPos({infoPos.x + 14.0f, infoPos.y + 8.0f});
        ImGui::BeginGroup();
        // PushTextWrapPos takes window-local X, not screen X.
        ImGui::PushTextWrapPos(infoMax.x - 14.0f - winPos.x);
        if (!s_infoTitle.empty()) {
            ImGui::TextColored(kGold, "%s", s_infoTitle.c_str());
            ImGui::PushFont(s_smallFont);
            ImGui::TextColored(kText, "%s", s_infoDesc.c_str());
            ImGui::PopFont();
        } else {
            ImGui::PushFont(s_smallFont);
            ImGui::TextColored(kDim, "Use Up/Down to choose a setting, Left/Right to change its value, or LB/RB to switch tabs.");
            ImGui::PopFont();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        dl->PopClipRect();

        // Bottom Button-Prompt & Status Bar (dark bar for crisp contrast like Xenoblade's help strip)
        const ImVec2 footerMin{infoPos.x, infoMax.y + 6.0f};
        const ImVec2 footerMax{infoPos.x + availW, infoMax.y + 6.0f + footerH};
        dl->AddRectFilled(footerMin, footerMax, toU32({0.09f, 0.08f, 0.07f, 0.92f}), 5.0f);
        dl->AddRect(footerMin, footerMax, toU32(withAlpha(kBronzeBorder, 0.55f)), 5.0f, 0, 1.0f);

        ImGui::SetCursorScreenPos({footerMin.x + 12.0f, footerMin.y + 7.0f});
        ImGui::PushFont(s_smallFont);
        const auto promptHint = [](ui_assets::PromptAction action, const char* label) {
            drawPromptBadge(action, 19.0f);
            ImGui::SameLine(0.0f, 5.0f);
            ImGui::TextColored(kText, "%s", label);
            ImGui::SameLine(0.0f, 14.0f);
        };
        promptHint(ui_assets::PromptAction::SwitchTab, "Tab");
        promptHint(ui_assets::PromptAction::Move, "Move");
        promptHint(ui_assets::PromptAction::Change, "Change");
        promptHint(ui_assets::PromptAction::Confirm, "Select");
        promptHint(ui_assets::PromptAction::Back, "Close");

        // Save status aligned to the right
        const char* statusText = s_saveFailed ? "Cannot write monado.ini"
                                 : config::isVanilla() ? "Vanilla defaults"
                                 : config::hasUnsavedChanges() ? "Saving..."
                                                               : "Saved automatically";
        const ImVec4 statusCol = s_saveFailed ? kRedHovered
                                 : config::isVanilla() ? kDim
                                                       : kLimeGlow;
        const float sw = ImGui::CalcTextSize(statusText).x;
        ImGui::SetCursorScreenPos({footerMax.x - sw - 12.0f, footerMin.y + 8.0f});
        ImGui::TextColored(statusCol, "%s", statusText);
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    if (!open) {
        toggle();
    }
}

// Returns its height
float drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) {
        return 0.0f;
    }
    ImGui::TextColored(kGold, "Replica Monado");
    if (ImGui::MenuItem("Settings (F1)", nullptr, s_open)) {
        toggle();
    }
    if (ImGui::BeginMenu("FPS Overlay")) {
        const int corner = static_cast<int>(config::get().fpsOverlay);
        for (int i = 0; i < static_cast<int>(std::size(kCorners)); i++) {
            if (ImGui::MenuItem(kCorners[i].label, nullptr, i == corner)) {
                change("fps_overlay", kCorners[i].value);
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Take Screenshot (F12)")) {
        host::requestScreenshot();
    }
    if (recording::isSupported()) {
        const recording::State state = recording::getStatus().state;
        if (ImGui::MenuItem(state == recording::State::Recording ? "Stop Recording (F9)" : "Record Video (F9)", nullptr,
                            false, state != recording::State::Saving)) {
            host::toggleRecording();
        }
    }
    if (ImGui::MenuItem("Quit")) {
        s_quit = true;
    }
    const float height = ImGui::GetWindowSize().y;
    ImGui::EndMainMenuBar();
    return height;
}

// Shown while the mouse is at the top of the window (keeps fullscreen gamepad view unobstructed).
bool wantsMenuBar() {
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (s_menuBarShown && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        return true;
    }
    const float reach = s_menuBarShown ? ImGui::GetFrameHeight() + 6.0f : 2.0f;
    return ImGui::IsMousePosValid() && mouse.y >= 0.0f && mouse.y <= reach && mouse.x >= 0.0f &&
           mouse.x <= ImGui::GetIO().DisplaySize.x;
}

void updateFps() {
    const Clock::time_point now = Clock::now();
    if (now - s_fpsUpdated < kFpsUpdate) {
        return;
    }
    s_fpsUpdated = now;
    while (!s_gameFrames.empty() && now - s_gameFrames.front() > kFpsWindow) {
        s_gameFrames.pop_front();
    }
    s_fps = 0.0f;
    s_frameMs = 0.0f;
    if (s_gameFrames.size() >= 2) {
        const float ms = std::chrono::duration<float, std::milli>(s_gameFrames.back() -
                                                                  s_gameFrames.front())
                             .count();
        s_frameMs = ms / static_cast<float>(s_gameFrames.size() - 1);
        s_fps = s_frameMs > 0.0f ? 1000.0f / s_frameMs : 0.0f;
    }
}

void drawFps(config::OverlayCorner corner, float top) {
    using Corner = config::OverlayCorner;
    updateFps();

    const bool right = corner == Corner::TopRight || corner == Corner::BottomRight;
    const bool bottom = corner == Corner::BottomLeft || corner == Corner::BottomRight;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float margin = 12.0f;
    ImGui::SetNextWindowPos({right ? display.x - margin : margin,
                             bottom ? display.y - margin : top + margin},
                            ImGuiCond_Always, {right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f});
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 5.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.0f, 1.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##fps", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(kLimeGlow, "%.0f FPS", s_fps);
        ImGui::SameLine();
        ImGui::TextColored(kDim, "%.1f ms", s_frameMs);
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
}

void drawTimingRows(const std::vector<timings::Row>& rows, size_t most) {
    double rest = 0.0;
    for (size_t i = 0; i < rows.size(); i++) {
        if (i >= most || rows[i].ms < 0.05) {
            rest += rows[i].ms;
            continue;
        }
        ImGui::Text("%6.2f  %s", rows[i].ms, rows[i].name.c_str());
    }
    if (rest >= 0.005) {
        ImGui::TextColored(kDim, "%6.2f  Others", rest);
    }
}

// At the right side, between what the game shows in the corners.
void drawTimings() {
    static timings::Report report;
    static Clock::time_point updated;
    if (Clock::now() - updated >= std::chrono::seconds(1)) {
        updated = Clock::now();
        report = timings::take(timings::Reader::Overlay);
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x - 12.0f, display.y / 2.0f}, ImGuiCond_Always, {1.0f, 0.5f});
    ImGui::SetNextWindowBgAlpha(0.7f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 8.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##timings", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SetWindowFontScale(0.7f);
        if (report.pictures == 0) {
            ImGui::TextColored(kDim, "Measuring...");
        } else {
            if (report.hasGpu) {
                ImGui::TextColored(kLimeGlow, "GPU %.1f ms", report.gpuMs);
                drawTimingRows(report.gpu, 14);
            } else {
                ImGui::TextColored(kDim, "This graphics card cannot be timed");
            }
            ImGui::Spacing();
            ImGui::TextColored(kLimeGlow, "CPU %.1f ms, with waiting", report.pictureMs);
            drawTimingRows(report.cpu, 10);
            ImGui::TextColored(kDim, "%6.2f  Render thread, at the same time", report.renderThreadMs);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// At the bottom, where the game shows the least. Not part of the video. False if there is nothing to tell.
bool drawRecordingNote() {
    const recording::Status status = recording::getStatus();
    if (status.ended != s_recordingsEnded) {
        s_recordingsEnded = status.ended;
        s_recordingEnded = Clock::now();
    }
    if (s_recordingEnded && Clock::now() - *s_recordingEnded >= kRecordingNoteTime) {
        s_recordingEnded.reset();
    }
    const bool idle = status.state == recording::State::Idle;
    if (idle && !s_recordingEnded) {
        return false;
    }
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x / 2.0f, display.y - 12.0f}, ImGuiCond_Always, {0.5f, 1.0f});
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 5.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.0f, 1.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("##recording", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize)) {
        if (status.state == recording::State::Recording) {
            const int seconds = static_cast<int>(status.seconds);
            ImGui::TextColored(kRedHovered, "REC");
            ImGui::SameLine();
            ImGui::Text("%d:%02d", seconds / 60, seconds % 60);
            if (status.dropped != 0 || status.droppedAudio != 0) {
                ImGui::SameLine();
                if (status.dropped != 0 && status.droppedAudio != 0) {
                    ImGui::TextColored(kDim, "%u frames, %u audio lost", status.dropped, status.droppedAudio);
                } else if (status.dropped != 0) {
                    ImGui::TextColored(kDim, "%u frames lost", status.dropped);
                } else {
                    ImGui::TextColored(kDim, "%u audio lost", status.droppedAudio);
                }
            }
        } else if (status.state == recording::State::Saving) {
            ImGui::TextUnformatted("Saving the video...");
        } else if (status.error.empty()) {
            const size_t slash = status.savedPath.find_last_of("/\\");
            ImGui::Text("Saved %s", status.savedPath.c_str() + (slash == std::string::npos ? 0 : slash + 1));
        } else {
            ImGui::TextColored(kRedHovered, "Recording failed: %s", status.error.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    return true;
}

// Not while the settings are open, which show the same. False if there is nothing to tell.
bool drawUpdateBanner(float top) {
    if (s_open || s_updateDismissed) {
        return false;
    }
    const update::Status status = update::getStatus();
    if (status.state != update::State::Available) {
        return false;
    }
    if (!s_bannerShown) {
        s_bannerShown = Clock::now();
    } else if (Clock::now() - *s_bannerShown >= kBannerTime) {
        s_updateDismissed = true;
        return false;
    }
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x / 2.0f, top + 12.0f}, ImGuiCond_Always,
                            {0.5f, 0.0f});
    ImGui::SetNextWindowBgAlpha(0.88f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14.0f, 8.0f});
    if (ImGui::Begin("##update", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kGold, "Update available: v%s", status.version.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Open Release")) {
            openUrl(status.url);
            s_updateDismissed = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Dismiss")) {
            s_updateDismissed = true;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    return true;
}

// ---------------------------------------------------------------------------
// Style
// ---------------------------------------------------------------------------

std::string findFallbackFont() {
    static constexpr const char* FONTS[] = {
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "/system/fonts/Roboto-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
    };
    for (const char* font : FONTS) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(font, &info) && info.type == SDL_PATHTYPE_FILE) {
            return font;
        }
    }
    return "";
}

ImFont* addFont(const std::string& fallbackPath, float pixels) {
    ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
    const std::span<const uint8_t> embedded = getUiFontData();
    if (!embedded.empty()) {
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        if (ImFont* font = atlas.AddFontFromMemoryTTF(const_cast<uint8_t*>(embedded.data()),
                                                      static_cast<int>(embedded.size()), pixels, &cfg)) {
            return font;
        }
    }
    if (!fallbackPath.empty()) {
        if (ImFont* font = atlas.AddFontFromFileTTF(fallbackPath.c_str(), pixels)) {
            return font;
        }
    }
    ImFontConfig fallback;
    fallback.SizePixels = pixels;
    return atlas.AddFontDefault(&fallback);
}

} // namespace

void initStyle(float scale) {
    if (!(scale > 0.0f)) {
        scale = 1.0f;
    }
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    // TeX Gyre Heros (matching the HD texture pack's redrawn UI font), rendered at native DPI scale
    const std::string fallback = findFallbackFont();
    io.Fonts->Clear();
    io.FontDefault = addFont(fallback, std::round(kTextSize * scale));
    s_smallFont = addFont(fallback, std::round(kSmallTextSize * scale));
    s_headingFont = addFont(fallback, std::round(kHeadingSize * scale));
    s_titleFont = addFont(fallback, std::round(kTitleSize * scale));
    io.FontGlobalScale = 1.0f / scale;

    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark(&style);
    style.WindowPadding = {18.0f, 14.0f};
    style.FramePadding = {10.0f, 5.0f};
    style.CellPadding = {8.0f, 5.0f};
    style.ItemSpacing = {8.0f, 4.0f};
    style.WindowRounding = 10.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.GrabRounding = 5.0f;
    style.ScrollbarRounding = 6.0f;
    style.ScrollbarSize = 11.0f;
    style.WindowBorderSize = 1.0f;
    style.WindowMenuButtonPosition = ImGuiDir_None;

    ImVec4* colors = style.Colors;
    const ImVec4 surface = {0.16f, 0.14f, 0.12f, 0.95f};
    const ImVec4 surfaceHovered = {0.24f, 0.21f, 0.17f, 1.00f};
    colors[ImGuiCol_Text] = kText;
    colors[ImGuiCol_TextDisabled] = kDim;
    colors[ImGuiCol_WindowBg] = kPanelBg;
    colors[ImGuiCol_ChildBg] = kInnerBg;
    colors[ImGuiCol_PopupBg] = {0.10f, 0.09f, 0.08f, 0.97f};
    colors[ImGuiCol_MenuBarBg] = {0.09f, 0.08f, 0.07f, 0.90f};
    colors[ImGuiCol_Border] = withAlpha(kBronzeBorder, 0.55f);
    colors[ImGuiCol_Separator] = withAlpha(kBronzeBorder, 0.35f);
    colors[ImGuiCol_FrameBg] = surface;
    colors[ImGuiCol_FrameBgHovered] = surfaceHovered;
    colors[ImGuiCol_FrameBgActive] = surfaceHovered;
    colors[ImGuiCol_Button] = surface;
    colors[ImGuiCol_ButtonHovered] = surfaceHovered;
    colors[ImGuiCol_ButtonActive] = withAlpha(kLime, 0.45f);
    colors[ImGuiCol_Header] = withAlpha(kGold, 0.35f);
    colors[ImGuiCol_HeaderHovered] = withAlpha(kLime, 0.30f);
    colors[ImGuiCol_HeaderActive] = withAlpha(kLime, 0.45f);
    colors[ImGuiCol_TableHeaderBg] = {0.18f, 0.16f, 0.13f, 0.95f};
    colors[ImGuiCol_TableBorderLight] = withAlpha(kBronzeBorder, 0.18f);
    colors[ImGuiCol_TableBorderStrong] = withAlpha(kBronzeBorder, 0.35f);
    colors[ImGuiCol_TableRowBgAlt] = {1.00f, 0.98f, 0.90f, 0.03f};
    colors[ImGuiCol_ScrollbarBg] = {0.04f, 0.04f, 0.03f, 0.50f};
    colors[ImGuiCol_ScrollbarGrab] = withAlpha(kGoldSoft, 0.55f);
    colors[ImGuiCol_ScrollbarGrabHovered] = withAlpha(kGold, 0.80f);
    colors[ImGuiCol_ScrollbarGrabActive] = kLime;
    // We draw our own glowing Xenoblade lime-green row border, so keep ImGui's default nav box subtle
    colors[ImGuiCol_NavCursor] = {0.0f, 0.0f, 0.0f, 0.0f};
}

void start() {
    const char* show = std::getenv("MONADO_SHOW_UI");
    if (show != nullptr && show[0] >= '1' && show[0] <= '9') {
        s_open = true;
        s_activeTab = std::clamp(show[0] - '1', 0, kTabCount - 1);
        s_focusFirstRow = true;
    }
}

void draw() {
    // Aurora has no frame for ImGui while there is nothing to present to
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetFrameCount() == s_lastFrame) {
        s_visible = false;
        return;
    }
    s_lastFrame = ImGui::GetFrameCount();

    constexpr ImGuiConfigFlags navigation =
        ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    // Enable navigation before drawSettings so initial focus and gamepad nav work, and only while
    // the settings menu is open so gameplay inputs never hit overlay banners.
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = s_open && !input_aurora::isJoining() && !input_aurora::isJoiningButtonHeld()
                         ? io.ConfigFlags | navigation
                         : io.ConfigFlags & ~navigation;

    s_menuBarShown = wantsMenuBar();
    const float top = s_menuBarShown ? drawMenuBar() : 0.0f;
    s_coopShown = false;
    if (s_open) {
        ui_assets::ensureLoaded();
        drawSettings(top);
    }
    if (!s_coopShown) {
        input_aurora::cancelJoining(); // somebody went to another tab
        s_wasJoining = false;
    }

    const config::OverlayCorner corner = config::get().fpsOverlay;
    if (corner != config::OverlayCorner::Off) {
        drawFps(corner, top);
    }
    const bool hasTimings = config::get().timingOverlay;
    if (hasTimings) {
        drawTimings();
    }
    const bool banner = drawUpdateBanner(top);
    const bool recordingNote = drawRecordingNote();
    s_visible = s_menuBarShown || s_open || banner || recordingNote || hasTimings ||
                corner != config::OverlayCorner::Off;

    if (config::hasUnsavedChanges() && Clock::now() - s_lastChange >= kSaveDelay) {
        save();
    }
}

void applyChanges() {
    for (const std::function<void()>& apply : std::exchange(s_changes, {})) {
        apply();
    }
    if (shared_settings::applyRequests()) { // from the menu of the game
        s_lastChange = Clock::now();
        s_saveFailed = false;
    }
}

void shutdown() {
    applyChanges();
    save();
    ui_assets::shutdown();
}

bool isOpen() { return s_open; }
int getFrameCount() { return s_lastFrame; }

void toggle() {
    s_open = !s_open;
    s_isRenaming = false;
    if (s_open) {
        s_focusFirstRow = true;
        s_infoTitle.clear();
        s_infoDesc.clear();
    } else {
        input_aurora::cancelJoining();
        save();
    }
}

bool isVisible() { return s_visible; }

bool wantsQuit() { return s_quit; }

void noteGameFrame() {
    s_gameFrames.push_back(Clock::now());
    // The display may be off, and then nobody else removes them
    while (s_gameFrames.size() > 2 && s_gameFrames.back() - s_gameFrames.front() > kFpsWindow) {
        s_gameFrames.pop_front();
    }
}

} // namespace ui
} // namespace monado
