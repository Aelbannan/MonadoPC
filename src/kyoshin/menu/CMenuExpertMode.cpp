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
#include "kyoshin/cf/voice/CCharVoice.hpp"
#include "kyoshin/menu/MenuSnd.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monolib/core/CPadManager.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/device/CDeviceVI.hpp"
#include "monolib/math/Random.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"

#include <nw4r/ut.h>
#include <revolution/GX.h>
#include <revolution/tpl/TPL.h>

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace {

using namespace page_drawing;
using nw4r::ut::Color;

constexpr int kFadeStep = 32; // of the alpha, per frame
constexpr int kFlashFrames = 24; // after a change of the level
// Everybody's lines for a high tension, like "I'm really feeling it!" of Shulk. Those after a fight are about the fight.
constexpr int kCatchphrases[] = {0x5DD, 0x5DE};
constexpr int kPartySize = 9; // places of CtrlObjectParamSlots

// In the units of the layouts, with the origin in the middle and y downwards. What the game's own pages take up.
constexpr f32 kLeft = -336.0f, kTop = -152.0f, kWidth = 672.0f, kHeight = 308.0f;
constexpr f32 kGap = 14.0f;
constexpr f32 kMembersWidth = 222.0f;
constexpr f32 kRightX = kLeft + kMembersWidth + kGap;
constexpr f32 kRightWidth = kWidth - kMembersWidth - kGap;
constexpr f32 kTargetHeight = 142.0f;
constexpr f32 kStatsY = kTop + kTargetHeight + kGap;
constexpr f32 kStatsHeight = kHeight - kTargetHeight - kGap;
constexpr f32 kMemberHeight = 37.0f, kRowHeight = 26.0f;
constexpr f32 kHeaderHeight = 38.0f; // of a panel, with its tag
constexpr f32 kTextHeight = 18.0f;

constexpr Style kArrow = {0x3F475500, 0xD4DAE6FF, 0xFFFFFFFF, 0xFFFFFFFF}; // like the numbers between them
constexpr Style kCard = {0x00000000, 0x9A9690FF, 0xFFFFFFFF, 0xFFFFFFFF};
constexpr Style kIcon = {0x2A221800, 0xF0EEE4FF, 0xFFFFFFFF, 0xFFFFFFFF};
constexpr Style kDamage = {0x3F475500, 0xFFFFFFFF, 0xF4F4F2FF, 0x68789DFF}; // txt_hit of mf71_battle15_damege
constexpr Style kLevel = {0x20180C00, 0xFFFFFFFF, 0xFFFACBFF, 0xC89F38FF}; // txt_pc01value700 of mf02_pt00

// From the first color (0) to the second (1), both opaque
u32 mix(u32 from, u32 to, f32 part) {
    u32 color = 0xFF;
    for (const int shift : {8, 16, 24}) {
        const f32 a = static_cast<f32>((from >> shift) & 0xFF), b = static_cast<f32>((to >> shift) & 0xFF);
        color |= static_cast<u32>(a + (b - a) * part) << shift;
    }
    return color;
}

// As on the light panels of the other pages, like txt_value700 of mf02_box02_inf. It ends at `x`
void drawValue(u32 value, f32 x, f32 y, u32 color, u8 alpha) {
    const nw4r::ut::Font* font = CUICfManager::getBattleFont02();
    if (font == nullptr) {
        drawNumber(value, x, y, kTextHeight, inColor(color), alpha, Align::Right);
        return;
    }
    constexpr f32 kDigitWidth = 14.3f, kDigitHeight = 15.4f; // a bit larger than there, as the rows are higher
    wchar_t text[16];
    std::swprintf(text, 16, L"%u", static_cast<unsigned>(value));
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    writer.SetScale(kDigitWidth / static_cast<f32>(font->GetWidth()), kDigitHeight / static_cast<f32>(font->GetHeight()));
    writer.SetCharSpace(1.0f);
    writer.SetColorMapping(Color(0xFFFFFA00), Color(color));
    writer.SetTextColor(Color(255, 255, 255, alpha));
    writer.SetCursor(x - writer.CalcStringWidth(text, static_cast<int>(std::wcslen(text))), y + 1.5f - kDigitHeight * 0.5f); // level with the text beside it
    writer.SetupGX();
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    writer.Print(text);
}

// As on the cards of the party page: gold, with smaller letters close to the number (txt_pc01para700 and txt_pc01value700 of
// mf02_pt00). Its number ends at `x`
void drawLevel(int level, f32 x, f32 y, u8 alpha) {
    constexpr f32 kNumberScale = 0.76f, kLettersScale = 0.7f;
    const nw4r::ut::Font* font = CUICfManager::getBattleFont03();
    wchar_t number[16];
    if (font == nullptr) {
        std::swprintf(number, 16, L"LV%02d", level);
        drawText(number, x, y, kTextHeight, inColor(kText), alpha, Align::Right);
        return;
    }
    std::swprintf(number, 16, L"%02d", level);
    nw4r::ut::TextWriterBase<wchar_t> writer;
    writer.SetFont(*font);
    writer.SetColorMapping(Color(kLevel.black), Color(kLevel.white));
    writer.SetGradationMode(nw4r::ut::CharWriter::GRADMODE_V);
    writer.SetTextColor(fade(kLevel.top, alpha), fade(kLevel.bottom, alpha));
    writer.SetScale(kNumberScale, kNumberScale);
    writer.SetCharSpace(-kNumberScale);
    const f32 left = x - writer.CalcStringWidth(number, static_cast<int>(std::wcslen(number)));
    const f32 top = y - static_cast<f32>(font->GetHeight()) * kNumberScale * 0.5f;
    writer.SetupGX();
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    writer.SetCursor(left, top);
    writer.Print(number);
    writer.SetScale(kLettersScale, kLettersScale);
    writer.SetCharSpace(-kLettersScale);
    writer.SetCursor(left - 14.4f, top + 1.6f);
    writer.Print(L"LV");
}

void getName(int character, wchar_t (&name)[32]) {
    Utf8ToWcsCopyFix(cf::CtrlObjectParamWork::getCharEntry(character)->mParam.getObjectName(), name, 32);
}

} // namespace

ml::task_owner::PerOwner<CMenuExpertMode*> CMenuExpertMode::sInstance;

CMenuExpertMode::CMenuExpertMode(CScn* scene)
    : mScene(scene), mBgTex(0), mTitleAHelp(nullptr, 0), mPanel({kWidth, kHeight}, [this](u8 alpha) { drawPage(alpha); }), mLayout(mPanel) {}

CMenuExpertMode::~CMenuExpertMode() {}

void CMenuExpertMode::Init() {
    mPage.begin();

    mBgTex = CBgTex(0);
    if (mBgTex.load()) mBgTex.createLayout(); // another player has the picture already

    static char title[] = "Expert Mode";
    mTitleAHelp = CTitleAHelp(title, 0x66);
    mTitleAHelp.load();

    mArchives.load(this);

    mScene->addRenderCB(this, 0xd, 0);
}

bool CMenuExpertMode::OnFileEvent(CEventFile* event) { return mArchives.attach(event); }

TPLPalette* CMenuExpertMode::getFace(int character) {
    return mArchives.getPicture(MakeTplNameSysFile(BdatGetU16Direct(::cf::CfBdat::spBtlPcListFileData, "icon_type2", character)));
}

void CMenuExpertMode::Term() {
    CDeviceVI::waitForDrawDone();
    mScene->removeRenderCB(this);
    mBgTex.release();
    mTitleAHelp.teardown();
    mArchives.release();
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
        if (mArchives.isLoaded() && mBgTex.isLoaded() && mTitleAHelp.isInitialized()) {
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
    mFrame++;
    mFlash = std::max(mFlash - 1, 0);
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
    mFlash = 0;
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
    mStatsBefore = mCurrent.stats;
    mFlash = kFlashFrames;
    playUISound(3);
    sayCatchphrase();
}

// The character need not be on the field: each line is a file of its own. The next one cuts it off.
void CMenuExpertMode::sayCatchphrase() {
    SoundSlot* last = mVoiceSlot >= MenuSndManager::SLOT_SE_FIRST ? MenuSndManager::getSlot(mVoiceSlot) : nullptr;
    if (last != nullptr && last->live.isValid() && last->live.handle == mVoiceHandle) {
        last->fadeOut(0.0f, SoundSlot::FADE_ACTION_STOP);
    }
    mVoiceSlot = -1;

    const int count = static_cast<int>(std::size(kCatchphrases));
    mCatchphrase = mCatchphrase < 0 ? ml::math::mtRand(count) : (mCatchphrase + 1) % count;
    ml::FixStr<32> file;
    if (!formatVoiceFilePath(file, mCharacter, kCatchphrases[mCatchphrase])) return;
    mVoiceSlot = MenuSndManager::playSe(file.c_str(), 1, 0.0f); // no slot of effects if it does not play
    if (mVoiceSlot >= MenuSndManager::SLOT_SE_FIRST) {
        mVoiceHandle = MenuSndManager::getSlot(mVoiceSlot)->live.handle;
    }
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
        mFlash = 0;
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
        mFlash = 0;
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

// Beside the level that is chosen: to the left (-1) or to the right (1)
void CMenuExpertMode::drawArrow(f32 x, f32 y, int direction, bool isActive, u8 alpha) {
    constexpr f32 kArrowWidth = 20.0f, kArrowHeight = 26.0f;
    const Part part = direction < 0 ? Part{} : Part{1.0f, 0.0f, 0.0f, 1.0f};
    drawPicture(mPictures("mf00_cursor09.tpl"), x - kArrowWidth * 0.5f, y - kArrowHeight * 0.5f, kArrowWidth, kArrowHeight,
                static_cast<u8>(alpha * (isActive ? 1.0f : 0.3f)), kArrow, part);
}

// From the value now to the one at the chosen level, as in the box about an item
void CMenuExpertMode::drawChange(f32 x, f32 y, u8 alpha) {
    constexpr Style style = {kText & 0xFFFFFF00, kText, 0xFFFFFFFF, 0xFFFFFFFF};
    drawPicture(mPictures("mf00_com00_arw01.tpl"), x - 7.0f, y - 6.0f, 14.0f, 12.0f, alpha, style, {1.0f, 0.0f, 0.0f, 1.0f});
}

void CMenuExpertMode::drawPage(u8 alpha) {
    drawMembers(alpha);
    if (mCharacter != 0) {
        drawTarget(alpha);
        drawStats(alpha);
    }
}

// 1 right after a change of the level, then down to 0
f32 CMenuExpertMode::getFlash() const {
    const f32 left = static_cast<f32>(mFlash) / static_cast<f32>(kFlashFrames);
    return left * left;
}

void CMenuExpertMode::drawMembers(u8 alpha) {
    drawPanel(mPictures, kLeft, kTop, kMembersWidth, kHeight, alpha);
    drawTag(mPictures, L"Party", kLeft + 10.0f, kTop + 7.0f, 120.0f, alpha);
    f32 y = kTop + kHeaderHeight + 4.0f;
    for (int row = 0; row < 7; row += 2) {
        drawRect(kLeft, y + row * kMemberHeight, kMembersWidth, kMemberHeight, kBelt, alpha);
    }
    for (const Member& member : mMembers) {
        const f32 middle = y + kMemberHeight * 0.5f;
        if (member.character == mCharacter && mFlash > 0) {
            drawRect(kLeft, y, kMembersWidth, kMemberHeight, kFlash, static_cast<u8>(alpha * getFlash() * 0.6f));
        }
        const f32 faceHeight = kMemberHeight - 2.0f, faceWidth = faceHeight * 88.0f / 76.0f;
        drawPicture(member.face, kLeft + 22.0f, y + 1.0f, faceWidth, faceHeight, alpha);
        wchar_t name[32];
        getName(member.character, name);
        drawText(name, kLeft + 28.0f + faceWidth, middle, kTextHeight, inColor(kText), alpha);
        drawLevel(member.level, kLeft + kMembersWidth - 10.0f, middle, alpha);
        if (member.character == mCharacter) {
            drawCursor(mPictures, kLeft - 14.0f, middle, mFrame, alpha);
        }
        y += kMemberHeight;
    }
}

void CMenuExpertMode::drawTarget(u8 alpha) {
    drawPanel(mPictures, kRightX, kTop, kRightWidth, kTargetHeight, alpha);
    drawTag(mPictures, L"Target Level", kRightX + 10.0f, kTop + 7.0f, 150.0f, alpha);

    if (const int cap = cf::expert_mode::getLevelCap(); cap != 0) {
        wchar_t text[32];
        std::swprintf(text, 32, L"Next Boss: LV %d", cap);
        drawText(text, kRightX + kRightWidth - 16.0f, kTop + 20.0f, 16.0f, inColor(mTarget >= cap ? kWorse : kText), alpha, Align::Right);
    }

    const f32 middle = kRightX + kRightWidth * 0.5f, cardY = kTop + kHeaderHeight + 2.0f, numbers = cardY + 32.0f;
    for (int i = 0; i < 2; i++) { // half transparent, and the numbers need a dark ground
        drawStretched(mPictures("mf00_reg00_btn00.tpl"), middle - 150.0f, cardY, 300.0f, 64.0f, 12.0f, alpha, kCard);
    }
    const nw4r::ut::Font* font = CUICfManager::getBattleFont01();
    if (mFlash > 0 && mTarget == mShownLevel) { // a copy grows out of the number and fades
        const f32 flash = getFlash();
        drawNumber(mTarget, middle, numbers, 58.0f * (1.6f - 0.6f * std::sqrt(flash)), kDamage, static_cast<u8>(alpha * flash * 0.6f),
                   Align::Center, font);
    }
    drawNumber(mTarget, middle, numbers, 58.0f, kDamage, alpha, Align::Center, font);
    for (const int direction : {-1, 1}) {
        const bool isPossible = (direction < 0 ? mCanLower : mCanRaise) && mCanChange;
        drawArrow(middle + direction * 62.0f, numbers, direction, isPossible, alpha);
        const int level = mTarget + direction;
        if (level >= cf::expert_mode::getLowestLevel(mCharacter) && level <= monado::expert_mode::kMaxLevel) {
            drawNumber(level, middle + direction * 108.0f, numbers, 36.0f, kDamage,
                       static_cast<u8>(alpha * (isPossible ? 0.75f : 0.3f)), Align::Center, font);
        }
    }

    const f32 reserve = kTop + kTargetHeight - 20.0f;
    drawRect(middle - 150.0f, reserve + 11.0f, 300.0f, 2.0f, kLine, alpha);
    drawPicture(mPictures("mf00_com00_exp.tpl"), middle - 148.0f, reserve - 8.0f, 32.0f, 16.0f, alpha, kIcon);
    drawText(L"Reserve", middle - 110.0f, reserve, kTextHeight, inColor(kText), alpha);
    drawValue(mPreview.reserve, middle + 146.0f, reserve, kText, alpha);
}

void CMenuExpertMode::drawStats(u8 alpha) {
    drawPanel(mPictures, kRightX, kStatsY, kRightWidth, kStatsHeight, alpha);
    wchar_t name[32];
    getName(mCharacter, name);
    const f32 header = kStatsY + 20.0f, right = kRightX + kRightWidth - 16.0f;
    drawTag(mPictures, name, kRightX + 10.0f, kStatsY + 7.0f, 150.0f, alpha);
    if (mCanChange) {
        drawLevel(mShownLevel, right - (mTarget != mShownLevel ? 104.0f : 0.0f), header, alpha);
        if (mTarget != mShownLevel) {
            drawChange(right - 78.0f, header, alpha);
            drawLevel(mTarget, right, header, alpha);
        }
    } else {
        drawText(L"In battle or talking", right, header, 16.0f, inColor(kWorse), alpha, Align::Right);
    }

    // `former` is the value before the last change of the level
    const auto drawRow = [&](int row, const wchar_t* label, int former, int before, int after) {
        for (int* value : {&former, &before, &after}) {
            *value = std::max(*value, 0); // heavy armor can take more agility than there is
        }
        const f32 y = kStatsY + kHeaderHeight + row * kRowHeight, middle = y + kRowHeight * 0.5f;
        if (row % 2 == 0) {
            drawRect(kRightX, y, kRightWidth, kRowHeight, kBelt, alpha);
        }
        const bool isFlashing = mFlash > 0 && former != before;
        if (isFlashing) {
            drawRect(kRightX, y, kRightWidth, kRowHeight, kFlash, static_cast<u8>(alpha * getFlash() * 0.6f));
        }
        drawText(label, kRightX + 22.0f, middle, kTextHeight, inColor(kText), alpha);
        if (before != after) {
            drawValue(before, right - 104.0f, middle, kText, alpha);
            drawChange(right - 78.0f, middle, alpha);
        }
        u32 color = after > before ? kBetter : after < before ? kWorse : kText;
        if (isFlashing && before == after) {
            color = mix(kText, before > former ? kBetter : kWorse, getFlash());
        }
        drawValue(after, right, middle, color, alpha);
    };
    const cf::expert_mode::Stats& before = mCurrent.stats;
    const cf::expert_mode::Stats& after = mPreview.stats;
    drawRow(0, L"HP", mStatsBefore.hp, before.hp, after.hp);
    drawRow(1, L"Strength", mStatsBefore.strength, before.strength, after.strength);
    drawRow(2, L"Ether", mStatsBefore.ether, before.ether, after.ether);
    drawRow(3, L"Agility", mStatsBefore.agility, before.agility, after.agility);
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
