#include "kyoshin/cf/CfMapItemManager.hpp"
#include "kyoshin/CTitle.hpp"
#include "kyoshin/MenuUtil.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CEventFile.hpp"

#include <nw4r/math.h>
#include <stdio.h>
#include "kyoshin/CSysWin.hpp"
#include "kyoshin/cf/CfNandManager.hpp"
#include "monado/profiles.hpp"

void (CTitleLogo::*CTitleLogo::sStateFuncs[4])() = {
    &CTitleLogo::stepClosed,
    &CTitleLogo::stepIn,
    &CTitleLogo::stepLoop,
    &CTitleLogo::stepOut,
};
void (CTitleMenu::*CTitleMenu::sStateFuncs[7])() = {
    &CTitleMenu::stepClosed,
    &CTitleMenu::stepAnyKeyIn,
    &CTitleMenu::stepAnyKey,
    &CTitleMenu::stepAnyKeyOn,
    &CTitleMenu::stepIn,
    &CTitleMenu::stepLoop,
    &CTitleMenu::stepOut,
};
void (CTitle::*CTitle::sStateFuncs[7])() = {
    &CTitle::stepClosed,
    &CTitle::stepAnyKeyIn,
    &CTitle::stepAnyKey,
    &CTitle::stepAnyKeyOn,
    &CTitle::stepIn,
    &CTitle::stepSelect,
    &CTitle::stepOut,
};

// The live title screen, for the callback of the save data check. name-guess
static CTitle* sCurrentTitle;

CTitleLogo::CTitleLogo() {
    mArcResAcc = nullptr;
    mpLayout = nullptr;
    mAnimIn = nullptr;
    mAnimLoop = nullptr;
    mAnimOut = nullptr;
    mActive = 0;
    mIdle = 1;
    mState = LOGO_STATE_CLOSED;
}

CTitleLogo::~CTitleLogo() {}

void CTitleLogo::build(nw4r::lyt::ArcResourceAccessor* arcResAcc) {
    mArcResAcc = arcResAcc;
    buildLayout(&mpLayout, mArcResAcc, "mf99_title00.brlyt");
    bindLayoutAnimTransform(mpLayout, &mAnimIn, mArcResAcc, "mf99_title00_in.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimLoop, mArcResAcc, "mf99_title00_roop.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimOut, mArcResAcc, "mf99_title00_out.brlan");
    mpLayout->UnbindAllAnimation();
}

void CTitleLogo::update() {
    if (mpLayout == nullptr || mActive == 0) {
        return;
    }
    (this->*sStateFuncs[mState])();
    mpLayout->Animate(0);
}
void CTitleLogo::draw(nw4r::lyt::DrawInfo* drawInfo) {
    if (mpLayout == nullptr || mActive == 0) {
        return;
    }
    drawLayout(
        mpLayout, drawInfo, 0, 1);
}

void CTitleLogo::release() {
    if (mpLayout != nullptr) {
        delete mpLayout;
        mpLayout = nullptr;
    }
}

void CTitleLogo::beginOpen() {
    if (mState == LOGO_STATE_CLOSED) {
        mState = LOGO_STATE_IN;
        bindInAnim();
        mActive = 1;
        mIdle = 0;
    }
}

void CTitleLogo::beginClose() {
    if (mState == LOGO_STATE_LOOP) {
        mState = LOGO_STATE_OUT;
        bindOutAnim();
        mIdle = 0;
    }
}

// Jumps to the end of the in animation.
void CTitleLogo::skipIn() {
    if (mState == LOGO_STATE_IN) {
        mAnimIn->SetFrame((float)mAnimIn->GetFrameSize() - 1.0f);
        mpLayout->Animate(0);
        mState = LOGO_STATE_LOOP;
        bindLoopAnim();
        mIdle = 1;
    }
}

void CTitleLogo::stepClosed() {}

void CTitleLogo::stepIn() {
    if (advanceAnimTransform(mAnimIn, 1.0f)) {
        mState = LOGO_STATE_LOOP;
        bindLoopAnim();
        mIdle = 1;
    }
}

void CTitleLogo::stepLoop() { advanceAnimTransform(mAnimLoop, 1.0f); }

void CTitleLogo::stepOut() {
    if (advanceAnimTransform(mAnimOut, 1.0f) != 0) {
        mState = LOGO_STATE_CLOSED;
        bindInAnim();
        mActive = 0;
        mIdle = 1;
    }
}

void CTitleLogo::bindInAnim() {
    mpLayout->UnbindAnimation(mAnimOut);
    mpLayout->BindAnimation(mAnimIn);
    mpLayout->SetAnimationEnable(mAnimIn, true);
    mAnimIn->SetFrame(0.0f);
    mpLayout->Animate(0);
}

void CTitleLogo::bindLoopAnim() {
    mpLayout->UnbindAnimation(mAnimIn);
    mpLayout->BindAnimation(mAnimLoop);
    mpLayout->SetAnimationEnable(mAnimLoop, true);
    mAnimLoop->SetFrame(0.0f);
    mpLayout->Animate(0);
}

void CTitleLogo::bindOutAnim() {
    mpLayout->UnbindAnimation(mAnimLoop);
    mpLayout->BindAnimation(mAnimOut);
    mpLayout->SetAnimationEnable(mAnimOut, true);
    mAnimOut->SetFrame(0.0f);
    mpLayout->Animate(0);
}

CTitleMenu::CTitleMenu() {
    mArcResAcc = nullptr;
    mpLayout = nullptr;
    mAnimAnyKeyIn = nullptr;
    mAnimAnyKeyLoop = nullptr;
    mAnimAnyKeyOn = nullptr;
    mAnimIn = nullptr;
    mAnimLoop = nullptr;
    mAnimOut = nullptr;
    mActive = 0;
    mIdle = 1;
    mState = MENU_STATE_CLOSED;
}

CTitleMenu::~CTitleMenu() {}

// The second entry is grey with PAUSE_FLAG_SAVE_DISABLED.
void CTitleMenu::build(nw4r::lyt::ArcResourceAccessor* arcResAcc) {
    mArcResAcc = arcResAcc;
    buildLayout(&mpLayout, mArcResAcc, "mf99_title01.brlyt");
    bindLayoutAnimTransform(mpLayout, &mAnimAnyKeyIn, mArcResAcc, "mf99_title01_anykey_in.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimAnyKeyLoop, mArcResAcc, "mf99_title01_anykey_roop.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimAnyKeyOn, mArcResAcc, "mf99_title01_anykey_on.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimIn, mArcResAcc, "mf99_title01_in.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimLoop, mArcResAcc, "mf99_title01_roop.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimOut, mArcResAcc, "mf99_title01_out.brlan");
    mpLayout->UnbindAllAnimation();
    addProfiles(); // PC version
    if ((gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED) != 0) {
        PaneSetTevColorsByName(mpLayout, "pic_menu01_00",
            &static_cast<const GXColorS10&>(CColorS10(0x80, 0x80, 0x80, 0x00)),
            &static_cast<const GXColorS10&>(CColorS10(0x80, 0x80, 0x80, 0xff)));
    }
}

// PC version: the texts of the others are pictures, so this one is drawn to look like them. It comes and goes with their
// parent.
void CTitleMenu::addProfiles() {
    constexpr f32 kX = -39.0f, kY = -164.0f; // below the others, each 26 lower
    mProfiles = std::make_unique<page_drawing::Pane>(nw4r::lyt::Size(128.0f, 20.0f), [this](u8 alpha) { drawProfiles(alpha); });
    mProfiles->SetName("nul_menu03");
    mProfiles->SetTranslate({kX, kY, 0.0f});
    nw4r::lyt::Pane* menu = mpLayout->GetRootPane()->FindPaneByName("nul_menu", true);
    mProfiles->SetLocationAdjust(mpLayout->GetRootPane()->FindPaneByName("nul_menu02", true)->IsLocationAdjust());
    menu->AppendChild(mProfiles.get());
}

void CTitleMenu::drawProfiles(u8 alpha) {
    using namespace page_drawing;
    const auto draw = [alpha](const wchar_t* text, f32 x, f32 y, f32 height, Align align) {
        constexpr Style kOutline = inColor(0x3A4458FF), kLight = {0xFFFFFF00, 0xFFFFFFFF, 0xFFFFFFFF, 0xD8DCE6FF};
        for (const f32 dx : {-1.2f, 0.0f, 1.2f}) {
            for (const f32 dy : {-1.2f, 0.0f, 1.2f}) {
                drawText(text, x + dx, y + dy, height, kOutline, static_cast<u8>(alpha / 2), align);
            }
        }
        for (const f32 dx : {-0.3f, 0.3f}) { // as bold as the pictures
            drawText(text, x + dx, y, height, kLight, alpha, align);
        }
    };
    draw(L"Profiles", 39.0f, 0.0f, 20.0f, Align::Center);
    if (const auto profile = monado::profiles::getCurrent()) { // on the other side of the copyright, at its height
        const std::string mode = monado::profiles::getModeName(profile->mode);
        const std::string text = profile->name.compare(0, mode.size(), mode) == 0 ? profile->name : profile->name + " (" + mode + ")";
        wchar_t name[64];
        Utf8ToWcsCopyFix(text.c_str(), name, 64);
        draw(name, -245.0f, 21.0f, 17.0f, Align::Left);
    }
}

void CTitleMenu::update() {
    if (mpLayout == nullptr || mActive == 0) {
        return;
    }
    (this->*sStateFuncs[mState])();
    mpLayout->Animate(0);
}

void CTitleMenu::draw(nw4r::lyt::DrawInfo* drawInfo) {
    if (mpLayout == nullptr || mActive == 0) {
        return;
    }
    drawLayout(
        mpLayout, drawInfo, 0, 1);
}

void CTitleMenu::release() {
    if (mpLayout == nullptr) {
        return;
    }
    delete mpLayout;
    mpLayout = nullptr;
    mProfiles.reset();
}

void CTitleMenu::beginAnyKey() {
    if (mState == MENU_STATE_CLOSED) {
        mState = MENU_STATE_ANY_KEY_IN;
        bindAnyKeyInAnim();
        mActive = 1;
        mIdle = 0;
    }
}

void CTitleMenu::decideAnyKey() {
    if (mState == MENU_STATE_ANY_KEY) {
        mState = MENU_STATE_ANY_KEY_ON;
        bindAnyKeyOnAnim();
        mIdle = 0;
    }
}

void CTitleMenu::beginOpen() {
    if (mState != MENU_STATE_ANY_KEY_ON)
        return;
    mState = MENU_STATE_IN;
    bindInAnim();
    mActive = 1;
    mIdle = 0;
}

void CTitleMenu::beginClose() {
    if (mState == MENU_STATE_LOOP) {
        mState = MENU_STATE_OUT;
        bindOutAnim();
        mIdle = 0;
    }
}

nw4r::math::VEC3 CTitleMenu::calcCursorPos(u8 val) {
    char buf[0x28];
    sprintf(buf, "nul_menu%02d", val);
    nw4r::lyt::Pane* pPaneA = mpLayout->GetRootPane()->FindPaneByName(buf, true);
    nw4r::lyt::Pane* pPaneB = mpLayout->GetRootPane()->FindPaneByName("nul_proportion", true);
    return ScalePaneWorldPos(pPaneA, pPaneB, mpLayout->GetRootPane());
}

// Jumps to the end of the in animation.
void CTitleMenu::skipIn() {
    if (mState == MENU_STATE_IN) {
        mAnimIn->SetFrame((float)mAnimIn->GetFrameSize() - 1.0f);
        mpLayout->Animate(0);
        mState = MENU_STATE_LOOP;
        bindLoopAnim();
        mIdle = 1;
    }
}

void CTitleMenu::stepClosed() {}

void CTitleMenu::stepAnyKeyIn() {
    if (advanceAnimTransform(mAnimAnyKeyIn, 1.0f)) {
        mState = MENU_STATE_ANY_KEY;
        bindAnyKeyLoopAnim();
        mIdle = 1;
    }
}

void CTitleMenu::stepAnyKey() { advanceAnimTransform(mAnimAnyKeyLoop, 1.0f); }

void CTitleMenu::stepAnyKeyOn() {
    if (advanceAnimTransform(mAnimAnyKeyOn, 1.0f) != 0) {
        mActive = 0;
        mIdle = 1;
    }
}

void CTitleMenu::stepIn() {
    if (advanceAnimTransform(mAnimIn, 1.0f)) {
        mState = MENU_STATE_LOOP;
        bindLoopAnim();
        mIdle = 1;
    }
}

void CTitleMenu::stepLoop() { advanceAnimTransform(mAnimLoop, 1.0f); }

void CTitleMenu::stepOut() {
    if (advanceAnimTransform(mAnimOut, 1.0f) != 0) {
        mState = MENU_STATE_CLOSED;
        bindInAnim();
        mActive = 0;
        mIdle = 1;
    }
}

void CTitleMenu::bindAnyKeyInAnim() {
    mpLayout->UnbindAnimation(mAnimOut);
    mpLayout->BindAnimation(mAnimAnyKeyIn);
    mpLayout->SetAnimationEnable(mAnimAnyKeyIn, true);
    mAnimAnyKeyIn->SetFrame(0.0f);
    mpLayout->Animate(0);
}

void CTitleMenu::bindAnyKeyLoopAnim() {
    mpLayout->UnbindAnimation(mAnimAnyKeyIn);
    mpLayout->BindAnimation(mAnimAnyKeyLoop);
    mpLayout->SetAnimationEnable(mAnimAnyKeyLoop, true);
    mAnimAnyKeyLoop->SetFrame(0.0f);
    mpLayout->Animate(0);
}

void CTitleMenu::bindAnyKeyOnAnim() {
    mpLayout->UnbindAnimation(mAnimAnyKeyLoop);
    mpLayout->BindAnimation(mAnimAnyKeyOn);
    mpLayout->SetAnimationEnable(mAnimAnyKeyOn, true);
    mAnimAnyKeyOn->SetFrame(0.0f);
    mpLayout->Animate();
}

void CTitleMenu::bindInAnim() {
    mpLayout->UnbindAnimation(mAnimAnyKeyOn);
    mpLayout->BindAnimation(mAnimIn);
    mpLayout->SetAnimationEnable(mAnimIn, true);
    mAnimIn->SetFrame(0.0f);
    mpLayout->Animate();
}

void CTitleMenu::bindLoopAnim() {
    mpLayout->UnbindAnimation(mAnimIn);
    mpLayout->BindAnimation(mAnimLoop);
    mpLayout->SetAnimationEnable(mAnimLoop, true);
    mAnimLoop->SetFrame(0.0f);
    mpLayout->Animate(0);
}

void CTitleMenu::bindOutAnim() {
    mpLayout->UnbindAnimation(mAnimLoop);
    mpLayout->BindAnimation(mAnimOut);
    mpLayout->SetAnimationEnable(mAnimOut, true);
    mAnimOut->SetFrame(0.0f);
    mpLayout->Animate(0);
}

CTitle::CTitle()
    : mArcFile(nullptr), mArcResAcc(nullptr), mLoaded(1), mpAction(nullptr), mState(TITLE_STATE_CLOSED),
      mCursor(-1), mCur(nullptr) {}

CTitle::~CTitle() {}

void CTitle::startLoad() {
    mArcFile = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(),
                                              "menu/jp/Title.arc", this, 0, 0);
    CDeviceFile::setHandleTailAlloc(mArcFile);
    // PC version: no saves before there is a profile
    if (!monado::profiles::getCurrent() || cf::CfNandManager::queueSlotHeaders(onSlotHeadersRead) == 0) {
        mCursor = ITitleMenu::TITLE_ENTRY_START;
    }
    mLoaded = 0;
    sCurrentTitle = this;
}

void CTitle::update() {
    (this->*sStateFuncs[mState])();
    mLogo.update();
    mMenu.update();
    mCur.Update();
}

void CTitle::draw(nw4r::lyt::DrawInfo* drawInfo) {
    mLogo.draw(drawInfo);
    mMenu.draw(drawInfo);
    mCur.DrawLayout(drawInfo);
}

void CTitle::teardown() {
    closeFileHandle(&mArcFile);
    mLogo.release();
    mMenu.release();
    mCur.cleanup();
    releaseArcResourceAccessor(mArcResAcc);
    mArcResAcc = nullptr;
    mMemRegion.deleteRegion();
    sCurrentTitle = nullptr;
}

bool CTitle::isLoadDone() {
    bool r = false;
    if (mLoaded != 0 && mCursor != -1) {
        r = true;
    }
    return r;
}

bool CTitle::isIdle() {
    bool r = false;
    if (mLogo.mIdle != 0 && mMenu.mIdle != 0) {
        r = true;
    }
    return r;
}

void CTitle::beginOpen() {
    if (mState != TITLE_STATE_CLOSED) return;
    mState = TITLE_STATE_ANY_KEY_IN;
    mMenu.beginAnyKey();
}

void CTitle::beginClose() {
    if (mState == TITLE_STATE_SELECT) {
        mState = TITLE_STATE_OUT;
        mLogo.beginClose();
        mMenu.beginClose();
        mCur.SetVisible(0);
    }
}

void CTitle::decideAnyKey() {
    if (mState != TITLE_STATE_ANY_KEY) return;
    mState = TITLE_STATE_ANY_KEY_ON;
    mMenu.decideAnyKey();
}

void CTitle::moveCursorUp() {
    if (mState == TITLE_STATE_SELECT) {
        mCursor = mCursor - 1;
        if (mCursor < 0) {
            mCursor = ITitleMenu::TITLE_ENTRY_NUM - 1;
        }
        nw4r::math::VEC3 pos = mMenu.calcCursorPos(mCursor);
        mCur.setRootPaneTranslate(&pos);
        playUISound(1);
    }
}

void CTitle::moveCursorDown() {
    if (mState == TITLE_STATE_SELECT) {
        mCursor = mCursor + 1;
        if (mCursor >= ITitleMenu::TITLE_ENTRY_NUM) {
            mCursor = 0;
        }
        nw4r::math::VEC3 pos = mMenu.calcCursorPos(mCursor);
        mCur.setRootPaneTranslate(&pos);
        playUISound(1);
    }
}

// Tells the chosen entry to the owner; returns 1 for the start of a new game.
int CTitle::confirmSelection() {
    if (mState != TITLE_STATE_SELECT) {
        return 0;
    }
    mpAction->onTitleMenuSelect(mCursor);
    int result = 0;
    if (mCursor == ITitleMenu::TITLE_ENTRY_LOAD && (gmPauseFlags & PAUSE_FLAG_SAVE_DISABLED) != 0) {
        result = 1;
    }
    if (result != 0) {
        playUISound(5);
    } else {
        playUISound(4);
    }
    return mCursor == ITitleMenu::TITLE_ENTRY_START;
}

void CTitle::skipIn() {
    mLogo.skipIn();
    mMenu.skipIn();
}

void CTitle::stepClosed() {}

void CTitle::stepAnyKeyIn() {
    if (mMenu.mIdle == 0) {
        return;
    }
    mState = TITLE_STATE_ANY_KEY;
}

void CTitle::stepAnyKey() {}

void CTitle::stepAnyKeyOn() {
    if (mMenu.mIdle != 0) {
        mState = TITLE_STATE_IN;
        mLogo.beginOpen();
        mMenu.beginOpen();
    }
}

void CTitle::stepIn() {
    if (mLogo.mIdle != 0 && mMenu.mIdle != 0) {
        mState = TITLE_STATE_SELECT;
        mCur.SetVisible(1);
        nw4r::math::VEC3 pos = mMenu.calcCursorPos(mCursor);
        mCur.setRootPaneTranslate(&pos);
    }
}

void CTitle::stepSelect() {}

void CTitle::stepOut() {
    if (mLogo.mIdle == 0) return;
    if (mMenu.mIdle == 0) return;
    mState = TITLE_STATE_CLOSED;
}

void CTitle::onSlotHeadersRead(u32 type, u32 slot, u32 ok, s32 result, void* payload) {
    // With save data the cursor starts at the load entry.
    if (sCurrentTitle) sCurrentTitle->mCursor = ok;
}

bool CTitle::OnFileEvent(CEventFile* pEventFile) {
    if (mArcFile == pEventFile->mFileHandle) {
        mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x10000,
                                "CTitle", 1);
        CLayoutRegionScope regionGuard(&mMemRegion);
        u8* fileData = mArcFile->getData();
        mtl::MemManager::setMemInitFlag(false);
        mArcResAcc = CLibLayout::createArcResourceAccessor();
        mArcResAcc->Attach(fileData, "arc");
        mLogo.build(mArcResAcc);
        mMenu.build(mArcResAcc);
        mCur = CCur18(mArcResAcc);
        mCur.initLayout();
        mLoaded = 1;
        mArcFile = nullptr;
        mMemRegion.validateHeap();
        return true;
    }
    return false;
}
