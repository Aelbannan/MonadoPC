// The list of arts in the arts menu.

#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/CBaseCur.hpp"
#include "kyoshin/CScrollBar.hpp"
#include "monolib/lib/CLibLayout.hpp"

#include "kyoshin/CArtsList.hpp"
#include <types.h>
#include "kyoshin/cf/object/CfObjectObj.hpp"
#include "kyoshin/cf/object/CfObjectPc.hpp"
#include <stdio.h>
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/Award.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/work/CProcess.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include <nw4r/lyt.h>
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/Fights.hpp" // PC version
#include <nw4r/ut/ut_PackedFont.h>

#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/cf/EnhancedArts.hpp" // PC version
#include "monado/config.hpp"
#include "monado/profiles.hpp" // PC version

namespace {

// Vanilla fallback talent art row in pc_arts for a character.
u8 getDefaultTalentArtId(u8 charId) {
    switch (charId) {
    case cf::CHARA_SHULK:
        return cf::CtrlObjectParamWork::getCharEntry(cf::CHARA_SHULK)->getWeaponType() == 0 ? 1 : 2;
    case cf::CHARA_REYN: return 0x13;
    case cf::CHARA_FIORA: return 0x24;
    case cf::CHARA_DUNBAN: return 0x29;
    case cf::CHARA_SHARLA: return 0x3D;
    case cf::CHARA_RIKI: return 0x4F;
    case cf::CHARA_MELIA: return 0x60;
    case cf::CHARA_FIORA_MECHON: {
        cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(cf::CHARA_FIORA_MECHON);
        if (entry->equip.items[cf::CtrlObjectParamEquipStats::SLOT_LEGG] == -1) {
            return 0x77;
        }
        CItemData* item = CItemBlock::getKindItem(ITEM_KIND_LEGG, entry->equip.items[cf::CtrlObjectParamEquipStats::SLOT_LEGG]);
        if (item == nullptr || item->mBits == 0) {
            return 0x77;
        }
        switch (BdatGetU8Direct(cf::CfBdat::getItmEquipList(), "arm_type", BdatGetItemId(item->getId()))) {
        case 4: return 0x77;
        case 5: return 0x78;
        case 6: return 0x79;
        case 7: return 0x7A;
        case 8: return 0x7B;
        case 9: return 0x7C;
        case 10: return 0x7D;
        case 11: return 0x7E;
        case 12: return 0x7F;
        default: return 0x77;
        }
    }
    default: return 0;
    }
}

u8 getEffectiveTalentArtId(u8 charId) {
    if (charId == 0) return 0;
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(charId);
    const u8 paletteTalent = entry != nullptr
        ? entry->getArtsTable()->getPaletteArt(entry->getWeaponType(), 2, 0)
        : 0;
    return cf::enhanced_arts::resolveTalentArtId(
        paletteTalent, getDefaultTalentArtId(charId), monado::profiles::isEnhanced());
}

} // namespace

CArtsPcSelect::CArtsPcSelect(nw4r::lyt::Layout* layout, nw4r::lyt::ArcResourceAccessor* arcResAcc) {
    mpLayout = layout;
    mArcResAcc = arcResAcc;
    mCursorLayout = nullptr;
    mCursorAnimLoop = nullptr;
    mCursorAnimOn = nullptr;
    mIndex = 0;
    mCursorVisible = 0;
    mIdle = true;
    mIsNext = 0;
    mState = ARTS_CURSOR_LOOP;
    mPcCount = 0;
}

CArtsPcSelect::~CArtsPcSelect() {}

void CArtsPcSelect::load() {
    nw4r::lyt::Pane* facePane;

    updatePartyList(1);
    for (u8 i = 0; i < getPartyCount(); i++) {
        u8 pcId = getPartyPcId(i);
        if (pcId != 0) {
            cf::CtrlObjectParamWork::getCharEntry(pcId)->updateParam(!cf::fights::areSeparate()); // PC version: the time goes on, and with it their states
        }
    }

    buildPcList();

    buildLayout(&mCursorLayout, mArcResAcc,
                  "mf00_reg00_curs01.brlyt");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimLoop,
                  mArcResAcc, "mf00_reg00_curs01_roop.brlan");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimOn,
                  mArcResAcc, "mf00_reg00_curs01_on.brlan");
    mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
    mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
    mCursorLayout->Animate(0);

    char* name = BdatGetStrByTableKey("MNU_battle", "name", 0x17);
    LayoutSetTextBoxFmtValue(mpLayout, "txt_rd_ap", name, nullptr);

    char* label = BdatGetStrByTableKey("MNU_battle", "name", 0x18);
    char buf[0x18];
    sprintf(buf, "%d%s", 0, label);
    LayoutSetTextBoxFmtValue(mpLayout, "txt_ap00", label, nullptr);

    mCursorLayout->GetRootPane()->FindPaneByName("nul_01", 1)->SetVisible(false);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_l01", 1)->SetVisible(false);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_r01", 1)->SetVisible(false);

    facePane =
        mpLayout->GetRootPane()->FindPaneByName("nul_pc", 1);
    nw4r::lyt::Pane* scalePane;
    scalePane =
        mpLayout->GetRootPane()->FindPaneByName("nul_proportion", 1);
    nw4r::math::VEC3 pos = nw4r::math::VEC3(ScalePaneWorldPos(facePane, scalePane, mpLayout->GetRootPane()));
    mCursorLayout->GetRootPane()->SetTranslate(pos);

    // Nobody to switch to: no L and R marks.
    if (getPartyCount() <= 1) {
        mpLayout->GetRootPane()->FindPaneByName("pic_pcbs01", 1)->SetVisible(false);
        mpLayout->GetRootPane()->FindPaneByName("pic_pcbs02", 1)->SetVisible(false);
    }

    refreshDisplay();
}

void CArtsPcSelect::release() {
    if (mCursorLayout) {
        delete mCursorLayout;
        mCursorLayout = nullptr;
    }
}

void CArtsPcSelect::update() {
    switch (mState) {
        case ARTS_CURSOR_LOOP: stepCursorLoop(); break;
        case ARTS_CURSOR_ON: stepCursorOn(); break;
    }
    mCursorLayout->Animate(0);
}

ml::task_owner::PerOwner<u8> sArtsFirstPalette(1);

void CArtsPcSelect::selectNext() {
    mIdle = false;
    mIsNext = 1;
    mIndex++;
    if ((s8)mIndex >= mPcCount) {
        mIndex = 0;
    }
    return refreshDisplay();
}

void CArtsPcSelect::selectPrev() {
    mIdle = false;
    mIsNext = 0;
    mIndex--;
    if ((s8)mIndex < 0) {
        mIndex = mPcCount - 1;
    }
    return refreshDisplay();
}

int CArtsPcSelect::getAp() {
    cf::CtrlObjectParamEntry* entry =
        cf::CtrlObjectParamWork::getCharEntry(getPcId(mIndex));
    cf::CActorParam* param = &entry->mParam;
    return param->getAp();
}

// PC version: the time goes on beside another player. What the character has got meanwhile is not in its entry yet, and
// a change writes the entry back.
void CArtsPcSelect::syncParam() {
    const u8 pcId = getPcId(mIndex);
    if (!cf::fights::areSeparate() || cf::fights::isCharacterInBattle(pcId)) return;
    const int ap = getAp();
    cf::CtrlObjectParamWork::getCharEntry(pcId)->copyParamFromActor();
    if (getAp() != ap) refreshDisplay();
}

void CArtsPcSelect::useAp(int ap) {
    cf::CtrlObjectParamEntry* entry =
        cf::CtrlObjectParamWork::getCharEntry(getPcId(mIndex));
    cf::CActorParam* param = &entry->mParam;
    param->setAp(param->getAp() - ap);
    refreshDisplay();
}

void CArtsPcSelect::stepCursorLoop() {
    float duration = 1.0f;
    advanceAnimTransform(mCursorAnimLoop, duration);
    if (!mIdle) {
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 1);
        mCursorAnimOn->SetFrame(0.0f);
        mState = ARTS_CURSOR_ON;
        if (mIsNext != 0) {
            mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_r01", 1)->SetVisible(true);
        } else {
            mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_l01", 1)->SetVisible(true);
        }
    }
}

void CArtsPcSelect::stepCursorOn() {
    float duration = 1.0f;
    if (advanceAnimTransform(mCursorAnimOn, duration) != 0) {
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
        mCursorAnimLoop->SetFrame(0.0f);
        mState = ARTS_CURSOR_LOOP;
        mIdle = true;
        mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_l01", 1)->SetVisible(false);
        mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow00_r01", 1)->SetVisible(false);
    }
}

// The faces of the chosen character and its two neighbours, and the character's AP.
void CArtsPcSelect::refreshDisplay() {
    // The chosen character.
    {
        u8 id = getPcId(mIndex);
        char* texName =
            MakeTplNameSysFile(BdatGetU16Direct(::cf::CfBdat::spBtlPcListFileData, "icon_type2",
                                        id) &
                          0xFFFF);
        TPLPalette* res = static_cast<TPLPalette*>(mArcResAcc
                        ->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, texName, nullptr));
        if (res != nullptr) {
            PaneSetTexPaletteByName(mpLayout,
                          "pic_face00", res);
        }
    }

    // The one before.
    {
        s8 prev = mIndex - 1;
        if (prev < 0) {
            prev = mPcCount - 1;
        }
        u8 id = getPcId((u8)prev);
        char* texName =
            MakeTplNameSysFile(BdatGetU16Direct(::cf::CfBdat::spBtlPcListFileData, "tag_icon",
                                        id) &
                          0xFFFF);
        TPLPalette* res = static_cast<TPLPalette*>(CUICfManager::getArcResourceAccessor()->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, texName, nullptr));
        if (res != nullptr) {
            PaneSetTexPaletteByName(mpLayout,
                          "pic_face01", res);
        }
    }

    // The one after.
    {
        s8 next = mIndex + 1;
        if (next >= mPcCount) {
            next = 0;
        }
        u8 id = getPcId((u8)next);
        char* texName =
            MakeTplNameSysFile(BdatGetU16Direct(::cf::CfBdat::spBtlPcListFileData, "tag_icon",
                                        id) &
                          0xFFFF);
        TPLPalette* res = static_cast<TPLPalette*>(CUICfManager::getArcResourceAccessor()->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, texName, nullptr));
        if (res != nullptr) {
            PaneSetTexPaletteByName(mpLayout,
                          "pic_face02", res);
        }
    }

    u8 id = getPcId(mIndex);
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(id);
    char* unit = BdatGetStrByTableKey("MNU_battle", "name",
                              0x18);
    setLayoutTextBoxNumber(
        mpLayout, "txt_ap00",
        entry->mParam.getAp());
    LayoutSetTextBoxFmtValue(mpLayout, "txt_pt00",
                  unit, nullptr);
}

// The party members with an arts menu. Dunban only counts with his first set of arts.
void CArtsPcSelect::buildPcList() {
    mPcCount = 0;
    u8 count = getPartyCount();
    for (u8 i = 0; i < count; i++) {
        u8 pcId = getPartyPcId(i);
        if (pcId > cf::CHARA_FIORA_MECHON) continue;
        if (pcId == cf::CHARA_DUNBAN && cf::CtrlObjectParamWork::getCharEntry(pcId)->getWeaponType() != 0) continue;
        u8 idx = mPcCount;
        mPcIds[idx] = pcId;
        mPcCount = idx + 1;
        if (isMemberOfMenuUser(pcId)) {
            mIndex = idx; // PC version
        }
    }
}

u8 CArtsPcSelect::getPcId(u32 idx) {
    if (idx >= mPcCount) {
        return 0;
    }
    return mPcIds[idx];
}

CArtsSlots::CArtsSlots(nw4r::lyt::Layout* layout, nw4r::lyt::ArcResourceAccessor* arcResAcc) {
    mpLayout = layout;
    mArcResAcc = arcResAcc;
    mCursorLayout = nullptr;
    mCursorAnimLoop = nullptr;
    mCursorAnimOn = nullptr;
    mPickLayout = nullptr;
    mPickAnimLoop = nullptr;
    mPickAnimOn = nullptr;
    mSlot = SLOT_TALENT;
    mPickSlot = SLOT_TALENT;
    mActive = 0;
    mIdle = true;
    mCursorState = ARTS_CURSOR_LOOP;
    mPickState = ARTS_CURSOR_PICK_LOOP;
    mPcId = 0;
    mPicking = false;
    mDrawCursor = 1;
}

CArtsSlots::~CArtsSlots() {}

void CArtsSlots::load() {
    buildLayout(&mCursorLayout, mArcResAcc,
                  "mf15_arts22_cursor.brlyt");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimLoop,
                  mArcResAcc, "mf15_arts22_cursor_roop.brlan");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimOn,
                  mArcResAcc, "mf15_arts22_cursor_on.brlan");
    mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
    mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
    mCursorLayout->Animate(0);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow_o00", 1)->SetVisible(false);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow_u00", 1)->SetVisible(false);
    buildLayout(&mPickLayout, mArcResAcc,
                  "mf00_reg00_curs02.brlyt");
    bindLayoutAnimTransform(mPickLayout, &mPickAnimLoop,
                  mArcResAcc, "mf00_reg00_curs02_roop.brlan");
    bindLayoutAnimTransform(mPickLayout, &mPickAnimOn,
                  mArcResAcc, "mf00_reg00_curs02_on.brlan");
    mPickLayout->SetAnimationEnable(mPickAnimOn, 0);
    mPickLayout->SetAnimationEnable(mPickAnimLoop, 1);
    mPickLayout->Animate(0);
    mPickLayout->GetRootPane()->SetVisible(false);
    applySlotLayout(); // PC version
    refreshCursor();
}

// PC version: offsets from the center Talent slot (pic_arts00) for the two 4-button diamonds.
// Order matches CMenuArtsSelect: Left=Y, Top=X, Bottom=B, Right=A.
static const f32 kDiamondOffX[9] = {-102.0f, -78.0f, -78.0f, -54.0f, 0.0f, 54.0f, 78.0f, 78.0f, 102.0f};
static const f32 kDiamondOffY[9] = {0.0f, 18.0f, -18.0f, 0.0f, 0.0f, 0.0f, 18.0f, -18.0f, 0.0f};
static const f32 kDiamondScaleMul[9] = {0.66f, 0.66f, 0.66f, 0.66f, 0.84f, 0.66f, 0.66f, 0.66f, 0.66f};

void CArtsSlots::applySlotPaneTransforms(bool diamond) {
    const nw4r::math::VEC3 centerPos = mOrigSlotPos[SLOT_TALENT];
    for (int i = 0; i < mSlotPaneCount; i++) {
        const SlotPaneEntry& e = mSlotPanes[i];
        nw4r::math::VEC3 pos = e.origPos;
        nw4r::math::VEC2 scale = e.origScale;
        if (diamond) {
            const f32 dx = (centerPos.x + kDiamondOffX[e.slot]) - mOrigSlotPos[e.slot].x;
            const f32 dy = (centerPos.y + kDiamondOffY[e.slot]) - mOrigSlotPos[e.slot].y;
            pos.x += dx;
            pos.y += dy;
            scale.x *= kDiamondScaleMul[e.slot];
            scale.y *= kDiamondScaleMul[e.slot];
        }
        e.pane->SetTranslate(pos);
        e.pane->SetScale(scale);
    }
}

void CArtsSlots::applySlotLayout() {
    static const char* kArtPaneNames[9] = {
        "pic_arts01", "pic_arts02", "pic_arts03", "pic_arts04", "pic_arts00",
        "pic_arts05", "pic_arts06", "pic_arts07", "pic_arts08",
    };

    nw4r::lyt::Pane* root = mpLayout->GetRootPane();
    if (!mOrigCaptured) {
        for (int i = 0; i < 9; i++) {
            nw4r::lyt::Pane* artPane = root->FindPaneByName(kArtPaneNames[i], true);
            if (artPane != nullptr) {
                mOrigSlotPos[i] = artPane->GetTranslate();
            }
        }
        // Discover every top-level pane belonging to the 9 equipped slots (icons, frames, and empty backing circles).
        mSlotPaneCount = 0;
        auto matchSlot = [&](const nw4r::math::VEC3& pos) -> s8 {
            for (s8 s = 0; s < 9; s++) {
                const f32 dx = pos.x - mOrigSlotPos[s].x;
                const f32 dy = pos.y - mOrigSlotPos[s].y;
                if (dx * dx + dy * dy <= 100.0f) { // within 10 px
                    return s;
                }
            }
            return -1;
        };
        auto collect = [&](auto& self, nw4r::lyt::Pane* pane) -> void {
            if (pane == nullptr) return;
            const s8 slot = matchSlot(pane->GetTranslate());
            if (slot >= 0) {
                if (mSlotPaneCount < kMaxSlotPanes) {
                    mSlotPanes[mSlotPaneCount++] = {pane, slot, pane->GetTranslate(), pane->GetScale()};
                }
                return;
            }
            nw4r::lyt::PaneList& children = pane->GetChildList();
            for (nw4r::lyt::PaneList::Iterator it = children.GetBeginIter(); it != children.GetEndIter(); ++it) {
                self(self, &(*it));
            }
        };
        collect(collect, root);
        mOrigCaptured = true;

        // PC version: attach native nw4r::lyt::Picture button prompt panes using the game's common button TPLs.
        nw4r::lyt::Pane* talentPane = root->FindPaneByName("pic_arts00", true);
        nw4r::lyt::Pane* parentPane = (talentPane != nullptr && talentPane->GetParent() != nullptr)
                                          ? talentPane->GetParent()
                                          : root;
        nw4r::lyt::ArcResourceAccessor* commonAcc = CUICfManager::getArcResourceAccessor();
        if (commonAcc != nullptr) {
            static const char* kFaceTpls[4] = {
                "mf00_com00_btn33.tpl", // Left (Y)
                "mf00_com00_btn32.tpl", // Top (X)
                "mf00_com00_btn31.tpl", // Bottom (B)
                "mf00_com00_btn30.tpl", // Right (A)
            };
            static const s8 kArtSlots[8] = {0, 1, 2, 3, 5, 6, 7, 8};
            const nw4r::math::VEC3 centerPos = mOrigSlotPos[SLOT_TALENT];
            auto makePrompt = [&](const char* tplName, f32 x, f32 y, f32 scale) -> nw4r::lyt::Pane* {
                void* res = commonAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, tplName, nullptr);
                if (res == nullptr) return nullptr;
                TPLPalette* pal = static_cast<TPLPalette*>(res);
                nw4r::lyt::Picture* pic =
                    new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(nw4r::lyt::TexMap(pal, 0));
                pic->SetScale(nw4r::math::VEC2(scale, scale));
                pic->SetTranslate(nw4r::math::VEC3(x, y, 0.0f));
                pic->SetVisible(false);
                parentPane->AppendChild(pic);
                return pic;
            };
            for (int i = 0; i < 8; i++) {
                const s8 slot = kArtSlots[i];
                mPromptPanes[i] = makePrompt(kFaceTpls[i % 4], centerPos.x + kDiamondOffX[slot] + 10.0f,
                                             centerPos.y + kDiamondOffY[slot] - 9.0f, 0.52f);
            }
            mPromptPanes[8] = makePrompt("mf00_com00_btn34.tpl", centerPos.x - 78.0f, centerPos.y, 0.72f);
            mPromptPanes[9] = makePrompt("mf00_com00_btn35.tpl", centerPos.x + 78.0f, centerPos.y, 0.72f);
        }
    }

    const bool diamond = monado::config::getDiamondArts() && cf::CfGameManager::isClassicController(-1);
    mDiamondLayout = diamond;
    const bool showPrompts = diamond && monado::config::getDiamondArtsPrompts();
    mPromptsVisible = showPrompts;
    for (int i = 0; i < 10; i++) {
        if (mPromptPanes[i] != nullptr) {
            mPromptPanes[i]->SetVisible(showPrompts);
        }
    }
    applySlotPaneTransforms(diamond);
    refreshCursor();
    if (mPicking) {
        refreshPickCursor();
    }
}

void CArtsSlots::release() {
    for (int i = 0; i < 10; i++) {
        mPromptPanes[i] = nullptr;
    }
    if (mCursorLayout != nullptr) {
        delete mCursorLayout;
        mCursorLayout = nullptr;
    }
    if (mPickLayout != nullptr) {
        delete mPickLayout;
        mPickLayout = nullptr;
    }
}

void CArtsSlots::update() {
    const bool wantDiamond = monado::config::getDiamondArts() && cf::CfGameManager::isClassicController(-1);
    if (mDiamondLayout != wantDiamond) {
        applySlotLayout();
    } else if (mDiamondLayout && mSlotPaneCount > 0) {
        // Re-apply diamond transforms after CArtsList's mpLayout->Animate(0) so animations cannot overwrite them.
        applySlotPaneTransforms(true);
    }
    const bool wantPrompts = mDiamondLayout && monado::config::getDiamondArtsPrompts();
    if (mPromptsVisible != wantPrompts) {
        mPromptsVisible = wantPrompts;
        for (int i = 0; i < 10; i++) {
            if (mPromptPanes[i] != nullptr) {
                mPromptPanes[i]->SetVisible(wantPrompts);
            }
        }
    }
    if (mActive != 0) {
        switch (mCursorState) {
            case ARTS_CURSOR_LOOP: stepCursorLoop(); break;
            case ARTS_CURSOR_ON: stepCursorOn(); break;
        }
        switch (mPickState) {
            case ARTS_CURSOR_PICK_LOOP: stepPickLoop(); break;
            case ARTS_CURSOR_PICK_ON: stepPickOn(); break;
        }
        mCursorLayout->Animate(0);
        mPickLayout->Animate(0);
    }
}

void CArtsSlots::draw(nw4r::lyt::DrawInfo* info) {
    if (mActive != 0 && mDrawCursor != 0) {
        drawLayout(mCursorLayout, info, 0, 1);
        drawLayout(mPickLayout, info, 0, 1);
    }
}

void CArtsSlots::setCursorVisible(bool val) {
    if (mPicking) {
        mCursorLayout->GetRootPane()->SetVisible(val);
    } else {
        mActive = val;
        return refreshCursor();
    }
}

void CArtsSlots::cursorDown(int skipTalentArt) {
    mSlot = mSlot + 1;
    if (mSlot >= 9) {
        mSlot = 0;
    }
    if (skipTalentArt != 0 && mSlot == SLOT_TALENT) {
        mSlot = 5;
    }
    return refreshCursor();
}

void CArtsSlots::cursorUp(int skipTalentArt) {
    mSlot = mSlot - 1;
    if (mSlot < 0) {
        mSlot = 8;
    }
    if (skipTalentArt != 0 && mSlot == SLOT_TALENT) {
        mSlot = 3;
    }
    return refreshCursor();
}

// Shows the arts set in the eight slots of a character: icon and art texture per
// slot, then the character's talent art in the middle.
void CArtsSlots::syncSlots(u8 charId) {
    mPcId = charId;
    const char* panes[8] = {
        "pic_arts01", "pic_arts02", "pic_arts03", "pic_arts04",
        "pic_arts05", "pic_arts06", "pic_arts07", "pic_arts08",
    };
    const char* names[8] = {
        "pic_icon01", "pic_icon02", "pic_icon03", "pic_icon04",
        "pic_icon05", "pic_icon06", "pic_icon07", "pic_icon08",
    };

    cf::CArtsSet* set = cf::CtrlObjectParamWork::getCharEntry(charId)->mParam.getArtsSet();
    for (u8 i = 0; i < 8; i++) {
        u8 palette = isFirstPalette() ? 1 : 0;
        palette = palette ? 0 : 1;
        u16 icon = BdatGetU16ByTableKey("pc_arts", "icon", set->getArtsSlotRC(palette, i));
        if (icon != 0) {
            TPLPalette* res = static_cast<TPLPalette*>(mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(icon), nullptr));
            if (res != nullptr) {
                PaneSetTexPaletteByName(mpLayout, names[i], res);
                mpLayout->GetRootPane()->FindPaneByName(panes[i], 1)->SetVisible(true);
            } else {
                mpLayout->GetRootPane()->FindPaneByName(panes[i], 1)->SetVisible(false);
                continue;
            }
        } else {
            mpLayout->GetRootPane()->FindPaneByName(panes[i], 1)->SetVisible(false);
            continue;
        }
        u16 base = BdatGetU16ByTableKey("pc_arts", "icon_base", set->getArtsSlotRC(palette, i));
        if (base != 0) {
            TPLPalette* res = static_cast<TPLPalette*>(mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(base), nullptr));
            if (res != nullptr) {
                PaneSetTexPaletteByName(mpLayout, panes[i], res);
            }
        }
    }

    // Row of the character's talent art.
    u8 talent = getEffectiveTalentArtId(charId);

    if (talent != 0) {
        u16 base = BdatGetU16ByTableKey("pc_arts", "icon_base", talent);
        if (base != 0) {
            TPLPalette* res = static_cast<TPLPalette*>(mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(base), nullptr));
            if (res != nullptr) {
                PaneSetTexPaletteByName(mpLayout, "pic_arts00", res);
            }
        }
        u16 icon = BdatGetU16ByTableKey("pc_arts", "icon", talent);
        if (icon != 0) {
            TPLPalette* res = static_cast<TPLPalette*>(mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(icon), nullptr));
            if (res != nullptr) {
                PaneSetTexPaletteByName(mpLayout, "pic_icon00", res);
            }
        }
    }
}

void CArtsSlots::dropPick() {
    if (mIdle) {
        mCursorState = ARTS_CURSOR_LOOP;
        mCursorLayout->GetRootPane()->SetVisible(true);
        mPickLayout->GetRootPane()->SetVisible(false);
    }
}

// Sets the art in the slot under the cursor (under the pick cursor while picking). -1 swaps
// the arts of the two cursors instead; an art that is set already leaves its old slot
// to the one it replaces.
void CArtsSlots::setArts(s32 arts) {
    if (arts == -1) {
        u8 pickedArt;
        cf::CtrlObjectParamArtsTable* table;
        cf::CtrlObjectParamEntry* entry;
        entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
        table = &entry->artsTable;
        u8 set = entry->getWeaponType();
        u8 palette = isFirstPalette() ? 1 : 0;
        palette = palette ? 0 : 1;
        u8 slot = mSlot;
        if (slot >= SLOT_TALENT) slot--;
        u8 pickedSlot = mPickSlot;
        if (pickedSlot >= SLOT_TALENT) pickedSlot--;
        pickedArt = table->rows[set].palette[palette][pickedSlot];
        table->setPaletteArt(table->rows[set].palette[palette][slot], set, palette, pickedSlot);
        table->setPaletteArt(pickedArt, set, palette, slot);
        entry->updateParam(1);
        entry->rebuildArtsSet();
        cf::CfObjectMove* player = cf::CfGameManager::getPlayer(0);
        if (player != nullptr) {
            cf::CfObjectPc* pc = getCfObjectPc(player);
            if (pc != nullptr && mPcId == pc->mDataIndex) {
                pc->loadArtsSet();
            }
        }
        syncSlots(mPcId);
    } else {
        cf::CtrlObjectParamArtsTable* table;
        cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
        table = &entry->artsTable;
        u8 set = entry->getWeaponType();
        u8 rawSlot = !mPicking ? mSlot : mPickSlot;
        if (rawSlot == SLOT_TALENT) {
            if (arts > 0) {
                table->setPaletteArt(arts, set, 2, 0);
            }
        } else {
            u8 slot = rawSlot;
            if (slot >= SLOT_TALENT) slot--;
            u8 palette = isFirstPalette() ? 1 : 0;
            palette = palette ? 0 : 1;
            u8 oldArt = table->rows[set].palette[palette][slot];
            if (arts > 0) {
                for (u8 i = 0; i < 8; i++) {
                    if (arts == table->rows[set].palette[palette][i]) {
                        table->setPaletteArt(oldArt, set, palette, i);
                        break;
                    }
                }
            }
            table->setPaletteArt(arts, set, palette, slot);
        }
        entry->updateParam(1);
        entry->rebuildArtsSet();
        cf::CfObjectMove* player = cf::CfGameManager::getPlayer(0);
        if (player != nullptr) {
            cf::CfObjectPc* pc = getCfObjectPc(player);
            if (pc != nullptr && mPcId == pc->mDataIndex) {
                pc->loadArtsSet();
            }
        }
        syncSlots(mPcId);
    }
}

void cf::CtrlObjectParamArtsTable::setPaletteArt(s32 art, u32 row, u32 palette, u32 slot) {
    CtrlObjectParamArtsRow& r = rows[row];
    r.palette[palette][slot] = art;
    r.dirty = 1;
}

// The art under the cursor. The talent art in the middle depends on the set of arts for Shulk and on the type of the
// leg equipment for the Mechon Fiora.
u8 CArtsSlots::getSelectedArts() {
    cf::CtrlObjectParamEntry* item = cf::CtrlObjectParamWork::getCharEntry(mPcId);
    item->mParam.getArtsSet();
    cf::CtrlObjectParamArtsTable* table = item->getArtsTable();
    u8 set = item->getWeaponType();
    u8 result = 0;
    if (mSlot == SLOT_TALENT) {
        result = getEffectiveTalentArtId(mPcId);
    } else {
        u8 slot = mSlot;
        if (slot >= SLOT_TALENT) slot--;
        u8 palette = isFirstPalette() ? 1 : 0;
        palette = palette ? 0 : 1;
        return table->rows[set].palette[palette][slot];
    }
    return result;
}

u8 CArtsSlots::getSelectedLevel() {
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
    entry->mParam.getArtsSet();
    cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
    u8 set = entry->getWeaponType();
    u8 level = 0;
    if (mSlot != SLOT_TALENT) {
        u8 slot = mSlot;
        if (slot >= SLOT_TALENT) slot--;
        u8 palette = isFirstPalette() ? 1 : 0;
        palette = !palette;
        u8 art = table->rows[set].palette[palette][slot];
        u8 id = BdatGetU8ByTableKey("pc_arts", "idx", art);
        if (table->isLearned(set, id)) {
            cf::CtrlObjectParamArtsState state = table->rows[set].arts[id];
            level = state.mLevel;
        }
    }
    return level;
}

// No art is set in the palette shown.
bool CArtsSlots::isEmpty() {
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
    entry->mParam.getArtsSet();
    cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
    u8 set = entry->getWeaponType();
    u8 palette = 0;
    if (sArtsFirstPalette.own() != 0 || mPcId != cf::CHARA_SHULK) {
        palette = 1;
    }
    palette = (palette == 0);
    cf::CtrlObjectParamArtsRow* row = &table->rows[set];
    for (u8 i = 0; i < 8; i++) {
        if (row->palette[palette][i] != 0) return false;
    }
    return true;
}

void CArtsSlots::togglePick() {
    if (mPicking) {
        mPicking = false;
        mCursorLayout->GetRootPane()->SetVisible(true);
        mPickLayout->GetRootPane()->SetVisible(false);
    } else {
        mPicking = true;
        mPickSlot = mSlot;
        refreshPickCursor();
        mPickLayout->GetRootPane()->SetVisible(true);
    }
}

// The talent art cannot be replaced: the cursor moves off it.
void CArtsSlots::leaveTalentSlot() {
    if (mSlot != SLOT_TALENT) {
        return;
    }
    mSlot = 3;
    return refreshCursor();
}

void CArtsSlots::stepCursorLoop() {
    float duration = 1.0f;
    advanceAnimTransform(mCursorAnimLoop, duration);
    if (!mIdle) {
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 1);
        mCursorAnimOn->SetFrame(0.0f);
        mCursorState = ARTS_CURSOR_ON;
    }
}

void CArtsSlots::stepCursorOn() {
    float duration = 1.0f;
    if (advanceAnimTransform(mCursorAnimOn, duration) != 0) {
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
        mCursorAnimLoop->SetFrame(0.0f);
        mCursorLayout->GetRootPane()->SetVisible(false);
        mPickLayout->GetRootPane()->SetVisible(true);
        mCursorState = ARTS_CURSOR_PICK_LOOP;
        mIdle = true;
    }
}

void CArtsSlots::stepPickLoop() {
    float duration = 1.0f;
    advanceAnimTransform(mPickAnimLoop, duration);
    if (!mIdle) {
        mPickLayout->SetAnimationEnable(mPickAnimLoop, 0);
        mPickLayout->SetAnimationEnable(mPickAnimOn, 1);
        mPickAnimOn->SetFrame(0.0f);
        mCursorState = ARTS_CURSOR_PICK_ON;
    }
}

void CArtsSlots::stepPickOn() {
    float duration = 1.0f;
    if (advanceAnimTransform(mPickAnimOn, duration) != 0) {
        mPickLayout->SetAnimationEnable(mPickAnimOn, 0);
        mPickLayout->SetAnimationEnable(mPickAnimLoop, 1);
        mPickAnimLoop->SetFrame(0.0f);
        mCursorLayout->GetRootPane()->SetVisible(true);
        mPickLayout->GetRootPane()->SetVisible(false);
        mCursorState = ARTS_CURSOR_LOOP;
        mIdle = true;
    }
}

void CArtsSlots::refreshCursor() {
    const char* names[9] = {
        "pic_arts01", "pic_arts02", "pic_arts03", "pic_arts04", "pic_arts00",
        "pic_arts05", "pic_arts06", "pic_arts07", "pic_arts08",
    };
    nw4r::math::VEC2 vecs[9] = {
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.8f, 0.8f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
    };
    nw4r::lyt::Pane* pane =
        mpLayout->GetRootPane()->FindPaneByName(names[mSlot], 1);
    nw4r::math::VEC3 pos = AccumPaneWorldPos(pane);
    pane = mpLayout->GetRootPane()->FindPaneByName("nul_proportion", 1);
    pos.x *= pane->GetScale().x;
    const f32 scaleMul = mDiamondLayout ? kDiamondScaleMul[mSlot] : 1.0f;
    mCursorLayout->GetRootPane()->SetTranslate(pos);
    mCursorLayout->GetRootPane()->SetScale(nw4r::math::VEC2(vecs[mSlot].x * scaleMul, vecs[mSlot].y * scaleMul));
}

void CArtsSlots::refreshPickCursor() {
    const char* names[9] = {
        "pic_arts01", "pic_arts02", "pic_arts03", "pic_arts04", "pic_arts00",
        "pic_arts05", "pic_arts06", "pic_arts07", "pic_arts08",
    };
    nw4r::math::VEC2 vecs[9] = {
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.8f, 0.8f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
        nw4r::math::VEC2(0.7f, 0.7f), nw4r::math::VEC2(0.7f, 0.7f),
    };
    nw4r::lyt::Pane* pane =
        mpLayout->GetRootPane()->FindPaneByName(names[mPickSlot], 1);
    nw4r::math::VEC3 pos = AccumPaneWorldPos(pane);
    pane = mpLayout->GetRootPane()->FindPaneByName("nul_proportion", 1);
    pos.x *= pane->GetScale().x;
    const f32 scaleMul = mDiamondLayout ? kDiamondScaleMul[mPickSlot] : 1.0f;
    mPickLayout->GetRootPane()->SetTranslate(pos);
    mPickLayout->GetRootPane()->SetScale(nw4r::math::VEC2(vecs[mPickSlot].x * scaleMul, vecs[mPickSlot].y * scaleMul));
}

CArtsTable::CArtsTable(nw4r::lyt::Layout* layout, nw4r::lyt::ArcResourceAccessor* arcResAcc, CScrollBar* scrollBar) {
    mpLayout = layout;
    mArcResAcc = arcResAcc;
    mCursorLayout = nullptr;
    mCursorAnimLoop = nullptr;
    mCursorAnimOn = nullptr;
    mPickLayout = nullptr;
    mPickAnimLoop = nullptr;
    mPickAnimOn = nullptr;
    mRow = 0;
    mTopRow = 0;
    mActive = 0;
    mIdle = true;
    mCursorState = ARTS_CURSOR_LOOP;
    mPickState = ARTS_CURSOR_PICK_LOOP;
    mPcId = 0;
    mpScrollBar = scrollBar;
    mRowCount = 0;
    mPicking = false;
    mDrawCursor = 1;
}

CArtsTable::~CArtsTable() {}

void CArtsTable::load() {
    buildLayout(&mCursorLayout, mArcResAcc,
                  "mf15_arts22_cursor.brlyt");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimLoop,
                  mArcResAcc, "mf15_arts22_cursor_roop.brlan");
    bindLayoutAnimTransform(mCursorLayout, &mCursorAnimOn,
                  mArcResAcc, "mf15_arts22_cursor_on.brlan");
    mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
    mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
    mCursorLayout->Animate(0);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow_l00", 1)->SetVisible(false);
    mCursorLayout->GetRootPane()->FindPaneByName("pic_arrow_r00", 1)->SetVisible(false);
    nw4r::math::VEC2 cursorScale(0.6f, 0.6f);
    mCursorLayout->GetRootPane()->SetScale(cursorScale);
    buildLayout(&mPickLayout, mArcResAcc,
                  "mf00_reg00_curs02.brlyt");
    bindLayoutAnimTransform(mPickLayout, &mPickAnimLoop,
                  mArcResAcc, "mf00_reg00_curs02_roop.brlan");
    bindLayoutAnimTransform(mPickLayout, &mPickAnimOn,
                  mArcResAcc, "mf00_reg00_curs02_on.brlan");
    mPickLayout->SetAnimationEnable(mPickAnimOn, 0);
    mPickLayout->SetAnimationEnable(mPickAnimLoop, 1);
    mPickLayout->Animate(0);
    mPickLayout->GetRootPane()->SetVisible(false);
    nw4r::math::VEC2 pickScale(0.6f, 0.6f);
    mPickLayout->GetRootPane()->SetScale(pickScale);
    refreshCursor();
}

void CArtsTable::release() {
    if (mCursorLayout != nullptr) {
        delete mCursorLayout;
        mCursorLayout = nullptr;
    }
    if (mPickLayout != nullptr) {
        delete mPickLayout;
        mPickLayout = nullptr;
    }
}

void CArtsTable::update() {
    if (mActive != 0) {
        switch (mCursorState) {
            case ARTS_CURSOR_LOOP: stepCursorLoop(); break;
            case ARTS_CURSOR_ON: stepCursorOn(); break;
        }
        switch (mPickState) {
            case ARTS_CURSOR_PICK_LOOP: stepPickLoop(); break;
            case ARTS_CURSOR_PICK_ON: stepPickOn(); break;
        }
        mCursorLayout->Animate(0);
        mPickLayout->Animate(0);
    }
}

void CArtsTable::draw(nw4r::lyt::DrawInfo* info) {
    if (mActive != 0 && mDrawCursor != 0) {
        drawLayout(mCursorLayout, info, 0, 1);
        drawLayout(mPickLayout, info, 0, 1);
    }
}

void CArtsTable::scrollUp() {
    mRow--;
    if (mRow < 0) {
        mRow = 0;
        mTopRow--;
        if (mTopRow < 0) {
            u8 count = mRowCount;
            if (count > 5) {
                mRow = 4;
                mTopRow = count - 5;
            } else {
                mTopRow = 0;
                mRow = count == 0 ? 0 : count - 1;
            }
        }
    }
        mpScrollBar->PlaceThumb(mTopRow);
    refreshCursor();
    renderRows();
}

void CArtsTable::scrollDown() {
        // One row on; behind the fifth row the page moves, and at the end of the list it starts again.
    u8 count = mRowCount;
    if (count >= 5) {
        mRow++;
        if (mRow >= 5) {
            mRow = 4;
            mTopRow++;
            if (mTopRow > count - 5) {
                mRow = 0;
                mTopRow = 0;
            }
        }
    } else {
        mRow++;
        if (mRow >= count) {
            mRow = 0;
            mTopRow = 0;
        }
    }
    mpScrollBar->PlaceThumb(mTopRow);
    refreshCursor();
    renderRows();
}

void CArtsTable::pageUp() {
    if (mRowCount >= 5) {
        mTopRow -= 5;
        if (mTopRow < 0) {
            mRow = mTopRow + 4;
            mTopRow = 0;
            if (mRow < 0) {
                mRow = 0;
            }
        }
    } else {
        mRow = 0;
        mTopRow = 0;
    }
    mpScrollBar->PlaceThumb(mTopRow);
    refreshCursor();
    renderRows();
}

void CArtsTable::pageDown() {
    u8 count = mRowCount;
    if (count >= 5) {
        mTopRow += 5;
        if (mTopRow > (count - 5)) {
            mRow = mTopRow - (count - 5);
            mTopRow = count - 5;
            if (mRow >= 5) mRow = 4;
        }
    } else {
        mRow = mRowCount - 1;
        mTopRow = 0;
        if (mRow < 0) mRow = 0;
    }
    mpScrollBar->PlaceThumb(mTopRow);
    refreshCursor();
    renderRows();
}

// The learned arts of a character.
void CArtsTable::fill(u8 pcId) {
    mTalentMode = false;
    mRow = 0;
    mTopRow = 0;
    mPcId = pcId;
    mRowCount = 0;
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(pcId);
    cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
    // First art and number of arts of each character.
    CArtsRange ranges[9] = {
        {0x00, 0}, {0x0b, 8}, {0x14, 16}, {0x25, 4}, {0x2d, 16}, {0x3f, 16}, {0x50, 16}, {0x67, 16}, {0x80, 16},
    };
    u32 set = entry->getWeaponType();
    CArtsRange* range = &ranges[pcId];
    // The arts of Shulk's second palette start at row 3.
    if (sArtsFirstPalette.own() == 0 && pcId == cf::CHARA_SHULK) {
        range->id = 3;
    }
    auto appendArtRow = [&](u8 artId) {
        if (mRowCount >= kMaxRows || artId == 0) {
            return;
        }
        for (u8 k = 0; k < mRowCount; k++) {
            if (mRows[k].mArtsId == artId) {
                return;
            }
        }
        u8 idx = BdatGetU8ByTableKey("pc_arts", "idx", artId);
        if (idx >= cf::enhanced_arts::kMaxArtsIdx || !table->isLearned(set, idx)) {
            return;
        }
        cf::CtrlObjectParamArtsState state = table->rows[set].arts[idx];
        if (state.mLevel == 0) {
            return;
        }
        u8 index = mRowCount++;
        CArtsTableRow* row = &mRows[index];
        row->mArtsId = artId;
        row->mIdx = idx;
        row->mLevel = state.mLevel;
        row->mIcon = BdatGetU16ByTableKey("pc_arts", "icon", artId);
        row->mIconBase = BdatGetU16ByTableKey("pc_arts", "icon_base", artId);
        row->mName = BdatGetStrByTableKey("pc_arts", "name", artId);
        const u32 flags = state.mFlags;
        row->mUnlocked7 = ((flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_7) >> 7) != 0;
        row->mUnlocked10 = ((flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_10) >> 6) != 0;
    };
    for (u8 i = 0; i < range->count; i++) {
        appendArtRow(static_cast<u8>(range->id + i));
    }
    if (monado::profiles::isEnhanced()) {
        const BdatHeader* base = CBdat::getBaseFP("pc_arts");
        BdatHeader* ext = CBdat::getInstance()->getFP("pc_arts");
        if (base != nullptr && ext != nullptr) {
            const u32 baseEnd = CBdat::getRowBase(base) + CBdat::getMaxRow(base);
            const u32 extEnd = CBdat::getRowBase(ext) + CBdat::getMaxRow(ext);
            const u8 targetPalette = getPalette();
            for (u32 id = baseEnd; id < extEnd && id <= 0xFFu; ++id) {
                if (BdatGetU8Direct(ext, "pc", id) != pcId) continue;
                const u8 artsType = BdatGetU8Direct(ext, "arts_type", id);
                const u16 flags = BdatGetU16Direct(ext, "flag", id);
                if (cf::enhanced_arts::classifyArtPalette(pcId, artsType, flags) != targetPalette) continue;
                appendArtRow(static_cast<u8>(id));
            }
        }
    }
    mpScrollBar->UpdateThumb(5, mRowCount);
    mpScrollBar->PlaceThumb(mTopRow);
    renderRows();
    refreshCursor();
}

// PC version: the learned/available talent arts of a character for swapping into palette[2][0].
void CArtsTable::fillTalent(u8 pcId) {
    mTalentMode = true;
    mRow = 0;
    mTopRow = 0;
    mPcId = pcId;
    mRowCount = 0;
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(pcId);
    cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
    u32 set = entry->getWeaponType();

    auto appendTalentRow = [&](u8 artId, bool requireLearned) {
        if (mRowCount >= kMaxRows || artId == 0) {
            return;
        }
        for (u8 k = 0; k < mRowCount; k++) {
            if (mRows[k].mArtsId == artId) {
                return;
            }
        }
        u8 idx = BdatGetU8ByTableKey("pc_arts", "idx", artId);
        u8 level = 1;
        u32 flags = 0;
        if (idx < cf::enhanced_arts::kMaxArtsIdx && table->isLearned(set, idx)) {
            cf::CtrlObjectParamArtsState state = table->rows[set].arts[idx];
            if (state.mLevel != 0) {
                level = state.mLevel;
                flags = state.mFlags;
            } else if (requireLearned) {
                return;
            }
        } else if (requireLearned) {
            return;
        }
        u8 index = mRowCount++;
        CArtsTableRow* row = &mRows[index];
        row->mArtsId = artId;
        row->mIdx = idx;
        row->mLevel = level;
        row->mIcon = BdatGetU16ByTableKey("pc_arts", "icon", artId);
        row->mIconBase = BdatGetU16ByTableKey("pc_arts", "icon_base", artId);
        row->mName = BdatGetStrByTableKey("pc_arts", "name", artId);
        row->mUnlocked7 = ((flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_7) >> 7) != 0;
        row->mUnlocked10 = ((flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_10) >> 6) != 0;
    };

    appendTalentRow(getDefaultTalentArtId(pcId), false);
    appendTalentRow(table->getPaletteArt(set, 2, 0), false);

    const BdatHeader* base = CBdat::getBaseFP("pc_arts");
    BdatHeader* ext = CBdat::getInstance()->getFP("pc_arts");
    if (base != nullptr && ext != nullptr) {
        const u32 baseEnd = CBdat::getRowBase(base) + CBdat::getMaxRow(base);
        const u32 extEnd = CBdat::getRowBase(ext) + CBdat::getMaxRow(ext);
        for (u32 id = baseEnd; id < extEnd && id <= 0xFFu; ++id) {
            if (BdatGetU8Direct(ext, "pc", id) != pcId) continue;
            if (BdatGetU8Direct(ext, "arts_type", id) != cf::enhanced_arts::kArtsTypeTalent) continue;
            appendTalentRow(static_cast<u8>(id), true);
        }
    }

    mpScrollBar->UpdateThumb(5, mRowCount);
    mpScrollBar->PlaceThumb(mTopRow);
    renderRows();
    refreshCursor();
}

u8 CArtsTable::getSelectedArts() {
    if (mRowCount != 0) {
        return mRows[mTopRow + mRow].mArtsId;
    }
    return 0;
}

u8 CArtsTable::getLevel(int arts) {
    if (mRowCount == 0) return 0;
    if (arts == -1) {
        return mRows[mTopRow + mRow].mLevel;
    }
    for (u8 i = 0; i < mRowCount; i++) {
        if (mRows[i].mArtsId == arts) {
            return mRows[i].mLevel;
        }
    }
    return 0;
}

// AP for the next level of an art; -1 is the art under the cursor.
u16 CArtsTable::getNeedAp(int arts) {
    u16 result = 0;
    if (mRowCount != 0) {
        if (arts == -1) {
            CArtsTableRow* row = &mRows[mTopRow + mRow];
            u16 base = BdatGetU16ByTableKey("grow_arts_base", "value", row->mLevel + 1);
            char column[0x20];
            sprintf(column, "idx_%02d", row->mIdx);
            u8 rate = BdatGetU8ByTableKey("grow_arts_rate", column, mPcId);
            s32 cost = base * rate;
            if (cost > 0) cost /= 100;
            result = cost;
        } else {
            for (u8 i = 0; i < mRowCount; i++) {
                CArtsTableRow* row = &mRows[i];
                if (arts == row->mArtsId) {
                    u16 base = BdatGetU16ByTableKey("grow_arts_base", "value", row->mLevel + 1);
                    char column[0x20];
                    sprintf(column, "idx_%02d", row->mIdx);
                    u8 rate = BdatGetU8ByTableKey("grow_arts_rate", column, mPcId);
                    s32 cost = base * rate;
                    if (cost > 0) cost /= 100;
                    result = cost;
                    break;
                }
            }
        }
    }
    return result;
}

// PC version: another player may have raised or unlocked an art of the same character. Returns whether they have.
bool CArtsTable::syncLevels() {
    if (!cf::fights::areSeparate()) return false;
    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
    const cf::CtrlObjectParamArtsState* states = entry->getArtsTable()->rows[entry->getWeaponType()].arts;
    bool isChanged = false;
    for (u8 i = 0; i < mRowCount; i++) {
        CArtsTableRow& row = mRows[i];
        const cf::CtrlObjectParamArtsState& state = states[row.mIdx];
        const u32 flags = state.mFlags;
        const bool isUnlocked7 = (flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_7) != 0;
        const bool isUnlocked10 = (flags & cf::CtrlObjectParamArtsState::UNLOCK_LEVEL_10) != 0;
        if (row.mLevel == state.mLevel && row.mUnlocked7 == isUnlocked7 && row.mUnlocked10 == isUnlocked10) continue;
        row.mLevel = state.mLevel;
        row.mUnlocked7 = isUnlocked7;
        row.mUnlocked10 = isUnlocked10;
        isChanged = true;
    }
    if (isChanged) renderRows();
    return isChanged;
}

// Raises an art by one level; -1 is the art under the cursor.
void CArtsTable::levelUp(int arts) {
    if (arts == -1) {
        cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
        entry->mParam.getArtsSet();
        cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
        u8 set = entry->getWeaponType();
        CArtsTableRow* row = &mRows[mTopRow + mRow];
        cf::CtrlObjectParamArtsState* state = &table->rows[set].arts[row->mIdx];
        state->mLevel += 1;
        row->mLevel = state->mLevel;
        table->checkLevelAwards();
        entry->copyParamToActor();
        renderRows();
        refreshCursor();
    } else {
        cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mPcId);
        entry->mParam.getArtsSet();
        cf::CtrlObjectParamArtsTable* table = entry->getArtsTable();
        int setIndex = entry->getWeaponType();
        u8 set = setIndex;
        CArtsTableRow* row = nullptr;
        for (u8 i = 0; i < mRowCount; i++) {
            CArtsTableRow* r = &mRows[i];
            if (arts == r->mArtsId) {
                row = r;
                break;
            }
        }
        cf::CtrlObjectParamArtsState* state = &table->rows[set].arts[row->mIdx];
        state->mLevel += 1;
        row->mLevel = state->mLevel;
        table->checkLevelAwards();
        entry->copyParamToActor();
        renderRows();
        refreshCursor();
    }
}

// The art is at level 4 or 7 and the levels above are not open yet.
bool CArtsTable::isLevelCapped(int arts) {
    if (arts == -1) {
        CArtsTableRow* row = &mRows[mTopRow + mRow];
        if (row->mLevel == 4) {
            if (row->mUnlocked7 == 0) return true;
        } else if (row->mLevel == 7) {
            if (row->mUnlocked10 == 0) return true;
        }
    } else {
        for (u8 i = 0; i < mRowCount; i++) {
            CArtsTableRow* row = &mRows[i];
            if (arts == row->mArtsId) {
                if (row->mLevel == 4) {
                    if (row->mUnlocked7 == 0) return true;
                } else if (row->mLevel == 7) {
                    if (row->mUnlocked10 == 0) return true;
                }
                break;
            }
        }
    }
    return false;
}

bool CArtsTable::isAtTop() {
    bool atEnd = false;
    if (mRow == 0 && mTopRow == 0) {
        atEnd = true;
    }
    return atEnd;
}

bool CArtsTable::isAtBottom() {
    if (mRowCount > 5) {
        bool atEnd = false;
        if (mRow == 4 && mTopRow == mRowCount - 5) {
            atEnd = true;
        }
        return atEnd;
    }
    // No scrolling: the last row is the last art.
    bool atEnd = false;
    u8 last = mRowCount == 0 ? 0 : mRowCount - 1;
    if (mRow == last && !mTopRow) {
        atEnd = true;
    }
    return atEnd;
}

void CArtsTable::cursorToFirst() {
    mRow = 0;
    mTopRow = 0;
    mpScrollBar->PlaceThumb(0);
    refreshCursor();
    renderRows();
}

// Puts the cursor on the last row.
void CArtsTable::cursorToLast() {
    if (mRowCount > 5) {
        mRow = 4;
        mTopRow = mRowCount - 5;
    } else {
        mRow = mRowCount == 0 ? 0 : mRowCount - 1;
        mTopRow = 0;
    }
    mpScrollBar->PlaceThumb(mTopRow);
    refreshCursor();
    renderRows();
}

void CArtsTable::togglePick() {
    if (mPicking) {
        mPicking = false;
        mCursorLayout->GetRootPane()->SetVisible(true);
        mPickLayout->GetRootPane()->SetVisible(false);
    } else {
        mPicking = true;
        mCursorLayout->GetRootPane()->SetVisible(false);
        mPickLayout->GetRootPane()->SetVisible(true);
    }
}

void CArtsTable::stepCursorLoop() {
    float duration = 1.0f;
    advanceAnimTransform(mCursorAnimLoop, duration);
    if (!mIdle) {
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 1);
        mCursorAnimOn->SetFrame(0.0f);
        mCursorState = ARTS_CURSOR_ON;
    }
}

void CArtsTable::stepCursorOn() {
    float duration = 1.0f;
    if (advanceAnimTransform(mCursorAnimOn, duration) != 0) {
        mCursorLayout->SetAnimationEnable(mCursorAnimOn, 0);
        mCursorLayout->SetAnimationEnable(mCursorAnimLoop, 1);
        mCursorAnimLoop->SetFrame(0.0f);
        mCursorLayout->GetRootPane()->SetVisible(false);
        mPickLayout->GetRootPane()->SetVisible(true);
        mCursorState = ARTS_CURSOR_PICK_LOOP;
        mIdle = true;
    }
}

void CArtsTable::stepPickLoop() {
    float duration = 1.0f;
    advanceAnimTransform(mPickAnimLoop, duration);
    if (!mIdle) {
        mPickLayout->SetAnimationEnable(mPickAnimLoop, 0);
        mPickLayout->SetAnimationEnable(mPickAnimOn, 1);
        mPickAnimOn->SetFrame(0.0f);
        mCursorState = ARTS_CURSOR_PICK_ON;
    }
}

void CArtsTable::stepPickOn() {
    float duration = 1.0f;
    if (advanceAnimTransform(mPickAnimOn, duration) != 0) {
        mPickLayout->SetAnimationEnable(mPickAnimOn, 0);
        mPickLayout->SetAnimationEnable(mPickAnimLoop, 1);
        mPickAnimLoop->SetFrame(0.0f);
        mCursorLayout->GetRootPane()->SetVisible(true);
        mPickLayout->GetRootPane()->SetVisible(false);
        mCursorState = ARTS_CURSOR_LOOP;
        mIdle = true;
    }
}

void CArtsTable::refreshCursor() {
    const char* names[5] = {
        "pic_arts09", "pic_arts10", "pic_arts11", "pic_arts12", "pic_arts13",
    };
    nw4r::lyt::Pane* pane =
        mpLayout->GetRootPane()->FindPaneByName(names[mRow], 1);
    nw4r::math::VEC3 pos = AccumPaneWorldPos(pane);
    pane = mpLayout->GetRootPane()->FindPaneByName("nul_proportion", 1);
    pos.x *= pane->GetScale().x;
    mCursorLayout->GetRootPane()->SetTranslate(pos);
    mPickLayout->GetRootPane()->SetTranslate(pos);
}

// Refreshes the five visible rows of the arts table. A row's panes are numbered
// from 9: the name and icon textures, the description, the mark of an art that is
// set in a slot, the cost of the next level and the two level gauges.
void CArtsTable::renderRows() {
    int no;
    for (u8 i = 0; i < 5; i++) {
        no = i + 9;
        char name[0x20];
        sprintf(name, "nul_inf%02d", no);
        nw4r::lyt::Pane* pane = mpLayout->GetRootPane()->FindPaneByName(name, 1);
        if (mTopRow + i >= mRowCount) {
            // Past the end of the table: hide the row.
            pane->SetVisible(false);
            continue;
        }
        pane->SetVisible(true);
        CArtsTableRow* row = &mRows[mTopRow + i];

        TPLPalette* icon = static_cast<TPLPalette*>(
            mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(row->mIcon), nullptr));
        if (icon != nullptr) {
            sprintf(name, "pic_icon%02d", no);
            PaneSetTexPaletteByName(mpLayout, name, icon);
        }
        TPLPalette* art = static_cast<TPLPalette*>(
            mArcResAcc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(row->mIconBase), nullptr));
        if (art != nullptr) {
            sprintf(name, "pic_arts%02d", no);
            PaneSetTexPaletteByName(mpLayout, name, art);
        }

        sprintf(name, "txt_name%02d", no);
        LayoutSetTextBoxFmtValue(mpLayout, name, row->mName, nullptr);

        sprintf(name, "pic_set%02d", no);
        nw4r::lyt::Pane* setMark = mpLayout->GetRootPane()->FindPaneByName(name, 1);
        if (setMark != nullptr) {
            setMark->SetVisible(false);
        }
        cf::CArtsSet* set = cf::CtrlObjectParamWork::getCharEntry(mPcId)->mParam.getArtsSet();
        if (mTalentMode) {
            if (row->mArtsId == getEffectiveTalentArtId(mPcId)) {
                if (setMark != nullptr) {
                    setMark->SetVisible(true);
                }
            }
        } else {
            for (u8 j = 0; j < 8; j++) {
                if (row->mArtsId == set->getArtsSlotRC(getPalette(), j)) {
                    if (setMark != nullptr) {
                        setMark->SetVisible(true);
                    }
                    break;
                }
            }
        }

        if (row->mLevel < 10) {
            u16 base = BdatGetU16ByTableKey("grow_arts_base", "value", row->mLevel + 1);
            sprintf(name, "idx_%02d", row->mIdx);
            u8 rate = BdatGetU8ByTableKey("grow_arts_rate", name, mPcId);
            int cost = base * rate;
            if (cost > 0) cost /= 100;
            sprintf(name, "txt_ap%02d", no);
            setLayoutTextBoxNumber(mpLayout, name, cost);
            char* unit = BdatGetStrByTableKey("MNU_battle", "name", 0x18);
            sprintf(name, "txt_pt%02d", no);
            LayoutSetTextBoxFmtValue(mpLayout, name, unit, nullptr);
        } else {
            sprintf(name, "txt_ap%02d", no);
            char* text = BdatGetStrByTableKey("MNU_battle", "name", 0x1E);
            LayoutSetTextBoxFmtValue(mpLayout, name, text, nullptr);
            text = BdatGetStrByTableKey("MNU_battle", "name", 0x18);
            sprintf(name, "txt_pt%02d", no);
            LayoutSetTextBoxFmtValue(mpLayout, name, text, nullptr);
        }

        // Level reached, then the level the row's flags allow.
        sprintf(name, "pic_on%02d", no);
        nw4r::lyt::Size size = mpLayout->GetRootPane()->FindPaneByName(name, 1)->GetSize();
        size.width = 18.0f * (row->mLevel - 1) + 18.0f;
        mpLayout->GetRootPane()->FindPaneByName(name, 1)->SetSize(size);
        sprintf(name, "pic_unlock%02d", no);
        size = mpLayout->GetRootPane()->FindPaneByName(name, 1)->GetSize();
        size.width = 72.0f;
        if (row->mUnlocked7 != 0) {
            size.width = 126.0f;
        }
        if (row->mUnlocked10 != 0) {
            size.width = 180.0f;
        }
        mpLayout->GetRootPane()->FindPaneByName(name, 1)->SetSize(size);
    }
}

CArtsList::CArtsList()
    : mArcFile(nullptr), mArcResAcc(nullptr), mpLayout(nullptr), mAnimIn(nullptr), mAnimInfoIn(nullptr),
      mLoaded(0), mState(ARTS_LIST_STATE_CLOSED), mReady(false), mIdle(true), mScrollBar(0),
      mArtsInfo(), mSysWin(0), mPcSelect(nullptr, nullptr), mSlots(nullptr, nullptr), mTable(nullptr, nullptr, nullptr),
      field_0x2A4(0), field_0x2A5(0), mNoArtsMessage(false) {
    mScrollBar = CScrollBar(4);
    mArtsInfo = CArtsInfo();
    mSysWin = CSysWin(CSysWin::SYS_WIN_KIND_CLOSE_SINGLE);

    sArtsFirstPalette.own() = 1;
}

CArtsList::~CArtsList() {}

void CArtsList::startLoad() {
    mtl::ALLOC_HANDLE handle = mtl::MemManager::getHandleMEM2();
    mArcFile = CDeviceFile::readFile(
        handle, "menu/jp/ArtsList.arc", this, 0, 0);
    mScrollBar.loadLayoutArc();
    mArtsInfo.LoadFiles();
    mSysWin.loadSystemArc();
}

void CArtsList::update() {
    if (mLoaded != 0 && mState != ARTS_LIST_STATE_CLOSED) {
        switch (mState) {
            case ARTS_LIST_STATE_IN: stepIn(); break;
            case ARTS_LIST_STATE_INFO_IN: stepInfoIn(); break;
            case ARTS_LIST_STATE_INFO_OUT: stepInfoOut(); break;
            case ARTS_LIST_STATE_OUT: stepOut(); break;
            case ARTS_LIST_STATE_LEVEL_UP: stepLevelUp(); break;
        }
        mpLayout->Animate(0);
        mScrollBar.UpdateDispatch();
        mArtsInfo.UpdateAnims();
        mSysWin.dispatchPhase();
        mPcSelect.syncParam(); // PC version
        mPcSelect.update();
        mSlots.update();
        mTable.update();
    }
}

// The cursors are hidden behind the message window and the level-up window.
void CArtsList::draw(nw4r::lyt::DrawInfo* info) {
    if (mLoaded == 0) return;
    if (mState == ARTS_LIST_STATE_CLOSED) return;
    drawLayout(mpLayout, info, 0, 1);
    mScrollBar.draw(info);
    u8 drawCursor = 0;
    if (!mSysWin.isOpened()) {
        if (mPcSelect.mCursorVisible == 0) {
            if (!mArtsInfo.IsLevelUpOpen()) {
                drawCursor = 1;
            }
        }
    }
    mSlots.mDrawCursor = drawCursor;
    mTable.mDrawCursor = drawCursor;
    if (mPcSelect.mCursorVisible != 0) {
        drawLayout(mPcSelect.mCursorLayout, info, 0, 1);
    }
    mSlots.draw(info);
    mTable.draw(info);
    mArtsInfo.Draw(info);
    mSysWin.drawLayout(info);
}

void CArtsList::teardown() {
    closeFileHandle(&mArcFile);
    mLoaded = 0;
    mPcSelect.release();
    mSlots.release();
    mTable.release();
    if (mpLayout != nullptr) {
        delete mpLayout;
        mpLayout = nullptr;
    }
    releaseArcResourceAccessor(mArcResAcc);
    mArcResAcc = nullptr;
    mMemRegion.deleteRegion();
    mScrollBar.Teardown();
    mArtsInfo.Cleanup();
    mSysWin.termLayout();
}

bool CArtsList::isReady() {
    if (!mScrollBar.isReady()) return false;
    if (!mArtsInfo.IsReady()) return false;
    if (mSysWin.isReady()) {
        return mReady;
    }
    return false;
}

bool CArtsList::isIdle() { return mIdle; }

bool CArtsList::isBusy() {
    if (mTable.mPicking) return true;
    if (mSlots.mPicking) return true;
    if (mArtsInfo.IsLevelUpOpen()) return true;
    if (mSysWin.isOpened()) return true;
    return mNoArtsMessage;
}

bool CArtsList::isWindowOpen() {
    if (mArtsInfo.IsLevelUpOpen()) return true;
    if (mSysWin.isOpened()) return true;
    return mNoArtsMessage;
}

bool CArtsList::isLevelUpOpen() { return mArtsInfo.IsLevelUpOpen(); }

void CArtsList::beginOpen() {
    if (mState != ARTS_LIST_STATE_CLOSED) return;
    if (mSysWin.isOpened()) return;
    mState = ARTS_LIST_STATE_IN;
    mIdle = false;
    mArtsInfo.Open();
    refreshArtsInfo();
}

void CArtsList::beginClose() {
    if (mState != ARTS_LIST_STATE_OPEN) return;
    if (mSysWin.isOpened()) return;
    mState = ARTS_LIST_STATE_INFO_OUT;
    mIdle = false;
    mSlots.setCursorVisible(0);
    mTable.mActive = 0;
    mTable.refreshCursor();
    mArtsInfo.Close();
    playUISound(6);
}

void CArtsList::cursorUp() {
    if (mSysWin.isOpened()) return;
    if (mTable.mPicking) return;
    if (mArtsInfo.IsLevelUpOpen()) {
        if (mArtsInfo.IsIdle()) {
            mArtsInfo.CursorPrev();
            playUISound(1);
        }
        return;
    }
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (mSlots.mPicking) {
        if (isTalentPick()) {
            if (!mTable.isAtTop()) {
                mTable.scrollUp();
                refreshArtsInfo();
            }
            playUISound(1);
            return;
        }
        if (mSlots.mCursorLayout->GetRootPane()->IsVisible()) {
            mSlots.setCursorVisible(0);
            mTable.cursorToLast();
            mTable.mActive = 1;
            mTable.refreshCursor();
            refreshArtsInfo();
        } else if (mTable.isAtTop()) {
            mTable.mActive = 0;
            mTable.refreshCursor();
            mSlots.setCursorVisible(1);
            refreshArtsInfo();
        } else {
            mTable.scrollUp();
            refreshArtsInfo();
        }
        playUISound(1);
        return;
    }
    if (mSlots.mActive != 0) {
        mSlots.setCursorVisible(0);
        mTable.cursorToLast();
        mTable.mActive = 1;
        mTable.refreshCursor();
        refreshArtsInfo();
    } else if (mTable.isAtTop()) {
        mTable.mActive = 0;
        mTable.refreshCursor();
        mSlots.setCursorVisible(1);
        refreshArtsInfo();
    } else {
        mTable.scrollUp();
        refreshArtsInfo();
    }
    playUISound(1);
}

void CArtsList::cursorDown() {
    if (mSysWin.isOpened()) return;
    if (mTable.mPicking) return;
    if (mArtsInfo.IsLevelUpOpen()) {
        if (mArtsInfo.IsIdle()) {
            mArtsInfo.CursorNext();
            playUISound(1);
        }
        return;
    }
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (mSlots.mPicking) {
        if (isTalentPick()) {
            if (!mTable.isAtBottom()) {
                mTable.scrollDown();
                refreshArtsInfo();
            }
            playUISound(1);
            return;
        }
        if (mSlots.mCursorLayout->GetRootPane()->IsVisible()) {
            mSlots.setCursorVisible(0);
            mTable.cursorToFirst();
            mTable.mActive = 1;
            mTable.refreshCursor();
            refreshArtsInfo();
        } else if (mTable.isAtBottom()) {
            mTable.mActive = 0;
            mTable.refreshCursor();
            mSlots.setCursorVisible(1);
            refreshArtsInfo();
        } else {
            mTable.scrollDown();
            refreshArtsInfo();
        }
        playUISound(1);
        return;
    }
    if (mSlots.mActive != 0) {
        mSlots.setCursorVisible(0);
        mTable.cursorToFirst();
        mTable.mActive = 1;
        mTable.refreshCursor();
        refreshArtsInfo();
    } else if (mTable.isAtBottom()) {
        mTable.mActive = 0;
        mTable.refreshCursor();
        mSlots.setCursorVisible(1);
        refreshArtsInfo();
    } else {
        mTable.scrollDown();
        refreshArtsInfo();
    }
    playUISound(1);
}

void CArtsList::cursorLeft() {
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (!mSlots.mIdle) return;
    if (mSysWin.isOpened()) return;
    if (mSlots.mPicking) {
        if (mSlots.mCursorLayout->GetRootPane()->IsVisible()) {
            mSlots.cursorUp(mSlots.mPicking);
            refreshArtsInfo();
        } else {
            mTable.pageUp();
            refreshArtsInfo();
        }
    } else if (mSlots.mActive != 0) {
        mSlots.cursorUp(mTable.mPicking);
        refreshArtsInfo();
    } else {
        mTable.pageUp();
        refreshArtsInfo();
    }
    playUISound(1);
}

void CArtsList::cursorRight() {
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (!mSlots.mIdle) return;
    if (mSysWin.isOpened()) return;
    if (mSlots.mPicking) {
        if (mSlots.mCursorLayout->GetRootPane()->IsVisible()) {
            mSlots.cursorDown(mSlots.mPicking);
            refreshArtsInfo();
        } else {
            mTable.pageDown();
            refreshArtsInfo();
        }
    } else if (mSlots.mActive != 0) {
        mSlots.cursorDown(mTable.mPicking);
        refreshArtsInfo();
    } else {
        mTable.pageDown();
        refreshArtsInfo();
    }
    playUISound(1);
}

// Closes the topmost thing that is open: message, level-up window, picked art.
void CArtsList::cancel() {
    if (mSysWin.isOpened()) {
        if (mSysWin.isIdle()) {
            mSysWin.close();
            mNoArtsMessage = false;
        }
        return;
    }
    if (mArtsInfo.IsLevelUpOpen()) {
        if (mArtsInfo.IsIdle()) {
            mArtsInfo.CancelLevelUp();
            mNoArtsMessage = false;
        }
        return;
    }
    if (mTable.mPicking) {
        mTable.togglePick();
        if (mTable.mActive != 0) {
            mTable.mActive = 0;
            mTable.refreshCursor();
        }
        playUISound(6);
        return;
    }
    if (mSlots.mPicking) {
        const bool wasTalentPick = isTalentPick();
        mSlots.togglePick();
        if (wasTalentPick) {
            mTable.mActive = 0;
            mTable.fill(mPcSelect.getPcId(mPcSelect.mIndex));
            mSlots.setCursorVisible(1);
            refreshArtsInfo();
        } else if (mTable.mActive != 0) {
            mSlots.setCursorVisible(0);
        }
        playUISound(6);
        return;
    }
    if (mNoArtsMessage) {
        if (!mSlots.mIdle) {
            return;
        }
        mSlots.dropPick();
        mTable.mActive = 1;
        mTable.refreshCursor();
        mNoArtsMessage = false;
        refreshArtsInfo();
    }
    playUISound(6);
}

// MNU_battle rows shown when an art cannot be raised (name-guess).
enum ArtsMessage {
    ARTS_MESSAGE_CAPPED_4 = 54, // the art is at level 4
    ARTS_MESSAGE_CAPPED_7 = 55, // the art is at level 7
    ARTS_MESSAGE_SECOND_PALETTE = 56, // an art of the second palette
};

// Text of a row of the MNU_battle table.
static inline char* getBattleText(u16 row) {
    return BdatGetStrByTableKey("MNU_battle", "name", row);
}

// PC version: a character who fights beside the menu keeps its arts. What is open is closed then. Without any art they can
// be set, because the menu does not close before.
bool CArtsList::isFixed() {
    if (!cf::fights::isCharacterInBattle(mPcSelect.getPcId(mPcSelect.mIndex)) || mSlots.isEmpty()) return false;
    if (mArtsInfo.IsLevelUpOpen() || isPicking()) cancel();
    playUISound(5);
    return true;
}

// Sets the picked art, or raises the level of the art under the cursor.
void CArtsList::confirm() {
    u32 needAp;
    if (mState != ARTS_LIST_STATE_OPEN) return;
    if (mSysWin.isOpened()) {
        if (mSysWin.isIdle()) {
            mSysWin.close();
            mNoArtsMessage = false;
            playUISound(3);
        }
        return;
    }
    if (isFixed()) return; // PC version
    mPcSelect.syncParam(); // PC version
    const bool isOutdated = mTable.syncLevels(); // PC version
    if (isOutdated) refreshArtsInfo();
    if (mArtsInfo.IsLevelUpOpen()) {
        if (mArtsInfo.IsIdle()) {
            const int arts = mSlots.mActive != 0 ? mSlots.getSelectedArts() : -1;
            if (mArtsInfo.IsCursorOnYes() && (isOutdated || mPcSelect.getAp() < mTable.getNeedAp(arts))) {
                playUISound(5); // PC version: another player has just raised it, or used up the points
                mArtsInfo.CancelLevelUp();
            } else if (mArtsInfo.IsCursorOnYes()) {
                if (mSlots.mActive != 0) {
                    mPcSelect.useAp(mTable.getNeedAp(mSlots.getSelectedArts()));
                    mTable.levelUp(mSlots.getSelectedArts());
                } else {
                    mPcSelect.useAp(mTable.getNeedAp(-1));
                    mTable.levelUp(-1);
                }
                playUISound(0x96);
                mArtsInfo.ApplyLevelUp();
            } else {
                playUISound(6);
                mArtsInfo.CancelLevelUp();
            }
            mNoArtsMessage = false;
            mIdle = false;
            mState = ARTS_LIST_STATE_LEVEL_UP;
        }
        return;
    }
    u32 tableArts;
    if (mTable.mPicking) {
        if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) return;
        mTable.togglePick();
        mTable.mActive = 0;
        mTable.refreshCursor();
        tableArts = mTable.getSelectedArts();
        u8 slotArts = mSlots.getSelectedArts();
        if (slotArts == tableArts) {
            playUISound(6);
            return;
        }
        mSlots.setArts(mTable.getSelectedArts());
        refreshArtsInfo();
        playUISound(0x15);
        return;
    }
    if (mSlots.mPicking) {
        if (isTalentPick()) {
            u8 chosen = mTable.getSelectedArts();
            u8 current = mSlots.getSelectedArts();
            const bool changed = chosen != 0 && chosen != current;
            if (changed) {
                mSlots.setArts(chosen);
            }
            mSlots.togglePick();
            mTable.mActive = 0;
            mTable.fill(mPcSelect.getPcId(mPcSelect.mIndex));
            mSlots.setCursorVisible(1);
            refreshArtsInfo();
            playUISound(changed ? 0x15 : 6);
            return;
        }
        if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) return;
        int same = 0;
        tableArts = mTable.getSelectedArts();
        u8 slotArts = mSlots.getSelectedArts();
        if (slotArts == tableArts &&
            !mSlots.mPickLayout->GetRootPane()->IsVisible()) {
            same = 1;
        }
        if (same == 0) {
            if (mTable.mActive != 0) {
                mSlots.setArts(mTable.getSelectedArts());
            } else {
                mSlots.setArts(-1);
            }
        }
        mSlots.togglePick();
        mTable.mActive = 0;
        mTable.refreshCursor();
        if (same == 0) {
            refreshArtsInfo();
            playUISound(0x15);
            return;
        }
        playUISound(6);
        return;
    }
    if (mNoArtsMessage) {
        if (!mSlots.mIdle) return;
        mSlots.mIdle = false;
        mTable.mActive = 1;
        mTable.refreshCursor();
        mNoArtsMessage = false;
        mSlots.setArts(mTable.getSelectedArts());
        refreshArtsInfo();
        playUISound(0x15);
        return;
    }
    if (mSlots.mActive != 0) {
        if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) {
            switchPalette();
            return;
        }
        u8 arts = mSlots.getSelectedArts();
        if (arts == 0) return;
        if (mTable.getLevel(arts) >= 10) {
            char* text = getBattleText(0x35);
            mSysWin.setTexts(text, nullptr);
            mSysWin.setButtonHelp(1);
            mSysWin.open();
        } else if (mTable.isLevelCapped(arts)) {
            ArtsMessage id;
            if (sArtsFirstPalette.own() == 0 &&
                mPcSelect.getPcId(mPcSelect.mIndex) == cf::CHARA_SHULK) {
                id = ARTS_MESSAGE_SECOND_PALETTE;
            } else {
                id = mTable.getLevel(arts) == 7 ? ARTS_MESSAGE_CAPPED_7 : ARTS_MESSAGE_CAPPED_4;
            }
            char* text = getBattleText(id);
            mSysWin.setTexts(text, nullptr);
            mSysWin.setButtonHelp(1);
            mSysWin.open();
        } else {
            needAp = mTable.getNeedAp(arts);
            if (mPcSelect.getAp() < needAp) {
                char* text = getBattleText(0x34);
                mSysWin.setTexts(text, nullptr);
                mSysWin.setButtonHelp(1);
                mSysWin.open();
            } else {
                mArtsInfo.OpenLevelUp();
            }
        }
        playUISound(3);
        return;
    }
    // The same for the art under the cursor of the table.
    if (mTable.getLevel(-1) >= 10) {
        char* text = getBattleText(0x35);
        mSysWin.setTexts(text, nullptr);
        mSysWin.setButtonHelp(1);
        mSysWin.open();
    } else if (mTable.isLevelCapped(-1)) {
        ArtsMessage id;
        if (sArtsFirstPalette.own() == 0 &&
            mPcSelect.getPcId(mPcSelect.mIndex) == cf::CHARA_SHULK) {
            id = ARTS_MESSAGE_SECOND_PALETTE;
        } else {
            id = mTable.getLevel(-1) == 7 ? ARTS_MESSAGE_CAPPED_7 : ARTS_MESSAGE_CAPPED_4;
        }
        char* text = getBattleText(id);
        mSysWin.setTexts(text, nullptr);
        mSysWin.setButtonHelp(1);
        mSysWin.open();
    } else {
        needAp = mTable.getNeedAp(-1);
        if (mPcSelect.getAp() < needAp) {
            char* text = getBattleText(0x34);
            mSysWin.setTexts(text, nullptr);
            mSysWin.setButtonHelp(1);
            mSysWin.open();
        } else {
            mArtsInfo.OpenLevelUp();
        }
    }
    playUISound(3);
}

void CArtsList::selectNextPc() {
    if (mNoArtsMessage) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (mState != ARTS_LIST_STATE_OPEN) return;
    if (!mPcSelect.mIdle) return;
    if (mTable.mPicking) return;
    if (mSlots.mPicking) return;
    mPcSelect.selectNext();
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    mSlots.syncSlots(pcId);
    pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    mTable.fill(pcId);
    refreshArtsInfo();
    playUISound(10);
}

void CArtsList::selectPrevPc() {
    if (mNoArtsMessage) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (mState != ARTS_LIST_STATE_OPEN) return;
    if (!mPcSelect.mIdle) return;
    if (mTable.mPicking) return;
    if (mSlots.mPicking) return;
    mPcSelect.selectPrev();
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    mSlots.syncSlots(pcId);
    pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    mTable.fill(pcId);
    refreshArtsInfo();
    playUISound(10);
}

// Shulk only: shows the arts of his other palette.
void CArtsList::switchPalette() {
    if (mNoArtsMessage) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (mTable.mPicking) return;
    if (mSlots.mPicking) return;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    if (pcId != cf::CHARA_SHULK) return;
    if (cf::CtrlObjectParamWork::getCharEntry(cf::CHARA_SHULK)->getWeaponType() != 0) return;
    if (mSlots.isEmpty()) {
        openNoArtsMessage();
        return;
    }
    sArtsFirstPalette.own() = (sArtsFirstPalette.own() ^ 1) != 0;
    mSlots.syncSlots(pcId);
    mTable.fill(pcId);
    refreshArtsInfo();
    playUISound(0xA);
}

// Empties the slot under the cursor.
void CArtsList::clearSlot() {
    if (mNoArtsMessage) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (isFixed()) return; // PC version
    if (mSlots.mActive == 0) return;
    if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) return;
    if (mTable.mPicking) return;
    if (mSlots.mPicking) return;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    if (!monado::profiles::isEnhanced() && pcId == cf::CHARA_SHULK && sArtsFirstPalette.own() == 0) return;
    if (mSlots.getSelectedArts() != 0) {
        playUISound(0x77);
    } else {
        playUISound(5);
    }
    mSlots.setArts(0);
    refreshArtsInfo();
}

void CArtsList::setPcCursorVisible(u8 val) { mPcSelect.mCursorVisible = val; }

bool CArtsList::isSlotsEmpty() { return mSlots.isEmpty(); }

void CArtsList::openNoArtsMessage() {
    if (mSysWin.isOpened()) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    char* text = BdatGetStrByTableKey("MNU_battle", "name", 0x3c);
    mSysWin.setTexts(text, nullptr);
    mSysWin.setButtonHelp(1);
    mSysWin.open();
    mNoArtsMessage = true;
}

void CArtsList::pick() {
    if (mSysWin.isOpened()) return;
    if (mArtsInfo.IsLevelUpOpen()) return;
    if (isFixed()) return; // PC version
    u32 tableArts;
    if (mSlots.mActive != 0 && !mTable.mPicking) {
        if (isTalentPick()) {
            u8 chosen = mTable.getSelectedArts();
            u8 current = mSlots.getSelectedArts();
            const bool changed = chosen != 0 && chosen != current;
            if (changed) {
                mSlots.setArts(chosen);
            }
            mSlots.togglePick();
            mTable.mActive = 0;
            mTable.fill(mPcSelect.getPcId(mPcSelect.mIndex));
            mSlots.setCursorVisible(1);
            refreshArtsInfo();
            playUISound(changed ? 0x15 : 6);
            return;
        }
        if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) {
            if (!monado::profiles::isEnhanced()) return;
            u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
            mTable.fillTalent(pcId);
            if (mTable.mRowCount <= 1) {
                mTable.fill(pcId);
                playUISound(5);
                return;
            }
            mSlots.togglePick();
            mSlots.setCursorVisible(0);
            mTable.cursorToFirst();
            mTable.mActive = 1;
            mTable.refreshCursor();
            refreshArtsInfo();
            playUISound(2);
            return;
        }
        if (mSlots.mPicking) {
            int same = 0;
            tableArts = mTable.getSelectedArts();
            u8 slotArts = mSlots.getSelectedArts();
            if (slotArts == tableArts) {
                if (!mSlots.mPickLayout->GetRootPane()->IsVisible()) {
                    same = 1;
                }
            }
            if (same == 0) {
                if (mTable.mActive != 0) {
                    mSlots.setArts(mTable.getSelectedArts());
                } else {
                    mSlots.setArts(-1);
                }
            }
            mSlots.togglePick();
            mTable.mActive = 0;
            mTable.refreshCursor();
            if (same == 0) {
                refreshArtsInfo();
                playUISound(0x15);
            } else {
                playUISound(6);
            }
            return;
        }
        mSlots.togglePick();
        playUISound(2);
        return;
    }
    if (mTable.mPicking) {
        if (mSlots.mSlot == CArtsSlots::SLOT_TALENT) return;
        mTable.togglePick();
        mTable.mActive = 0;
        mTable.refreshCursor();
        tableArts = mTable.getSelectedArts();
        u8 slotArts = mSlots.getSelectedArts();
        if (slotArts == tableArts) {
            playUISound(6);
            return;
        }
        mSlots.setArts(mTable.getSelectedArts());
        refreshArtsInfo();
        playUISound(0x15);
        return;
    }
    mTable.togglePick();
    mSlots.setCursorVisible(1);
    mSlots.leaveTalentSlot();
    refreshArtsInfo();
    playUISound(2);
}

bool CArtsList::isPicking() {
    if (mSlots.mPicking) {
        return true;
    }
    return mTable.mPicking;
}

bool CArtsList::canSwitchPalette() {
    if (mSlots.mActive == 0) return false;
    if ((int)(u8)mSlots.mSlot != CArtsSlots::SLOT_TALENT) return false;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    if (pcId != cf::CHARA_SHULK) return false;
    return cf::CtrlObjectParamWork::getCharEntry(pcId)->getWeaponType() == 0;
}

bool CArtsList::isSecondPalette() {
    bool ret = false;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    if (pcId == cf::CHARA_SHULK && sArtsFirstPalette.own() == 0) {
        ret = true;
    }
    return ret;
}

// Row of the key help that fits the cursor; the first of two rows is for a party of several.
u32 CArtsList::getKeyHelpId() {
    if (mSysWin.isOpened()) return 0;
    if (mArtsInfo.IsLevelUpOpen()) return 0;
    if (mPcSelect.mCursorVisible != 0) return 0x42;
    if (isPicking()) return 0x40;
    int more = getPartyCount() > 1;
    if (mSlots.mActive != 0) {
        if (mSlots.getSelectedArts() == 0) {
            u8 row = 0x49;
            if (more) row = 0x48;
            return row;
        }
        if ((int)(u8)mSlots.mSlot != CArtsSlots::SLOT_TALENT) {
            if (isSecondPalette() && !monado::profiles::isEnhanced()) {
                u8 row = 0x47;
                if (more) row = 0x46;
                return row;
            }
            u8 row = 0x41;
            if (more) row = 0x3F;
            return row;
        }
        if (canSwitchPalette()) {
            u8 row = 0x44;
            if (more) row = 0x43;
            return row;
        }
        u8 row = 0x00;
        if (more) row = 0x45;
        return row;
    }
    u8 row = 0x47;
    if (more) row = 0x46;
    return row;
}

void CArtsList::stepIn() {
    if (advanceAnimTransform(mAnimIn, 1.0f) == 0) return;
    mpLayout->SetAnimationEnable(mAnimIn, 0);
    mpLayout->SetAnimationEnable(mAnimInfoIn, 1);
    mState = ARTS_LIST_STATE_INFO_IN;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    mTable.fill(pcId);
    nw4r::math::VEC3 vec;
    vec.x = 276.0f;
    vec.y = 25.0f;
    vec.z = 0.0f;
    mScrollBar.setRootPaneTranslate(&vec);
    mScrollBar.requestScrollIn();
}

void CArtsList::stepInfoIn() {
    if (advanceAnimTransform(mAnimInfoIn, 1.0f) != 0) {
        mState = ARTS_LIST_STATE_OPEN;
        mIdle = true;
        mSlots.setCursorVisible(1);
        refreshArtsInfo();
    }
}

void CArtsList::stepInfoOut() {
    float duration = 1.0f;
    if (AnimRewindFrame(mAnimInfoIn, duration) != 0) {
        mpLayout->SetAnimationEnable(mAnimInfoIn, 0);
        mpLayout->SetAnimationEnable(mAnimIn, 1);
        mState = ARTS_LIST_STATE_OUT;
        mSlots.setCursorVisible(0);
        mScrollBar.requestScrollOut();
    }
}

void CArtsList::stepOut() {
    if (AnimRewindFrame(mAnimIn, 1.0f) != 0) {
        mIdle = true;
        mState = ARTS_LIST_STATE_CLOSED;
    }
}

void CArtsList::stepLevelUp() {
    if (mArtsInfo.IsIdle()) {
        mIdle = true;
        mState = ARTS_LIST_STATE_OPEN;
        refreshArtsInfo();
    }
}

void CArtsList::setReady() {
    if (mpLayout != nullptr) {
        mReady = true;
        mLoaded = 1;
    }
}

// Shows the art under the cursor in the description window.
void CArtsList::refreshArtsInfo() {
    u8 arts = 0;
    u8 level = 0;
    u16 needAp = 0;
    u8 pcId = mPcSelect.getPcId(mPcSelect.mIndex);
    if (mSlots.mActive != 0) {
        if (mSlots.mPicking) {
            if (mTable.mActive != 0) {
                arts = mTable.getSelectedArts();
                level = mTable.getLevel(-1);
                needAp = mTable.getNeedAp(-1);
            } else {
                arts = mSlots.getSelectedArts();
                level = mSlots.getSelectedLevel();
            }
        } else if (mNoArtsMessage) {
            arts = mTable.getSelectedArts();
            level = mTable.getLevel(-1);
            needAp = mTable.getNeedAp(-1);
        } else {
            arts = mSlots.getSelectedArts();
            level = mTable.getLevel(arts);
            needAp = mTable.getNeedAp(arts);
        }
    } else {
        arts = mTable.getSelectedArts();
        level = mTable.getLevel(-1);
        needAp = mTable.getNeedAp(-1);
    }
    mArtsInfo.SetCharId(pcId);
    mArtsInfo.SetArtsId(arts);
    mArtsInfo.SetLevel(level);
    mArtsInfo.SetNeedAp(needAp);
    mArtsInfo.Refresh();
    mTable.renderRows();
}

bool CArtsList::OnFileEvent(CEventFile* pEventFile) {
    if (mArcFile == pEventFile->mFileHandle) {
    mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x1a000,
                            "CArtsList", 0);
    CLayoutRegionScope regionGuard(&mMemRegion);
    u8* fileData = mArcFile->mData;
    mArcFile->mData = nullptr;
    mtl::MemManager::setMemInitFlag(false);
    mArcResAcc = CLibLayout::createArcResourceAccessor();
    mArcResAcc->Attach(fileData,
                       "arc");
    buildLayout(&mpLayout, mArcResAcc,
                  "mf15_arts30_set_box.brlyt");
    bindLayoutAnimTransform(mpLayout, &mAnimIn, mArcResAcc,
                  "mf15_arts30_set_box_in.brlan");
    bindLayoutAnimTransform(mpLayout, &mAnimInfoIn, mArcResAcc,
                  "mf15_arts30_set_box_info_in.brlan");
    nw4r::lyt::Pane* pane = mpLayout->GetRootPane();
    nw4r::ut::Font* font =
        CDeviceFont::getFontInfo(1)->getFont();
    ApplyFontToTxtPanes(pane, font);
    nw4r::ut::PackedFont* battleFont02 = CUICfManager::getBattleFont02();
    if (battleFont02 != nullptr) {
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap00", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap09", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap10", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap11", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap12", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_ap13", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt00", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt09", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt10", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt11", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt12", battleFont02);
        setLayoutTextBoxFont(mpLayout,
                                                "txt_pt13", battleFont02);
    }
    mpLayout->SetAnimationEnable(mAnimInfoIn, 0);
    mpLayout->SetAnimationEnable(mAnimIn, 1);
    mpLayout->Animate(0);
    mPcSelect = CArtsPcSelect(mpLayout, mArcResAcc);
    mPcSelect.load();
    mSlots = CArtsSlots(mpLayout, mArcResAcc);
    mSlots.load();
    mSlots.syncSlots(mPcSelect.getPcId(mPcSelect.mIndex));
    mTable = CArtsTable(mpLayout, mArcResAcc, &mScrollBar);
    mTable.load();
    setReady();
    mArcFile = nullptr;
    mMemRegion.validateHeap();
    return true;
    }
    return false;
}

