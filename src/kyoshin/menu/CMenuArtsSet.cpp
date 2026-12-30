#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/CScrollBar.hpp"
#include "monolib/lib/CLibLayout.hpp"

#include "kyoshin/menu/CMenuArtsSet.hpp"
#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include <cstddef>
#include <nw4r/lyt.h>
#include "kyoshin/MenuUtil.hpp"

#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/menu/CMenuTutorial.hpp"
#include "monado/config.hpp"

CMenuArtsSet::~CMenuArtsSet() {}

void CMenuArtsSet::Init() {
    mPage.begin();

    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout(); // PC version: another player is in a shop

    char* name = BdatGetStrByTableKey("MNU_battle", "name", 0x16);
    mTitleAHelp = CTitleAHelp(name, 0);
    mTitleAHelp.load();

    mList = CArtsList();
    mList.startLoad();

    if (monado::config::get().loadouts) {
        mLoadoutWin.load();
    }

    mScene->addRenderCB(this, 0xd, 0);
}

void CMenuArtsSet::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mList.teardown();
    mLoadoutWin.teardown();
    sInstance = nullptr;
    mPage.end();
}

void CMenuArtsSet::Move() {
    if (CTaskGame::getInstance()->isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) {
        return;
    }
    // PC version
    const cf::player_menus::Scope scope;
    if (!mPage.update(mRemoveRequest)) return;
    if (cf::fights::areSeparate()) updatePartyList(1); // the shop of another player may have changed it
    switch (mState) {
    case STATE_LOADING:
        if (mBgTex.isLoaded() && mTitleAHelp.isInitialized() &&
            mList.isReady() && mLoadoutWin.isReady()) {
            mTitleAHelp.beginOpen();
            mList.beginOpen();
            mState = STATE_OPENING;
            playUISound(0x6d);
        }
        break;
    case STATE_OPENING:
        if (mTitleAHelp.isIdle() && mList.isIdle()) {
            mState = STATE_SELECT;
        }
        break;
    case STATE_SELECT:
        handleInput();
        break;
    case STATE_CLOSING:
        if (mTitleAHelp.isIdle() && mList.isIdle()) {
            mRemoveRequest = true;
        }
        break;
    }
    mBgTex.update();
    mTitleAHelp.updateHelp();
    mList.update();
    mLoadoutWin.update();
}

void CMenuArtsSet::cbRenderBefore(CScn*) {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING))
        return;
    if (!isMenuEnabled()) return;

    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    // PC version: beside another player it is in the half of its owner
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [&] {
        mList.draw(&drawInfo);
        if (!mLoadoutWin.isOpen()) {
            mTitleAHelp.drawHelp(&drawInfo);
        }
    });
    if (mLoadoutWin.isOpen()) { // PC version
        cf::player_menus::Page::draw([&] { mLoadoutWin.drawBackground(&drawInfo); }, [&] {
            mLoadoutWin.draw(&drawInfo);
            mTitleAHelp.drawHelp(&drawInfo);
        });
    }
}

ml::task_owner::PerOwner<CMenuArtsSet*> CMenuArtsSet::sInstance;

CMenuArtsSet* CMenuArtsSet::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner; // PC version
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuArtsSet* menu = new (CWorkThreadSystem::getWorkMem()) CMenuArtsSet(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}

bool CMenuArtsSet::isCreated() {
    return sInstance != nullptr;
}

// name-guess: shows the arts of the previous party member. With no art in any slot, says so and stays.
inline void CMenuArtsSet::switchToPrevPc() {
    if (mList.isSlotsEmpty()) {
        mList.openNoArtsMessage();
    } else {
        mList.selectPrevPc();
    }
}

// name-guess: the same with the next one.
inline void CMenuArtsSet::switchToNextPc() {
    if (mList.isSlotsEmpty()) {
        mList.openNoArtsMessage();
    } else {
        mList.selectNextPc();
    }
}

// name-guess: closes the open window, else the menu.
inline void CMenuArtsSet::cancel() {
    if (mList.isBusy()) {
        mList.cancel();
    } else if (mList.isSlotsEmpty()) {
        mList.openNoArtsMessage();
    } else {
        mTitleAHelp.beginClose();
        mList.beginClose();
        mState = STATE_CLOSING;
    }
}

// name-guess: closes this menu and the main menu behind it.
inline void CMenuArtsSet::leaveMainMenu() {
    if (mList.isSlotsEmpty()) {
        mList.openNoArtsMessage();
    } else if (!mList.isWindowOpen()) {
        CMainMenu* mainMenu = CMainMenu::getInstance();
        if (mainMenu != nullptr) {
            mainMenu->requestClose();
            playUISound(6);
        }
        mState = STATE_CLOSED;
        mRemoveRequest = true;
    }
}

// The same actions for the classic controller and for the Wii Remote with Nunchuk.
void CMenuArtsSet::handleInput() {
    if (CMenuTutorial::isCreated()) {
        return;
    }

    // Idle timer ramp, clamped at its end value.
    mTimer += 1.0f;
    if (mTimer > 10.0f) {
        mTimer = 10.0f;
    }

    cf::CfPadData* pad = cf::CfGameManager::getCfPadData();

    if (mLoadoutWin.isOpen()) {
        CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
        CLoadoutWin::InputResult res = mLoadoutWin.handleInput(pad);
        if (res == CLoadoutWin::INPUT_CLOSED) {
            mTitleAHelp.clearCustomHelp();
            mTitleAHelp.setNameText(BdatGetStrByTableKey("MNU_battle", "name", 0x16));
        } else if (res == CLoadoutWin::INPUT_APPLIED || res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
            u8 pcId = mList.mPcSelect.getPcId(mList.mPcSelect.mIndex);
            mList.mSlots.syncSlots(pcId);
            mList.mTable.renderRows();
            mList.refreshArtsInfo();
        }
        return;
    }

    const int isClassic = cf::CfGameManager::isClassicController(-1);
    if (isClassic) {
        // Classic controller: the shoulder buttons switch character while
        // the list is idle and more than one character is in the party.
        int switchChar = 0;
        if (!mList.isBusy() &&
            getPartyCount() > 1) {
            switchChar = 1;
        }
        mList.setPcCursorVisible(0);
        if ((pad->mTurboPressButtonFlags & PAD_INPUT_FLAG_CLASSIC_L) != 0 && switchChar != 0) {
            switchToPrevPc();
        } else if ((pad->mTurboPressButtonFlags & PAD_INPUT_FLAG_CLASSIC_R) != 0 && switchChar != 0) {
            switchToNextPc();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_A) != 0) {
            mList.confirm();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_B) != 0) {
            cancel();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
            mList.cursorUp();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
            mList.cursorDown();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
            mList.cursorLeft();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
            mList.cursorRight();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_Y) != 0) {
            if (!mList.isLevelUpOpen()) {
                mList.pick();
            }
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZR) != 0) {
            if (!mList.isLevelUpOpen()) {
                mList.clearSlot();
            }
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_X) != 0 &&
                   !mList.isLevelUpOpen()) {
            // Leave the whole main menu.
            leaveMainMenu();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CLASSIC_ZL) != 0) {
            if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mList.isBusy() && !mList.isWindowOpen()) {
                u8 pcId = mList.mPcSelect.getPcId(mList.mPcSelect.mIndex);
                mTitleAHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Arts)));
                CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
                mLoadoutWin.open(pcId, monado::loadouts::Category::Arts);
            }
        }
    } else {
        // Wii Remote: holding the trigger switches character with the d-pad.
        mList.setPcCursorVisible(0);
        if ((pad->mPad.mHeldButtonFlags & PAD_INPUT_FLAG_FS_Z) != 0 &&
            !mList.isBusy() &&
            getPartyCount() > 1) {
            if (mTimer > 1.0f) {
                playUISound(2);
            }
            mTimer = 0.0f;
            mList.setPcCursorVisible(1);
            if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
                switchToPrevPc();
            } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
                switchToNextPc();
            }
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CORE_A) != 0) {
            mList.confirm();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_CORE_B) != 0) {
            cancel();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
            mList.cursorUp();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
            mList.cursorDown();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
            mList.cursorLeft();
        } else if ((pad->mTurboPressButtonFlags & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
            mList.cursorRight();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_FS_C) != 0) {
            if (!mList.isLevelUpOpen()) {
                mList.pick();
            }
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_2) != 0) {
            if (!mList.isLevelUpOpen()) {
                mList.clearSlot();
            }
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_MINUS) != 0 &&
                   !mList.isLevelUpOpen()) {
            leaveMainMenu();
        } else if ((pad->mPad.mPressedButtonFlags & PAD_INPUT_FLAG_PLUS) != 0) {
            if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mList.isBusy() && !mList.isWindowOpen()) {
                u8 pcId = mList.mPcSelect.getPcId(mList.mPcSelect.mIndex);
                mTitleAHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Arts)));
                CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
                mLoadoutWin.open(pcId, monado::loadouts::Category::Arts);
            }
        }
    }
    u32 helpMode = mList.getKeyHelpId();
    if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mList.isBusy() && !mList.isWindowOpen()) {
        CLoadoutWin::applyOpenPromptHelp(mTitleAHelp);
    } else {
        mTitleAHelp.clearExtraHelp();
    }
    mTitleAHelp.layoutHelpRow((u8)helpMode);
    mTitleAHelp.setCautionVisible(false);
}
