// See EnhancedChainList.hpp.

#include "kyoshin/menu/EnhancedChainList.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <utility>

namespace enhanced_chain_list {

namespace {

constexpr int kShownAfterChain = 60, kFadeFrames = 8, kSlideFrames = 6;

s32 sChance = -1;
std::vector<Row> sBonuses, sGains;
int sTimeLeft = 0; // frames, counted down once the chain is over

// How a source looks: its name, and a picture of the game
struct Look {
    const wchar_t* label;
    const char* picture;
    page_drawing::Style style = page_drawing::kPlain;
    page_drawing::Part part = {};
};

constexpr page_drawing::Style kGray = {0x2A2A2A00, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF}; // for pictures without a color

// The signs of statuses without the arrow at their corner
constexpr page_drawing::Part kStatus = {2.0f / 28.0f, 7.0f / 32.0f, 26.0f / 28.0f, 30.0f / 32.0f};

constexpr page_drawing::Style kGaugeBlue = {0x073BAC00, 0xABDAFFFF, 0xFFFFFFFF, 0xFFFFFFFF}; // of pic_ef of the gauge
constexpr const char* kGaugePicture = "mf71_battle70_party02.tpl";

const Look kLooks[] = {
    {L"Perfect", "mf00_com00_rp01.tpl", {0x3A2A0000, 0xFFE27AFF, 0xFFFFFFFF, 0xFFFFFFFF}, {25.0f / 72.0f, 2.0f / 28.0f, 47.0f / 72.0f, 24.0f / 28.0f}},
    {L"Chain Link", "mf70_cf53_sideinfo00.tpl", kGray},
    {L"Break", "mf71_btl00_pnmk03.tpl"}, // the marks above an enemy
    {L"Topple", "mf71_btl00_pnmk02.tpl"},
    {L"Daze", "mf71_btl00_pnmk00.tpl"},
    {L"Crush", "mf00_common20_debuf06.tpl", page_drawing::kPlain, kStatus},
    {L"Burst", "mf15_arts20_effect_lock01.tpl", {0xC0300000, 0xFFE080FF, 0xFFFFFFFF, 0xFFFFFFFF}},
    {L"Art Condition", "mf00_common20_debuf04.tpl", page_drawing::kPlain, kStatus},
    {L"Debuff", "mf71_btl80_ftr_mk00.tpl", kGray},
    {L"Chain Length", "mf00_common20_debuf01.tpl", page_drawing::kPlain, kStatus}, // a clock
    {L"Happy Happy", kGaugePicture, kGaugeBlue},
    {L"Support Art", "mf00_com00_btn08.tpl", {0x06321400, 0x8CFFA0FF, 0xFFFFFFFF, 0xFFFFFFFF}, {0.1f, 0.1f, 0.9f, 0.9f}}, // a green plus
    {L"Attack", "mf00_common20_buf15.tpl", page_drawing::kPlain, kStatus},
    {L"Critical Hit", "mf00_common20_debuf08.tpl", page_drawing::kPlain, kStatus},
    {L"Art Condition", "mf00_common20_debuf04.tpl", page_drawing::kPlain, kStatus},
    {L"Enemy Beaten", "mf00_common20_debuf06.tpl", page_drawing::kPlain, kStatus},
    {L"Bonus", "mf71_btl16_bufmk01.tpl", kGray, {0.0f, 6.0f / 34.0f, 1.0f, 28.0f / 34.0f}},
    {L"Chain Saved", "mf70_cf30_icon09.tpl"}, // two hands
};
static_assert(std::size(kLooks) == static_cast<size_t>(cf::enhanced_chain::Source::Count));

const Look& getLook(cf::enhanced_chain::Source source) { return kLooks[static_cast<int>(source)]; }

// The chance is the title, and the other rows are smaller and stand further to the right.
constexpr f32 kTitleHeight = 23.0f, kRowHeight = 15.0f;

enum class Unit { Chance, Percent, Gauge };

// In the look of the chain counter above: its plate for each row, and its digits. A row without a look is the title.
void drawRow(const wchar_t* label, const Look* look, s32 points, Unit unit, int age, f32 top, u8 alpha) {
    using namespace page_drawing;
    constexpr f32 kPicture = 240.0f, kPointsRight = 363.0f, kIcon = 366.0f, kEdge = 440.0f;
    constexpr f32 kEnd = 9.0f, kPictureSize = 13.0f, kIconSize = 14.0f;
    const bool isTitle = look == nullptr;
    const f32 left = isTitle ? 205.0f : 219.0f, labelLeft = isTitle ? 220.0f : 250.0f;
    const f32 height = (isTitle ? kTitleHeight : kRowHeight) - 1.0f;
    const f32 labelHeight = isTitle ? 18.0f : 12.5f, pointsHeight = isTitle ? 22.0f : 14.0f;
    constexpr Style kPlate = {0x140F0A00, 0xFFFFFFFF, 0xFFFFFF80, 0xFFFFFFD8};
    constexpr Style kBlueDigits = {0x0A1E3C00, 0xFFFFFFFF, 0xDFF5FFFF, 0x52AEFEFF}; // as the gauge

    const f32 missing = 1.0f - std::min(1.0f, static_cast<f32>(age) / static_cast<f32>(kSlideFrames));
    const f32 x = 24.0f * missing * missing, middle = top + height * 0.5f;
    const u8 faded = static_cast<u8>(static_cast<f32>(alpha) * (1.0f - missing));

    // The slanted left end, and the middle of the picture for the rest, which goes on to the edge of the screen
    TPLPalette* plate = getCommonPicture("mf00_com00_plate00.tpl");
    drawPicture(plate, x + left, top, kEnd, height, faded, kPlate, {0.0f, 0.0f, 0.5f, 1.0f});
    drawPicture(plate, x + left + kEnd, top, kEdge - left - kEnd, height, faded, kPlate, {0.5f, 0.0f, 0.5f, 1.0f});

    if (TPLPalette* picture = look != nullptr ? getCommonPicture(look->picture) : nullptr) {
        const nw4r::lyt::Size size = nw4r::lyt::TexMap(picture, 0).GetSize();
        const f32 wide = size.width * (look->part.u1 - look->part.u0), high = size.height * (look->part.v1 - look->part.v0);
        const f32 scale = kPictureSize / std::max(wide, high);
        drawPicture(picture, x + kPicture - wide * scale * 0.5f, middle - high * scale * 0.5f, wide * scale, high * scale,
                    faded, look->style, look->part);
    }
    // Bold and with an outline, as the game's own titles in a battle, which are pictures
    constexpr f32 kBold = 0.6f, kOutline = 0.9f;
    for (const f32 dx : {-kOutline, kBold + kOutline}) {
        for (const f32 dy : {-kOutline, kOutline}) {
            drawText(label, x + labelLeft + dx, middle + dy, labelHeight, inColor(0x100C08B0), faded);
        }
    }
    drawText(label, x + labelLeft, middle, labelHeight, inColor(0xFFFFFFFF), faded);
    drawText(label, x + labelLeft + kBold, middle, labelHeight, inColor(0xFFFFFFFF), faded);

    wchar_t text[16];
    std::swprintf(text, std::size(text), unit == Unit::Chance ? L"%d" : L"%+d", static_cast<int>(points));
    nw4r::ut::Font* font = CUICfManager::getBattleFont01();
    const Style& digits = unit == Unit::Gauge ? kBlueDigits : kGold;
    drawText(text, x + kPointsRight, middle, pointsHeight, digits, faded, Align::Right, font);
    if (unit == Unit::Gauge) {
        drawPicture(getCommonPicture(kGaugePicture), x + kIcon, middle - kIconSize * 0.5f, kIconSize, kIconSize, faded, kGaugeBlue);
    } else {
        drawText(L"%", x + kIcon, middle, pointsHeight, digits, faded, Align::Left, font);
    }
}

// First the chance of the next roll and what has raised it, and then what the art has earned for the gauge
void drawRows(u8 alpha) {
    const f32 shown = std::min(1.0f, static_cast<f32>(sTimeLeft) / static_cast<f32>(kFadeFrames));
    const u8 faded = static_cast<u8>(static_cast<f32>(alpha) * shown);
    f32 top = 22.0f;
    if (sChance >= 0) {
        drawRow(L"Chain Chance", nullptr, sChance, Unit::Chance, kSlideFrames, top, faded);
        top += kTitleHeight;
    }
    for (const auto& [rows, unit] : {std::pair(&sBonuses, Unit::Percent), std::pair(&sGains, Unit::Gauge)}) {
        for (const Row& row : *rows) {
            const Look& look = getLook(row.source);
            drawRow(look.label, &look, row.points, unit, row.age, top, faded);
            top += kRowHeight;
        }
    }
}

bool isEmpty() { return sChance < 0 && sBonuses.empty() && sGains.empty(); }

} // namespace

void clear() {
    sChance = -1;
    sBonuses.clear();
    sGains.clear();
}

void setChance(s32 chance, std::vector<Row> bonuses) {
    for (Row& row : bonuses) { // those that are there already do not slide in again
        const auto same = std::find_if(sBonuses.begin(), sBonuses.end(), [&](const Row& old) { return old.source == row.source; });
        if (same != sBonuses.end()) row.age = same->age;
    }
    sChance = chance;
    sBonuses = std::move(bonuses);
    sTimeLeft = kShownAfterChain;
}

void clearGains() { sGains.clear(); }

void addGain(cf::enhanced_chain::Source source, s32 points) {
    sTimeLeft = kShownAfterChain;
    const auto same = std::find_if(sGains.begin(), sGains.end(), [&](const Row& old) { return old.source == source; });
    if (same != sGains.end()) {
        same->points += points;
    } else {
        sGains.push_back({source, points});
    }
}

const wchar_t* getLabel(cf::enhanced_chain::Source source) { return getLook(source).label; }

s32 getChance() { return sChance; }
const std::vector<Row>& getBonuses() { return sBonuses; }
const std::vector<Row>& getGains() { return sGains; }

bool isOpen() {
    const cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    return !isEmpty() || (battle != nullptr && battle->mChain.isEnhancedChain());
}

void update() {
    if (isEmpty()) return;
    for (Row& row : sBonuses) row.age++;
    for (Row& row : sGains) row.age++;
    cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    if (battle->mChain.isEnhancedChain()) return;
    // Not after the battle: the message about its end comes to the same place
    if (--sTimeLeft <= 0 || battle->mActors.size() == 0) clear();
}

void draw() {
    if (isEmpty()) return;
    static page_drawing::Pane pane({640.0f, 456.0f}, drawRows);
    static page_drawing::Layout layout(pane);
    layout.setSize({-320.0f, 228.0f, 320.0f, -228.0f});
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    // In the place and the size of the counter (CMenuBattleChain)
    if (!CSplitScreen::isActive()) {
        drawLayout(&layout, &drawInfo, 0, 1);
        return;
    }
    drawHud(320.0f, 0.0f, 0.7f, [&](int half) {
        if (cf::fights::getHalves(cf::fights::CHAIN) >> half & 1) {
            drawLayout(&layout, &drawInfo, 0, 1);
        }
    });
}

} // namespace enhanced_chain_list
