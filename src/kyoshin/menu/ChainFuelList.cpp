// See ChainFuelList.hpp.

#include "kyoshin/menu/ChainFuelList.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CBattleManager.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/scn/SplitScreen.hpp"

#include <algorithm>
#include <cwchar>
#include <iterator>

namespace chain_fuel_list {

namespace {

constexpr int kShownAfterChain = 60, kFadeFrames = 8, kSlideFrames = 6;

std::vector<Row> sRows;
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

const Look kLooks[] = {
    {L"Happy Happy", "mf71_battle70_party02.tpl", {0x073BAC00, 0xABDAFFFF, 0xFFFFFFFF, 0xFFFFFFFF}}, // pic_ef of the gauge
    {L"Perfect", "mf00_com00_rp01.tpl", {0x3A2A0000, 0xFFE27AFF, 0xFFFFFFFF, 0xFFFFFFFF}, {25.0f / 72.0f, 2.0f / 28.0f, 47.0f / 72.0f, 24.0f / 28.0f}},
    {L"Support Art", "mf00_com00_btn08.tpl", {0x06321400, 0x8CFFA0FF, 0xFFFFFFFF, 0xFFFFFFFF}, {0.1f, 0.1f, 0.9f, 0.9f}}, // a green plus
    {L"Break", "mf71_btl00_pnmk03.tpl"}, // the marks above an enemy
    {L"Topple", "mf71_btl00_pnmk02.tpl"},
    {L"Daze", "mf71_btl00_pnmk00.tpl"},
    {L"Crush", "mf00_common20_debuf06.tpl", page_drawing::kPlain, kStatus},
    {L"Burst", "mf15_arts20_effect_lock01.tpl", {0xC0300000, 0xFFE080FF, 0xFFFFFFFF, 0xFFFFFFFF}},
    {L"Art Condition", "mf00_common20_debuf04.tpl", page_drawing::kPlain, kStatus},
    {L"Debuff", "mf71_btl80_ftr_mk00.tpl", kGray},
    {L"Base", "mf71_btl16_bufmk01.tpl", kGray, {0.0f, 6.0f / 34.0f, 1.0f, 28.0f / 34.0f}},
    {L"Tension", "mf00_common20_debuf17.tpl", page_drawing::kPlain, kStatus},
    {L"Affinity", "mf70_cf30_icon09.tpl"},
    {L"Chain Skill", "mf70_cf53_sideinfo00.tpl", kGray},
};
static_assert(std::size(kLooks) == static_cast<size_t>(cf::chain_fuel::Source::Count));

const Look& getLook(cf::chain_fuel::Source source) { return kLooks[static_cast<int>(source)]; }

constexpr f32 kRowHeight = 18.0f;

// In the look of the chain counter above: its plate for each row, and its digits
void drawRow(const Row& row, f32 top, u8 alpha) {
    using namespace page_drawing;
    constexpr f32 kLeft = 205.0f, kPicture = 228.0f, kLabel = 240.0f, kPointsRight = 363.0f, kIcon = 366.0f, kEdge = 440.0f;
    constexpr f32 kHeight = kRowHeight - 1.0f, kEnd = 9.0f, kPictureSize = 16.0f, kIconSize = 17.0f;
    constexpr f32 kLabelHeight = 15.0f, kPointsHeight = 17.0f;
    constexpr Style kPlate = {0x140F0A00, 0xFFFFFFFF, 0xFFFFFF80, 0xFFFFFFD8};
    constexpr Style kDigits = {0x0A1E3C00, 0xFFFFFFFF, 0xDFF5FFFF, 0x52AEFEFF}; // the blue of the gauge

    const f32 missing = 1.0f - std::min(1.0f, static_cast<f32>(row.age) / static_cast<f32>(kSlideFrames));
    const f32 x = 24.0f * missing * missing, middle = top + kHeight * 0.5f;
    const u8 faded = static_cast<u8>(static_cast<f32>(alpha) * (1.0f - missing));

    // The slanted left end, and the middle of the picture for the rest, which goes on to the edge of the screen
    TPLPalette* plate = getCommonPicture("mf00_com00_plate00.tpl");
    drawPicture(plate, x + kLeft, top, kEnd, kHeight, faded, kPlate, {0.0f, 0.0f, 0.5f, 1.0f});
    drawPicture(plate, x + kLeft + kEnd, top, kEdge - kLeft - kEnd, kHeight, faded, kPlate, {0.5f, 0.0f, 0.5f, 1.0f});

    const Look& look = getLook(row.source);
    if (TPLPalette* picture = getCommonPicture(look.picture)) {
        const nw4r::lyt::Size size = nw4r::lyt::TexMap(picture, 0).GetSize();
        const f32 width = size.width * (look.part.u1 - look.part.u0), height = size.height * (look.part.v1 - look.part.v0);
        const f32 scale = kPictureSize / std::max(width, height);
        drawPicture(picture, x + kPicture - width * scale * 0.5f, middle - height * scale * 0.5f, width * scale, height * scale,
                    faded, look.style, look.part);
    }
    // Bold and with an outline, as the game's own titles in a battle, which are pictures
    constexpr f32 kBold = 0.6f, kOutline = 0.9f;
    for (const f32 dx : {-kOutline, kBold + kOutline}) {
        for (const f32 dy : {-kOutline, kOutline}) {
            drawText(look.label, x + kLabel + dx, middle + dy, kLabelHeight, inColor(0x100C08B0), faded);
        }
    }
    drawText(look.label, x + kLabel, middle, kLabelHeight, inColor(0xFFFFFFFF), faded);
    drawText(look.label, x + kLabel + kBold, middle, kLabelHeight, inColor(0xFFFFFFFF), faded);

    wchar_t points[16];
    std::swprintf(points, std::size(points), L"+%d", static_cast<int>(row.points));
    drawText(points, x + kPointsRight, middle, kPointsHeight, kDigits, faded, Align::Right, CUICfManager::getBattleFont01());
    drawPicture(getCommonPicture("mf71_battle70_party01.tpl"), x + kIcon, middle - kIconSize * 0.5f, kIconSize, kIconSize, faded);
}

void drawRows(u8 alpha) {
    const f32 shown = std::min(1.0f, static_cast<f32>(sTimeLeft) / static_cast<f32>(kFadeFrames));
    f32 top = 22.0f;
    for (const Row& row : sRows) {
        drawRow(row, top, static_cast<u8>(static_cast<f32>(alpha) * shown));
        top += kRowHeight;
    }
}

} // namespace

void clear() { sRows.clear(); }

void add(cf::chain_fuel::Source source, s32 points) {
    sRows.push_back({source, points});
    sTimeLeft = kShownAfterChain;
}

const wchar_t* getLabel(cf::chain_fuel::Source source) { return getLook(source).label; }

const std::vector<Row>& getRows() { return sRows; }

bool isOpen() {
    const cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    return !sRows.empty() || (battle != nullptr && battle->mChain.isFuelChain());
}

void update() {
    if (sRows.empty()) return;
    for (Row& row : sRows) row.age++;
    cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    if (battle->mChain.isFuelChain()) return;
    // Not after the battle: the message about its end comes to the same place
    if (--sTimeLeft <= 0 || battle->mActors.size() == 0) clear();
}

void draw() {
    if (sRows.empty()) return;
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

} // namespace chain_fuel_list
