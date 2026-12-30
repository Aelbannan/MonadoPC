#pragma once

#include <types.h>
#include <nw4r/lyt.h>
#include <nw4r/math/math_types.h>

#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/CScrollBar.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "monado/loadouts.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/lib/CLayoutRegion.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

// Reusable native nw4r Loadouts overlay window, repurposing Option.arc (mf85_opt00_opt00.brlyt).
// Supports 8 scrollable slots per character per category, L/R preset names, warm dimmed backdrop,
// native button-icon prompts, confirm glow, and 2-row icon+text previews (weapon + gem icons).
class CLoadoutWin : public IWorkEvent {
public:
    enum InputResult {
        INPUT_NONE = 0,
        INPUT_CLOSED = 1,
        INPUT_APPLIED = 2,
        INPUT_APPLIED_GEAR_CHANGED = 3,
    };

    CLoadoutWin();
    virtual ~CLoadoutWin();
    virtual bool OnFileEvent(CEventFile* pEventFile);

    // Begin async load of Option.arc + icon archives. Safe to skip when config.loadouts is false.
    void load();
    void teardown();

    bool isReady() const { return mReady; }
    bool isLoaded() const { return mLoaded; }
    bool isOpen() const { return mState != STATE_CLOSED; }
    bool isIdle() const { return mIdle; }

    void open(u16 charId, monado::loadouts::Category category);
    void close();
    void update();
    void draw(nw4r::lyt::DrawInfo* drawInfo);
    InputResult handleInput(cf::CfPadData* pad);

    // Helpers for consistent native titles and CTitleAHelp button-icon bars across all 4 screens.
    static const char* titleForCategory(monado::loadouts::Category category);
    static void applyOpenPromptHelp(CTitleAHelp& help);
    static void applyOverlayHelpBar(CTitleAHelp& help);

private:
    static constexpr int kVisibleRows = 7;

    enum State {
        STATE_CLOSED = 0,
        STATE_IN = 1,
        STATE_INFO_IN = 2,
        STATE_OPEN = 3,
        STATE_INFO_OUT = 4,
        STATE_OUT = 5,
    };

    enum LoadingKind {
        LOAD_NONE = 0,
        LOAD_OPTION = 1,
        LOAD_QST_WIN = 2,
        LOAD_ITEM_ICON = 3,
        LOAD_CRYSTAL_ICON = 4,
        LOAD_ARTS_ICON = 5,
        LOAD_SKILL_ICON = 6,
    };

    int selectedSlot() const { return mTopRow + mCursorRow; }
    void ensureMemRegion();
    void bindInAnim();
    void bindInfoAnim();
    void drawBackdrop(nw4r::lyt::DrawInfo* drawInfo);
    void refreshRows();
    void refreshPreview();
    void updateRowFlash();
    void triggerRowFlash(int visibleRow);
    void placeCursor();
    void syncScrollBar();
    void setCommentText(const std::string& text);
    void clearPreviewIcons();
    bool addPreviewIcon(nw4r::lyt::Pane* parent, nw4r::lyt::ArcResourceAccessor* acc, const char* tplName,
                        f32 x, f32 y, f32 w, f32 h, bool dimmed = false);

    CLayoutRegion mMemRegion;
    CFileHandle* mFileHandle;
    CFileHandle* mBgFile;
    CFileHandle* mItemIconFile;
    CFileHandle* mCrystalIconFile;
    CFileHandle* mArtsIconFile;
    CFileHandle* mSkillIconFile;
    nw4r::lyt::ArcResourceAccessor* mArcAccessor;
    nw4r::lyt::ArcResourceAccessor* mBgArcAcc;
    nw4r::lyt::ArcResourceAccessor* mItemIconAcc;
    nw4r::lyt::ArcResourceAccessor* mCrystalIconAcc;
    nw4r::lyt::ArcResourceAccessor* mArtsIconAcc;
    nw4r::lyt::ArcResourceAccessor* mSkillIconAcc;
    nw4r::lyt::Layout* mLayout;
    nw4r::lyt::Layout* mBgLayout;
    nw4r::lyt::Pane* mBgWinPane;
    nw4r::lyt::AnimTransform* mAnimIn;
    nw4r::lyt::AnimTransform* mAnimInfoIn;
    std::vector<nw4r::lyt::Picture*> mPreviewPanes;
    CCur18 mCur;
    CScrollBar mScrollBar;
    State mState;
    bool mReady;
    bool mLoaded;
    bool mIdle;
    bool mRegionCreated;
    LoadingKind mLoadingKind;
    u16 mCharId;
    monado::loadouts::Category mCategory;
    int mTopRow;
    int mCursorRow;
    int mFlashRow;
    int mFlashFrames;
    f32 mDimAlpha;
    std::string mWarningOverride;
};
