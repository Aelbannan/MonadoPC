#include "kyoshin/menu/CMenuKizunagram.hpp"
#include "kyoshin/cf/ExpertMode.hpp" // PC version
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "kyoshin/cf/PlayerTwo.hpp" // PC version
#include "kyoshin/cf/Talks.hpp" // PC version
#include "kyoshin/CUICfManager.hpp"
#include <types.h>
#include "monolib/lib/CLibLayout.hpp"
#include <string.h>
#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/makecrystal/CMenuMakeCrystal.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/core/CPadManager.hpp"
#include "kyoshin/CSysWinBuff.hpp"

#include "kyoshin/cf/CfGameManagerData.hpp"

#include "kyoshin/cf/CfGameFlag.hpp"

#include "kyoshin/cf/CfGameManager.hpp"

#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/menu/CMenuSkipTimer.hpp"

#include "kyoshin/cf/CBattleManager.hpp"

#include "kyoshin/CGimmickGlobal.hpp"

#include "kyoshin/IUICf.hpp"
#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CTTask.hpp"
#include "monolib/work/IWorkEvent.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/lib/CLayoutRegion.hpp"
#include <nw4r/lyt/lyt_layout.h>
#include <nw4r/lyt/lyt_pane.h>
#include <nw4r/math/math_types.h>
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/CActParamAnimGame.hpp"
#include "kyoshin/menu/CMenuArtsSet.hpp"
#include "kyoshin/menu/CMenuCollepedia.hpp"
#include "kyoshin/menu/CMenuEnhancements.hpp" // PC version
#include "kyoshin/menu/CMenuBestiary.hpp" // PC version
#include "kyoshin/menu/CMenuExpertMode.hpp" // PC version
#include "kyoshin/menu/CMenuTimeAttack.hpp" // PC version
#include "kyoshin/menu/CMenuItem.hpp"
#include "kyoshin/menu/CMenuKizunaTalkList.hpp"
#include "kyoshin/menu/CMenuMapSelect.hpp"
#include "kyoshin/menu/CMenuOption.hpp"
#include "kyoshin/menu/CMenuPTState.hpp"
#include "kyoshin/menu/CMenuPassiveSkill.hpp"
#include "kyoshin/menu/CMenuPlayAward.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "kyoshin/menu/CMenuSave.hpp"
#include "kyoshin/menu/CMenuTutorial.hpp"
#include "kyoshin/menu/CMenuTutorialList.hpp"
#include "kyoshin/CSysWinScenarioLog.hpp"
#include "kyoshin/CSystemWindow.hpp"
#include "kyoshin/CQuestWindow.hpp"
#include "kyoshin/cf/TimeAttack.hpp" // PC version

CMainCur::~CMainCur() {}

void CMainCur::initLayout() {
    buildLayout(&mpLayout, mArcResAcc, "mf01_main21_cursor.brlyt");
    bindLayoutAnimTransform(mpLayout, &mpAnimLoop, mArcResAcc, "mf01_main21_cursor_roop.brlan");
    bindLayoutAnimTransform(mpLayout, &mpAnimOn, mArcResAcc, "mf01_main21_cursor_on.brlan");
    mpLayout->UnbindAllAnimation();
    DeactivateTail();
}

// Moves only the pane with the cursor, not the whole layout.
void CMainCur::setRootPaneTranslate(const nw4r::math::VEC3* pos) {
    nw4r::lyt::Pane* pane = mpLayout->GetRootPane()->FindPaneByName("txt_cursor", true);
    if (pane != nullptr) {
        pane->SetTranslate(*pos);
    }
}

CMainMenu::CMainMenu(CScn* scene)
    : mScene(scene),
      mArcFile(nullptr),
      mArcResAcc(nullptr),
      mpLayout(nullptr),
      mAnimIn(nullptr),
      mAnimOut(nullptr),
      mAnimSubIn(nullptr),
      mAnimSubOut(nullptr),
      mMainCur(nullptr),
      mSubCur(nullptr),
      mCursor(MAIN_MENU_ENTRY_PARTY),
      mSubCursor(0),
      mState(MAIN_MENU_STATE_OPEN) {
    mMoveFunc = static_cast<MoveFunc>(&CMainMenu::moveWaitLoad);
}

CMainMenu::~CMainMenu() {}

// PC version
static bool isOtherTalking() { return cf::fights::areSeparate() && cf::talks::countRunning() != 0; }

// PC version: beside the others nothing can take the whole screen while one of them talks or a quest waits to be shown.
static bool isFullScreenBlocked() {
    return isOtherTalking() || (cf::player_menus::isApart() && (hasQuestWindow() || CUICfManager::hasQuestRequest()));
}

// PC version: whether the entry (as in mSubItemLocked) opens beside the others, see isAnyFullScreenOpen.
static bool opensInHalf(int entry) {
    switch (entry) {
    case 0: // items
    case 1: // gem crafting
    case 2: // collectopaedia
    case 3: // arts
    case 4: // skills
    case 5: // quest log
    case 6: // affinity chart
    case 7: // heart-to-hearts
    case 8: // achievements
    case 10: // tutorials
    case 15: // Expert Mode
    case 16: // Bestiary
        return true;
    default:
        return false;
    }
}

CMainMenu* CMainMenu::getInstance() {
    return sInstance;
}

static const char* sArcName = "menu/jp/MainMenu.arc";

void CMainMenu::Init() {
    mArcFile = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), sArcName, this, 0, 0);
}

void CMainMenu::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    closeFileHandle(&mArcFile);
    mMainCur.cleanup();
    mSubCur.cleanup();
    if (mpLayout != nullptr) {
        delete mpLayout;
        mpLayout = nullptr;
    }
    releaseArcResourceAccessor(mArcResAcc);
    mArcResAcc = nullptr;
    mMemRegion.deleteRegion();
    sInstance = nullptr;
}

static const s16 sCursorPosX[] = {-192, -128, -64, 0, 64, 128, 192};

// Show the name and help text of a menu entry (0: none).
void CMainMenu::updateText(int id) {
    if (id > 0) {
        char* name = BdatGetStrByTableKey("MNU_main", "name", id);
        char* help = BdatGetStrByTableKey("MNU_main", "help", id);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", name, nullptr);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", help, nullptr);
    } else {
        LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "", nullptr);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "", nullptr);
    }
}

// Show the text of the selected main entry.
void CMainMenu::updateMainText() {
    updateText(mCursor + 1);
}

// Move the main cursor to the selected entry and show its text.
void CMainMenu::updateMainCursor() {
    nw4r::lyt::Pane* pane = mMainCur.mpLayout->GetRootPane()->FindPaneByName("txt_cursor", true);
    nw4r::math::VEC3 vec; // not set when the pane is missing
    if (pane != nullptr) {
        vec = pane->GetTranslate();
    }
    vec.x = sCursorPosX[mCursor];
    mMainCur.setRootPaneTranslate(&vec);
    updateMainText();
}

// PC version: beside the others only what is for everybody ends it.
bool CMainMenu::isInterrupted() {
    return cf::player_menus::isApart() ? cf::player_menus::isInterrupted()
                                       : (gmGameFlags & (GAME_MASK_BUSY | GAME_FLAG_EVENT)) != 0;
}

// Waits for OnFileEvent.
void CMainMenu::moveWaitLoad() {
    if (mArcFile != nullptr) {
        return;
    }
    mMoveFunc = static_cast<MoveFunc>(&CMainMenu::moveMain);
}

void CMainMenu::moveMain() {
    const cf::player_menus::Scope scope; // PC version
    if (!isMenuEnabled()) {
        return;
    }
    if (cf::player_menus::hasOwnerLeft()) { // PC version
        mRemoveRequest = true;
        return;
    }
    // PC version: what covers the menu of one player does not end it
    const bool isWaiting = cf::player_menus::isWaiting();
    if ((!isWaiting || cf::player_menus::isApart()) && isInterrupted()) {
        mRemoveRequest = true;
        return;
    }
    if (isWaiting) return;
    if (CSysWinScenarioLog::getInstance() != nullptr) return;
    if (CSysWinBuff::getInstance() != nullptr) return;
    if (CMenuPTState::isCreated()) return;
    if (CMenuItem::isCreated()) return;
    if (CMenuQuestLog::isCreated()) return;
    if (CMenuMakeCrystal::isCreated()) return;
    if (CMenuArtsSet::isCreated()) return;
    if (CMenuMapSelect::isCreated()) return;
    if (CMenuCollepedia::isCreated()) return;
    if (CMenuKizunagram::isCreated()) return;
    if (CMenuPassiveSkill::isCreated()) return;
    if (CMenuPlayAward::isCreated()) return;
    if (CMenuExpertMode::isCreated() || CMenuEnhancements::isCreated() || CMenuBestiary::isCreated()) return; // PC version
    if (CMenuKizunaTalkList::isCreated()) return;
    if (CMenuSave::isCreated()) return;
    if (CMenuOption::isCreated()) return;
    if (CMenuSkipTimer::isCreated()) return;
    if (CMenuTutorialList::isCreated()) return;

    updateLocks();

    switch (mState) {
    case MAIN_MENU_STATE_OPEN:
        playUISound(8);
        mState = MAIN_MENU_STATE_IN;
        break;
    case MAIN_MENU_STATE_IN:
        if (advanceAnimTransform(mAnimIn, 1.0f) == 0) {
            break;
        }
        updateMainText();
        mMainCur.SetVisible(1);
        mState = MAIN_MENU_STATE_SELECT;
        break;
    case MAIN_MENU_STATE_SELECT:
        handleInput();
        break;
    case MAIN_MENU_STATE_OUT:
        if (advanceAnimTransform(mAnimOut, 1.0f) == 0) {
            break;
        }
        mRemoveRequest = true;
        mState = MAIN_MENU_STATE_OPEN;
        break;
    case MAIN_MENU_STATE_OPEN_SCREEN:
        if (!isMenuForbidden() && !CMenuTutorial::isCreated()) {
            switch (mCursor) {
            case MAIN_MENU_ENTRY_MAP:
                CUICfManager::createMapSelectMenu();
                break;
            case MAIN_MENU_ENTRY_PARTY:
                CUICfManager::createPTStateMenu();
                break;
            }
        }
        mState = MAIN_MENU_STATE_SELECT;
        break;
    case MAIN_MENU_STATE_SUB_IN:
        stepSubIn();
        break;
    case MAIN_MENU_STATE_SUB_SELECT:
        handleSubInput();
        break;
    case MAIN_MENU_STATE_SUB_OUT:
        if (advanceAnimTransform(mAnimSubOut, 1.0f) == 0) {
            break;
        }
        updateMainText();
        mState = MAIN_MENU_STATE_SELECT;
        break;
    case MAIN_MENU_STATE_OPEN_SUB_SCREEN:
        openSubScreen();
        break;
    }

    animateAddedEntries(); // PC version
    mMainCur.Update();
    mSubCur.Update();
}

bool CMainMenu::OnFileEvent(CEventFile* pEventFile) {
    if (mArcFile == pEventFile->mFileHandle) {
        mMemRegion.createRegion(
            mtl::MemManager::getHandleMEM2(), 0xCC00 + 0x1800, "CMainMenu", 0); // PC version: 0x1800 for addEntries
        CLayoutRegionScope memHost(&mMemRegion);

        u8* fileData = mArcFile->getData();
        mtl::MemManager::setMemInitFlag(false);

        mArcResAcc = CLibLayout::createArcResourceAccessor();
        mArcResAcc->Attach(fileData, "arc");
        buildLayout(&mpLayout, mArcResAcc, "mf01_main00_icon.brlyt");
        bindLayoutAnimTransform(mpLayout, &mAnimIn, mArcResAcc,
                      "mf01_main00_icon_in.brlan");
        bindLayoutAnimTransform(mpLayout, &mAnimOut, mArcResAcc,
                      "mf01_main00_icon_out.brlan");
        bindLayoutAnimTransform(mpLayout, &mAnimSubIn, mArcResAcc,
                      "mf01_main00_icon_sub_in.brlan");
        bindLayoutAnimTransform(mpLayout, &mAnimSubOut, mArcResAcc,
                      "mf01_main00_icon_sub_out.brlan");

        nw4r::lyt::Pane* rootPane = mpLayout->GetRootPane();
        IDeviceFontInfo* fontInfo =
            CDeviceFont::getFontInfo(1);
        ApplyFontToTxtPanes(rootPane, fontInfo->getFont());

        LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "", nullptr);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "", nullptr);

        mpLayout->SetAnimationEnable(mAnimOut, false);
        mpLayout->SetAnimationEnable(mAnimSubIn, false);
        mpLayout->SetAnimationEnable(mAnimSubOut, false);
        mpLayout->SetAnimationEnable(mAnimIn, true);
        mAnimIn->SetFrame(0.0f);
        mpLayout->Animate(0);
        addEntries(); // PC version

        mMainCur = CMainCur(mArcResAcc);
        mMainCur.initLayout();
        mSubCur = CSubCur(mArcResAcc);
        mSubCur.initLayout();

        updateLocks();

        mScene->addRenderCB(this, 0xa, 0);

        mArcFile = nullptr;
        mMemRegion.validateHeap();
        return true;
    }
    return false;
}

void CMainMenu::cbRenderBefore(CScn*) {
    if (CTaskGame::getInstance()->isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING))
        return;
    if (!isMenuEnabled())
        return;
    if (isInterrupted() || cf::player_menus::isWaiting()) // PC version
        return;
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    drawInHalf(cf::player_menus::getHalf(), TALK_SPLIT_SCALE, [&] { // PC version
        drawLayout(mpLayout, &drawInfo, 0, 1);
        mMainCur.DrawLayout(&drawInfo);
        mSubCur.DrawLayout(&drawInfo);
    });
}

ml::task_owner::PerOwner<CMainMenu*> CMainMenu::sInstance;

CMainMenu* CMainMenu::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner; // PC version
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMainMenu* menu = new (CWorkThreadSystem::getWorkMem()) CMainMenu(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}

// Whether the main menu or one of its screens is open.
bool CMainMenu::isOpen() {
    if (isAnyMenuOpen()) {
        return true;
    }
    return sInstance != nullptr;
}

bool CMainMenu::isAnyMenuOpen() { return isAnyPageOpen() || isAnyFullScreenOpen(); }

// PC version: the screens that one player can have beside the others. In a task of a player only theirs, and otherwise
// those of anybody (TaskOwner.hpp).
bool CMainMenu::isAnyPageOpen() {
    if (CMenuQuestLog::isCreated()) return true;
    if (CMenuCollepedia::isCreated()) return true;
    if (CMenuPlayAward::isCreated()) return true;
    if (CMenuExpertMode::isCreated()) return true;
    if (CMenuBestiary::isCreated()) return true;
    if (CMenuKizunaTalkList::isCreated()) return true;
    if (CMenuTutorialList::isCreated()) return true;
    if (CMenuMapSelect::isCreated()) return true;
    if (CMenuKizunagram::isCreated()) return true;
    if (CMenuItem::sInstance.getOfPlayer() != nullptr) return true;
    if (CMenuArtsSet::isCreated()) return true;
    if (CMenuPassiveSkill::isCreated()) return true;
    if (CMenuPTState::isCreated()) return true;
    return CMenuMakeCrystal::isCreated();
}

bool CMainMenu::isAnyFullScreenOpen() {
    if (CMenuItem::isForEverybody()) return true;
    if (CMenuTimeAttack::isCreated()) return true;
    if (CMenuSave::isCreated()) return true;
    if (CMenuOption::isCreated()) return true;
    if (CMenuEnhancements::isCreated()) return true; // PC version
    return CMenuSkipTimer::isCreated();
}

// Whether one of the screens is open or about to open.
bool CMainMenu::isAnyScreenOpen() {
    if (isAnyMenuOpen()) {
        return true;
    }
    CMainMenu* menu = sInstance;
    if (menu == nullptr) {
        return false;
    }
    if (menu->mState == MAIN_MENU_STATE_OPEN_SCREEN) {
        return true;
    }
    return menu->mState == MAIN_MENU_STATE_OPEN_SUB_SCREEN;
}

void CMainMenu::requestClose() {
    mRemoveRequest = true;
}

// Move the sub-cursor to the selected entry of the open page.
void CMainMenu::updateSubCursor() {
    char buf[0x20];
    sprintf(buf, "pic_base%02d_%02d", mCursor + 1, mSubCursor + 1);
    nw4r::lyt::Pane* pane1 =
        mpLayout->GetRootPane()->FindPaneByName(buf, true);
    nw4r::lyt::Pane* pane2 =
        mpLayout->GetRootPane()->FindPaneByName("nul_proportion", true);
    nw4r::math::VEC3 vec = ScalePaneWorldPos(pane1, pane2,
                  mpLayout->GetRootPane());
    mSubCur.setRootPaneTranslate(&vec);
}

static void showSubBasePanes(CMainMenu* menu, bool showItem, bool showArts, bool showRecord, bool showOther, bool showSystem);

// name-guess: the buttons of the controller in use.
static inline void readButtons(CPad* pad, bool& left, bool& right, bool& decide, bool& cancel, bool& openLog) {
    if (cf::CfGameManager::isClassicController(-1)) {
        u32 pressed = pad->mPressedButtonFlags;
        u32 turboPressed = pad->mTurboPressButtonFlags;
        decide = (pressed & PAD_INPUT_FLAG_CLASSIC_A) != 0;
        left = (turboPressed & PAD_INPUT_FLAG_LEFT) != 0;
        cancel = (pressed & (PAD_INPUT_FLAG_CLASSIC_B | PAD_INPUT_FLAG_MINUS)) != 0;
        right = (turboPressed & PAD_INPUT_FLAG_RIGHT) != 0;
        openLog = (pressed & PAD_INPUT_FLAG_CLASSIC_R) != 0;
    } else {
        u32 pressed = pad->mPressedButtonFlags;
        u32 turboPressed = pad->mTurboPressButtonFlags;
        decide = (pressed & PAD_INPUT_FLAG_CORE_A) != 0;
        left = (turboPressed & PAD_INPUT_FLAG_LEFT) != 0;
        cancel = (pressed & (PAD_INPUT_FLAG_CORE_B | PAD_INPUT_FLAG_MINUS)) != 0;
        right = (turboPressed & PAD_INPUT_FLAG_RIGHT) != 0;
        openLog = (pressed & PAD_INPUT_FLAG_FS_Z) != 0;
    }
}

void CMainMenu::handleInput() {
    if (isMenuForbidden()) {
        mpLayout->SetAnimationEnable(mAnimSubIn, false);
        mpLayout->SetAnimationEnable(mAnimSubOut, false);
        mpLayout->SetAnimationEnable(mAnimIn, false);
        mpLayout->SetAnimationEnable(mAnimOut, true);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "", nullptr);
        LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "", nullptr);
        mMainCur.SetVisible(0);
        playUISound(9);
        mState = MAIN_MENU_STATE_OUT;
        return;
    }
    if (CMenuTutorial::isCreated()) {
        return;
    }
    CPad* pad = cf::CfGameManager::getCurrentPad();
    // The other set of buttons is in use while this one is held.
    if (cf::CfGameManager::isClassicController(-1)) {
        if (pad->mHeldButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZL) {
            return;
        }
    } else {
        if (pad->mHeldButtonFlags & PAD_INPUT_FLAG_FS_C) {
            return;
        }
    }

    bool openLog, left, right, decide, cancel;
    readButtons(pad, left, right, decide, cancel, openLog);

    if (left) {
        if (--mCursor < 0) {
            mCursor = MAIN_MENU_ENTRY_SYSTEM;
        }
        updateMainCursor();
        playUISound(0x6a);
        return;
    }
    if (right) {
        if (++mCursor > MAIN_MENU_ENTRY_SYSTEM) {
            mCursor = MAIN_MENU_ENTRY_MAP;
        }
        updateMainCursor();
        playUISound(0x6a);
        return;
    }
    if (decide) {
        s32 sel = mCursor;
        if (mItemLocked[sel] != 0) {
            playUISound(5);
            return;
        }
        // MAP and PARTY open a screen at once, the others their sub menu.
        switch (sel) {
        case MAIN_MENU_ENTRY_MAP:
        case MAIN_MENU_ENTRY_PARTY:
            mMainCur.SetActive();
            mState = MAIN_MENU_STATE_OPEN_SCREEN;
            playUISound(0x6b);
            return;
        case MAIN_MENU_ENTRY_ITEM: {
            showSubBasePanes(this, true, false, false, false, false);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, false);
            mpLayout->SetAnimationEnable(mAnimSubIn, true);
            mAnimSubIn->SetFrame(0.0f);
            mState = MAIN_MENU_STATE_SUB_IN;
            playUISound(0x6c);
            return;
        }
        case MAIN_MENU_ENTRY_ARTS: {
            showSubBasePanes(this, false, true, false, false, false);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, false);
            mpLayout->SetAnimationEnable(mAnimSubIn, true);
            mAnimSubIn->SetFrame(0.0f);
            mState = MAIN_MENU_STATE_SUB_IN;
            playUISound(0x6c);
            return;
        }
        case MAIN_MENU_ENTRY_RECORD: {
            mHasBestiary = cf::bestiary::isEnabled(); // PC version
            showSubBasePanes(this, false, false, true, false, false);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, false);
            mpLayout->SetAnimationEnable(mAnimSubIn, true);
            mAnimSubIn->SetFrame(0.0f);
            mState = MAIN_MENU_STATE_SUB_IN;
            playUISound(0x6c);
            return;
        }
        case MAIN_MENU_ENTRY_OTHER: {
            showSubBasePanes(this, false, false, false, true, false);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, false);
            mpLayout->SetAnimationEnable(mAnimSubIn, true);
            mAnimSubIn->SetFrame(0.0f);
            mState = MAIN_MENU_STATE_SUB_IN;
            playUISound(0x6c);
            return;
        }
        case MAIN_MENU_ENTRY_SYSTEM: {
            mHasExpertMode = cf::expert_mode::isEnabled(); // PC version
            showSubBasePanes(this, false, false, false, false, true);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, false);
            mpLayout->SetAnimationEnable(mAnimSubIn, true);
            mAnimSubIn->SetFrame(0.0f);
            mState = MAIN_MENU_STATE_SUB_IN;
            playUISound(0x6c);
            return;
        }
        default:
            break;
        }
    } else {
        if (cancel) {
            mpLayout->SetAnimationEnable(mAnimSubIn, false);
            mpLayout->SetAnimationEnable(mAnimSubOut, false);
            mpLayout->SetAnimationEnable(mAnimIn, false);
            mpLayout->SetAnimationEnable(mAnimOut, true);
            LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "", nullptr);
            LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "", nullptr);
            mMainCur.SetVisible(0);
            playUISound(9);
            mState = MAIN_MENU_STATE_OUT;
            return;
        }
        if (openLog && !isOtherTalking()) {
            CUIWindowManager::createSysWinScenarioLog();
        }
    }
}

// name-guess: saving is not possible while a gimmick or the game forbids it, while the player is in the air, on a moving
// volume such as a lift or on a floor that hurts, and from late in the story on.
static inline bool isSaveLocked() {
    if (cf::fights::isAnybodyElseInBattle()) return true; // PC version
    if (getGimmickGlobal() != nullptr && (getGimmickGlobal()->mFlags & CGimmickGlobal::FLAG_NO_SAVING)) return true;
    if (gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED) return true;
    cf::CfObjectMove* player = cf::CfGameManager::getPlayer(0);
    if (player != nullptr && cf::CfGameManager::getPlayer(0)->mAnimTarget != nullptr) {
        u32 flags = cf::CfGameManager::getPlayer(0)->mAnimTarget->mMoveFlags;
        if ((flags & cf::CActParamAnimGame::MOVE_ON_VOLUME) ||
            (flags & cf::CActParamAnimGame::MOVE_ON_GROUND) == 0 ||
            (flags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR)) return true;
    }
    return getGameFlag(FLAG_SCENARIO) >= 0x18E;
}

void CMainMenu::stepSubIn() {
    if (advanceAnimTransform(mAnimSubIn, 1.0f) == 0) {
        return;
    }
    mSubCursor = 0;
    int textId = 0;
    switch (mCursor) {
    case MAIN_MENU_ENTRY_ITEM: textId = 0x8; break;
    case MAIN_MENU_ENTRY_ARTS: textId = 0xb; break;
    case MAIN_MENU_ENTRY_RECORD: textId = 0xd; break;
    case MAIN_MENU_ENTRY_OTHER: textId = 0x11; break;
    case MAIN_MENU_ENTRY_SYSTEM: textId = 0x13; break;
    }
    if (textId == 0x13) {
        if (isSaveLocked()) textId = 0x16;
    }
    updateSubCursor();
    updateText(textId);
    mMainCur.SetVisible(0);
    mSubCur.SetVisible(1);
    mState = MAIN_MENU_STATE_SUB_SELECT;
}

static inline void showSubBasePanes(CMainMenu* menu, bool showItem, bool showArts, bool showRecord, bool showOther, bool showSystem) {
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base02_01", true)->SetVisible(showItem);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base02_02", true)->SetVisible(showItem);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base02_03", true)->SetVisible(showItem);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base03_01", true)->SetVisible(showArts);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base03_02", true)->SetVisible(showArts);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base05_01", true)->SetVisible(showRecord);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base05_02", true)->SetVisible(showRecord);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base05_03", true)->SetVisible(showRecord);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base05_04", true)->SetVisible(showRecord);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base06_01", true)->SetVisible(showOther);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base06_02", true)->SetVisible(showOther);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base07_01", true)->SetVisible(showSystem);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base07_02", true)->SetVisible(showSystem);
    menu->mpLayout->GetRootPane()->FindPaneByName("pic_base07_03", true)->SetVisible(showSystem);
}

void CMainMenu::handleSubInput() {
    if (isMenuForbidden()) {
        mpLayout->SetAnimationEnable(mAnimIn, false);
        mpLayout->SetAnimationEnable(mAnimOut, false);
        mpLayout->SetAnimationEnable(mAnimSubIn, false);
        mpLayout->SetAnimationEnable(mAnimSubOut, true);
        mAnimSubOut->SetFrame(0.0f);
        mMainCur.SetVisible(1);
        mSubCur.SetVisible(0);
        playUISound(6);
        mState = MAIN_MENU_STATE_SUB_OUT;
        return;
    }
    if (CMenuTutorial::isCreated()) {
        return;
    }

    CPad* pad = cf::CfGameManager::getCurrentPad();
    // The other set of buttons is in use while this one is held.
    if (cf::CfGameManager::isClassicController(-1)) {
        if (pad->mHeldButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZL) {
            return;
        }
    } else {
        if (pad->mHeldButtonFlags & PAD_INPUT_FLAG_FS_C) {
            return;
        }
    }
    bool openLog, left, right, decide, cancel;
    readButtons(pad, left, right, decide, cancel, openLog);

    if (left) {
        switch (mCursor) {
        case MAIN_MENU_ENTRY_ITEM:
            if (--mSubCursor < 0) mSubCursor = 2;
            break;
        case MAIN_MENU_ENTRY_ARTS:
            if (--mSubCursor < 0) mSubCursor = 1;
            break;
        case MAIN_MENU_ENTRY_RECORD:
            if (--mSubCursor < 0) mSubCursor = getRecordEntryCount() - 1; // PC version
            break;
        case MAIN_MENU_ENTRY_OTHER:
            if (--mSubCursor < 0) mSubCursor = 1;
            break;
        case MAIN_MENU_ENTRY_SYSTEM:
            if (--mSubCursor < 0) mSubCursor = getSystemEntryCount() - 1; // PC version
            break;
        }
        updateSubCursor();
        playUISound(0x6a);
    } else if (right) {
        switch (mCursor) {
        case MAIN_MENU_ENTRY_ITEM:
            if (++mSubCursor > 2) mSubCursor = 0;
            break;
        case MAIN_MENU_ENTRY_ARTS:
            if (++mSubCursor > 1) mSubCursor = 0;
            break;
        case MAIN_MENU_ENTRY_RECORD:
            if (++mSubCursor >= getRecordEntryCount()) mSubCursor = 0; // PC version
            break;
        case MAIN_MENU_ENTRY_OTHER:
            if (++mSubCursor > 1) mSubCursor = 0;
            break;
        case MAIN_MENU_ENTRY_SYSTEM:
            if (++mSubCursor >= getSystemEntryCount()) mSubCursor = 0; // PC version
            break;
        }
        updateSubCursor();
        playUISound(0x6a);
    } else if (decide) {
        // A locked entry only buzzes.
        const int entry = getSubEntry();
        if (mSubItemLocked[entry] != 0) {
            playUISound(5);
            return;
        }
        if (mCursor == MAIN_MENU_ENTRY_SYSTEM && mSubCursor == SYSTEM_ENTRY_SAVE) {
            cf::CfGameManager::setTimeStop(true);
            cf::CfObjectActor* player =
                static_cast<cf::CfObjectActor*>(cf::CfGameManager::getPlayer(0));
            if (player != nullptr && player->mAnimTarget != nullptr) {
                player->setPos(&player->mAnimTarget->mPrevPos);
            }
        }
        playUISound(0x6b);
        mState = MAIN_MENU_STATE_OPEN_SUB_SCREEN;
        mSubCur.SetActive();
    } else if (cancel) {
        mpLayout->SetAnimationEnable(mAnimIn, false);
        mpLayout->SetAnimationEnable(mAnimOut, false);
        mpLayout->SetAnimationEnable(mAnimSubIn, false);
        mpLayout->SetAnimationEnable(mAnimSubOut, true);
        mAnimSubOut->SetFrame(0.0f);
        mMainCur.SetVisible(1);
        mSubCur.SetVisible(0);
        playUISound(6);
        mState = MAIN_MENU_STATE_SUB_OUT;
    } else if (openLog && !isOtherTalking()) {
        CUIWindowManager::createSysWinScenarioLog();
    }

    // The rows of MNU_main with the text of the entry; a locked one has a text of its own.
    int textId = 0;
    switch (mCursor) {
    case MAIN_MENU_ENTRY_ITEM: textId = mSubCursor + 0x8; break;
    case MAIN_MENU_ENTRY_ARTS: textId = mSubCursor + 0xb; break;
    case MAIN_MENU_ENTRY_RECORD:
        if (mSubCursor == RECORD_ENTRY_BESTIARY) { // PC version: the table has no text for it
            LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "Bestiary", nullptr);
            LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "See the spikes and drops of defeated enemies.", nullptr);
            return;
        }
        textId = mSubCursor + 0xd;
        break;
    case MAIN_MENU_ENTRY_OTHER: textId = mSubCursor + 0x11; break;
    case MAIN_MENU_ENTRY_SYSTEM:
        if (mSubCursor == SYSTEM_ENTRY_ENHANCEMENTS) { // PC version: the table has no text for these
            LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "Enhancements", nullptr);
            LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "Change graphics, display and sound settings.", nullptr);
            return;
        }
        if (mSubCursor == SYSTEM_ENTRY_EXPERT_MODE) {
            LayoutSetTextBoxFmtValue(mpLayout, "txt_suject", "Expert Mode", nullptr);
            LayoutSetTextBoxFmtValue(mpLayout, "txt_helpmess", "Lower or raise levels with reserve EXP.", nullptr);
            return;
        }
        textId = mSubCursor + 0x13;
        if (textId == 0x13) {
            if (isSaveLocked()) textId = 0x16;
            if (gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED) textId = 0x17;
        } else if (textId == 0x14 && (gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED)) {
            textId = 0x18;
        }
        break;
    }
    updateText(textId);
}

// Its place in mSubItemLocked.
int CMainMenu::getSubEntry() const {
    switch (mCursor) {
    case MAIN_MENU_ENTRY_ITEM: return mSubCursor;
    case MAIN_MENU_ENTRY_ARTS: return mSubCursor + 3;
    case MAIN_MENU_ENTRY_RECORD: return mSubCursor == RECORD_ENTRY_BESTIARY ? 16 : mSubCursor + 5; // PC version
    case MAIN_MENU_ENTRY_OTHER: return mSubCursor + 9;
    case MAIN_MENU_ENTRY_SYSTEM: return mSubCursor + 0xb;
    default: return 0;
    }
}

void CMainMenu::openSubScreen() {
    // PC version: since the button was pressed
    if (isFullScreenBlocked() && !opensInHalf(getSubEntry())) {
        if (mCursor == MAIN_MENU_ENTRY_SYSTEM && mSubCursor == SYSTEM_ENTRY_SAVE && getMenuDepth() == 0) {
            cf::CfGameManager::setTimeStop(false);
        }
        mState = MAIN_MENU_STATE_SUB_SELECT;
        return;
    }
    if (!isMenuForbidden() && !CMenuTutorial::isCreated()) {
        switch (mCursor) {
        case MAIN_MENU_ENTRY_ITEM:
            switch (mSubCursor) {
            case ITEM_ENTRY_ITEMS: CUICfManager::createItemMenu(); break;
            case ITEM_ENTRY_MAKE_CRYSTAL: CUICfManager::createMakeCrystalMenu(); break;
            case ITEM_ENTRY_COLLEPEDIA: CUICfManager::createCollepediaMenu(); break;
            }
            break;
        case MAIN_MENU_ENTRY_ARTS:
            switch (mSubCursor) {
            case ARTS_ENTRY_ARTS: CUICfManager::createArtsSetMenu(); break;
            case ARTS_ENTRY_PASSIVE_SKILLS: CUICfManager::createPassiveSkillMenu(); break;
            }
            break;
        case MAIN_MENU_ENTRY_RECORD:
            switch (mSubCursor) {
            case RECORD_ENTRY_QUEST_LOG: CUICfManager::createQuestLogMenu(0); break;
            case RECORD_ENTRY_KIZUNAGRAM: CUICfManager::createKizunagramMenu(1); break;
            case RECORD_ENTRY_KIZUNA_TALKS: CUICfManager::createKizunaTalkListMenu(); break;
            case RECORD_ENTRY_PLAY_AWARDS: CUICfManager::createPlayAwardMenu(); break;
            case RECORD_ENTRY_BESTIARY: CUICfManager::createBestiaryMenu(); break; // PC version
            }
            break;
        case MAIN_MENU_ENTRY_OTHER:
            switch (mSubCursor) {
            case OTHER_ENTRY_SKIP_TIMER: CUICfManager::createSkipTimerMenu(); break;
            case OTHER_ENTRY_TUTORIALS: CUICfManager::createTutorialListMenu(0); break;
            }
            break;
        case MAIN_MENU_ENTRY_SYSTEM:
            switch (mSubCursor) {
            case SYSTEM_ENTRY_SAVE: CUICfManager::createSaveMenu(0, 1); break;
            case SYSTEM_ENTRY_LOAD: CUICfManager::createTitleLoadMenu(); break;
            case SYSTEM_ENTRY_OPTIONS: CUICfManager::createOptionMenu(1); break;
            case SYSTEM_ENTRY_ENHANCEMENTS: CUICfManager::createEnhancementsMenu(); break; // PC version
            case SYSTEM_ENTRY_EXPERT_MODE: CUICfManager::createExpertModeMenu(); break; // PC version
            }
            break;
        }
    }
    mState = MAIN_MENU_STATE_SUB_SELECT;
}

// True while the player is dead, in the air, climbing, on a floor that hurts or in battle, or while another window, an
// event or a gimmick forbids the menu. An open menu closes then.
bool CMainMenu::isMenuForbidden() {
    cf::CfObjectActor* player =
        cf::player_two::getMenuUser(); // PC version: the one who opens it
    if (player != nullptr) {
        float hp = player->getHp();
        if (0.0f == hp) return true;
        cf::CActParamAnimGame* anim = player->mAnimTarget;
        if (anim != nullptr) {
            int onGround = (anim->mMoveFlags & cf::CActParamAnimGame::MOVE_ON_GROUND) != 0;
            if (cf::CfGameManager::isSceneStopped()) onGround = 1;
            if ((onGround == 0 && (anim->mMoveFlags & cf::CActParamAnimGame::MOVE_IN_WATER) == 0) ||
                (anim->mClimbFlags & cf::CActParamAnimGame::CLIMB_ACTIVE) != 0 ||
                (anim->mMoveFlags & cf::CActParamAnimGame::MOVE_DAMAGE_FLOOR) != 0) {
                return true;
            }
        }
    }
    if (cf::time_attack::isActive()) return true; // PC version
    // A battle
    if (cf::fights::isOccupied(player)) return true;
    const bool isApart = cf::player_menus::isApart(); // PC version: then it waits instead (player_menus::isWaiting)
    if (!isApart && hasQuestWindow()) return true;
    if (CSystemWindow::getInstance()) return true;
    if (getGimmickGlobal()->mFlags & CGimmickGlobal::FLAG_NO_MENU) return true;
    if (gmTestGameFlags(GAME_FLAG_MAP_JUMP) || gmTestGameFlags(GAME_FLAG_EVENT) ||
        cf::CfGameManager::isEventActive()) {
        return true;
    }
    return !isApart && CUICfManager::hasQuestRequest();
}

// PC version: a fourth and a fifth entry for the page of the system and a fifth one for the records, which the layout does
// not have, from the pictures of the others.
void CMainMenu::addEntries() {
    nw4r::lyt::Pane* root = mpLayout->GetRootPane();
    const auto copy = [](nw4r::lyt::Pane* picture, nw4r::lyt::Pane* place, const char* name) {
        auto* pane = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(picture->GetMaterial()->GetTexture(0));
        pane->SetName(name);
        pane->SetSize(place->GetSize());
        pane->SetTranslate(place->GetTranslate());
        pane->SetScale(place->GetScale());
        pane->SetInfluencedAlpha(true);
        pane->SetLocationAdjust(place->IsLocationAdjust());
        for (u32 i = 0; i < 2; i++) { // for black and white. Else the new ones are brighter than the others
            pane->GetMaterial()->SetTevColor(i, picture->GetMaterial()->GetTevColor(i));
        }
        return pane;
    };
    // The pictures that fit best, and the entry in front of the new ones
    constexpr struct {
        const char *base, *icon, *picture, *lastBase, *lastIcon;
    } kEntries[] = {{"pic_base07_04", "pic_icon07_04", "pic_icon07", "pic_base07_03", "pic_icon07_03"},
                    {"pic_base07_05", "pic_icon07_05", "pic_icon04", "pic_base07_03", "pic_icon07_03"},
                    {"pic_base05_05", "pic_icon05_05", "pic_icon03", "pic_base05_04", "pic_icon05_04"}};
    for (const auto& entry : kEntries) {
        nw4r::lyt::Pane* last = root->FindPaneByName(entry.lastBase, true);
        nw4r::lyt::Pane* base = copy(last, last, entry.base);
        base->AppendChild(copy(root->FindPaneByName(entry.picture, true), root->FindPaneByName(entry.lastIcon, true), entry.icon));
        last->GetParent()->AppendChild(base);
        base->SetVisible(false);
    }
}

// PC version: the new ones move with the animation of the others, and all of them further to the left, as there is no room
// on the right. The game's own go back first, because the animation does not set their places in every frame.
void CMainMenu::animateAddedEntries() {
    struct Page {
        const char* names;
        int gameCount, count; // of entries: those of the game, and all that are there now
        f32& shift;
        nw4r::lyt::Pane* panes[5];
    } pages[] = {{"pic_base07_%02d", 3, getSystemEntryCount(), mSystemShift, {}},
                 {"pic_base05_%02d", 4, getRecordEntryCount(), mRecordShift, {}}};
    const auto shift = [](Page& page, f32 distance) {
        for (int i = 0; i < page.gameCount; i++) {
            nw4r::math::VEC3 position = page.panes[i]->GetTranslate();
            position.x += distance;
            page.panes[i]->SetTranslate(position);
        }
    };
    for (Page& page : pages) {
        for (int i = 0; i < 5; i++) {
            char name[0x20];
            sprintf(name, page.names, i + 1);
            page.panes[i] = mpLayout->GetRootPane()->FindPaneByName(name, true);
        }
        shift(page, page.shift);
    }
    mpLayout->Animate(0);

    for (Page& page : pages) {
        nw4r::lyt::Pane* last = page.panes[page.gameCount - 1];
        const f32 distance = last->GetTranslate().x - page.panes[page.gameCount - 2]->GetTranslate().x;
        page.shift = distance * static_cast<f32>(page.count - page.gameCount);
        for (int i = page.gameCount; i < 5; i++) {
            nw4r::math::VEC3 position = last->GetTranslate();
            position.x += distance * static_cast<f32>(i - page.gameCount + 1) - page.shift;
            page.panes[i]->SetVisible(i < page.count && last->IsVisible());
            page.panes[i]->SetAlpha(last->GetAlpha());
            page.panes[i]->SetTranslate(position);
            page.panes[i]->SetScale(last->GetScale());
        }
        shift(page, -page.shift);
    }
}

// Finds out which entries are locked and shows it in the colour of their icons.
void CMainMenu::updateLocks() {
    const bool isOtherFighting = cf::fights::isAnybodyElseInBattle(); // PC version
    mItemLocked[0] = 0;
    mItemLocked[1] = 0;
    mItemLocked[2] = 0;
    mItemLocked[3] = 0;
    mItemLocked[4] = 0;
    mItemLocked[5] = 0;
    mItemLocked[6] = 0;
    mSubItemLocked[0] = 0;

    // Making crystals needs quest 80 and two characters in the party.
    bool questOpen = getGameFlag(FLAG_QUEST + 80) != QUEST_STATE_FINISHED_A;
    bool locked;
    if (questOpen) {
        locked = true;
    } else {
        updatePartyList(1);
        locked = getPartyCount() < 2;
    }
    mSubItemLocked[1] = locked;

    mSubItemLocked[2] = getGameFlag(FLAG_TUTORIAL_COLLEPEDIA) == 0 ? 1 : 0;
    mSubItemLocked[3] = getGameFlag(FLAG_TUTORIAL_ARTS_SET) == 0 ? 1 : 0;
    mSubItemLocked[4] = getGameFlag(FLAG_TUTORIAL_PASSIVE_SKILL) == 0 ? 1 : 0;
    mSubItemLocked[5] = getGameFlag(FLAG_TUTORIAL_QUEST_LOG) == 0 ? 1 : 0;
    mSubItemLocked[6] = getGameFlag(FLAG_TUTORIAL_KIZUNAGRAM) == 0 ? 1 : 0;
    mSubItemLocked[7] = getGameFlag(FLAG_TUTORIAL_KIZUNA_TALK) == 0 ? 1 : 0;
    mSubItemLocked[8] = 0;
    mSubItemLocked[9] = isOtherFighting;
    mSubItemLocked[10] = 0;

    mSubItemLocked[11] = isSaveLocked();

    mSubItemLocked[12] = (gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED) != 0;
    mSubItemLocked[13] = 0;
    mSubItemLocked[14] = 0; // PC version, like the next ones
    mSubItemLocked[15] = 0;
    mSubItemLocked[16] = 0;

    // PC version: what takes the whole screen has to wait while another player talks
    if (isOtherTalking()) {
        for (int i = 0; i < 17; i++) mSubItemLocked[i] = mSubItemLocked[i] || !opensInHalf(i);
        mItemLocked[MAIN_MENU_ENTRY_SYSTEM] = !cf::expert_mode::isEnabled(); // else it opens nothing now
    }

    for (u8 i = 0; i < 7; i++) {
        char buf[0x20];
        sprintf(buf, "pic_icon%02d", i + 1);
        if (mItemLocked[i] != 0) {
            GXColorS10 color;
            color.a = 0xff;
            color.b = 0x1e;
            color.g = 0x32;
            color.r = 0x3c;
            PaneSetTevColorByName(mpLayout, buf, &color, 1);
        } else {
            GXColorS10 color;
            color.a = 0xff;
            color.b = 0xff;
            color.g = 0xff;
            color.r = 0xff;
            PaneSetTevColorByName(mpLayout, buf, &color, 1);
        }
    }

    const char* names[] = {
        "pic_icon02_01", "pic_icon02_02", "pic_icon02_03", "pic_icon03_01",
        "pic_icon03_02", "pic_icon05_01", "pic_icon05_02", "pic_icon05_03",
        "pic_icon05_04", "pic_icon06_01", "pic_icon06_02", "pic_icon07_01",
        "pic_icon07_02", "pic_icon07_03", "pic_icon07_04", "pic_icon07_05", // PC version: the last two
        "pic_icon05_05", // PC version
    };
    static_assert(ARRAY_SIZE(names) == sizeof(mSubItemLocked));
    for (u8 i = 0; i < ARRAY_SIZE(names); i++) {
        if (mSubItemLocked[i] != 0) {
            GXColorS10 color;
            color.a = 0xff;
            color.b = 0x1e;
            color.g = 0x32;
            color.r = 0x3c;
            PaneSetTevColorByName(mpLayout, names[i], &color, 1);
        } else {
            GXColorS10 color;
            color.a = 0xff;
            color.b = 0xff;
            color.g = 0xff;
            color.r = 0xff;
            PaneSetTevColorByName(mpLayout, names[i], &color, 1);
        }
    }
}
