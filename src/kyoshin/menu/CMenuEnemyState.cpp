#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include "kyoshin/cf/CfPopManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/menu/CMenuEnemyState.hpp"
#include "libs/monolib/src/scn/CScnItemModelNw4r.hpp"
#include "kyoshin/cf/object/CfObjectSelectorObj.hpp"
#include "kyoshin/cf/object/CfObjectPoint.hpp"
#include "kyoshin/cf/object/CfObjectEne.hpp"
#include "kyoshin/cf/CVision.hpp"
#include "kyoshin/CColorS10.hpp"
#include "kyoshin/cf/chain/CChainTimer.hpp"
#include "kyoshin/menu/StatusIcons.hpp" // PC version
#include <types.h>
#include <nw4r/ut/ut_PackedFont.h>
#include "kyoshin/cf/object/CfObjectObj.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/SplitView.hpp"
#include "kyoshin/cf/CfMapItemManager.hpp"

#include "monolib/scn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/DisplayMotion.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/MarkerMotion.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/util/reslist.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include "decomp.h"
#include <nw4r/math.h>
#include <revolution/GX.h>
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/object/CfObject.hpp"
#include "kyoshin/cf/object/CObjectState.hpp"
#include "kyoshin/cf/object/CActorParam.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"

// name-guess: MenuEnemyPanel::setKind. What the object is, by its flags.
inline void MenuEnemyPanel::setKind(const cf::CfObject* object) {
    isPc = (object->mKindFlags & cf::CfObject::KIND_PC) != 0;
    isEnemy = (object->mKindFlags & cf::CfObject::KIND_ENE) != 0;
    isNpc = (object->mKindFlags & cf::CfObject::KIND_NPC) != 0;
    isPoint = (object->mKindFlags & cf::CfObject::KIND_POINT) != 0;
    isTbox = 0;
}

CMenuEnemyState* CMenuEnemyState::sInstance;

// TEV colour pairs (black, white) of the target marker: the layout's own, then
// enemy, NPC and point. name-guess. The alphas are copied from the layout's pair in Init.
CColorS10 sMarkerDefaultBlack(0, 0, 0, 0);
CColorS10 sMarkerDefaultWhite(0, 0, 0, 0);
CColorS10 sMarkerEnemyBlack(120, 0, 0, 0);
CColorS10 sMarkerEnemyWhite(255, 90, 50, 0);
CColorS10 sMarkerNpcBlack(84, 67, 0, 0);
CColorS10 sMarkerNpcWhite(255, 255, 0, 0);
CColorS10 sMarkerPointBlack(0, 35, 110, 0);
CColorS10 sMarkerPointWhite(70, 180, 255, 0);

#include "kyoshin/cf/object/CfObjectPc.hpp"
#include "kyoshin/cf/CBattleManager.hpp"

#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "monado/config.hpp"

// The steps of update(); each finishes its animation and moves to the next state.
void CPcSelectCursor::stepShow() {
    if (advanceAnimTransform(mAnimIn, 1.0f) != 0) {
        mIdle = true;
        mState = PC_CURSOR_OPEN;
    }
}
void CPcSelectCursor::stepHide() {
    if (AnimRewindFrame(mAnimIn, 1.0f) != 0) {
        mIdle = true;
        mState = PC_CURSOR_CLOSED;
    }
}
void CPcSelectCursor::stepDecide() {
    if (advanceAnimTransform(mAnimOn, 1.0f) != 0) {
        mAnimOn->SetFrame(0.0f);
        mpLayout->Animate(0);
        mpLayout->SetAnimationEnable(mAnimOn, false);
        mpLayout->SetAnimationEnable(mAnimIn, true);
        mState = PC_CURSOR_CLOSING;
    }
}

// Step the show/hide animation, then follow the target while shown.
void CPcSelectCursor::update() {
    switch (mState) {
    case PC_CURSOR_OPENING:
        stepShow();
        break;
    case PC_CURSOR_CLOSING:
        stepHide();
        break;
    case PC_CURSOR_DECIDED:
        stepDecide();
        break;
    }
    if (mState != PC_CURSOR_CLOSED) {
        updatePosition();
    }

    mpLayout->Animate(0);
}

CPcSelectCursor::CPcSelectCursor()
    : mScene(nullptr), mMemRegion() {
    mArcResAcc = nullptr;
    mpLayout = nullptr;
    mAnimIn = nullptr;
    mAnimOn = nullptr;
    mCursorPane = nullptr;
    mCursorPic02 = nullptr;
    mCursorPic03 = nullptr;
    mCursorFPane = nullptr;
    mCursorFPic02 = nullptr;
    mCursorFPic03 = nullptr;
    mIdle = true;
    mState = PC_CURSOR_CLOSED;
}

CPcSelectCursor::~CPcSelectCursor() {
}

void CPcSelectCursor::build() {
    mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x2000,
                             "CPcSelectCursor", 0);
    CLayoutRegionScope regionGuard(&mMemRegion);
    mtl::MemManager::setMemInitFlag(false);

    buildLayout(&mpLayout,
                  mArcResAcc,
                  "mf80_info00_target_pc.brlyt");
    bindLayoutAnimTransform(mpLayout, &mAnimIn,
                  mArcResAcc,
                  "mf80_info00_target_pc_in.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimOn,
                  mArcResAcc,
                  "mf80_info00_target_pc_on.brlan");

    mCursorPane = mpLayout->GetRootPane()->FindPaneByName(
        "nul_crs", true);
    mCursorFPane = mpLayout->GetRootPane()->FindPaneByName(
        "nul_crs_f", true);
    mCursorPic02 = mpLayout->GetRootPane()->FindPaneByName(
        "pic_crs02", true);
    mCursorPic03 = mpLayout->GetRootPane()->FindPaneByName(
        "pic_crs03", true);
    mCursorFPic02 = mpLayout->GetRootPane()->FindPaneByName(
        "pic_crs_f02", true);
    mCursorFPic03 = mpLayout->GetRootPane()->FindPaneByName(
        "pic_crs_f03", true);

    mpLayout->SetAnimationEnable(mAnimOn, false);
    mpLayout->SetAnimationEnable(mAnimIn, true);
    mpLayout->Animate(0);
}

void CPcSelectCursor::activate() {
    if (mState == PC_CURSOR_CLOSED) {
        mState = PC_CURSOR_OPENING;
        mIdle = false;
    }
}

void CPcSelectCursor::close() {
    if (mState == PC_CURSOR_OPEN) {
        mState = PC_CURSOR_CLOSING;
        mIdle = false;
    }
}

void CPcSelectCursor::decide() {
    if (mState == PC_CURSOR_OPEN) {
        mState = PC_CURSOR_DECIDED;
        mIdle = false;
        mpLayout->SetAnimationEnable(mAnimIn, false);
        mpLayout->SetAnimationEnable(mAnimOn, true);
    }
}

bool CPcSelectCursor::isIdle() {
    return mIdle;
}

void CPcSelectCursor::setTarget(u8 value) {
    mTarget = value;
    return updatePosition();
}

void CPcSelectCursor::reset() {
    mState = PC_CURSOR_CLOSED;
    mAnimIn->SetFrame(0.0f);
    mpLayout->Animate(0);
    mIdle = true;
}

// Puts the cursor over the chosen party member.
void CPcSelectCursor::updatePosition() {
    mCursorPane->SetVisible(false);
    mCursorFPane->SetVisible(false);
    mCursorPic02->SetVisible(false);
    mCursorPic03->SetVisible(false);
    mCursorFPic02->SetVisible(false);
    mCursorFPic03->SetVisible(false);

    // In a battle the cursor has its two extra pictures.
    cf::CBattleManager* bm = cf::CBattleManager::getInstance();
    if (bm->mActors.size() != 0) {
        mCursorPic02->SetVisible(true);
        mCursorPic03->SetVisible(true);
        mCursorFPic02->SetVisible(true);
        mCursorFPic03->SetVisible(true);
    }

    nw4r::lyt::Pane* arrow = mCursorPane;
    cf::CfObject* target = findPcByDataId(cf::CtrlObjectParamWork::getSlots()->ids.battle[mTarget]);
    if (target != nullptr) {
        cf::CVisionSub* vision = cf::CBattleManager::getInstance()->getActiveVision();
        if (vision != nullptr && vision->mTargetId != 0 &&
            target->mObjectId == vision->mTargetId) {
            arrow = mCursorFPane;
        }
        arrow->SetVisible(true);

        ml::CMat34* headMtx = target->getEffectPointMatrix(100);
        ml::CVec3 pos = headMtx != nullptr ? headMtx->getTranslation() : *target->getPosVector();

        CScnItemCamera* camera = mScene->findCamera(-1);
        ml::CVec3 screen;
        const bool isInFront = CamMan_ProjectToScreen(&screen, camera, pos);
        const ml::CVec3 anchor = pos;

        arrow->SetVisible(true);
        if (!isInFront || screen.x <= getWindowLeft()) {
            arrow->SetVisible(false);
        }
        // Keep the arrow on screen, but not above the target's own position.
        screenToLayoutPos(screen);
        pos = screen;
        if (screen.y > 160.0f) {
            screen.y = 160.0f;
            ml::CVec3 base;
            CamMan_ProjectToScreen(&base, camera, *target->getPosVector());
            base.y -= 224.0f;
            base.y *= -1.0f;
            base.y -= 16.0f;
            if (screen.y < (base.y < screen.y ? screen.y : base.y)) {
                screen.y = base.y < screen.y ? screen.y : base.y;
            }
        }
        arrow->SetTranslate(*static_cast<nw4r::math::VEC3*>(screen));
        marker_motion::follow(mpLayout, arrow, target->mObjectId, anchor, marker_motion::Space::Screen); // PC version
    }
}

CMenuEnemyState::CMenuEnemyState(CScn* scn)
    : mScene(scn), mInfoLayout(nullptr), mInfoAnimLoop(nullptr), mNpcPane(nullptr), mEnemyPane(nullptr), mEnemySPane(nullptr),
      mEnemyGPane(nullptr), mGaugePic0(nullptr), mGaugePic1(nullptr), mDebuffPic(nullptr), mBuffPic(nullptr), mSensesPic(nullptr),
      mMarksPane(nullptr), mReady(0), mPcBarWidth(0.0f), mEnemyBarWidth(0.0f),
      mTargetBarWidth(0.0f), mLastTargetId(0), mTargetId(0), mPulseId(0), mPulseFalling(0), mPulseValue(0.5f) {
}

CMenuEnemyState::~CMenuEnemyState() {
}

void CMenuEnemyState::Init() {
    mMemRegion.createRegion(
        mtl::MemManager::getHandleMEM2(), 0x3EC00, "CMenuEnemyState", 0);
    CLayoutRegionScope regionGuard(&mMemRegion);

    nw4r::lyt::Layout** pLayout2;
    for (u8 i = 0; i < 24; i++) {
        MenuEnemyPanel* panel = &mPanels[i];
        nw4r::lyt::Layout** pLayout1 = &panel->gaugeLayout;
        *panel = MenuEnemyPanel();

        buildLayout(pLayout1,
                      CUICfManager::getArcResourceAccessor(),
                      "mf71_battle10_hpgage.brlyt");
        PaneSetVtxColorByName(*pLayout1, "pic_pcbar", 0x0CD8FDFF);
        PaneSetVtxColorByName(*pLayout1, "pic_enbar", 0xFAF01EFF);

        {
            nw4r::lyt::Pane* p = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_tgbar_f", true);
            p->SetVisible(false);
        }
        {
            nw4r::lyt::Pane* p = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_pic_death", true);
            p->SetVisible(false);
        }
        {
            nw4r::lyt::Pane* p = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_panic", true);
            p->SetVisible(false);
        }

        {
            nw4r::math::VEC3 panePos = (*pLayout1)->GetRootPane()
                ->FindPaneByName("nul_pc", true)->GetTranslate();
            panePos.y = 0.0f;
            (*pLayout1)->GetRootPane()->FindPaneByName("nul_pc", true)->SetTranslate(panePos);
            panePos = (*pLayout1)->GetRootPane()
                ->FindPaneByName("nul_enemmy", true)->GetTranslate();
            panePos.y = 45.0f;
            (*pLayout1)->GetRootPane()->FindPaneByName("nul_enemmy", true)->SetTranslate(panePos);
        }

        // The widths of the full bars.
        if (i == 0) {
            mPcBarWidth = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_pcbar", true)->GetSize().width;
            mEnemyBarWidth = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_enbar", true)->GetSize().width;
            mTargetBarWidth = (*pLayout1)->GetRootPane()
                ->FindPaneByName("pic_tgbar", true)->GetSize().width;
        }

        panel->targetPane = (*pLayout1)->GetRootPane()
            ->FindPaneByName("nul_tg", true);
        panel->debuffMarkPic = (*pLayout1)->GetRootPane()
            ->FindPaneByName("pic_panic", true);
        mMarkPanes[i] = std::make_unique<page_drawing::Pane>(nw4r::lyt::Size(0.0f, 0.0f), [panel](u8 alpha) { // PC version
            if (cf::CfObjectActor* actor = getObjectActor(findObjectById(static_cast<int>(panel->actorId)))) {
                status_icons::drawMark(status_icons::getMark(actor), alpha);
            }
        });
        mMarkPanes[i]->SetLocationAdjust(false); // it is in a pane that has done it
        mMarkPanes[i]->SetVisible(false);
        panel->debuffMarkPic->GetParent()->AppendChild(mMarkPanes[i].get());

        pLayout2 = &panel->targetLayout;
        buildLayout(pLayout2,
                      CUICfManager::getArcResourceAccessor(),
                      "mf80_info00_target.brlyt");

        if (i == 0) {
            nw4r::lyt::Pane* pane = (*pLayout2)->GetRootPane()
                ->FindPaneByName("pic_crs00", true);
            sMarkerDefaultBlack = PaneGetTevColor(pane, 0);
            sMarkerDefaultWhite = PaneGetTevColor(pane, 1);
            sMarkerEnemyBlack.a = sMarkerDefaultBlack.a;
            sMarkerEnemyWhite.a = sMarkerDefaultWhite.a;
            sMarkerNpcBlack.a = sMarkerDefaultBlack.a;
            sMarkerNpcWhite.a = sMarkerDefaultWhite.a;
            sMarkerPointBlack.a = sMarkerDefaultBlack.a;
            sMarkerPointWhite.a = sMarkerDefaultWhite.a;
        }

        panel->bsPic = (*pLayout2)->GetRootPane()
            ->FindPaneByName("pic_bs", true);
        panel->sensesPic = (*pLayout2)->GetRootPane()
            ->FindPaneByName("pic_sns", true);
        panel->marksPane = (*pLayout2)->GetRootPane()
            ->FindPaneByName("nul_mkgr", true);
        panel->cursorPic = (*pLayout2)->GetRootPane()
            ->FindPaneByName("pic_crs00", true);
        panel->cursorPane = (*pLayout2)->GetRootPane()
            ->FindPaneByName("nul_crs", true);
        panel->samePartyPic = (*pLayout2)->GetRootPane()
            ->FindPaneByName("pic_crs_s", true);
    }

    buildLayout(&mInfoLayout,
                  CUICfManager::getArcResourceAccessor(),
                  "mf80_info00_targetinfo.brlyt");
    bindLayoutAnimTransform(mInfoLayout, &mInfoAnimLoop,
                  CUICfManager::getArcResourceAccessor(),
                  "mf80_info00_targetinfo_roop.brlan");

    nw4r::lyt::Pane* rootPane = mInfoLayout->GetRootPane();
    ApplyFontToTxtPanes(rootPane, CDeviceFont::getFontInfo(1)->getFont());

    setLayoutTextBoxFont(mInfoLayout, "txt_lv00", CUICfManager::getBattleFont03());
    setLayoutTextBoxFont(mInfoLayout, "txt_lv01", CUICfManager::getBattleFont03());

    mInfoLayout->SetAnimationEnable(mInfoAnimLoop, true);
    mInfoAnimLoop->SetFrame(0.0f);
    mInfoLayout->Animate(0);

    mNpcPane = mInfoLayout->GetRootPane()->FindPaneByName("nul_npc", true);
    mEnemyPane = mInfoLayout->GetRootPane()->FindPaneByName("nul_enemmy", true);
    mEnemySPane = mInfoLayout->GetRootPane()->FindPaneByName("nul_en_s", true);
    mEnemyGPane = mInfoLayout->GetRootPane()->FindPaneByName("nul_en_g", true);
    mGaugePic0 = mInfoLayout->GetRootPane()->FindPaneByName("pic_gr_e00", true);
    mGaugePic1 = mInfoLayout->GetRootPane()->FindPaneByName("pic_gr_e01", true);
    mDebuffPic = mInfoLayout->GetRootPane()->FindPaneByName("pic_status_b", true);
    mBuffPic = mInfoLayout->GetRootPane()->FindPaneByName("pic_status_g", true);
    mSensesPic = mInfoLayout->GetRootPane()->FindPaneByName("pic_sns", true);
    mMarksPane = mInfoLayout->GetRootPane()->FindPaneByName("nul_mkgr", true);

    // PC version: for the target of the player whose half is being drawn
    mRowsPane = std::make_unique<page_drawing::Pane>(nw4r::lyt::Size(0.0f, 0.0f), [this](u8 alpha) {
        cf::CfObjectActor* actor = getObjectActor(findObjectById(static_cast<int>(getShownTargetId())));
        if (actor != nullptr && (actor->mKindFlags & cf::CfObject::KIND_ENE) != 0 && status_icons::isDetailed()) {
            status_icons::drawEnemyRows(status_icons::getRows(actor), alpha);
        }
    });
    mRowsPane->SetTranslate(nw4r::math::VEC3(0.0f, 0.0f, 0.0f));
    mInfoLayout->GetRootPane()->AppendChild(mRowsPane.get());

    getSelectCursor(0);

    mReady = 1;

    mScene->addRenderCB(this, 8, 0);

    mMemRegion.validateHeap();
}

void CMenuEnemyState::Term() {
    CDeviceVI::waitForDrawDone();

    mScene->removeRenderCB(this);

    for (u8 i = 0; i < 24; i++) {
        MenuEnemyPanel& p = mPanels[i];
        if (p.gaugeLayout != nullptr) {
            delete p.gaugeLayout;
            p.gaugeLayout = nullptr;
        }
        if (p.targetLayout != nullptr) {
            delete p.targetLayout;
            p.targetLayout = nullptr;
        }
    }

    if (mInfoLayout != nullptr) {
        delete mInfoLayout;
        mInfoLayout = nullptr;
    }
    for (auto& pane : mMarkPanes) { // PC version: the layouts do not delete them
        pane.reset();
    }
    mRowsPane.reset();
    mNameplate.reset();
    for (CPcSelectCursor& cursor : mSelectCursors) {
        if (cursor.mpLayout != nullptr) {
            delete cursor.mpLayout;
            cursor.mpLayout = nullptr;
            cursor.mMemRegion.deleteRegion();
        }
    }

    mMemRegion.deleteRegion();
    CMenuEnemyState::sInstance = nullptr;
}

// Lets the ambient colour of the selected target's model go up and down.
inline void CMenuEnemyState::pulseTarget(cf::CfObject* obj, u32 targetId) {
    cf::CfObjectModel* model = static_cast<cf::CfObjectModel*>(obj);
    if (model == nullptr) {
        return;
    }
    if (mPulseFalling != 0) {
        mPulseValue -= 0.05f;
        if (mPulseValue <= 0.5f) {
            mPulseValue = 0.5f;
        }
    } else {
        mPulseValue += 0.05f;
        if (mPulseValue >= 1.0f) {
            mPulseValue = 1.0f;
            mPulseFalling = 1;
        }
    }

    if (targetId != mPulseId) {
        mPulseFalling = 0;
        mPulseValue = 0.5f;
        cf::CfObject* previous = findObjectById(static_cast<int>(mPulseId));
        if (previous != nullptr) {
            if (previous != nullptr) {
                static_cast<cf::CfObjectModel*>(previous)->resetAmbientColor();
            }
        }
        mPulseId = targetId;
    }

    static ml::CVec3 pulse;
    float size = nw4r::math::SinFIdx(40.743664f * (ml::pi * mPulseValue));
    pulse.x = size;
    pulse.y = size;
    pulse.z = 1.0f;
    model->setAmbientColor(&pulse.x);
}

// PC version: apart from Move, because in split screen each half places the panels for its own camera and player.
void CMenuEnemyState::placePanel(MenuEnemyPanel& panel, cf::CfObject* obj) {
    cf::CfObjectActor* actor = getObjectActor(obj);
    if (panel.isSelected == 0) {
        if (panel.isEnemy != 0) {
            if (actor != nullptr) {
                panel.bsPic->SetVisible(true);
                panel.sensesPic->SetVisible(false);

                switch (*actor->getDetects()) {
                case cf::CActorParam::DETECT_SIGHT:
                case cf::CActorParam::DETECT_SOUND:
                case cf::CActorParam::DETECT_ARTS:
                case cf::CActorParam::DETECT_LOW_HP:
                    panel.sensesPic->SetVisible(true);
                    break;
                }

                panel.marksPane->SetVisible(actor->isAssist());
            }
        } else {
            panel.bsPic->SetVisible(false);
            panel.sensesPic->SetVisible(false);
            panel.marksPane->SetVisible(false);
        }
    }

    updateTargetInfo(&panel);

    {
        ml::CMat34* headMtx = obj->getEffectPointMatrix(100);
        ml::CVec3 headPos = headMtx != nullptr ? headMtx->getTranslation() : *obj->getPosVector();
        ml::CVec3 footPos = *obj->getPosVector();

        if (obj->isKind(cf::CfObject::KIND_POINT) || obj->isKind(cf::CfObject::KIND_ATTR)) {
            // Map icons sit one unit higher.
            if (obj != nullptr
                && static_cast<cf::CfObjectPoint*>(obj)->getKind() == cf::CfObjectPoint::CF_OBJECT_POINT_KIND_MAP_ICON) {
                headPos.y += 1.0f;
            }
        }

        positionPanel(&panel, headPos, footPos);
    }

    if (panel.isPoint == 0 && actor != nullptr) {
        updateMarkerColor(&panel);

        if (panel.isPc != 0) {
            panel.hideGauge = !cf::fights::isInBattle(actor);
        } else {
            u32 state = *actor->mObjectState->getObjState();
            panel.hideGauge = !testActorStatus(actor, &state, cf::ACTOR_STATE_IN_BATTLE);
        }

        if (!panel.hideGauge) {
            updateBars(&panel, actor->getHp(), actor->getMaxHp());
            updateVisionDamage(&panel, actor->getHp(), actor->getMaxHp());

            updateDebuffMark(&panel, actor);
        }
    }

    if (panel.isSelected == 0) {
        if (!isEnemyIconShown()) {
            panel.bsPic->SetVisible(false);
            panel.sensesPic->SetVisible(false);
            panel.marksPane->SetVisible(false);
        }
    } else {
        panel.bsPic->SetVisible(false);
        panel.sensesPic->SetVisible(false);
        panel.marksPane->SetVisible(false);
    }
}

CPcSelectCursor& CMenuEnemyState::getSelectCursor(int place) {
    CPcSelectCursor& cursor = mSelectCursors[place];
    if (cursor.mpLayout == nullptr) {
        cursor.mArcResAcc = CUICfManager::getArcResourceAccessor();
        cursor.mScene = mScene;
        cursor.build();
    }
    return cursor;
}

// PC version: enemies whose level is shown as "???" and marked as strong.
bool CMenuEnemyState::isLevelHidden(const cf::CfObject* obj) {
    if (obj == nullptr || (obj->mKindFlags & cf::CfObject::KIND_ENE) == 0) {
        return false;
    }
    const int id = obj->mDataIndex;
    return static_cast<u32>(id - 0x967) <= 1 || id == 0x96b || id == 0x9c9;
}

// PC version: the target of the player in `half`.
u32 CMenuEnemyState::getShownTargetIdForHalf(int half) {
    if (half == 0) {
        return cf::CfObjectSelectorData::getInstance()->mPrimary.mResult;
    }
    cf::CfObjectActor* member = getObjectActor(cf::CfGameManager::getPlayer(1));
    return member != nullptr ? member->getTargetId() : 0;
}

// PC version: the target of the player whose half is being drawn.
u32 CMenuEnemyState::getShownTargetId() { return getShownTargetIdForHalf(CSplitScreen::getHalf()); }

// PC version: the live enemy shown in the top-center nameplate for `half`, even if culled from its world panel.
cf::CfObject* CMenuEnemyState::getNameplateTarget(int half) const {
    if (mNameplate == nullptr || !monado::config::getTopEnemyNameplate() || !isMenuEnabled()) {
        return nullptr;
    }
    if (cf::fights::getBusyFlags() != 0 || cf::fights::isHalfBusy(half)) {
        return nullptr;
    }
    const u32 targetId = getShownTargetIdForHalf(half);
    if (targetId == 0) {
        return nullptr;
    }
    cf::CfObject* obj = findObjectById(static_cast<int>(targetId));
    if (obj == nullptr || !obj->isKind(cf::CfObject::KIND_ENE)) {
        return nullptr;
    }
    cf::CfObjectActor* actor = getObjectActor(obj);
    if (actor == nullptr || actor->getHp() <= 0.0f) {
        return nullptr;
    }
    if (actor->getSubModel() != nullptr && actor->getSubModel()->mFlags.bit(26)) {
        return nullptr;
    }
    return obj;
}

bool CMenuEnemyState::isNameplateShownInHalf(int half) {
    return sInstance != nullptr && sInstance->getNameplateTarget(half) != nullptr;
}

// PC version: the marks of the layout that both halves share, as updateTargetPanel sets them for a new target.
void CMenuEnemyState::showTargetMarks(const MenuEnemyPanel& panel, cf::CfObject* obj) {
    mSensesPic->SetVisible(false);
    mMarksPane->SetVisible(false);
    cf::CfObjectActor* actor = panel.isPoint == 0 ? getObjectActor(obj) : nullptr;
    if (actor != nullptr) {
        showTargetSenses(actor);
    }
    if (panel.isEnemy == 0) { // updateStatusIcons shows those of an enemy
        mDebuffPic->SetVisible(false);
        mBuffPic->SetVisible(false);
    }
}

// PC version: the panels as this half shows them.
void CMenuEnemyState::placeForHalf() {
    mIsPlacedForHalf = true;
    const display_motion::CameraAtUpdate atUpdate;
    for (MenuEnemyPanel& panel : mPanels) {
        cf::CfObject* obj = panel.visible != 0 ? findObjectById(static_cast<int>(panel.actorId)) : nullptr;
        if (obj == nullptr) {
            panel.inView = 0;
            continue;
        }
        panel.isSelected = panel.actorId == getShownTargetId();
        placePanel(panel, obj);
        if (panel.isSelected != 0) {
            showTargetMarks(panel, obj);
        }
        if (panel.isPoint != 0 && panel.isSelected == 0) {
            panel.inView = 0; // only a target of the leader
        }
    }
    mInfoLayout->Animate(0);
}

// PC version: the font of the nameplate
bool CMenuEnemyState::OnFileEvent(CEventFile* event) { return mNameplate != nullptr && mNameplate->attach(event); }

void CMenuEnemyState::Move() {
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING) != 0) {
        return;
    }
    if (mNameplate == nullptr && monado::config::getTopEnemyNameplate()) { // PC version
        mNameplate = std::make_unique<enemy_nameplate::Nameplate>(this);
    }
    if (!isMenuEnabled()) {
        return;
    }
    if (cf::fights::getBusyFlags() != 0) { // PC version
        return;
    }
    if (cf::CfGameManager::isFadeOutDone()) {
        return;
    }

    {
    // The model of the target pulses.
    {
        cf::CfObjectMove* leader = cf::CfGameManager::getPlayer(0);
        bool noTarget = true;
        if (leader != nullptr) {
            u32 targetId = cf::CfObjectSelectorData::getInstance()->getTargetId();
            if (targetId != 0) {
                cf::CfObject* obj = findObjectById(static_cast<int>(targetId));
                if (obj != nullptr && obj->isKind(cf::CfObject::KIND_ENE)) {
                    pulseTarget(obj, targetId);
                    noTarget = false;
                }
            }
        }
        if (noTarget) {
            if (mPulseId != 0) {
                cf::CfObject* previous = findObjectById(static_cast<int>(mPulseId));
                if (previous != nullptr) {
                    if (previous != nullptr) {
                        static_cast<cf::CfObjectModel*>(previous)->resetAmbientColor();
                    }
                }
                mPulseId = 0;
            }
        }
    }

    updateTargetPanel();
    if (mIsPlacedForHalf && !CSplitScreen::isActive()) { // PC version: back to the target of the leader
        cf::CfObject* target = findObjectById(static_cast<int>(mTargetId));
        if (mPanels[23].visible != 0 && target != nullptr) {
            showTargetMarks(mPanels[23], target);
        }
    }

    cf::CfObjectPc* pc =
        getCfObjectPc(cf::CfGameManager::getPlayer(0));
    for (u8 i = 0; i < 24; i++) {
        MenuEnemyPanel& panel = mPanels[i];

        if (panel.visible == 0) {
            continue;
        }

        if (panel.isSelected == 0) {
            if (isEnemyIconShown()) {
                panel.bsPic->SetVisible(true);
                panel.sensesPic->SetVisible(true);
                panel.marksPane->SetVisible(true);
            }
        }

        cf::CfObject* obj = findObjectById(static_cast<int>(panel.actorId));
        if (obj == nullptr) {
            panel.visible = 0;
            continue;
        }

        cf::CfObjectActor* actor = getObjectActor(obj);
        int skipDist = 0;
        bool hasModel = actor != nullptr && actor->getSubModel() != nullptr;
        if (hasModel && actor->getSubModel()->mFlags.bit(26)) {
            skipDist = 1;
        }

        if ((actor != nullptr && 0.0f == actor->getHp() && panel.isPc == 0) || skipDist) {
            panel.visible = 0;
            continue;
        }

        // No panel beyond 100 m or outside the view.
        if (panel.isSelected == 0 && pc != nullptr) {
            // PC version: of either player in split screen
            if (cf::split_view::getNearestDistanceSq(*obj->getPosVector()) > 10000.0f) {
                panel.visible = 0;
                continue;
            }

            if (!cf::split_view::isInAnyView(*obj->getPosVector())) {
                panel.visible = 0;
                continue;
            }
        }

        placePanel(panel, obj);
    }
    if (!CSplitScreen::isActive()) {
        mIsPlacedForHalf = false; // PC version: updateStatusIcons has shown those of the leader again
    }

    if (mPanels[23].visible != 0) {
        // The selected target has its own panel; drop its ordinary one.
        for (u8 i = 0; i < 23; i++) {
            MenuEnemyPanel& panel = mPanels[i];
            if (panel.visible != 0 && panel.actorId == mPanels[23].actorId) {
                panel.visible = 0;
                break;
            }
        }
    }

    advanceAnimTransform(mInfoAnimLoop, 1.0f);
    mInfoLayout->Animate(0);

    for (CPcSelectCursor& cursor : mSelectCursors) {
        if (cursor.mpLayout != nullptr) {
            cursor.update();
        }
    }
    }
}

// PC version: between the other displays of a half they are smaller.
static f32 getPanelScale() {
    return getHudScale() * (CSplitScreen::isDrawing() ? 0.8f : 1.0f);
}

void CMenuEnemyState::cbRenderBefore(CScn*) {
    const int half = CSplitScreen::getHalf();
    mLastNameplateTargetId[half] = 0;
    mLastNameplateDrewMark[half] = false;
    if (!CSplitScreen::isActive()) {
        mLastNameplateTargetId[1] = 0;
        mLastNameplateDrewMark[1] = false;
    }
    CTaskGame::getInstance();
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING) != 0) {
        return;
    }
    if (!isMenuEnabled()) {
        return;
    }
    if (cf::fights::getBusyFlags() != 0 || cf::fights::isHalfBusy(half)) { // PC version
        return;
    }

    {
        // PC version
        u8 selectedForLeader[24];
        if (CSplitScreen::isDrawing()) {
            for (u8 i = 0; i < 24; i++) {
                selectedForLeader[i] = mPanels[i].isSelected;
            }
            placeForHalf();
        }

        GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
        nw4r::lyt::DrawInfo drawInfo;
        SetWideLocAdjust(&drawInfo);

        u32 indices[0x18];
        for (u8 fill = 0; fill < 0x18; fill++) {
            indices[fill] = fill;
        }

        // Sorted by depth.
        {
            u8 pass = 0;
            for (u32 left = 0x17; left != 0; left--) {
                u8 swapped = 0;
                for (u8 j = 0; (s32)j < 0x17 - (s32)pass; j++) {
                    u32 idxA = indices[j];
                    u32 idxB = indices[j + 1];
                    if (mPanels[idxA].depth > mPanels[idxB].depth) {
                        indices[j] ^= indices[j + 1];
                        swapped = 1;
                        indices[j + 1] ^= indices[j];
                        indices[j] ^= indices[j + 1];
                    }
                }
                if (swapped == 0) {
                    break;
                }
                pass++;
            }
        }

        // PC version: the name and the HP of the targeted enemy are at the top of the screen, only its marker stays in the world
        const bool usesNameplate = mNameplate != nullptr && monado::config::getTopEnemyNameplate();
        cf::CfObject* nameplateTarget = getNameplateTarget(half);
        const u32 nameplateTargetId = nameplateTarget != nullptr ? nameplateTarget->getObjectId() : 0;
        bool pinnedInPanel = false;
        for (u8 i = 0; i < 0x18; i++) {
            MenuEnemyPanel& p = mPanels[indices[i]];
            // Hide the world-space info/gauge for a selected enemy whenever the setting is on (avoids a 1-frame flash at 0 HP).
            const bool isPinned = usesNameplate && p.visible != 0 && p.isSelected != 0 && p.isEnemy != 0;
            if (isPinned && p.actorId == nameplateTargetId) {
                pinnedInPanel = true;
            }
            if (p.visible != 0 && p.inView != 0) {
                // PC version: around the place of the panel
                const nw4r::math::VEC3 place = p.gaugeLayout->GetRootPane()->GetTranslate();
                const LayoutZoom zoom(getPanelScale(), place.x, place.y);
                if (p.isSelected != 0 && !isPinned) {
                    drawLayout(mInfoLayout, &drawInfo, 0, 1, OutsideArea::Show);
                }
                {
                    int drawFlag = (p.isSelected == 0) ? 0 : 1;
                    drawFlag = (drawFlag == 0) ? 1 : 0;
                    drawLayout(p.targetLayout, &drawInfo, drawFlag, 1, OutsideArea::Show);
                }
                if (!p.hideGauge && !isPinned) {
                    drawLayout(p.gaugeLayout, &drawInfo, 0, 1, OutsideArea::Show);
                }
            }
        }

        mLastNameplateTargetId[half] = nameplateTargetId;
        mLastNameplateDrewMark[half] = false;
        if (nameplateTarget != nullptr) {
            if (!pinnedInPanel && !status_icons::isDetailed()) {
                if (cf::CfObjectActor* actor = getObjectActor(nameplateTarget)) {
                    updateStatusIcons(actor);
                }
            }
            const LayoutZoom zoom(getHudScale() * (CSplitScreen::isDrawing() ? enemy_nameplate::kSplitScale : 1.0f), 0.0f, 224.0f);
            mLastNameplateDrewMark[half] = mNameplate->draw(nameplateTarget, mInfoLayout, &drawInfo);
        }

        for (int place = 0; place < CSplitScreen::COUNT; place++) {
            CPcSelectCursor& cursor = mSelectCursors[place];
            // PC version: each player has their own, in their half
            if (cursor.mState == PC_CURSOR_CLOSED || place != CSplitScreen::getHalf()) {
                continue;
            }
            if (CSplitScreen::isDrawing()) {
                const display_motion::CameraAtUpdate atUpdate;
                cursor.updatePosition();
                cursor.mpLayout->Animate(0);
            }
            drawLayout(cursor.mpLayout, &drawInfo, 0, 1, OutsideArea::Show);
        }

        if (CSplitScreen::isDrawing()) {
            // Move goes by these
            for (u8 i = 0; i < 24; i++) {
                mPanels[i].isSelected = selectedForLeader[i];
            }
        }
    }
}

// Opens the menu, or gives the object a panel in the open one.
CMenuEnemyState* CMenuEnemyState::create(CProcess* parent, CScn* scene, u32 objectId) {
    if (sInstance == nullptr) {
        if (CUICfManager::getArcResourceAccessor() == nullptr) {
            return nullptr;
        }
        CMenuEnemyState* menu = new (CWorkThreadSystem::getWorkMem()) CMenuEnemyState(scene);
        sInstance = menu;
        menu->Regist(parent, false);
    } else {
        sInstance->registerPanel(objectId);
    }
    return sInstance;
}

CMenuEnemyState* CMenuEnemyState::getInstance() { return CMenuEnemyState::sInstance; }

// name-guess: getDetectTexture. The mark for how an enemy notices the player. It stays as it is for the other ways.
static inline void getDetectTexture(TPLPalette*& tex, cf::CfObjectActor* actor) {
    switch (*actor->getDetects()) {
    case cf::CActorParam::DETECT_SIGHT:
        tex = static_cast<TPLPalette*>(CUICfManager::getArcResourceAccessor()
                  ->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, "mf80_tginf00_enmk00.tpl", nullptr));
        break;
    case cf::CActorParam::DETECT_SOUND:
        tex = static_cast<TPLPalette*>(CUICfManager::getArcResourceAccessor()
                  ->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, "mf80_tginf00_enmk01.tpl", nullptr));
        break;
    case cf::CActorParam::DETECT_ARTS:
        tex = static_cast<TPLPalette*>(CUICfManager::getArcResourceAccessor()
                  ->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, "mf80_tginf00_enmk02.tpl", nullptr));
        break;
    }
}

// name-guess: getMarkerColors. The colours for enemies, persons and places; others keep the ones given.
static inline void getMarkerColors(const MenuEnemyPanel* panel, CColorS10& black, CColorS10& white) {
    if (panel->isEnemy != 0) {
        black = sMarkerEnemyBlack;
        white = sMarkerEnemyWhite;
    } else if (panel->isNpc != 0) {
        black = sMarkerNpcBlack;
        white = sMarkerNpcWhite;
    } else if (panel->isPoint != 0) {
        black = sMarkerPointBlack;
        white = sMarkerPointWhite;
    }
}

// Gives an actor a panel, unless it has one.
void CMenuEnemyState::registerPanel(u32 actorId) {
    CMenuEnemyState* state = this;
    if (state->mReady == 0) return;

    u8 idx;
    for (idx = 0; idx < 24; idx++) {
        const MenuEnemyPanel& panel = state->mPanels[idx];
        if (panel.visible != 0 && panel.actorId == actorId) {
            return;
        }
    }

    // The last panel belongs to the selected target.
    s32 freeIdx = -1;
    for (idx = 0; idx < 23; idx++) {
        if (state->mPanels[idx].visible == 0) {
            freeIdx = idx;
            break;
        }
    }
    if (freeIdx == -1) return;

    cf::CfObject* obj = findObjectById(static_cast<int>(actorId));
    if (obj == nullptr) return;

    MenuEnemyPanel* panel = &state->mPanels[freeIdx];
    panel->setKind(obj);
    if (panel->isPoint == 0) {
        panel->isPoint = (obj->mKindFlags & cf::CfObject::KIND_ATTR) != 0;
    }

    panel->assign(actorId, 0);

    ml::CMat34* headMtx = obj->getEffectPointMatrix(100);
    ml::CVec3 headPos = headMtx != nullptr ? headMtx->getTranslation() : *obj->getPosVector();
    ml::CVec3 footPos = *obj->getPosVector();
    positionPanel(panel, headPos, footPos);

    // The marker is tinted by what the target is.
    CColorS10 black = sMarkerDefaultBlack;
    CColorS10 white = sMarkerDefaultWhite;
    getMarkerColors(panel, black, white);
    PaneSetTevColors(panel->cursorPic, &black, &white);

    panel->hideMarks();

    if (panel->isPoint != 0) return;

    cf::CfObjectActor* actor = (getObjectActor(obj));
    if (actor == nullptr) return;

    panel->hideGauge = actor->hasActorStatus(cf::ACTOR_STATE_OUT_OF_BATTLE);

    panel->level = actor->getLevel();

    showBar(panel, panel->isPc ? BAR_PC : BAR_ENEMY);

    // How it notices the player.
    TPLPalette* tex = nullptr;
    getDetectTexture(tex, actor);
    if (tex != nullptr) {
        PaneSetTexPalette(panel->sensesPic, tex);
        panel->sensesPic->SetVisible(true);
    }

    bool isAssist = actor->isAssist();
    panel->marksPane->SetVisible(isAssist);
}

void CMenuEnemyState::requestRemove() {
    mRemoveRequest = true;
}

// Puts a panel onto its target's place on the screen.
void CMenuEnemyState::positionPanel(MenuEnemyPanel* panel, ml::CVec3& pos, ml::CVec3& basePos) {
    CScnItemCamera* camera = mScene->findCamera(-1);
    ml::CVec3 screen;
    const bool isInFront = CamMan_ProjectToScreen(&screen, camera, pos);
    panel->depth = screen.z;

    panel->gaugeLayout->GetRootPane()->SetVisible(true);
    panel->targetLayout->GetRootPane()->SetVisible(true);
    if (!isInFront || screen.x <= getWindowLeft()) {
        panel->gaugeLayout->GetRootPane()->SetVisible(false);
        panel->targetLayout->GetRootPane()->SetVisible(false);
    }

    if (panel->isSelected == 0) {
        // One unit right and up of the target on screen gives the pixel size there.
        ml::CVec3 unit(1.0f, 1.0f, 0.0f);
        nw4r::math::VEC3TransformNormal(unit, camera->mTransform.mLocalMat, unit);
        camera->projectToScreen(unit, pos + unit);
        float scaleX = 1.0f / ml::math::abs(screen.x - unit.x);
        float scaleY = 1.0f / ml::math::abs(screen.y - unit.y);
        if (!CDeviceVI::isWideAspectRatio()) {
            scaleX *= 1.3333334f;
        }
        panel->targetLayout->GetRootPane()->SetTranslate(*static_cast<const nw4r::math::VEC3*>(pos));
        float toDegrees = 180.0f / ml::pi;
        panel->targetLayout->GetRootPane()->SetRotate(
            *static_cast<const nw4r::math::VEC3*>(camera->mTransform.mPrevRot * toDegrees));
        panel->targetLayout->GetRootPane()->SetScale(
            nw4r::math::VEC2(scaleX * getPanelScale(), scaleY * getPanelScale()));
    } else {
        panel->targetLayout->GetRootPane()->SetRotate(*static_cast<const nw4r::math::VEC3*>(ml::CVec3::zero));
        panel->targetLayout->GetRootPane()->SetScale(nw4r::math::VEC2(1.0f, 1.0f));
    }

    panel->inView = 1;
    ml::CVec3 eye = camera->mTransform.mPrevPos;
    ml::CVec3 target = camera->mTarget;
    ml::CVec3 viewPos = pos;
    if (!CheckViewAngle60(eye, target, viewPos)) {
        panel->inView = 0;
    }

    // Keep the marker on screen, but not above the target's own position.
    screenToLayoutPos(screen);
    ml::CVec3 markPos = screen;
    if (panel->isSelected != 0) {
        if (screen.y > 118.0f) {
            screen.y = 118.0f;
            ml::CVec3 base;
            CamMan_ProjectToScreen(&base, camera, basePos);
            base.y -= 224.0f;
            base.y *= -1.0f;
            base.y -= 48.0f;
            if (screen.y < (base.y < screen.y ? screen.y : base.y)) {
                screen.y = base.y < screen.y ? screen.y : base.y;
                panel->cursorPane->SetVisible(false);
            }
        }
    } else if (panel->isPc != 0) {
        if (screen.y > 160.0f) {
            screen.y = 160.0f;
            ml::CVec3 base;
            CamMan_ProjectToScreen(&base, camera, basePos);
            base.y -= 224.0f;
            base.y *= -1.0f;
            base.y -= 16.0f;
            if (screen.y < (base.y < screen.y ? screen.y : base.y)) {
                screen.y = base.y < screen.y ? screen.y : base.y;
                panel->cursorPane->SetVisible(false);
            }
        }
    } else {
        if (screen.y > 118.0f) {
            screen.y = 118.0f;
            ml::CVec3 base;
            CamMan_ProjectToScreen(&base, camera, basePos);
            base.y -= 224.0f;
            base.y *= -1.0f;
            base.y -= 48.0f;
            if (screen.y < (base.y < screen.y ? screen.y : base.y)) {
                screen.y = base.y < screen.y ? screen.y : base.y;
                panel->cursorPane->SetVisible(false);
            }
        }
    }

    panel->gaugeLayout->GetRootPane()->SetTranslate(*static_cast<nw4r::math::VEC3*>(screen));
    if (panel->isSelected != 0) {
        panel->targetLayout->GetRootPane()->SetTranslate(*static_cast<nw4r::math::VEC3*>(screen));
    }
    if (panel->isSelected != 0) {
        mInfoLayout->GetRootPane()->SetTranslate(*static_cast<nw4r::math::VEC3*>(screen));
    }

    // PC version
    marker_motion::follow(panel->gaugeLayout, panel->actorId, pos);
    if (panel->isSelected != 0) {
        marker_motion::follow(panel->targetLayout, panel->actorId, pos);
        marker_motion::follow(mInfoLayout, panel->actorId, pos);
    } else {
        marker_motion::follow(panel->targetLayout, panel->actorId, pos, marker_motion::Space::World);
    }
}

// Finds out whether the panel is that of the target, and shows the name, the level and the icons of the target.
void CMenuEnemyState::updateTargetInfo(MenuEnemyPanel* panel) {
    panel->isSelected = 0;
    cf::CfObject* obj =
        findObjectById(static_cast<int>(panel->actorId));
    if (obj == nullptr) return;

    panel->cursorPane->SetVisible(false);
    if (panel->isEnemy != 0) {
        panel->bsPic->SetVisible(true);
    }
    showBar(panel, panel->isPc ? BAR_PC : BAR_ENEMY);

    u32 targetId = getShownTargetId();
    if (targetId != panel->actorId) {
        return;
    }
    cf::CfObject* target = findObjectById(static_cast<int>(targetId));
    if (target == nullptr) return;

    u32 targetObjectId = target->getObjectId();
    panel->cursorPane->SetVisible(true);
    panel->bsPic->SetVisible(false);
    showBar(panel, BAR_TARGET);
    panel->isSelected = 1;
    if (mLastTargetId != targetObjectId) {
        mLastTargetId = targetObjectId;
    }

    mNpcPane->SetVisible(false);
    mEnemyPane->SetVisible(false);
    mEnemySPane->SetVisible(false);
    mEnemyGPane->SetVisible(false);

    if (panel->isNpc != 0 || panel->isPoint != 0) {
        mNpcPane->SetVisible(true);
        if (panel->isTbox != 0) {
            char* npcName = BdatGetStrByTableKey("MNU_battle", "name", 8);
            LayoutSetTextBoxFmtValue(mInfoLayout, "txt_name_npc", npcName, nullptr);
        } else if (panel->isPoint != 0) {
            LayoutSetTextBoxFmtValue(mInfoLayout, "txt_name_npc",
                          obj->getObjectName(),
                          nullptr);
        } else {
            LayoutSetTextBoxFmtValue(mInfoLayout, "txt_name_npc",
                          GetBdatNameByNumId(obj->getObjectName()),
                          nullptr);
        }
    } else if (panel->isEnemy != 0) {
        mEnemyPane->SetVisible(true);
        cf::CfObjectActor* actor = (getObjectActor(obj));
        s32 level = static_cast<s32>(static_cast<u32>(
            actor->getLevel()));
        if (isLevelHidden(obj)) {
            LayoutSetTextBoxFmtValue(mInfoLayout, "txt_lv00",
                          BdatGetStrByTableKey("MNU_battle",
                                        "name", 7),
                          nullptr);
        } else {
            char buf[4];
            sprintf(buf, "%03d", level);
            LayoutSetTextBoxText(mInfoLayout, "txt_lv00", buf, nullptr);
        }
        level = static_cast<s32>(static_cast<u32>(
            actor->getLevel()));
        if (static_cast<s32>(panel->level) != level) {
            panel->level = static_cast<u32>(
                actor->getLevel());
            updateMarkerColor(panel);
        }
        LayoutSetTextBoxFmtValue(mInfoLayout, "txt_name_enemmy",
                      actor->getObjectName(),
                      nullptr);
        PaneSetVtxColorByName(mInfoLayout, "txt_name_enemmy", 0xEDE7DAFF);
        updateStatusIcons(actor);

        cf::CfObjectEne* enemy = getObjectEne(obj);
        if (enemy != nullptr) {
            u8 frame = BdatGetU8Direct(::cf::CfBdat::spCurBtlEneListFileData, "frame",
                                       enemy->mDataIndex);
            switch (frame) {
            case 1:
                mEnemySPane->SetVisible(true);
                break;
            case 2:
                mEnemyGPane->SetVisible(true);
                break;
            }
        }

        if (actor->hasActorStatus(cf::ACTOR_STATE_ARTS) ||
            actor->hasActorStatus(cf::ACTOR_STATE_ATTACK)) {
            cf::CActorMove* move = actor->getMove();
            if (move->mArts != nullptr) {
                cf::CAttackParam* arts = move->mArts;
                if ((arts->mFlags & cf::CAttackParam::ARTS_FLAG_IS_ARTS) != 0) {
                    float rest = arts->mCastLeft;
                    if (0.0f == rest) {
                        LayoutSetTextBoxFmtValue(mInfoLayout, "txt_name_enemmy",
                                      arts->mName.mString, nullptr);
                        PaneSetVtxColorByName(mInfoLayout, "txt_name_enemmy", 0xF52819FF);
                    }
                }
            }
        }
    }
    nw4r::lyt::Pane* bar = panel->targetPane;
    nw4r::math::VEC3 panePos = bar->GetTranslate();
    panePos.y = 36.0f;
    bar->SetTranslate(panePos);
}

// The bars show hp of maxHp.
void CMenuEnemyState::updateBars(MenuEnemyPanel* panel, f32 hp, f32 maxHp) {
    f32 t = 0.0f;
    if (maxHp > 0.0f && hp > 0.0f) {
        t = hp / maxHp;
        if (t > 1.0f) {
            t = 1.0f;
        }
    }

    nw4r::lyt::Pane* p = panel->gaugeLayout->GetRootPane()->FindPaneByName(
        "pic_pcbar", true);
    nw4r::lyt::Size sz = p->GetSize();
    sz.width = mPcBarWidth * t;
    p->SetSize(sz);

    p = panel->gaugeLayout->GetRootPane()->FindPaneByName(
        "pic_enbar", true);
    sz.height = p->GetSize().height;
    sz.width = mEnemyBarWidth * t;
    p->SetSize(sz);

    p = panel->gaugeLayout->GetRootPane()->FindPaneByName(
        "pic_tgbar", true);
    sz.height = p->GetSize().height;
    sz.width = mTargetBarWidth * t;
    p->SetSize(sz);

    panel->gaugeLayout->Animate(0);
}

// Shows one of the three bars. The one of the target has the colour of a character or of an enemy.
void CMenuEnemyState::showBar(MenuEnemyPanel* panel, int which) {
    nw4r::lyt::Pane* pcPane = panel->gaugeLayout->GetRootPane()->FindPaneByName("nul_pc", true);
    nw4r::lyt::Pane* enemyPane = panel->gaugeLayout->GetRootPane()->FindPaneByName("nul_enemmy", true);
    nw4r::lyt::Pane* targetPane = panel->targetPane;

    switch (which) {
    case BAR_NONE:
        pcPane->SetVisible(false);
        enemyPane->SetVisible(false);
        targetPane->SetVisible(false);
        break;
    case BAR_PC:
        pcPane->SetVisible(true);
        enemyPane->SetVisible(false);
        targetPane->SetVisible(false);
        break;
    case BAR_ENEMY:
        pcPane->SetVisible(false);
        enemyPane->SetVisible(true);
        targetPane->SetVisible(false);
        break;
    case BAR_TARGET:
        pcPane->SetVisible(false);
        enemyPane->SetVisible(false);
        targetPane->SetVisible(true);
        PaneSetVtxColorByName(panel->gaugeLayout, "pic_tgbar",
                      (panel->isPc != 0) ? 0x0CD8FDFF : 0xFAF01EFF);
        if (panel->isPc != 0) {
            nw4r::lyt::Pane* bar = panel->targetPane;
            nw4r::math::VEC3 panePos = bar->GetTranslate();
            panePos.y = 0.0f;
            bar->SetTranslate(panePos);
        } else if (panel->isEnemy != 0 && panel->isSelected == 0) {
            nw4r::lyt::Pane* bar = panel->targetPane;
            nw4r::math::VEC3 panePos = bar->GetTranslate();
            panePos.y = 45.0f;
            bar->SetTranslate(panePos);
        }
        break;
    }
}

// The target of the shown vision: its bar with the damage to come, and the mark of a death.
void CMenuEnemyState::updateVisionDamage(MenuEnemyPanel* panel, f32 hp, f32 maxHp) {
    nw4r::lyt::Pane* leftBar =
        panel->gaugeLayout->GetRootPane()->FindPaneByName("pic_tgbar_f", true);
    leftBar->SetVisible(false);
    {
        nw4r::lyt::Pane* p = panel->gaugeLayout->GetRootPane()->FindPaneByName("pic_pic_death", true);
        p->SetVisible(false);
    }
    panel->debuffMarkPic->SetVisible(false);
    mMarkPanes[panel - mPanels]->SetVisible(false); // PC version

    cf::CVisionSub* vision = cf::CBattleManager::getInstance()->getActiveVision();
    if (vision == nullptr) {
        return;
    }

    // Fatal visions hit the party members; other visions preview damage on the foreseen target.
    if ((vision->mFlags & cf::CVisionSub::VISION_FATAL) == 0) {
        cf::CfObject* shown =
            findObjectById(static_cast<int>(panel->actorId));
        if (shown == nullptr) {
            return;
        }
        u32 targetId = vision->mTargetId;
        if (targetId == 0) {
            return;
        }
        cf::CfObject* target =
            findObjectById(static_cast<int>(targetId));
        if (target == nullptr || shown != target) {
            return;
        }
    } else if (panel->isPc == 0) {
        return;
    }

    showBar(panel, BAR_TARGET);
    leftBar->SetVisible(true);

    // What is left after the damage.
    f32 hpLeft = hp - static_cast<f32>(vision->getVisionDamage());
    f32 leftRatio = 0.0f;
    if (maxHp > 0.0f && hpLeft > 0.0f) {
        leftRatio = hpLeft / maxHp;
        if (leftRatio > 1.0f) {
            leftRatio = 1.0f;
        }
    }
    nw4r::lyt::Size size = leftBar->GetSize();
    size.width = mTargetBarWidth * leftRatio;
    leftBar->SetSize(size);
    PaneSetVtxColorByName(panel->gaugeLayout, "pic_tgbar_f",
                  (panel->isPc != 0) ? 0x0CD8FDFF : 0xFAF01EFF);

    if (((vision->mFlags & cf::CVisionSub::VISION_TARGET_DIES) != 0) ||
        ((vision->mFlags & cf::CVisionSub::VISION_FATAL) != 0)) {
        nw4r::lyt::Pane* deathPic = panel->gaugeLayout->GetRootPane()
                ->FindPaneByName("pic_pic_death", true);
        deathPic->SetVisible(true);
        nw4r::math::VEC3 panePos = deathPic->GetTranslate();
        panePos.y = 2.0f;
        deathPic->SetTranslate(panePos);
    }

    // Behind it the bar with the HP of now, in red.
    f32 hpRatio = 0.0f;
    if (maxHp > 0.0f && hp > 0.0f) {
        hpRatio = hp / maxHp;
        if (hpRatio > 1.0f) {
            hpRatio = 1.0f;
        }
    }
    {
        nw4r::lyt::Pane* bar =
            panel->gaugeLayout->GetRootPane()->FindPaneByName("pic_tgbar", true);
        size.height = bar->GetSize().height;
        size.width = mTargetBarWidth * hpRatio;
        bar->SetSize(size);
    }
    PaneSetVtxColorByName(panel->gaugeLayout, "pic_tgbar", 0xD81610FF);
}

// The marker and the lines of the target tell by their colour how far the enemy's level is from the player's; some enemies
// always have the red one.
void CMenuEnemyState::updateMarkerColor(MenuEnemyPanel* panel) {
    if (panel->isEnemy == 0) return;

    cf::CfObjectPc* pc = getCfObjectPc(cf::CfGameManager::getPlayer(CSplitScreen::getHalf()));
    if (pc == nullptr) return;
    s32 levelDiff = (s32)pc->getLevel();

    cf::CfObject* obj =
        findObjectById(static_cast<int>(panel->actorId));
    if (isLevelHidden(obj)) {
        nw4r::lyt::Pane* pane = panel->targetLayout->GetRootPane()->FindPaneByName(
            "pic_gr", true);
        PaneSetVtxColorPairs(pane, 0xFF5A3CFF, 0xFF5A3CFF);
        if (panel->isSelected != 0) {
            nw4r::lyt::Pane* gaugePic1 = mGaugePic1;
            PaneSetVtxColorPairs(mGaugePic0, 0xFF5A3CFF, 0xFF5A3C00);
            PaneSetVtxColorPairs(gaugePic1, 0xFF5A3CFF, 0xFF5A3C00);
        }
    } else {
        nw4r::lyt::Pane* pane = panel->targetLayout->GetRootPane()->FindPaneByName(
            "pic_gr", true);
        levelDiff = static_cast<s32>(panel->level) - levelDiff;
        if (levelDiff >= 6) {
            PaneSetVtxColorPairs(pane, 0xFF5A3CFF, 0xFF5A3CFF);
        } else if (levelDiff >= 3) {
            PaneSetVtxColorPairs(pane, 0xD2D228FF, 0xD2D228FF);
        } else if (levelDiff <= -6) {
            PaneSetVtxColorPairs(pane, 0, 0);
        } else if (levelDiff <= -3) {
            PaneSetVtxColorPairs(pane, 0x288CFFFF, 0x288CFFFF);
        } else {
            PaneSetVtxColorPairs(pane, 0xD2D2D2FF, 0xD2D2D2FF);
        }
        if (panel->isSelected != 0) {
            nw4r::lyt::Pane* gaugePic0 = mGaugePic0;
            nw4r::lyt::Pane* gaugePic1 = mGaugePic1;
            if (levelDiff >= 6) {
                PaneSetVtxColorPairs(gaugePic0, 0xFF5A3CFF, 0xFF5A3C00);
                PaneSetVtxColorPairs(gaugePic1, 0xFF5A3CFF, 0xFF5A3C00);
            } else if (levelDiff >= 3) {
                PaneSetVtxColorPairs(gaugePic0, 0xD2D228FF, 0xD2D22800);
                PaneSetVtxColorPairs(gaugePic1, 0xD2D228FF, 0xD2D22800);
            } else if (levelDiff <= -6) {
                PaneSetVtxColorPairs(gaugePic0, 0, 0);
                PaneSetVtxColorPairs(gaugePic1, 0, 0);
            } else if (levelDiff <= -3) {
                PaneSetVtxColorPairs(gaugePic0, 0x288CFFFF, 0x288CFF00);
                PaneSetVtxColorPairs(gaugePic1, 0x288CFFFF, 0x288CFF00);
            } else {
                PaneSetVtxColorPairs(gaugePic0, 0xD2D2D2FF, 0xD2D2D200);
                PaneSetVtxColorPairs(gaugePic1, 0xD2D2D2FF, 0xD2D2D200);
            }
        }
    }

    // A mark when the enemy belongs to the party of the selected one.
    panel->samePartyPic->SetVisible(false);
    u32 targetId = getShownTargetId();
    cf::CfObject* target =
        findObjectById(static_cast<int>(targetId));
    if (target != nullptr) {
        cf::CfObjectEne* targetEnemy = getObjectEne(target);
        if (targetEnemy != nullptr) {
            cf::CfPartyInfo* party = findPartyInfoOf(targetEnemy);
            if (party != nullptr) {
                for (u32 i = 0; i < 0x10; i++) {
                    cf::CfObjectEne* member = static_cast<cf::CfObjectEne*>(
                        party->getMember(static_cast<u8>(i)));
                    if (member != nullptr && member != targetEnemy && member->mObjectId == panel->actorId) {
                        panel->samePartyPic->SetVisible(true);
                        break;
                    }
                }
            }
        }
    }
}

// The debuff icon and the buff icon change once a second, through all that the actor has.
void CMenuEnemyState::updateStatusIcons(cf::CfObjectActor* actor) {
    if (status_icons::isDetailed()) { // PC version: mRowsPane has all of them
        mDebuffPic->SetVisible(false);
        mBuffPic->SetVisible(false);
        mStatusIcons[CSplitScreen::getHalf()].timer = 60.0f; // the others come at once when the setting changes
        return;
    }
    // PC version: the two halves of the split screen share the layout, so each of them has to show its icons again.
    // The time goes on once a frame: for the leader in Move.
    StatusIcons& icons = mStatusIcons[CSplitScreen::getHalf()];
    if (CSplitScreen::getHalf() != 0 && mPartnerTargetId != actor->getObjectId()) {
        mPartnerTargetId = actor->getObjectId();
        icons = {60.0f, 0, 0};
    }
    if (!CSplitScreen::isDrawing() || CSplitScreen::getHalf() != 0) {
        icons.timer += 1.0f;
    }
    const bool isNext = icons.timer > 60.0f;
    if (isNext || CSplitScreen::isDrawing() || (mIsPlacedForHalf && !CSplitScreen::isActive())) {
        if (isNext) {
            icons.timer = 0.0f;
        }
        u8 debuffIndex = (u8)(icons.debuffIndex + (isNext ? 1 : 0));
        int triesLeft = 0x20;
        for (;;) {
            if (debuffIndex >= 0x20) {
                debuffIndex = 0;
            }
            nw4r::lyt::Pane* debuffPic = mDebuffPic;
            debuffPic->SetVisible(false);
            cf::CBattleStateEntry* entry = actor->getDebuffEntry(debuffIndex);
            if (entry->mId != 0 && !status_icons::isSilent(*entry) && !status_icons::isInMark(entry->mId)) { // PC version: nor Crushed
                TPLPalette* tex = cf::custom_statuses::getCustomIconTpl(entry->mId);
                if (tex == nullptr) {
                    u16 iconNo = BdatGetU16Direct(::cf::CfBdat::spBtlBuffListFileData,
                                           "icon", entry->mId);
                    if (iconNo != 0) {
                        char* name = MakeTplNameSysFile(iconNo);
                        nw4r::lyt::ArcResourceAccessor* accessor =
                            CUICfManager::getArcResourceAccessor();
                        tex = static_cast<TPLPalette*>(accessor->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
                    }
                }
                if (tex != nullptr) {
                    debuffPic->SetVisible(true);
                    PaneSetTexPalette(debuffPic, tex);
                    icons.debuffIndex = debuffIndex;
                    break;
                }
            }
            if (--triesLeft == 0) {
                break;
            }
            debuffIndex++;
        }

        {
            u16 ids[0x21];
            for (u8 i = 0; i < 0x20; i++) {
                cf::CBattleStateEntry* entry = actor->getBuffEntry(i);
                ids[i] = status_icons::isSilent(*entry) || status_icons::isInMark(entry->mId) ? 0 : entry->mId; // PC version: nor Unstoppable
            }
            ids[0x20] = (u16)actor->mHeldStatusId;

            u8 buffIndex = (u8)(icons.buffIndex + (isNext ? 1 : 0));
            triesLeft = 0x21;
            for (;;) {
                if (buffIndex >= 0x21) {
                    buffIndex = 0;
                }
                nw4r::lyt::Pane* buffPic = mBuffPic;
                buffPic->SetVisible(false);
                u16 buffId = ids[buffIndex];
                if (buffId != 0) {
                    TPLPalette* tex = cf::custom_statuses::getCustomIconTpl(buffId);
                    if (buffIndex == 0x20) {
                        if (tex == nullptr) {
                            char* name = MakeTplNameSysFile(0x13d);
                            nw4r::lyt::ArcResourceAccessor* accessor =
                                CUICfManager::getArcResourceAccessor();
                            tex = static_cast<TPLPalette*>(accessor->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
                        }
                        if (tex != nullptr) {
                            buffPic->SetVisible(true);
                            PaneSetTexPalette(buffPic, tex);
                            icons.buffIndex = buffIndex;
                            break;
                        }
                    } else {
                        if (tex == nullptr) {
                            u16 iconNo = BdatGetU16Direct(::cf::CfBdat::spBtlBuffListFileData,
                                                   "icon", buffId);
                            if (iconNo != 0) {
                                char* name = MakeTplNameSysFile(iconNo);
                                nw4r::lyt::ArcResourceAccessor* accessor =
                                    CUICfManager::getArcResourceAccessor();
                                tex = static_cast<TPLPalette*>(accessor->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr));
                            }
                        }
                        if (tex != nullptr) {
                            buffPic->SetVisible(true);
                            PaneSetTexPalette(buffPic, tex);
                            icons.buffIndex = buffIndex;
                            break;
                        }
                    }
                }
                if (--triesLeft == 0) {
                    break;
                }
                buffIndex++;
            }
        }
    }
}

// How the target notices the player.
void CMenuEnemyState::showTargetSenses(cf::CfObjectActor* actor) {
    TPLPalette* tex = nullptr;
    getDetectTexture(tex, actor);
    if (tex != nullptr) {
        PaneSetTexPalette(mSensesPic, tex);
    }
    mSensesPic->SetVisible(tex != nullptr);
    mMarksPane->SetVisible(actor->isAssist());
}

// The last panel belongs to the target: it changes when the player selects something else.
void CMenuEnemyState::updateTargetPanel() {
    u32 targetId;
    MenuEnemyPanel* panel = &mPanels[23];
    targetId = cf::CfObjectSelectorData::getInstance()->mPrimary.mResult;

    if (panel->visible != 0) {
        // The selection has changed.
        if (targetId == 0) {
            panel->visible = 0;
            mTargetId = targetId;
            playUISound(0x58);
            return;
        }
        if (mTargetId == targetId) return;

        panel->visible = 0;
        mTargetId = 0;
        cf::CfObject* obj =
            findObjectById(static_cast<int>(targetId));
        if (obj == nullptr) return;
        mTargetId = targetId;

        panel->setKind(obj);
        panel->isTargetPoint = 0;
        panel->isSymbolMark = 0;
        if (panel->isPoint == 0) {
            panel->isPoint = (obj->mKindFlags & cf::CfObject::KIND_ATTR) != 0;
        }
        if (panel->isPoint == 0) {
            u8 isBox = (obj->mKindFlags & cf::CfObject::KIND_TBOX) != 0;
            panel->isPoint = isBox;
            panel->isTbox = isBox;
        }
        if (panel->isPoint != 0 && panel->isTbox == 0 && obj != nullptr) {
            switch (static_cast<cf::CfObjectPoint*>(obj)->mKind) {
            case cf::CfObjectPoint::CF_OBJECT_POINT_KIND_TARGET:
                panel->isTargetPoint = 1;
                break;
            case cf::CfObjectPoint::CF_OBJECT_POINT_KIND_SYMBOL_MARK:
                panel->isSymbolMark = 1;
                break;
            }
        }

        panel->assign(targetId, 1);

        ml::CMat34* headMtx = obj->getEffectPointMatrix(100);
        ml::CVec3 headPos = headMtx != nullptr ? headMtx->getTranslation() : *obj->getPosVector();
        ml::CVec3 footPos = *obj->getPosVector();
        positionPanel(panel, headPos, footPos);

        // The marker is tinted by what the target is.
        CColorS10 black = sMarkerDefaultBlack;
        CColorS10 white = sMarkerDefaultWhite;
        getMarkerColors(panel, black, white);
        PaneSetTevColors(panel->cursorPic, &black, &white);

        panel->hideMarks();
        mSensesPic->SetVisible(false);
        mMarksPane->SetVisible(false);

        if (panel->isPoint == 0) {
            cf::CfObjectActor* actor = (getObjectActor(obj));
            if (actor != nullptr) {
                panel->hideGauge = actor->hasActorStatus(cf::ACTOR_STATE_OUT_OF_BATTLE);

                panel->level = actor->getLevel();

                showBar(panel, panel->isPc ? BAR_PC : BAR_ENEMY);

                showTargetSenses(actor);
            }
        }

        // The icons of the new target come at once.
        mDebuffPic->SetVisible(false);
        mBuffPic->SetVisible(false);
        mStatusIcons[0] = {60.0f, 0, 0};
        playUISound(0x59);
    } else {
        // The target has a panel now: its ordinary one goes.
        if (targetId == 0) {
            panel->visible = 0;
            mTargetId = targetId;
            return;
        }
        if (mTargetId == targetId) return;

        for (u8 i = 0; i < 23; i++) {
            MenuEnemyPanel& other = mPanels[i];
            if (other.visible != 0 && other.actorId == targetId) {
                other.visible = 0;
                break;
            }
        }

        panel->visible = 0;
        mTargetId = 0;
        cf::CfObject* obj =
            findObjectById(static_cast<int>(targetId));
        if (obj == nullptr) return;
        mTargetId = targetId;

        panel->setKind(obj);
        if (panel->isPoint == 0) {
            panel->isPoint = (obj->mKindFlags & cf::CfObject::KIND_ATTR) != 0;
        }
        if (panel->isPoint == 0) {
            u8 isBox = (obj->mKindFlags & cf::CfObject::KIND_TBOX) != 0;
            panel->isPoint = isBox;
            panel->isTbox = isBox;
        }

        panel->assign(targetId, 1);

        ml::CMat34* headMtx = obj->getEffectPointMatrix(100);
        ml::CVec3 headPos = headMtx != nullptr ? headMtx->getTranslation() : *obj->getPosVector();
        ml::CVec3 footPos = *obj->getPosVector();
        positionPanel(panel, headPos, footPos);

        // The marker is tinted by what the target is.
        CColorS10 black = sMarkerDefaultBlack;
        CColorS10 white = sMarkerDefaultWhite;
        getMarkerColors(panel, black, white);
        PaneSetTevColors(panel->cursorPic, &black, &white);

        panel->hideMarks();
        mSensesPic->SetVisible(false);
        mMarksPane->SetVisible(false);

        if (panel->isPoint == 0) {
            cf::CfObjectActor* actor = (getObjectActor(obj));
            if (actor != nullptr) {
                panel->hideGauge = actor->hasActorStatus(cf::ACTOR_STATE_OUT_OF_BATTLE);

                panel->level = actor->getLevel();

                showBar(panel, panel->isPc ? BAR_PC : BAR_ENEMY);

                showTargetSenses(actor);
            }
        }

        // The icons of the new target come at once.
        mDebuffPic->SetVisible(false);
        mBuffPic->SetVisible(false);
        mStatusIcons[0] = {60.0f, 0, 0};
        playUISound(0x57);
    }
}

// The mark for the first of four debuffs that the actor has.
void CMenuEnemyState::updateDebuffMark(MenuEnemyPanel* panel, cf::CfObjectActor* actor) {
    nw4r::lyt::Pane* panicPane = panel->debuffMarkPic;
    panicPane->SetVisible(false);

    const u8 ids[4] = {cf::BATTLE_STATUS_FAINT, cf::BATTLE_STATUS_SLEEP, cf::BATTLE_STATUS_DOWN, cf::BATTLE_STATUS_BREAK};
    const char* pictures[4] = {
        "mf71_btl00_pnmk00.tpl",
        "mf71_btl00_pnmk01.tpl",
        "mf71_btl00_pnmk02.tpl",
        "mf71_btl00_pnmk03.tpl",
    };

    for (u8 mark = 0; mark < 4; mark++) {
        for (u8 i = 0; i < 0x20; i++) {
            cf::CBattleStateEntry* entry = actor->getDebuffEntry(i);
            if (entry->mId != 0 && entry->mId == ids[mark]) {
                nw4r::lyt::ArcResourceAccessor* accessor =
                    CUICfManager::getArcResourceAccessor();
                TPLPalette* tex = static_cast<TPLPalette*>(accessor->GetResource(
                    nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, pictures[mark], nullptr));
                if (tex != nullptr) {
                    panicPane->SetVisible(true);
                    PaneSetTexPalette(panicPane, tex);
                    break;
                }
            }
        }
        if (panicPane->IsVisible()) {
            break;
        }
    }

    // PC version: with the time, and for what the original does not have, at the same place
    nw4r::lyt::Pane* ownMark = mMarkPanes[panel - mPanels].get();
    const bool hasOwnMark = status_icons::hasOwnMark(status_icons::getMark(actor));
    ownMark->SetVisible(hasOwnMark);
    if (hasOwnMark) {
        panicPane->SetVisible(false);
    }

    if (panicPane->IsVisible() || hasOwnMark) {
        nw4r::math::VEC3 panicPos = panicPane->GetTranslate();
        nw4r::math::VEC2 panicScale = panicPane->GetScale();
        panicPos.z = 0.0f;
        if (panel->isSelected != 0) {
            panicPos.x = 94.0f;
            panicPos.y = 96.0f;
            panicScale.x = 1.0f;
            panicScale.y = 1.0f;
        } else {
            panicScale.x = 0.7f;
            panicScale.y = 0.7f;
            if (panel->isPc != 0) {
                if (panel->targetPane->IsVisible()) {
                    panicPos.x = 46.0f;
                    panicPos.y = 0.0f;
                } else {
                    panicPos.x = 37.0f;
                    panicPos.y = 0.0f;
                }
            } else if (panel->isEnemy != 0) {
                if (panel->targetPane->IsVisible()) {
                    panicPos.x = 46.0f;
                    panicPos.y = 45.0f;
                } else {
                    panicPos.x = 31.0f;
                    panicPos.y = 45.0f;
                }
            }
        }
        panicPane->SetTranslate(panicPos);
        panicPane->SetScale(panicScale);
        if (panel->isSelected != 0) {
            panicPos.x += 5.0f; // the ring is wider, and the rows end beside it
        }
        ownMark->SetTranslate(panicPos);
        ownMark->SetScale(panicScale);
    }
}
