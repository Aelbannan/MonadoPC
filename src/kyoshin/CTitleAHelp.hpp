#pragma once

#include <types.h>

#include "monolib/lib/CLayoutRegion.hpp"
#include "monolib/work/IWorkEvent.hpp"
#include "revolution/gx/GXTypes.h"

#include <nw4r/lyt.h>
#include "kyoshin/CColorS10.hpp"

// PC version: a row of the button help with only the button that decides. See sTitleAHelpRowTable.
constexpr u8 HELP_ROW_DECIDE = 0x44;

// The bar with the title of a menu and the help for its buttons.
class CTitleAHelp : public IWorkEvent {
public:
    CTitleAHelp(char*, u8);
    virtual ~CTitleAHelp();
    void load();
    void updateHelp();
    void drawHelp(nw4r::lyt::DrawInfo*);
    void teardown();
    bool isInitialized();
    bool isVisible();
    bool isIdle();
    void beginOpen();
    void beginClose();
    void reopenFromClose();
    void markReplayClose();
    void setNameText(char*);
    // PC version: `text` replaces that of the first button, for pages that the game does not have.
    void layoutHelpRow(u8, const char* text = nullptr);
    // PC version: append a button-icon + label entry to the current help row, or override the whole bar.
    struct CustomHelpItem {
        u16 kyeassignRow = 0;       // row of MNU_kyeassign to read button icon from (used if texName == nullptr)
        const char* label = nullptr;
        const char* texName = nullptr; // optional direct TPL name in CUICfManager (e.g. "mf00_com00_btn34.tpl")
    };
    void setExtraHelp(u16 kyeassignRow, const char* label, const char* texName = nullptr);
    void clearExtraHelp();
    void setCustomHelp(const CustomHelpItem* items, int count);
    void clearCustomHelp();
    void setTitleVisible(bool visible);
    void setInfoText(char*);
    void setCautionVisible(bool visible);
    void setVisible(bool visible);
    void applyPaneTevColors();
    void applyPaneTevColorsAlt();
    void stepIn();
    void stepChange();
    void stepChangeBack();
    void stepOut();
    virtual bool OnFileEvent(CEventFile* pEventFile) override;

    CLayoutRegion mMemRegion;
    CFileHandle* mFileHandle;
    nw4r::lyt::ArcResourceAccessor* mArcResourceAccessor;
    nw4r::lyt::Layout* mLayout;
    nw4r::lyt::AnimTransform* mAnimIn; // "_in"
    nw4r::lyt::AnimTransform* mAnimChange; // "_change"
    bool mVisible; // false until the layout is built, and while the help is switched off
    s32 mState; // a State
    char* mName; // the title
    u8 mHelpId; // row of the key help shown
    bool mReady;
    bool mIdle; // no animation runs
    u8 mReplaying; // opens again once it is closed (name-guess)
    // PC version: extra or custom button-icon help entries
    CustomHelpItem mExtraHelp;
    CustomHelpItem mCustomHelp[6];
    int mCustomHelpCount = 0;
    // Named after the animation that runs (name-guess).
    enum State {
        TITLE_HELP_CLOSED = 0,
        TITLE_HELP_IN = 1,
        TITLE_HELP_CHANGE = 2,
        TITLE_HELP_OPEN = 3,
        TITLE_HELP_CHANGE_BACK = 4,
        TITLE_HELP_OUT = 5
    };
};
