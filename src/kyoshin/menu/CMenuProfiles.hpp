#pragma once

#include <types.h>

#include <nw4r/lyt.h>

#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/IUICf.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monado/profiles.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

class CScn;

// PC version: the page of the title screen on which the player chooses, makes and copies profiles (monado::profiles). It
// only says which one was chosen: CTaskGame changes to it, as the title screen has to look at the saves again.
class CMenuProfiles : public IUICf, public IWorkEvent, public IScnRender {
public:
    CMenuProfiles(CScn* scene);
    virtual ~CMenuProfiles();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);
    virtual bool OnFileEvent(CEventFile* event);

    static CMenuProfiles* create(CProcess* parent, CScn* scene);
    static bool isCreated() { return sInstance != nullptr; }
    static CMenuProfiles* sInstance;

    // The profile that was chosen on the page that was open last, or an empty string. Only once.
    static std::string takeChoice();

    // For tests: "profiles/<id or new>", with "/use", "/copy", "/delete", "/delete/cancel", "/delete/confirm",
    // "/vanilla" or "/enhanced" behind it while the player chooses one of these, or empty while the page does not listen
    std::string getCursor() const;

private:
    enum State { STATE_LOADING, STATE_OPENING, STATE_INPUT, STATE_CLOSING };
    enum class Action { Use, Copy, Delete, CreateVanilla, CreateEnhanced };

    void handleInput();
    void refresh(); // the list and what goes with the selected row
    void moveCursor(int step);
    void decide();
    void run(Action action);
    void leave();
    bool isNewRow() const { return mRow == static_cast<int>(mProfiles.size()); }

    void drawPage(u8 alpha);
    void drawList(u8 alpha);
    void drawDetails(u8 alpha);

    static std::string sChoice;

    CScn* mScene;
    CBgTex mBgTex;
    CTitleAHelp mTitleAHelp;
    page_drawing::Archives mArchives;
    const page_drawing::Pictures mPictures = [this](const char* name) { return mArchives.getPicture(name); };
    page_drawing::Pane mPanel;
    page_drawing::Layout mLayout;
    State mState = STATE_LOADING;
    int mAlpha = 0;
    int mFrame = 0;

    std::vector<monado::profiles::Profile> mProfiles;
    std::string mCurrent; // id
    int mRow = 0;         // one of them, or the one after the last for a new profile
    int mTopRow = 0;
    bool mIsChoosing = false; // among the actions
    bool mIsConfirmingDelete = false;
    bool mConfirmDelete = false; // false = Cancel, true = Delete
    std::vector<Action> mActions; // for the selected row
    int mAction = 0;
    int mSaves = 0;
    const wchar_t* mMessage = nullptr; // about the last action
    bool mIsError = false;
};
