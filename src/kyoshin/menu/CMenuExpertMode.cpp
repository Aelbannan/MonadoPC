// See CMenuExpertMode.hpp.

#include "kyoshin/menu/CMenuExpertMode.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPadData.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/PartyChanges.hpp"
#include "kyoshin/menu/CMenuPTChangeNotice.hpp"
#include "monolib/core/CPadManager.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <nw4r/ut.h>
#include <revolution/gx.h>
#include <revolution/tpl/TPL.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace {

using nw4r::ut::Color;

constexpr int kFadeStep = 32; // of the alpha, per frame
constexpr int kPartySize = 9; // places of CtrlObjectParamSlots

// In the units of the layouts, with the origin in the middle and y downwards. What the game's own pages take up.
constexpr f32 kLeft = -336.0f, kTop = -150.0f, kWidth = 672.0f, kHeight = 304.0f;
constexpr f32 kMembersWidth = 212.0f;
constexpr f32 kMemberHeight = 40.0f;
constexpr f32 kGap = 12.0f;
constexpr f32 kRightX = kLeft + kGap * 2 + kMembersWidth;
constexpr f32 kRightWidth = kWidth - kMembersWidth - kGap * 3;
constexpr f32 kBarHeight = 24.0f;
constexpr f32 kTargetHeight = 122.0f;
constexpr f32 kRowHeight = 25.0f;

constexpr u32 kPaper = 0xCFCCC6E6, kStripe = 0xB9B6B0C8, kBox = 0xE4E1DAE0;
constexpr u32 kBar = 0x3B3733F0, kBarText = 0xF2EFE8FF, kText = 0x3A342CFF, kFaint = 0x3A342C70;
constexpr u32 kGreen = 0x3FB52AFF, kBetter = 0x237A18FF, kWorse = 0xB03020FF;

enum class Align { Left, Center, Right };

Color fade(u32 color, u8 alpha) { return nw4r::lyt::detail::MultipleAlpha(Color(color), alpha); }

void setupPlainColor() {
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetChanCtrl(GX_COLOR1A1, FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    GXSetNumTexGens(0);
    GXSetNumIndStages(0);
    GXSetNumTevStages(1);
    GXSetTevDirect(GX_TEVSTAGE0);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_SET);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetCullMode(GX_CULL_NONE);
}

void drawQuad(f32 x, f32 y, f32 width, f32 height, Color color, bool hasTexture) {
    const Color colors[nw4r::lyt::VERTEXCOLOR_MAX] = {color, color, color, color};
    nw4r::lyt::detail::TexCoord coord[1];
    coord[0][nw4r::lyt::VERTEXCOLOR_LT] = {0.0f, 0.0f};
    coord[0][nw4r::lyt::VERTEXCOLOR_RT] = {1.0f, 0.0f};
    coord[0][nw4r::lyt::VERTEXCOLOR_LB] = {0.0f, 1.0f};
    coord[0][nw4r::lyt::VERTEXCOLOR_RB] = {1.0f, 1.0f};
    nw4r::lyt::detail::SetVertexFormat(true, hasTexture ? 1 : 0);
    // The height is negative as y goes downwards here
    nw4r::lyt::detail::DrawQuad({x, y}, {width, -height}, hasTexture ? 1 : 0, coord, colors);
}

void drawRect(f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha) {
    setupPlainColor();
    drawQuad(x, y, width, height, fade(color, alpha), false);
}

void drawFrame(f32 x, f32 y, f32 width, f32 height, f32 line, u32 color, u8 alpha) {
    drawRect(x - line, y - line, width + 2 * line, line, color, alpha);
    drawRect(x - line, y + height, width + 2 * line, line, color, alpha);
    drawRect(x - line, y, line, height, color, alpha);
    drawRect(x + width, y, line, height, color, alpha);
}

void drawPicture(TPLPalette* palette, f32 x, f32 y, f32 width, f32 height, u32 color, u8 alpha) {
    if (palette == nullptr) {
        return;
    }
    setupPlainColor();
    const nw4r::lyt::TexMap map(palette, 0);
    GXTexObj texture;
    map.Get(&texture);
    if (nw4r::lyt::detail::IsCITexelFormat(map.GetTexelFormat())) {
        GXTlutObj colors;
        map.Get(&colors);
        GXLoadTlut(&colors, GX_TLUT0);
        GXInitTexObjTlut(&texture, GX_TLUT0);
    }
    GXLoadTexObj(&texture, GX_TEXMAP0);
    GXSetNumTexGens(1);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, FALSE, GX_PTIDENTITY);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    drawQuad(x, y, width, height, fade(color, alpha), true);
}

// Points to the left (-1) or to the right (1)
void drawArrow(f32 x, f32 y, f32 size, int direction, u32 color, u8 alpha) {
    setupPlainColor();
    nw4r::lyt::detail::SetVertexFormat(true, 0);
    const u32 value = static_cast<u32>(fade(color, alpha));
    GXBegin(GX_TRIANGLES, GX_VTXFMT0, 3);
    GXPosition2f32(x + direction * size, y);
    GXColor1u32(value);
    GXPosition2f32(x - direction * size * 0.7f, y - size);
    GXColor1u32(value);
    GXPosition2f32(x - direction * size * 0.7f, y + size);
    GXColor1u32(value);
    GXEnd();
}

// `y` is the middle of the line
void drawText(const wchar_t* text, f32 x, f32 y, f32 height, u32 color, u8 alpha, Align align = Align::Left) {
    const nw4r::ut::Font* font = CDeviceFont::getFontInfo(1)->getFont();
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    const f32 scale = height / static_cast<f32>(font->GetHeight());
    writer.SetScale(scale, scale);
    const f32 width = align == Align::Left ? 0.0f : writer.CalcStringWidth(text, static_cast<int>(std::wcslen(text)));
    writer.SetTextColor(fade(color, alpha));
    writer.SetCursor(align == Align::Left ? x : align == Align::Center ? x - width * 0.5f : x - width, y - height * 0.5f);
    writer.SetupGX();
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    writer.Print(text);
}

void drawNumber(u32 value, f32 x, f32 y, f32 height, u32 color, u8 alpha, Align align = Align::Left) {
    wchar_t text[16];
    std::swprintf(text, 16, L"%u", static_cast<unsigned>(value));
    drawText(text, x, y, height, color, alpha, align);
}

void drawBar(const wchar_t* text, f32 x, f32 y, f32 width, u8 alpha) {
    drawRect(x, y, width, kBarHeight, kBar, alpha);
    drawText(text, x + 10.0f, y + kBarHeight * 0.5f, 19.0f, kBarText, alpha);
}

void getName(int character, wchar_t (&name)[32]) {
    Utf8ToWcsCopyFix(cf::CtrlObjectParamWork::getCharEntry(character)->mParam.getObjectName(), name, 32);
}

} // namespace

ml::task_owner::PerOwner<CMenuExpertMode*> CMenuExpertMode::sInstance;

CMenuExpertMode::Panel::Panel(CMenuExpertMode& menu) : mMenu(menu) {
    mbUserAllocated = true; // the layout does not delete it
    SetLocationAdjust(true);
    SetSize({kWidth, kHeight});
}

void CMenuExpertMode::Panel::DrawSelf(const nw4r::lyt::DrawInfo& info) {
    nw4r::math::MTX34 mtx;
    if (info.IsMultipleViewMtxOnDraw()) {
        PSMTXConcat(info.GetViewMtx(), GetGlobalMtx(), mtx);
    } else {
        PSMTXCopy(GetGlobalMtx(), mtx);
    }
    // y downwards, as for text
    mtx._01 = -mtx._01;
    mtx._11 = -mtx._11;
    mtx._21 = -mtx._21;
    GXLoadPosMtxImm(mtx, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    mMenu.drawPage(GetGlbAlpha());
}

void CMenuExpertMode::PanelLayout::setSize(const nw4r::ut::Rect& rect) {
    mLayoutSize = {rect.right - rect.left, rect.top - rect.bottom};
}

CMenuExpertMode::CMenuExpertMode(CScn* scene)
    : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel(*this), mLayout(mPanel) {}

CMenuExpertMode::~CMenuExpertMode() {}

void CMenuExpertMode::Init() {
    mPage.begin();

    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout(); // another player has the picture already

    static char title[] = "Expert Mode";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();

    // Has the faces of the whole party
    mFaceFile = CDeviceFile::readFile(mtl::MemManager::getHandleMEM2(), sPtChangeNoticeArcPath, this, 0, 0);

    mScene->addRenderCB(this, 0xd, 0);
}

bool CMenuExpertMode::OnFileEvent(CEventFile* event) {
    if (mFaceFile == nullptr || event->mFileHandle != mFaceFile) {
        return false;
    }
    u8* data = mFaceFile->mData;
    mFaceFile->mData = nullptr;
    mFaceFile = nullptr;
    mFaces = CLibLayout::createArcResourceAccessor();
    mFaces->Attach(data, "arc");
    return true;
}

TPLPalette* CMenuExpertMode::getFace(int character) {
    const u16 row = BdatGetU16Direct(::cf::CfBdat::spBtlPcListFileData, "icon_type2", character);
    return static_cast<TPLPalette*>(
        mFaces->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, MakeTplNameSysFile(row), nullptr));
}

void CMenuExpertMode::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    closeFileHandle(&mFaceFile);
    releaseArcResourceAccessor(mFaces);
    mFaces = nullptr;
    sInstance = nullptr;
    mPage.end();
}

void CMenuExpertMode::Move() {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    const cf::player_menus::Scope scope;
    if (!mPage.update(mRemoveRequest)) return;

    // The button that closes the whole menu
    CPad* pad = cf::CfGameManager::getCurrentPad();
    const int closeButton = cf::CfGameManager::isClassicController(-1) ? PAD_INPUT_CLASSIC_X : PAD_INPUT_MINUS;
    if ((pad->mPressedButtonFlags >> closeButton) & 1) {
        if (CMainMenu* mainMenu = CMainMenu::getInstance()) {
            mainMenu->requestClose();
            playUISound(6);
        }
        mRemoveRequest = true;
        return;
    }

    switch (mState) {
    case STATE_LOADING:
        if (mFaces != nullptr && mBgTex.isLoaded() && mTitleAHelp.isInitialized()) {
            mLayout.setSize(mTitleAHelp.mLayout->GetLayoutRect());
            mTitleAHelp.beginOpen();
            mState = STATE_OPENING;
            playUISound(0x6d);
        }
        break;
    case STATE_OPENING:
        mAlpha = std::min(mAlpha + kFadeStep, 255);
        if (mTitleAHelp.isIdle() && mAlpha == 255) {
            mState = STATE_INPUT;
        }
        break;
    case STATE_INPUT:
        // What it is about can have changed since the last frame: in the other half the game goes on
        updateMembers();
        if (cf::expert_mode::isEnabled()) {
            handleInput();
        } else { // turned off in the settings meanwhile
            mTitleAHelp.beginClose();
            mState = STATE_CLOSING;
        }
        break;
    case STATE_CLOSING:
        mAlpha = std::max(mAlpha - kFadeStep, 0);
        if (mTitleAHelp.isIdle() && mAlpha == 0) {
            mRemoveRequest = true;
        }
        break;
    }
    if (mState != STATE_LOADING) {
        updateMembers();
        mTitleAHelp.layoutHelpRow(HELP_ROW_DECIDE, "Change Level");
    }
    mPanel.SetAlpha(static_cast<u8>(mAlpha));
    mBgTex.update();
    mTitleAHelp.updateHelp();
}

void CMenuExpertMode::handleInput() {
    cf::CfPadData* pad = cf::CfGameManager::getCfPadData();
    const u32 turbo = pad->mTurboPressButtonFlags;
    const u32 pressed = pad->mPad.mPressedButtonFlags;
    const bool isClassic = cf::CfGameManager::isClassicController(-1);
    const auto isPressed = [&](int classic, int core) { return ((pressed >> (isClassic ? classic : core)) & 1) != 0; };

    if (isPressed(PAD_INPUT_CLASSIC_A, PAD_INPUT_CORE_A)) {
        decide();
    } else if (isPressed(PAD_INPUT_CLASSIC_B, PAD_INPUT_CORE_B)) {
        mTitleAHelp.beginClose();
        playUISound(6);
        mState = STATE_CLOSING;
    } else if (turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) {
        select(-1);
    } else if (turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) {
        select(1);
    } else if (turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) {
        moveTarget(-1);
    } else if (turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) {
        moveTarget(1);
    }
}

// The next one in the list, which goes around
void CMenuExpertMode::select(int step) {
    const int count = static_cast<int>(mMembers.size());
    if (count < 2) {
        return;
    }
    int index = 0;
    while (index < count - 1 && mMembers[index].character != mCharacter) {
        index++;
    }
    const Member& member = mMembers[(index + step + count) % count];
    mCharacter = member.character;
    mTarget = mShownLevel = member.level;
    playUISound(1);
}

void CMenuExpertMode::moveTarget(int step) {
    if (step < 0 ? mCanLower : mCanRaise) {
        mTarget += step;
        playUISound(1);
    }
}

void CMenuExpertMode::decide() {
    if (mTarget == mShownLevel || !mCanChange || !cf::expert_mode::changeLevel(mCharacter, mTarget)) {
        playUISound(5);
        return;
    }
    mShownLevel = mTarget;
    playUISound(3);
}

void CMenuExpertMode::updateMembers() {
    mMembers.clear();
    const int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
    const int owner = cf::player_menus::getAsker();
    for (int i = 0; i < kPartySize; i++) {
        // Guests have the level that the story gives them
        const bool isShown = ids[i] >= cf::CHARA_SHULK && ids[i] <= cf::CHARA_FIORA_MECHON &&
                             cf::CtrlObjectParamWork::getCharEntry(ids[i])->mParam.mNamed != 1 &&
                             (owner == 0 || cf::party_changes::isOwnCharacter(ids[i]));
        if (isShown) {
            mMembers.push_back({ids[i], cf::expert_mode::getLevel(ids[i]), getFace(ids[i])});
        }
    }
    auto selected = std::find_if(mMembers.begin(), mMembers.end(),
                                 [&](const Member& member) { return member.character == mCharacter; });
    if (selected == mMembers.end()) {
        selected = mMembers.begin(); // somebody else is in their place
        mCharacter = mMembers.empty() ? 0 : selected->character;
        mShownLevel = 0;
    }
    if (mCharacter == 0) {
        mCanChange = mCanLower = mCanRaise = false;
        mTarget = mShownLevel = 0;
        return;
    }
    mCurrent = cf::expert_mode::getPreview(mCharacter, selected->level);
    mPreview = cf::expert_mode::getPreview(mCharacter, mTarget);
    if (selected->level != mShownLevel || !mPreview.isPossible) {
        mTarget = mShownLevel = selected->level; // another player or a fight has changed it
        mPreview = mCurrent;
    }
    mCanChange = cf::party_changes::canChangeLevel(mCharacter);
    mCanLower = cf::expert_mode::getPreview(mCharacter, mTarget - 1).isPossible;
    mCanRaise = cf::expert_mode::getPreview(mCharacter, mTarget + 1).isPossible;
}

void CMenuExpertMode::cbRenderBefore(CScn*) {
    if (CTaskGame::isExiting() || (gmPauseFlags & PAUSE_FLAG_EXITING)) return;
    if (!isMenuEnabled()) return;
    GXSetZMode(GX_FALSE, GX_NEVER, GX_FALSE);
    nw4r::lyt::DrawInfo drawInfo;
    SetWideLocAdjust(&drawInfo);
    cf::player_menus::Page::draw([&] { mBgTex.draw(&drawInfo); }, [&] {
        if (mState != STATE_LOADING) {
            drawLayout(&mLayout, &drawInfo, 0, 1);
        }
        mTitleAHelp.drawHelp(&drawInfo);
    });
}

void CMenuExpertMode::drawPage(u8 alpha) {
    drawRect(kLeft + 3.0f, kTop + 3.0f, kWidth, kHeight, 0x00000050, alpha);
    drawRect(kLeft, kTop, kWidth, kHeight, kPaper, alpha);
    drawMembers(alpha);
    if (mCharacter != 0) {
        drawTarget(alpha);
        drawStats(alpha);
    }
}

void CMenuExpertMode::drawMembers(u8 alpha) {
    const f32 x = kLeft + kGap;
    f32 y = kTop + kGap;
    for (const Member& member : mMembers) {
        const f32 height = kMemberHeight - 3.0f, middle = y + height * 0.5f;
        const bool isSelected = member.character == mCharacter;
        drawRect(x, y, kMembersWidth, height, isSelected ? kBox : kStripe, alpha);
        drawPicture(member.face, x + 2.0f, y + 1.0f, height - 2.0f, height - 2.0f, 0xFFFFFFFF, alpha);
        wchar_t name[32];
        getName(member.character, name);
        drawText(name, x + height + 8.0f, middle, 19.0f, kText, alpha);
        wchar_t level[16];
        std::swprintf(level, 16, L"Lv %d", member.level);
        drawText(level, x + kMembersWidth - 8.0f, middle, 18.0f, kText, alpha, Align::Right);
        if (isSelected) {
            drawFrame(x, y, kMembersWidth, height, 2.0f, kGreen, alpha);
        }
        y += kMemberHeight;
    }
}

void CMenuExpertMode::drawTarget(u8 alpha) {
    const f32 y = kTop + kGap, middle = kRightX + kRightWidth * 0.5f;
    drawRect(kRightX, y, kRightWidth, kTargetHeight, kBox, alpha);
    drawBar(L"Target Level", kRightX, y, kRightWidth, alpha);

    const f32 numbers = y + kBarHeight + 34.0f;
    drawNumber(mTarget, middle, numbers, 42.0f, kText, alpha, Align::Center);
    const auto drawSide = [&](int direction, bool isPossible) {
        const u32 color = isPossible && mCanChange ? kText : kFaint;
        drawArrow(middle + direction * 62.0f, numbers, 9.0f, direction, isPossible && mCanChange ? kGreen : kFaint, alpha);
        const int level = mTarget + direction;
        if (level >= cf::expert_mode::getLowestLevel(mCharacter) && level <= monado::expert_mode::kMaxLevel) {
            drawNumber(level, middle + direction * 105.0f, numbers, 28.0f, color, alpha, Align::Center);
        }
    };
    drawSide(-1, mCanLower);
    drawSide(1, mCanRaise);

    const f32 reserve = y + kTargetHeight - 20.0f;
    drawRect(middle - 150.0f, reserve - 13.0f, 300.0f, 26.0f, kBar, alpha);
    drawText(L"Reserve EXP", middle - 138.0f, reserve, 18.0f, kBarText, alpha);
    drawNumber(mPreview.reserve, middle + 138.0f, reserve, 20.0f, kBarText, alpha, Align::Right);
}

void CMenuExpertMode::drawStats(u8 alpha) {
    f32 y = kTop + kGap * 2 + kTargetHeight;
    wchar_t name[32], title[64];
    getName(mCharacter, name);
    std::swprintf(title, 64, L"%ls   Lv %d", name, mShownLevel);
    drawBar(title, kRightX, y, kRightWidth, alpha);
    y += kBarHeight;

    const auto drawRow = [&](int row, const wchar_t* label, u32 before, u32 after) {
        const f32 middle = y + (row + 0.5f) * kRowHeight;
        drawRect(kRightX, y + row * kRowHeight, kRightWidth, kRowHeight, row % 2 == 0 ? kBox : kStripe, alpha);
        drawText(label, kRightX + 10.0f, middle, 18.0f, kText, alpha);
        if (before != after) {
            drawNumber(before, kRightX + kRightWidth - 110.0f, middle, 18.0f, kText, alpha, Align::Right);
            drawArrow(kRightX + kRightWidth - 88.0f, middle, 5.0f, 1, kText, alpha);
        }
        drawNumber(after, kRightX + kRightWidth - 14.0f, middle, 18.0f,
                   after > before ? kBetter : after < before ? kWorse : kText, alpha, Align::Right);
    };
    const cf::expert_mode::Stats& before = mCurrent.stats;
    const cf::expert_mode::Stats& after = mPreview.stats;
    drawRow(0, L"HP", before.hp, after.hp);
    drawRow(1, L"Strength", before.strength, after.strength);
    drawRow(2, L"Ether", before.ether, after.ether);
    drawRow(3, L"Agility", before.agility, after.agility);
    if (!mCanChange) {
        drawText(L"Not possible while in battle or talking.", kRightX + 10.0f, y + 4.5f * kRowHeight, 16.0f, kWorse, alpha);
    }
}

CMenuExpertMode* CMenuExpertMode::create(CProcess* parent, CScn* scene) {
    const cf::player_menus::OwnerScope owner;
    if (sInstance != nullptr) {
        return nullptr;
    }
    CMenuExpertMode* menu = new (CWorkThreadSystem::getWorkMem()) CMenuExpertMode(scene);
    sInstance = menu;
    menu->setTaskOwner(ml::task_owner::get());
    menu->Regist(parent, false);
    return sInstance;
}

bool CMenuExpertMode::isCreated() { return sInstance != nullptr; }
