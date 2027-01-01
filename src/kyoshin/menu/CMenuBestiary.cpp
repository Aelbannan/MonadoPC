// See CMenuBestiary.hpp.

#include "kyoshin/menu/CMenuBestiary.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "monado/maps.hpp"
#include "monolib/core/CPadManager.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <revolution/GX.h>

#include <algorithm>
#include <cwchar>

namespace {

using namespace page_drawing;

constexpr int kRows = 9; // that the list shows at once
constexpr f32 kListWidth = 246.0f, kRowHeight = 28.0f, kRowsY = kTop + 48.0f;
constexpr f32 kRightX = kLeft + kListWidth + kGap, kRightWidth = kWidth - kListWidth - kGap;
constexpr f32 kInside = kRightX + 12.0f, kInsideWidth = kRightWidth - 24.0f;
constexpr f32 kTextHeight = 17.0f, kSmall = 15.0f;
// The picture of the enemy, and beside it what it is
constexpr f32 kPictureWidth = 140.0f, kPictureHeight = 98.0f, kPictureY = kTop + 10.0f;
constexpr f32 kAboutX = kInside + kPictureWidth + 12.0f, kAboutWidth = kInsideWidth - kPictureWidth - 12.0f;
// The tables below them
constexpr f32 kTableY = kPictureY + kPictureHeight + 8.0f, kTableEnd = kTop + kHeight - 8.0f;
constexpr f32 kHeadHeight = 19.0f, kMostRowHeight = 20.0f, kTableGap = 6.0f, kNoteHeight = 18.0f, kChanceWidth = 40.0f;
constexpr u32 kDark = 0x2B2A28FF, kDarkLine = 0x5E5A55FF;
constexpr Style kIcon = {0x2A221800, 0xF0EEE4FF, 0xFFFFFFFF, 0xA29C8EFF}; // the pictures of items have no color, as in CLoadoutWin
constexpr u32 kFaint = 0x8D8A86FF;

std::wstring widen(const char* text) {
    wchar_t wide[96];
    Utf8ToWcsCopyFix(text != nullptr ? text : "", wide, 96);
    return wide;
}

f32 getWidth(const std::wstring& text, f32 height, const nw4r::ut::Font* font = nullptr) {
    if (font == nullptr) font = CDeviceFont::getFontInfo(1)->getFont();
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    return writer.CalcStringWidth(text.c_str(), static_cast<int>(text.size()));
}

// Smaller letters where it would be wider than that
void drawFitting(const std::wstring& text, f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha, const nw4r::ut::Font* font = nullptr) {
    const f32 needed = getWidth(text, height, font);
    drawText(text.c_str(), x, y, needed > width ? height * width / needed : height, inColor(color), alpha, Align::Left, font);
}

// Whole percents, but not 0% for what can happen, nor 100% for what can fail
void writeChance(wchar_t (&text)[16], double chance) {
    const double percent = chance * 100.0;
    if (percent > 0.0 && percent < 1.0) {
        std::swprintf(text, 16, percent < 0.1 ? L"<0.1%%" : L"%.1f%%", percent);
    } else {
        const int whole = static_cast<int>(percent + 0.5);
        std::swprintf(text, 16, L"%d%%", whole == 100 && percent < 99.999 ? 99 : whole);
    }
}

// Levels are in the font and colors of those on the party page. It has no hyphen, so that of a range is a bar
constexpr f32 kLevelHeight = 15.0f; // in the list
constexpr f32 kDashWidth = 0.3f, kDashGap = 0.12f; // of the height

f32 getLevelsWidth(const cf::bestiary::Enemy& enemy, f32 height) {
    const nw4r::ut::Font* font = CUICfManager::getBattleFont03();
    f32 width = getWidth(L"Lv " + std::to_wstring(enemy.lowestLevel), height, font);
    if (enemy.highestLevel != enemy.lowestLevel) {
        width += (kDashWidth + 2.0f * kDashGap) * height + getWidth(std::to_wstring(enemy.highestLevel), height, font);
    }
    return width;
}

void drawLevels(const cf::bestiary::Enemy& enemy, f32 x, f32 y, f32 height, u8 alpha) {
    const nw4r::ut::Font* font = CUICfManager::getBattleFont03();
    const std::wstring lowest = L"Lv " + std::to_wstring(enemy.lowestLevel);
    drawText(lowest.c_str(), x, y, height, kGold, alpha, Align::Left, font);
    if (enemy.highestLevel == enemy.lowestLevel) {
        return;
    }
    x += getWidth(lowest, height, font) + kDashGap * height;
    drawRect(x - 1.0f, y - 2.0f, kDashWidth * height + 2.0f, 4.0f, kGold.black | 0xFF, alpha);
    drawRect(x, y - 1.0f, kDashWidth * height, 2.0f, kGold.top, alpha);
    drawText(std::to_wstring(enemy.highestLevel).c_str(), x + (kDashWidth + kDashGap) * height, y, height, kGold, alpha, Align::Left, font);
}

} // namespace

ml::task_owner::PerOwner<CMenuBestiary*> CMenuBestiary::sInstance;

CMenuBestiary::CMenuBestiary(CScn* scene)
    : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel({kWidth, kHeight}, [this](u8 alpha) { drawPage(alpha); }), mLayout(mPanel) {}

CMenuBestiary::~CMenuBestiary() {}

void CMenuBestiary::Init() {
    mPage.begin();
    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout(); // another player has the picture already
    static char title[] = "Bestiary";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();
    mArchives.load(this);
    constexpr const char* kIconPaths[kIconFiles] = {"menu/jp/tpl/ItemIcon.arc", "menu/jp/tpl/CrystalIcon.arc"};
    for (int i = 0; i < kIconFiles; i++) {
        mIconFiles[i] = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), kIconPaths[i], this, 0, 0);
    }
    mDisplayFont.load(this);
    mModel.open(mScene);
    mCatalogue.load(this);
    mScene->addRenderCB(this, 0xd, 0);
}

bool CMenuBestiary::OnFileEvent(CEventFile* event) {
    for (int i = 0; i < kIconFiles; i++) {
        if (mIconFiles[i] != nullptr && event->mFileHandle == mIconFiles[i]) {
            u8* data = event->mResult == CBM_DONE ? mIconFiles[i]->getData() : nullptr; // else it goes with the handle
            mIconFiles[i] = nullptr;
            if (data != nullptr) { // without them the page has no icons
                mIcons[i] = CLibLayout::createArcResourceAccessor();
                mIcons[i]->Attach(data, "arc");
            }
            return true;
        }
    }
    return mArchives.attach(event) || mDisplayFont.attach(event) || mCatalogue.attach(event) || mModel.attach(event);
}

TPLPalette* CMenuBestiary::getPicture(const char* name) const {
    TPLPalette* picture = mArchives.getPicture(name);
    for (int i = 0; i < kIconFiles && picture == nullptr; i++) {
        if (mIcons[i] != nullptr) {
            picture = static_cast<TPLPalette*>(mIcons[i]->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
        }
    }
    return picture;
}

TPLPalette* CMenuBestiary::getPicture(u16 file) const { return file != 0 ? getPicture(MakeTplNameSysFile(file)) : nullptr; }

void CMenuBestiary::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mModel.close();
    mArchives.release();
    mDisplayFont.release();
    for (int i = 0; i < kIconFiles; i++) {
        closeFileHandle(&mIconFiles[i]);
        releaseArcResourceAccessor(mIcons[i]);
        mIcons[i] = nullptr;
    }
    mCatalogue.release();
    sInstance = nullptr;
    mPage.end();
}

void CMenuBestiary::Move() {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    const cf::player_menus::Scope scope;
    if (!mPage.update(mRemoveRequest)) {
        mModel.hide(); // it is not part of the layout, which a waiting page does not draw
        return;
    }

    // The button that closes the whole menu
    CPad* pad = cf::CfGameManager::getCurrentPad();
    const int closeButton = cf::CfGameManager::isClassicController(-1) ? PAD_INPUT_CLASSIC_X : PAD_INPUT_MINUS;
    if ((pad->mPressedButtonFlags >> closeButton) & 1) {
        if (CMainMenu* mainMenu = CMainMenu::getInstance()) {
            mainMenu->requestClose();
            playUISound(6);
        }
        mRemoveRequest = true;
        return;
    }

    switch (mState) {
    case STATE_LOADING:
        if (mArchives.isLoaded() && mIconFiles[0] == nullptr && mIconFiles[1] == nullptr && mDisplayFont.isLoaded() && mCatalogue.isLoaded() && mBgTex.isLoaded() && mTitleAHelp.isInitialized()) {
            collectAreas();
            mLayout.setSize(mTitleAHelp.mLayout->GetLayoutRect());
            if (const nw4r::ut::Font* font = mDisplayFont.getFor(L"Bestiary")) {
                setLayoutTextBoxFont(mTitleAHelp.mLayout, "txt_tit", font);
            }
            mTitleAHelp.beginOpen();
            mState = STATE_OPENING;
            playUISound(0x6d);
        }
        break;
    case STATE_OPENING:
        mAlpha = std::min(mAlpha + kFadeStep, 255);
        if (mTitleAHelp.isIdle() && mAlpha == 255) mState = STATE_INPUT;
        break;
    case STATE_INPUT:
        handleInput();
        break;
    case STATE_CLOSING:
        mAlpha = std::max(mAlpha - kFadeStep, 0);
        if (mTitleAHelp.isIdle() && mAlpha == 0) mRemoveRequest = true;
        break;
    }
    if (mState != STATE_LOADING) {
        updateHelp();
        const cf::bestiary::Enemy* enemy = getSelected();
        if (enemy != mDetailed) updateDetails(); // another player has just beaten it
        mModel.show(enemy != nullptr ? cf::bestiary::getResource(*enemy) : nullptr);
        mModel.update(this, kInside, kPictureY, kPictureWidth, kPictureHeight, static_cast<u8>(mAlpha));
    }
    mFrame++;
    mPanel.SetAlpha(static_cast<u8>(mAlpha));
    mBgTex.update();
    mTitleAHelp.updateHelp();
}

void CMenuBestiary::updateHelp() {
    // Rows of MNU_kyeassign, for their pictures: A, L and R (Z), C and B
    constexpr u16 kHelpA = 51, kHelpLR = 57, kHelpZ = 57, kHelpC = 50, kHelpB = 108;
    CTitleAHelp::CustomHelpItem items[4];
    int count = 0; // from right to left
    items[count++] = {kHelpA, mShowsSuperRare ? "Common Drops" : "Super Rare Drops"};
    if (cf::CfGameManager::isClassicController(-1)) {
        items[count++] = {kHelpLR, "Area"};
    } else {
        items[count++] = {kHelpZ, "Next Area"};
        items[count++] = {kHelpC, "Previous Area"};
    }
    items[count++] = {kHelpB, "Back"};
    mTitleAHelp.setCustomHelp(items, count);
    mTitleAHelp.layoutHelpRow(0);
}

// It begins with the area where the party is, or another one of its map if that has no enemies
void CMenuBestiary::collectAreas() {
    cf::bestiary::recordNamedDefeats();
    for (const cf::bestiary::Enemy& enemy : cf::bestiary::Catalogue::getEnemies()) {
        if (!enemy.isPlaced && !cf::bestiary::isUnlocked(enemy)) {
            continue; // in no place of the map: many of them are not in the game
        }
        if (mAreas.empty() || mAreas.back().map != enemy.map) {
            mAreas.push_back({enemy.map, {}});
        }
        mAreas.back().enemies.push_back(&enemy);
    }
    const int map = static_cast<int>(gmMapId * 100 + gmAreaId);
    const auto here = std::find_if(mAreas.begin(), mAreas.end(), [&](const Area& area) { return area.map == map; });
    const auto near = std::find_if(mAreas.begin(), mAreas.end(), [](const Area& area) { return area.map / 100 == static_cast<int>(gmMapId); });
    const auto first = here != mAreas.end() ? here : near;
    mArea = first != mAreas.end() ? static_cast<int>(first - mAreas.begin()) : 0;
    updateDetails();
}

const cf::bestiary::Enemy* CMenuBestiary::getSelected() const {
    if (mAreas.empty()) {
        return nullptr;
    }
    const cf::bestiary::Enemy* enemy = mAreas[mArea].enemies[mRow];
    return cf::bestiary::isUnlocked(*enemy) ? enemy : nullptr;
}

std::string CMenuBestiary::getCursor() const {
    if (mState != STATE_INPUT || mAreas.empty()) {
        return "";
    }
    const cf::bestiary::Enemy* enemy = getSelected();
    return std::to_string(mAreas[mArea].map) + "/" + std::to_string(enemy != nullptr ? enemy->rows[0] : 0) + "/" +
           (mShowsSuperRare ? "1" : "0") + "/" + (mModel.isShown() ? "1" : "0") + "/" +
           std::to_string(mNormal.size() + mRare.size() + mSuperRare.size());
}

void CMenuBestiary::handleInput() {
    cf::CfPadData* pad = cf::CfGameManager::getCfPadData();
    const u32 turbo = pad->mTurboPressButtonFlags, pressed = pad->mPad.mPressedButtonFlags;
    const bool isClassic = cf::CfGameManager::isClassicController(-1);
    const u32 previousArea = isClassic ? PAD_INPUT_FLAG_CLASSIC_L : PAD_INPUT_FLAG_FS_C;
    const u32 nextArea = isClassic ? PAD_INPUT_FLAG_CLASSIC_R : PAD_INPUT_FLAG_FS_Z;
    const auto isPressed = [&](int classic, int core) { return ((pressed >> (isClassic ? classic : core)) & 1) != 0; };

    if (isPressed(PAD_INPUT_CLASSIC_B, PAD_INPUT_CORE_B)) {
        mTitleAHelp.beginClose();
        playUISound(6);
        mState = STATE_CLOSING;
    } else if (isPressed(PAD_INPUT_CLASSIC_A, PAD_INPUT_CORE_A)) {
        if (getSelected() == nullptr) {
            playUISound(5);
            return;
        }
        mShowsSuperRare = !mShowsSuperRare;
        playUISound(1);
    } else if (turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) {
        selectEnemy(-1);
    } else if (turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) {
        selectEnemy(1);
    } else if ((turbo & previousArea) != 0) {
        selectArea(-1);
    } else if ((turbo & nextArea) != 0) {
        selectArea(1);
    }
}

void CMenuBestiary::selectArea(int step) {
    if (mAreas.empty()) return;
    const int count = static_cast<int>(mAreas.size());
    mArea = (mArea + step + count) % count;
    mRow = mTop = 0;
    updateDetails();
    playUISound(1);
}

void CMenuBestiary::selectEnemy(int step) {
    if (mAreas.empty()) return;
    const int count = static_cast<int>(mAreas[mArea].enemies.size());
    mRow = (mRow + step + count) % count;
    mTop = std::clamp(mTop, std::max(mRow - kRows + 1, 0), mRow);
    updateDetails();
    playUISound(1);
}

void CMenuBestiary::updateDetails() {
    const cf::bestiary::Enemy* enemy = mDetailed = getSelected();
    const auto fill = [&](std::vector<Line>& lines, const std::vector<cf::bestiary::Drop> cf::bestiary::Enemy::* drops) {
        lines.clear();
        if (enemy == nullptr) return;
        for (const cf::bestiary::Drop& drop : enemy->*drops) {
            const cf::bestiary::ItemLook look = cf::bestiary::getItemLook(*enemy, drop);
            Line line = {widen(look.name.c_str()), drop.chance, getPicture(look.plate), getPicture(look.icon), {}};
            for (const cf::bestiary::Gem& gem : look.gems) {
                char name[32];
                std::snprintf(name, sizeof(name), "mf00_reg30_crys%02d.tpl", gem.element >= cf::ELEMENT_FIRE ? gem.element - cf::ELEMENT_FIRE + 1 : 0);
                line.gems.push_back({widen(gem.name), getPicture(name)});
            }
            lines.push_back(std::move(line));
        }
        std::stable_partition(lines.begin(), lines.end(), [](const Line& line) { return line.gems.empty(); });
    };
    fill(mNormal, &cf::bestiary::Enemy::normal);
    fill(mRare, &cf::bestiary::Enemy::rare);
    fill(mSuperRare, &cf::bestiary::Enemy::superRare);
}

void CMenuBestiary::cbRenderBefore(CScn*) {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    if (!isMenuEnabled()) return;
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [&] {
        if (mState != STATE_LOADING) {
            drawLayout(&mLayout, &drawInfo, 0, 1);
        }
        mTitleAHelp.drawHelp(&drawInfo);
    });
}

void CMenuBestiary::drawName(const char* name, f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha) {
    const std::wstring text = widen(name);
    drawFitting(text, x, y, width, height, color, alpha, mDisplayFont.getFor(text.c_str()));
}

void CMenuBestiary::drawPage(u8 alpha) {
    if (mAreas.empty()) return;
    drawList(alpha);
    drawDetails(alpha);
}

void CMenuBestiary::drawList(u8 alpha) {
    const Area& area = mAreas[mArea];
    const int count = static_cast<int>(area.enemies.size());
    const auto unlocked = static_cast<int>(std::count_if(area.enemies.begin(), area.enemies.end(),
                                                         [](const cf::bestiary::Enemy* enemy) { return cf::bestiary::isUnlocked(*enemy); }));
    drawPanel(mPictures, kLeft, kTop, kListWidth, kHeight, alpha);
    // No names of places that the player may not have seen
    const int map = static_cast<int>(gmMapId * 100 + gmAreaId);
    const char* name = unlocked != 0 || area.map == map ? monado::maps::MAPS[monado::maps::find(area.map)].name : "???";
    drawTag(mPictures, widen(name).c_str(), kLeft + 26.0f, kTop + 7.0f, 142.0f, alpha);
    for (const int side : {0, 1}) { // there are more
        constexpr Style kArrow = {0x3F475500, 0xD4DAE6FF, 0xFFFFFFFF, 0xFFFFFFFF};
        const Part part = side == 0 ? Part{} : Part{1.0f, 0.0f, 0.0f, 1.0f};
        drawPicture(mPictures("mf00_cursor09.tpl"), kLeft + (side == 0 ? 8.0f : 170.0f), kTop + 10.0f, 16.0f, 20.0f, alpha, kArrow, part);
    }
    wchar_t text[32];
    std::swprintf(text, 32, L"%d/%d", unlocked, count);
    drawText(text, kLeft + kListWidth - 10.0f, kTop + 20.0f, kSmall, inColor(kText), alpha, Align::Right);

    for (int i = 0; i < kRows; i++) {
        const f32 y = kRowsY + static_cast<f32>(i) * kRowHeight, middle = y + kRowHeight * 0.5f;
        if (i % 2 == 0) drawRect(kLeft, y, kListWidth, kRowHeight, kBelt, alpha);
        if (mTop + i >= count) continue;
        const cf::bestiary::Enemy& enemy = *area.enemies[mTop + i];
        if (cf::bestiary::isUnlocked(enemy)) {
            const f32 levels = kListWidth - 12.0f - getLevelsWidth(enemy, kLevelHeight);
            drawName(cf::bestiary::getName(enemy), kLeft + 22.0f, middle, levels - 22.0f - 8.0f, kTextHeight,
                        enemy.isUnique ? kWorse : kText, alpha);
            drawLevels(enemy, kLeft + levels, middle, kLevelHeight, alpha);
        } else {
            drawText(L"???", kLeft + 22.0f, middle, kTextHeight, inColor(kFaint), alpha);
        }
        if (mTop + i == mRow) drawCursor(mPictures, kLeft - 14.0f, middle, mFrame, alpha);
    }
    if (count > kRows) { // how far down the list is
        const f32 height = static_cast<f32>(kRows) * kRowHeight, part = height / static_cast<f32>(count);
        drawRect(kLeft + kListWidth - 5.0f, kRowsY, 3.0f, height, kBelt, alpha);
        drawRect(kLeft + kListWidth - 5.0f, kRowsY + part * static_cast<f32>(mTop), 3.0f, part * static_cast<f32>(kRows), page_drawing::kLine, alpha);
    }
}

void CMenuBestiary::drawDetails(u8 alpha) {
    drawPanel(mPictures, kRightX, kTop, kRightWidth, kHeight, alpha);
    // The model comes on top of this
    drawRect(kInside - 1.0f, kPictureY - 1.0f, kPictureWidth + 2.0f, kPictureHeight + 2.0f, kDarkLine, alpha);
    drawRect(kInside, kPictureY, kPictureWidth, kPictureHeight, kDark, alpha);
    const cf::bestiary::Enemy* enemy = getSelected();
    if (enemy == nullptr) {
        drawText(L"?", kInside + kPictureWidth * 0.5f, kPictureY + kPictureHeight * 0.5f, 54.0f, inColor(kDarkLine), alpha, Align::Center);
        drawText(L"???", kAboutX, kPictureY + 12.0f, 21.0f, inColor(kText), alpha);
        drawParagraph(L"Defeat this enemy to fill in its entry.", kAboutX, kPictureY + 46.0f, kAboutWidth, kSmall, 19.0f, inColor(kFaint), alpha);
        return;
    }
    drawName(cf::bestiary::getName(*enemy), kAboutX, kPictureY + 11.0f, kAboutWidth, 21.0f, enemy->isUnique ? kWorse : kText, alpha);
    drawLevels(*enemy, kAboutX, kPictureY + 31.5f, 17.0f, alpha);
    if (enemy->isUnique) {
        drawText(L"Unique Monster", kAboutX + getLevelsWidth(*enemy, 17.0f) + 12.0f, kPictureY + 31.0f, 14.0f, inColor(kText), alpha);
    }
    drawRect(kAboutX, kPictureY + 43.5f, kAboutWidth, 1.0f, kFaint, alpha);
    drawSpikes(*enemy, alpha);

    if (mNormal.empty() && mRare.empty() && mSuperRare.empty()) {
        drawText(L"Drops nothing", kInside + kInsideWidth * 0.5f, 0.5f * (kTableY + kTableEnd), kTextHeight, inColor(kFaint), alpha, Align::Center);
        return;
    }
    // Rows as high as there is room for
    const auto getRows = [](const std::vector<Line>& lines) {
        const auto narrow = std::count_if(lines.begin(), lines.end(), [](const Line& line) { return line.gems.empty(); });
        return std::max<int>(static_cast<int>((narrow + 1) / 2 + static_cast<std::ptrdiff_t>(lines.size()) - narrow), 1);
    };
    const f32 room = kTableEnd - kTableY;
    if (mShowsSuperRare) {
        // What else such a chest has is in the table of the rare one: there is no room for all of it here
        const wchar_t* others = !enemy->rare.empty() ? enemy->hasMaterial ? L"Also holds a material and an item from the rare chest" : L"Also holds an item from the rare chest"
                                : enemy->hasMaterial ? L"Also holds a material" : nullptr;
        const f32 rowHeight = std::min((room - kHeadHeight - kNoteHeight) / static_cast<f32>(getRows(mSuperRare)), kMostRowHeight);
        const f32 y = drawDrops(L"Super Rare Chest", enemy->alone.superRare, enemy->inGroup.superRare, mSuperRare, kTableY, rowHeight, alpha);
        if (others != nullptr && !mSuperRare.empty()) {
            drawText(others, kInside + 8.0f, y + kNoteHeight * 0.5f + 1.0f, 14.0f, inColor(kText), alpha);
        }
    } else {
        const f32 rowHeight = std::min((room - 2.0f * kHeadHeight - kTableGap) / static_cast<f32>(getRows(mNormal) + getRows(mRare)), kMostRowHeight);
        const f32 y = drawDrops(L"Normal Chest", enemy->alone.normal, enemy->inGroup.normal, mNormal, kTableY, rowHeight, alpha);
        drawDrops(L"Rare Chest", enemy->alone.rare, enemy->inGroup.rare, mRare, y + kTableGap, rowHeight, alpha);
    }
}

void CMenuBestiary::drawSpikes(const cf::bestiary::Enemy& enemy, u8 alpha) {
    const cf::bestiary::Spikes& spikes = enemy.spikes;
    constexpr f32 kY = kPictureY + 57.0f, kSize = 26.0f, kTextX = kAboutX + kSize + 6.0f, kTextWidth = kAboutWidth - kSize - 6.0f;
    constexpr Part kStatus = {0.0f, 0.0f, 28.0f / 32.0f, 28.0f / 32.0f}; // the pictures of statuses do not fill theirs
    TPLPalette* spike = getPicture("mf00_common20_buf02.tpl");
    if (spikes.status == 0) {
        drawPicture(spike, kAboutX, kY - 9.0f, kSize, kSize, static_cast<u8>(alpha / 4), kPlain, kStatus);
        drawText(L"No spikes", kTextX, kY + 4.0f, kSmall, inColor(kFaint), alpha);
        return;
    }
    drawPicture(spike, kAboutX, kY - 9.0f, kSize, kSize, alpha, kPlain, kStatus);
    const wchar_t* name = spikes.type == 2 ? L"Aura Spike" : spikes.type == 3 ? L"Counter and Aura Spike" : L"Counter Spike";
    drawFitting(name, kTextX, kY - 2.0f, kTextWidth, 16.0f, kWorse, alpha);
    drawText(spikes.isOnlyToppled ? L"Only while toppled" : L"Always active", kTextX, kY + 13.0f, 13.0f, inColor(kFaint), alpha);

    std::wstring effect;
    f32 x = kAboutX;
    if (spikes.damage != 0) effect = std::to_wstring(spikes.damage) + L" damage";
    if (spikes.inflicted != 0) {
        const BdatHeader* statuses = cf::CfBdat::spBtlBuffListFileData;
        TPLPalette* icon = cf::custom_statuses::getCustomIconTpl(spikes.inflicted);
        if (icon == nullptr) {
            icon = getPicture(getBdatStringColumnValue(statuses, "icon", spikes.inflicted).h);
        }
        if (icon != nullptr) {
            drawPicture(icon, x, kY + 23.0f, 17.0f, 17.0f, alpha, kPlain, kStatus);
            x += 21.0f;
        }
        effect += (effect.empty() ? L"" : L" and ") + widen(getBdatStringColumnValue(statuses, "name", spikes.inflicted).str);
    }
    if (spikes.range != 0) effect += L" within " + std::to_wstring(spikes.range) + L" m";
    drawFitting(effect, x, kY + 32.0f, kAboutX + kAboutWidth - x, kSmall, kText, alpha);
}

// A table with two columns, filled downwards, and the crystals below them. Returns where it ends
f32 CMenuBestiary::drawDrops(const wchar_t* title, double alone, double inGroup, const std::vector<Line>& lines, f32 y, f32 rowHeight, u8 alpha) {
    drawRect(kInside, y, kInsideWidth, kHeadHeight, kTag, alpha);
    const f32 middle = y + kHeadHeight * 0.5f;
    drawText(title, kInside + 8.0f, middle, kSmall, inColor(kTagText), alpha);
    y += kHeadHeight;
    if (lines.empty()) {
        drawRect(kInside, y, kInsideWidth, rowHeight, kBelt, alpha);
        drawText(L"None", kInside + 8.0f, y + rowHeight * 0.5f, 14.0f, inColor(kFaint), alpha);
        return y + rowHeight;
    }
    wchar_t first[16], second[16], text[64];
    writeChance(first, alone);
    writeChance(second, inGroup);
    std::swprintf(text, 64, L"Alone %ls    Group %ls", first, second);
    drawText(text, kInside + kInsideWidth - 6.0f, middle, 14.0f, inColor(kTagText), alpha, Align::Right);

    const f32 width = kInsideWidth * 0.5f;
    const size_t narrow = static_cast<size_t>(std::count_if(lines.begin(), lines.end(), [](const Line& line) { return line.gems.empty(); }));
    const size_t rows = (narrow + 1) / 2, all = rows + lines.size() - narrow;
    for (size_t row = 0; row < all; row += 2) {
        drawRect(kInside, y + static_cast<f32>(row) * rowHeight, kInsideWidth, rowHeight, kBelt, alpha);
    }
    if (rows != 0) drawRect(kInside + width, y, 1.0f, static_cast<f32>(rows) * rowHeight, page_drawing::kLine, alpha);
    for (size_t i = 0; i < narrow; i++) {
        drawLine(lines[i], kInside + (i < rows ? 0.0f : width), y + static_cast<f32>(i % rows) * rowHeight, width, rowHeight, alpha);
    }
    for (size_t i = narrow; i < lines.size(); i++) {
        drawLine(lines[i], kInside, y + static_cast<f32>(rows + i - narrow) * rowHeight, kInsideWidth, rowHeight, alpha);
    }
    return y + static_cast<f32>(all) * rowHeight;
}

void CMenuBestiary::drawLine(const Line& line, f32 x, f32 y, f32 width, f32 height, u8 alpha) {
    const f32 middle = y + height * 0.5f, size = height - 2.0f;
    drawPicture(line.plate, x + 4.0f, y + 1.0f, size, size, alpha);
    drawPicture(line.icon, x + 4.0f, y + 1.0f, size, size, alpha, kIcon);
    wchar_t chance[16];
    writeChance(chance, line.chance);
    drawText(chance, x + width - 6.0f, middle, 14.0f, inColor(kBetter), alpha, Align::Right);

    x += size + 9.0f;
    const f32 room = width - size - 9.0f - kChanceWidth;
    if (line.gems.empty()) {
        drawFitting(line.name, x, middle, room, 14.0f, kText, alpha);
        return;
    }
    // The gems follow the name, all with letters of one size
    constexpr f32 kGem = 14.0f, kSpace = 9.0f;
    f32 needed = getWidth(line.name, 14.0f), fixed = 0.0f;
    for (const Gem& gem : line.gems) {
        needed += getWidth(gem.name, 14.0f);
        fixed += kSpace + kGem + 2.0f;
    }
    const f32 scale = std::min((room - fixed) / needed, 1.0f), letters = 14.0f * scale;
    drawText(line.name.c_str(), x, middle, letters, inColor(kText), alpha);
    x += getWidth(line.name, letters);
    for (const Gem& gem : line.gems) {
        x += kSpace;
        drawPicture(gem.picture, x, middle - kGem * 0.5f, kGem, kGem, alpha);
        x += kGem + 2.0f;
        drawText(gem.name.c_str(), x, middle, letters, inColor(kText), alpha);
        x += getWidth(gem.name, letters);
    }
}

CMenuBestiary* CMenuBestiary::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner;
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuBestiary* menu = new (CWorkThreadSystem::getWorkMem()) CMenuBestiary(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}
