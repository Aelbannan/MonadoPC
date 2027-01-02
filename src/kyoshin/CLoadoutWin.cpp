#include "kyoshin/CLoadoutWin.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/util/MemManager.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

using monado::loadouts::Category;
using nw4r::math::VEC2;
using nw4r::math::VEC3;

// All places are in the units of the pane nul_proportion of the menus: about 405 to each side, 228 up and down.
struct CLoadoutWin::Look {
    u8 alpha = 255;
    GXColorS10 black = {0, 0, 0, 0};
    GXColorS10 white = {255, 255, 255, 255};
    u32 top = 0xffffffff; // corner colors
    u32 bottom = 0xffffffff;
};

namespace {

constexpr int kFlashFrames = 20;
constexpr f32 kFadeStep = 1.0f / 8.0f;

const char* const kArchiveNames[] = {
    "menu/jp/ArtsList.arc",     "menu/jp/ArtsInfo.arc",        "menu/jp/EquipChange.arc",
    "menu/jp/tpl/ItemIcon.arc", "menu/jp/tpl/CrystalIcon.arc", "menu/jp/PassiveSkill.arc",
};

enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

// The grey pane with the list
constexpr f32 kPaneLeft = -360.0f;
constexpr f32 kPaneRight = -72.0f;
constexpr f32 kPaneMiddle = (kPaneLeft + kPaneRight) / 2.0f;
constexpr f32 kPaneY = -14.0f;
constexpr f32 kPaneShadow = 23.0f; // how much wider the window is than what is seen of it
constexpr f32 kRowTop = 92.0f;
constexpr f32 kRowHeight = 31.0f;

// The colored body
constexpr f32 kBodyLeft = -64.0f;
constexpr f32 kBodyRight = 368.0f;
constexpr f32 kBodyWidth = kBodyRight - kBodyLeft;
constexpr f32 kBodyMiddle = (kBodyLeft + kBodyRight) / 2.0f;
constexpr f32 kBodyBottom = -164.0f;
constexpr f32 kBodyTop = 100.0f;
constexpr f32 kBodyTopArts = 72.0f; // as in the Arts menu, under the slots
constexpr f32 kBandY = 119.0f;      // of the dark band over the body
constexpr f32 kFooterY = -147.0f;

// The two columns of bars
constexpr f32 kBarWidth = 203.0f;
constexpr f32 kColumnLeft = 49.0f;
constexpr f32 kColumnRight = 257.0f;

constexpr u32 kTextLight = 0xfffffaff;
constexpr u32 kTextFaint = 0xfffffa90;
constexpr u32 kTextBrown = 0x483a21ff; // on the grey pane
constexpr u32 kTextBrownFaint = 0x483a2180;

const GXColorS10 kGrey = {141, 138, 134, 255}; // stripes and lines of the grey panes
const GXColorS10 kDark = {63, 61, 58, 255};    // bands and lines on dark or colored ground

const char* const kGemTextures[] = {
    "mf00_reg30_crys00.tpl", "mf00_reg30_crys01.tpl", "mf00_reg30_crys02.tpl", "mf00_reg30_crys03.tpl",
    "mf00_reg30_crys04.tpl", "mf00_reg30_crys05.tpl", "mf00_reg30_crys06.tpl",
};

const char* getGemTexture(int element) {
    const bool hasElement = element >= cf::ELEMENT_FIRE && element <= cf::ELEMENT_EARTH;
    return kGemTextures[hasElement ? element - cf::ELEMENT_FIRE + 1 : 0];
}

nw4r::lyt::Pane* find(nw4r::lyt::Layout* layout, const char* name) {
    return layout->GetRootPane()->FindPaneByName(name, true);
}

void hide(nw4r::lyt::Layout* layout, const char* name) {
    if (nw4r::lyt::Pane* pane = find(layout, name)) {
        pane->SetVisible(false);
    }
}

// Hides the panes in `parent` except those of `names`.
void keepOnly(nw4r::lyt::Pane* parent, std::initializer_list<const char*> names) {
    if (parent == nullptr) return;
    nw4r::lyt::PaneList& children = parent->GetChildList();
    for (auto it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
        it->SetVisible(std::any_of(names.begin(), names.end(),
                                   [&](const char* name) { return std::strcmp(name, it->GetName()) == 0; }));
    }
}

// So that the alpha of the root pane fades all of the layout.
void passAlphaOn(nw4r::lyt::Pane* pane) {
    pane->SetInfluencedAlpha(true);
    nw4r::lyt::PaneList& children = pane->GetChildList();
    for (auto it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
        passAlphaOn(&*it);
    }
}

} // namespace

CLoadoutWin::CLoadoutWin()
    : mFiles(),
      mArcs(),
      mArcDone(),
      mStartingArc(-1),
      mBgTex(0),
      mBgUsed(false),
      mFrameLayout(nullptr),
      mPaneLayout(nullptr),
      mContentParent(nullptr),
      mFlashPane(nullptr),
      mCur(nullptr),
      mConfirmWin(CSysWin::SYS_WIN_KIND_SELECT_SINGLE),
      mConfirmCur(nullptr),
      mState(STATE_CLOSED),
      mReady(true),
      mLoaded(false),
      mRegionCreated(false),
      mCharId(1),
      mCategory(Category::Gear),
      mSlot(0),
      mFlashFrames(0),
      mFade(0.0f) {}

CLoadoutWin::~CLoadoutWin() {}

const char* CLoadoutWin::titleForCategory(monado::loadouts::Category category) {
    switch (category) {
    case monado::loadouts::Category::Gear: return "Equipment Loadouts";
    case monado::loadouts::Category::Skills: return "Skill Loadouts";
    case monado::loadouts::Category::Arts: return "Arts Loadouts";
    case monado::loadouts::Category::Character: return "Character Loadouts";
    }
    return "Loadouts";
}

CTitleAHelp::CustomHelpItem CLoadoutWin::openPromptHelpItem() {
    if (cf::CfGameManager::isClassicController(-1) != 0) {
        return {0, "Loadouts", "mf00_com00_btn37.tpl"}; // Classic ZL
    }
    return {84, "Loadouts", nullptr}; // Wii Remote +
}

void CLoadoutWin::applyOpenPromptHelp(CTitleAHelp& help) {
    const CTitleAHelp::CustomHelpItem item = openPromptHelpItem();
    help.setExtraHelp(item.kyeassignRow, item.label, item.texName);
}

void CLoadoutWin::applyOverlayHelpBar(CTitleAHelp& help) {
    const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
    // CTitleAHelp lays out index 0 rightmost.
    const CTitleAHelp::CustomHelpItem classicItems[5] = {
        {0, "Apply", "mf00_com00_btn30.tpl"},  // A
        {0, "Save", "mf00_com00_btn32.tpl"},   // X
        {0, "Clear", "mf00_com00_btn33.tpl"},  // Y
        {0, "Rename", "mf00_com00_btn35.tpl"}, // R (L/R cycle)
        {0, "Close", "mf00_com00_btn31.tpl"},  // B
    };
    const CTitleAHelp::CustomHelpItem wiiItems[5] = {
        {51, "Apply", nullptr},   // A
        {126, "Save", nullptr},   // 1
        {58, "Clear", nullptr},   // 2
        {149, "Rename", nullptr}, // D-pad Left/Right
        {108, "Close", nullptr},  // B
    };
    help.setCustomHelp(classic ? classicItems : wiiItems, 5);
    help.layoutHelpRow(0);
}

// --- loading ---

void CLoadoutWin::load() {
    if (mRegionCreated) {
        return;
    }
    mReady = false;
    mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x50000, "CLoadoutWin", 0);
    mContentRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x30000, "CLoadoutWinContent", 0);
    mRegionCreated = true;
    mConfirmWin.loadSystemArc();
    for (int i = 0; i < ARC_COUNT; ++i) {
        mArcDone[i] = false;
    }
    for (int i = 0; i < ARC_COUNT; ++i) {
        mStartingArc = i;
        CFileHandle* file = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), kArchiveNames[i], this, 0, 0);
        mStartingArc = -1;
        if (!mArcDone[i]) {
            mFiles[i] = file;
            mArcDone[i] = file == nullptr;
        }
    }
    if (!mReady && mArcDone[ARC_FRAME] && mArcDone[ARC_PANE]) {
        buildLayouts();
    }
}

bool CLoadoutWin::OnFileEvent(CEventFile* pEventFile) {
    if (pEventFile == nullptr || pEventFile->mFileHandle == nullptr) {
        return false;
    }
    CFileHandle* file = pEventFile->mFileHandle;
    int index = mStartingArc;
    for (int i = 0; i < ARC_COUNT; ++i) {
        if (mFiles[i] == file) {
            index = i;
        }
    }
    if (index < 0) {
        return false;
    }
    u8* data = file->getData();
    if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
        const CLayoutRegionScope memHost(&mMemRegion);
        mtl::MemManager::setMemInitFlag(false);
        mArcs[index] = CLibLayout::createArcResourceAccessor();
        mArcs[index]->Attach(data, "arc");
    } else {
        OSReport("CLoadoutWin: cannot load %s\n", kArchiveNames[index]);
    }
    mFiles[index] = nullptr;
    mArcDone[index] = true;
    if (mStartingArc >= 0) {
        return true; // load goes on when all have been started
    }
    if (!mReady && mArcDone[ARC_FRAME] && mArcDone[ARC_PANE]) {
        buildLayouts(); // the menu does not wait for the others
    } else if (mState != STATE_CLOSED) {
        refresh();
    }
    return true;
}

void CLoadoutWin::buildLayouts() {
    mReady = true;
    if (mArcs[ARC_FRAME] == nullptr || mArcs[ARC_PANE] == nullptr) {
        return;
    }
    const CLayoutRegionScope memHost(&mMemRegion);
    mtl::MemManager::setMemInitFlag(false);
    buildLayout(&mFrameLayout, mArcs[ARC_FRAME], "mf15_arts30_set_box.brlyt");
    buildLayout(&mPaneLayout, mArcs[ARC_PANE], "mf15_arts30_set_inf.brlyt");
    if (mFrameLayout == nullptr || mPaneLayout == nullptr) {
        return;
    }
    setupFrame();
    setupPane();
    mCur = CCur18(CUICfManager::getArcResourceAccessor());
    mCur.initLayout();
    mCur.SetVisible(0);
    mConfirmCur = CCur18(CUICfManager::getArcResourceAccessor());
    mConfirmCur.initLayout();
    mConfirmCur.SetVisible(0);
    mMemRegion.validateHeap();
    mLoaded = true;
}

void CLoadoutWin::setupFrame() {
    hide(mFrameLayout, "nul_artsinf");
    hide(mFrameLayout, "pic_pcbs01"); // the neighbours of the character
    hide(mFrameLayout, "pic_pcbs02");

    // The body begins farther to the left than in the Arts menu.
    const f32 right = kBodyWidth - 16.0f;
    const f32 middle = kBodyWidth - 32.0f;
    if (nw4r::lyt::Pane* body = find(mFrameLayout, "nul_bxbcw")) {
        body->SetTranslate(VEC3(kBodyLeft, kBodyTop, 0.0f));
    }
    for (const char* name : {"pic_bxbcw02", "pic_bxbcw03", "pic_bxbcw06"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetTranslate(VEC3(right, pane->GetTranslate().y, 0.0f));
        }
    }
    for (const char* name : {"pic_bxbcw07", "pic_bxbcw08", "pic_bxbcw09"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetSize(nw4r::lyt::Size(middle, pane->GetSize().height));
        }
    }
    passAlphaOn(mFrameLayout->GetRootPane());
}

void CLoadoutWin::setBodyTop(f32 top) {
    const f32 height = top - kBodyBottom;
    if (nw4r::lyt::Pane* body = find(mFrameLayout, "nul_bxbcw")) {
        body->SetTranslate(VEC3(kBodyLeft, top, 0.0f));
    }
    for (const char* name : {"pic_bxbcw03", "pic_bxbcw04", "pic_bxbcw08"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetTranslate(VEC3(pane->GetTranslate().x, 16.0f - height, 0.0f));
        }
    }
    for (const char* name : {"pic_bxbcw05", "pic_bxbcw06", "pic_bxbcw09"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetSize(nw4r::lyt::Size(pane->GetSize().width, height - 32.0f));
        }
    }
}

void CLoadoutWin::setupPane() {
    ApplyFontToTxtPanes(mPaneLayout->GetRootPane(), CDeviceFont::getFontInfo(1)->getFont());
    mContentParent = find(mPaneLayout, "nul_proportion");
    keepOnly(mContentParent, {"nul_inf"});
    keepOnly(find(mPaneLayout, "nul_inf"), {"nul_pos"});
    nw4r::lyt::Pane* place = find(mPaneLayout, "nul_pos");
    keepOnly(place, {"win_01", "nul_sbj"});
    if (place != nullptr) {
        place->SetTranslate(VEC3(kPaneMiddle, kPaneY, 0.0f));
    }
    if (nw4r::lyt::Pane* window = find(mPaneLayout, "win_01")) {
        window->SetSize(nw4r::lyt::Size(kPaneRight - kPaneLeft + kPaneShadow, window->GetSize().height));
    }
    passAlphaOn(mPaneLayout->GetRootPane());
}

void CLoadoutWin::teardown() {
    for (CFileHandle*& file : mFiles) {
        closeFileHandle(&file);
    }
    mLoaded = false;
    mReady = true;
    mState = STATE_CLOSED;
    mFade = 0.0f;
    mFlashFrames = 0;
    mConfirm.reset();
    if (mBgUsed) {
        mBgTex.release();
        mBgUsed = false;
    }
    clearContent();
    mContentParent = nullptr;
    delete mFrameLayout;
    mFrameLayout = nullptr;
    delete mPaneLayout;
    mPaneLayout = nullptr;
    mCur.cleanup();
    mConfirmWin.termLayout();
    mConfirmCur.cleanup();
    for (nw4r::lyt::ArcResourceAccessor*& arc : mArcs) {
        if (arc != nullptr) {
            releaseArcResourceAccessor(arc);
            arc = nullptr;
        }
    }
    if (mRegionCreated) {
        mContentRegion.deleteRegion();
        mMemRegion.deleteRegion();
        mRegionCreated = false;
    }
}

// --- opening and drawing ---

void CLoadoutWin::open(u16 charId, Category category) {
    if (!mLoaded || mState != STATE_CLOSED) {
        return;
    }
    if (!mBgUsed) { // only now: the menu has loaded the picture that both use
        mBgUsed = true;
        if (mBgTex.load()) mBgTex.createLayout();
    }
    mCharId = charId;
    mCategory = category;
    mSlot = 0;
    mFlashFrames = 0;
    mConfirm.reset();
    mMessage.clear();

    setBodyTop(category == Category::Arts ? kBodyTopArts : kBodyTop);
    const GXColorS10 black = isBodyBlue() ? GXColorS10{36, 62, 72, 0} : GXColorS10{107, 86, 49, 0};
    const GXColorS10 white = isBodyBlue() ? GXColorS10{186, 222, 232, 255} : GXColorS10{242, 223, 171, 255};
    for (int i = 1; i <= 9; ++i) {
        char name[16];
        std::snprintf(name, sizeof(name), "pic_bxbcw%02d", i);
        PaneSetTevColorsByName(mFrameLayout, name, &black, &white);
    }
    PaneSetTexPaletteByName(mFrameLayout, "pic_face00",
                            findTexture(ARC_FRAME, MakeTplNameSysFile(cf::loadouts::getPortraitIconId(charId))));
    LayoutSetTextBoxFmtValue(mPaneLayout, "txt_tit", cf::loadouts::formatCharName(charId).c_str(), nullptr);

    refresh();
    mCur.SetVisible(0);
    mConfirmCur.SetVisible(0);
    mFade = 0.0f;
    mState = STATE_IN;
    applyFade();
    playUISound(0xD);
}

void CLoadoutWin::close() {
    if (mState != STATE_OPEN) {
        return;
    }
    if (mConfirmWin.isOpened()) {
        mConfirmWin.close();
        mConfirmCur.SetVisible(0);
    }
    mConfirm.reset();
    mCur.SetVisible(0);
    mState = STATE_OUT;
    playUISound(0xE);
}

void CLoadoutWin::update() {
    if (!mLoaded || mState == STATE_CLOSED) {
        return;
    }
    if (mState == STATE_IN) {
        mFade = std::min(mFade + kFadeStep, 1.0f);
        if (mFade == 1.0f) {
            mState = STATE_OPEN;
            mCur.SetVisible(1);
            placeCursor();
        }
    } else if (mState == STATE_OUT) {
        mFade = std::max(mFade - kFadeStep, 0.0f); // handleInput tells the page once it is gone
    }
    if (mFlashFrames > 0) {
        mFlashFrames--;
    }
    if (mFlashPane != nullptr) {
        mFlashPane->SetAlpha(static_cast<u8>(200 * mFlashFrames / kFlashFrames));
    }
    applyFade();
    mBgTex.update();
    mFrameLayout->Animate(0);
    mPaneLayout->Animate(0);
    mCur.Update();
    mConfirmWin.dispatchPhase();
    if (mConfirm.phase == kyoshin::loadout_confirm::Phase::Opening && mConfirmWin.isIdle()) {
        mConfirm.onOpened();
        mConfirmCur.SetVisible(1);
        placeConfirmCursor();
    } else if (mConfirm.phase == kyoshin::loadout_confirm::Phase::Closing && mConfirmWin.isIdle()) {
        const kyoshin::loadout_confirm::Effect effect = mConfirm.onClosed();
        if (effect == kyoshin::loadout_confirm::Effect::SaveSlot) {
            commitSave(mSlot);
        } else if (effect == kyoshin::loadout_confirm::Effect::ClearSlot) {
            commitClear(mSlot);
        }
    }
    mConfirmCur.Update();
}

// The page rises a little while it appears.
void CLoadoutWin::applyFade() {
    const f32 rest = 1.0f - mFade;
    for (nw4r::lyt::Layout* layout : {mFrameLayout, mPaneLayout}) {
        layout->GetRootPane()->SetAlpha(static_cast<u8>(255.0f * mFade));
        layout->GetRootPane()->SetTranslate(VEC3(0.0f, -24.0f * rest * rest, 0.0f));
    }
}

void CLoadoutWin::drawBackground(nw4r::lyt::DrawInfo* drawInfo) {
    if (!mLoaded || mState == STATE_CLOSED || !mBgTex.mLayoutReady) {
        return;
    }
    nw4r::lyt::Pane* root = mBgTex.mLayout->GetRootPane();
    passAlphaOn(root);
    root->SetAlpha(static_cast<u8>(255.0f * mFade));
    mBgTex.draw(drawInfo);
}

void CLoadoutWin::draw(nw4r::lyt::DrawInfo* drawInfo) {
    if (!mLoaded || mState == STATE_CLOSED) {
        return;
    }
    drawLayout(mFrameLayout, drawInfo, 0, 1);
    drawLayout(mPaneLayout, drawInfo, 0, 1);
    if (mState == STATE_OPEN && !mConfirmWin.isOpened()) {
        mCur.DrawLayout(drawInfo);
    }
    mConfirmWin.drawLayout(drawInfo);
    if (mConfirmWin.isOpened()) {
        mConfirmCur.DrawLayout(drawInfo);
    }
}

void CLoadoutWin::moveCursor(int slot) {
    constexpr int count = monado::loadouts::kSlotCount;
    mSlot = (slot + count) % count;
    mFlashFrames = 0;
    mMessage.clear();
    refresh();
    placeCursor();
    playUISound(2);
}

void CLoadoutWin::placeCursor() {
    if (mContentParent == nullptr) return;
    VEC3 pos(kPaneLeft + 28.0f, kRowTop - (mSlot + 0.5f) * kRowHeight, 0.0f);
    pos.x *= mContentParent->GetScale().x;
    mCur.setRootPaneTranslate(&pos);
}

void CLoadoutWin::openConfirm(kyoshin::loadout_confirm::Pending pending) {
    if (!mConfirmWin.isReady() || mConfirmWin.mLayout == nullptr) {
        mConfirm.reset();
        return;
    }
    mConfirmWin.setTexts(const_cast<char*>(kyoshin::loadout_confirm::questionText(pending)), nullptr);
    mConfirmWin.setAnswers(const_cast<char*>(kyoshin::loadout_confirm::yesText()),
                           const_cast<char*>(kyoshin::loadout_confirm::noText()));
    mConfirmWin.setButtonHelp(0);
    mConfirmWin.open();
    mConfirmCur.SetVisible(0);
    playUISound(3);
}

void CLoadoutWin::placeConfirmCursor() {
    if (mConfirmWin.mLayout == nullptr) {
        return;
    }
    VEC3 pos = CSysWin::getPaneScreenPos(&mConfirmWin, static_cast<u8>(mConfirm.choice));
    mConfirmCur.setRootPaneTranslate(&pos);
}

void CLoadoutWin::commitSave(int slot) {
    switch (mCategory) {
    case monado::loadouts::Category::Gear:
        monado::loadouts::setGearLoadout(mCharId, slot, cf::loadouts::captureGear(mCharId));
        break;
    case monado::loadouts::Category::Skills:
        monado::loadouts::setSkillLoadout(mCharId, slot, cf::loadouts::captureSkills(mCharId));
        break;
    case monado::loadouts::Category::Arts:
        monado::loadouts::setArtsLoadout(mCharId, slot, cf::loadouts::captureArts(mCharId));
        break;
    case monado::loadouts::Category::Character:
        monado::loadouts::setCharacterLoadout(mCharId, slot, cf::loadouts::captureCharacter(mCharId));
        break;
    }
    mMessage.clear();
    refresh();
    triggerRowFlash();
    playUISound(0x93);
}

void CLoadoutWin::commitClear(int slot) {
    monado::loadouts::clearSlot(mCharId, mCategory, slot);
    mMessage.clear();
    refresh();
    triggerRowFlash();
    playUISound(0x77);
}

void CLoadoutWin::triggerRowFlash() {
    mFlashFrames = kFlashFrames;
    mCur.SetActive();
}

// --- pictures and texts ---

void CLoadoutWin::clearContent() {
    for (nw4r::lyt::Pane* pane : mContent) {
        if (pane->GetParent() != nullptr) {
            pane->GetParent()->RemoveChild(pane);
        }
        delete pane;
    }
    mContent.clear();
    mFlashPane = nullptr;
    if (mRegionCreated) {
        mContentRegion.clearFrmHeap();
    }
}

TPLPalette* CLoadoutWin::findTexture(Archive archive, const char* name) {
    if (mArcs[archive] == nullptr) {
        return nullptr;
    }
    return static_cast<TPLPalette*>(
        mArcs[archive]->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
}

nw4r::lyt::Pane* CLoadoutWin::addPicture(TPLPalette* texture, f32 x, f32 y, f32 w, f32 h, const Look& look) {
    if (texture == nullptr || mContentParent == nullptr) {
        return nullptr;
    }
    const CLayoutRegionScope memHost(&mContentRegion);
    auto* picture = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(nw4r::lyt::TexMap(texture, 0));
    if (picture == nullptr) {
        return nullptr;
    }
    picture->SetSize(nw4r::lyt::Size(w, h));
    picture->SetTranslate(VEC3(x, y, 0.0f));
    picture->SetAlpha(look.alpha);
    PaneSetTevColors(picture, &look.black, &look.white);
    PaneSetVtxColorPairs(picture, look.top, look.bottom);
    mContentParent->AppendChild(picture);
    mContent.push_back(picture);
    return picture;
}

nw4r::lyt::Pane* CLoadoutWin::addPicture(Archive archive, const char* name, f32 x, f32 y, f32 w, f32 h,
                                         const Look& look) {
    return addPicture(findTexture(archive, name), x, y, w, h, look);
}

void CLoadoutWin::addText(const std::string& text, f32 x, f32 y, f32 width, int align, u32 color, f32 scale) {
    if (text.empty() || mContentParent == nullptr) {
        return;
    }
    const CLayoutRegionScope memHost(&mContentRegion);
    auto* box = new (CLibLayout::getAllocHandle()) nw4r::lyt::TextBox(static_cast<u16>(text.size() + 8));
    if (box == nullptr) {
        return;
    }
    const nw4r::ut::Font* font = CDeviceFont::getFontInfo(1)->getFont();
    const nw4r::lyt::Size fontSize(18.0f, 19.0f);
    box->SetFont(font);
    box->SetFontSize(fontSize);
    SetLayoutSelfText(box, text.c_str(), nullptr);
    const wchar_t* wide = box->GetString();
    if (wide == nullptr) {
        delete box;
        return;
    }

    nw4r::ut::WideTextWriter writer;
    writer.SetFont(*font);
    writer.SetFontSize(fontSize.width, fontSize.height);
    const f32 textWidth = writer.CalcStringWidth(wide, static_cast<int>(std::wcslen(wide))) + 2.0f;

    box->SetSize(nw4r::lyt::Size(textWidth, fontSize.height));
    box->SetScale(VEC2(std::min(scale, width / textWidth), scale));
    box->SetBasePositionH(static_cast<u8>(align));
    box->SetTextPositionH(static_cast<u8>(align));
    box->SetTranslate(VEC3(x, y, 0.0f));
    // Like the texts of the menus: the material has the color, the font only the shape.
    const nw4r::ut::Color rgba(color);
    const GXColorS10 black = {rgba.r, rgba.g, rgba.b, 0};
    const GXColorS10 white = {rgba.r, rgba.g, rgba.b, 255};
    PaneSetTevColors(box, &black, &white);
    const nw4r::ut::Color shade(255, 255, 255, rgba.a);
    box->SetTextColor(shade, shade);
    mContentParent->AppendChild(box);
    mContent.push_back(box);
}

// White on the blue body and brown on the sand-colored one, as in the menus they come from.
u32 CLoadoutWin::getBodyTextColor() const {
    return isBodyBlue() ? kTextLight : kTextBrown;
}

// A title with a line under it, as in the info panes of the menus.
void CLoadoutWin::addHeading(const std::string& text, f32 x, f32 y, f32 width) {
    addText(text, x, y, width, ALIGN_LEFT, getBodyTextColor());
    Look line;
    line.alpha = 160;
    line.white = kDark;
    line.black = {kDark.r, kDark.g, kDark.b, 0};
    addPicture(ARC_PANE, "mf00_com00_line.tpl", x + width / 2.0f, y - 12.0f, width, 6.0f, line);
}

void CLoadoutWin::addFooter(const std::string& text) {
    const bool isMessage = !mMessage.empty();
    Look line;
    line.alpha = isMessage ? 255 : 160;
    line.white = kDark;
    line.black = {kDark.r, kDark.g, kDark.b, 0};
    if (isMessage) {
        addPicture(ARC_PANE, "mf00_com00_plan.tpl", kBodyMiddle - 2.0f, kFooterY, kBodyWidth - 20.0f, 24.0f, line);
    } else {
        addPicture(ARC_PANE, "mf00_com00_line.tpl", kBodyMiddle, kFooterY + 15.0f, kBodyWidth - 20.0f, 6.0f, line);
    }
    addText(isMessage ? mMessage : text, kBodyMiddle, kFooterY, kBodyWidth - 24.0f, ALIGN_CENTER,
            isMessage ? kTextLight : getBodyTextColor());
}

// The bars are those of the page Change Equipment.
void CLoadoutWin::addEquipBar(const cf::loadouts::EquipPreview& piece, int kind, f32 x, f32 y) {
    Look bar;
    bar.top = 0x928d89ff;
    bar.alpha = piece.present ? 255 : 150;
    addPicture(ARC_BARS, "mf00_reg00_btn01.tpl", x, y, kBarWidth, 32.0f, bar);
    Look shine;
    shine.alpha = 128;
    shine.black = {255, 255, 255, 0};
    addPicture(ARC_BARS, "mf00_reg00_btnref01.tpl", x - 2.0f, y + 6.0f, kBarWidth - 4.0f, 20.0f, shine);

    Look icon;
    icon.bottom = 0xa29c8eff;
    icon.black = {42, 34, 24, 0};
    icon.white = {240, 238, 228, 255};
    icon.alpha = piece.present && piece.available ? 255 : 110;
    const f32 left = x - kBarWidth / 2.0f;
    if (piece.present && piece.iconId != 0) {
        addPicture(ARC_ITEM, MakeTplNameSysFile(piece.iconId), left + 18.0f, y + 2.0f, 26.0f, 26.0f, icon);
    } else {
        char name[32];
        std::snprintf(name, sizeof(name), "mf00_reg20_cat%02d.tpl", kind);
        TPLPalette* catTex = findTexture(ARC_ITEM, name);
        if (catTex == nullptr) {
            catTex = findTexture(ARC_BARS, name);
        }
        addPicture(catTex, left + 18.0f, y + 2.0f, 25.0f, 25.0f, icon);
    }
    for (int i = 0; i < 2; ++i) { // twice, as on that page: it makes the text stronger
        addText(piece.present ? piece.name : "---", left + 35.0f, y + 2.0f, kBarWidth - 46.0f, ALIGN_LEFT,
                piece.present && piece.available ? kTextLight : kTextFaint);
    }
}

void CLoadoutWin::addGem(const cf::loadouts::GemPreview& gem, f32 x, f32 y, f32 size) {
    addPicture(ARC_BARS, "mf00_reg30_crysbs.tpl", x, y, size, size, Look{});
    if (gem.present) {
        addPicture(ARC_CRYSTAL, getGemTexture(gem.element), x, y, size, size, Look{});
    }
}

void CLoadoutWin::addGemBar(const cf::loadouts::GemPreview& gem, f32 x, f32 y) {
    const f32 width = kBarWidth - 28.0f;
    x += 14.0f;
    Look bar;
    bar.top = 0x928d89ff;
    addPicture(ARC_BARS, "mf00_reg00_btn02.tpl", x, y, width, 22.0f, bar);
    Look shine;
    shine.alpha = 128;
    shine.black = {255, 255, 255, 0};
    addPicture(ARC_BARS, "mf00_reg00_btnref02.tpl", x - 2.0f, y + 5.0f, width - 5.0f, 12.0f, shine);
    const f32 left = x - width / 2.0f;
    addGem(gem, left + 13.0f, y + 2.0f, 17.0f);
    addText(gem.present ? gem.label : BdatGetStrByTableKey("MNU_item", "name", 42), left + 25.0f, y + 2.0f,
            width - 34.0f, ALIGN_LEFT, gem.present ? kTextLight : kTextFaint, 0.75f);
}

void CLoadoutWin::addArt(const cf::loadouts::ArtPreview& art, f32 x, f32 y, f32 scale, bool isOnBand) {
    const f32 size = 50.0f * scale;
    if (art.iconId == 0) {
        Look socket; // light on the dark band, dark on the body
        socket.alpha = isOnBand ? 80 : 110;
        socket.black = {255, 255, 255, 0};
        if (!isOnBand) {
            socket.black = {kDark.r, kDark.g, kDark.b, 0};
            socket.white = kDark;
        }
        addPicture(ARC_FRAME, "mf15_artsf20_frame00.tpl", x, y, size, size, socket);
        return;
    }
    if (art.baseId != 0) {
        addPicture(ARC_FRAME, MakeTplNameSysFile(art.baseId), x, y, size, size, Look{});
    }
    Look icon;
    icon.bottom = 0x666666ff;
    addPicture(ARC_FRAME, MakeTplNameSysFile(art.iconId), x, y, size, size, icon);
    Look shine;
    shine.alpha = 128;
    shine.black = {255, 255, 255, 0};
    shine.bottom = 0x000000ff;
    addPicture(ARC_FRAME, "mf15_artsf20_ref.tpl", x, y, size, size, shine);
}

// As in the Skill Trees menu: blue for the character, orange for others, grey if it is not learned. An empty link slot
// is black, or darker still while the friendship is not enough for it.
void CLoadoutWin::addSkill(const cf::loadouts::SkillPreview& skill, f32 x, f32 y, f32 scale) {
    if (skill.shape == 0) {
        return;
    }
    const bool isEmpty = skill.target == 0;
    const char group = isEmpty ? (skill.learned ? 'd' : 'e') : !skill.learned ? 'c' : skill.target == 1 ? 'a' : 'b';
    char name[32];
    std::snprintf(name, sizeof(name), "mf20_skl02_icnbs_%c%02d.tpl", group, skill.shape - 1);
    addPicture(ARC_SKILL, name, x, y, 43.0f * scale, 43.0f * scale, Look{});
    if (isEmpty || skill.iconId == 0) {
        return;
    }
    Look icon;
    const GXColorS10 color = skill.learned ? GXColorS10{42, 34, 24, 255} : GXColorS10{240, 240, 235, 255};
    icon.white = color;
    icon.black = {color.r, color.g, color.b, 0};
    addPicture(ARC_SKILL, MakeTplNameSysFile(skill.iconId), x, y, 25.0f * scale, 25.0f * scale, icon);
}

// The lit name plate of a tree in the Skill Trees menu.
void CLoadoutWin::addTreeName(int branch, f32 x, f32 y, f32 scale) {
    Look plate;
    plate.black = {42, 34, 24, 0};
    plate.white = {42, 34, 24, 255};
    addPicture(ARC_SKILL, "mf20_skl01_catbs00.tpl", x, y, 106.0f * scale, 55.0f * scale, plate);
    Look glow;
    glow.alpha = 200;
    glow.black = {179, 78, 1, 0};
    glow.white = {255, 226, 133, 255};
    addPicture(ARC_SKILL, "mf20_skl01_catbs01.tpl", x, y, 106.0f * scale, 55.0f * scale, glow);
    Look text;
    text.black = {187, 121, 0, 0};
    char name[40];
    std::snprintf(name, sizeof(name), "mf20_skl01_pc%02dcat%02d.tpl", mCharId, branch);
    addPicture(ARC_SKILL, name, x, y, 103.0f * scale, 32.0f * scale, text);
}

// --- the page ---

void CLoadoutWin::refresh() {
    clearContent();
    refreshList();
    refreshPreview();
}

void CLoadoutWin::refreshList() {
    const f32 width = kPaneRight - kPaneLeft;
    Look line;
    line.white = kGrey;
    line.black = {kGrey.r, kGrey.g, kGrey.b, 0};
    addPicture(ARC_PANE, "mf00_com00_line.tpl", kPaneMiddle, kRowTop + 2.0f, width, 8.0f, line);

    for (int i = 0; i < monado::loadouts::kSlotCount; ++i) {
        const f32 y = kRowTop - (i + 0.5f) * kRowHeight;
        const bool isSelected = i == mSlot;
        const bool isUsed = monado::loadouts::isSlotUsed(mCharId, mCategory, i);
        Look stripe;
        stripe.white = isSelected ? kDark : kGrey;
        stripe.alpha = isSelected ? 255 : 80;
        if (isSelected || i % 2 == 0) {
            addPicture(ARC_PANE, "mf00_com00_plan.tpl", kPaneMiddle, y, width, kRowHeight, stripe);
        }
        const u32 color = isSelected ? kTextLight : kTextBrown;
        const u32 faint = isSelected ? kTextFaint : kTextBrownFaint;
        addText(monado::loadouts::formatSlotTitle(mCharId, mCategory, i), kPaneLeft + 34.0f, y, 118.0f, ALIGN_LEFT,
                color, 0.89f);
        addText(cf::loadouts::formatSlotSummary(mCharId, mCategory, i), kPaneRight - 10.0f, y, 122.0f, ALIGN_RIGHT,
                isUsed ? color : faint, 0.83f);
    }
    Look flash;
    flash.alpha = 0;
    mFlashPane = addPicture(ARC_PANE, "mf00_com00_plan.tpl", kPaneMiddle, kRowTop - (mSlot + 0.5f) * kRowHeight, width,
                            kRowHeight, flash);
}

void CLoadoutWin::refreshPreview() {
    const cf::loadouts::SlotPreview preview = cf::loadouts::buildSlotPreview(mCharId, mCategory, mSlot);
    if (mCategory != Category::Arts) {
        addText(monado::loadouts::formatSlotTitle(mCharId, mCategory, mSlot), kBodyLeft + 12.0f, kBandY, 220.0f,
                ALIGN_LEFT, kTextLight, 0.89f);
    }
    if (!preview.used) {
        if (mCategory == Category::Arts) {
            showArts(preview);
        }
        addText("No loadout saved in this slot.", kBodyMiddle, -20.0f, kBodyWidth - 40.0f, ALIGN_CENTER,
                getBodyTextColor());
        if (!mMessage.empty()) {
            addFooter("");
        }
        return;
    }
    switch (mCategory) {
    case Category::Gear: showGear(preview); break;
    case Category::Arts: showArts(preview); break;
    case Category::Skills: showSkills(preview); break;
    case Category::Character: showCharacter(preview); break;
    }
}

void CLoadoutWin::showGear(const cf::loadouts::SlotPreview& p) {
    // The rows are as far apart as their gems and the page allow
    const cf::loadouts::EquipPreview* rows[3][2] = {{&p.weapon, &p.armor[2]}, {&p.armor[0], &p.armor[3]}, {&p.armor[1], &p.armor[4]}};
    f32 heights[3];
    f32 space = 214.0f;
    for (int i = 0; i < 3; ++i) {
        heights[i] = 36.0f + 20.0f * static_cast<f32>(std::max(rows[i][0]->gems.size(), rows[i][1]->gems.size()));
        space -= heights[i];
    }
    const f32 gap = std::clamp(space / 2.0f, 0.0f, 36.0f);
    f32 rowTops[3] = {74.0f, 0.0f, 0.0f};
    for (int i = 1; i < 3; ++i) {
        rowTops[i] = rowTops[i - 1] - heights[i - 1] - gap;
    }
    const auto addPiece = [this](const cf::loadouts::EquipPreview& piece, int kind, f32 x, f32 y) {
        addEquipBar(piece, kind, x, y);
        for (size_t i = 0; i < piece.gems.size(); ++i) {
            addGemBar(piece.gems[i], x, y - 25.0f - 20.0f * static_cast<f32>(i));
        }
    };
    addPiece(p.weapon, 0, kColumnLeft, rowTops[0]);
    addPiece(p.armor[0], 1, kColumnLeft, rowTops[1]);
    addPiece(p.armor[1], 2, kColumnLeft, rowTops[2]);
    addPiece(p.armor[2], 3, kColumnRight, rowTops[0]);
    addPiece(p.armor[3], 4, kColumnRight, rowTops[1]);
    addPiece(p.armor[4], 5, kColumnRight, rowTops[2]);
    char text[64];
    std::snprintf(text, sizeof(text), "Gems  %d / %d", p.gemCount, p.gemSlotCount);
    addFooter(text);
}

void CLoadoutWin::showArts(const cf::loadouts::SlotPreview& p) {
    // The slots of the battle palette, around the talent art
    constexpr f32 y = 105.0f;
    const auto slotX = [](int i) { return kBodyMiddle + (i < 4 ? -56.0f - 46.0f * (3 - i) : 56.0f + 46.0f * (i - 4)); };
    addPicture(ARC_FRAME, "mf15_arts20_frm.tpl", kBodyMiddle, y, 58.0f, 58.0f, Look{});
    if (p.talentArt.iconId != 0) {
        addArt(p.talentArt, kBodyMiddle, y, 0.8f, true);
    }
    for (int i = 0; i < monado::loadouts::kArtsSlots; ++i) {
        addArt(p.arts[i], slotX(i), y, 0.7f, true);
    }
    if (!p.used) {
        return;
    }
    int shown = 0;
    for (const cf::loadouts::ArtPreview& art : p.arts) {
        if (art.iconId == 0) {
            continue;
        }
        const f32 x = shown < 4 ? kBodyLeft + 32.0f : kBodyMiddle + 24.0f;
        const f32 rowY = 44.0f - 45.0f * static_cast<f32>(shown % 4);
        addArt(art, x, rowY, 0.75f, false);
        addText(art.name, x + 26.0f, rowY, 150.0f, ALIGN_LEFT, getBodyTextColor(), 0.89f);
        shown++;
    }
    char text[64];
    std::snprintf(text, sizeof(text), "Arts  %d / %d", p.artsCount, monado::loadouts::kArtsSlots);
    addFooter(text);
}

void CLoadoutWin::showSkills(const cf::loadouts::SlotPreview& p) {
    constexpr f32 treeX = 0.0f;
    constexpr f32 linkLeft = 92.0f;
    constexpr f32 linkStep = 47.0f;
    constexpr f32 headY = 72.0f;
    const auto skillY = [](int i) { return 32.0f - 33.0f * static_cast<f32>(i); };
    constexpr f32 plateY = -30.0f;

    addPicture(ARC_SKILL, "mf20_skl00_plbs00.tpl", treeX, plateY, 48.0f, 184.0f, Look{});
    addTreeName(p.skillBranch, treeX, headY, 1.0f);
    for (int i = 0; i < 5; ++i) {
        addSkill(p.tree[i], treeX, skillY(i), 0.8f);
    }
    for (int r = 0; r < monado::loadouts::kLinkedChars; ++r) {
        const cf::loadouts::SkillLinkPreview& link = p.links[r];
        if (link.faceId == 0) {
            continue;
        }
        const f32 x = linkLeft + linkStep * static_cast<f32>(r);
        addPicture(ARC_SKILL, "mf20_skl00_plbs00.tpl", x, plateY, 44.0f, 184.0f, Look{});
        Look frame;
        frame.black = {152, 150, 145, 0};
        frame.white = {129, 126, 116, 255};
        addPicture(ARC_SKILL, "mf00_reg00_btn04.tpl", x, headY, 38.0f, 38.0f, frame);
        nw4r::lyt::ArcResourceAccessor* faces = CUICfManager::getArcResourceAccessor();
        if (faces != nullptr) {
            addPicture(static_cast<TPLPalette*>(faces->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE,
                                                                   MakeTplNameSysFile(link.faceId), nullptr)),
                       x, headY, 34.0f, 34.0f, Look{});
        }
        for (int e = 0; e < monado::loadouts::kLinkedEntries; ++e) {
            addSkill(link.skills[e], x, skillY(e), 0.75f);
        }
    }
    char text[64];
    std::snprintf(text, sizeof(text), "Linked Skills  %d        Affinity Coins  %d", p.linkedCount, p.linkedCoins);
    addFooter(text);
}

void CLoadoutWin::showCharacter(const cf::loadouts::SlotPreview& p) {
    constexpr f32 top = 76.0f;
    constexpr f32 step = 37.5f;
    addEquipBar(p.weapon, 0, kColumnLeft, top);
    for (int i = 0; i < 5; ++i) {
        addEquipBar(p.armor[i], i + 1, kColumnLeft, top - step * static_cast<f32>(i + 1));
    }

    const f32 left = kColumnRight - kBarWidth / 2.0f + 6.0f;
    const f32 width = kBarWidth - 12.0f;
    addHeading("Arts", left, 82.0f, width);
    for (int i = 0; i < monado::loadouts::kArtsSlots; ++i) {
        addArt(p.arts[i], left + 24.0f + 47.5f * static_cast<f32>(i % 4), i < 4 ? 48.0f : 10.0f, 0.7f, false);
    }

    addHeading("Skills", left, -20.0f, width);
    addTreeName(p.skillBranch, left + 50.0f, -60.0f, 0.82f);
    char text[64];
    std::snprintf(text, sizeof(text), "Links  %d", p.linkedCount);
    addText(text, left + 106.0f, -51.0f, 84.0f, ALIGN_LEFT, kTextLight);
    std::snprintf(text, sizeof(text), "Coins  %d", p.linkedCoins);
    addText(text, left + 106.0f, -69.0f, 84.0f, ALIGN_LEFT, kTextLight);

    addHeading("Gambits", left, -95.0f, width);
    addText(monado::loadouts::formatGambitSlotLabel(p.gambitSlot), left, -120.0f, width, ALIGN_LEFT,
            p.gambitSlot >= 0 ? kTextLight : kTextFaint);

    std::vector<cf::loadouts::GemPreview> gems = p.weapon.gems;
    for (const cf::loadouts::EquipPreview& piece : p.armor) {
        gems.insert(gems.end(), piece.gems.begin(), piece.gems.end());
    }
    std::snprintf(text, sizeof(text), "Gems  %d / %d", p.gemCount, p.gemSlotCount);
    addFooter(text);
    if (mMessage.empty()) {
        // Show present gems first (then empty sockets), clamped to stay cleanly inside the footer width.
        std::vector<cf::loadouts::GemPreview> shown;
        for (const auto& g : gems) {
            if (g.present) shown.push_back(g);
        }
        for (const auto& g : gems) {
            if (!g.present) shown.push_back(g);
        }
        const size_t maxIcons = 8;
        const size_t count = std::min(shown.size(), maxIcons);
        for (size_t i = 0; i < count; ++i) {
            addGem(shown[i], kBodyMiddle + 60.0f + 20.0f * static_cast<f32>(i), kFooterY, 18.0f);
        }
    }
}

// --- input ---

CLoadoutWin::InputResult CLoadoutWin::handleInput(cf::CfPadData* pad) {
    if (mState == STATE_OUT && mFade == 0.0f) {
        mState = STATE_CLOSED;
        return INPUT_CLOSED;
    }
    if (mState != STATE_OPEN || pad == nullptr) {
        return INPUT_NONE;
    }

    const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
    const u32 turbo = pad->mTurboPressButtonFlags;
    const u32 pressed = pad->mPad.mPressedButtonFlags;

    const u32 confirmBtn = classic ? PAD_INPUT_FLAG_CLASSIC_A : PAD_INPUT_FLAG_CORE_A;
    const u32 cancelBtn = classic ? PAD_INPUT_FLAG_CLASSIC_B : PAD_INPUT_FLAG_CORE_B;
    const u32 saveBtn = classic ? PAD_INPUT_FLAG_CLASSIC_X : PAD_INPUT_FLAG_1;
    const u32 clearBtn = classic ? PAD_INPUT_FLAG_CLASSIC_Y : PAD_INPUT_FLAG_2;
    const bool upBtn = (turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0;
    const bool downBtn = (turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0;
    const bool renamePrev =
        classic ? ((turbo & PAD_INPUT_FLAG_CLASSIC_L) != 0) : ((turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0);
    const bool renameNext =
        classic ? ((turbo & PAD_INPUT_FLAG_CLASSIC_R) != 0) : ((turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0);

    namespace confirm = kyoshin::loadout_confirm;

    if (mConfirm.isPopupActive()) {
        confirm::Input popupInput;
        bool hasInput = true;
        if ((pressed & cancelBtn) != 0) {
            popupInput = confirm::Input::Cancel;
        } else if ((pressed & confirmBtn) != 0) {
            popupInput = confirm::Input::Confirm;
        } else if (upBtn) {
            popupInput = confirm::Input::Up;
        } else if (downBtn) {
            popupInput = confirm::Input::Down;
        } else if ((pressed & saveBtn) != 0) {
            popupInput = confirm::Input::Save;
        } else if ((pressed & clearBtn) != 0) {
            popupInput = confirm::Input::Clear;
        } else {
            hasInput = false;
        }
        if (!hasInput) {
            return INPUT_NONE;
        }
        const confirm::Effect effect = confirm::handleInput(mConfirm, popupInput, true);
        switch (effect) {
        case confirm::Effect::MovePopupCursor:
            placeConfirmCursor();
            playUISound(1);
            break;
        case confirm::Effect::ClosePopupAccepted:
            playUISound(3);
            mConfirmWin.close();
            mConfirmCur.SetVisible(0);
            break;
        case confirm::Effect::ClosePopupCancelled:
            if (popupInput == confirm::Input::Confirm) {
                playUISound(6);
            }
            mConfirmWin.close();
            mConfirmCur.SetVisible(0);
            break;
        default:
            break;
        }
        return INPUT_NONE;
    }

    if (upBtn) {
        moveCursor(mSlot - 1);
        return INPUT_NONE;
    }
    if (downBtn) {
        moveCursor(mSlot + 1);
        return INPUT_NONE;
    }
    if (renamePrev || renameNext) {
        monado::loadouts::cycleSlotPresetName(mCharId, mCategory, mSlot, renameNext ? 1 : -1);
        mMessage.clear();
        refresh();
        playUISound(2);
        return INPUT_NONE;
    }

    confirm::Input button;
    if ((pressed & cancelBtn) != 0) {
        button = confirm::Input::Cancel;
    } else if ((pressed & saveBtn) != 0) {
        button = confirm::Input::Save;
    } else if ((pressed & clearBtn) != 0) {
        button = confirm::Input::Clear;
    } else if ((pressed & confirmBtn) != 0) {
        button = confirm::Input::Confirm;
    } else {
        return INPUT_NONE;
    }

    const int slot = mSlot;
    const bool slotUsed = monado::loadouts::isSlotUsed(mCharId, mCategory, slot);
    const confirm::Effect effect = confirm::handleInput(mConfirm, button, slotUsed);

    switch (effect) {
    case confirm::Effect::None:
        return INPUT_NONE;

    case confirm::Effect::CloseWindow:
        close();
        return INPUT_NONE;

    case confirm::Effect::OpenOverwritePopup:
    case confirm::Effect::OpenClearPopup:
        openConfirm(mConfirm.pending);
        return INPUT_NONE;

    case confirm::Effect::RejectedEmpty:
        mMessage.clear();
        refresh();
        playUISound(5);
        return INPUT_NONE;

    case confirm::Effect::SaveSlot:
        commitSave(slot);
        return INPUT_NONE;

    case confirm::Effect::ClearSlot:
        commitClear(slot);
        return INPUT_NONE;

    case confirm::Effect::ApplySlot: {
        if (!cf::loadouts::canApplyLoadout(mCharId)) {
            mMessage = cf::fights::isCharacterInBattle(mCharId) ? "Cannot apply while in battle."
                                                                : "Cannot change this character right now.";
            refresh();
            playUISound(5);
            return INPUT_NONE;
        }
        if (!slotUsed) {
            mMessage.clear();
            refresh();
            playUISound(5);
            return INPUT_NONE;
        }
        cf::loadouts::ApplyReport report;
        switch (mCategory) {
        case monado::loadouts::Category::Gear:
            report = cf::loadouts::applyGear(mCharId, monado::loadouts::getGearLoadout(mCharId, slot), true, false);
            break;
        case monado::loadouts::Category::Skills:
            report = cf::loadouts::applySkills(mCharId, monado::loadouts::getSkillLoadout(mCharId, slot));
            break;
        case monado::loadouts::Category::Arts:
            report = cf::loadouts::applyArts(mCharId, monado::loadouts::getArtsLoadout(mCharId, slot));
            break;
        case monado::loadouts::Category::Character:
            report = cf::loadouts::applyCharacter(mCharId, monado::loadouts::getCharacterLoadout(mCharId, slot));
            break;
        }
        if (report.totalSkipped() > 0 || report.unequippedArmor > 0 || report.blockedInBattle) {
            mMessage = cf::loadouts::formatApplyReport(report);
        } else {
            mMessage.clear();
        }
        refresh();
        triggerRowFlash();
        playUISound(report.totalSkipped() > 0 ? 0x12 : 3);
        return report.gearChanged ? INPUT_APPLIED_GEAR_CHANGED : INPUT_APPLIED;
    }

    default:
        return INPUT_NONE;
    }

    return INPUT_NONE;
}
