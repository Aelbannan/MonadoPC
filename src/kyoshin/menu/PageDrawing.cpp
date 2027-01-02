// See PageDrawing.hpp.

#include "kyoshin/menu/PageDrawing.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/device/CDeviceFontInfoExt.hpp"
#include "monolib/lib/CLibLayout.hpp"

#include <revolution/GX.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <iterator>
#include <utility>

namespace page_drawing {

using nw4r::ut::Color;

Color fade(u32 color, u8 alpha) { return nw4r::lyt::detail::MultipleAlpha(Color(color), alpha); }

void setupPlainColor() {
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetChanCtrl(GX_COLOR1A1, FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTexGens(0);
    GXSetNumIndStages(0);
    GXSetNumTevStages(1);
    GXSetTevDirect(GX_TEVSTAGE0);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_SET);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetCullMode(GX_CULL_NONE);
}

namespace {

void drawQuad(f32 x, f32 y, f32 width, f32 height, Color top, Color bottom, const Part* part) {
    const Color colors[nw4r::lyt::VERTEXCOLOR_MAX] = {top, top, bottom, bottom};
    nw4r::lyt::detail::TexCoord coord[1];
    if (part != nullptr) {
        coord[0][nw4r::lyt::VERTEXCOLOR_LT] = {part->u0, part->v0};
        coord[0][nw4r::lyt::VERTEXCOLOR_RT] = {part->u1, part->v0};
        coord[0][nw4r::lyt::VERTEXCOLOR_LB] = {part->u0, part->v1};
        coord[0][nw4r::lyt::VERTEXCOLOR_RB] = {part->u1, part->v1};
    }
    const u8 count = part != nullptr ? 1 : 0;
    nw4r::lyt::detail::SetVertexFormat(true, count);
    // The height is negative as y goes downwards here
    nw4r::lyt::detail::DrawQuad({x, y}, {width, -height}, count, coord, colors);
}

constexpr f32 kTurn = 6.2831853f;

void setupPicture(const nw4r::lyt::TexMap& map, const Style& style) {
    setupPlainColor();
    GXTexObj texture;
    map.Get(&texture);
    if (nw4r::lyt::detail::IsCITexelFormat(map.GetTexelFormat())) {
        GXTlutObj colors;
        map.Get(&colors);
        GXLoadTlut(&colors, GX_TLUT0);
        GXInitTexObjTlut(&texture, GX_TLUT0);
    }
    GXLoadTexObj(&texture, GX_TEXMAP0);
    GXSetNumTexGens(1);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, FALSE, GX_PTIDENTITY);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    // As the materials of the layouts
    GXSetTevColor(GX_TEVREG0, Color(style.black));
    GXSetTevColor(GX_TEVREG1, Color(style.white));
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_C0, GX_CC_C1, GX_CC_TEXC, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

void setupPicture(TPLPalette* palette, const Style& style) {
    setupPicture(nw4r::lyt::TexMap(palette, 0), style);
}

} // namespace

void drawRect(f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha) {
    setupPlainColor();
    drawQuad(x, y, width, height, fade(color, alpha), fade(color, alpha), nullptr);
}

void drawPicture(const nw4r::lyt::TexMap& map, f32 x, f32 y, f32 width, f32 height, u8 alpha, const Style& style,
                 const Part& part) {
    setupPicture(map, style);
    drawQuad(x, y, width, height, fade(style.top, alpha), fade(style.bottom, alpha), &part);
}

void drawPicture(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, u8 alpha, const Style& style,
                 const Part& part) {
    if (palette == nullptr) {
        return;
    }
    drawPicture(nw4r::lyt::TexMap(palette, 0), x, y, width, height, alpha, style, part);
}

void drawPictureSector(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, f32 over, u8 alpha, const Style& style) {
    if (palette == nullptr || over >= 1.0f) {
        return;
    }
    if (over <= 0.0f) {
        drawPicture(palette, x, y, width, height, alpha, style);
        return;
    }
    setupPicture(palette, style);
    nw4r::lyt::detail::SetVertexFormat(true, 1);
    // To the edge of the picture at the hand, at each corner after it and at the top
    f32 turns[6] = {over};
    int count = 1;
    for (const f32 corner : {0.125f, 0.375f, 0.625f, 0.875f}) {
        if (corner > over) {
            turns[count++] = corner;
        }
    }
    turns[count++] = 1.0f;
    const auto addVertex = [&](f32 u, f32 v) {
        GXPosition2f32(x + width * u, y + height * v);
        GXColor1u32(Color(255, 255, 255, alpha));
        GXTexCoord2f32(u, v);
    };
    const auto addEdge = [&](f32 turn) {
        const f32 right = std::sin(turn * kTurn), up = std::cos(turn * kTurn);
        const f32 scale = 0.5f / std::max(std::abs(right), std::abs(up));
        addVertex(0.5f + right * scale, 0.5f - up * scale);
    };
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, static_cast<u16>((count - 1) * 3));
    for (int i = 0; i + 1 < count; i++) {
        addVertex(0.5f, 0.5f);
        addEdge(turns[i]);
        addEdge(turns[i + 1]);
    }
    GXEnd();
}

void drawRing(f32 x, f32 y, f32 inner, f32 outer, f32 from, f32 to, u32 color, u8 alpha) {
    if (to <= from) {
        return;
    }
    setupPlainColor();
    nw4r::lyt::detail::SetVertexFormat(true, 0);
    constexpr f32 kSoft = 0.6f; // the edges fade out over this width
    const Color full = fade(color, alpha), none = fade(color & 0xFFFFFF00, alpha);
    const struct {
        f32 radius;
        Color color;
    } edges[] = {{std::max(inner - kSoft, 0.0f), inner > 0.0f ? none : full}, {inner, full}, {outer, full}, {outer + kSoft, none}};
    const int count = std::max(static_cast<int>(std::ceil((to - from) * 48.0f)), 1);
    const auto addVertex = [&](int edge, int i) {
        const f32 angle = (from + (to - from) * static_cast<f32>(i) / static_cast<f32>(count)) * kTurn;
        GXPosition2f32(x + std::sin(angle) * edges[edge].radius, y - std::cos(angle) * edges[edge].radius);
        GXColor1u32(edges[edge].color);
    };
    GXBegin(GX_QUADS, GX_VTXFMT0, static_cast<u16>(count * 3 * 4));
    for (int edge = 0; edge < 3; edge++) {
        for (int i = 0; i < count; i++) {
            addVertex(edge, i);
            addVertex(edge, i + 1);
            addVertex(edge + 1, i + 1);
            addVertex(edge + 1, i);
        }
    }
    GXEnd();
}

// Its corners keep their size, and the middle fills the rest. `border` is that of the picture, in its pixels
void drawStretched(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, f32 border, u8 alpha, const Style& style) {
    if (palette == nullptr) {
        return;
    }
    const nw4r::lyt::Size size = nw4r::lyt::TexMap(palette, 0).GetSize();
    const f32 xs[] = {x, x + border, x + width - border, x + width}, ys[] = {y, y + border, y + height - border, y + height};
    const f32 us[] = {0.0f, border / size.width, 1.0f - border / size.width, 1.0f};
    const f32 vs[] = {0.0f, border / size.height, 1.0f - border / size.height, 1.0f};
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            drawPicture(palette, xs[column], ys[row], xs[column + 1] - xs[column], ys[row + 1] - ys[row], alpha, style,
                        {us[column], vs[row], us[column + 1], vs[row + 1]});
        }
    }
}

// `y` is the middle of the line
void drawText(const wchar_t* text, f32 x, f32 y, f32 height, const Style& style, u8 alpha, Align align,
              const nw4r::ut::Font* font) {
    if (font == nullptr) {
        font = CDeviceFont::getFontInfo(1)->getFont();
    }
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    const f32 width = align == Align::Left ? 0.0f : writer.CalcStringWidth(text, static_cast<int>(std::wcslen(text)));
    writer.SetColorMapping(Color(style.black), Color(style.white));
    writer.SetGradationMode(nw4r::ut::CharWriter::GRADMODE_V);
    writer.SetTextColor(fade(style.top, alpha), fade(style.bottom, alpha));
    writer.SetCursor(align == Align::Left ? x : align == Align::Center ? x - width * 0.5f : x - width, y - height * 0.5f);
    writer.SetupGX();
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    writer.Print(text);
}

f32 getTextWidth(const wchar_t* text, f32 height, const nw4r::ut::Font* font) {
    if (font == nullptr) {
        font = CDeviceFont::getFontInfo(1)->getFont();
    }
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    return writer.CalcStringWidth(text, static_cast<int>(std::wcslen(text)));
}

void drawFittingText(const wchar_t* text, f32 x, f32 y, f32 maxWidth, f32 height, const Style& style, u8 alpha, Align align,
                     const nw4r::ut::Font* font) {
    const f32 needed = getTextWidth(text, height, font);
    const f32 fitted = (needed > maxWidth && maxWidth > 0.0f) ? height * (maxWidth / needed) : height;
    drawText(text, x, y, fitted, style, alpha, align, font);
}

void drawScrollbar(f32 x, f32 y, f32 height, int top, int visible, int total, u8 alpha) {
    if (total <= visible || visible <= 0) {
        return;
    }
    const f32 part = height / static_cast<f32>(total);
    drawRect(x, y, 3.0f, height, kBelt, alpha);
    drawRect(x, y + part * static_cast<f32>(top), 3.0f, part * static_cast<f32>(visible), kLine, alpha);
}

f32 drawParagraph(const wchar_t* text, f32 x, f32 y, f32 width, f32 height, f32 lineHeight, const Style& style, u8 alpha) {
    const nw4r::ut::Font* font = CDeviceFont::getFontInfo(1)->getFont();
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    std::wstring line;
    for (const wchar_t* word = text; *word != L'\0';) {
        const wchar_t* end = word;
        while (*end != L'\0' && *end != L' ') {
            end++;
        }
        const std::wstring longer = (line.empty() ? line : line + L' ') + std::wstring(word, end);
        if (!line.empty() && writer.CalcStringWidth(longer.c_str(), static_cast<int>(longer.size())) > width) {
            drawText(line.c_str(), x, y, height, style, alpha);
            y += lineHeight;
            line.assign(word, end);
        } else {
            line = longer;
        }
        word = *end == L' ' ? end + 1 : end;
    }
    drawText(line.c_str(), x, y, height, style, alpha);
    return y + lineHeight;
}

void drawNumber(u32 value, f32 x, f32 y, f32 height, const Style& style, u8 alpha, Align align,
                const nw4r::ut::Font* font) {
    wchar_t text[16];
    std::swprintf(text, 16, L"%u", static_cast<unsigned>(value));
    drawText(text, x, y, height, style, alpha, align, font);
}

// Part of win_01 in the layouts of the other pages: paper with round corners and a shadow, which lies outside of the size
void drawPanel(const Pictures& pictures, f32 x, f32 y, f32 width, f32 height, u8 alpha, u32 color) {
    const Style style = {0x00000000, color, 0xFFFFFFFF, 0xFFFFFFFF};
    constexpr f32 kCorner = 32.0f, kOutside = 12.0f;
    const f32 xs[] = {x - kOutside, x - kOutside + kCorner, x + width + kOutside - kCorner, x + width + kOutside};
    const f32 ys[] = {y - kOutside, y - kOutside + kCorner, y + height + kOutside - kCorner, y + height + kOutside};
    static const char* const names[3][3] = {
        {"mf00_reg00_win04loc.tpl", "mf00_reg00_win04o.tpl", "mf00_reg00_win04roc.tpl"},
        {"mf00_reg00_win04l.tpl", "mf00_reg00_win04c.tpl", "mf00_reg00_win04r.tpl"},
        {"mf00_reg00_win04luc.tpl", "mf00_reg00_win04u.tpl", "mf00_reg00_win04ruc.tpl"},
    };
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            drawPicture(pictures(names[row][column]), xs[column], ys[row], xs[column + 1] - xs[column],
                        ys[row + 1] - ys[row], alpha, style);
        }
    }
}

// The title of a panel
void drawTag(const Pictures& pictures, const wchar_t* text, f32 x, f32 y, f32 width, u8 alpha, u32 color) {
    const Style style = {color & 0xFFFFFF00, color, 0xFFFFFFFF, 0xFFFFFFFF};
    drawStretched(pictures("mf00_reg00_sbj03.tpl"), x, y, width, 26.0f, 12.0f, alpha, style);
    drawText(text, x + width * 0.5f, y + 13.0f, 17.0f, inColor(kTagText), alpha, Align::Center);
}

void drawPlate(const Pictures& pictures, f32 x, f32 y, f32 width, u8 alpha) {
    // Of the picture only the dark left half: the right one is light, for the text about the art
    constexpr f32 kPictureWidth = 120.0f, kEnd = kPlateEnd / kPictureWidth, kDark = 42.0f / kPictureWidth;
    TPLPalette* plate = pictures("mf00_common00_helpmes00.tpl");
    const f32 top = y - kPlateHeight * 0.5f;
    drawPicture(plate, x, top, kPlateEnd, kPlateHeight, alpha, kPlain, {0.0f, 0.0f, kEnd, 1.0f});
    drawPicture(plate, x + kPlateEnd, top, width - 2.0f * kPlateEnd, kPlateHeight, alpha, kPlain, {kEnd, 0.0f, kDark, 1.0f});
    drawPicture(plate, x + width - kPlateEnd, top, kPlateEnd, kPlateHeight, alpha, kPlain, {kEnd, 0.0f, 0.0f, 1.0f});
}

void drawCursor(const Pictures& pictures, f32 x, f32 y, int frame, u8 alpha) {
    const f32 glow = 0.5f + 0.5f * std::sin(static_cast<f32>(frame) * 0.15f);
    TPLPalette* cursor = pictures("mf00_cursor06.tpl");
    drawPicture(cursor, x, y - 12.0f, 32.0f, 24.0f, alpha, kCursor);
    drawPicture(cursor, x, y - 12.0f, 32.0f, 24.0f, static_cast<u8>(alpha * glow * 0.5f), kCursorGlow);
}

void DisplayFont::load(IWorkEvent* page) {
    // The pack finds a file by three bits of its name, which are all that is left of the real one. Any with the same bits will do
    mFile = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "font/decor.brfna", page, 0, 0);
}

bool DisplayFont::attach(CEventFile* event) {
    if (mFile == nullptr || event->mFileHandle != mFile) {
        return false;
    }
    u8* data = event->mResult == CBM_DONE ? mFile->getData() : nullptr; // else it goes with the handle
    mFile = nullptr;
    if (data != nullptr) {
        const u32 size = nw4r::ut::PackedFont::GetRequireBufferSize(data, sNoGlyphGroups, 1.0f);
        mBuffer = size != 0 ? mtl::MemManager::allocate_head(mtl::MemManager::getHandleMEM2(), size, 0x20) : nullptr;
        if (mBuffer != nullptr && !mFont.Construct(mBuffer, size, data, sNoGlyphGroups)) {
            mtl::MemManager::deallocate(mBuffer);
            mBuffer = nullptr;
        }
        mtl::MemManager::deallocate(data);
    }
    return true;
}

void DisplayFont::release() {
    closeFileHandle(&mFile);
    if (mBuffer != nullptr) {
        mFont.Destroy();
        mtl::MemManager::deallocate(mBuffer);
        mBuffer = nullptr;
    }
}

const nw4r::ut::Font* DisplayFont::getFor(const wchar_t* text) const {
    if (mBuffer == nullptr) {
        return nullptr;
    }
    for (; *text != L'\0'; text++) {
        if (!mFont.HasGlyph(static_cast<u16>(*text))) {
            return nullptr;
        }
    }
    return &mFont;
}

void Archives::load(IWorkEvent* page) {
    constexpr const char* kPaths[kCount] = {"menu/jp/PartyState.arc", "menu/jp/PlayAwardList.arc", "menu/jp/ItemBoxInfo.arc"};
    for (int i = 0; i < kCount; i++) {
        mFiles[i] = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), kPaths[i], page, 0, 0);
    }
}

bool Archives::attach(CEventFile* event) {
    for (int i = 0; i < kCount; i++) {
        if (mFiles[i] != nullptr && event->mFileHandle == mFiles[i]) {
            u8* data = mFiles[i]->mData;
            mFiles[i]->mData = nullptr;
            mFiles[i] = nullptr;
            mArchives[i] = CLibLayout::createArcResourceAccessor();
            mArchives[i]->Attach(data, "arc");
            return true;
        }
    }
    return false;
}

bool Archives::isLoaded() const {
    return std::all_of(std::begin(mArchives), std::end(mArchives), [](const auto* archive) { return archive != nullptr; });
}

void Archives::release() {
    for (int i = 0; i < kCount; i++) {
        closeFileHandle(&mFiles[i]);
        releaseArcResourceAccessor(mArchives[i]);
        mArchives[i] = nullptr;
    }
}

static TPLPalette* findPicture(nw4r::lyt::ArcResourceAccessor* archive, const char* name) {
    return archive == nullptr
               ? nullptr
               : static_cast<TPLPalette*>(archive->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
}

TPLPalette* getCommonPicture(const char* name) { return findPicture(CUICfManager::getArcResourceAccessor(), name); }

TPLPalette* Archives::getPicture(const char* name) const {
    TPLPalette* picture = getCommonPicture(name);
    for (int i = 0; i < kCount && picture == nullptr; i++) {
        picture = findPicture(mArchives[i], name);
    }
    return picture;
}

Pane::Pane(const nw4r::lyt::Size& size, std::function<void(u8 alpha)> draw) : mDraw(std::move(draw)) {
    mbUserAllocated = true; // the layout does not delete it
    SetLocationAdjust(true);
    SetSize(size);
}

void Pane::DrawSelf(const nw4r::lyt::DrawInfo& info) {
    nw4r::math::MTX34 mtx;
    if (info.IsMultipleViewMtxOnDraw()) {
        PSMTXConcat(info.GetViewMtx(), GetGlobalMtx(), mtx);
    } else {
        PSMTXCopy(GetGlobalMtx(), mtx);
    }
    // y downwards, as for text
    mtx._01 = -mtx._01;
    mtx._11 = -mtx._11;
    mtx._21 = -mtx._21;
    GXLoadPosMtxImm(mtx, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    mDraw(GetGlbAlpha());
}

void Layout::setSize(const nw4r::ut::Rect& rect) {
    mLayoutSize = {rect.right - rect.left, rect.top - rect.bottom};
}

} // namespace page_drawing
