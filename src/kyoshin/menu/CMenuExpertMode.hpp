#pragma once

#include <types.h>

#include <nw4r/lyt.h>

#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/IUICf.hpp"
#include "kyoshin/cf/ExpertMode.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <vector>

class CScn;

// PC version: the page of Expert Mode in the main menu (cf::expert_mode), on which the levels of the characters go up and
// down. The first player sees the whole party, another one only their own character. The game has no layout for it, so it
// draws itself, with the panels, cursors and number fonts of the others.
class CMenuExpertMode : public IUICf, public IWorkEvent, public IScnRender {
public:
    CMenuExpertMode(CScn* scene);
    virtual ~CMenuExpertMode();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);
    virtual bool OnFileEvent(CEventFile* event);

    // Whom the page is about, the level chosen for them, and what they would have there
    int getCharacter() const { return mCharacter; }
    int getTarget() const { return mTarget; }
    const cf::expert_mode::Preview& getPreview() const { return mPreview; }

    static CMenuExpertMode* create(CProcess* parent, CScn* scene);
    static bool isCreated();
    static ml::task_owner::PerOwner<CMenuExpertMode*> sInstance;

private:
    enum State { STATE_LOADING, STATE_OPENING, STATE_INPUT, STATE_CLOSING };

    // What the page shows, from the last Move
    struct Member {
        int character = 0;
        int level = 0;
        TPLPalette* face = nullptr;
    };

    void handleInput();
    void updateMembers();
    TPLPalette* getFace(int character);
    void select(int step);
    void moveTarget(int step);
    void decide();
    void sayCatchphrase();
    f32 getFlash() const;
    void drawPage(u8 alpha);
    void drawArrow(f32 x, f32 y, int direction, bool isActive, u8 alpha);
    void drawChange(f32 x, f32 y, u8 alpha);
    void drawMembers(u8 alpha);
    void drawTarget(u8 alpha);
    void drawStats(u8 alpha);

    CScn* mScene;
    cf::player_menus::Page mPage{false};
    CBgTex mBgTex;
    CTitleAHelp mTitleAHelp;
    page_drawing::Archives mArchives;
    const page_drawing::Pictures mPictures = [this](const char* name) { return mArchives.getPicture(name); };
    page_drawing::Pane mPanel;
    page_drawing::Layout mLayout;
    State mState = STATE_LOADING;
    int mAlpha = 0;
    int mFrame = 0; // for the cursors, which glow

    int mFlash = 0; // frames that what a change of the level has changed still stands out
    cf::expert_mode::Stats mStatsBefore = {}; // that change

    int mCatchphrase = -1; // which one of theirs somebody said last about a change
    int mVoiceSlot = -1; // where that plays, and as what: the same line can also come from a fight in the other half
    u32 mVoiceHandle = static_cast<u32>(-1);

    std::vector<Member> mMembers;
    int mCharacter = 0; // the selected one. 0: nobody
    int mShownLevel = 0; // of that one, when mTarget was chosen
    int mTarget = 0;
    bool mCanChange = false;
    cf::expert_mode::Preview mCurrent, mPreview;
    bool mCanLower = false, mCanRaise = false;
};
