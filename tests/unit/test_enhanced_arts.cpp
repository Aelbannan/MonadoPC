// Pure C++ unit tests for Enhanced arts palette routing and swappable talent art guards.

#include "kyoshin/cf/EnhancedArts.hpp"
#include "test_support.hpp"

namespace {

using namespace cf::enhanced_arts;

void testClassifyArtPalette() {
    // Shulk: regular vs Monado vs talent.
    CHECK(classifyArtPalette(kCharaShulk, 0, 0) == PALETTE_REGULAR);
    CHECK(classifyArtPalette(kCharaShulk, 0, kFlagMonado) == PALETTE_MONADO);
    CHECK(classifyArtPalette(kCharaShulk, kArtsTypeTalent, 0) == PALETTE_TALENT);
    CHECK(classifyArtPalette(kCharaShulk, kArtsTypeTalent, kFlagMonado) == PALETTE_TALENT);

    // Non-Shulk characters: Monado flag does not route to palette 1.
    CHECK(classifyArtPalette(kCharaDunban, 0, 0) == PALETTE_REGULAR);
    CHECK(classifyArtPalette(kCharaDunban, 0, kFlagMonado) == PALETTE_REGULAR);
    CHECK(classifyArtPalette(kCharaDunban, kArtsTypeTalent, 0) == PALETTE_TALENT);
    CHECK(classifyArtPalette(kCharaMelia, kArtsTypeTalent, 0) == PALETTE_TALENT);
}

void testResolveTalentArtId() {
    // Vanilla always uses the fallback even if palette[2][0] holds another art.
    CHECK(resolveTalentArtId(0xA5, 0x13, false) == 0x13);
    CHECK(resolveTalentArtId(0, 0x13, false) == 0x13);

    // Enhanced prefers palette[2][0] when nonzero, otherwise falls back.
    CHECK(resolveTalentArtId(0xA5, 0x13, true) == 0xA5);
    CHECK(resolveTalentArtId(0, 0x13, true) == 0x13);
}

void testCharacterTalentGuards() {
    // Dunban Blossom Dance QTE: always active for Dunban in Vanilla; gated by art ID in Enhanced.
    CHECK(isDunbanBlossomDance(kCharaDunban, kDunbanBlossomDanceArtId, false));
    CHECK(isDunbanBlossomDance(kCharaDunban, 0xA1, false));
    CHECK(isDunbanBlossomDance(kCharaDunban, kDunbanBlossomDanceArtId, true));
    CHECK(!isDunbanBlossomDance(kCharaDunban, 0xA1, true));
    CHECK(!isDunbanBlossomDance(kCharaShulk, kDunbanBlossomDanceArtId, true));

    // Melia Elemental Discharge: 0x60 plus per-element discharges 0x61..0x66.
    CHECK(isMeliaElementalDischarge(kCharaMelia, kMeliaElementalDischargeArtId, false));
    CHECK(isMeliaElementalDischarge(kCharaMelia, 0xA2, false));
    for (u16 id = kMeliaElementalDischargeArtId; id <= kMeliaElementalDischargeLastArtId; ++id) {
        CHECK(isMeliaElementalDischarge(kCharaMelia, id, true));
    }
    CHECK(!isMeliaElementalDischarge(kCharaMelia, 0x5F, true));
    CHECK(!isMeliaElementalDischarge(kCharaMelia, 0x67, true));
    CHECK(!isMeliaElementalDischarge(kCharaMelia, 0xA2, true));
    CHECK(!isMeliaElementalDischarge(kCharaDunban, kMeliaElementalDischargeArtId, true));

    // Sharla Cool Off: always active for Sharla in Vanilla; gated by art ID in Enhanced.
    CHECK(isSharlaCoolOff(kCharaSharla, kSharlaCoolOffArtId, false));
    CHECK(isSharlaCoolOff(kCharaSharla, 0xA3, false));
    CHECK(isSharlaCoolOff(kCharaSharla, kSharlaCoolOffArtId, true));
    CHECK(!isSharlaCoolOff(kCharaSharla, 0xA3, true));

    // Mechon Fiora drone talent arts: 0x77..0x7F.
    CHECK(!isMechonFioraDroneArt(0x76));
    for (u8 id = kMechonFioraDroneFirstArtId; id <= kMechonFioraDroneLastArtId; ++id) {
        CHECK(isMechonFioraDroneArt(id));
    }
    CHECK(!isMechonFioraDroneArt(0x80));
}

} // namespace

int main() {
    testClassifyArtPalette();
    testResolveTalentArtId();
    testCharacterTalentGuards();
    return test::finish("enhanced_arts");
}
