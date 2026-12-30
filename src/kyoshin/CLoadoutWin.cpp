#include "kyoshin/CLoadoutWin.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/LoadoutsApply.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/util/MemManager.hpp"

#include <revolution/GX.h>
#include <revolution/MTX.h>

#include <cstdio>

namespace {

constexpr int kFlashDurationFrames = 20;

const char* gemElementTplName(u8 element) {
    switch (element) {
    case 1: return "mf00_reg30_crys01.tpl";
    case 2: return "mf00_reg30_crys02.tpl";
    case 3: return "mf00_reg30_crys03.tpl";
    case 4: return "mf00_reg30_crys04.tpl";
    case 5: return "mf00_reg30_crys05.tpl";
    case 6: return "mf00_reg30_crys06.tpl";
    default: return "mf00_reg30_crys00.tpl";
    }
}

bool isAncestorOf(nw4r::lyt::Pane* candidate, nw4r::lyt::Pane* target) {
    for (nw4r::lyt::Pane* p = target; p != nullptr; p = p->GetParent()) {
        if (p == candidate) return true;
    }
    return false;
}

void hideAllExceptWindow(nw4r::lyt::Pane* pane, nw4r::lyt::Pane* keepWin) {
    if (pane == nullptr) return;
    if (pane == keepWin) {
        pane->SetVisible(true);
        // Hide any text/label children inside win_main while keeping the window frame itself visible.
        nw4r::lyt::PaneList& children = pane->GetChildList();
        for (auto it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
            it->SetVisible(false);
        }
        return;
    }
    if (isAncestorOf(pane, keepWin)) {
        pane->SetVisible(true);
        nw4r::lyt::PaneList& children = pane->GetChildList();
        for (auto it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
            hideAllExceptWindow(&(*it), keepWin);
        }
    } else {
        pane->SetVisible(false);
    }
}

void drawColoredQuad(f32 x0, f32 y0, f32 x1, f32 y1, u8 r, u8 g, u8 b, u8 a) {
    Mtx44 proj;
    C_MTXOrtho(proj, 0.0f, 1.0f, 0.0f, 1.0f, -1.0f, 1.0f);
    GXSetProjection(proj, GX_ORTHOGRAPHIC);

    Mtx mv;
    PSMTXIdentity(mv);
    GXLoadPosMtxImm(mv, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);

    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);

    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTexGens(0);
    GXSetNumTevStages(1);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);

    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_NOOP);
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    GXSetCullMode(GX_CULL_NONE);

    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition2f32(x0, y0); GXColor4u8(r, g, b, a);
    GXPosition2f32(x1, y0); GXColor4u8(r, g, b, a);
    GXPosition2f32(x1, y1); GXColor4u8(r, g, b, a);
    GXPosition2f32(x0, y1); GXColor4u8(r, g, b, a);
    GXEnd();
}

} // namespace

CLoadoutWin::CLoadoutWin()
    : mFileHandle(nullptr),
      mBgFile(nullptr),
      mItemIconFile(nullptr),
      mCrystalIconFile(nullptr),
      mArtsIconFile(nullptr),
      mSkillIconFile(nullptr),
      mArcAccessor(nullptr),
      mBgArcAcc(nullptr),
      mItemIconAcc(nullptr),
      mCrystalIconAcc(nullptr),
      mArtsIconAcc(nullptr),
      mSkillIconAcc(nullptr),
      mLayout(nullptr),
      mBgLayout(nullptr),
      mBgWinPane(nullptr),
      mAnimIn(nullptr),
      mAnimInfoIn(nullptr),
      mCur(nullptr),
      mScrollBar(1),
      mState(STATE_CLOSED),
      mReady(true),
      mLoaded(false),
      mIdle(true),
      mRegionCreated(false),
      mLoadingKind(LOAD_NONE),
      mCharId(1),
      mCategory(monado::loadouts::Category::Gear),
      mTopRow(0),
      mCursorRow(0),
      mFlashRow(-1),
      mFlashFrames(0),
      mDimAlpha(0.0f) {}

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

void CLoadoutWin::applyOpenPromptHelp(CTitleAHelp& help) {
    if (cf::CfGameManager::isClassicController(-1) != 0) {
        help.setExtraHelp(0, "Loadouts", "mf00_com00_btn37.tpl"); // Classic ZL
    } else {
        help.setExtraHelp(57, "Loadouts", nullptr); // Wii Remote +
    }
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
    const CTitleAHelp::CustomHelpItem wiiItems[4] = {
        {51, "Apply", nullptr},  // A
        {126, "Save", nullptr},  // 1
        {58, "Clear", nullptr},  // 2
        {108, "Close", nullptr}, // B
    };
    help.setCustomHelp(classic ? classicItems : wiiItems, classic ? 5 : 4);
    help.layoutHelpRow(0);
}

void CLoadoutWin::ensureMemRegion() {
    if (!mRegionCreated) {
        mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x50000, "CLoadoutWin", 0);
        mRegionCreated = true;
    }
}

void CLoadoutWin::load() {
    if (mLoaded || mFileHandle != nullptr) {
        return;
    }
    mReady = false;
    mScrollBar.loadLayoutArc();

    mLoadingKind = LOAD_OPTION;
    CFileHandle* handle = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/Option.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (!mLoaded) {
        mFileHandle = handle;
        if (mFileHandle == nullptr) {
            mReady = true;
        }
    }

    mLoadingKind = LOAD_QST_WIN;
    CFileHandle* bgHandle = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/QstWin.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (mBgLayout == nullptr) {
        mBgFile = bgHandle;
    }

    mLoadingKind = LOAD_ITEM_ICON;
    CFileHandle* itemHandle =
        CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/tpl/ItemIcon.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (mItemIconAcc == nullptr) {
        mItemIconFile = itemHandle;
    }

    mLoadingKind = LOAD_CRYSTAL_ICON;
    CFileHandle* crysHandle =
        CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/tpl/CrystalIcon.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (mCrystalIconAcc == nullptr) {
        mCrystalIconFile = crysHandle;
    }

    mLoadingKind = LOAD_ARTS_ICON;
    CFileHandle* artsHandle =
        CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/ArtsList.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (mArtsIconAcc == nullptr) {
        mArtsIconFile = artsHandle;
    }

    mLoadingKind = LOAD_SKILL_ICON;
    CFileHandle* skillHandle =
        CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), "menu/jp/PassiveSkill.arc", this, 0, 0);
    mLoadingKind = LOAD_NONE;
    if (mSkillIconAcc == nullptr) {
        mSkillIconFile = skillHandle;
    }
}

void CLoadoutWin::clearPreviewIcons() {
    for (nw4r::lyt::Picture* pic : mPreviewPanes) {
        if (pic != nullptr) {
            if (nw4r::lyt::Pane* parent = pic->GetParent()) {
                parent->RemoveChild(pic);
            }
            delete pic;
        }
    }
    mPreviewPanes.clear();
}

bool CLoadoutWin::addPreviewIcon(nw4r::lyt::Pane* parent, nw4r::lyt::ArcResourceAccessor* acc, const char* tplName,
                                 f32 x, f32 y, f32 w, f32 h, bool dimmed) {
    if (parent == nullptr || acc == nullptr || tplName == nullptr || !mRegionCreated) {
        return false;
    }
    TPLPalette* pal = static_cast<TPLPalette*>(
        acc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, tplName, nullptr));
    if (pal == nullptr) {
        return false;
    }
    CLayoutRegionScope memHost(&mMemRegion);
    nw4r::lyt::Picture* pic = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(nw4r::lyt::TexMap(pal, 0));
    if (pic == nullptr) {
        return false;
    }
    pic->SetSize(nw4r::lyt::Size(w, h));
    pic->SetTranslate(nw4r::math::VEC3(x, y, 0.0f));
    if (dimmed) {
        const nw4r::ut::Color dimCol(95, 95, 95, 200);
        for (u32 v = 0; v < 4; ++v) {
            pic->SetVtxColor(v, dimCol);
        }
    }
    parent->AppendChild(pic);
    mPreviewPanes.push_back(pic);
    return true;
}

void CLoadoutWin::teardown() {
    closeFileHandle(&mFileHandle);
    closeFileHandle(&mBgFile);
    closeFileHandle(&mItemIconFile);
    closeFileHandle(&mCrystalIconFile);
    closeFileHandle(&mArtsIconFile);
    closeFileHandle(&mSkillIconFile);
    mLoaded = false;
    mReady = true;
    mState = STATE_CLOSED;
    mIdle = true;
    mDimAlpha = 0.0f;
    mTopRow = 0;
    mCursorRow = 0;
    mFlashRow = -1;
    mFlashFrames = 0;
    mAnimIn = nullptr;
    mAnimInfoIn = nullptr;
    mBgWinPane = nullptr;
    clearPreviewIcons();
    if (mLayout != nullptr) {
        delete mLayout;
        mLayout = nullptr;
    }
    if (mBgLayout != nullptr) {
        delete mBgLayout;
        mBgLayout = nullptr;
    }
    releaseArcResourceAccessor(mArcAccessor);
    mArcAccessor = nullptr;
    releaseArcResourceAccessor(mBgArcAcc);
    mBgArcAcc = nullptr;
    releaseArcResourceAccessor(mItemIconAcc);
    mItemIconAcc = nullptr;
    releaseArcResourceAccessor(mCrystalIconAcc);
    mCrystalIconAcc = nullptr;
    releaseArcResourceAccessor(mArtsIconAcc);
    mArtsIconAcc = nullptr;
    releaseArcResourceAccessor(mSkillIconAcc);
    mSkillIconAcc = nullptr;
    mCur.cleanup();
    mScrollBar.Teardown();
    if (mRegionCreated) {
        mMemRegion.deleteRegion();
        mRegionCreated = false;
    }
}

bool CLoadoutWin::OnFileEvent(CEventFile* pEventFile) {
    if (pEventFile == nullptr || pEventFile->mFileHandle == nullptr) {
        return false;
    }
    CFileHandle* fh = pEventFile->mFileHandle;

    const bool isQstWin =
        (mBgFile != nullptr && fh == mBgFile) || (mBgFile == nullptr && mLoadingKind == LOAD_QST_WIN);
    if (isQstWin) {
        u8* data = fh->getData();
        if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
            ensureMemRegion();
            CLayoutRegionScope memHost(&mMemRegion);
            mtl::MemManager::setMemInitFlag(false);
            mBgArcAcc = CLibLayout::createArcResourceAccessor();
            mBgArcAcc->Attach(data, "arc");
            buildLayout(&mBgLayout, mBgArcAcc, "mf70_cf60_qst_acp.brlyt");
            if (mBgLayout != nullptr) {
                mBgWinPane = mBgLayout->GetRootPane()->FindPaneByName("win_main", true);
                if (mBgWinPane != nullptr) {
                    hideAllExceptWindow(mBgLayout->GetRootPane(), mBgWinPane);
                    mBgWinPane->SetSize(nw4r::lyt::Size(486.0f, 336.0f));
                    mBgWinPane->SetTranslate(nw4r::math::VEC3(0.0f, 6.0f, 0.0f));
                }
            }
        }
        mBgFile = nullptr;
        return true;
    }

    const bool isItemIcon =
        (mItemIconFile != nullptr && fh == mItemIconFile) || (mItemIconFile == nullptr && mLoadingKind == LOAD_ITEM_ICON);
    if (isItemIcon) {
        u8* data = fh->getData();
        if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
            ensureMemRegion();
            CLayoutRegionScope memHost(&mMemRegion);
            mItemIconAcc = CLibLayout::createArcResourceAccessor();
            mItemIconAcc->Attach(data, "arc");
        }
        mItemIconFile = nullptr;
        if (mState == STATE_OPEN) refreshPreview();
        return true;
    }

    const bool isCrystalIcon = (mCrystalIconFile != nullptr && fh == mCrystalIconFile) ||
                               (mCrystalIconFile == nullptr && mLoadingKind == LOAD_CRYSTAL_ICON);
    if (isCrystalIcon) {
        u8* data = fh->getData();
        if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
            ensureMemRegion();
            CLayoutRegionScope memHost(&mMemRegion);
            mCrystalIconAcc = CLibLayout::createArcResourceAccessor();
            mCrystalIconAcc->Attach(data, "arc");
        }
        mCrystalIconFile = nullptr;
        if (mState == STATE_OPEN) refreshPreview();
        return true;
    }

    const bool isArtsIcon =
        (mArtsIconFile != nullptr && fh == mArtsIconFile) || (mArtsIconFile == nullptr && mLoadingKind == LOAD_ARTS_ICON);
    if (isArtsIcon) {
        u8* data = fh->getData();
        if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
            ensureMemRegion();
            CLayoutRegionScope memHost(&mMemRegion);
            mArtsIconAcc = CLibLayout::createArcResourceAccessor();
            mArtsIconAcc->Attach(data, "arc");
        }
        mArtsIconFile = nullptr;
        if (mState == STATE_OPEN) refreshPreview();
        return true;
    }

    const bool isSkillIcon = (mSkillIconFile != nullptr && fh == mSkillIconFile) ||
                             (mSkillIconFile == nullptr && mLoadingKind == LOAD_SKILL_ICON);
    if (isSkillIcon) {
        u8* data = fh->getData();
        if (pEventFile->mResult == CBM_DONE && pEventFile->mLength != 0 && data != nullptr) {
            ensureMemRegion();
            CLayoutRegionScope memHost(&mMemRegion);
            mSkillIconAcc = CLibLayout::createArcResourceAccessor();
            mSkillIconAcc->Attach(data, "arc");
        }
        mSkillIconFile = nullptr;
        if (mState == STATE_OPEN) refreshPreview();
        return true;
    }

    const bool isOption =
        (mFileHandle != nullptr && fh == mFileHandle) || (mFileHandle == nullptr && mLoadingKind == LOAD_OPTION);
    if (isOption) {
        u8* fileData = fh->getData();
        if (pEventFile->mResult != CBM_DONE || pEventFile->mLength == 0 || fileData == nullptr) {
            OSReport("CLoadoutWin: failed to load Option.arc (result=%d len=%d)\n",
                     (int)pEventFile->mResult, (int)pEventFile->mLength);
            mFileHandle = nullptr;
            mReady = true;
            return true;
        }
        ensureMemRegion();
        CLayoutRegionScope memHost(&mMemRegion);
        mtl::MemManager::setMemInitFlag(false);
        mArcAccessor = CLibLayout::createArcResourceAccessor();
        mArcAccessor->Attach(fileData, "arc");
        buildLayout(&mLayout, mArcAccessor, "mf85_opt00_opt00.brlyt");
        bindLayoutAnimTransform(mLayout, &mAnimIn, mArcAccessor, "mf85_opt00_opt00_in.brlan");
        bindLayoutAnimTransform(mLayout, &mAnimInfoIn, mArcAccessor, "mf85_opt00_opt00_info_in.brlan");
        if (mLayout == nullptr || mAnimIn == nullptr || mAnimInfoIn == nullptr) {
            teardown();
            return true;
        }
        nw4r::lyt::Pane* rootPane = mLayout->GetRootPane();
        ApplyFontToTxtPanes(rootPane, CDeviceFont::getFontInfo(1)->getFont());
        // Center the list columns cleanly now that the left category column (pic_cat01..07) is hidden.
        for (int i = 1; i <= kVisibleRows; ++i) {
            char name[32];
            std::snprintf(name, sizeof(name), "txt_head%02d", i);
            if (nw4r::lyt::Pane* head = rootPane->FindPaneByName(name, true)) {
                nw4r::math::VEC3 pos = head->GetTranslate();
                pos.x -= 56.0f;
                head->SetTranslate(pos);
            }
            std::snprintf(name, sizeof(name), "nul_btn%02d", i);
            if (nw4r::lyt::Pane* btn = rootPane->FindPaneByName(name, true)) {
                nw4r::math::VEC3 pos = btn->GetTranslate();
                pos.x -= 28.0f;
                btn->SetTranslate(pos);
            }
        }
        bindInAnim();
        mCur = CCur18(CUICfManager::getArcResourceAccessor());
        mCur.initLayout();
        mCur.SetVisible(0);
        mFileHandle = nullptr;
        mMemRegion.validateHeap();
        mLoaded = true;
        mReady = true;
        return true;
    }
    return false;
}

void CLoadoutWin::drawBackdrop(nw4r::lyt::DrawInfo* drawInfo) {
    if (mDimAlpha <= 0.001f || drawInfo == nullptr) return;
    // Soft full-screen dim behind the native Quest Window frame (no sharp-cornered custom rect).
    drawColoredQuad(0.0f, 0.0f, 1.0f, 1.0f, 18, 14, 10, static_cast<u8>(mDimAlpha * 95.0f));
    if (mBgLayout != nullptr && mBgWinPane != nullptr) {
        mBgWinPane->SetAlpha(static_cast<u8>(mDimAlpha * 245.0f));
        drawLayout(mBgLayout, drawInfo, 0, 1);
    }
}

void CLoadoutWin::bindInAnim() {
    if (mLayout == nullptr || mAnimIn == nullptr) return;
    mLayout->UnbindAllAnimation();
    mLayout->BindAnimation(mAnimIn);
    mLayout->SetAnimationEnable(mAnimIn, true);
    mLayout->Animate(0);
}

void CLoadoutWin::bindInfoAnim() {
    if (mLayout == nullptr || mAnimInfoIn == nullptr) return;
    mLayout->UnbindAllAnimation();
    mLayout->BindAnimation(mAnimInfoIn);
    mLayout->SetAnimationEnable(mAnimInfoIn, true);
    mLayout->Animate(0);
}

void CLoadoutWin::syncScrollBar() {
    if (mScrollBar.mLoaded == 0) return;
    mScrollBar.UpdateThumb(kVisibleRows, monado::loadouts::kSlotCount);
    nw4r::math::VEC3 pos(176.0f, 150.0f, 0.0f);
    mScrollBar.setRootPaneTranslate(&pos);
    mScrollBar.PlaceThumb(static_cast<u16>(mTopRow));
}

void CLoadoutWin::open(u16 charId, monado::loadouts::Category category) {
    if (!mLoaded || mState != STATE_CLOSED) {
        return;
    }
    mCharId = charId;
    mCategory = category;
    mTopRow = 0;
    mCursorRow = 0;
    mFlashRow = -1;
    mFlashFrames = 0;
    mWarningOverride.clear();
    refreshRows();
    bindInAnim();
    mAnimIn->SetFrame(0.0f);
    mLayout->Animate(0);
    mCur.SetVisible(0);
    if (mScrollBar.mLoaded != 0) {
        syncScrollBar();
        mScrollBar.requestScrollIn();
    }
    mState = STATE_IN;
    mIdle = false;
    playUISound(0xD);
}

void CLoadoutWin::close() {
    if (mState != STATE_OPEN) {
        return;
    }
    mCur.SetVisible(0);
    mFlashRow = -1;
    mFlashFrames = 0;
    if (mScrollBar.mLoaded != 0) {
        mScrollBar.requestScrollOut();
    }
    bindInfoAnim();
    mState = STATE_INFO_OUT;
    mIdle = false;
    playUISound(0xE);
}

void CLoadoutWin::triggerRowFlash(int visibleRow) {
    mFlashRow = visibleRow;
    mFlashFrames = kFlashDurationFrames;
    mCur.SetActive();
}

void CLoadoutWin::updateRowFlash() {
    if (mLayout == nullptr) return;
    for (int i = 0; i < kVisibleRows; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "nul_btn%02d", i + 1);
        nw4r::lyt::Pane* btnPane = mLayout->GetRootPane()->FindPaneByName(name, true);
        if (btnPane != nullptr) {
            f32 scale = 1.0f;
            if (i == mFlashRow && mFlashFrames > 0) {
                const f32 t = static_cast<f32>(mFlashFrames) / static_cast<f32>(kFlashDurationFrames);
                scale = 1.0f + 0.10f * t;
            }
            btnPane->SetScale(nw4r::math::VEC2(scale, scale));
        }
    }
    if (mFlashFrames > 0) {
        mFlashFrames--;
        if (mFlashFrames == 0) {
            mFlashRow = -1;
        }
    }
}

void CLoadoutWin::update() {
    if (!mLoaded || mState == STATE_CLOSED) {
        return;
    }
    switch (mState) {
    case STATE_IN:
        mDimAlpha += 0.12f;
        if (mDimAlpha > 1.0f) mDimAlpha = 1.0f;
        if (advanceAnimTransform(mAnimIn, 1.0f) != 0) {
            bindInfoAnim();
            mAnimInfoIn->SetFrame(0.0f);
            mState = STATE_INFO_IN;
        }
        break;
    case STATE_INFO_IN:
        mDimAlpha = 1.0f;
        if (advanceAnimTransform(mAnimInfoIn, 1.0f) != 0) {
            mState = STATE_OPEN;
            mIdle = true;
            mCur.SetVisible(1);
            placeCursor();
        }
        break;
    case STATE_OPEN:
        mDimAlpha = 1.0f;
        placeCursor();
        updateRowFlash();
        break;
    case STATE_INFO_OUT:
        if (AnimRewindFrame(mAnimInfoIn, 1.0f) != 0) {
            bindInAnim();
            mState = STATE_OUT;
        }
        break;
    case STATE_OUT:
        mDimAlpha -= 0.12f;
        if (mDimAlpha < 0.0f) mDimAlpha = 0.0f;
        if (AnimRewindFrame(mAnimIn, 1.0f) != 0) {
            mState = STATE_CLOSED;
            mIdle = true;
            mDimAlpha = 0.0f;
        }
        break;
    default:
        break;
    }
    mLayout->Animate(0);
    mScrollBar.UpdateDispatch();
    mCur.Update();
}

void CLoadoutWin::draw(nw4r::lyt::DrawInfo* drawInfo) {
    if (!mLoaded || mState == STATE_CLOSED) {
        return;
    }
    drawBackdrop(drawInfo);
    drawLayout(mLayout, drawInfo, 0, 1);
    if (mScrollBar.mLoaded != 0) {
        mScrollBar.draw(drawInfo);
    }
    if (mState == STATE_OPEN) {
        mCur.DrawLayout(drawInfo);
    }
}

void CLoadoutWin::placeCursor() {
    if (mLayout == nullptr) return;
    char name[32];
    std::snprintf(name, sizeof(name), "txt_head%02d", mCursorRow + 1);
    nw4r::lyt::Pane* pane = mLayout->GetRootPane()->FindPaneByName(name, true);
    nw4r::lyt::Pane* scale = mLayout->GetRootPane()->FindPaneByName("nul_proportion", true);
    if (pane != nullptr && scale != nullptr) {
        nw4r::math::VEC3 pos = ScalePaneWorldPos(pane, scale, mLayout->GetRootPane());
        mCur.setRootPaneTranslate(&pos);
    }
}

void CLoadoutWin::setCommentText(const std::string& text) {
    if (mLayout == nullptr) return;
    LayoutSetTextBoxFmtValue(mLayout, "txt_comment", const_cast<char*>(text.c_str()), nullptr);
}

void CLoadoutWin::refreshPreview() {
    if (mLayout == nullptr) return;
    clearPreviewIcons();

    if (!mWarningOverride.empty()) {
        setCommentText(mWarningOverride);
        return;
    }

    const int slot = selectedSlot();
    const cf::loadouts::SlotPreview preview = cf::loadouts::buildSlotPreview(mCharId, mCategory, slot);
    if (!preview.used) {
        setCommentText(preview.line1);
        return;
    }

    nw4r::lyt::Pane* commentPane = mLayout->GetRootPane()->FindPaneByName("txt_comment", true);
    nw4r::lyt::Pane* parentPane = commentPane != nullptr ? commentPane->GetParent() : nullptr;
    const nw4r::math::VEC3 cPos = commentPane != nullptr ? commentPane->GetTranslate() : nw4r::math::VEC3(0, 0, 0);
    const nw4r::lyt::Size cSz = commentPane != nullptr ? commentPane->GetSize() : nw4r::lyt::Size(400, 48);
    const f32 leftX = cPos.x - cSz.width * 0.5f + 40.0f;
    const f32 row1Y = cPos.y + cSz.height * 0.5f - 27.0f;
    const f32 row2Y = cPos.y + cSz.height * 0.5f - 49.0f;

    std::string text;

    // 1) Arts Loadout: all equipped arts icons packed left-to-right on row 1, names + count on row 2.
    if (preview.hasArtsRow) {
        int drawn = 0;
        for (int s = 0; s < 8; ++s) {
            if (preview.artsBaseIds[s] == 0 && preview.artsIconIds[s] == 0) {
                continue;
            }
            const f32 ix = leftX + drawn * 30.0f;
            if (preview.artsBaseIds[s] != 0) {
                addPreviewIcon(parentPane, mArtsIconAcc, MakeTplNameSysFile(preview.artsBaseIds[s]), ix, row1Y, 24.0f,
                               24.0f, false);
            }
            if (preview.artsIconIds[s] != 0) {
                addPreviewIcon(parentPane, mArtsIconAcc, MakeTplNameSysFile(preview.artsIconIds[s]), ix, row1Y, 24.0f,
                               24.0f, false);
            }
            drawn++;
        }
        text = " \n" + preview.line2;
        setCommentText(text);
        return;
    }

    // 2) Skills Loadout: Skill Tree emblem + linked skill shape icons on row 1, text on row 2.
    if (preview.skillBranch != 0) {
        f32 cursorX = leftX;
        char crestTpl[48];
        std::snprintf(crestTpl, sizeof(crestTpl), "mf20_skl01_pc%02dcat%02d.tpl", (int)mCharId, (int)preview.skillBranch);
        if (addPreviewIcon(parentPane, mSkillIconAcc, crestTpl, cursorX + 28.0f, row1Y, 76.0f, 22.0f, false)) {
            cursorX += 84.0f;
        }
        if (preview.linkedIconCount > 0) {
            for (int i = 0; i < preview.linkedIconCount; ++i) {
                const char group = (preview.linkedTargets[i] == 2) ? 'b' : (preview.linkedTargets[i] == 3 ? 'c' : 'a');
                char shapeTpl[48];
                std::snprintf(shapeTpl, sizeof(shapeTpl), "mf20_skl02_icnbs_%c%02d.tpl", group, i % 5);
                addPreviewIcon(parentPane, mSkillIconAcc, shapeTpl, cursorX + i * 24.0f, row1Y, 20.0f, 20.0f, false);
            }
        } else {
            // Show 5 subtle empty skill link sockets when no skills are linked yet.
            for (int i = 0; i < 5; ++i) {
                char shapeTpl[48];
                std::snprintf(shapeTpl, sizeof(shapeTpl), "mf20_skl02_icnbs_e%02d.tpl", i);
                addPreviewIcon(parentPane, mSkillIconAcc, shapeTpl, cursorX + i * 24.0f, row1Y, 18.0f, 18.0f, true);
            }
        }
        text = " \n" + preview.line2;
        setCommentText(text);
        return;
    }

    // 3) Equipment / Character Loadout:
    //    Row 1: [Weapon Icon] Weapon Name   [Head] [Body] [Arms] [Legs] [Feet]
    //    Row 2: [Gem Icon] Gem ... (Equipment) or Skills/Arts/Gems summary (Character)
    bool hasWeaponIcon = false;
    if (preview.weaponIconId != 0) {
        hasWeaponIcon =
            addPreviewIcon(parentPane, mItemIconAcc, MakeTplNameSysFile(preview.weaponIconId), leftX, row1Y, 20.0f, 20.0f);
    }
    for (int s = 0; s < 5; ++s) {
        if (preview.armorIconIds[s] != 0) {
            addPreviewIcon(parentPane, mItemIconAcc, MakeTplNameSysFile(preview.armorIconIds[s]),
                           leftX + 188.0f + s * 28.0f, row1Y, 21.0f, 21.0f);
        }
    }

    if (hasWeaponIcon) {
        text += "     ";
    }
    text += preview.line1;

    if (!preview.gems.empty()) {
        text += "\n";
        const int count = static_cast<int>(preview.gems.size()) < 3 ? static_cast<int>(preview.gems.size()) : 3;
        for (int i = 0; i < count; ++i) {
            const auto& gp = preview.gems[i];
            const bool drewIcon = addPreviewIcon(parentPane, mCrystalIconAcc, gemElementTplName(gp.element),
                                                 leftX + i * 116.0f, row2Y, 18.0f, 18.0f, !gp.present);
            if (i > 0) {
                text += "   ";
            }
            if (drewIcon) {
                text += "     ";
            }
            std::string lbl = gp.label;
            if (lbl.size() > 14) {
                lbl.resize(14);
            }
            text += lbl;
            while (lbl.size() < 14 && i + 1 < count) {
                text += ' ';
                lbl += ' ';
            }
        }
    } else if (!preview.line2.empty()) {
        text += "\n";
        text += preview.line2;
    }

    setCommentText(text);
}

void CLoadoutWin::refreshRows() {
    if (mLayout == nullptr) return;
    for (int i = 0; i < kVisibleRows; ++i) {
        const int slotIdx = mTopRow + i;
        char name[32];
        // Hide the left Option category column completely (no character name beside Loadout 1).
        std::snprintf(name, sizeof(name), "pic_cat%02d", i + 1);
        if (nw4r::lyt::Pane* catPane = mLayout->GetRootPane()->FindPaneByName(name, true)) {
            catPane->SetVisible(false);
        }
        std::snprintf(name, sizeof(name), "txt_cat%02d", i + 1);
        LayoutSetTextBoxFmtValue(mLayout, name, const_cast<char*>(""), nullptr);

        std::string title = monado::loadouts::formatSlotTitle(mCharId, mCategory, slotIdx);
        std::snprintf(name, sizeof(name), "txt_head%02d", i + 1);
        LayoutSetTextBoxFmtValue(mLayout, name, const_cast<char*>(title.c_str()), nullptr);

        std::string summary = cf::loadouts::formatSlotSummary(mCharId, mCategory, slotIdx);
        std::snprintf(name, sizeof(name), "txt_btn%02d", i + 1);
        LayoutSetTextBoxFmtValue(mLayout, name, const_cast<char*>(summary.c_str()), nullptr);

        std::snprintf(name, sizeof(name), "pic_bcln%02d", i + 1);
        if (nw4r::lyt::Pane* bcln = mLayout->GetRootPane()->FindPaneByName(name, true)) {
            bcln->SetVisible(false);
        }
    }

    syncScrollBar();
    refreshPreview();
}

CLoadoutWin::InputResult CLoadoutWin::handleInput(cf::CfPadData* pad) {
    if (mState != STATE_OPEN || !mIdle || pad == nullptr) {
        return INPUT_NONE;
    }

    const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
    const u32 turbo = pad->mTurboPressButtonFlags;
    const u32 pressed = pad->mPad.mPressedButtonFlags;

    const u32 confirmBtn = classic ? PAD_INPUT_FLAG_CLASSIC_A : PAD_INPUT_FLAG_CORE_A;
    const u32 cancelBtn = classic ? PAD_INPUT_FLAG_CLASSIC_B : PAD_INPUT_FLAG_CORE_B;
    const u32 saveBtn = classic ? PAD_INPUT_FLAG_CLASSIC_X : PAD_INPUT_FLAG_1;
    const u32 clearBtn = classic ? PAD_INPUT_FLAG_CLASSIC_Y : PAD_INPUT_FLAG_2;
    const bool renamePrev =
        classic ? ((turbo & PAD_INPUT_FLAG_CLASSIC_L) != 0) : ((turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0);
    const bool renameNext =
        classic ? ((turbo & PAD_INPUT_FLAG_CLASSIC_R) != 0) : ((turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0);

    if ((turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
        if (mCursorRow > 0) {
            mCursorRow--;
        } else if (mTopRow > 0) {
            mTopRow--;
        } else {
            mTopRow = monado::loadouts::kSlotCount - kVisibleRows;
            mCursorRow = kVisibleRows - 1;
        }
        mWarningOverride.clear();
        refreshRows();
        placeCursor();
        playUISound(2);
        return INPUT_NONE;
    }
    if ((turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
        if (mCursorRow + 1 < kVisibleRows) {
            mCursorRow++;
        } else if (mTopRow + kVisibleRows < monado::loadouts::kSlotCount) {
            mTopRow++;
        } else {
            mTopRow = 0;
            mCursorRow = 0;
        }
        mWarningOverride.clear();
        refreshRows();
        placeCursor();
        playUISound(2);
        return INPUT_NONE;
    }
    if (renamePrev || renameNext) {
        monado::loadouts::cycleSlotPresetName(mCharId, mCategory, selectedSlot(), renameNext ? 1 : -1);
        mWarningOverride.clear();
        refreshRows();
        playUISound(2);
        return INPUT_NONE;
    }
    if ((pressed & cancelBtn) != 0) {
        close();
        return INPUT_CLOSED;
    }
    const int slot = selectedSlot();
    if ((pressed & saveBtn) != 0) {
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
        mWarningOverride.clear();
        refreshRows();
        triggerRowFlash(mCursorRow);
        playUISound(0x93);
        return INPUT_NONE;
    }
    if ((pressed & clearBtn) != 0) {
        if (monado::loadouts::isSlotUsed(mCharId, mCategory, slot)) {
            monado::loadouts::clearSlot(mCharId, mCategory, slot);
            mWarningOverride.clear();
            refreshRows();
            triggerRowFlash(mCursorRow);
            playUISound(0x77);
        } else {
            playUISound(5);
        }
        return INPUT_NONE;
    }
    if ((pressed & confirmBtn) != 0) {
        if (cf::fights::isCharacterInBattle(mCharId)) {
            mWarningOverride = "Cannot apply while in battle.";
            refreshRows();
            playUISound(5);
            return INPUT_NONE;
        }
        if (!monado::loadouts::isSlotUsed(mCharId, mCategory, slot)) {
            mWarningOverride.clear();
            refreshRows();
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
            mWarningOverride = cf::loadouts::formatApplyReport(report);
        } else {
            mWarningOverride.clear();
        }
        refreshRows();
        triggerRowFlash(mCursorRow);
        playUISound(report.totalSkipped() > 0 ? 0x12 : 3);
        return report.gearChanged ? INPUT_APPLIED_GEAR_CHANGED : INPUT_APPLIED;
    }

    return INPUT_NONE;
}
