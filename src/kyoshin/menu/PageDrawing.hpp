#pragma once

// PC version: what the pages draw themselves with that the game has no layout for (CMenuExpertMode, CMenuProfiles,
// CMenuEnhancements, CMenuTimeAttack), in the look of the game's own pages. Units and origin are those of the layouts, but y goes downwards.

#include <types.h>

#include <nw4r/lyt.h>
#include <nw4r/ut.h>
#include <nw4r/ut/ut_PackedFont.h>
#include <revolution/tpl/TPL.h>

#include <functional>

class CEventFile;
class CFileHandle;
class IWorkEvent;

namespace page_drawing {

// What the game's own pages take up, and the space between two panels
constexpr f32 kLeft = -336.0f, kTop = -152.0f, kWidth = 672.0f, kHeight = 308.0f;
constexpr f32 kGap = 14.0f;
constexpr int kFadeStep = 32; // of the alpha of a page that opens or closes, per frame

// The colors of the materials in the layouts of those pages
constexpr u32 kPaper = 0xDCDBD9FF, kBelt = 0x8D8A8648, kLine = 0x8D8A86FF, kTag = 0x3F3D3AFF, kTagText = 0xFFFFFAFF;
constexpr u32 kText = 0x483A21FF, kBetter = 0x18741AFF, kWorse = 0xB0301CFF, kFlash = 0xFFD860FF;

// Black and white in a picture or font become these two, and the text goes from the one color to the other downwards
struct Style {
    u32 black, white, top, bottom;
};
constexpr Style kPlain = {0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
constexpr Style kCursor = {0x00400800, 0x189012FF, 0xFFFFFFFF, 0xFFFFFFFF};
constexpr Style kCursorGlow = {0xAEFA7B00, 0xE1FFCDFF, 0xFFFFFFFF, 0xFFFFFFFF};
// For battle fonts 01 and 03, whose letters have an outline
constexpr Style kGold = {0x2A1A0400, 0xFFFFFFFF, 0xFFF6C0FF, 0xD9962CFF};
constexpr Style kSilver = {0x14181C00, 0xFFFFFFFF, 0xFFFFFFFF, 0xC8D2DCFF};

enum class Align { Left, Center, Right };

constexpr Style inColor(u32 color) { return {color & 0xFFFFFF00, 0xFFFFFFFF, color, color}; }

nw4r::ut::Color fade(u32 color, u8 alpha);

// The part of a picture from (u0, v0) to (u1, v1)
struct Part {
    f32 u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
};

void setupPlainColor();
void drawRect(f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha);
void drawPicture(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, u8 alpha, const Style& style = kPlain,
                 const Part& part = {});
void drawPicture(const nw4r::lyt::TexMap& map, f32 x, f32 y, f32 width, f32 height, u8 alpha, const Style& style = kPlain,
                 const Part& part = {});
// Only what a clock hand has not passed yet that starts at the top: `over` goes from 0 (all of it) to 1 (nothing)
void drawPictureSector(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, f32 over, u8 alpha,
                       const Style& style = kPlain);
// Around the middle (x, y), clockwise from the top, where `from` and `to` are parts of a turn. A disc without an inner radius
void drawRing(f32 x, f32 y, f32 inner, f32 outer, f32 from, f32 to, u32 color, u8 alpha);
// Its corners keep their size, and the middle fills the rest. `border` is that of the picture, in its pixels
void drawStretched(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, f32 border, u8 alpha,
                   const Style& style = kPlain);
// `y` is the middle of the line. Without a font it is that of the menus
void drawText(const wchar_t* text, f32 x, f32 y, f32 height, const Style& style, u8 alpha, Align align = Align::Left,
              const nw4r::ut::Font* font = nullptr);
f32 getTextWidth(const wchar_t* text, f32 height, const nw4r::ut::Font* font = nullptr);
// Draws text scaled down in height when needed so it never exceeds `maxWidth`
void drawFittingText(const wchar_t* text, f32 x, f32 y, f32 maxWidth, f32 height, const Style& style, u8 alpha,
                     Align align = Align::Left, const nw4r::ut::Font* font = nullptr);
// Vertical scrollbar along the right edge of a scrollable list; draws nothing when all rows fit
void drawScrollbar(f32 x, f32 y, f32 height, int top, int visible, int total, u8 alpha);
// Text that is broken into lines at its spaces. `y` is the middle of the first line. Returns that of the line after the last
f32 drawParagraph(const wchar_t* text, f32 x, f32 y, f32 width, f32 height, f32 lineHeight, const Style& style, u8 alpha);
void drawNumber(u32 value, f32 x, f32 y, f32 height, const Style& style, u8 alpha, Align align,
                const nw4r::ut::Font* font = nullptr);

// Finds a picture by its name, or nothing while the archives load
using Pictures = std::function<TPLPalette*(const char* name)>;

// Of the archive that is always there
TPLPalette* getCommonPicture(const char* name);

// The archives of the pages for the party and the achievements and of the box about an item, for the pictures that are not
// in the common one. The page forwards its file events, and calls release() in Term.
class Archives {
public:
    void load(IWorkEvent* page);
    bool attach(CEventFile* event); // whether it was a file of these
    bool isLoaded() const;
    void release();
    TPLPalette* getPicture(const char* name) const;

private:
    static constexpr int kCount = 3;
    CFileHandle* mFiles[kCount] = {};
    nw4r::lyt::ArcResourceAccessor* mArchives[kCount] = {};
};

// A wide font with serifs for titles and names, which is on the disc but which the game does not use in this language. The page
// forwards its file events, and calls release() in Term, after what uses the font.
class DisplayFont {
public:
    void load(IWorkEvent* page);
    bool attach(CEventFile* event); // whether it was the file of this
    bool isLoaded() const { return mFile == nullptr; } // or there is no such file on this disc
    void release();
    // Null, which stands for that of the menus, if this one is not there or lacks a letter of the text, such as one with an accent
    const nw4r::ut::Font* getFor(const wchar_t* text) const;

private:
    CFileHandle* mFile = nullptr;
    void* mBuffer = nullptr; // of the font, null without one
    nw4r::ut::PackedFont mFont;
};

// Part of win_01 in the layouts of the other pages: paper with round corners and a shadow, which lies outside of the size
void drawPanel(const Pictures& pictures, f32 x, f32 y, f32 width, f32 height, u8 alpha, u32 color = kPaper);
// The title of a panel
void drawTag(const Pictures& pictures, const wchar_t* text, f32 x, f32 y, f32 width, u8 alpha, u32 color = kTag);
// The metal bar with a screw at each end that has the name of the art in a battle. `y` is its middle
constexpr f32 kPlateHeight = 36.0f, kPlateEnd = 30.0f;
void drawPlate(const Pictures& pictures, f32 x, f32 y, f32 width, u8 alpha);
// The hand in front of a row, which glows. `frame` counts up
void drawCursor(const Pictures& pictures, f32 x, f32 y, int frame, u8 alpha);

// A layout whose only pane draws the page
class Pane : public nw4r::lyt::Pane {
public:
    Pane(const nw4r::lyt::Size& size, std::function<void(u8 alpha)> draw);
    virtual void DrawSelf(const nw4r::lyt::DrawInfo& info);

private:
    std::function<void(u8 alpha)> mDraw;
};
class Layout : public nw4r::lyt::Layout {
public:
    explicit Layout(Pane& pane) { mpRootPane = &pane; }
    void setSize(const nw4r::ut::Rect& rect);
};

} // namespace page_drawing
