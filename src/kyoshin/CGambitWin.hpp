#pragma once

#include <types.h>
#include <nw4r/lyt.h>
#include <nw4r/math/math_types.h>

#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "monado/gambits.hpp"
#include "monolib/device/CFileHandle.hpp"
#include "monolib/lib/CLayoutRegion.hpp"
#include "monolib/work/CEventFile.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

struct TPLPalette;

// The page of the gambits of a character, over the Party screen: the rules by which the game fights with the character.
// It is built like CLoadoutWin, from the frame (ArtsList.arc) and the grey pane (ArtsInfo.arc) of the Arts menu. At the
// left are the loadout, the presets and its rules, at the right what the highlighted line means. Loadouts, conditions
// and actions are chosen from a list that opens over the rules, the picker. The loadout "Default" can only be read.
class CGambitWin : public IWorkEvent {
public:
    enum InputResult {
        INPUT_NONE = 0,
        INPUT_CLOSED = 1,
    };

    CGambitWin();
    virtual ~CGambitWin();
    virtual bool OnFileEvent(CEventFile* pEventFile);

    // Begins to load the archives. Not needed in a Vanilla profile.
    void load();
    void teardown();

    bool isLoaded() const { return mLoaded; }
    bool isOpen() const { return mState != STATE_CLOSED; }

    void open(u16 charId);
    void close(); // keeps the changes
    void commit(); // keeps the changes; the page stays open
    void update();
    // Over the menu, see CLoadoutWin. The title of the menu belongs over the page.
    void drawBackground(nw4r::lyt::DrawInfo* drawInfo);
    void draw(nw4r::lyt::DrawInfo* drawInfo);
    InputResult handleInput(cf::CfPadData* pad);

    static const char* getTitle() { return "Gambits"; }
    void applyHelpBar(CTitleAHelp& help) const; // the buttons of the highlighted line

private:
    enum State {
        STATE_CLOSED = 0,
        STATE_IN = 1,
        STATE_OPEN = 2,
        STATE_OUT = 3,
    };

    enum Archive {
        ARC_FRAME, // ArtsList.arc: the frame, portraits and arts
        ARC_PANE,  // ArtsInfo.arc: the grey pane
        ARC_COUNT,
    };

    enum Row {
        ROW_LOADOUT = 0,
        ROW_PRESET = 1,
        ROW_RULES = 2, // the first of kMaxRules
        ROW_COUNT = ROW_RULES + monado::gambits::kMaxRules,
    };

    enum Column {
        COLUMN_CONDITION = 0,
        COLUMN_CONDITION2 = 1, // the optional second condition
        COLUMN_ACTION = 2,
    };

    enum Picker {
        PICKER_NONE,
        PICKER_LOADOUT,
        PICKER_CONDITION, // the first or the second one, as the column says
        PICKER_ACTION,
    };

    struct Look; // how a picture is drawn
    struct Icon; // pictures over each other

    struct Entry { // a line of the picker
        int value; // the slot, the condition or the action; -1 for the title of a group
        std::string text;
    };

    struct PickerPlace { // beside or under the value that is chosen
        f32 left;
        f32 right;
        f32 top;
    };

    // Lines that scroll. Their panes are made for the place that they have while the list is at its start, and moved
    // from there. Lines that leave the list fade out, so that nothing has to be clipped.
    struct ScrollList {
        struct MovingPane {
            nw4r::lyt::Pane* pane;
            f32 y;
            u8 alpha;
            int line; // -1 for the thumb of the bar
        };

        f32 topY = 0.0f; // the upper edge
        f32 lineHeight = 0.0f;
        int visible = 0; // lines
        int count = 0;
        int target = 0; // the line that is to be the first one
        f32 pos = 0.0f; // the one that is; moves to the target
        f32 thumbStep = 0.0f; // how far the thumb moves for a line
        std::vector<MovingPane> panes;

        f32 getBaseY(int line) const { return topY - (static_cast<f32>(line) + 0.5f) * lineHeight; }
        f32 getY(int line) const { return getBaseY(line) + pos * lineHeight; }
        f32 getTargetY(int line) const { return getBaseY(line) + static_cast<f32>(target) * lineHeight; }
        // The lines that are seen until the target is reached
        int getFirst() const;
        int getLast() const;
        void show(int line);
        void jump() { pos = static_cast<f32>(target); }
        bool step();
        void place();
    };

    struct Art {
        u16 baseId = 0; // pictures in ArtsList.arc
        u16 iconId = 0; // 0 if there is no art
        std::string name;
    };

    void buildLayouts();
    void setupFrame();
    void setupPane();
    void refresh();
    void refreshList();
    void refreshInfo();
    void refreshPicker();
    void refreshPickerInfo();
    void showRule(const monado::gambits::Rule& rule);
    // These return the place for the next heading.
    f32 showCondition(monado::gambits::Condition condition, f32 y);
    f32 showCondition2(monado::gambits::Condition condition, f32 y);
    f32 showAction(monado::gambits::Action action, f32 y);
    f32 showPart(const std::string& title, const Icon& icon, const char* description, f32 y);
    void showLoadout(int slot);
    void addFooter(const std::string& text);
    void moveCursor(int row);
    void placeCursor();
    void flashRow();
    void applyFade();

    bool isRuleRow() const { return mRow >= ROW_RULES; }
    bool isReadOnly() const; // the loadout in use is the one that cannot be changed
    bool isSecondCondition() const { return mColumn == COLUMN_CONDITION2; }
    f32 getRowY(int row) const;
    static f32 getRowHeight(int row);

    void readArts();
    const Art* findArt(monado::gambits::Action action) const; // nullptr if the action is no art of a slot
    std::string getActionText(monado::gambits::Action action) const;

    static PickerPlace getPickerPlace(Picker picker);
    std::string getPickerTitle() const;
    void openPicker(Picker picker);
    void closePicker();
    void showPick(); // scrolls to the highlighted line
    void choose(); // the highlighted line of the picker
    void movePicker(int delta);
    void movePickerGroup(int delta); // to the first line of the next group
    void handlePickerInput(u32 turbo, u32 pressed, u32 confirmBtn, u32 cancelBtn, u32 previousBtn, u32 nextBtn);

    void setColumn(int column);
    // These return false if the loadout cannot be changed.
    bool setCondition(monado::gambits::Condition condition);
    bool setCondition2(monado::gambits::Condition condition);
    bool setAction(monado::gambits::Action action);
    void changeValue(int delta); // of the lines above the rules
    void changeLoadout(int slot); // keeps the changes to the one before
    bool refuseReadOnly(); // whether the loadout cannot be changed; then it says so
    void switchToEditableLoadout();
    void toggleRule();
    void clearRule();
    void moveRule(int delta);
    void applyPreset();
    void refuse(const char* message = "");

    void clearContent();
    void addPane(nw4r::lyt::Pane* pane);
    TPLPalette* findTexture(const char* name); // in the archives of the page and the one of all menus
    // (u0, v0) to (u1, v1) is the part of the texture that is shown.
    nw4r::lyt::Pane* addPicture(const char* texture, f32 x, f32 y, f32 w, f32 h, const Look& look, f32 u0 = 0.0f,
                                f32 v0 = 0.0f, f32 u1 = 1.0f, f32 v1 = 1.0f);
    // A plate with round corners; a pill if the radius is half of its height.
    void addPlate(f32 left, f32 right, f32 y, f32 height, f32 radius, const GXColorS10& color, u8 alpha = 255);
    void addPill(f32 left, f32 right, f32 y, f32 height, const GXColorS10& color, u8 alpha = 255);
    void addLine(f32 left, f32 right, f32 y, const GXColorS10& color, u8 alpha);
    void addScrollBar(ScrollList& list, f32 x);
    // x is the edge or the middle that `align` names. A text that is too long becomes narrower.
    void addText(const std::string& text, f32 x, f32 y, f32 width, int align, u32 color, f32 scale = 0.83f);
    // Breaks the text into lines; returns the place of the line after it.
    f32 addParagraph(const std::string& text, f32 y, u32 color, f32 lineHeight = 18.0f);
    void addHeading(const std::string& text, f32 y);
    void addTopValue(const std::string& text, int row);
    void addRuleValue(const std::string& text, const Icon& icon, f32 left, f32 right, int row, bool isFocused, u32 color,
                      u8 iconAlpha);
    void addCondition2(monado::gambits::Condition condition, int row, bool isSelected, bool isFocused, u32 color, u8 iconAlpha);

    static Icon getIcon(monado::gambits::Condition condition);
    Icon getIcon(monado::gambits::Action action) const;
    Icon getArtIcon(const Art& art) const;
    void addIcon(const Icon& icon, f32 x, f32 y, f32 size, u8 alpha = 255);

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
    std::vector<nw4r::lyt::Pane*> mFlashPanes;
    ScrollList mRules;
    ScrollList mPicks; // the lines of the picker
    ScrollList* mFilledList; // the list that new pictures and texts belong to; nullptr if they do not scroll
    int mFilledLine;
    CCur18 mCur;
    State mState;
    bool mLoaded;
    bool mRegionCreated;
    u16 mCharId;
    monado::gambits::CharacterConfig mCfg; // the active loadout as the page shows it; commit makes it count
    monado::gambits::Preset mPreset;
    Art mArts[8]; // in the slots of the battle palette
    Art mTalentArt;
    int mRow;
    int mColumn;
    Picker mPicker;
    std::vector<Entry> mEntries; // of the picker
    int mPick; // the highlighted one
    int mFlashFrames;
    f32 mFade; // 0 hidden, 1 shown
    std::string mMessage; // at the bottom of the info, until the next button; can have two lines
};
