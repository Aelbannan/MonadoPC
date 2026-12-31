// See CMenuTimeAttack.hpp.

#include "kyoshin/menu/CMenuTimeAttack.hpp"

#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/cf/TimeAttack.hpp"
#include "monolib/core/CPadManager.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <revolution/GX.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <iterator>

namespace {

using namespace page_drawing;

namespace attack = monado::time_attack;
using attack::Category;
using attack::Rank;


constexpr f32 kLeftWidth = 236.0f;
constexpr f32 kRightX = kLeft + kLeftWidth + kGap, kRightWidth = kWidth - kLeftWidth - kGap;
constexpr f32 kRowHeight = 28.0f, kRowsY = kTop + 62.0f;

constexpr Style kMedal = {0x1C1917FF, 0x1C1917FF, 0xFFFFFFFF, 0xFFFFFFFF};
constexpr f32 kLetterRise = 0.09f; // the digits of the damage font are higher than its letters, which so sit below the middle
// Dark, for letters and digits with an outline that go from one color to the other downwards, like those of the clock
constexpr u32 kPanel = 0x35322FFF, kRow = 0xFFFFFF14, kRule = 0x868C94FF, kTitle = 0x565C64FF, kDescription = 0xFFFFFFFF;
// The outline of the thin letters is grey, which makes them bolder: a dark one takes most of their brightness
constexpr Style kLabel = {0x5E616400, 0xFFFFFFFF, 0xFFFFFFFF, 0xF6F8FAFF};
constexpr Style kDigits = {0x14181C00, 0xFFFFFFFF, 0xFFFFFFFF, 0xDEE3E7FF};

const wchar_t* const kCategoryNames[attack::kCategories] = {
    L"Time", L"HP Healed", L"Chain Attacks", L"Chain Attack Arts", L"Vision Tags", L"Buffs/Debuffs", L"Chance Arts", L"Topples",
};

// From C to S: iron, bronze, silver and gold
constexpr Style kRankStyles[attack::kRanks] = {
    {0x14100C00, 0xFFFFFFFF, 0xE0DAD0FF, 0x9A9286FF},
    {0x2A140400, 0xFFFFFFFF, 0xFFCFA4FF, 0xCC7238FF},
    {0x1E263600, 0xFFFFFFFF, 0xFFFFFFFF, 0x8FA2C4FF},
    kGold,
};

// In the capitals of the damage numbers. That font has no small letters, and no J, X, Y and Z
void drawLabel(const wchar_t* text, f32 x, f32 y, f32 height, u8 alpha, Align align = Align::Left) {
    wchar_t capitals[32];
    size_t length = 0;
    for (; text[length] != L'\0' && length + 1 < std::size(capitals); length++) {
        capitals[length] = static_cast<wchar_t>(std::towupper(text[length]));
    }
    capitals[length] = L'\0';
    drawText(capitals, x, y - kLetterRise * height, height, kLabel, alpha, align, CUICfManager::getBattleFont01());
}

// It ends at `x`
void drawNumber(u32 value, f32 x, f32 y, u8 alpha) {
    page_drawing::drawNumber(value, x, y, 21.0f, kDigits, alpha, Align::Right, CUICfManager::getBattleFont03());
}

void drawResult(Category category, u32 value, f32 x, f32 y, u8 alpha) {
    if (category != Category::Time) {
        drawNumber(value, x, y, alpha);
        return;
    }
    wchar_t text[16];
    cf::time_attack::writeTime(text, value);
    drawText(text, x, y, 21.0f, kDigits, alpha, Align::Right, CUICfManager::getBattleFont03());
}

void drawRank(Rank rank, f32 x, f32 y, f32 height, u8 alpha) {
    const char* name = attack::getRankName(rank);
    const wchar_t text[] = {static_cast<wchar_t>(name[0]), L'\0'};
    drawText(text, x, y - kLetterRise * height, height, kRankStyles[static_cast<int>(rank)], alpha, Align::Center, CUICfManager::getBattleFont01());
}

} // namespace

CMenuTimeAttack* CMenuTimeAttack::sInstance;

CMenuTimeAttack::CMenuTimeAttack(CScn* scene, Mode mode)
    : mScene(scene), mMode(mode), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel({kWidth, kHeight}, [this](u8 alpha) { drawPage(alpha); }), mLayout(mPanel) {}

CMenuTimeAttack::~CMenuTimeAttack() {}

void CMenuTimeAttack::Init() {
    mPage.begin();
    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout();
    static char title[] = "Time Attack";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();
    mArchives.load(this);
    mScene->addRenderCB(this, 0xd, 0);
}

void CMenuTimeAttack::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mArchives.release();
    sInstance = nullptr;
    mPage.end();
}

bool CMenuTimeAttack::OnFileEvent(CEventFile* event) { return mArchives.attach(event); }

void CMenuTimeAttack::Move() {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    const cf::player_menus::Scope scope;
    if (!mPage.update(mRemoveRequest)) return;

    switch (mState) {
    case STATE_LOADING:
        if (mArchives.isLoaded() && mBgTex.isLoaded() && mTitleAHelp.isInitialized()) {
            mLayout.setSize(mTitleAHelp.mLayout->GetLayoutRect());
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
        if (mTitleAHelp.isIdle() && mAlpha == 0) {
            mRemoveRequest = true;
            if (mMode == Mode::Results) {
                cf::time_attack::finish();
            } else if (mIsStarting && !cf::time_attack::start()) {
                playUISound(5);
            }
        }
        break;
    }
    if (mState != STATE_LOADING) {
        mTitleAHelp.layoutHelpRow(HELP_ROW_DECIDE, mMode == Mode::Entry ? "Start" : "Leave");
    }
    mFrame++;
    mPanel.SetAlpha(static_cast<u8>(mAlpha));
    mBgTex.update();
    mTitleAHelp.updateHelp();
}

void CMenuTimeAttack::handleInput() {
    const u32 pressed = cf::CfGameManager::getCfPadData()->mPad.mPressedButtonFlags;
    const bool isClassic = cf::CfGameManager::isClassicController(-1);
    const auto isPressed = [&](int classic, int core) { return ((pressed >> (isClassic ? classic : core)) & 1) != 0; };
    if (isPressed(PAD_INPUT_CLASSIC_A, PAD_INPUT_CORE_A)) {
        mIsStarting = mMode == Mode::Entry;
        playUISound(3);
        close();
    } else if (isPressed(PAD_INPUT_CLASSIC_B, PAD_INPUT_CORE_B)) {
        playUISound(6);
        close();
    }
}

void CMenuTimeAttack::close() {
    mTitleAHelp.beginClose();
    mState = STATE_CLOSING;
}

void CMenuTimeAttack::cbRenderBefore(CScn*) {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    if (!isMenuEnabled()) return;
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [&] {
        if (mState != STATE_LOADING) drawLayout(&mLayout, &drawInfo, 0, 1);
        mTitleAHelp.drawHelp(&drawInfo);
    });
}

void CMenuTimeAttack::drawPage(u8 alpha) {
    drawPanel(mPictures, kLeft, kTop, kLeftWidth, kHeight, alpha, kPanel);
    drawPanel(mPictures, kRightX, kTop, kRightWidth, kHeight, alpha, kPanel);
    for (int i = 0; i < attack::kCategories; i++) {
        const f32 y = kRowsY + static_cast<f32>(i) * kRowHeight;
        if (i % 2 == 0) drawRect(kRightX, y, kRightWidth, kRowHeight, kRow, alpha);
        drawLabel(kCategoryNames[i], kRightX + 18.0f, y + kRowHeight * 0.5f, 18.0f, alpha);
    }
    mMode == Mode::Entry ? drawEntry(alpha) : drawResults(alpha);
}

// The challenge, and what it takes for each rank
void CMenuTimeAttack::drawEntry(u8 alpha) {
    const attack::Challenge& challenge = cf::time_attack::getChallenge();
    drawTag(mPictures, L"Challenge", kLeft + 10.0f, kTop + 7.0f, 150.0f, alpha, kTitle);
    const f32 name = kTop + 62.0f;
    drawRect(kLeft, name - 18.0f, kLeftWidth, 36.0f, kRow, alpha);
    drawLabel(challenge.name, kLeft + 26.0f, name, 20.0f, alpha);
    drawCursor(mPictures, kLeft - 14.0f, name, mFrame, alpha);

    const f32 right = kLeft + kLeftWidth - 18.0f;
    drawLabel(L"Recommended Level", kLeft + 18.0f, name + 40.0f, 17.0f, alpha);
    drawNumber(static_cast<u32>(challenge.level), right, name + 40.0f, alpha);
    drawLabel(L"Waves", kLeft + 18.0f, name + 66.0f, 17.0f, alpha);
    drawNumber(static_cast<u32>(challenge.waveCount), right, name + 66.0f, alpha);
    drawRect(kLeft + 18.0f, name + 92.0f, kLeftWidth - 36.0f, 2.0f, kRule, alpha);
    drawParagraph(L"Defeat all waves as fast as you can. Good fighting earns points, too.", kLeft + 18.0f, name + 112.0f,
                  kLeftWidth - 36.0f, 15.0f, 21.0f, inColor(kDescription), alpha);
    drawParagraph(L"Levels, items and quests stay as they are now.", kLeft + 18.0f, name + 175.0f, kLeftWidth - 36.0f, 15.0f, 21.0f,
                  inColor(kDescription), alpha);

    drawTag(mPictures, L"Ranks", kRightX + 10.0f, kTop + 7.0f, 150.0f, alpha, kTitle);
    const f32 columns[] = {kRightX + kRightWidth - 180.0f, kRightX + kRightWidth - 100.0f, kRightX + kRightWidth - 20.0f};
    const Rank ranks[] = {Rank::B, Rank::A, Rank::S};
    for (int i = 0; i < 3; i++) drawRank(ranks[i], columns[i] - 14.0f, kTop + 47.0f, 24.0f, alpha);
    for (int row = 0; row < attack::kCategories; row++) {
        const attack::Goal& goal = challenge.goals[static_cast<size_t>(row)];
        const u32 values[] = {goal.b, goal.a, goal.s};
        for (int i = 0; i < 3; i++) {
            drawResult(static_cast<Category>(row), values[i], columns[i], kRowsY + (static_cast<f32>(row) + 0.5f) * kRowHeight, alpha);
        }
    }
}

void CMenuTimeAttack::drawResults(u8 alpha) {
    const attack::Challenge& challenge = cf::time_attack::getChallenge();
    const attack::Result& result = cf::time_attack::getResult();
    const f32 middle = kLeft + kLeftWidth * 0.5f;
    drawTag(mPictures, L"Total Rank", kLeft + 10.0f, kTop + 7.0f, 150.0f, alpha, kTitle);
    drawLabel(challenge.name, middle, kTop + 58.0f, 20.0f, alpha, Align::Center);
    // Like a medal, in the frame of the arts in a battle
    const f32 medal = kTop + 138.0f;
    drawPicture(mPictures("mf15_arts25_effect_kizuna00.tpl"), middle - 43.0f, medal - 43.0f, 86.0f, 86.0f, alpha, kMedal);
    drawPicture(mPictures("mf15_arts20_frm.tpl"), middle - 58.0f, medal - 58.0f, 116.0f, 116.0f, alpha);
    drawRank(attack::getTotalRank(challenge.goals, result), middle, medal - 4.0f, 94.0f, alpha);
    drawRect(kLeft + 18.0f, kTop + 206.0f, kLeftWidth - 36.0f, 2.0f, kRule, alpha);
    const f32 right = kLeft + kLeftWidth - 18.0f;
    drawLabel(L"Clear Time", kLeft + 18.0f, kTop + 232.0f, 18.0f, alpha);
    drawResult(Category::Time, get(result, Category::Time), right, kTop + 232.0f, alpha);
    drawLabel(L"Points", kLeft + 18.0f, kTop + 264.0f, 18.0f, alpha);
    drawNumber(attack::getTotalPoints(challenge.goals, result), right, kTop + 264.0f, alpha);

    drawTag(mPictures, L"Results", kRightX + 10.0f, kTop + 7.0f, 150.0f, alpha, kTitle);
    const f32 values = kRightX + kRightWidth - 150.0f, letters = kRightX + kRightWidth - 104.0f, points = kRightX + kRightWidth - 20.0f;
    drawLabel(L"Rank", letters, kTop + 47.0f, 15.0f, alpha, Align::Center);
    drawLabel(L"Points", points, kTop + 47.0f, 15.0f, alpha, Align::Right);
    for (int row = 0; row < attack::kCategories; row++) {
        const Category category = static_cast<Category>(row);
        const f32 y = kRowsY + (static_cast<f32>(row) + 0.5f) * kRowHeight;
        const Rank rank = attack::getRank(challenge.goals, category, get(result, category));
        drawResult(category, get(result, category), values, y, alpha);
        drawRank(rank, letters, y, 22.0f, alpha);
        drawNumber(attack::getPoints(category, rank), points, y, alpha);
    }
}

CMenuTimeAttack* CMenuTimeAttack::create(CProcess* parent, CScn* scene, Mode mode) {
    if (sInstance != nullptr) return nullptr;
    const cf::player_menus::OwnerScope owner(0);
    sInstance = new (CWorkThreadSystem::getWorkMem()) CMenuTimeAttack(scene, mode);
    sInstance->setTaskOwner(ml::task_owner::get());
    sInstance->Regist(parent, false);
    return sInstance;
}
