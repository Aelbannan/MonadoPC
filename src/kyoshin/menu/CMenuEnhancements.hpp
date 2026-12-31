#pragma once

#include <types.h>

#include <nw4r/lyt.h>

#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/IUICf.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monado/shared_settings.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

class CScn;

// PC version: the page of the main menu with the settings of this version that one changes while playing
// (monado::shared_settings). The F1 menu has all of them. A change counts at once. It has the whole screen, as the game's
// own options: the settings are for everybody.
class CMenuEnhancements : public IUICf, public IWorkEvent, public IScnRender {
public:
    CMenuEnhancements(CScn* scene);
    virtual ~CMenuEnhancements();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);
    virtual bool OnFileEvent(CEventFile* event);

    static CMenuEnhancements* create(CProcess* parent, CScn* scene);
    static bool isCreated() { return sInstance != nullptr; }
    static CMenuEnhancements* sInstance;

    // For tests: "enhancements/<key>/<value>" of the selected row, or empty while the page does not listen
    std::string getCursor() const;

private:
    enum State { STATE_LOADING, STATE_OPENING, STATE_INPUT, STATE_CLOSING };

    void handleInput();
    void moveCursor(int step);
    void changeValue(int direction);
    void drawPage(u8 alpha);
    void drawList(u8 alpha);
    void drawHelp(u8 alpha);

    CScn* mScene;
    CBgTex mBgTex;
    CTitleAHelp mTitleAHelp;
    page_drawing::Archives mArchives;
    const page_drawing::Pictures mPictures = [this](const char* name) { return mArchives.getPicture(name); };
    page_drawing::Pane mPanel;
    page_drawing::Layout mLayout;
    State mState = STATE_LOADING;
    int mAlpha = 0;
    int mFrame = 0; // for the cursor, which glows

    std::vector<const monado::shared_settings::Setting*> mRows;
    int mRow = 0;
    int mScroll = 0;
};
