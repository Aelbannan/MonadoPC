#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/CPassiveSkill.hpp"
#include "kyoshin/menu/CMenuPassiveSkill.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/util/MemManager.hpp"
#include <revolution/GX.h>
#include <nw4r/lyt/lyt_drawInfo.h>
#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/CfGameFlag.hpp"
#include "monado/config.hpp"

CMenuPassiveSkill::CMenuPassiveSkill(CScn* scene)
    : mScnRef(scene), mBgTex(0), mTitleAHelp(nullptr, 0) {
    mState = PASSIVE_SKILL_MENU_STATE_LOADING;
    mIdleTimer = 0.0f;
}

CMenuPassiveSkill::~CMenuPassiveSkill() {}

void CMenuPassiveSkill::Init() {
    mPage.begin();

    mBgTex = CBgTex(0);

    if (mBgTex.load()) mBgTex.createLayout(); // PC version: another player is in a shop

    char* name = BdatGetStrByTableKey("MNU_passive", "name", 1);

    mTitleAHelp = CTitleAHelp(name, 0x5a);

    mTitleAHelp.load();

    mPassiveSkill = UI::CPassiveSkill();

    mPassiveSkill.loadSkillData();

    if (monado::config::get().loadouts) {
        mLoadoutWin.load();
    }

    mScnRef->addRenderCB(this, 0xd, 0);
}

void CMenuPassiveSkill::Term() {
    CDeviceVI::waitForDrawDone();

    mScnRef->removeRenderCB(this);

    mBgTex.release();
    mTitleAHelp.teardown();
    mPassiveSkill.teardown();
    mLoadoutWin.teardown();

    sInstance = nullptr;
    mPage.end();
}

void CMenuPassiveSkill::Move() {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    // PC version
    const cf::player_menus::Scope scope;
    if (!mPage.update(mRemoveRequest)) return;
    if (cf::fights::areSeparate()) updatePartyList(1); // the shop of another player may have changed it
    switch (mState) {
    case PASSIVE_SKILL_MENU_STATE_LOADING:
        beginOpen();
        break;
    case PASSIVE_SKILL_MENU_STATE_OPENING:
        waitOpen();
        break;
    case PASSIVE_SKILL_MENU_STATE_INPUT:
        handleInput();
        break;
    case PASSIVE_SKILL_MENU_STATE_CLOSING:
        waitClose();
        break;
    }
    mBgTex.update();
    mTitleAHelp.updateHelp();
    mPassiveSkill.update();
    mLoadoutWin.update();
}

void CMenuPassiveSkill::cbRenderBefore(CScn*) {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    if (!isMenuEnabled()) return;

    {
        GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
        nw4r::lyt::DrawInfo drawInfo;
        SetWideLocAdjust(&drawInfo);
        // PC version: beside another player it is in the half of its owner
        cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [&] {
            mPassiveSkill.draw(&drawInfo);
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
}

ml::task_owner::PerOwner<CMenuPassiveSkill*> CMenuPassiveSkill::sInstance;

// Only one passive skill menu exists at a time.
CMenuPassiveSkill* CMenuPassiveSkill::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner; // PC version
    if (sInstance != nullptr) {
        return nullptr;
    }

    CMenuPassiveSkill* menu = new (CWorkThreadSystem::getWorkMem()) CMenuPassiveSkill(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}
bool CMenuPassiveSkill::isCreated() { return sInstance != nullptr; }

// Everything has loaded: open.
void CMenuPassiveSkill::beginOpen() {
    if (mBgTex.isLoaded() && mTitleAHelp.isInitialized() &&
        mPassiveSkill.isReady() && mLoadoutWin.isReady()) {
        mTitleAHelp.beginOpen();
        mPassiveSkill.open();
        mState = PASSIVE_SKILL_MENU_STATE_OPENING;

        playUISound(0x6d);

        u8 helpId = mPassiveSkill.getKeyHelpId();
        mTitleAHelp.layoutHelpRow(helpId);
    }
}

void stub_us_80265db4() {}

// The menu is open.
void CMenuPassiveSkill::waitOpen() {
    if (mTitleAHelp.isIdle() && mPassiveSkill.isIdle()) {
        mState = PASSIVE_SKILL_MENU_STATE_INPUT;
    }
}

// Input while the menu is open.
void CMenuPassiveSkill::handleInput() {
    if (!mPassiveSkill.isIdle()) {
        return;
    }

    f32 cap;
    f32 step;
    f32 cur = mIdleTimer;
    step = 1.0f;
    cap = 10.0f;
    f32 sum = cur + step;
    mIdleTimer = sum;
    if (sum > cap) {
        mIdleTimer = cap;
    }

    cf::CfPadData* pad = cf::CfGameManager::getCfPadData();
    if (mLoadoutWin.isOpen()) {
        CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
        CLoadoutWin::InputResult res = mLoadoutWin.handleInput(pad);
        if (res == CLoadoutWin::INPUT_CLOSED) {
            mTitleAHelp.clearCustomHelp();
            mTitleAHelp.setNameText(BdatGetStrByTableKey("MNU_passive", "name", 1));
        } else if (res == CLoadoutWin::INPUT_APPLIED || res == CLoadoutWin::INPUT_APPLIED_GEAR_CHANGED) {
            mPassiveSkill.mLine.updateOwnTree();
            mPassiveSkill.mLine.updateFriendPage();
            mPassiveSkill.mLine.updateCursor();
        }
        return;
    }
    int isClassic = cf::CfGameManager::isClassicController(-1);

    if (isClassic != 0) {
        int canChangePc = 0;
        if (getPartyCount() > 1 && !mPassiveSkill.isSysWinOrChoice()) {
            canChangePc = 1;
        }
        mPassiveSkill.setArrowsVisible(0);
        u32 turbo = pad->mTurboPressButtonFlags;
        if ((turbo & PAD_INPUT_FLAG_CLASSIC_L) != 0 && canChangePc != 0) {
            mPassiveSkill.prevMember();
        } else if ((turbo & PAD_INPUT_FLAG_CLASSIC_R) != 0 && canChangePc != 0) {
            mPassiveSkill.nextMember();
        } else {
            u32 pressed = pad->mPad.mPressedButtonFlags;
            if ((pressed & PAD_INPUT_FLAG_CLASSIC_A) != 0) {
                mPassiveSkill.confirm();
            } else if ((pressed & PAD_INPUT_FLAG_CLASSIC_B) != 0) {
                cancel();
            } else if ((turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
                mPassiveSkill.moveUp();
            } else if (((turbo & PAD_INPUT_FLAG_LSTICK_DOWN) | (turbo & PAD_INPUT_FLAG_DOWN)) != 0) {
                mPassiveSkill.moveDown();
            } else if ((turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
                mPassiveSkill.moveLeft();
            } else if ((turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
                mPassiveSkill.moveRight();
            } else if ((pressed & PAD_INPUT_FLAG_MINUS) != 0) {
                trySwitchPage();
            } else if ((pressed & PAD_INPUT_FLAG_CLASSIC_ZR) != 0) {
                mPassiveSkill.unlink();
            } else if ((pressed & PAD_INPUT_FLAG_CLASSIC_X) != 0) {
                exitMenus();
            } else if ((pressed & PAD_INPUT_FLAG_CLASSIC_ZL) != 0) {
                if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mPassiveSkill.isSysWinOrChoice()) {
                    mTitleAHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Skills)));
                    CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
                    mLoadoutWin.open(getPartyPcId(mPassiveSkill.mLine.mPartyIndex), monado::loadouts::Category::Skills);
                }
            }
        }
    } else {
        mPassiveSkill.setArrowsVisible(0);
        if ((pad->mPad.mHeldButtonFlags & PAD_INPUT_FLAG_FS_Z) != 0 && getPartyCount() > 1 &&
            !mPassiveSkill.isSysWinOrChoice()) {
            if (mIdleTimer > 1.0f) {
                playUISound(2);
            }
            mIdleTimer = 0.0f;
            mPassiveSkill.setArrowsVisible(1);
            u32 turboNow = pad->mTurboPressButtonFlags;
            if ((turboNow & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
                mPassiveSkill.prevMember();
            } else if ((turboNow & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
                mPassiveSkill.nextMember();
            }
        } else {
            u32 pressed = pad->mPad.mPressedButtonFlags;
            if ((pressed & PAD_INPUT_FLAG_CORE_A) != 0) {
                mPassiveSkill.confirm();
            } else if ((pressed & PAD_INPUT_FLAG_CORE_B) != 0) {
                cancel();
            } else {
                u32 turbo = pad->mTurboPressButtonFlags;
                if ((turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
                    mPassiveSkill.moveUp();
                } else if (((turbo & PAD_INPUT_FLAG_LSTICK_DOWN) | (turbo & PAD_INPUT_FLAG_DOWN)) != 0) {
                    mPassiveSkill.moveDown();
                } else if ((turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
                    mPassiveSkill.moveLeft();
                } else if ((turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
                    mPassiveSkill.moveRight();
                } else if ((pressed & PAD_INPUT_FLAG_1) != 0) {
                    trySwitchPage();
                } else if ((pressed & PAD_INPUT_FLAG_2) != 0) {
                    mPassiveSkill.unlink();
                } else if ((pressed & PAD_INPUT_FLAG_MINUS) != 0) {
                    exitMenus();
                } else if ((pressed & PAD_INPUT_FLAG_PLUS) != 0) {
                    if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mPassiveSkill.isSysWinOrChoice()) {
                        mTitleAHelp.setNameText(const_cast<char*>(CLoadoutWin::titleForCategory(monado::loadouts::Category::Skills)));
                        CLoadoutWin::applyOverlayHelpBar(mTitleAHelp);
                        mLoadoutWin.open(getPartyPcId(mPassiveSkill.mLine.mPartyIndex), monado::loadouts::Category::Skills);
                    }
                }
            }
        }
    }

    u8 helpId = mPassiveSkill.getKeyHelpId();
    if (monado::config::get().loadouts && mLoadoutWin.isLoaded() && !mPassiveSkill.isSysWinOrChoice()) {
        CLoadoutWin::applyOpenPromptHelp(mTitleAHelp);
    } else {
        mTitleAHelp.clearExtraHelp();
    }
    mTitleAHelp.layoutHelpRow(helpId);
    mTitleAHelp.setCautionVisible(false);
}

// Closed: the screen goes away.
void CMenuPassiveSkill::waitClose() {
    if (mTitleAHelp.isIdle() && mPassiveSkill.isIdle()) {
        mRemoveRequest = true;
    }
}

void CMenuPassiveSkill::cancel() {
    if (mPassiveSkill.isFriendPage()) {
        mPassiveSkill.cancel();
    } else {
        mTitleAHelp.beginClose();
        mPassiveSkill.close();
        mState = PASSIVE_SKILL_MENU_STATE_CLOSING;
    }
}

// Changes the page once passive skills are unlocked; after a finished game only from scenario 0x38 on.
void CMenuPassiveSkill::trySwitchPage() {
    bool locked = getGameFlag(FLAG_TUTORIAL + 0x33) == 0;
    if (!locked &&
        (getGameFlag(FLAG_GAME_CLEAR) == 0 || getGameFlag(FLAG_SCENARIO) >= 0x38)) {
        mPassiveSkill.switchPage();
    }
}

// Closes the menu and goes back to the main menu, unless a message window is open.
void CMenuPassiveSkill::exitMenus() {
    if (!mPassiveSkill.isSysWinOpened()) {
        CMainMenu* mainMenu = CMainMenu::getInstance();
        if (mainMenu != nullptr) {
            mainMenu->requestClose();
            playUISound(6);
        }
        mState = PASSIVE_SKILL_MENU_STATE_CLOSED;
        mRemoveRequest = true;
    }
}

