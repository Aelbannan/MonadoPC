#pragma once

// Pure C++ helpers for Enhanced arts routing and swappable talent arts.
// Kept free of heavy game headers so unit tests can compile directly against it.

#include <types.h>

namespace cf::enhanced_arts {

constexpr u16 kCharaShulk = 1;
constexpr u16 kCharaDunban = 4;
constexpr u16 kCharaSharla = 5;
constexpr u16 kCharaMelia = 7;

constexpr u8 kMaxArtsIdx = 24;

// pc_arts "flag" bit for Monado arts (mirrors CAttackParam::ARTS_FLAG_MONADO).
constexpr u16 kFlagMonado = 0x4000;

// pc_arts "arts_type" value for talent arts.
constexpr u8 kArtsTypeTalent = 1;

// Vanilla pc_arts row IDs for character-specific talent mechanics.
constexpr u8 kShulkMonadoTalentArtId = 1;
constexpr u8 kDunbanBlossomDanceArtId = 0x29;
constexpr u8 kSharlaCoolOffArtId = 0x3D;
constexpr u8 kMeliaElementalDischargeArtId = 0x60;
constexpr u8 kMeliaElementalDischargeLastArtId = 0x66; // 0x61..0x66 are per-element discharges
constexpr u8 kMechonFioraDroneFirstArtId = 0x77;
constexpr u8 kMechonFioraDroneLastArtId = 0x7F;

enum ArtPaletteKind : u8 {
    PALETTE_REGULAR = 0,
    PALETTE_MONADO = 1,
    PALETTE_TALENT = 2,
};

// Determines which of a character's three palettes an art belongs to.
inline u8 classifyArtPalette(u16 charaId, u8 artsType, u16 flags) {
    if (artsType == kArtsTypeTalent) {
        return PALETTE_TALENT;
    }
    if (charaId == kCharaShulk && (flags & kFlagMonado) != 0) {
        return PALETTE_MONADO;
    }
    return PALETTE_REGULAR;
}

// Resolves the active talent art ID, preferring palette[2][0] in Enhanced mode.
inline u8 resolveTalentArtId(u8 paletteTalentArtId, u8 fallbackTalentArtId, bool enhanced) {
    if (enhanced && paletteTalentArtId != 0) {
        return paletteTalentArtId;
    }
    return fallbackTalentArtId;
}

// Character-specific talent art checks. In Vanilla mode these follow the original
// character-only checks; in Enhanced mode they require the matching talent art to be active.
inline bool isDunbanBlossomDance(u16 charaId, u16 activeTalentArtId, bool enhanced) {
    if (charaId != kCharaDunban) {
        return false;
    }
    return !enhanced || activeTalentArtId == kDunbanBlossomDanceArtId;
}

inline bool isMeliaElementalDischarge(u16 charaId, u16 activeTalentArtId, bool enhanced) {
    if (charaId != kCharaMelia) {
        return false;
    }
    return !enhanced ||
           (activeTalentArtId >= kMeliaElementalDischargeArtId &&
            activeTalentArtId <= kMeliaElementalDischargeLastArtId);
}

inline bool isMechonFioraDroneArt(u8 artId) {
    return artId >= kMechonFioraDroneFirstArtId && artId <= kMechonFioraDroneLastArtId;
}

inline bool isSharlaCoolOff(u16 charaId, u16 activeTalentArtId, bool enhanced) {
    if (charaId != kCharaSharla) {
        return false;
    }
    return !enhanced || activeTalentArtId == kSharlaCoolOffArtId;
}

} // namespace cf::enhanced_arts
