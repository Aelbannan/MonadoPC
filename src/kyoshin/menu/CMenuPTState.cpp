
#include <types.h>
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CPartyStateWin.hpp"
#include "kyoshin/CQuestWindow.hpp"
#include "kyoshin/menu/CMenuPTState.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/core/CPadManager.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/util/MemManager.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/object/CAIAction.hpp"
#include "kyoshin/CItemBoxInfo.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/CUIBattleManager.hpp"
#include "kyoshin/CUICfManager.hpp"

CMenuPTState::~CMenuPTState() {}

void CMenuPTState::Init() {
    mPage.begin(); // PC version
    fillScreen(!cf::player_menus::canBeApart());
    mBgTex = CBgTex(0);
    if (mBgTex.load()) { // PC version: the shop of another player has it already
        mBgTex.createLayout();
    }
    mPartyStateWin = CPartyStateWin(this, mScene);

    mScene->addRenderCB(this, 0xd, 1);
}

void CMenuPTState::fillScreen(bool fills) {
    if (fills == mFillsScreen) return;
    mFillsScreen = fills;
    fills ? cf::CfGameManager::suspendNpcs() : cf::CfGameManager::resumeNpcs();
    mScene->setDrawEnabled(!fills);
}

void CMenuPTState::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mPartyStateWin.Term();
    sInstance = nullptr;
    if (mFillsScreen) CUICfManager::startMapSelectWait(); // PC version: the condition
    fillScreen(false);
    mPage.end();
}

// Runs the menu; the cancel button closes it.
void CMenuPTState::Move() {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING) != 0) {
        return;
    }
    // PC version
    const cf::player_menus::Scope scope;
    const bool goesOn = mPage.update(mRemoveRequest);
    // Nothing of the page is there while it waits for a screen of another player
    fillScreen(!cf::player_menus::isApart() && !cf::player_menus::isWaiting());
    mPartyStateWin.updatePlace();
    if (!goesOn) {
        if (mRemoveRequest) mPartyStateWin.finishChanges();
        return;
    }
    if (cf::fights::areSeparate()) updatePartyList(0); // the shop of another player may have changed it
    {
        if ((u8)(mPhase + 0xff) <= 1) {
            if (!mPartyStateWin.IsBusy()) {
                CPad* pad = cf::CfGameManager::getCurrentPad();
                int leave;
                if (cf::CfGameManager::isClassicController(-1)) {
                    leave = (pad->mPressedButtonFlags >> PAD_INPUT_CLASSIC_X) & 1;
                } else {
                    leave = (pad->mPressedButtonFlags >> PAD_INPUT_MINUS) & 1;
                }
                if (leave != 0) {
                    mPartyStateWin.RefreshBattleUI();
                    CMainMenu* mainMenu = CMainMenu::getInstance();
                    if (mainMenu != nullptr) {
                        mainMenu->requestClose();
                        playUISound(6);
                    }
                    mPhase = MENU_PT_PHASE_CLOSED;
                }
            }
        }
        switch (mPhase) {
        case MENU_PT_PHASE_LOADING:
            if (mBgTex.isLoaded()) {
                mPartyStateWin.Init();
                mPhase = MENU_PT_PHASE_OPENING;
            }
            break;
        case MENU_PT_PHASE_OPENING:
            mPhase = MENU_PT_PHASE_INPUT;
            break;
        case MENU_PT_PHASE_INPUT:
            if (mPartyStateWin.IsClosed()) {
                mPhase = MENU_PT_PHASE_CLOSED;
            }
            break;
        case MENU_PT_PHASE_CLOSED:
            if (CUIBattleManager::isReady()) {
                mRemoveRequest = true;
            }
            break;
        }
        mBgTex.update();
        if (mPhase != MENU_PT_PHASE_CLOSED) {
            mPartyStateWin.Update();
        }
    }
}

void CMenuPTState::cbRenderBefore(CScn*) {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING) != 0) {
        return;
    }
    if (!isMenuEnabled()) {
        return;
    }
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [] {}); // PC version
}
inline CMenuPTState::CMenuPTState(CScn* scene)
    : mScene(scene), mBgTex(0), mPartyStateWin(nullptr, nullptr), mPhase(MENU_PT_PHASE_LOADING) {}

ml::task_owner::PerOwner<CMenuPTState*> CMenuPTState::sInstance;

CMenuPTState* CMenuPTState::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner; // PC version
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuPTState* menu = new (CWorkThreadSystem::getWorkMem()) CMenuPTState(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}

bool CMenuPTState::isCreated() { return sInstance != nullptr; }
