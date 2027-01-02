// See CMenuProfiles.hpp.

#include "kyoshin/menu/CMenuProfiles.hpp"

#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <utility>

namespace profiles = monado::profiles;

namespace {

using namespace page_drawing;

constexpr f32 kListWidth = 290.0f;
constexpr f32 kRightX = kLeft + kListWidth + kGap;
constexpr f32 kRightWidth = kWidth - kListWidth - kGap;
constexpr f32 kHeaderHeight = 42.0f;
constexpr f32 kRowHeight = 37.0f;
constexpr int kRowsShown = 7;
constexpr f32 kTextHeight = 18.0f, kSmallTextHeight = 16.0f, kLineHeight = 20.0f;

std::wstring toWide(const std::string& text) {
    wchar_t wide[64];
    Utf8ToWcsCopyFix(text.c_str(), wide, 64);
    return wide;
}

struct Lines {
    const wchar_t* text[4];
};
constexpr Lines kVanilla = {{L"The original game. Its saves are those of",
                             L"the Wii. Graphics, sound, controls and", L"co-op can still be changed.", L""}};
constexpr Lines kEnhanced = {{L"Appearance, Loadouts, Bestiary, Expert",
                              L"Mode, Time Attack, Battle Swap, Sprint,",
                              L"rebalanced combat & smarter party AI.",
                              L"Saves are not compatible with Vanilla."}};
constexpr Lines kNew = {{L"A profile has three saves of its own.", L"Its mode can never be changed, but a",
                         L"Vanilla profile can be copied to an", L"Enhanced one."}};
constexpr Lines kFailed = {{L"Your older saves could not be copied into", L"a profile. They are unchanged. Make sure",
                            L"that the disk has room and is not write-", L"protected, then start the game again."}};

} // namespace

CMenuProfiles* CMenuProfiles::sInstance = nullptr;
std::string CMenuProfiles::sChoice;

CMenuProfiles::CMenuProfiles(CScn* scene)
    : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel({kWidth, kHeight}, [this](u8 alpha) { drawPage(alpha); }),
      mLayout(mPanel) {}

CMenuProfiles::~CMenuProfiles() {}

void CMenuProfiles::Init() {
    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout();

    static char title[] = "Profiles";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();

    mArchives.load(this);

    refresh();
    const auto current = std::find_if(mProfiles.begin(), mProfiles.end(), [&](const auto& p) { return p.id == mCurrent; });
    mRow = current != mProfiles.end() ? static_cast<int>(current - mProfiles.begin()) : 0;
    refresh();
    mScene->addRenderCB(this, 0xd, 0);
}

bool CMenuProfiles::OnFileEvent(CEventFile* event) { return mArchives.attach(event); }

void CMenuProfiles::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mArchives.release();
    sInstance = nullptr;
}

void CMenuProfiles::Move() {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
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
        mTitleAHelp.layoutHelpRow(HELP_ROW_DECIDE, "Select");
    }
    mFrame++;
    mPanel.SetAlpha(static_cast<u8>(mAlpha));
    mBgTex.update();
    mTitleAHelp.updateHelp();
}

void CMenuProfiles::handleInput() {
    mProfiles = profiles::getAll(); // the F1 menu can change a name
    const cf::CfPadData* pad = cf::CfGameManager::getCfPadData();
    const u32 turbo = pad->mTurboPressButtonFlags;
    const u32 pressed = pad->mPad.mPressedButtonFlags;
    const bool isClassic = cf::CfGameManager::isClassicController(-1);
    const auto isPressed = [&](int classic, int core) { return ((pressed >> (isClassic ? classic : core)) & 1) != 0; };

    if (isPressed(PAD_INPUT_CLASSIC_A, PAD_INPUT_CORE_A)) {
        decide();
    } else if (isPressed(PAD_INPUT_CLASSIC_B, PAD_INPUT_CORE_B)) {
        if (mIsConfirmingDelete) {
            mIsConfirmingDelete = false;
            playUISound(6);
        } else if (mIsChoosing) {
            mIsChoosing = false;
            playUISound(6);
        } else if (mCurrent.empty()) { // the game needs one
            playUISound(5);
        } else {
            leave();
            playUISound(6);
        }
    } else if (turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) {
        moveCursor(-1);
    } else if (turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) {
        moveCursor(1);
    }
}

void CMenuProfiles::refresh() {
    mIsConfirmingDelete = false;
    mProfiles = profiles::getAll();
    const auto current = profiles::getCurrent();
    mCurrent = current ? current->id : "";
    mRow = std::clamp(mRow, 0, static_cast<int>(mProfiles.size()));
    const int maxTop = std::max(0, static_cast<int>(mProfiles.size()) + 1 - kRowsShown);
    mTopRow = std::clamp(mTopRow, std::max(0, mRow - (kRowsShown - 1)), std::min(mRow, maxTop));
    mAction = 0;
    if (isNewRow()) {
        mSaves = 0;
        mActions = profiles::hasImportFailed() ? std::vector<Action>{}
                                               : std::vector<Action>{Action::CreateVanilla, Action::CreateEnhanced};
    } else {
        const profiles::Profile& profile = mProfiles[mRow];
        mSaves = profiles::countSaves(profile.id);
        mActions = {Action::Use};
        if (profile.mode == profiles::Mode::Vanilla) {
            mActions.push_back(Action::Copy);
        }
        if (profile.id != mCurrent && mProfiles.size() > 1) {
            mActions.push_back(Action::Delete);
        }
    }
}

void CMenuProfiles::moveCursor(int step) {
    if (mIsConfirmingDelete) {
        mConfirmDelete = !mConfirmDelete;
    } else if (mIsChoosing) {
        if (mActions.size() < 2) {
            return;
        }
        const int count = static_cast<int>(mActions.size());
        mAction = (mAction + step + count) % count;
    } else {
        if (mProfiles.empty()) {
            return;
        }
        const int count = static_cast<int>(mProfiles.size()) + 1;
        mRow = (mRow + step + count) % count;
        refresh();
    }
    mMessage = nullptr;
    playUISound(1);
}

void CMenuProfiles::decide() {
    if (mIsConfirmingDelete) {
        if (!mConfirmDelete) {
            mIsConfirmingDelete = false;
            playUISound(6);
            return;
        }
        mIsConfirmingDelete = false;
        if (!profiles::remove(mProfiles[mRow].id)) {
            mMessage = L"It could not be deleted.";
            mIsError = true;
            playUISound(5);
            return;
        }
        playUISound(3);
        mIsChoosing = false;
        mIsError = false;
        mMessage = L"The profile was deleted.";
        refresh();
        return;
    }
    if (mActions.empty()) {
        playUISound(5);
    } else if (mIsChoosing) {
        run(mActions[mAction]);
    } else {
        mIsChoosing = true;
        mMessage = nullptr;
        playUISound(4);
    }
}

void CMenuProfiles::run(Action action) {
    if (action == Action::Use) {
        if (mProfiles[mRow].id != mCurrent) {
            sChoice = mProfiles[mRow].id;
        }
        playUISound(4);
        leave();
        return;
    }
    if (action == Action::Delete) {
        mIsConfirmingDelete = true;
        mConfirmDelete = false;
        mMessage = nullptr;
        playUISound(4);
        return;
    }
    const bool isCopy = action == Action::Copy;
    const std::optional<profiles::Profile> made =
        isCopy ? profiles::copyToEnhanced(mProfiles[mRow].id)
               : profiles::create(action == Action::CreateEnhanced ? profiles::Mode::Enhanced : profiles::Mode::Vanilla);
    if (!made) {
        mMessage = isCopy ? L"It could not be copied." : L"It could not be made.";
        mIsError = true;
        playUISound(5);
        return;
    }
    playUISound(3);
    mIsError = false;
    mMessage = isCopy ? L"This is the copy." : L"This is the new profile.";
    mRow = static_cast<int>(mProfiles.size()); // where refresh() finds it: the last one
    refresh();
}

void CMenuProfiles::leave() {
    mTitleAHelp.beginClose();
    mState = STATE_CLOSING;
}

std::string CMenuProfiles::takeChoice() { return std::exchange(sChoice, {}); }

std::string CMenuProfiles::getCursor() const {
    if (mState != STATE_INPUT) {
        return "";
    }
    std::string cursor = "profiles/" + (isNewRow() ? std::string("new") : mProfiles[mRow].id);
    if (mIsConfirmingDelete) {
        cursor += mConfirmDelete ? "/delete/confirm" : "/delete/cancel";
    } else if (mIsChoosing) {
        constexpr const char* kNames[] = {"use", "copy", "delete", "vanilla", "enhanced"};
        cursor += std::string("/") + kNames[static_cast<int>(mActions[mAction])];
    }
    return cursor;
}

void CMenuProfiles::cbRenderBefore(CScn*) {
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

void CMenuProfiles::drawPage(u8 alpha) {
    drawList(alpha);
    drawDetails(alpha);
}

void CMenuProfiles::drawList(u8 alpha) {
    drawPanel(mPictures, kLeft, kTop, kListWidth, kHeight, alpha);
    drawTag(mPictures, L"Profiles", kLeft + 10.0f, kTop + 7.0f, 140.0f, alpha);
    const int rows = static_cast<int>(mProfiles.size()) + 1;
    f32 y = kTop + kHeaderHeight;
    for (int i = 0; i < kRowsShown; i++, y += kRowHeight) {
        if (i % 2 == 0) {
            drawRect(kLeft, y, kListWidth, kRowHeight, kBelt, alpha);
        }
        const int row = mTopRow + i;
        if (row >= rows) {
            continue;
        }
        const f32 middle = y + kRowHeight * 0.5f, right = kLeft + kListWidth - 14.0f;
        if (row == rows - 1) {
            drawText(L"New Profile", kLeft + 26.0f, middle, kTextHeight, inColor(kText), alpha);
        } else {
            const profiles::Profile& profile = mProfiles[row];
            const bool isCurrent = profile.id == mCurrent;
            const f32 nameX = kLeft + 26.0f;
            const f32 maxNameWidth =
                (isCurrent ? right - getTextWidth(L"In use", kSmallTextHeight) - 8.0f : right) - nameX;
            drawFittingText(toWide(profile.name).c_str(), nameX, middle, maxNameWidth, kTextHeight,
                            inColor(isCurrent ? kBetter : kText), alpha);
            if (isCurrent) {
                drawText(L"In use", right, middle, kSmallTextHeight, inColor(kBetter), alpha, Align::Right);
            }
        }
        if (row == mRow) {
            drawCursor(mPictures, kLeft - 14.0f, middle, mFrame, static_cast<u8>(mIsChoosing ? alpha / 3 : alpha));
        }
    }
    drawScrollbar(kLeft + kListWidth - 5.0f, kTop + kHeaderHeight, static_cast<f32>(kRowsShown) * kRowHeight,
                  mTopRow, kRowsShown, rows, alpha);
}

void CMenuProfiles::drawDetails(u8 alpha) {
    drawPanel(mPictures, kRightX, kTop, kRightWidth, kHeight, alpha);
    const bool isEnhanced = !isNewRow() && mProfiles[mRow].mode == profiles::Mode::Enhanced;
    drawTag(mPictures, isNewRow() ? L"New Profile" : isEnhanced ? L"Enhanced" : L"Vanilla", kRightX + 10.0f, kTop + 7.0f,
            150.0f, alpha);

    const Action hovered = mIsChoosing ? mActions[mAction] : Action::Use;
    const bool showsEnhanced = isEnhanced || hovered == Action::Copy || hovered == Action::CreateEnhanced;
    const Lines& lines = isNewRow() && profiles::hasImportFailed() ? kFailed
                         : showsEnhanced                          ? kEnhanced
                         : isNewRow() && !mIsChoosing             ? kNew
                                                                  : kVanilla;
    f32 y = kTop + kHeaderHeight + 12.0f;
    for (const wchar_t* line : lines.text) {
        drawText(line, kRightX + 18.0f, y, kSmallTextHeight, inColor(kText), alpha);
        y += kLineHeight;
    }

    y += 10.0f;
    if (!isNewRow()) {
        drawRect(kRightX + 14.0f, y - 14.0f, kRightWidth - 28.0f, 2.0f, kLine, alpha);
        drawText(L"Saves", kRightX + 18.0f, y + 2.0f, kTextHeight, inColor(kText), alpha);
        drawNumber(static_cast<u32>(mSaves), kRightX + kRightWidth - 20.0f, y + 2.0f, kTextHeight, inColor(kText), alpha,
                   Align::Right);
    }
    if (mIsConfirmingDelete) {
        drawText(L"Delete this profile and its saves?", kRightX + 18.0f, y + 26.0f, kSmallTextHeight, inColor(kWorse), alpha);
        static const wchar_t* const kConfirmLabels[] = {L"Cancel", L"Delete Profile"};
        y = kTop + kHeight - 14.0f - kRowHeight * 2.0f;
        for (int i = 0; i < 2; i++, y += kRowHeight) {
            if (i % 2 == 0) {
                drawRect(kRightX, y, kRightWidth, kRowHeight, kBelt, alpha);
            }
            const f32 middle = y + kRowHeight * 0.5f;
            drawText(kConfirmLabels[i], kRightX + 30.0f, middle, kTextHeight, inColor(i == 1 ? kWorse : kText), alpha);
            if ((mConfirmDelete ? 1 : 0) == i) {
                drawCursor(mPictures, kRightX - 10.0f, middle, mFrame, alpha);
            }
        }
        return;
    }
    if (mMessage != nullptr) {
        drawText(mMessage, kRightX + 18.0f, y + 26.0f, kSmallTextHeight, inColor(mIsError ? kWorse : kBetter), alpha);
    }

    static const wchar_t* const kLabels[] = {L"Use This Profile", L"Copy to Enhanced", L"Delete Profile",
                                             L"Create Vanilla Profile", L"Create Enhanced Profile"};
    y = kTop + kHeight - 14.0f - kRowHeight * static_cast<f32>(mActions.size());
    for (int i = 0; i < static_cast<int>(mActions.size()); i++, y += kRowHeight) {
        const u8 rowAlpha = static_cast<u8>(mIsChoosing ? alpha : alpha / 2);
        if (i % 2 == 0) {
            drawRect(kRightX, y, kRightWidth, kRowHeight, kBelt, rowAlpha);
        }
        const f32 middle = y + kRowHeight * 0.5f;
        const u32 labelColor = mActions[i] == Action::Delete ? kWorse : kText;
        drawText(kLabels[static_cast<int>(mActions[i])], kRightX + 30.0f, middle, kTextHeight, inColor(labelColor), rowAlpha);
        if (mIsChoosing && i == mAction) {
            drawCursor(mPictures, kRightX - 10.0f, middle, mFrame, alpha);
        }
    }
}

CMenuProfiles* CMenuProfiles::create(CProcess* parent, CScn* scene) {
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuProfiles* menu = new (CWorkThreadSystem::getWorkMem()) CMenuProfiles(scene);
    sInstance = menu;
    sChoice.clear();
    menu->Regist(parent, false);
    return sInstance;
}
