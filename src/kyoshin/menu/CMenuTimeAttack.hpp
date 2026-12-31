#pragma once

#include <types.h>

#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/IUICf.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/IWorkEvent.hpp"

class CScn;

// PC version: the page of Time Attack (cf::time_attack). At the portal it tells about the challenge and begins it, and
// after a victory it has the results. It draws itself, as the game has no layout for it.
class CMenuTimeAttack : public IUICf, public IWorkEvent, public IScnRender {
public:
    enum class Mode { Entry, Results };

    CMenuTimeAttack(CScn* scene, Mode mode);
    virtual ~CMenuTimeAttack();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);
    virtual bool OnFileEvent(CEventFile* event);

    static CMenuTimeAttack* create(CProcess* parent, CScn* scene, Mode mode);
    static bool isCreated() { return sInstance != nullptr; }

private:
    enum State { STATE_LOADING, STATE_OPENING, STATE_INPUT, STATE_CLOSING };

    static CMenuTimeAttack* sInstance;

    void handleInput();
    void close();
    void drawPage(u8 alpha);
    void drawEntry(u8 alpha);
    void drawResults(u8 alpha);

    CScn* mScene;
    Mode mMode;
    cf::player_menus::Page mPage{false};
    CBgTex mBgTex;
    CTitleAHelp mTitleAHelp;
    page_drawing::Archives mArchives;
    const page_drawing::Pictures mPictures = [this](const char* name) { return mArchives.getPicture(name); };
    page_drawing::Pane mPanel;
    page_drawing::Layout mLayout;
    State mState = STATE_LOADING;
    int mAlpha = 0;
    int mFrame = 0; // for the cursor, which glows
    bool mIsStarting = false;
};
