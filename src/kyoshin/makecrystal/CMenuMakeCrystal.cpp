#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/makecrystal/CMenuMakeCrystal.hpp"
#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/menu/CMenuItem.hpp" // PC version
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/CBgTex.hpp"
#include "revolution/gx/GXPixel.h"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/core/CPadManager.hpp"
#include <nw4r/lyt/lyt_drawInfo.h>
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "monolib/scn/CScn.hpp"
#include "kyoshin/menu/MenuSnd.hpp"

#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/CMiniMap.hpp"
#include "kyoshin/cf/voice/CCharVoiceMan.hpp"

CMenuMakeCrystal::CMenuMakeCrystal(CScn* scene) : mScene(scene), mBgTex(0), mCrystalWin(nullptr, nullptr) {
    mState = MENU_MAKE_CRYSTAL_LOAD;
    mEtherMakeTutorial = 1;
}

CMenuMakeCrystal::~CMenuMakeCrystal() {}

void CMenuMakeCrystal::Init() {
    mIsApart = cf::player_menus::canBeApart(); // PC version
    if (!mIsApart) {
        cf::CCharVoiceMan::flushAll();
        MenuSndManager::stopAll();
        CTaskGame::stopVoice();
    }
    mPage.begin();

    mBgTex = CBgTex(0);

    if (mBgTex.load()) mBgTex.createLayout(); // PC version: another player is in a shop

    // Start with a fresh window.
    mCrystalWin = CMakeCrystalWin(this, mScene);

    mScene->addRenderCB(this, 0xD, 1);
    if (!mIsApart) mScene->setDrawEnabled(0);

    mEtherMakeTutorial = (getGameFlag(FLAG_TUTORIAL_ETHER_MAKE) != 0);
    if (!mIsApart) CMenuMiniMap2::requestClose();
}

#include "kyoshin/MenuUtil.hpp"

void CMenuMakeCrystal::Term() {
    CDeviceVI::waitForDrawDone();
    if (!mIsApart) CUICfManager::createMiniMap(); // PC version
    mScene->setDrawEnabled(1);
    mScene->removeRenderCB(this);
    mBgTex.release();
    mCrystalWin.term();
    sInstance = nullptr;
    mPage.end();
}

void CMenuMakeCrystal::Move() {
    if (CTaskGame::getInstance()->isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING))
        return;

    // PC version
    const cf::player_menus::Scope scope;
    const cf::player_menus::ForAllScope forAll(mIsForEverybody);
    const bool goesOn = mPage.update(mRemoveRequest);
    mCrystalWin.updatePlace();
    if (!goesOn) {
        if (mRemoveRequest) mCrystalWin.giveBack();
        return;
    }
    if (cf::player_menus::isApart()) mScene->setDrawEnabled(1); // also when another player has just joined
    if (cf::fights::areSeparate()) updatePartyList(1); // the shop of another player may have changed it

    if (mCrystalWin.isBusy() == 0) {
        CPad* pad = cf::CfGameManager::getCurrentPad();
        u32 btn;
        // Button bit depends on the controller type (classic vs Wii).
        if (cf::CfGameManager::isClassicController(-1)) {
            btn = (pad->mPressedButtonFlags >> PAD_INPUT_CLASSIC_X) & 1;
        } else {
            btn = (pad->mPressedButtonFlags >> PAD_INPUT_MINUS) & 1;
        }
        if (btn != 0) {
            CMainMenu* mainMenu = CMainMenu::getInstance();
            if (mainMenu != nullptr && !mIsForEverybody) { // PC version: else it is that of another player
                mainMenu->requestClose();
                playUISound(6);
            }
            mState = MENU_MAKE_CRYSTAL_END;
        }
    }

    switch (mState) {
    case MENU_MAKE_CRYSTAL_LOAD:
        stepLoad();
        break;
    case MENU_MAKE_CRYSTAL_BUILT:
        mState = MENU_MAKE_CRYSTAL_RUN;
        break;
    case MENU_MAKE_CRYSTAL_RUN:
        if (mCrystalWin.isFinished()) {
            mState = MENU_MAKE_CRYSTAL_END;
        }
        break;
    case MENU_MAKE_CRYSTAL_END:
        mRemoveRequest = true;
        break;
    }

    mBgTex.update();
    mCrystalWin.update();
}

void CMenuMakeCrystal::cbRenderBefore(CScn*) {
    if (CTaskGame::getInstance()->isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING))
        return;
    if (!isMenuEnabled())
        return;
    GXSetZMode(GX_DISABLE, GX_NEVER, GX_DISABLE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    const cf::player_menus::ForAllScope forAll(mIsForEverybody); // PC version
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [] {});
}

// Singleton instance of the crystal-crafting menu.
CMenuMakeCrystal* CMenuMakeCrystal::sInstance;

CMenuMakeCrystal* CMenuMakeCrystal::create(CProcess* parent, CScn* scene, bool isForEverybody) {
    if (sInstance != nullptr) {
        return nullptr;
    }

    CMenuMakeCrystal* menu = new (CWorkThreadSystem::getWorkMem()) CMenuMakeCrystal(scene);
    menu->mIsForEverybody = isForEverybody;
    menu->mUsesPageSlot = !isForEverybody || CMenuItem::isCreated();
    sInstance = menu;
    menu->Regist(parent, false);
    return sInstance;
}

bool CMenuMakeCrystal::isCreated() { return sInstance != nullptr; }
bool CMenuMakeCrystal::isForEverybody() { return sInstance != nullptr && sInstance->mIsForEverybody; }
bool CMenuMakeCrystal::usesPageSlot() { return sInstance == nullptr || sInstance->mUsesPageSlot; }
CScn* CMenuMakeCrystal::getScene() {
    CMenuMakeCrystal* p = CMenuMakeCrystal::sInstance;
    if (p != nullptr) {
        return p->mCrystalWin.getScene();
    }
    return nullptr;
}

void CMenuMakeCrystal::stepLoad() {
    if (mBgTex.isLoaded()) {
        mCrystalWin.init();
        mState = MENU_MAKE_CRYSTAL_BUILT;
    }
}
