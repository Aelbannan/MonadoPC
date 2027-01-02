// See CMenuEnhancements.hpp.

#include "kyoshin/menu/CMenuEnhancements.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "monado/profiles.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <algorithm>

namespace settings = monado::shared_settings;

namespace {

using namespace page_drawing;

constexpr f32 kListWidth = 430.0f;
constexpr f32 kRightX = kLeft + kListWidth + kGap;
constexpr f32 kRightWidth = kWidth - kListWidth - kGap;
constexpr f32 kHeaderHeight = 42.0f;
constexpr f32 kRowHeight = 37.0f;
constexpr int kRowsShown = 7;
constexpr f32 kTextHeight = 18.0f, kSmallTextHeight = 16.0f, kLineHeight = 20.0f;
constexpr f32 kValueWidth = 190.0f; // with the arrows

std::wstring toWide(const std::string& text) { return std::wstring(text.begin(), text.end()); } // the texts are ASCII

} // namespace

CMenuEnhancements* CMenuEnhancements::sInstance = nullptr;

CMenuEnhancements::CMenuEnhancements(CScn* scene)
    : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel({kWidth, kHeight}, [this](u8 alpha) { drawPage(alpha); }),
      mLayout(mPanel) {}

CMenuEnhancements::~CMenuEnhancements() {}

void CMenuEnhancements::Init() {
    cf::CfGameManager::setTimeStop(true); // as in the game's own options
    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout(); // another player has the picture already

    static char title[] = "Enhancements";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();

    mArchives.load(this);

    for (const settings::Setting& setting : settings::getAll()) {
        if (!setting.isOfEnhanced || monado::profiles::isEnhanced()) {
            mRows.push_back(&setting);
            settings::getValue(setting); // so that it is there when the page has loaded
        }
    }
    mScene->addRenderCB(this, 0xd, 0);
}

bool CMenuEnhancements::OnFileEvent(CEventFile* event) { return mArchives.attach(event); }

void CMenuEnhancements::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mArchives.release();
    sInstance = nullptr;
    cf::CfGameManager::setTimeStop(false);
}

void CMenuEnhancements::Move() {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;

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
        if (mArchives.isLoaded() && mBgTex.isLoaded() && mTitleAHelp.isInitialized()) {
            mLayout.setSize(mTitleAHelp.mLayout->GetLayoutRect());
            mTitleAHelp.beginOpen();
            mState = STATE_OPENING;
            playUISound(0x6d);
        }
        break;
    case STATE_OPENING:
        mAlpha = std::min(mAlpha + kFadeStep, 255);
        if (mTitleAHelp.isIdle() && mAlpha == 255) {
            mState = STATE_INPUT;
        }
        break;
    case STATE_INPUT:
        handleInput();
        break;
    case STATE_CLOSING:
        mAlpha = std::max(mAlpha - kFadeStep, 0);
        if (mTitleAHelp.isIdle() && mAlpha == 0) {
            mRemoveRequest = true;
        }
        break;
    }
    if (mState != STATE_LOADING) {
        mTitleAHelp.layoutHelpRow(HELP_ROW_DECIDE, "Change");
    }
    mFrame++;
    mPanel.SetAlpha(static_cast<u8>(mAlpha));
    mBgTex.update();
    mTitleAHelp.updateHelp();
}

void CMenuEnhancements::handleInput() {
    const cf::CfPadData* pad = cf::CfGameManager::getCfPadData();
    const u32 turbo = pad->mTurboPressButtonFlags;
    const u32 pressed = pad->mPad.mPressedButtonFlags;
    const bool isClassic = cf::CfGameManager::isClassicController(-1);
    const auto isPressed = [&](int classic, int core) { return ((pressed >> (isClassic ? classic : core)) & 1) != 0; };

    if (isPressed(PAD_INPUT_CLASSIC_B, PAD_INPUT_CORE_B)) {
        mTitleAHelp.beginClose();
        mState = STATE_CLOSING;
        playUISound(6);
    } else if (turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) {
        moveCursor(-1);
        playUISound(1);
    } else if (turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) {
        moveCursor(1);
        playUISound(1);
    } else if (turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) {
        changeValue(-1);
    } else if (isPressed(PAD_INPUT_CLASSIC_A, PAD_INPUT_CORE_A) ||
               (turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
        changeValue(1);
    }
}

void CMenuEnhancements::moveCursor(int step) {
    const int count = static_cast<int>(mRows.size());
    if (count <= 0) {
        return;
    }
    mRow = (mRow + step + count) % count;
    mScroll = std::clamp(mScroll, std::max(0, mRow - (kRowsShown - 1)), mRow);
}

void CMenuEnhancements::changeValue(int direction) {
    const settings::Setting& setting = *mRows[mRow];
    const int value = settings::getValue(setting), next = settings::getNext(setting, value, direction);
    if (next == value) {
        playUISound(5);
        return;
    }
    settings::request(setting, next);
    playUISound(1);
}

std::string CMenuEnhancements::getCursor() const {
    if (mState != STATE_INPUT) {
        return "";
    }
    const settings::Setting& setting = *mRows[mRow];
    return std::string("enhancements/") + setting.key + "/" + settings::format(setting, settings::getValue(setting));
}

void CMenuEnhancements::cbRenderBefore(CScn*) {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    if (!isMenuEnabled()) return;
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    mBgTex.draw(&drawInfo);
    if (mState != STATE_LOADING) {
        drawLayout(&mLayout, &drawInfo, 0, 1);
    }
    mTitleAHelp.drawHelp(&drawInfo);
}

void CMenuEnhancements::drawPage(u8 alpha) {
    drawList(alpha);
    drawHelp(alpha);
}

void CMenuEnhancements::drawList(u8 alpha) {
    drawPanel(mPictures, kLeft, kTop, kListWidth, kHeight, alpha);
    drawTag(mPictures, L"Settings", kLeft + 10.0f, kTop + 7.0f, 140.0f, alpha);
    f32 y = kTop + kHeaderHeight;
    for (int slot = 0; slot < kRowsShown; slot++, y += kRowHeight) {
        if (slot % 2 == 0) {
            drawRect(kLeft, y, kListWidth, kRowHeight, kBelt, alpha);
        }
        const int row = mScroll + slot;
        if (row >= static_cast<int>(mRows.size())) {
            continue;
        }
        const settings::Setting& setting = *mRows[row];
        const int value = settings::getValue(setting);
        const f32 middle = y + kRowHeight * 0.5f, right = kLeft + kListWidth - 14.0f;
        constexpr f32 kArrowWidth = 14.0f, kArrowHeight = 18.0f;
        const f32 nameX = kLeft + 26.0f;
        const f32 maxNameWidth = (right - kValueWidth - 8.0f) - nameX;
        const f32 maxValueWidth = kValueWidth - 2.0f * kArrowWidth - 8.0f;
        drawFittingText(toWide(setting.name).c_str(), nameX, middle, maxNameWidth, kTextHeight, inColor(kText), alpha);
        drawFittingText(toWide(settings::format(setting, value)).c_str(), right - kValueWidth * 0.5f, middle, maxValueWidth,
                        kTextHeight, inColor(value == setting.vanilla ? kText : kBetter), alpha, Align::Center);
        if (row != mRow) {
            continue;
        }
        drawCursor(mPictures, kLeft - 14.0f, middle, mFrame, alpha);
        for (const int direction : {-1, 1}) {
            const f32 x = direction < 0 ? right - kValueWidth : right - kArrowWidth;
            const Part part = direction < 0 ? Part{} : Part{1.0f, 0.0f, 0.0f, 1.0f};
            const bool isPossible = settings::getNext(setting, value, direction) != value;
            drawPicture(mPictures("mf00_cursor09.tpl"), x, middle - kArrowHeight * 0.5f, kArrowWidth, kArrowHeight,
                        static_cast<u8>(isPossible ? alpha : alpha / 4), inColor(kText), part);
        }
    }
    drawScrollbar(kLeft + kListWidth - 5.0f, kTop + kHeaderHeight, static_cast<f32>(kRowsShown) * kRowHeight,
                  mScroll, kRowsShown, static_cast<int>(mRows.size()), alpha);
}

void CMenuEnhancements::drawHelp(u8 alpha) {
    drawPanel(mPictures, kRightX, kTop, kRightWidth, kHeight, alpha);
    drawTag(mPictures, L"About", kRightX + 10.0f, kTop + 7.0f, 110.0f, alpha);
    const settings::Setting& setting = *mRows[mRow];
    const f32 end = drawParagraph(toWide(setting.help).c_str(), kRightX + 16.0f, kTop + kHeaderHeight + 12.0f,
                                  kRightWidth - 32.0f, kSmallTextHeight, kLineHeight, inColor(kText), alpha);
    drawText(toWide("Default: " + settings::format(setting, setting.vanilla)).c_str(), kRightX + 16.0f, end + 8.0f,
             kSmallTextHeight, inColor(kText), alpha);
}

CMenuEnhancements* CMenuEnhancements::create(CProcess* parent, CScn* scene) {
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuEnhancements* menu = new (CWorkThreadSystem::getWorkMem()) CMenuEnhancements(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get()); // the player from whose main menu it opens
    menu->Regist(parent, false);
    return sInstance;
}
