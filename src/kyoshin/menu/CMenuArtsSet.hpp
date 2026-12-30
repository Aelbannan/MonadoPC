#pragma once

#include "kyoshin/cf/PlayerMenus.hpp" // PC version

#include "kyoshin/CArtsList.hpp"
#include "kyoshin/IUICf.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/CLoadoutWin.hpp"
#include "kyoshin/cf/object/CfObjectObj.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"

// Arts menu: background, title bar and the arts list.
class CMenuArtsSet : public IUICf, public IScnRender {
public:
    CMenuArtsSet(CScn* scene)
        : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mList(), mState(0),
          mTimer(0.0f) {}
    virtual ~CMenuArtsSet();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);

    static CMenuArtsSet* create(CProcess* parent, CScn* scene);
    static bool isCreated();

    void handleInput();
    void switchToPrevPc();
    void switchToNextPc();
    void cancel();
    void leaveMainMenu();
    static ml::task_owner::PerOwner<CMenuArtsSet*> sInstance; // PC version: one for each player

    cf::player_menus::Page mPage{false}; // PC version
    CScn* mScene;           // 0x5C
    CBgTex mBgTex;          // 0x60
    CTitleAHelp mTitleAHelp; // 0x80
    CArtsList mList;        // 0xB8
    CLoadoutWin mLoadoutWin; // PC version: native Arts Loadouts overlay
    // mState (name-guess): CLOSED when the button for the main menu was pressed
    enum State {
        STATE_LOADING = 0,
        STATE_OPENING = 1,
        STATE_SELECT = 2,
        STATE_CLOSING = 3,
        STATE_CLOSED = 4
    };

    u8 mState;              // 0x360
    float mTimer;           // 0x364
};
