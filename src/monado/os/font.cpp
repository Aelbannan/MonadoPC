// The font in the ROM of the console (OSFont.h).
//
// The PC does not have that ROM. The font here has the metrics of the real one
// and only blank glyphs: its users read the header without checking whether
// OSInitFont failed, so it has to succeed.

#include "os_internal.hpp"

#include <cstring>

namespace {

constexpr u16 CELL_SIZE = 24;
constexpr u16 SHEET_SIZE = 512; // texels, 4 bits each
constexpr u32 SHEET_BYTES = SHEET_SIZE * SHEET_SIZE / 2;
constexpr u8 BLANK_WIDTH = 12;
constexpr u32 FORMAT_I4 = 0;

OSFontHeader* sFont;

bool isSjisLeadByte(u8 c) {
    return (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC);
}

bool isSjisTrailByte(u8 c) { return c >= 0x40 && c <= 0xFC && c != 0x7F; }

const char* skipCharacter(const char* str) {
    const u8* p = reinterpret_cast<const u8*>(str);
    if (p[0] == 0) {
        return str;
    }
    if (OSGetFontEncode() == OS_FONT_ENCODE_SJIS && isSjisLeadByte(p[0]) &&
        isSjisTrailByte(p[1])) {
        return str + 2;
    }
    return str + 1;
}

} // namespace

extern "C" {

u16 OSGetFontEncode(void) {
#if defined(VERSION_JP)
    return OS_FONT_ENCODE_SJIS;
#else
    return OS_FONT_ENCODE_ANSI;
#endif
}

BOOL OSInitFont(OSFontHeader* font) {
    const bool isSjis = OSGetFontEncode() == OS_FONT_ENCODE_SJIS;
    const u32 size = isSjis ? OS_FONT_SIZE_SJIS : OS_FONT_SIZE_ANSI;
    const u32 sheetCount = isSjis ? 9 : 1;
    const u32 sheetOfs = size - sheetCount * SHEET_BYTES;

    std::memset(font, 0, size);
    font->type = isSjis ? 1 : 0;
    font->firstChar = 0x20;
    font->lastChar = isSjis ? 0x9872 : 0xFF;
    font->invalidChar = 0x20;
    font->ascent = CELL_SIZE;
    font->width = CELL_SIZE;
    font->leading = CELL_SIZE;
    font->cellWidth = CELL_SIZE;
    font->cellHeight = CELL_SIZE;
    font->sheetSize = SHEET_BYTES;
    font->sheetFormat = FORMAT_I4;
    font->sheetNumCol = SHEET_SIZE / CELL_SIZE;
    font->sheetNumRow = SHEET_SIZE / CELL_SIZE;
    font->sheetWidth = SHEET_SIZE;
    font->sheetHeight = SHEET_SIZE;
    font->widthTableOfs = sizeof(OSFontHeader);
    font->sheetImageOfs = sheetOfs;
    font->sheetFullSize = sheetCount * SHEET_BYTES;
    std::memset(reinterpret_cast<u8*>(font) + font->widthTableOfs, BLANK_WIDTH,
                sheetOfs - font->widthTableOfs);

    sFont = font;
    OSReport("[OS] no ROM font: its text will be blank\n");
    return TRUE;
}

const char* OSGetFontWidth(const char* str, u32* widthOut) {
    if (widthOut != nullptr) {
        *widthOut = BLANK_WIDTH;
    }
    return skipCharacter(str);
}

const char* OSGetFontTexture(const char* str, void** texOut, u32* xOut,
                             u32* yOut, u32* widthOut) {
    *texOut = sFont != nullptr
                  ? reinterpret_cast<u8*>(sFont) + sFont->sheetImageOfs
                  : nullptr;
    *xOut = 0;
    *yOut = 0;
    return OSGetFontWidth(str, widthOut);
}

} // extern "C"
