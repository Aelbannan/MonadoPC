#pragma once

#include <types.h>

#include <monolib/work/CProcess.hpp>
#include <monolib/scn/IScnRender.hpp>
#include "kyoshin/IUICf.hpp"
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CPartyStateWin.hpp"
#include "kyoshin/cf/PlayerMenus.hpp" // PC version

// The menu that changes the party.
class CMenuPTState : public IUICf, public IScnRender {
public:
    CMenuPTState(CScn* scene);
    virtual ~CMenuPTState();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);

    static CMenuPTState* create(CProcess* parent, CScn* scene);
    static bool isCreated();
    static ml::task_owner::PerOwner<CMenuPTState*> sInstance; // PC version: one for each player

    void fillScreen(bool fills); // PC version: without another player the page hides the field and stops the residents

    cf::player_menus::Page mPage{false}; // PC version
    bool mFillsScreen = false; // PC version
    CScn* mScene;  // 0x5C
    CBgTex mBgTex;                 // 0x60
    CPartyStateWin mPartyStateWin; // 0x80
    u8 mPhase;                // 0x6C6C

    enum Phase {
        MENU_PT_PHASE_LOADING = 0,
        MENU_PT_PHASE_OPENING = 1,
        MENU_PT_PHASE_INPUT = 2,
        MENU_PT_PHASE_CLOSED = 3
    };
};
