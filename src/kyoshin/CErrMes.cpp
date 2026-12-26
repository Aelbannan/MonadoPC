
#include "kyoshin/CErrMes.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monolib/device/CDeviceSC.hpp"
#include "monolib/work/CWorkSystemPack.hpp"

#ifndef __MWERKS__
#include "monado/fs/disc_nod.hpp"
#include "monado/sys/endian.hpp"

#include <revolution/DVD.h>
#include <revolution/OS.h>

#include <cstddef>
#include <cstdlib>
#include <string.h>
#endif

BdatHeader* sErrMesBdatData;  // name-guess

// The code_mes bdat image for each SC language (SC_LANG_JAPANESE .. SC_LANG_ITALIAN).
#ifdef __MWERKS__
// The bytes are game text: the build reads them from the disc image (config.yml, extract).
const u8 sErrMesBdatJapanese[] = {
#include "assets/sErrMesBdatJapanese.inc"
};

const u8 sErrMesBdatEnglish[] = {
#include "assets/sErrMesBdatEnglish.inc"
};

const u8 sErrMesBdatGerman[] = {
#include "assets/sErrMesBdatGerman.inc"
};

const u8 sErrMesBdatFrench[] = {
#include "assets/sErrMesBdatFrench.inc"
};

const u8 sErrMesBdatSpanish[] = {
#include "assets/sErrMesBdatSpanish.inc"
};

const u8 sErrMesBdatItalian[] = {
#include "assets/sErrMesBdatItalian.inc"
};

const u8* sErrMesBdatTable[6] = {
    sErrMesBdatJapanese,
    sErrMesBdatEnglish,
    sErrMesBdatGerman,
    sErrMesBdatFrench,
    sErrMesBdatSpanish,
    sErrMesBdatItalian,
};
#else
// Points into the main.dol of the mounted disc image, which stays as it is on the disc: big-endian and scrambled.
// Null without a disc image.
const u8* sErrMesBdatTable[6];

// An image is a bdat file with one table: the number of tables (1), the size of the image and the offset of the table
// (12), then the table. All values are big-endian.
static const u32 ERR_MES_TABLE_OFFSET = 12;
static const u32 BDAT_HEADER_SIZE = 32;

// The size of the code_mes image at `image`, 0 if there is none. `available` is the number of bytes up to the end of
// main.dol.
static u32 getErrMesImageSize(const u8* image, size_t available) {
    static const char NAME[] = "code_mes";

    if (available < ERR_MES_TABLE_OFFSET + BDAT_HEADER_SIZE || monado::readBE32(image) != 1 ||
        monado::readBE32(image + 8) != ERR_MES_TABLE_OFFSET) {
        return 0;
    }
    const u32 size = monado::readBE32(image + 4);
    const u8* table = image + ERR_MES_TABLE_OFFSET;
    if (size > available || size < ERR_MES_TABLE_OFFSET + BDAT_HEADER_SIZE || memcmp(table, "BDAT", 4) != 0) {
        return 0;
    }
    const u32 nameOff = monado::readBE16(table + offsetof(BdatHeader, nameOff));
    if (nameOff + sizeof(NAME) > size - ERR_MES_TABLE_OFFSET) {
        return 0;
    }

    // Only the name is unscrambled here, on the fly, the way CBdat::decodeEntries does it.
    const bool isScrambled = (table[offsetof(BdatHeader, flags)] & 2) != 0;
    const u8* key = table + offsetof(BdatHeader, scrambleKey);
    u8 keys[2] = { static_cast<u8>(~key[0]), static_cast<u8>(~key[1]) };
    for (size_t i = 0; i < sizeof(NAME); i++) {
        u8 c = table[nameOff + i];
        if (isScrambled) {
            u8& k = keys[i & 1];
            c ^= k;
            k += table[nameOff + i];
        }
        if (c != static_cast<u8>(NAME[i])) {
            return 0;
        }
    }
    return size;
}

// Fills sErrMesBdatTable and returns the size of the image for the language. The six images are searched for, as their
// place differs between the versions of the game; they lie in the order of the SC languages. 0 without them.
static u32 findErrMesImages(u8 lang) {
    const u8* dol;
    size_t dolSize;
    if (!monado::disc::getMainDol(&dol, &dolSize)) {
        return 0;
    }

    const u8* images[6];
    u32 sizes[6];
    int count = 0;
    size_t offset = 0;
    while (offset < dolSize) {
        const u32 size = getErrMesImageSize(dol + offset, dolSize - offset);
        if (size == 0) {
            offset += 4;
            continue;
        }
        OSReport("code_mes: image %d at 0x%zx of main.dol, 0x%x bytes\n", count, offset, size);
        if (count < 6) {
            images[count] = dol + offset;
            sizes[count] = size;
        }
        count++;
        offset += (size + 3) & ~3;
    }
    if (count != 6) {
        OSReport("code_mes: %d images in main.dol instead of 6, the error messages are empty\n", count);
        return 0;
    }
    memcpy(sErrMesBdatTable, images, sizeof(images));
    return sizes[lang];
}
#endif

// Loads the table with the error messages of the console's language.
void loadErrMesTable() {
    u8 lang = CDeviceSC::getLanguage();
    if (lang > 5) {
        lang = 1;
    }
#ifdef __MWERKS__
    CBdat::setBdatEntry(6, (void*)sErrMesBdatTable[lang]);
#else
    // A bdat file without tables: CBdat::getFP finds no "code_mes" and the texts are empty.
    alignas(4) static u8 emptyBdat[8];
    void* bdat = emptyBdat;

    DVDInit(); // mounts the disc image
    const u32 size = findErrMesImages(lang);
    if (size != 0) {
        // CBdat changes the image in place. Never freed: main passes the texts to code that keeps them.
        bdat = std::malloc(size);
        memcpy(bdat, sErrMesBdatTable[lang], size);
    }
    CBdat::setBdatEntry(6, bdat);
#endif
    sErrMesBdatData = CBdat::getFP("code_mes");
}

void unloadErrMesTable() { CBdat::clearEntry(6); }

// Error-screen message N: the UTF-8 "name" cell of row N of the code_mes table.
static inline const char* getErrMesText(s32 index) {
    const char* s = getBdatStringColumnValue(sErrMesBdatData, "name", index).str;
    return s != nullptr ? s : "";
}

const char* getNoDiscText() { return getErrMesText(1); }

const char* getDiscErrorText() { return getErrMesText(2); }

const char* getRetryText() { return getErrMesText(3); }

const char* getWiimoteLostText() { return getErrMesText(4); }

const char* getNunchuckLostText() { return getErrMesText(5); }

const char* getClassicLostText() { return getErrMesText(6); }

const char* getNoExtensionText() { return getErrMesText(7); }

const char* getNandErrorText() { return getErrMesText(8); }

const char* getSaveNandErrorText() { return getErrMesText(9); }

const char* getExtraNandErrorText() { return getErrMesText(10); }

const char* getDoubleAttackText() { return getErrMesText(12); }

const char* getCounterText() { return getErrMesText(13); }

const char* getBarrierText() { return getErrMesText(14); }

const char* getFixedGemMarkText() { return getErrMesText(15); }

const char* getGemSlotMarkText() { return getErrMesText(16); }

const char* getBannerTitleText() { return getErrMesText(19); }

const char* getBannerSubtitleText() { return getErrMesText(20); }

static char sImePathBufs[7][8] = { "ime/jp1", "ime/en2", "ime/en3", "ime/en4", "ime/en5", "ime/en6", "ime/en7" };
static char sAhxPathBufs[7][8] = { "ahx/jp1", "ahx/en2", "ahx/en3", "ahx/en4", "ahx/en5", "ahx/en6", "ahx/en7" };
static char sChrPathBufs[7][8] = { "chr/jp1", "chr/en2", "chr/en3", "chr/en4", "chr/en5", "chr/en6", "chr/en7" };

char* sImePaths[8] = { sImePathBufs[0], sImePathBufs[1], sImePathBufs[2], sImePathBufs[3], sImePathBufs[4], sImePathBufs[5], sImePathBufs[6], nullptr };

char* sAhxPaths[8] = { sAhxPathBufs[0], sAhxPathBufs[1], sAhxPathBufs[2], sAhxPathBufs[3], sAhxPathBufs[4], sAhxPathBufs[5], sAhxPathBufs[6], nullptr };

char* sChrPaths[8] = { sChrPathBufs[0], sChrPathBufs[1], sChrPathBufs[2], sChrPathBufs[3], sChrPathBufs[4], sChrPathBufs[5], sChrPathBufs[6], nullptr };

char** getImePaths() { return sImePaths; }

char** getAhxPaths() { return sAhxPaths; }

char** getChrPaths() { return sChrPaths; }

// Points the paths of the voice and character files at the Japanese or English directory. The digit behind the
// language code only keeps the paths apart and becomes a slash.
void setVoiceLanguage(s32 lang) {
    int i;
    for (i = 0; i < 7; i++) {
        sImePaths[i][6] = '/';
        sAhxPaths[i][6] = '/';
        sChrPaths[i][6] = '/';
    }

    char firstLetter = 'e';
    char secondLetter = 'n';
    if (lang != 0) { firstLetter = 'j'; secondLetter = 'p'; }
    bool changed = false;
    for (i = 1; i < 7; i++) {
        sImePaths[i][4] = firstLetter;
        sImePaths[i][5] = secondLetter;
        if (sAhxPaths[i][4] != firstLetter || sAhxPaths[i][5] != secondLetter) {
            changed = true;
        }
        sAhxPaths[i][4] = firstLetter;
        sAhxPaths[i][5] = secondLetter;
        sChrPaths[i][4] = firstLetter;
        sChrPaths[i][5] = secondLetter;
    }

    if (changed) {
        CWorkSystemPack::removePackFile("ahx");
        CWorkSystemPack::removePackFile("chr");
        s32 flag = (lang == 0);
        CWorkSystemPack::registerPackFile("ahx/jp/ahx.pkh", flag);
        CWorkSystemPack::registerPackFile("chr/jp/chr.pkh", flag);
    }
}
