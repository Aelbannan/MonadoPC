#pragma once

#include <types.h>
#include <nw4r/lyt.h>
#include <nw4r/math/math_types.h>

#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CSysWin.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/LoadoutConfirm.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/cf/LoadoutsApply.hpp"
#include "monado/loadouts.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/lib/CLayoutRegion.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

struct TPLPalette;

// The page of the loadouts of a character, over the menu that opened it. It is built like the Arts menu, from its
// frame (ArtsList.arc) and its grey pane (ArtsInfo.arc): the eight loadouts at the left, what is in the highlighted
// one at the right. The right side has the color and the parts of the menu that the category belongs to.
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

    // Begins to load the archives. Not needed in a Vanilla profile.
    void load();
    void teardown();

    bool isLoaded() const { return mLoaded && mConfirmWin.mReady; }
    bool isOpen() const { return mState != STATE_CLOSED; }
    bool isIdle() const { return !isOpen() || (mState == STATE_OPEN && !mConfirmWin.mOpened); }

    void open(u16 charId, monado::loadouts::Category category);
    void close();
    void update();
    // Over the menu: in split screen the background fills the half, and the page has the size of the other menus.
    // The title of the menu belongs over the page.
    void drawBackground(nw4r::lyt::DrawInfo* drawInfo);
    void draw(nw4r::lyt::DrawInfo* drawInfo);
    InputResult handleInput(cf::CfPadData* pad);

    // Helpers for consistent native titles and CTitleAHelp button-icon bars across all 4 screens.
    static const char* titleForCategory(monado::loadouts::Category category);
    static CTitleAHelp::CustomHelpItem openPromptHelpItem();
    static void applyOpenPromptHelp(CTitleAHelp& help);
    static void applyOverlayHelpBar(CTitleAHelp& help);

private:
    enum State {
        STATE_CLOSED = 0,
        STATE_IN = 1,
        STATE_OPEN = 2,
        STATE_OUT = 3,
    };

    enum Archive {
        ARC_FRAME,   // ArtsList.arc: the frame, portraits and arts
        ARC_PANE,    // ArtsInfo.arc: the grey pane
        ARC_BARS,    // EquipChange.arc: the bars of the worn items
        ARC_ITEM,    // ItemIcon.arc
        ARC_CRYSTAL, // CrystalIcon.arc
        ARC_SKILL,   // PassiveSkill.arc
        ARC_COUNT,
    };

    struct Look; // how a picture or a text is drawn

    void buildLayouts();
    void setupFrame();
    void setupPane();
    void setBodyTop(f32 top);
    void refresh();
    void refreshList();
    void refreshPreview();
    void showGear(const cf::loadouts::SlotPreview& p);
    void showArts(const cf::loadouts::SlotPreview& p);
    void showSkills(const cf::loadouts::SlotPreview& p);
    void showCharacter(const cf::loadouts::SlotPreview& p);
    void moveCursor(int slot);
    void placeCursor();
    void openConfirm(kyoshin::loadout_confirm::Pending pending);
    void placeConfirmCursor();
    void commitSave(int slot);
    void commitClear(int slot);
    void triggerRowFlash();
    void applyFade();
    // Equipment has the blue of the item boxes, arts and skills the sand color of the Arts menu.
    bool isBodyBlue() const {
        return mCategory == monado::loadouts::Category::Gear || mCategory == monado::loadouts::Category::Character;
    }
    u32 getBodyTextColor() const;

    void clearContent();
    TPLPalette* findTexture(Archive archive, const char* name);
    nw4r::lyt::Pane* addPicture(TPLPalette* texture, f32 x, f32 y, f32 w, f32 h, const Look& look);
    nw4r::lyt::Pane* addPicture(Archive archive, const char* name, f32 x, f32 y, f32 w, f32 h, const Look& look);
    // x is the edge or the middle that `align` names. A text that is too long becomes narrower.
    void addText(const std::string& text, f32 x, f32 y, f32 width, int align, u32 color, f32 scale = 0.83f);
    void addHeading(const std::string& text, f32 x, f32 y, f32 width);
    void addFooter(const std::string& text);
    void addEquipBar(const cf::loadouts::EquipPreview& piece, int kind, f32 x, f32 y);
    void addGemBar(const cf::loadouts::GemPreview& gem, f32 x, f32 y);
    void addGem(const cf::loadouts::GemPreview& gem, f32 x, f32 y, f32 size);
    void addArt(const cf::loadouts::ArtPreview& art, f32 x, f32 y, f32 scale, bool isOnBand);
    void addSkill(const cf::loadouts::SkillPreview& skill, f32 x, f32 y, f32 scale);
    void addTreeName(int branch, f32 x, f32 y, f32 scale);

    CLayoutRegion mMemRegion;
    CLayoutRegion mContentRegion; // frame heap cleared on every refresh so dynamic panes never leak
    CFileHandle* mFiles[ARC_COUNT];
    nw4r::lyt::ArcResourceAccessor* mArcs[ARC_COUNT];
    bool mArcDone[ARC_COUNT];
    int mStartingArc; // the archive that readFile is called for, which can finish before it returns; -1 none
    CBgTex mBgTex;
    bool mBgUsed;
    nw4r::lyt::Layout* mFrameLayout;
    nw4r::lyt::Layout* mPaneLayout;
    nw4r::lyt::Pane* mContentParent;
    std::vector<nw4r::lyt::Pane*> mContent; // the pictures and texts that are made again with each change
    nw4r::lyt::Pane* mFlashPane;
    CCur18 mCur;
    CSysWin mConfirmWin;
    CCur18 mConfirmCur;
    State mState;
    bool mReady;
    bool mLoaded;
    bool mRegionCreated;
    u16 mCharId;
    monado::loadouts::Category mCategory;
    int mSlot;
    int mFlashFrames;
    f32 mFade; // 0 hidden, 1 shown
    kyoshin::loadout_confirm::State mConfirm;
    std::string mMessage; // instead of the footer, after something could not be applied
};
