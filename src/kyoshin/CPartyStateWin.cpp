#ifdef __MWERKS__
#include "monolib.mch"
#else
#include "monolib.pch++" // the source of the precompiled header
#endif
#include "monolib/scn/CScnNw4r.hpp"
#include "kyoshin/CTaskGameEff.hpp"
#include "kyoshin/CPartyStateWin.hpp"
#include "monado/profiles.hpp"
#include "kyoshin/cf/PartyChanges.hpp" // PC version
#include "kyoshin/CPartyMemBudget.hpp"

#include "kyoshin/CTitleAHelp.hpp"
#include <revolution/GX.h>
#include "monolib/util/MemManager.hpp"
#include "monolib/core/CTaskManager.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/CModelDisp.hpp"
#include "kyoshin/CPartyState.hpp"
#include "kyoshin/CEquipChange.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/core/CViewFrame.hpp"
#include "monolib/core/CView.hpp"
#include "monolib/core/CPadManager.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/core/CProc.hpp"
#include <nw4r/lyt/lyt_drawInfo.h>
#include "kyoshin/CfEnumListHolder.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfObjEnumList.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "monolib/scn/CScnVirtualLight.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/CUIBattleManager.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/PlayerMenus.hpp" // PC version
#include "kyoshin/cf/Players.hpp" // PC version

CPartyStateWin::CPartyStateWin(CMenuPTState* menu, CScn* menuScene)
    : mMenu(menu), mMenuScene(menuScene), mScene(nullptr), mView(nullptr), mTitleHelp(nullptr, 0), mModelDisp(nullptr),
      mModelDispEquip(nullptr, 0), mSysWin(0) {
    mState = PARTY_STATE_LOADING;
    mClosed = false;
    mInputTimer = 0.0f;
}

CPartyStateWin::~CPartyStateWin() {}

void CPartyStateWin::Init() {
    mView = CTaskGame::getInstance()->getThread()->pssCreateView("CPartyStateWin", CTaskGame::getInstance()->getView(), 0);

    CView* mainView = cf::CfGameManager::getMainView();
    ml::CRect16 rect = mainView->getRect();
    mView->setRect(rect);

    mView->setClearColor(ml::CCol4(0.0f, 0.0f, 0.0f, 0.0f));
    mView->setColorClear(false);

    CPartyMemBudget mem;
    ScnInitParam param(mMenuScene, 0.0f, 0x20, 0x20, 0x10);
    mtl::ALLOC_HANDLE handle = mem.pickHandle(0x90000);

    mScene = CScnNw4r::create(CTaskManager::GetRootProcScn(), "CPartyStateScn", 0x90000,
                              handle, &param);
    mScene->setView(mView, 0);
#ifdef TARGET_PC
    // Without it, the parts of the characters are missing until their pipelines are done
    getScnG3dRoot(mScene)->SetScnRootFlag(nw4r::g3d::ScnRoot::SCNROOTFLAG_BLOCKING_DRAWS, 1);
#endif
    CTaskGameEff::registerScene(mScene);
    mScene->getVirtualLight()->initLights2();
    mtl::MemManager::setOptimalAlloc(true);

    mTitleHelp = CTitleAHelp(BdatGetStrByTableKey("MNU_party", "name", 1), 0x10);
    mTitleHelp.load();

    mModelDisp = CModelDisp(mScene);
    mModelDisp.init();

    mPartyState = CPartyState();
    mPartyState.loadLayoutArc();

    mModelDispEquip = CModelDispEquip(mScene, 0);
    mModelDispEquip.InitCamera();

    mEquipChange = CEquipChange();
    mEquipChange.LoadFiles();

    mSysWin = CSysWin(CSysWin::SYS_WIN_KIND_CLOSE_SINGLE);

    CSysWin* sysWin = &mSysWin;
    sysWin->loadSystemArc();

    if (monado::profiles::isEnhanced()) {
        mLoadoutWin.load();
        mGambitWin.load();
    }

    mScene->addRenderCB(this, 0xd, 0);
}

void CPartyStateWin::Term() {
    CDeviceVI::waitForDrawDone();
    mtl::MemManager::setOptimalAlloc(false);
    CTaskGameEff::unregisterScene(mScene);
    CScn* scene = mScene;
    if (scene != nullptr) {
        scene->removeRenderCB(this);
    }
    mTitleHelp.teardown();
    mModelDisp.teardown();
    mPartyState.term();
    mModelDispEquip.Teardown();
    mEquipChange.UnloadFiles();
    mSysWin.termLayout();
    mLoadoutWin.teardown();
    mGambitWin.commit();
    mGambitWin.teardown();
    CScn* scene2 = mScene;
    if (scene2 != nullptr) {
        mScene->mStopped = 1;
        mScene->SetRemove();
        mScene = nullptr;
    }
    CView* view = mView;
    if (view != nullptr) {
        WORK_ID wid = view->mWorkID;
        CTaskGame* game = CTaskGame::getInstance();
        game->mThread->pssDetachView(wid);
        mView->wkSetEvent(CWorkThread::EVT_EXIT);
        mView = nullptr;
    }
}

// PC version
void CPartyStateWin::updatePlace() {
    if (mScene == nullptr) return;
    mScene->mHalf = cf::player_menus::getHalf();
    mScene->mHalfScale = getHalfScale(SHOP_SPLIT_SCALE);
    mScene->setDrawEnabled(!cf::player_menus::isWaiting());
}

void CPartyStateWin::finishChanges() {
    mGambitWin.commit();
    if (mState == PARTY_STATE_EQUIP_CHANGED) {
        reloadFieldMember();
    }
    RefreshBattleUI();
}

// Beside another player that is the one who reads.
bool CPartyStateWin::isOwnerReady() {
    const int slot = cf::player_menus::isApart() ? cf::players::getSlot(cf::player_menus::getOwner()) : 0;
    return slot < 0 || cf::CfGameManager::isPlayerReadyForEvent(slot, true);
}

void CPartyStateWin::Update() {
    if (!cf::fights::areSeparate() || mEquipChange.followChanges()) { // PC version
        updateState();
    }
    mTitleHelp.updateHelp();
    mModelDisp.update();
    mPartyState.advancePanel();
    mModelDispEquip.Update();
    if (mState != PARTY_STATE_VIEW) {
        mEquipChange.Update();
    }
    mSysWin.dispatchPhase();
    mLoadoutWin.update();
    mGambitWin.update();
    if (mLoadoutWin.isLoaded() != mHasLoadouts || mGambitWin.isLoaded() != mHasGambits) { // the page does not wait for them
        mHasLoadouts = mLoadoutWin.isLoaded();
        mHasGambits = mGambitWin.isLoaded();
        if ((mState == PARTY_STATE_PARTY_IN || mState == PARTY_STATE_PARTY) && !mLoadoutWin.isOpen() &&
            !mGambitWin.isOpen()) {
            RefreshTitleHelp();
        }
    }
    if (mView != nullptr) {
        mView->setRect(ml::CRect16(ml::CPnt16(0, 0), gmCurrentView->mRectData.mViewSize));
    }
}

// PC version: was in Update
void CPartyStateWin::updateState() {
    switch (mState) {
    case PARTY_STATE_LOADING: StateLoading(); break;
    case PARTY_STATE_PARTY_IN: StatePartyIn(); break;
    case PARTY_STATE_PARTY: StateParty(); break;
    case PARTY_STATE_PARTY_OUT: StatePartyOut(); break;
    case PARTY_STATE_PARTY_TO_EQUIP: StatePartyToEquip(); break;
    case PARTY_STATE_EQUIP_OPEN:
        mTitleHelp.reopenFromClose();
        mEquipChange.Open();
        mState = PARTY_STATE_EQUIP_IN;
        break;
    case PARTY_STATE_EQUIP_IN: StateEquipIn(); break;
    case PARTY_STATE_EQUIP: StateEquip(); break;
    case PARTY_STATE_EQUIP_TO_PARTY: StateEquipToParty(); break;
    case PARTY_STATE_PARTY_REOPEN: StatePartyReopen(); break;
    case PARTY_STATE_NEXT_MEMBER: StateNextMember(); break;
    case PARTY_STATE_PREV_MEMBER: StatePrevMember(); break;
    case PARTY_STATE_EQUIP_CHANGED: StateEquipChanged(); break;
    case PARTY_STATE_MESSAGE_IN:
        if (mSysWin.isIdle()) {
            mState = PARTY_STATE_MESSAGE;
        }
        break;
    case PARTY_STATE_MESSAGE: StateMessage(); break;
    case PARTY_STATE_MESSAGE_OUT:
        if (mSysWin.isIdle()) {
            mState = PARTY_STATE_EQUIP;
        }
        break;
    case PARTY_STATE_EQUIP_TO_VIEW: StateEquipToView(); break;
    case PARTY_STATE_VIEW_IN:
        if (mModelDispEquip.IsFadeDone()) {
            mState = PARTY_STATE_VIEW;
        }
        break;
    case PARTY_STATE_VIEW: StateView(); break;
    case PARTY_STATE_VIEW_TO_EQUIP: StateViewToEquip(); break;
    case PARTY_STATE_EQUIP_MODEL_IN: StateEquipModelIn(); break;
    }
}

bool CPartyStateWin::IsClosed() { return mClosed; }

// name-guess: the battle UI is built again when the members were swapped.
void CPartyStateWin::RefreshBattleUI() {
    if (mPartyState.isPartyChanged()) {
        CUIBattleManager::releaseAll();
    }
}

// Whether the menu has to stay open.
bool CPartyStateWin::IsBusy() {
    if (mState == PARTY_STATE_EQUIP_CHANGED) {
        return true;
    }
    if (!isOwnerReady()) { // PC version
        return true;
    }
    if (mSysWin.isOpened()) {
        return true;
    }
    if (mLoadoutWin.isOpen() || mGambitWin.isOpen()) {
        return true;
    }
    return mEquipChange.IsBusy();
}

void CPartyStateWin::StateLoading() {
    if (mTitleHelp.isInitialized() &&
        mPartyState.isLoaded()) {
        mTitleHelp.beginOpen();
        mPartyState.open();
        mModelDisp.startFadeIn();
        mState = PARTY_STATE_PARTY_IN;
        RefreshTitleHelp();
        playUISound(0x6D);
    }
}

void CPartyStateWin::StatePartyIn() {
    if (mTitleHelp.isIdle() &&
        mPartyState.isPartyIdle() &&
        mModelDisp.isFadeDone()) {
        mState = PARTY_STATE_PARTY;
    }
}

// A opens the equipment of a member, or swaps it with the highlighted one. Y highlights a member, B goes back.
void CPartyStateWin::StateParty() {
    cf::CfPadData* cfPad = cf::CfGameManager::getCfPadData();
    if (mLoadoutWin.isOpen()) {
        CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
        CLoadoutWin::InputResult res = mLoadoutWin.handleInput(cfPad);
        if (res == CLoadoutWin::INPUT_CLOSED) {
            mTitleHelp.clearCustomHelp();
            mTitleHelp.setNameText(BdatGetStrByTableKey("MNU_party", "name", 1));
            RefreshTitleHelp();
        } else if (res == CLoadoutWin::INPUT_APPLIED || res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
            const u8 savedIdx = mPartyState.getPartySelectIndex();
            mPartyState.refreshMembers();
            mPartyState.refreshPanel();
            mPartyState.mPartySelectIndex = savedIdx;
            mPartyState.refreshCursor();
            if (res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
                mModelDisp.teardown();
                mModelDisp.refreshModels();
            }
        }
        return;
    }
    if (mGambitWin.isOpen()) {
        if (mGambitWin.handleInput(cfPad) == CGambitWin::INPUT_CLOSED) {
            mTitleHelp.setNameText(BdatGetStrByTableKey("MNU_party", "name", 1));
            RefreshTitleHelp();
        } else {
            mGambitWin.applyHelpBar(mTitleHelp);
        }
        return;
    }
    bool up, down, left, right;
    u32 a, b, y, loadoutsBtn, gambitsBtn;
    if (cf::CfGameManager::isClassicController(-1)) {
        up = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_UP | PAD_INPUT_FLAG_UP)) != 0;
        down = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_DOWN | PAD_INPUT_FLAG_DOWN)) != 0;
        left = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_LEFT | PAD_INPUT_FLAG_LEFT)) != 0;
        right = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_RIGHT | PAD_INPUT_FLAG_RIGHT)) != 0;
        a = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_CLASSIC_A) & 1;
        b = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_CLASSIC_B) & 1;
        y = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_CLASSIC_Y) & 1;
        loadoutsBtn = (cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZL) != 0;
        gambitsBtn = (cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZR) != 0;
    } else {
        up = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_UP | PAD_INPUT_FLAG_UP)) != 0;
        down = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_DOWN | PAD_INPUT_FLAG_DOWN)) != 0;
        left = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_LEFT | PAD_INPUT_FLAG_LEFT)) != 0;
        right = (cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LSTICK_RIGHT | PAD_INPUT_FLAG_RIGHT)) != 0;
        a = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_CORE_A) & 1;
        b = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_CORE_B) & 1;
        y = (cfPad->mPad.mPressedButtonFlags >> PAD_INPUT_FS_C) & 1;
        loadoutsBtn = (cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_PLUS) != 0;
        gambitsBtn = (cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_2) != 0;
    }
    if (loadoutsBtn && monado::profiles::isEnhanced() && mLoadoutWin.isLoaded() && !mPartyState.isMemberPicked()) {
        u16 pcId = getPartyPcId(mPartyState.getPartySelectIndex());
        mTitleHelp.setCautionVisible(false);
        mTitleHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Character)));
        CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
        mLoadoutWin.open(pcId, monado::loadouts::Category::Character);
        return;
    }
    if (gambitsBtn && monado::profiles::isEnhanced() && mGambitWin.isLoaded() && !mPartyState.isMemberPicked()) {
        mTitleHelp.setCautionVisible(false);
        mTitleHelp.setNameText(const_cast<char*>(CGambitWin::getTitle()));
        mGambitWin.open(getPartyPcId(mPartyState.getPartySelectIndex()));
        mGambitWin.applyHelpBar(mTitleHelp);
        return;
    }
    if (cf::fights::areSeparate()) { // PC version: beside another player this can change at any time
        if (mPartyState.isMemberPicked() && !cf::party_changes::canMove(mPartyState.getPickedIndex())) {
            mPartyState.dropMember();
            RefreshTitleHelp();
            return; // the button was for the swap
        }
        RefreshTitleHelp();
    }
    if (a) {
        mPartyState.decideMember();
        RefreshTitleHelp();
        if (mPartyState.isEquipRequested()) {
            mTitleHelp.clearCustomHelp(); // the equipment has other buttons
            updatePartyList(0);
            mTitleHelp.markReplayClose();
            mPartyState.startClose();
            mModelDisp.startFadeOut();
            mState = PARTY_STATE_PARTY_TO_EQUIP;
        }
    } else if (b) {
        if (mPartyState.isMemberPicked()) {
            mPartyState.dropMember();
            RefreshTitleHelp();
        } else if (isOwnerReady()) { // PC version
            mTitleHelp.beginClose();
            mPartyState.startClose();
            mModelDisp.startFadeOut();
            mState = PARTY_STATE_PARTY_OUT;
        }
    } else if (up) {
        mPartyState.moveUp();
        RefreshTitleHelp();
    } else if (down) {
        mPartyState.moveDown();
        RefreshTitleHelp();
    } else if (left) {
        mPartyState.moveLeft();
        RefreshTitleHelp();
    } else if (right) {
        mPartyState.moveRight();
        RefreshTitleHelp();
    } else if (y) {
        u32 isLocked = getGameFlag(FLAG_TUTORIAL_PARTY) == 0;
        if (isLocked || getPartyCount() <= 1) {
        } else {
            mPartyState.pickMember();
            RefreshTitleHelp();
        }
    }
}

void CPartyStateWin::StatePartyOut() {
    if (mTitleHelp.isIdle() &&
        mPartyState.isPartyIdle() &&
        mModelDisp.isFadeDone()) {
        if (!mClosed) {
            if (mPartyState.isPartyChanged()) {
                CUIBattleManager::releaseAll();
            }
            mClosed = true;
        }
    }
}

// The equipment screen follows the party screen.
void CPartyStateWin::StatePartyToEquip() {
    if (mTitleHelp.isIdle() &&
        mPartyState.isPartyIdle() &&
        mModelDisp.isFadeDone() &&
        mEquipChange.IsReady() &&
        mSysWin.isReady()) {
        mModelDisp.teardown();
        char* name =
            BdatGetStrByTableKey("MNU_item", "name", 0x6b);
        mTitleHelp.setNameText(name);
        mModelDispEquip.SetMember((u8)mPartyState.getPartySelectIndex());
        u32 member = mModelDispEquip.GetMember();
        mEquipChange.ShowMember((u8)member);
        RefreshEquipTitleHelp();
        mState = PARTY_STATE_EQUIP_OPEN;
    }
}

void CPartyStateWin::StateEquipIn() {
    if (mTitleHelp.isIdle() && mEquipChange.IsIdle())
        mState = PARTY_STATE_EQUIP;
}

// Shoulder buttons change the character (on the Wii Remote with a direction while the button is held).
void CPartyStateWin::StateEquip() {
    mInputTimer += 1.0f;
    if (mInputTimer > 10.0f) {
        mInputTimer = 10.0f;
    }
    if (!mEquipChange.IsIdle()) {
        return;
    }
    cf::CfPadData* cfPad = cf::CfGameManager::getCfPadData();
    if (mLoadoutWin.isOpen()) {
        CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
        CLoadoutWin::InputResult res = mLoadoutWin.handleInput(cfPad);
        if (res == CLoadoutWin::INPUT_CLOSED) {
            mTitleHelp.setNameText(BdatGetStrByTableKey("MNU_item", "name", 0x6b));
            // Now, as after a change of the equipment the character loads first
            RefreshEquipTitleHelp();
        } else if (res == CLoadoutWin::INPUT_APPLIED || res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
            mEquipChange.RefreshEquipment();
            if (res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
                mEquipLoadoutGearChanged = true;
            }
        }
        return;
    }
    if (mEquipLoadoutGearChanged) {
        mEquipLoadoutGearChanged = false;
        mModelDispEquip.StartFadeOut();
        mState = PARTY_STATE_EQUIP_CHANGED;
        return;
    }
    if (cf::CfGameManager::isClassicController(-1)) {
        mEquipChange.ShowMemberCursor(0);
        if ((cfPad->mTurboPressButtonFlags & PAD_INPUT_FLAG_CLASSIC_L) != 0 &&
            getPartyCount() > 1 &&
            !mEquipChange.IsMenuOrSlotSelectOpen() &&
            !mEquipChange.IsGemBoxOpen()) {
            if (mEquipChange.IsItemBoxOpen() &&
                (u8)mEquipChange.GetCursorKind() == ITEM_KIND_GEM) {
                mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x85), nullptr);
                mSysWin.setButtonHelp(1);
                mSysWin.open();
                mState = PARTY_STATE_MESSAGE_IN;
            } else {
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_PREV_MEMBER;
                playUISound(0xA);
            }
        } else if ((cfPad->mTurboPressButtonFlags & PAD_INPUT_FLAG_CLASSIC_R) != 0 &&
            getPartyCount() > 1 &&
            !mEquipChange.IsMenuOrSlotSelectOpen() &&
            !mEquipChange.IsGemBoxOpen()) {
            if (mEquipChange.IsItemBoxOpen() &&
                (u8)mEquipChange.GetCursorKind() == ITEM_KIND_GEM) {
                mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x85), nullptr);
                mSysWin.setButtonHelp(1);
                mSysWin.open();
                mState = PARTY_STATE_MESSAGE_IN;
            } else {
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_NEXT_MEMBER;
                playUISound(0xA);
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_A) != 0) {
            mEquipChange.ConfirmSelect();
            if (mEquipChange.TakeEquipChanged() != 0) {
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_EQUIP_CHANGED;
            } else if ((u8)mEquipChange.GetCursorGemMark() == CEquipChange::GEM_MARK_FIXED) {
                playUISound(0x5);
                mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x84), nullptr);
                mSysWin.setButtonHelp(1);
                mSysWin.open();
                mState = PARTY_STATE_MESSAGE_IN;
            } else if (mEquipChange.IsEquipKept()) {
                u16 itemNo = mEquipChange.GetEquippedItemNo(1);
                if (itemNo == 0x296 || itemNo == 0x2A0) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x8A), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_B) != 0) {
            if (!mEquipChange.IsIdle()) {
                return;
            }
            if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.Cancel();
            } else if (mEquipChange.IsAppearanceMode()) {
                mEquipChange.SetAppearanceMode(false);
                mTitleHelp.setNameText(BdatGetStrByTableKey("MNU_party", "name", 2));
                playUISound(6);
            } else {
                mTitleHelp.setCautionVisible(false);
                mTitleHelp.markReplayClose();
                mEquipChange.Close();
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_EQUIP_TO_PARTY;
            }
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
            mEquipChange.CursorUp();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
            mEquipChange.CursorDown();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
            mEquipChange.CursorLeft();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
            mEquipChange.CursorRight();
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_Y) != 0) {
            if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.ToggleSortMenu();
            } else if (monado::profiles::isEnhanced() && !mEquipChange.IsMenuOrSlotSelectOpen()) {
                bool nextMode = !mEquipChange.IsAppearanceMode();
                mEquipChange.SetAppearanceMode(nextMode);
                mTitleHelp.setNameText(nextMode ? (char*)"Appearance" : BdatGetStrByTableKey("MNU_party", "name", 2));
                playUISound(nextMode ? 3 : 6);
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZL) != 0) {
            if (monado::profiles::isEnhanced() && !mEquipChange.IsItemBoxOpen() &&
                !mEquipChange.IsMenuOrSlotSelectOpen()) {
                if (mEquipChange.IsAppearanceMode()) {
                    if (mEquipChange.ResetAllAppearance()) {
                        mModelDispEquip.StartFadeOut();
                        mState = PARTY_STATE_EQUIP_CHANGED;
                    }
                } else if (mLoadoutWin.isLoaded()) {
                    mEquipLoadoutGearChanged = false;
                    mTitleHelp.setCautionVisible(false);
                    mTitleHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Gear)));
                    CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
                    mLoadoutWin.open(getPartyPcId(mEquipChange.mPartyIndex), monado::loadouts::Category::Gear);
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZR) != 0) {
            if (!mEquipChange.IsMenuOrSlotSelectOpen()) {
                u8 result = (u8)mEquipChange.TakeOff();
                if (result == CEquipChange::TAKE_OFF_EQUIPMENT) {
                    mModelDispEquip.StartFadeOut();
                    mState = PARTY_STATE_EQUIP_CHANGED;
                } else if (result == CEquipChange::TAKE_OFF_FIXED_GEM) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x84), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                } else if (result != CEquipChange::TAKE_OFF_GEM && !mEquipChange.IsAppearanceMode()) {
                    playUISound(0x5);
                    u16 itemNo = mEquipChange.GetEquippedItemNo(0);
                    if (itemNo == 0x296 || itemNo == 0x2A0) {
                        mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x8A), nullptr);
                        mSysWin.setButtonHelp(1);
                        mSysWin.open();
                        mState = PARTY_STATE_MESSAGE_IN;
                    }
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_PLUS) != 0) {
            if (!mEquipChange.IsMenuBusy() &&
                mEquipChange.IsItemBoxOpen()) {
                mEquipChange.ShowDescription();
            } else if (monado::profiles::isEnhanced() && mLoadoutWin.isLoaded() &&
                       !mEquipChange.IsItemBoxOpen() && !mEquipChange.IsMenuOrSlotSelectOpen() &&
                       !mEquipChange.IsAppearanceMode()) {
                mEquipLoadoutGearChanged = false;
                mTitleHelp.setCautionVisible(false);
                mTitleHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Gear)));
                CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
                mLoadoutWin.open(getPartyPcId(mEquipChange.mPartyIndex), monado::loadouts::Category::Gear);
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_MINUS) != 0) {
            if (!mEquipChange.IsMenuOrSlotSelectOpen() &&
                mModelDispEquip.IsBuilt() &&
                !mEquipChange.IsItemBoxOpen()) {
                mState = PARTY_STATE_EQUIP_TO_VIEW;
                mModelDispEquip.StartFadeOut();
                playUISound(0x2);
            } else if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.CursorToTabs();
            }
        }
    } else {
        mEquipChange.ShowMemberCursor(0);
        if ((cfPad->mPad.mHeldButtonFlags & PAD_INPUT_FLAG_FS_Z) != 0 &&
            getPartyCount() > 1 &&
            !mEquipChange.IsMenuOrSlotSelectOpen() &&
            !mEquipChange.IsGemBoxOpen()) {
            if (mInputTimer > 1.0f) {
                playUISound(0x2);
            }
            mInputTimer = 0.0f;
            mEquipChange.ShowMemberCursor(1);
            if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
                if (mEquipChange.IsItemBoxOpen() &&
                    (u8)mEquipChange.GetCursorKind() == ITEM_KIND_GEM) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x85), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                } else {
                    mModelDispEquip.StartFadeOut();
                    mState = PARTY_STATE_PREV_MEMBER;
                    playUISound(0xA);
                }
            } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
                if (mEquipChange.IsItemBoxOpen() &&
                    (u8)mEquipChange.GetCursorKind() == ITEM_KIND_GEM) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x85), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                } else {
                    mModelDispEquip.StartFadeOut();
                    mState = PARTY_STATE_NEXT_MEMBER;
                    playUISound(0xA);
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CORE_A) != 0) {
            mEquipChange.ConfirmSelect();
            if (mEquipChange.TakeEquipChanged() != 0) {
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_EQUIP_CHANGED;
            } else if ((u8)mEquipChange.GetCursorGemMark() == CEquipChange::GEM_MARK_FIXED) {
                playUISound(0x5);
                mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x84), nullptr);
                mSysWin.setButtonHelp(1);
                mSysWin.open();
                mState = PARTY_STATE_MESSAGE_IN;
            } else if (mEquipChange.IsEquipKept()) {
                u16 itemNo = mEquipChange.GetEquippedItemNo(1);
                if (itemNo == 0x296 || itemNo == 0x2A0) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x8A), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CORE_B) != 0) {
            if (!mEquipChange.IsIdle()) {
                return;
            }
            if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.Cancel();
            } else if (mEquipChange.IsAppearanceMode()) {
                mEquipChange.SetAppearanceMode(false);
                mTitleHelp.setNameText(BdatGetStrByTableKey("MNU_party", "name", 2));
                playUISound(6);
            } else {
                mTitleHelp.setCautionVisible(false);
                mTitleHelp.markReplayClose();
                mEquipChange.Close();
                mModelDispEquip.StartFadeOut();
                mState = PARTY_STATE_EQUIP_TO_PARTY;
            }
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
            mEquipChange.CursorUp();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
            mEquipChange.CursorDown();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
            mEquipChange.CursorLeft();
        } else if ((cfPad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
            mEquipChange.CursorRight();
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_FS_C) != 0) {
            if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.ToggleSortMenu();
            } else if (monado::profiles::isEnhanced() && !mEquipChange.IsMenuOrSlotSelectOpen()) {
                bool nextMode = !mEquipChange.IsAppearanceMode();
                mEquipChange.SetAppearanceMode(nextMode);
                mTitleHelp.setNameText(nextMode ? (char*)"Appearance" : BdatGetStrByTableKey("MNU_party", "name", 2));
                playUISound(nextMode ? 3 : 6);
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_2) != 0) {
            if (!mEquipChange.IsMenuOrSlotSelectOpen()) {
                u8 result = (u8)mEquipChange.TakeOff();
                if (result == CEquipChange::TAKE_OFF_EQUIPMENT) {
                    mModelDispEquip.StartFadeOut();
                    mState = PARTY_STATE_EQUIP_CHANGED;
                } else if (result == CEquipChange::TAKE_OFF_FIXED_GEM) {
                    mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x84), nullptr);
                    mSysWin.setButtonHelp(1);
                    mSysWin.open();
                    mState = PARTY_STATE_MESSAGE_IN;
                } else if (result != CEquipChange::TAKE_OFF_GEM && !mEquipChange.IsAppearanceMode()) {
                    playUISound(0x5);
                    u16 itemNo = mEquipChange.GetEquippedItemNo(0);
                    if (itemNo == 0x296 || itemNo == 0x2A0) {
                        mSysWin.setTexts(BdatGetStrByTableKey("MNU_item", "name", 0x8A), nullptr);
                        mSysWin.setButtonHelp(1);
                        mSysWin.open();
                        mState = PARTY_STATE_MESSAGE_IN;
                    }
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_PLUS) != 0) {
            if (!mEquipChange.IsMenuBusy() &&
                mEquipChange.IsItemBoxOpen()) {
                mEquipChange.ShowDescription();
            } else if (monado::profiles::isEnhanced() && !mEquipChange.IsItemBoxOpen() &&
                       !mEquipChange.IsMenuOrSlotSelectOpen()) {
                if (mEquipChange.IsAppearanceMode()) {
                    if (mEquipChange.ResetAllAppearance()) {
                        mModelDispEquip.StartFadeOut();
                        mState = PARTY_STATE_EQUIP_CHANGED;
                    }
                } else if (mLoadoutWin.isLoaded()) {
                    mEquipLoadoutGearChanged = false;
                    mTitleHelp.setCautionVisible(false);
                    mTitleHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Gear)));
                    CLoadoutWin::applyOverlayHelpBar(mTitleHelp);
                    mLoadoutWin.open(getPartyPcId(mEquipChange.mPartyIndex), monado::loadouts::Category::Gear);
                }
            }
        } else if ((cfPad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_1) != 0) {
            if (!mEquipChange.IsMenuOrSlotSelectOpen() &&
                mModelDispEquip.IsBuilt() &&
                !mEquipChange.IsItemBoxOpen()) {
                mState = PARTY_STATE_EQUIP_TO_VIEW;
                mModelDispEquip.StartFadeOut();
                playUISound(0x2);
            } else if (mEquipChange.IsItemBoxOpen()) {
                mEquipChange.CursorToTabs();
            }
        }
    }
    RefreshEquipTitleHelp();
}

// Back from the equipment to the party screen.
void CPartyStateWin::StateEquipToParty() {
    if (mTitleHelp.isIdle() &&
        mModelDispEquip.IsFadeDone() &&
        mEquipChange.IsIdle()) {
        mModelDispEquip.Teardown();
        char* name = BdatGetStrByTableKey("MNU_party", "name", 1);
        mTitleHelp.setNameText(name);
        RefreshTitleHelp();
        mTitleHelp.reopenFromClose();
        mPartyState.open();
        mModelDisp.startFadeIn();
        mState = PARTY_STATE_PARTY_REOPEN;
    }
}

void CPartyStateWin::StatePartyReopen() {
    if (mTitleHelp.isIdle() &&
        mPartyState.isPartyIdle() &&
        mModelDisp.isFadeDone()) {
        mState = PARTY_STATE_PARTY;
    }
}

void CPartyStateWin::StateNextMember() {
    if (mModelDispEquip.IsFadeDone()) {
        mModelDispEquip.NextMember();
        u32 member = mModelDispEquip.GetMember();
        mEquipChange.ShowMember((u8)member);
        mState = PARTY_STATE_EQUIP;
    }
}

void CPartyStateWin::StatePrevMember() {
    if (mModelDispEquip.IsFadeDone()) {
        mModelDispEquip.PrevMember();
        u32 member = mModelDispEquip.GetMember();
        mEquipChange.ShowMember((u8)member);
        mState = PARTY_STATE_EQUIP;
    }
}

// The equipment has changed: refresh the model and the character on the field.
void CPartyStateWin::StateEquipChanged() {
    if (mModelDispEquip.IsFadeDone()) {
        mModelDispEquip.SetMember(-1);
        u32 member = mModelDispEquip.GetMember();
        mEquipChange.ShowMember((u8)member);
        reloadFieldMember();
        mState = PARTY_STATE_EQUIP;
    }
}

void CPartyStateWin::reloadFieldMember() {
    if ((u8)mModelDispEquip.GetMember() < 3) {
        u32 names[3] = {cf::CfObjEnumList::ENUM_LEADER, cf::CfObjEnumList::ENUM_MEMBER_2, cf::CfObjEnumList::ENUM_MEMBER_3};
        CfEnumListHolder holder;
        holder.get()->startEnumObjects(names[(u8)mModelDispEquip.GetMember()], 0);
        if (holder.get()->mObjList.mCount >= 1) {
            cf::CfObjEnumList::sObjInfo* slot = holder.get()->getEntryAt(0);
            if (slot->object != nullptr) {
                getCfObjectPc(slot->object)->setupFrame(0);
            }
        }
    }
}

// A message waits for A or B.
void CPartyStateWin::StateMessage() {
    const CPad* pad = cf::CfGameManager::getCurrentPad();
    bool pressed;
    if (cf::CfGameManager::isClassicController(-1)) {
        pressed = (pad->mPressedButtonFlags & (PAD_INPUT_FLAG_CLASSIC_A | PAD_INPUT_FLAG_CLASSIC_B)) != 0;
    } else {
        pressed = (pad->mPressedButtonFlags & (PAD_INPUT_FLAG_CORE_A | PAD_INPUT_FLAG_CORE_B)) != 0;
    }
    if (pressed) {
        mState = PARTY_STATE_MESSAGE_OUT;
        mSysWin.close();
    }
}

// To the display of the model alone.
void CPartyStateWin::StateEquipToView() {
    mTitleHelp.clearCustomHelp();
    mTitleHelp.clearExtraHelp();
    mTitleHelp.setCautionVisible(false);
    if (mModelDispEquip.IsFadeDone()) {
        mState = PARTY_STATE_VIEW_IN;
        mModelDispEquip.StartFadeIn();
        mModelDispEquip.ResetView();
    }
}

// The held buttons turn the model and move the camera; the pressed ones toggle the help or go back.
void CPartyStateWin::StateView() {
    const CPad* pad = cf::CfGameManager::getCurrentPad();
    int shift, reset, nearer, farther, turnMinus, turnPlus, up, down, help, menu;
    if (cf::CfGameManager::isClassicController(-1)) {
        shift = (pad->mHeldButtonFlags >> PAD_INPUT_CLASSIC_L) & 1;
        reset = (pad->mHeldButtonFlags >> PAD_INPUT_CLASSIC_ZR) & 1;
        nearer = (pad->mHeldButtonFlags >> PAD_INPUT_RIGHT) & 1;
        farther = pad->mHeldButtonFlags & PAD_INPUT_FLAG_LEFT;
        turnMinus = (pad->mHeldButtonFlags >> PAD_INPUT_RSTICK_LEFT) & 1;
        turnPlus = (pad->mHeldButtonFlags >> PAD_INPUT_RSTICK_RIGHT) & 1;
        up = (pad->mHeldButtonFlags >> PAD_INPUT_UP) & 1;
        down = (pad->mHeldButtonFlags >> PAD_INPUT_DOWN) & 1;
        help = (pad->mPressedButtonFlags >> PAD_INPUT_PLUS) & 1;
        menu = ((pad->mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_B) |
                (pad->mPressedButtonFlags & PAD_INPUT_FLAG_MINUS)) != 0;
    } else {
        shift = (pad->mHeldButtonFlags >> PAD_INPUT_FS_C) & 1;
        reset = (pad->mHeldButtonFlags >> PAD_INPUT_FS_Z) & 1;
        nearer = (pad->mHeldButtonFlags >> PAD_INPUT_CORE_A) & 1;
        farther = (pad->mHeldButtonFlags >> PAD_INPUT_CORE_B) & 1;
        turnMinus = pad->mHeldButtonFlags & PAD_INPUT_FLAG_LEFT;
        turnPlus = (pad->mHeldButtonFlags >> PAD_INPUT_RIGHT) & 1;
        up = (pad->mHeldButtonFlags >> PAD_INPUT_UP) & 1;
        down = (pad->mHeldButtonFlags >> PAD_INPUT_DOWN) & 1;
        help = (pad->mPressedButtonFlags >> PAD_INPUT_PLUS) & 1;
        menu = (pad->mPressedButtonFlags & (PAD_INPUT_FLAG_CORE_B | PAD_INPUT_FLAG_1)) != 0;
    }

    if (cf::CfGameManager::isClassicController(-1)) {
        if (reset) {
            mModelDispEquip.ResetView();
        } else if (nearer) {
            mModelDispEquip.MoveCameraNear();
        } else if (farther) {
            mModelDispEquip.MoveCameraFar();
        } else if (turnMinus) {
            mModelDispEquip.TurnModelMinus();
        } else if (turnPlus) {
            mModelDispEquip.TurnModelPlus();
        } else if (up) {
            mModelDispEquip.MoveCameraUp();
        } else if (down) {
            mModelDispEquip.MoveCameraDown();
        } else if (help) {
            mTitleHelp.setVisible(!mTitleHelp.isVisible());
            if (mTitleHelp.isVisible()) {
                playUISound(0xd);
            } else {
                playUISound(0xe);
            }
        } else if (menu) {
            mState = PARTY_STATE_VIEW_TO_EQUIP;
            mModelDispEquip.StartFadeOut();
            playUISound(0x2);
        }
        mTitleHelp.layoutHelpRow(0x2f);
    } else if (shift) {
        mTitleHelp.layoutHelpRow(0x2d);
        if (reset) {
            mModelDispEquip.ResetView();
        } else if (nearer) {
            mModelDispEquip.MoveCameraNear();
        } else if (farther) {
            mModelDispEquip.MoveCameraFar();
        } else if (turnMinus) {
            mModelDispEquip.TurnModelMinus();
        } else if (turnPlus) {
            mModelDispEquip.TurnModelPlus();
        }
    } else {
        if (up) {
            mModelDispEquip.MoveCameraDown();
        } else if (down) {
            mModelDispEquip.MoveCameraUp();
        } else if (help) {
            mTitleHelp.setVisible(!mTitleHelp.isVisible());
            if (mTitleHelp.isVisible()) {
                playUISound(0xd);
            } else {
                playUISound(0xe);
            }
        } else if (menu) {
            mState = PARTY_STATE_VIEW_TO_EQUIP;
            mModelDispEquip.StartFadeOut();
            playUISound(0x2);
        }
        mTitleHelp.layoutHelpRow(0x2c);
    }
}

void CPartyStateWin::StateViewToEquip() {
    if (mModelDispEquip.IsFadeDone()) {
        mState = PARTY_STATE_EQUIP_MODEL_IN;
        mModelDispEquip.StartFadeIn();
        mModelDispEquip.ResetViewShifted();
    }
}

void CPartyStateWin::StateEquipModelIn() {
    if (mModelDispEquip.IsFadeDone()) {
        mState = PARTY_STATE_EQUIP;
        mTitleHelp.setVisible(true);
    }
}

void CPartyStateWin::RefreshTitleHelp() {
    u8 helpRows[] = {0x10, 0x12, 0x11, 0x13};
    u8 pickState = mPartyState.getPickState();
    u32 isLocked = getGameFlag(FLAG_TUTORIAL_PARTY) == 0;
    if (isLocked || getPartyCount() <= 1 || !cf::party_changes::canMove(mPartyState.getPartySelectIndex())) { // PC version
        if (pickState == 0) {
            pickState = 3;
        }
    }
    if (monado::profiles::isEnhanced() && mLoadoutWin.isLoaded() && !mPartyState.isMemberPicked()) {
        CLoadoutWin::applyOpenPromptHelp(mTitleHelp);
    } else {
        mTitleHelp.clearExtraHelp();
    }
    // Two buttons more than the row has: setExtraHelp has room for one
    mTitleHelp.clearCustomHelp();
    if (monado::profiles::isEnhanced() && mGambitWin.isLoaded() && !mPartyState.isMemberPicked()) {
        const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
        CTitleAHelp::CustomHelpItem items[4];
        int count = 0;
        if (pickState == 0) {
            items[count++] = {50, nullptr}; // Select Character
        }
        items[count++] = {51, nullptr}; // Change Equipment
        if (mLoadoutWin.isLoaded()) {
            items[count++] = CLoadoutWin::openPromptHelpItem();
        }
        items[count++] = {56, "Gambits"}; // ZR, or 2 of the Wii Remote
        mTitleHelp.setCustomHelp(items, count);
    }
    mTitleHelp.layoutHelpRow(helpRows[pickState]);
    mTitleHelp.setCautionVisible(false);
}

void CPartyStateWin::RefreshEquipTitleHelp() {
    mTitleHelp.clearCustomHelp();
    mTitleHelp.clearExtraHelp();
    mTitleHelp.setCautionVisible(false);

    if (mSysWin.isOpened()) {
        mTitleHelp.layoutHelpRow(0);
        return;
    }

    if (!monado::profiles::isEnhanced() || mEquipChange.IsItemBoxOpen() || mEquipChange.IsMenuOrSlotSelectOpen()) {
        mTitleHelp.layoutHelpRow(static_cast<u8>(mEquipChange.GetHelpRow()));
        return;
    }

    CTitleAHelp::CustomHelpItem items[6];
    int count = 0; // index 0 is laid out rightmost
    if (mEquipChange.IsAppearanceMode()) {
        const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
        items[count++] = {55, nullptr}; // A: Change
        items[count++] = {56, "Reset"}; // ZR / 2: Reset current slot
        items[count++] = classic ? CTitleAHelp::CustomHelpItem{0, "Reset All", "mf00_com00_btn37.tpl"}
                                 : CTitleAHelp::CustomHelpItem{84, "Reset All", nullptr}; // ZL / +
        if (getPartyCount() > 1) {
            items[count++] = {57, nullptr}; // L/R / Z: Switch Character
        }
        items[count++] = {58, nullptr};      // - / 1: View Model
        items[count++] = {50, "Equipment"};  // Y / C: back to Equipment
    } else {
        items[count++] = {55, nullptr}; // A: Change
        if ((u8)mEquipChange.GetCursorKind() != ITEM_KIND_WEAPON) {
            items[count++] = {56, nullptr}; // ZR / 2: Remove
        }
        if (getPartyCount() > 1) {
            items[count++] = {57, nullptr}; // L/R / Z: Switch Character
        }
        items[count++] = {58, nullptr}; // - / 1: View Model
        if (mLoadoutWin.isLoaded()) {
            items[count++] = CLoadoutWin::openPromptHelpItem(); // ZL / +: Loadouts
        }
        items[count++] = {50, "Appearance"}; // Y / C: Appearance mode
    }
    mTitleHelp.setCustomHelp(items, count);
    mTitleHelp.layoutHelpRow(0);
}

void CPartyStateWin::cbRenderBefore(CScn*) {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) {
        return;
    }
    if (!isMenuEnabled()) {
        return;
    }
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    cf::player_menus::Page::draw([] {}, [&] { // PC version: in the half of its owner
        // A half is taller than the screen: panels that have left at the bottom would still show
        if (!cf::fights::areSeparate() || !mPartyState.isClosed()) {
            mPartyState.draw(&drawInfo);
        }
        if (mState < PARTY_STATE_EQUIP_TO_VIEW) {
            mEquipChange.Draw(&drawInfo);
        }
        mSysWin.drawLayout(&drawInfo);
        if (!mLoadoutWin.isOpen() && !mGambitWin.isOpen()) {
            mTitleHelp.drawHelp(&drawInfo);
        }
    });
    if (mLoadoutWin.isOpen()) { // PC version
        cf::player_menus::Page::draw([&] { mLoadoutWin.drawBackground(&drawInfo); }, [&] {
            mLoadoutWin.draw(&drawInfo);
            mTitleHelp.drawHelp(&drawInfo);
        });
    }
    if (mGambitWin.isOpen()) { // PC version
        cf::player_menus::Page::draw([&] { mGambitWin.drawBackground(&drawInfo); }, [&] {
            mGambitWin.draw(&drawInfo);
            mTitleHelp.drawHelp(&drawInfo);
        });
    }
}
