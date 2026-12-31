#pragma once

#include <types.h>

#include "kyoshin/CBgTex.hpp"
#include "kyoshin/CTitleAHelp.hpp"
#include "kyoshin/IUICf.hpp"
#include "kyoshin/cf/Bestiary.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "kyoshin/menu/parts/CModelDispEnemy.hpp"
#include "monolib/scn/IScnRender.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/IWorkEvent.hpp"

#include <string>
#include <vector>

class CScn;

// PC version: the Bestiary in the main menu (cf::bestiary): the enemies of each area, with the spikes and drops of those that
// have been beaten. It draws itself, as the game has no layout for it.
class CMenuBestiary : public IUICf, public IWorkEvent, public IScnRender {
public:
    CMenuBestiary(CScn* scene);
    virtual ~CMenuBestiary();

    virtual void Init();
    virtual void Term();
    virtual void Move();
    virtual void cbRenderBefore(CScn* scene);
    virtual bool OnFileEvent(CEventFile* event);

    // For tests: "<map>/<row of the enemy, 0 while it is locked>/<page of the drops>/<whether its model is shown>/
    // <number of its drops>", empty until it takes buttons
    std::string getCursor() const;

    static CMenuBestiary* create(CProcess* parent, CScn* scene);
    static bool isCreated() { return sInstance != nullptr; }
    static ml::task_owner::PerOwner<CMenuBestiary*> sInstance;

private:
    enum State { STATE_LOADING, STATE_OPENING, STATE_INPUT, STATE_CLOSING };

    struct Area {
        int map = 0;
        std::vector<const cf::bestiary::Enemy*> enemies;
    };
    struct Gem {
        std::wstring name;
        TPLPalette* picture = nullptr;
    };
    struct Line {
        std::wstring name;
        double chance = 0.0;
        TPLPalette *plate = nullptr, *icon = nullptr;
        std::vector<Gem> gems; // a crystal, whose line goes across both columns
    };

    void collectAreas();
    void handleInput();
    void selectArea(int step);
    void selectEnemy(int step);
    void updateDetails();
    const cf::bestiary::Enemy* getSelected() const; // null while it is locked
    void drawPage(u8 alpha);
    void drawList(u8 alpha);
    void drawDetails(u8 alpha);
    void drawSpikes(const cf::bestiary::Enemy& enemy, u8 alpha);
    f32 drawDrops(const wchar_t* title, double alone, double inGroup, const std::vector<Line>& lines, f32 y, f32 rowHeight, u8 alpha);
    void drawLine(const Line& line, f32 x, f32 y, f32 width, f32 height, u8 alpha);
    void drawName(const char* name, f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha);
    void updateHelp();
    TPLPalette* getPicture(const char* name) const;
    TPLPalette* getPicture(u16 file) const; // a row of SYS_filelist, 0: none

    CScn* mScene;
    cf::player_menus::Page mPage{false};
    CBgTex mBgTex;
    CTitleAHelp mTitleAHelp;
    page_drawing::Archives mArchives;
    static constexpr int kIconFiles = 2;
    CFileHandle* mIconFiles[kIconFiles] = {}; // the pictures of items and of gems
    nw4r::lyt::ArcResourceAccessor* mIcons[kIconFiles] = {};
    cf::bestiary::Catalogue mCatalogue;
    CModelDispEnemy mModel;
    page_drawing::DisplayFont mDisplayFont; // for the title and the names
    const page_drawing::Pictures mPictures = [this](const char* name) { return mArchives.getPicture(name); };
    page_drawing::Pane mPanel;
    page_drawing::Layout mLayout;
    State mState = STATE_LOADING;
    int mAlpha = 0;
    int mFrame = 0; // for the cursor, which glows

    std::vector<Area> mAreas;
    int mArea = 0, mRow = 0, mTop = 0; // the first row that is shown
    bool mShowsSuperRare = false;
    std::vector<Line> mNormal, mRare, mSuperRare; // of the selected enemy
    const cf::bestiary::Enemy* mDetailed = nullptr; // whose drops these are
};
