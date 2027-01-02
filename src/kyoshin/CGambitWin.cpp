#include "kyoshin/CGambitWin.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/LoadoutsApply.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/device/CDeviceFont.hpp"
#include "monolib/lib/CLibLayout.hpp"
#include "monolib/util/MemManager.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

using monado::gambits::Action;
using monado::gambits::ActionGroup;
using monado::gambits::Condition;
using monado::gambits::ConditionGroup;
using monado::gambits::Preset;
using monado::gambits::Rule;
using nw4r::math::VEC2;
using nw4r::math::VEC3;

// All places are in the units of the pane nul_proportion of the menus: about 405 to each side, 228 up and down.
struct CGambitWin::Look {
    u8 alpha = 255;
    GXColorS10 black = {0, 0, 0, 0};
    GXColorS10 white = {255, 255, 255, 255};
    u32 top = 0xffffffff; // corner colors
    u32 bottom = 0xffffffff;
};

struct CGambitWin::Icon {
    struct Layer {
        std::string texture;
        f32 size = 1.0f; // of the whole icon
        f32 aspect = 1.0f; // width by height
        f32 x = 0.0f; // from the middle of the icon, as a part of its size
        f32 y = 0.0f;
        f32 rotation = 0.0f;
        u32 color = 0; // instead of its own; 0 none
        bool isGlyph = false; // darker at its lower end, like the pictures of the arts
    };
    std::vector<Layer> layers; // from the lowest

    Icon& add(const char* texture, f32 size = 1.0f, f32 aspect = 1.0f, u32 color = 0) {
        Layer layer;
        layer.texture = texture;
        layer.size = size;
        layer.aspect = aspect;
        layer.color = color;
        layers.push_back(layer);
        return *this;
    }
    // An art as the battle palette shows it: a picture on a ball, whose stripe has the color of the kind of art
    Icon& addArt(const char* ball, const char* glyph, u32 color = 0) {
        add(ball);
        add(glyph, 1.0f, 1.0f, color);
        layers.back().isGlyph = color == 0;
        return *this;
    }
    Icon& turn(f32 degrees) {
        layers.back().rotation = degrees;
        return *this;
    }
    Icon& cross() { return add("mf00_icon00.tpl", 1.0f, 1.0f, 0xc8281eff); }
};

namespace {

constexpr int kFlashFrames = 20;
constexpr f32 kFadeStep = 1.0f / 8.0f;
constexpr f32 kScrollSpeed = 0.4f; // the part of the way that is left, each frame

const char* const kArchiveNames[] = {"menu/jp/ArtsList.arc", "menu/jp/ArtsInfo.arc"};

enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

// The grey pane with the list
constexpr f32 kPaneLeft = -360.0f;
constexpr f32 kPaneRight = 100.0f;
constexpr f32 kPaneMiddle = (kPaneLeft + kPaneRight) / 2.0f;
constexpr f32 kPaneY = -14.0f;
constexpr f32 kPaneTop = 131.5f;
constexpr f32 kPaneBottom = -161.0f;
constexpr f32 kPaneShadow = 23.0f; // how much wider the window is than what is seen of it
constexpr f32 kListTop = 92.0f;
constexpr int kTopRows = 2;
constexpr f32 kTopRowHeight = 20.5f; // of the loadout and the preset
constexpr f32 kHeaderHeight = 14.5f; // of the names of the columns
constexpr f32 kRuleHeight = 17.6f;
constexpr int kVisibleRules = 11;
constexpr f32 kRulesTop = kListTop - static_cast<f32>(kTopRows) * kTopRowHeight - kHeaderHeight;

// The columns of the list
constexpr f32 kRowLeft = kPaneLeft + 4.0f;
constexpr f32 kRuleRowRight = kPaneRight - 12.0f; // the bar is beside it
constexpr f32 kTopRowRight = kPaneRight - 4.0f;
constexpr f32 kBarX = kPaneRight - 6.0f;
constexpr f32 kBarWidth = 5.0f;
constexpr f32 kNumberRight = -316.0f;
constexpr f32 kSwitchLeft = -312.0f;
constexpr f32 kSwitchRight = -281.0f;
constexpr f32 kConditionLeft = -275.0f;
// The second condition is between the first one and the action: a small plus, or a plus and the icon of the condition
constexpr f32 kCondition2Right = -86.0f;
constexpr f32 kCondition2EmptyLeft = -106.0f;
constexpr f32 kCondition2Left = -121.0f;
constexpr f32 kConditionGap = 3.0f;
constexpr f32 kActionLeft = -82.0f;
constexpr f32 kActionRight = kRuleRowRight - 1.5f;
constexpr f32 kTopValueLeft = -210.0f;
constexpr f32 kTopValueRight = -34.0f;
constexpr f32 kArrowSpace = 16.0f; // at both ends of a value
constexpr f32 kIconSize = 15.5f;
constexpr f32 kIconSpace = 24.0f; // before the text of a condition or an action

// The picker
constexpr f32 kPickHeight = 17.6f;
constexpr f32 kPickTitleHeight = 20.0f;
constexpr f32 kPickMargin = 4.0f;
constexpr int kVisiblePicks = 12;
constexpr f32 kPickTextLeft = 30.0f; // from its left edge; the cursor is before it
constexpr f32 kPickBarSpace = 14.0f;

// The colored body
constexpr f32 kBodyLeft = 109.0f;
constexpr f32 kBodyRight = 368.0f;
constexpr f32 kBodyWidth = kBodyRight - kBodyLeft;
constexpr f32 kBodyMiddle = (kBodyLeft + kBodyRight) / 2.0f;
constexpr f32 kBodyBottom = -164.0f;
constexpr f32 kBodyTop = 100.0f;
constexpr f32 kBandY = 119.0f; // of the dark band over the body
constexpr f32 kFooterY = -147.0f;
constexpr f32 kTextLeft = kBodyLeft + 12.0f;
constexpr f32 kTextWidth = kBodyWidth - 24.0f;
constexpr f32 kTextScale = 0.78f;
constexpr f32 kPartLineHeight = 16.0f; // of the conditions and the action of a rule, of which three have to fit

constexpr u32 kTextLight = 0xfffffaff;
constexpr u32 kTextLightFaint = 0xfffffa90;
constexpr u32 kTextBrown = 0x483a21ff; // on the grey pane
constexpr u32 kTextBrownFaint = 0x483a2180;

const GXColorS10 kGrey = {141, 138, 134, 255}; // stripes and lines of the grey panes
const GXColorS10 kDark = {63, 61, 58, 255};    // bands and lines on dark or colored ground
const GXColorS10 kFocus = {168, 82, 8, 255};   // the value that left and right change, like the titles of the menus
const GXColorS10 kOn = {62, 128, 52, 255};
const GXColorS10 kOff = {132, 129, 125, 255};
const GXColorS10 kPaper = {204, 202, 198, 255}; // of the picker
const GXColorS10 kWhite = {255, 255, 255, 255};
const GXColorS10 kBlack = {0, 0, 0, 255};
constexpr u32 kTextGroup = 0x9a4a06ff; // the titles of the groups

constexpr int kArtSlots = 8;

const char* readOnlyMessage() {
    return cf::CfGameManager::isClassicController(-1) != 0
        ? "Default is read-only.\nPress X to edit in Loadout 1."
        : "Default is read-only.\nPress 1 to edit in Loadout 1.";
}

const char* describePreset(Preset preset) {
    switch (preset) {
    case Preset::CharacterDefault: return "Brings back the rules that this character has from the start.";
    case Preset::SmartShulk: return "Answers visions with Monado Arts, then attacks from behind and beside.";
    case Preset::DotMelia: return "Summons elementals, discharges them once three are ready and uses the burst.";
    case Preset::SupportHealer: return "Protects, heals and cures the party first, then weakens the enemy.";
    case Preset::TankAggro: return "Draws the enemy's attention, topples and dazes.";
    default: return "Empties all rules. With an empty loadout, the character falls back to the Vanilla AI.";
    }
}

const char* describeCondition(Condition condition) {
    switch (condition) {
    case Condition::Always: return "At any time.";
    case Condition::VisionAny: return "A vision shows an attack on the party.";
    case Condition::VisionTalent: return "A vision shows a talent art, and its target has no shield.";
    case Condition::VisionPhysical: return "A vision shows a physical art, and its target cannot evade it yet.";
    case Condition::VisionEther: return "A vision shows an ether art, and its target has no protection yet.";
    case Condition::VisionOnSelf: return "A vision shows an attack on this character soon.";
    case Condition::VisionUncountered: return "A vision shows an attack that nothing counters yet.";
    case Condition::AllyHpBelow50: return "Someone in the party has less than half HP.";
    case Condition::AllyHpBelow75: return "Someone in the party has less than 75% HP.";
    case Condition::AllyHpAbove60: return "Everyone in the party has at least 60% HP.";
    case Condition::SelfHpBelow50: return "This character has less than half HP.";
    case Condition::SelfHpBelow75: return "This character has less than 75% HP.";
    case Condition::SelfHpAbove50: return "This character has at least half HP.";
    case Condition::SelfHpAbove75: return "This character has at least 75% HP.";
    case Condition::MultipleAlliesLowHp: return "At least two allies nearby have less than 75% HP.";
    case Condition::EnemyIsMechon: return "The target is a Mechon.";
    case Condition::EnemyHasSpikeOrAura: return "The target has a spike or an aura.";
    case Condition::EnemyHasBuff: return "The target has a buff.";
    case Condition::EnemyHasBreak: return "The target has Break and can be toppled or crushed.";
    case Condition::EnemyHasTopple: return "The target is toppled or crushed.";
    case Condition::EnemyNotToppled: return "The target is not toppled or crushed.";
    case Condition::EnemyHpBelow25: return "The target has less than 25% HP.";
    case Condition::HasUntargetedEnemy: return "An enemy in the battle is not targeted by anyone.";
    case Condition::MultipleEnemies: return "At least two enemies are nearby.";
    case Condition::EnemyHasUnstoppable: return "The target has Unstoppable lockout.";
    case Condition::EnemyNotUnstoppable: return "The target does not have Unstoppable lockout.";
    case Condition::HoldingAggro: return "The target attacks this character.";
    case Condition::NotHoldingAggro: return "The target attacks someone else.";
    case Condition::BehindTarget: return "This character stands behind the target.";
    case Condition::BesideTarget: return "This character stands beside the target.";
    case Condition::TpFull: return "The talent gauge is full.";
    case Condition::TpAbove70: return "The talent gauge is at least 70% full.";
    case Condition::TpBelow50: return "The talent gauge is less than half full.";
    case Condition::ComboActive: return "The bonus of a combo is active.";
    case Condition::OrbsZeroOrOne: return "Fewer than two elementals are ready.";
    case Condition::OrbsTwo: return "Exactly two elementals are ready.";
    case Condition::OrbsTwoOrMore: return "Two or three elementals are ready.";
    case Condition::OrbsThree: return "Three elementals are ready.";
    case Condition::TopOrbIsDot: return "The next elemental to discharge is Earth, Ice or Flare.";
    case Condition::TopOrbIsAqua: return "The next elemental to discharge is Aqua.";
    case Condition::InElementalBurst: return "Elemental Burst is active.";
    default: return "";
    }
}

const char* describeAction(Action action, bool hasArt) {
    if (action >= Action::ArtSlot0 && action <= Action::ArtSlot7) {
        return hasArt ? "Skipped while the art cools down or is out of reach."
                      : "This slot of the battle palette is empty.";
    }
    if (action >= Action::MonadoShield && action <= Action::MonadoBuster) {
        return "Skipped until the Monado Art is learned and ready.";
    }
    switch (action) {
    case Action::None: return "Nothing chosen yet. The rule is skipped.";
    // For these the AI takes the first art of the palette that fits and is ready
    case Action::RoleHeal: return "The first art that is ready and heals the party.";
    case Action::RoleAoeHeal: return "The first art that is ready and heals several at once.";
    case Action::RoleCureDebuff: return "The first art that is ready and removes debuffs.";
    case Action::RoleBarrier: return "The first art that is ready and shields the party from damage.";
    case Action::RoleBreak: return "The first art that is ready and causes Break.";
    case Action::RoleTopple: return "The first art that is ready and topples.";
    case Action::RoleDaze: return "The first art that is ready and causes Daze.";
    case Action::RoleAggroUp: return "The first art that is ready and draws the enemy's attention.";
    case Action::RoleAggroDown: return "The first art that is ready and turns the enemy's attention away.";
    case Action::RoleDamageBuff: return "Shadow Eye, before a strong art from behind or beside.";
    case Action::RoleAura: return "The first aura that is ready.";
    case Action::RoleDebuff: return "The first art that is ready and weakens the enemy or damages it over time.";
    case Action::RoleBackArt: return "The first art that is ready and is stronger from behind.";
    case Action::RoleSideArt: return "The first art that is ready and is stronger from the side.";
    case Action::RoleComboStarter: return "The first art that is ready and begins a combo.";
    case Action::RoleComboFinisher: return "The first art that is ready and is stronger in a combo.";
    case Action::RoleBattleSoul: return "Turns HP into talent gauge.";
    case Action::RoleReflection: return "Reflects attacks on this character.";
    case Action::RoleSummonBuff: return "Summons Bolt if it is ready, else another elemental.";
    case Action::RoleSummonDot: return "Summons Earth, Ice or Flare if one is ready, else another elemental.";
    case Action::RoleMindBlast: return "Mind Blast, against auras and spikes.";
    case Action::RoleBurstArt: return "Burst End, unless the defense of the target is already lowered.";
    case Action::RolePowerEffect: return "Power Effect, if it is ready.";
    case Action::RoleSleepUntargeted: return "Puts an enemy to sleep that nobody targets.";
    case Action::RoleBind: return "The first art that is ready and binds the enemy.";
    case Action::RoleAoeAttack: return "The first attack that is ready and hits several enemies.";
    case Action::RoleAttackArt: return "The first attack that is ready.";
    case Action::TalentArt: return "Skipped until it can be used.";
    case Action::HoldMonado:
        return "Saves the talent gauge: no Monado Art of a lower rule is used while this fits.";
    case Action::MoveBehind: return "Goes behind the target, unless it attacks this character.";
    case Action::MoveBeside: return "Goes to the target's side, unless it attacks this character.";
    default: return "";
    }
}

// Some presets are for one character: Monado Arts and elementals mean nothing to the others.
bool isPresetValid(u16 charId, Preset preset) {
    for (const Rule& rule : monado::gambits::makePreset(preset, charId).rules) {
        if (!monado::gambits::isConditionValidForChar(charId, rule.condition) ||
            !monado::gambits::isConditionValidForChar(charId, rule.condition2) ||
            !monado::gambits::isActionValidForChar(charId, rule.action)) {
            return false;
        }
    }
    return true;
}

Preset getNextPreset(u16 charId, Preset preset, int delta) {
    constexpr int count = static_cast<int>(Preset::Count);
    int index = static_cast<int>(preset);
    do { // the default and Clear All are for everyone
        index = (index + delta + count) % count;
    } while (!isPresetValid(charId, static_cast<Preset>(index)));
    return static_cast<Preset>(index);
}

const char* const kTopNames[kTopRows] = {"Loadout", "Load Preset"};

std::string getLoadoutText(int slot) {
    return monado::gambits::isReadOnlySlot(slot) ? "Default (Read-Only)" : "Loadout " + std::to_string(slot);
}

int countRules(const monado::gambits::CharacterConfig& config) {
    return static_cast<int>(
        std::count_if(config.rules.begin(), config.rules.end(), [](const Rule& rule) { return rule.enabled; }));
}

std::string getCountText(int count) { return std::to_string(count) + (count == 1 ? " Rule" : " Rules"); }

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

const nw4r::lyt::Size kFontSize(18.0f, 19.0f);

f32 measure(const wchar_t* text, size_t length) {
    nw4r::ut::WideTextWriter writer;
    writer.SetFont(*CDeviceFont::getFontInfo(1)->getFont());
    writer.SetFontSize(kFontSize.width, kFontSize.height);
    return writer.CalcStringWidth(text, static_cast<int>(length)) + 2.0f;
}

} // namespace

CGambitWin::CGambitWin()
    : mFiles(),
      mArcs(),
      mArcDone(),
      mStartingArc(-1),
      mBgTex(0),
      mBgUsed(false),
      mFrameLayout(nullptr),
      mPaneLayout(nullptr),
      mContentParent(nullptr),
      mFilledList(nullptr),
      mFilledLine(0),
      mCur(nullptr),
      mState(STATE_CLOSED),
      mLoaded(false),
      mRegionCreated(false),
      mCharId(1),
      mPreset(Preset::CharacterDefault),
      mRow(ROW_LOADOUT),
      mColumn(COLUMN_CONDITION),
      mPicker(PICKER_NONE),
      mPick(0),
      mFlashFrames(0),
      mFade(0.0f) {
    mRules.topY = kRulesTop;
    mRules.lineHeight = kRuleHeight;
    mRules.visible = kVisibleRules;
    mRules.count = monado::gambits::kMaxRules;
    mPicks.lineHeight = kPickHeight;
}

CGambitWin::~CGambitWin() {}

// --- lists that scroll ---

int CGambitWin::ScrollList::getFirst() const {
    return std::max(std::min(static_cast<int>(pos), target), 0);
}

int CGambitWin::ScrollList::getLast() const {
    return std::min(std::max(static_cast<int>(std::ceil(pos)), target) + visible, count) - 1;
}

void CGambitWin::ScrollList::show(int line) {
    target = std::min(target, line);
    target = std::max(target, line - visible + 1);
    target = std::clamp(target, 0, std::max(count - visible, 0));
    // From one end to the other, most of the way is skipped: all lines that pass by need memory at the same time.
    pos = std::clamp(pos, static_cast<f32>(target - visible), static_cast<f32>(target + visible));
}

// Returns whether the lines have moved.
bool CGambitWin::ScrollList::step() {
    const f32 rest = static_cast<f32>(target) - pos;
    if (rest == 0.0f) {
        return false;
    }
    pos = std::fabs(rest) < 0.02f ? static_cast<f32>(target) : pos + rest * kScrollSpeed;
    return true;
}

void CGambitWin::ScrollList::place() {
    for (const MovingPane& moving : panes) {
        const VEC3 old = moving.pane->GetTranslate();
        if (moving.line < 0) {
            moving.pane->SetTranslate(VEC3(old.x, moving.y - pos * thumbStep, 0.0f));
            continue;
        }
        moving.pane->SetTranslate(VEC3(old.x, moving.y + pos * lineHeight, 0.0f));
        const f32 line = static_cast<f32>(moving.line);
        const f32 outside = std::max({pos - line, line - (pos + static_cast<f32>(visible - 1)), 0.0f});
        moving.pane->SetAlpha(static_cast<u8>(static_cast<f32>(moving.alpha) * std::max(1.0f - 2.0f * outside, 0.0f)));
    }
}

void CGambitWin::applyHelpBar(CTitleAHelp& help) const {
    const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
    // Rows of MNU_kyeassign, for their pictures
    constexpr u16 kHelpC = 50, kHelpA = 51, kHelp2 = 56, kHelpLR = 57, kHelpZ = 57, kHelpB = 108, kHelp1 = 126;

    // The directions left and right of the D-pad, which only the rows for the Wii Remote have
    static char leftRight[32];
    std::snprintf(leftRight, sizeof(leftRight), "%s", MakeTplNameSysFile(BdatGetU16ByTableKey("MNU_kyeassign", "fileID_1", 149)));

    CTitleAHelp::CustomHelpItem items[6];
    int count = 0; // from right to left
    if (mPicker != PICKER_NONE) {
        items[count++] = {kHelpA, "Choose"};
        if (mPicker != PICKER_LOADOUT) {
            if (classic) {
                items[count++] = {kHelpLR, "Section"};
            } else {
                items[count++] = {kHelpZ, "Next Section"};
            }
        }
        items[count++] = {kHelpB, "Back"};
        help.setCustomHelp(items, count);
        help.layoutHelpRow(0);
        return;
    }
    if (!isRuleRow()) {
        if (mRow == ROW_LOADOUT) {
            items[count++] = {kHelpA, "All Loadouts"};
        } else if (!isReadOnly()) {
            items[count++] = {kHelpA, mPreset == Preset::CharacterDefault ? "Reset" : "Load"};
        } else if (classic) {
            items[count++] = {0, "Use Loadout 1", "mf00_com00_btn32.tpl"}; // X
        } else {
            items[count++] = {kHelp1, "Use Loadout 1"};
        }
        items[count++] = {0, "Select", leftRight};
    } else if (isReadOnly()) {
        if (classic) {
            items[count++] = {0, "Use Loadout 1", "mf00_com00_btn32.tpl"}; // X
        } else {
            items[count++] = {kHelp1, "Use Loadout 1"};
        }
        items[count++] = {0, "Column", leftRight};
    } else {
        items[count++] = {kHelpA, "Change"};
        if (classic) {
            items[count++] = {0, "Column", leftRight};
            items[count++] = {0, "On/Off", "mf00_com00_btn33.tpl"}; // Y
            items[count++] = {0, "Clear", "mf00_com00_btn32.tpl"};  // X
            items[count++] = {kHelpLR, "Order"};
        } else {
            items[count++] = {kHelp2, "On/Off"};
            items[count++] = {kHelp1, "Clear"};
            items[count++] = {kHelpZ, "Lower"};
            items[count++] = {kHelpC, "Raise"};
        }
    }
    items[count++] = {kHelpB, "Close"};
    help.setCustomHelp(items, count);
    help.layoutHelpRow(0);
}

// --- loading ---

void CGambitWin::load() {
    if (mRegionCreated) {
        return;
    }
    mMemRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x50000, "CGambitWin", 0);
    mContentRegion.createRegion(mtl::MemManager::getHandleMEM2(), 0x90000, "CGambitWinContent", 0);
    mRegionCreated = true;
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
    if (!mLoaded && mArcDone[ARC_FRAME] && mArcDone[ARC_PANE]) {
        buildLayouts();
    }
}

bool CGambitWin::OnFileEvent(CEventFile* pEventFile) {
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
        OSReport("CGambitWin: cannot load %s\n", kArchiveNames[index]);
    }
    mFiles[index] = nullptr;
    mArcDone[index] = true;
    // During load, that goes on when all have been started
    if (mStartingArc < 0 && !mLoaded && mArcDone[ARC_FRAME] && mArcDone[ARC_PANE]) {
        buildLayouts();
    }
    return true;
}

void CGambitWin::buildLayouts() {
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
    mMemRegion.validateHeap();
    mLoaded = true;
}

void CGambitWin::setupFrame() {
    hide(mFrameLayout, "nul_artsinf");
    hide(mFrameLayout, "pic_pcbs01"); // the neighbours of the character
    hide(mFrameLayout, "pic_pcbs02");

    // The body is narrower than in the Arts menu and has another height.
    const f32 height = kBodyTop - kBodyBottom;
    if (nw4r::lyt::Pane* body = find(mFrameLayout, "nul_bxbcw")) {
        body->SetTranslate(VEC3(kBodyLeft, kBodyTop, 0.0f));
    }
    for (const char* name : {"pic_bxbcw02", "pic_bxbcw03", "pic_bxbcw06"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetTranslate(VEC3(kBodyWidth - 16.0f, pane->GetTranslate().y, 0.0f));
        }
    }
    for (const char* name : {"pic_bxbcw07", "pic_bxbcw08", "pic_bxbcw09"}) {
        if (nw4r::lyt::Pane* pane = find(mFrameLayout, name)) {
            pane->SetSize(nw4r::lyt::Size(kBodyWidth - 32.0f, pane->GetSize().height));
        }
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
    const GXColorS10 black = {107, 86, 49, 0}; // the sand color of the Arts menu
    const GXColorS10 white = {242, 223, 171, 255};
    for (int i = 1; i <= 9; ++i) {
        char name[16];
        std::snprintf(name, sizeof(name), "pic_bxbcw%02d", i);
        PaneSetTevColorsByName(mFrameLayout, name, &black, &white);
    }
    passAlphaOn(mFrameLayout->GetRootPane());
}

void CGambitWin::setupPane() {
    ApplyFontToTxtPanes(mPaneLayout->GetRootPane(), CDeviceFont::getFontInfo(1)->getFont());
    mContentParent = find(mPaneLayout, "nul_proportion");
    keepOnly(mContentParent, {"nul_inf"});
    keepOnly(find(mPaneLayout, "nul_inf"), {"nul_pos"});
    nw4r::lyt::Pane* place = find(mPaneLayout, "nul_pos");
    keepOnly(place, {"win_01"}); // the name of the character has a plate of its own
    if (place != nullptr) {
        place->SetTranslate(VEC3(kPaneMiddle, kPaneY, 0.0f));
    }
    if (nw4r::lyt::Pane* window = find(mPaneLayout, "win_01")) {
        window->SetSize(nw4r::lyt::Size(kPaneRight - kPaneLeft + kPaneShadow, window->GetSize().height));
    }
    passAlphaOn(mPaneLayout->GetRootPane());
}

void CGambitWin::teardown() {
    for (CFileHandle*& file : mFiles) {
        closeFileHandle(&file);
    }
    mLoaded = false;
    mState = STATE_CLOSED;
    mFade = 0.0f;
    mFlashFrames = 0;
    mPicker = PICKER_NONE;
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

void CGambitWin::open(u16 charId) {
    if (!mLoaded || mState != STATE_CLOSED) {
        return;
    }
    if (!mBgUsed) { // only now: the menu has loaded the picture that both use
        mBgUsed = true;
        if (mBgTex.load()) mBgTex.createLayout();
    }
    mCharId = charId;
    mCfg = monado::gambits::getCharacter(charId);
    mPreset = Preset::CharacterDefault;
    mRow = ROW_LOADOUT;
    mColumn = COLUMN_CONDITION;
    mPicker = PICKER_NONE;
    mFlashFrames = 0;
    mRules.target = 0;
    mRules.jump();
    mMessage.clear();
    readArts();

    PaneSetTexPaletteByName(mFrameLayout, "pic_face00",
                            findTexture(MakeTplNameSysFile(cf::loadouts::getPortraitIconId(charId))));

    refresh();
    mCur.SetVisible(0);
    mFade = 0.0f;
    mState = STATE_IN;
    applyFade();
    playUISound(0xD);
}

void CGambitWin::commit() {
    if (isOpen()) {
        monado::gambits::setCharacter(mCharId, mCfg);
    }
}

void CGambitWin::close() {
    if (mState != STATE_OPEN) {
        return;
    }
    if (mPicker != PICKER_NONE) {
        closePicker();
    }
    commit();
    mCur.SetVisible(0);
    mState = STATE_OUT;
    playUISound(0xE);
}

void CGambitWin::update() {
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
    if (mRules.step()) {
        mRules.place();
    }
    if (mPicker != PICKER_NONE && mPicks.step()) {
        mPicks.place();
    }
    for (nw4r::lyt::Pane* pane : mFlashPanes) {
        pane->SetAlpha(static_cast<u8>(150 * mFlashFrames / kFlashFrames));
    }
    applyFade();
    mBgTex.update();
    mFrameLayout->Animate(0);
    mPaneLayout->Animate(0);
    mCur.Update();
}

// The page rises a little while it appears.
void CGambitWin::applyFade() {
    const f32 rest = 1.0f - mFade;
    for (nw4r::lyt::Layout* layout : {mFrameLayout, mPaneLayout}) {
        layout->GetRootPane()->SetAlpha(static_cast<u8>(255.0f * mFade));
        layout->GetRootPane()->SetTranslate(VEC3(0.0f, -24.0f * rest * rest, 0.0f));
    }
}

void CGambitWin::drawBackground(nw4r::lyt::DrawInfo* drawInfo) {
    if (!mLoaded || mState == STATE_CLOSED || !mBgTex.mLayoutReady) {
        return;
    }
    nw4r::lyt::Pane* root = mBgTex.mLayout->GetRootPane();
    passAlphaOn(root);
    root->SetAlpha(static_cast<u8>(255.0f * mFade));
    mBgTex.draw(drawInfo);
}

void CGambitWin::draw(nw4r::lyt::DrawInfo* drawInfo) {
    if (!mLoaded || mState == STATE_CLOSED) {
        return;
    }
    drawLayout(mFrameLayout, drawInfo, 0, 1);
    drawLayout(mPaneLayout, drawInfo, 0, 1);
    if (mState == STATE_OPEN) {
        mCur.DrawLayout(drawInfo);
    }
}

f32 CGambitWin::getRowHeight(int row) {
    return row < ROW_RULES ? kTopRowHeight : kRuleHeight;
}

// The middle of the row
f32 CGambitWin::getRowY(int row) const {
    return row < ROW_RULES ? kListTop - (static_cast<f32>(row) + 0.5f) * kTopRowHeight : mRules.getY(row - ROW_RULES);
}

void CGambitWin::moveCursor(int row) {
    mRow = (row + ROW_COUNT) % ROW_COUNT;
    mFlashFrames = 0;
    mRules.show(std::max(mRow - ROW_RULES, 0));
    refresh();
    placeCursor();
    playUISound(2);
}

// Where the line will be once the list has scrolled: the lines come to the cursor.
void CGambitWin::placeCursor() {
    if (mContentParent == nullptr) return;
    VEC3 pos(kPaneLeft + 24.0f, isRuleRow() ? mRules.getTargetY(mRow - ROW_RULES) : getRowY(mRow), 0.0f);
    if (mPicker != PICKER_NONE) {
        pos.x = getPickerPlace(mPicker).left + 22.0f;
        pos.y = mPicks.getTargetY(mPick);
    }
    pos.x *= mContentParent->GetScale().x;
    mCur.setRootPaneTranslate(&pos);
}

void CGambitWin::flashRow() {
    mFlashFrames = kFlashFrames;
    mCur.SetActive();
}

// --- the arts of the character ---

// The arts that the AI finds in the slots of the battle palette, see CtrlObjectParamEntry::rebuildArtsSet.
void CGambitWin::readArts() {
    const auto getArt = [](int id) {
        Art art;
        if (id != 0) {
            art.iconId = BdatGetU16ByTableKey("pc_arts", "icon", static_cast<u16>(id));
            art.baseId = BdatGetU16ByTableKey("pc_arts", "icon_base", static_cast<u16>(id));
            const char* name = BdatGetStrByTableKey("pc_arts", "name", static_cast<u16>(id));
            art.name = name != nullptr ? name : "";
        }
        return art;
    };
    mTalentArt = Art{};
    std::fill(std::begin(mArts), std::end(mArts), Art{});

    cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(mCharId);
    if (entry == nullptr) {
        return;
    }
    const u32 weaponType = entry->getWeaponType();
    const u32 row = weaponType < std::size(entry->artsTable.rows) ? weaponType : 0;
    const bool hasPalette = entry->artsTable.rows[row].dirty != 0; // else the arts come with the level
    const auto getId = [&](int palette, int slot) -> int {
        return hasPalette ? entry->artsTable.getPaletteArt(static_cast<int>(row), palette, slot)
                          : entry->mParam.getArtsSet()->getArtsSlotRC(palette, slot);
    };
    for (int i = 0; i < kArtSlots; ++i) {
        mArts[i] = getArt(getId(0, i));
    }
    mTalentArt = getArt(getId(2, 0));
}

const CGambitWin::Art* CGambitWin::findArt(Action action) const {
    if (action >= Action::ArtSlot0 && action <= Action::ArtSlot7) {
        return &mArts[static_cast<int>(action) - static_cast<int>(Action::ArtSlot0)];
    }
    return action == Action::TalentArt ? &mTalentArt : nullptr;
}

std::string CGambitWin::getActionText(Action action) const {
    const Art* art = findArt(action);
    return art != nullptr && !art->name.empty() ? art->name : monado::gambits::actionName(action);
}

// --- pictures and texts ---

void CGambitWin::clearContent() {
    for (nw4r::lyt::Pane* pane : mContent) {
        if (pane->GetParent() != nullptr) {
            pane->GetParent()->RemoveChild(pane);
        }
        delete pane;
    }
    mContent.clear();
    mFlashPanes.clear();
    mRules.panes.clear();
    mPicks.panes.clear();
    mFilledList = nullptr;
    if (mRegionCreated) {
        mContentRegion.clearFrmHeap();
    }
}

void CGambitWin::addPane(nw4r::lyt::Pane* pane) {
    mContentParent->AppendChild(pane);
    mContent.push_back(pane);
    if (mFilledList != nullptr) {
        mFilledList->panes.push_back({pane, pane->GetTranslate().y, pane->GetAlpha(), mFilledLine});
    }
}

TPLPalette* CGambitWin::findTexture(const char* name) {
    for (nw4r::lyt::ArcResourceAccessor* arc :
         {mArcs[ARC_FRAME], mArcs[ARC_PANE], CUICfManager::getArcResourceAccessor()}) {
        if (arc == nullptr) continue;
        if (void* texture = arc->GetResource(nw4r::lyt::ArcResourceAccessor::RES_TYPE_TEXTURE, name, nullptr)) {
            return static_cast<TPLPalette*>(texture);
        }
    }
    OSReport("CGambitWin: no texture %s\n", name);
    return nullptr;
}

nw4r::lyt::Pane* CGambitWin::addPicture(const char* name, f32 x, f32 y, f32 w, f32 h, const Look& look, f32 u0, f32 v0,
                                        f32 u1, f32 v1) {
    TPLPalette* texture = mContentParent != nullptr ? findTexture(name) : nullptr;
    if (texture == nullptr) {
        return nullptr;
    }
    const CLayoutRegionScope memHost(&mContentRegion);
    auto* picture = new (CLibLayout::getAllocHandle()) nw4r::lyt::Picture(nw4r::lyt::TexMap(texture, 0));
    if (picture == nullptr || picture->GetMaterial() == nullptr) {
        OSReport("CGambitWin: no memory for the pictures\n");
        delete picture;
        return nullptr;
    }
    const VEC2 coords[nw4r::lyt::VERTEXCOLOR_MAX] = {VEC2(u0, v0), VEC2(u1, v0), VEC2(u0, v1), VEC2(u1, v1)};
    picture->SetTexCoord(0, coords);
    picture->SetSize(nw4r::lyt::Size(w, h));
    picture->SetTranslate(VEC3(x, y, 0.0f));
    picture->SetAlpha(look.alpha);
    PaneSetTevColors(picture, &look.black, &look.white);
    PaneSetVtxColorPairs(picture, look.top, look.bottom);
    addPane(picture);
    return picture;
}

// Of the nine parts of a round white picture. Its middle is stretched, so that the corners stay round.
void CGambitWin::addPlate(f32 left, f32 right, f32 y, f32 height, f32 radius, const GXColorS10& color, u8 alpha) {
    constexpr f32 kEdge = 0.02f; // of the picture, which is empty
    // So that no gap can show between the parts. Where one can see through them, the overlap would show instead.
    const f32 overlap = alpha == 255 ? 0.05f : 0.0f;
    Look look;
    look.black = {color.r, color.g, color.b, 0};
    look.white = color;
    look.alpha = alpha;
    const f32 top = y + height / 2.0f;
    const f32 bottom = y - height / 2.0f;
    const f32 xs[4] = {left, left + radius, right - radius, right};
    const f32 ys[4] = {top, top - radius, bottom + radius, bottom};
    const f32 uvs[4] = {kEdge, 0.5f, 0.5f, 1.0f - kEdge};
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const f32 w = xs[column + 1] - xs[column];
            const f32 h = ys[row] - ys[row + 1];
            if (w < 0.01f || h < 0.01f) {
                continue;
            }
            addPicture("mf15_arts20_effect_cast01.tpl", (xs[column] + xs[column + 1]) / 2.0f, (ys[row] + ys[row + 1]) / 2.0f,
                       column == 1 ? w + overlap : w, row == 1 ? h + overlap : h, look, uvs[column], uvs[row],
                       uvs[column + 1], uvs[row + 1]);
        }
    }
}

void CGambitWin::addPill(f32 left, f32 right, f32 y, f32 height, const GXColorS10& color, u8 alpha) {
    addPlate(left, right, y, height, height / 2.0f, color, alpha);
}

void CGambitWin::addLine(f32 left, f32 right, f32 y, const GXColorS10& color, u8 alpha) {
    Look look;
    look.alpha = alpha;
    look.white = color;
    look.black = {color.r, color.g, color.b, 0};
    addPicture("mf00_com00_line.tpl", (left + right) / 2.0f, y, right - left, 6.0f, look);
}

void CGambitWin::addScrollBar(ScrollList& list, f32 x) {
    if (list.count <= list.visible) {
        return;
    }
    const f32 height = static_cast<f32>(list.visible) * list.lineHeight - 4.0f;
    const f32 middle = list.topY - 2.0f - height / 2.0f;
    addPlate(x - kBarWidth / 2.0f, x + kBarWidth / 2.0f, middle, height, kBarWidth / 2.0f, kGrey, 150);
    const f32 thumb = height * static_cast<f32>(list.visible) / static_cast<f32>(list.count);
    list.thumbStep = (height - thumb) / static_cast<f32>(list.count - list.visible);
    mFilledList = &list;
    mFilledLine = -1;
    addPlate(x - kBarWidth / 2.0f, x + kBarWidth / 2.0f, list.topY - 2.0f - thumb / 2.0f, thumb, kBarWidth / 2.0f, kDark);
    mFilledList = nullptr;
}

void CGambitWin::addText(const std::string& text, f32 x, f32 y, f32 width, int align, u32 color, f32 scale) {
    if (text.empty() || mContentParent == nullptr) {
        return;
    }
    const CLayoutRegionScope memHost(&mContentRegion);
    auto* box = new (CLibLayout::getAllocHandle()) nw4r::lyt::TextBox(static_cast<u16>(text.size() + 8));
    if (box == nullptr) {
        return;
    }
    box->SetFont(CDeviceFont::getFontInfo(1)->getFont());
    box->SetFontSize(kFontSize);
    SetLayoutSelfText(box, text.c_str(), nullptr);
    const wchar_t* wide = box->GetString();
    if (wide == nullptr) {
        OSReport("CGambitWin: no memory for the texts\n");
        delete box;
        return;
    }
    const f32 textWidth = measure(wide, std::wcslen(wide));

    box->SetSize(nw4r::lyt::Size(textWidth, kFontSize.height));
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
    addPane(box);
}

f32 CGambitWin::addParagraph(const std::string& text, f32 y, u32 color, f32 lineHeight) {
    std::string line;
    const auto fits = [](const std::string& s) {
        const std::wstring wide(s.begin(), s.end()); // only the texts of this page, which are in English
        return measure(wide.c_str(), wide.size()) * kTextScale <= kTextWidth;
    };
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = std::min(text.find(' ', start), text.size());
        const std::string word = text.substr(start, end - start);
        const std::string longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && !fits(longer)) {
            addText(line, kTextLeft, y, kTextWidth, ALIGN_LEFT, color, kTextScale);
            y -= lineHeight;
            line = word;
        } else {
            line = longer;
        }
        start = end + 1;
    }
    addText(line, kTextLeft, y, kTextWidth, ALIGN_LEFT, color, kTextScale);
    return y - lineHeight;
}

// A title with a line under it, as in the info panes of the menus.
void CGambitWin::addHeading(const std::string& text, f32 y) {
    addText(text, kTextLeft, y, kTextWidth - 40.0f, ALIGN_LEFT, kTextBrown, 0.89f);
    addLine(kTextLeft, kTextLeft + kTextWidth, y - 12.0f, kDark, 160);
}

// --- icons ---

CGambitWin::Icon CGambitWin::getIcon(Condition condition) {
    constexpr u32 white = 0xffffffff;
    constexpr u32 low = 0xd21e14ff;
    constexpr u32 medium = 0xc86e0aff;
    constexpr u32 high = 0x1e7828ff;
    constexpr f32 status = 28.0f / 32.0f; // the pictures of buffs and debuffs in battle
    Icon icon;
    const auto addElementals = [&icon](int count) { // three crystals, of which `count` shine
        for (int i = 0; i < 3; ++i) {
            icon.add(i < count ? "mf00_reg30_crys04.tpl" : "mf00_reg30_crys00.tpl", 0.58f);
            icon.layers.back().x = i == 0 ? 0.0f : i == 1 ? -0.27f : 0.27f;
            icon.layers.back().y = i == 0 ? 0.24f : -0.22f;
        }
        return icon;
    };
    switch (condition) {
    case Condition::Always:
        icon.add("mf15_artsf20_frame00.tpl");
        return icon.add("mf71_btl81_infinity.tpl", 0.5f, 2.0f);
    // The eye in the color of the vision
    case Condition::VisionAny: return icon.addArt("mf15_artsf20_base13.tpl", "mf15_arts20_pc10_02.tpl", white);
    case Condition::VisionTalent: return icon.addArt("mf15_artsf20_base00.tpl", "mf15_arts20_pc10_02.tpl", 0x3c3c3cff);
    case Condition::VisionPhysical: return icon.addArt("mf15_artsf20_base11.tpl", "mf15_arts20_pc10_02.tpl", white);
    case Condition::VisionEther: return icon.addArt("mf15_artsf20_base14.tpl", "mf15_arts20_pc10_02.tpl", white);
    case Condition::VisionOnSelf: return icon.add("mf70_cf30_icon03.tpl", 1.25f);
    case Condition::VisionUncountered: return icon.addArt("mf15_artsf20_base13.tpl", "mf15_arts20_pc10_02.tpl", low);
    case Condition::AllyHpBelow50: return icon.addArt("mf15_artsf20_base01.tpl", "mf15_arts20_pc05_06.tpl", low);
    case Condition::AllyHpBelow75: return icon.addArt("mf15_artsf20_base05.tpl", "mf15_arts20_pc05_06.tpl");
    case Condition::AllyHpAbove60: return icon.addArt("mf15_artsf20_base05.tpl", "mf15_arts20_pc05_06.tpl", high);
    case Condition::MultipleAlliesLowHp:
        return icon.addArt("mf15_artsf20_base01.tpl", "mf15_arts20_pc05_06.tpl", white);
    case Condition::SelfHpBelow50: return icon.addArt("mf15_artsf20_base01.tpl", "mf15_arts20_pc01_11.tpl", low);
    case Condition::SelfHpBelow75: return icon.addArt("mf15_artsf20_base01.tpl", "mf15_arts20_pc01_11.tpl", medium);
    case Condition::SelfHpAbove50: return icon.addArt("mf15_artsf20_base05.tpl", "mf15_arts20_pc01_11.tpl", high);
    case Condition::SelfHpAbove75: return icon.addArt("mf15_artsf20_base05.tpl", "mf15_arts20_pc01_11.tpl");
    case Condition::EnemyIsMechon: return icon.addArt("mf15_artsf20_base10.tpl", "mf15_arts20_pc01_02.tpl");
    case Condition::EnemyHasSpikeOrAura: return icon.add("mf00_common20_buf02.tpl", 1.1f, status);
    case Condition::EnemyHasBuff: return icon.add("mf00_common20_buf11.tpl", 1.1f, status);
    case Condition::EnemyHasBreak: return icon.add("mf71_btl00_pnmk03.tpl");
    case Condition::EnemyHasTopple: return icon.add("mf71_btl00_pnmk02.tpl");
    case Condition::EnemyNotToppled: return icon.add("mf71_btl00_pnmk02.tpl").cross();
    case Condition::EnemyHpBelow25: return icon.addArt("mf15_artsf20_base01.tpl", "mf15_arts20_pc05_08.tpl");
    case Condition::HasUntargetedEnemy:
        return icon.addArt("mf15_artsf20_base10.tpl", "mf15_arts20_pc05_08.tpl").cross();
    case Condition::MultipleEnemies: return icon.addArt("mf15_artsf20_base10.tpl", "mf15_arts20_pc01_08.tpl");
    case Condition::EnemyHasUnstoppable: return icon.add("mf00_common20_buf11.tpl", 1.1f, status);
    case Condition::EnemyNotUnstoppable: return icon.add("mf00_common20_buf11.tpl", 1.1f, status).cross();
    case Condition::HoldingAggro: return icon.addArt("mf15_artsf20_base06.tpl", "mf15_arts20_pc02_08.tpl");
    case Condition::NotHoldingAggro:
        return icon.addArt("mf15_artsf20_base06.tpl", "mf15_arts20_pc02_08.tpl").cross();
    case Condition::BehindTarget: return icon.addArt("mf15_artsf20_base14.tpl", "mf15_arts20_system07.tpl", white);
    case Condition::BesideTarget:
        icon.add("mf15_artsf20_base14.tpl");
        return icon.add("mf71_battle60_pcinfo06.tpl", 0.8f, 38.0f / 40.0f).turn(-90.0f);
    case Condition::TpFull: return icon.addArt("mf15_artsf20_base07.tpl", "mf15_arts20_pc01_00.tpl");
    case Condition::TpAbove70: return icon.addArt("mf15_artsf20_base07.tpl", "mf15_arts20_pc01_00.tpl", white);
    case Condition::TpBelow50: return icon.addArt("mf15_artsf20_base07.tpl", "mf15_arts20_pc01_00.tpl").cross();
    case Condition::ComboActive: return icon.add("mf71_battle70_party01.tpl", 1.1f);
    case Condition::OrbsZeroOrOne: return addElementals(1);
    case Condition::OrbsTwo: return addElementals(2);
    case Condition::OrbsTwoOrMore: // the third one shines too, but is small
        addElementals(2);
        icon.add("mf00_reg30_crys04.tpl", 0.38f);
        icon.layers.back().x = 0.27f;
        icon.layers.back().y = -0.22f;
        return icon;
    case Condition::OrbsThree: return addElementals(3);
    case Condition::TopOrbIsDot: return icon.addArt("mf15_artsf20_base02.tpl", "mf15_arts20_pc07_02.tpl");
    case Condition::TopOrbIsAqua: return icon.addArt("mf15_artsf20_base02.tpl", "mf15_arts20_pc01_11.tpl", 0x1450b4ff);
    case Condition::InElementalBurst: return icon.addArt("mf15_artsf20_base02.tpl", "mf15_arts20_pc07_15.tpl");
    default: return icon;
    }
}

CGambitWin::Icon CGambitWin::getArtIcon(const Art& art) const {
    Icon icon;
    if (art.iconId == 0) {
        return icon.add("mf15_artsf20_frame00.tpl");
    }
    if (art.baseId != 0) {
        icon.add(MakeTplNameSysFile(art.baseId));
    }
    icon.add(MakeTplNameSysFile(art.iconId));
    icon.layers.back().isGlyph = true;
    return icon;
}

CGambitWin::Icon CGambitWin::getIcon(Action action) const {
    constexpr u32 white = 0xffffffff;
    Icon icon;
    if (const Art* art = findArt(action)) {
        return getArtIcon(*art);
    }
    // The balls: 1 physical, 2 ether, 3 topple, 4 daze, 5 support, 6 aura and aggro, 8 break, 9 Monado, 12 moving
    const auto addArt = [&icon](int ball, const char* glyph) {
        char base[32], picture[32];
        std::snprintf(base, sizeof(base), "mf15_artsf20_base%02d.tpl", ball);
        std::snprintf(picture, sizeof(picture), "mf15_arts20_%s.tpl", glyph);
        return icon.addArt(base, picture);
    };
    switch (action) {
    case Action::None: return icon.add("mf15_artsf20_frame00.tpl");
    case Action::RoleHeal: return addArt(5, "pc01_11");
    case Action::RoleAoeHeal: return addArt(5, "pc05_06");
    case Action::RoleCureDebuff: return addArt(5, "pc05_14");
    case Action::RoleBarrier: return addArt(5, "pc01_03");
    case Action::RoleBreak: return addArt(8, "pc03_02");
    case Action::RoleTopple: return addArt(3, "pc04_06");
    case Action::RoleDaze: return addArt(4, "pc02_07");
    case Action::RoleAggroUp: return addArt(6, "pc02_08");
    case Action::RoleAggroDown: return addArt(6, "pc04_11");
    case Action::RoleDamageBuff: return addArt(5, "pc04_11");
    case Action::RoleAura: return addArt(6, "pc02_06");
    case Action::RoleDebuff: return addArt(2, "pc06_08");
    case Action::RoleBackArt: return addArt(1, "pc01_09");
    case Action::RoleSideArt: return addArt(1, "pc01_10");
    case Action::RoleComboStarter: return addArt(1, "pc02_05");
    case Action::RoleComboFinisher: return addArt(1, "pc10_01");
    case Action::RoleBattleSoul: return addArt(6, "pc02_09");
    case Action::RoleReflection: return addArt(6, "pc08_14");
    case Action::RoleSummonBuff: return addArt(5, "pc07_01"); // Bolt
    case Action::RoleSummonDot: return addArt(5, "pc07_02");  // Flare
    case Action::RoleMindBlast: return addArt(2, "pc01_05");
    case Action::RoleBurstArt: return addArt(2, "pc07_15");
    case Action::RolePowerEffect: return addArt(5, "pc02_06");
    case Action::RoleSleepUntargeted: return addArt(2, "pc02_07");
    case Action::RoleBind: return addArt(2, "pc04_06");
    case Action::RoleAoeAttack: return addArt(1, "pc01_08");
    case Action::RoleAttackArt: return addArt(1, "pc02_12");
    case Action::MonadoShield: return addArt(9, "pc01_03");
    case Action::MonadoSpeed: return addArt(9, "pc01_04");
    case Action::MonadoEnchant: return addArt(9, "pc01_02");
    case Action::MonadoPurge: return addArt(9, "pc01_05");
    case Action::MonadoEater: return addArt(9, "pc01_06");
    case Action::MonadoArmour: return addArt(9, "pc01_07");
    case Action::MonadoCyclone: return addArt(9, "pc01_08");
    case Action::MonadoBuster: return addArt(9, "pc01_01");
    case Action::HoldMonado: return addArt(9, "pc01_00").cross();
    case Action::MoveBehind: return icon.addArt("mf15_artsf20_base12.tpl", "mf15_arts20_system07.tpl", white);
    case Action::MoveBeside:
        icon.add("mf15_artsf20_base12.tpl");
        return icon.add("mf71_battle60_pcinfo06.tpl", 0.8f, 38.0f / 40.0f).turn(-90.0f);
    default: return icon;
    }
}

void CGambitWin::addIcon(const Icon& icon, f32 x, f32 y, f32 size, u8 alpha) {
    for (const Icon::Layer& layer : icon.layers) {
        Look look;
        look.alpha = alpha;
        if (layer.color != 0) {
            const nw4r::ut::Color color(layer.color);
            look.black = {color.r, color.g, color.b, 0};
            look.white = {color.r, color.g, color.b, 255};
        }
        if (layer.isGlyph) {
            look.bottom = 0x999999ff;
        }
        const f32 height = size * layer.size;
        nw4r::lyt::Pane* pane = addPicture(layer.texture.c_str(), x + layer.x * size, y + layer.y * size,
                                           height * layer.aspect, height, look);
        if (pane != nullptr && layer.rotation != 0.0f) {
            pane->SetRotate(VEC3(0.0f, 0.0f, layer.rotation));
        }
    }
}

// --- the page ---

// Left and right change the value of the highlighted line, which stands on a bright plate between two arrows.
void CGambitWin::addTopValue(const std::string& text, int row) {
    const f32 y = getRowY(row);
    const bool isFocused = row == mRow;
    if (isFocused) {
        addPill(kTopValueLeft, kTopValueRight, y, getRowHeight(row) - 3.0f, kFocus);
        Look look;
        look.black = {255, 255, 250, 0};
        addPicture("mf00_cursor09.tpl", kTopValueLeft + 10.0f, y, 9.0f, 12.0f, look);
        if (nw4r::lyt::Pane* pane = addPicture("mf00_cursor09.tpl", kTopValueRight - 10.0f, y, 9.0f, 12.0f, look)) {
            pane->SetRotate(VEC3(0.0f, 0.0f, 180.0f));
        }
    }
    addText(text, kTopValueLeft + kArrowSpace + 2.0f, y, kTopValueRight - kTopValueLeft - 2.0f * kArrowSpace - 4.0f,
            ALIGN_LEFT, isFocused ? kTextLight : kTextBrown, 0.8f);
}

// A list opens for the highlighted value; the arrow at its end says so.
void CGambitWin::addRuleValue(const std::string& text, const Icon& icon, f32 left, f32 right, int row, bool isFocused,
                              u32 color, u8 iconAlpha) {
    const f32 y = mRules.getBaseY(row - ROW_RULES);
    if (isFocused) {
        addPill(left, right, y, kRuleHeight - 2.0f, kFocus);
        Look look;
        look.black = {255, 255, 250, 0};
        if (nw4r::lyt::Pane* pane = addPicture("mf00_cursor09.tpl", right - 11.0f, y, 7.0f, 10.0f, look)) {
            pane->SetRotate(VEC3(0.0f, 0.0f, 90.0f));
        }
        color = kTextLight;
        iconAlpha = 255;
    }
    addIcon(icon, left + 12.0f, y, kIconSize, iconAlpha);
    addText(text, left + kIconSpace, y, right - left - kIconSpace - (isFocused ? 18.0f : 5.0f), ALIGN_LEFT, color, 0.8f);
}

// Most rules have only one condition, so an empty second one is no more than a small plus.
void CGambitWin::addCondition2(Condition condition, int row, bool isSelected, bool isFocused, u32 color, u8 iconAlpha) {
    const f32 y = mRules.getBaseY(row - ROW_RULES);
    const bool isEmpty = condition == Condition::Always;
    const f32 left = isEmpty ? kCondition2EmptyLeft : kCondition2Left;
    if (isFocused) {
        addPill(left, kCondition2Right, y, kRuleHeight - 2.0f, kFocus);
        color = kTextLight;
        iconAlpha = 255;
    } else if (!isEmpty) {
        addPill(left, kCondition2Right, y, kRuleHeight - 3.0f, kGrey, isSelected ? 150 : 110);
    }
    if (isEmpty) {
        const u32 faint = isSelected ? kTextLightFaint : kTextBrownFaint;
        addText("+", (left + kCondition2Right) / 2.0f, y, 12.0f, ALIGN_CENTER, isFocused ? color : faint, 0.72f);
        return;
    }
    addText("+", left + 9.0f, y, 12.0f, ALIGN_CENTER, color, 0.8f);
    addIcon(getIcon(condition), kCondition2Right - 11.0f, y, kIconSize - 1.0f, iconAlpha);
}

void CGambitWin::refresh() {
    clearContent();
    refreshList();
    refreshInfo();
    refreshPicker();
    mRules.place();
    mPicks.place();
}

void CGambitWin::refreshList() {
    // The name of the character on a plate like those over the windows of the menus
    addPicture("mf00_reg00_wintit00.tpl", kPaneMiddle, 113.0f, 200.0f, 34.0f, Look{});
    addText(cf::loadouts::formatCharName(mCharId), kPaneMiddle, 113.5f, 130.0f, ALIGN_CENTER, kTextBrown, 0.95f);

    const std::string topValues[kTopRows] = {getLoadoutText(monado::gambits::getActiveLoadoutSlot(mCharId)),
                                             monado::gambits::presetName(mPreset)};
    for (int row = 0; row < kTopRows; ++row) {
        const f32 y = getRowY(row);
        if (row == mRow) {
            addPill(kRowLeft, kTopRowRight, y, kTopRowHeight, kDark);
        } else if (row % 2 == 0) {
            addPill(kRowLeft, kTopRowRight, y, kTopRowHeight, kGrey, 80);
        }
        addText(kTopNames[row], kPaneLeft + 34.0f, y, 110.0f, ALIGN_LEFT, row == mRow ? kTextLight : kTextBrown, 0.8f);
        addTopValue(topValues[row], row);
    }

    const f32 headerY = kRulesTop + kHeaderHeight / 2.0f;
    addText("Condition", kConditionLeft + kIconSpace, headerY, 120.0f, ALIGN_LEFT, kTextBrown, 0.65f);
    addText("Action", kActionLeft + kIconSpace, headerY, 120.0f, ALIGN_LEFT, kTextBrown, 0.65f);

    for (int i = mRules.getFirst(); i <= mRules.getLast(); ++i) {
        mFilledList = &mRules;
        mFilledLine = i;
        const Rule& rule = mCfg.rules[i];
        const int row = ROW_RULES + i;
        const bool isSelected = row == mRow;
        const f32 y = mRules.getBaseY(i);
        if (isSelected) {
            addPill(kRowLeft, kRuleRowRight, y, kRuleHeight, kDark);
        } else if (i % 2 == 0) {
            addPill(kRowLeft, kRuleRowRight, y, kRuleHeight, kGrey, 80);
        }
        const bool isUsed = rule.enabled;
        const u32 color = isSelected ? (isUsed ? kTextLight : kTextLightFaint) : (isUsed ? kTextBrown : kTextBrownFaint);
        const u8 iconAlpha = isUsed ? 255 : 130;
        addText(std::to_string(i + 1) + ".", kNumberRight, y, 24.0f, ALIGN_RIGHT, color, 0.72f);
        addPill(kSwitchLeft, kSwitchRight, y, 13.0f, rule.enabled ? kOn : kOff);
        addText(rule.enabled ? "ON" : "OFF", (kSwitchLeft + kSwitchRight) / 2.0f, y, kSwitchRight - kSwitchLeft - 6.0f,
                ALIGN_CENTER, rule.enabled ? kTextLight : 0xfffffac0, 0.62f);
        const f32 condition2Left = rule.condition2 == Condition::Always ? kCondition2EmptyLeft : kCondition2Left;
        addRuleValue(monado::gambits::conditionName(rule.condition), getIcon(rule.condition), kConditionLeft,
                     condition2Left - kConditionGap, row, isSelected && mColumn == COLUMN_CONDITION, color, iconAlpha);
        addCondition2(rule.condition2, row, isSelected, isSelected && mColumn == COLUMN_CONDITION2, color, iconAlpha);
        addRuleValue(getActionText(rule.action), getIcon(rule.action), kActionLeft, kActionRight, row,
                     isSelected && mColumn == COLUMN_ACTION, color, iconAlpha);
    }
    mFilledList = nullptr;
    addScrollBar(mRules, kBarX);

    const size_t first = mContent.size();
    if (isRuleRow()) {
        mFilledList = &mRules;
        mFilledLine = mRow - ROW_RULES;
        addPill(kRowLeft, kRuleRowRight, mRules.getBaseY(mFilledLine), kRuleHeight, kWhite, 0);
        mFilledList = nullptr;
    } else {
        addPill(kRowLeft, kTopRowRight, getRowY(mRow), kTopRowHeight, kWhite, 0);
    }
    mFlashPanes.assign(mContent.begin() + static_cast<std::ptrdiff_t>(first), mContent.end());
}

void CGambitWin::refreshInfo() {
    constexpr f32 kHeadingY = 80.0f;
    constexpr f32 kBelowHeading = 26.0f;
    if (mPicker != PICKER_NONE) {
        refreshPickerInfo();
        return;
    }
    addText(isRuleRow() ? "Rule " + std::to_string(mRow - ROW_RULES + 1) : kTopNames[mRow], kTextLeft, kBandY, kTextWidth,
            ALIGN_LEFT, kTextLight, 0.89f);
    if (mRow == ROW_LOADOUT) {
        addHeading(getLoadoutText(monado::gambits::getActiveLoadoutSlot(mCharId)), kHeadingY);
        const f32 y = addParagraph("Each loadout has its own rules. The one shown here is used in battle, while no player "
                                   "controls the character.",
                                   kHeadingY - kBelowHeading, kTextBrown);
        addParagraph(isReadOnly() ? "Default cannot be changed. Switch to Loadout 1-8 to make your own rules."
                                  : "The first rule that fits is carried out. Changes are kept when you switch.",
                     y - 10.0f, kTextBrown);
    } else if (mRow == ROW_PRESET) {
        addHeading(monado::gambits::presetName(mPreset), kHeadingY);
        const f32 y = addParagraph(describePreset(mPreset), kHeadingY - kBelowHeading, kTextBrown);
        addParagraph(isReadOnly()                   ? "Default cannot be changed. Switch to Loadout 1-8 to load a preset."
                     : mPreset == Preset::ClearAll ? "Other loadouts are not changed."
                                                   : "This replaces all rules of this loadout.",
                     y - 10.0f, kTextBrown);
    } else {
        showRule(mCfg.rules[mRow - ROW_RULES]);
    }

    if (const size_t end = mMessage.find('\n'); end != std::string::npos) {
        addPlate(kBodyLeft + 8.0f, kBodyRight - 8.0f, kFooterY + 2.0f, 34.0f, 11.0f, kDark);
        addText(mMessage.substr(0, end), kBodyMiddle, kFooterY + 9.5f, kTextWidth - 8.0f, ALIGN_CENTER, kTextLight, kTextScale);
        addText(mMessage.substr(end + 1), kBodyMiddle, kFooterY - 5.5f, kTextWidth - 8.0f, ALIGN_CENTER, kTextLight, kTextScale);
        return;
    }
    if (!mMessage.empty()) {
        addPill(kBodyLeft + 8.0f, kBodyRight - 8.0f, kFooterY, 22.0f, kDark);
        addText(mMessage, kBodyMiddle, kFooterY, kTextWidth - 8.0f, ALIGN_CENTER, kTextLight);
        return;
    }
    if (!isRuleRow()) {
        addFooter("Active Rules  " + std::to_string(countRules(mCfg)) + " / " + std::to_string(monado::gambits::kMaxRules));
    } else {
        const bool classic = cf::CfGameManager::isClassicController(-1) != 0;
        addFooter(isReadOnly()
                      ? (classic ? "Read-Only - Press X for Loadout 1" : "Read-Only - Press 1 for Loadout 1")
                      : mCfg.rules[mRow - ROW_RULES].enabled ? "Checked from top to bottom"
                                                             : "This rule is off");
    }
}

void CGambitWin::addFooter(const std::string& text) {
    addLine(kTextLeft, kTextLeft + kTextWidth, kFooterY + 15.0f, kDark, 160);
    addText(text, kBodyMiddle, kFooterY, kTextWidth, ALIGN_CENTER, kTextBrown);
}

void CGambitWin::showRule(const Rule& rule) {
    f32 y = showCondition(rule.condition, 80.0f);
    if (rule.condition2 != Condition::Always || isSecondCondition()) {
        y = showCondition2(rule.condition2, y);
    } else {
        y = std::min(y, -24.0f); // the action does not move from rule to rule
    }
    showAction(rule.action, y);
}

// With two lines of description, three of these fit over the footer; one of them can have a third line.
f32 CGambitWin::showPart(const std::string& title, const Icon& icon, const char* description, f32 y) {
    addHeading(title, y);
    addIcon(icon, kBodyRight - 24.0f, y + 2.0f, 21.0f);
    return addParagraph(description, y - 26.0f, kTextBrown, kPartLineHeight) - 6.0f;
}

f32 CGambitWin::showCondition(Condition condition, f32 y) {
    return showPart(monado::gambits::conditionName(condition), getIcon(condition), describeCondition(condition), y);
}

f32 CGambitWin::showCondition2(Condition condition, f32 y) {
    if (condition == Condition::Always) {
        return showPart("No Second Condition", getIcon(Action::None), "With a second one, both have to be true.", y);
    }
    return showPart(std::string("AND ") + monado::gambits::conditionName(condition), getIcon(condition),
                    describeCondition(condition), y);
}

f32 CGambitWin::showAction(Action action, f32 y) {
    const Art* art = findArt(action);
    return showPart(action == Action::None ? "No Action" : getActionText(action), getIcon(action),
                    describeAction(action, art != nullptr && art->iconId != 0), y);
}

// The first of its rules
void CGambitWin::showLoadout(int slot) {
    constexpr int kShownRules = 9;
    constexpr f32 kActionText = 64.0f;
    const monado::gambits::CharacterConfig config = monado::gambits::getLoadout(mCharId, slot);
    addHeading(getLoadoutText(slot), 80.0f);
    f32 y = 54.0f;
    int shown = 0;
    for (const Rule& rule : config.rules) {
        if (!rule.enabled) continue;
        if (++shown > kShownRules) continue;
        addIcon(getIcon(rule.condition), kTextLeft + 9.0f, y, kIconSize);
        if (rule.condition2 != Condition::Always) {
            addIcon(getIcon(rule.condition2), kTextLeft + 27.0f, y, kIconSize);
        }
        addIcon(getIcon(rule.action), kTextLeft + 51.0f, y, kIconSize);
        addText(getActionText(rule.action), kTextLeft + kActionText, y, kTextWidth - kActionText, ALIGN_LEFT, kTextBrown,
                kTextScale);
        y -= 18.5f;
    }
    if (shown > kShownRules) {
        addText("and " + std::to_string(shown - kShownRules) + " more", kTextLeft + kActionText, y,
                kTextWidth - kActionText, ALIGN_LEFT, kTextBrown, 0.7f);
    } else if (shown == 0) {
        addParagraph("No rules are on. The character falls back to the Vanilla AI.", y, kTextBrown);
    }
}

// --- the picker ---

CGambitWin::PickerPlace CGambitWin::getPickerPlace(Picker picker) {
    switch (picker) {
    case PICKER_LOADOUT: return {-262.0f, kPaneRight - 8.0f, kListTop - kTopRowHeight - 2.0f};
    case PICKER_CONDITION: return {-300.0f, -76.0f, 84.0f};
    default: return {-142.0f, kPaneRight - 6.0f, 84.0f};
    }
}

void CGambitWin::openPicker(Picker picker) {
    mEntries.clear();
    mPicker = picker;
    int current = 0; // its value
    if (picker == PICKER_LOADOUT) {
        commit(); // so that the list shows the changes too
        current = monado::gambits::getActiveLoadoutSlot(mCharId);
        for (int slot = 0; slot < monado::gambits::kLoadoutCount; ++slot) {
            mEntries.push_back({slot, getLoadoutText(slot)});
        }
    } else if (picker == PICKER_CONDITION) {
        const Rule& rule = mCfg.rules[mRow - ROW_RULES];
        current = static_cast<int>(isSecondCondition() ? rule.condition2 : rule.condition);
        for (int group = 0; group < static_cast<int>(ConditionGroup::Count); ++group) {
            bool isFirst = true;
            for (int i = 0; i < static_cast<int>(Condition::Count); ++i) {
                const Condition condition = static_cast<Condition>(i);
                if (static_cast<int>(monado::gambits::conditionGroup(condition)) != group ||
                    !monado::gambits::isConditionValidForChar(mCharId, condition)) {
                    continue;
                }
                if (isFirst) {
                    mEntries.push_back({-1, monado::gambits::conditionGroupName(static_cast<ConditionGroup>(group))});
                    isFirst = false;
                }
                const bool isNone = isSecondCondition() && condition == Condition::Always;
                mEntries.push_back({i, isNone ? "None (Single Condition)" : monado::gambits::conditionName(condition)});
            }
        }
    } else {
        current = static_cast<int>(mCfg.rules[mRow - ROW_RULES].action);
        for (int group = 0; group < static_cast<int>(ActionGroup::Count); ++group) {
            bool isFirst = group != static_cast<int>(ActionGroup::None); // which needs no title
            for (int i = 0; i < static_cast<int>(Action::Count); ++i) {
                const Action action = static_cast<Action>(i);
                if (static_cast<int>(monado::gambits::actionGroup(action)) != group ||
                    !monado::gambits::isActionValidForChar(mCharId, action)) {
                    continue;
                }
                if (isFirst) {
                    mEntries.push_back({-1, monado::gambits::actionGroupName(static_cast<ActionGroup>(group))});
                    isFirst = false;
                }
                mEntries.push_back({i, action == Action::None ? "None" : getActionText(action)});
            }
        }
    }

    mPicks.count = static_cast<int>(mEntries.size());
    mPicks.visible = std::min(mPicks.count, kVisiblePicks);
    mPicks.topY = getPickerPlace(picker).top - kPickTitleHeight - kPickMargin;
    mPicks.target = 0;
    mPick = 0;
    for (int i = 0; i < mPicks.count; ++i) {
        if (mEntries[i].value == current) mPick = i;
    }
    if (mEntries[mPick].value < 0) { // the character cannot use the current one
        mPick++;
    }
    mPicks.target = std::clamp(mPick - mPicks.visible / 2, 0, mPicks.count - mPicks.visible);
    mPicks.jump();
    mFlashFrames = 0;
    mMessage.clear();
    refresh();
    placeCursor();
    playUISound(0xD);
}

void CGambitWin::closePicker() {
    mPicker = PICKER_NONE;
    mEntries.clear();
    refresh();
    placeCursor();
}

// With the title of its group if it is the first one
void CGambitWin::showPick() {
    if (mPick > 0 && mEntries[mPick - 1].value < 0) {
        mPicks.show(mPick - 1);
    }
    mPicks.show(mPick);
}

void CGambitWin::choose() {
    const Picker picker = mPicker;
    const int value = mEntries[mPick].value;
    closePicker();
    bool isChanged = true;
    if (picker == PICKER_LOADOUT) {
        changeLoadout(value);
    } else if (picker == PICKER_CONDITION) {
        const Condition condition = static_cast<Condition>(value);
        isChanged = isSecondCondition() ? setCondition2(condition) : setCondition(condition);
    } else {
        isChanged = setAction(static_cast<Action>(value));
    }
    if (!isChanged) {
        return;
    }
    refresh();
    flashRow();
    playUISound(3);
}

void CGambitWin::movePicker(int delta) {
    do {
        mPick = (mPick + delta + mPicks.count) % mPicks.count;
    } while (mEntries[mPick].value < 0);
    showPick();
    refresh();
    placeCursor();
    playUISound(2);
}

void CGambitWin::movePickerGroup(int delta) {
    if (mPicker == PICKER_LOADOUT) {
        return;
    }
    // A group begins at the start of the list and after each title
    const auto isStart = [this](int i) { return mEntries[i].value >= 0 && (i == 0 || mEntries[i - 1].value < 0); };
    if (delta < 0) { // first to the start of its own group
        while (!isStart(mPick)) mPick--;
    }
    do {
        mPick = (mPick + delta + mPicks.count) % mPicks.count;
    } while (!isStart(mPick));
    mPicks.show(std::min(mPick + mPicks.visible - 2, mPicks.count - 1)); // most of the group is seen
    showPick();
    refresh();
    placeCursor();
    playUISound(2);
}

void CGambitWin::refreshPicker() {
    if (mPicker == PICKER_NONE) {
        return;
    }
    const PickerPlace place = getPickerPlace(mPicker);
    const f32 height = kPickTitleHeight + static_cast<f32>(mPicks.visible) * kPickHeight + 2.0f * kPickMargin;
    const f32 paperTop = place.top - kPickTitleHeight;
    const f32 paperBottom = place.top - height + 2.0f;
    const bool hasBar = mPicks.count > mPicks.visible;
    const f32 rowLeft = place.left + 5.0f;
    const f32 rowRight = place.right - (hasBar ? kPickBarSpace : 5.0f);

    // The rules behind it step back
    addPlate(kPaneLeft, kPaneRight, (kPaneTop + kPaneBottom) / 2.0f, kPaneTop - kPaneBottom, 4.0f, kBlack, 70);
    addPlate(place.left - 2.0f, place.right + 4.0f, place.top - height / 2.0f - 3.0f, height + 4.0f, 9.0f, kBlack, 80);
    addPlate(place.left, place.right, place.top - height / 2.0f, height, 8.0f, kDark);
    addPlate(place.left + 2.0f, place.right - 2.0f, (paperTop + paperBottom) / 2.0f, paperTop - paperBottom, 6.0f, kPaper);
    const std::string rule = " of Rule " + std::to_string(mRow - ROW_RULES + 1);
    addText(mPicker == PICKER_LOADOUT ? "Loadouts" : getPickerTitle() + rule,
            place.left + 12.0f, place.top - kPickTitleHeight / 2.0f, place.right - place.left - 24.0f, ALIGN_LEFT, kTextLight,
            0.78f);

    int current;
    if (mPicker == PICKER_LOADOUT) {
        current = monado::gambits::getActiveLoadoutSlot(mCharId);
    } else {
        const Rule& chosen = mCfg.rules[mRow - ROW_RULES];
        current = mPicker == PICKER_ACTION ? static_cast<int>(chosen.action)
                  : isSecondCondition()     ? static_cast<int>(chosen.condition2)
                                            : static_cast<int>(chosen.condition);
    }
    for (int i = mPicks.getFirst(); i <= mPicks.getLast(); ++i) {
        mFilledList = &mPicks;
        mFilledLine = i;
        const Entry& entry = mEntries[i];
        const f32 y = mPicks.getBaseY(i);
        if (entry.value < 0) {
            addText(entry.text, place.left + 12.0f, y - 1.0f, rowRight - place.left - 16.0f, ALIGN_LEFT, kTextGroup, 0.72f);
            addLine(place.left + 10.0f, rowRight - 4.0f, y - 8.0f, {154, 74, 6, 255}, 130);
            continue;
        }
        const bool isSelected = i == mPick;
        if (isSelected) {
            addPill(rowLeft, rowRight, y, kPickHeight - 1.0f, kFocus);
        } else if (entry.value == current) {
            addPill(rowLeft, rowRight, y, kPickHeight - 1.0f, kGrey, 130);
        }
        const u32 color = isSelected ? kTextLight : kTextBrown;
        const f32 left = place.left + kPickTextLeft;
        if (mPicker == PICKER_LOADOUT) {
            const monado::gambits::CharacterConfig config = monado::gambits::getLoadout(mCharId, entry.value);
            addText(entry.text, left, y, 190.0f, ALIGN_LEFT, color, 0.8f);
            addText(getCountText(countRules(config)), rowRight - 56.0f, y, 60.0f, ALIGN_RIGHT, color, 0.8f);
            if (entry.value == current) {
                addPill(rowRight - 50.0f, rowRight - 5.0f, y, 12.5f, kOn);
                addText("IN USE", rowRight - 27.5f, y, 38.0f, ALIGN_CENTER, kTextLight, 0.6f);
            }
            continue;
        }
        addIcon(mPicker == PICKER_CONDITION ? getIcon(static_cast<Condition>(entry.value))
                                            : getIcon(static_cast<Action>(entry.value)),
                left + 8.0f, y, kIconSize);
        addText(entry.text, left + 20.0f, y, rowRight - left - 26.0f, ALIGN_LEFT, color, 0.8f);
    }
    mFilledList = nullptr;
    addScrollBar(mPicks, place.right - 8.0f);
}

std::string CGambitWin::getPickerTitle() const {
    switch (mPicker) {
    case PICKER_LOADOUT: return "Loadout";
    case PICKER_CONDITION: return isSecondCondition() ? "Second Condition" : "Condition";
    default: return "Action";
    }
}

void CGambitWin::refreshPickerInfo() {
    const int value = mEntries[mPick].value;
    addText(getPickerTitle(), kTextLeft, kBandY, kTextWidth, ALIGN_LEFT, kTextLight, 0.89f);
    if (mPicker == PICKER_LOADOUT) {
        showLoadout(value);
        addFooter(value == monado::gambits::getActiveLoadoutSlot(mCharId) ? "Used in battle" : "Not used in battle");
    } else if (mPicker == PICKER_CONDITION) {
        const Condition condition = static_cast<Condition>(value);
        if (isSecondCondition()) {
            showCondition2(condition, 80.0f);
        } else {
            showCondition(condition, 80.0f);
        }
        addFooter(monado::gambits::conditionGroupName(monado::gambits::conditionGroup(condition)));
    } else {
        const Action action = static_cast<Action>(value);
        showAction(action, 80.0f);
        addFooter(action == Action::None ? "The rule is off"
                                         : monado::gambits::actionGroupName(monado::gambits::actionGroup(action)));
    }
}

// --- changes ---

void CGambitWin::refuse(const char* message) {
    mMessage = message;
    refresh();
    playUISound(5);
}

bool CGambitWin::isReadOnly() const {
    return monado::gambits::isReadOnlySlot(monado::gambits::getActiveLoadoutSlot(mCharId));
}

bool CGambitWin::refuseReadOnly() {
    if (!isReadOnly()) {
        return false;
    }
    refuse(readOnlyMessage());
    return true;
}

void CGambitWin::switchToEditableLoadout() {
    if (!isReadOnly()) {
        return;
    }
    changeLoadout(1);
    mMessage = "Switched to Loadout 1";
    refresh();
    flashRow();
    playUISound(3);
}

void CGambitWin::setColumn(int column) {
    column = std::clamp(column, static_cast<int>(COLUMN_CONDITION), static_cast<int>(COLUMN_ACTION));
    if (mColumn == column) {
        return;
    }
    mColumn = column;
    refresh();
    playUISound(2);
}

bool CGambitWin::setCondition(Condition condition) {
    if (refuseReadOnly()) {
        return false;
    }
    mCfg.rules[mRow - ROW_RULES].condition = condition;
    return true;
}

bool CGambitWin::setCondition2(Condition condition) {
    if (refuseReadOnly()) {
        return false;
    }
    mCfg.rules[mRow - ROW_RULES].condition2 = condition;
    return true;
}

bool CGambitWin::setAction(Action action) {
    if (refuseReadOnly()) {
        return false;
    }
    Rule& rule = mCfg.rules[mRow - ROW_RULES];
    if (rule.action == action) {
        return true;
    }
    if (rule.action == Action::None || action == Action::None) { // the first action switches the rule on
        rule.enabled = action != Action::None;
    }
    rule.action = action;
    return true;
}

void CGambitWin::changeValue(int delta) {
    if (mRow == ROW_LOADOUT) {
        constexpr int count = monado::gambits::kLoadoutCount;
        changeLoadout((monado::gambits::getActiveLoadoutSlot(mCharId) + delta + count) % count);
    } else if (mRow == ROW_PRESET) {
        mPreset = getNextPreset(mCharId, mPreset, delta);
    }
    refresh();
    playUISound(2);
}

void CGambitWin::changeLoadout(int slot) {
    commit();
    monado::gambits::setActiveLoadoutSlot(mCharId, slot);
    mCfg = monado::gambits::getCharacter(mCharId);
}

void CGambitWin::toggleRule() {
    if (refuseReadOnly()) {
        return;
    }
    Rule& rule = mCfg.rules[mRow - ROW_RULES];
    if (!rule.enabled && rule.action == Action::None) {
        refuse("Choose an action first");
        return;
    }
    rule.enabled = !rule.enabled;
    refresh();
    flashRow();
    playUISound(rule.enabled ? 3 : 6);
}

void CGambitWin::clearRule() {
    if (refuseReadOnly()) {
        return;
    }
    Rule& rule = mCfg.rules[mRow - ROW_RULES];
    if (rule == Rule{}) {
        refuse();
        return;
    }
    rule = Rule{};
    mMessage = "Rule cleared";
    refresh();
    flashRow();
    playUISound(6);
}

// The cursor stays on the rule.
void CGambitWin::moveRule(int delta) {
    if (refuseReadOnly()) {
        return;
    }
    const int from = mRow - ROW_RULES;
    const int to = from + delta;
    if (to < 0 || to >= monado::gambits::kMaxRules) {
        refuse();
        return;
    }
    std::swap(mCfg.rules[from], mCfg.rules[to]);
    moveCursor(mRow + delta);
}

void CGambitWin::applyPreset() {
    if (refuseReadOnly()) {
        return;
    }
    mCfg = monado::gambits::makePreset(mPreset, mCharId);
    if (mPreset == Preset::ClearAll) {
        mMessage = "All rules cleared";
    } else {
        mMessage = mPreset == Preset::CharacterDefault ? "Reset to default" : "Preset loaded";
    }
    refresh();
    flashRow();
    playUISound(3);
}

// --- input ---

CGambitWin::InputResult CGambitWin::handleInput(cf::CfPadData* pad) {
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
    const u32 switchBtn = classic ? PAD_INPUT_FLAG_CLASSIC_Y : PAD_INPUT_FLAG_2;
    const u32 clearBtn = classic ? PAD_INPUT_FLAG_CLASSIC_X : PAD_INPUT_FLAG_1;
    const u32 raiseBtn = classic ? PAD_INPUT_FLAG_CLASSIC_L : PAD_INPUT_FLAG_FS_C;
    const u32 lowerBtn = classic ? PAD_INPUT_FLAG_CLASSIC_R : PAD_INPUT_FLAG_FS_Z;

    const u32 allTurbo = PAD_INPUT_FLAG_DPAD | PAD_INPUT_FLAG_LSTICK | raiseBtn | lowerBtn;
    if ((turbo & allTurbo) != 0 || (pressed & (confirmBtn | cancelBtn | switchBtn | clearBtn)) != 0) {
        mMessage.clear();
    }
    if (mPicker != PICKER_NONE) {
        handlePickerInput(turbo, pressed, confirmBtn, cancelBtn, raiseBtn, lowerBtn);
        return INPUT_NONE;
    }

    if ((turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
        moveCursor(mRow - 1);
    } else if ((turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
        moveCursor(mRow + 1);
    } else if ((turbo & (PAD_INPUT_FLAG_LEFT | PAD_INPUT_FLAG_LSTICK_LEFT)) != 0) {
        isRuleRow() ? setColumn(mColumn - 1) : changeValue(-1);
    } else if ((turbo & (PAD_INPUT_FLAG_RIGHT | PAD_INPUT_FLAG_LSTICK_RIGHT)) != 0) {
        isRuleRow() ? setColumn(mColumn + 1) : changeValue(1);
    } else if ((pressed & cancelBtn) != 0) {
        close();
    } else if ((pressed & confirmBtn) != 0) {
        if (mRow == ROW_LOADOUT) {
            openPicker(PICKER_LOADOUT);
        } else if (mRow == ROW_PRESET) {
            applyPreset();
        } else if (!refuseReadOnly()) {
            openPicker(mColumn == COLUMN_ACTION ? PICKER_ACTION : PICKER_CONDITION);
        }
    } else if ((pressed & clearBtn) != 0) {
        if (isReadOnly() && mRow != ROW_LOADOUT) {
            switchToEditableLoadout();
        } else if (isRuleRow()) {
            clearRule();
        }
    } else if (isRuleRow()) {
        if ((pressed & switchBtn) != 0) {
            toggleRule();
        } else if ((turbo & raiseBtn) != 0) {
            moveRule(-1);
        } else if ((turbo & lowerBtn) != 0) {
            moveRule(1);
        }
    }
    return INPUT_NONE;
}

void CGambitWin::handlePickerInput(u32 turbo, u32 pressed, u32 confirmBtn, u32 cancelBtn, u32 previousBtn, u32 nextBtn) {
    if ((turbo & (PAD_INPUT_FLAG_UP | PAD_INPUT_FLAG_LSTICK_UP)) != 0) {
        movePicker(-1);
    } else if ((turbo & (PAD_INPUT_FLAG_DOWN | PAD_INPUT_FLAG_LSTICK_DOWN)) != 0) {
        movePicker(1);
    } else if ((pressed & cancelBtn) != 0) {
        closePicker();
        playUISound(6);
    } else if ((pressed & confirmBtn) != 0) {
        choose();
    } else if ((turbo & previousBtn) != 0) {
        movePickerGroup(-1);
    } else if ((turbo & nextBtn) != 0) {
        movePickerGroup(1);
    }
}
