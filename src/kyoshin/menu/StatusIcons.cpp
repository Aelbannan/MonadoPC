// See StatusIcons.hpp.

#include "kyoshin/menu/StatusIcons.hpp"

#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/menu/PageDrawing.hpp"
#include "monado/config.hpp"
#include "monado/profiles.hpp"

#include <cwchar>

namespace status_icons {
namespace {

constexpr u16 kHeldStatusIcon = 0x13D; // of an aura, as in the original

TPLPalette* findIcon(u32 id, bool isHeld) {
    if (TPLPalette* custom = cf::custom_statuses::getCustomIconTpl(id)) return custom;
    const u16 icon = isHeld ? kHeldStatusIcon : BdatGetU16Direct(::cf::CfBdat::spBtlBuffListFileData, "icon", id);
    return icon != 0 ? page_drawing::getCommonPicture(MakeTplNameSysFile(icon)) : nullptr;
}

Status toStatus(const cf::CBattleStateEntry& entry) {
    return {entry.mId, entry.mTime, entry.mTimeLeft, (entry.mFlags & cf::CBattleStateEntry::FLAG_NO_TIME_LIMIT) == 0};
}

// The one that ends last
std::optional<Status> findStatus(cf::CfObjectActor* actor, u32 id) {
    std::vector<Status> found;
    for (const cf::CBattleStateEntry& entry : actor->mStatus.entries) {
        if (id != 0 && entry.mId == id) addStatus(found, toStatus(entry));
    }
    return found.empty() ? std::nullopt : std::optional(found.front());
}

void addEntry(std::vector<Status>& row, const cf::CBattleStateEntry* entry) {
    if (entry->mId != 0 && !isSilent(*entry) && !isInMark(entry->mId) && findIcon(entry->mId, false) != nullptr) {
        addStatus(row, toStatus(*entry));
    }
}

void drawIcon(const Status& status, bool isHeld, f32 x, f32 y, f32 width, f32 height, u8 alpha) {
    constexpr page_drawing::Style dark = {0x00000000, 0x5A5A5AFF, 0xFFFFFFFF, 0xFFFFFFFF};
    if (isBlinkedOff(status)) alpha = static_cast<u8>(alpha / 4);
    TPLPalette* icon = findIcon(status.id, isHeld);
    const f32 over = getPartOver(status);
    if (over > 0.0f) page_drawing::drawPicture(icon, x, y, width, height, alpha, dark);
    page_drawing::drawPictureSector(icon, x, y, width, height, over, alpha, page_drawing::kPlain);
}

// Those of the pictures
u32 getStepColor(Step step) {
    switch (step) {
    case Step::Daze: return 0xFFE65AFF;
    case Step::Sleep: return 0xB070FFFF;
    case Step::Topple: return 0x62D45AFF;
    case Step::Crushed: return 0xD96A10FF;
    case Step::Break: return 0xFF62D0FF;
    case Step::None: break;
    }
    return 0xFFFFFFFF;
}

void drawPlus(f32 x, f32 y, f32 arm, u8 alpha) {
    const f32 half = arm * 0.32f, edge = 0.7f;
    for (const f32 more : {edge, 0.0f}) { // a dark edge behind it, as the digits have
        const u32 color = more > 0.0f ? 0x000000FF : 0xFFFFFFFF;
        page_drawing::drawRect(x - arm - more, y - half - more, 2.0f * (arm + more), 2.0f * (half + more), color, alpha);
        page_drawing::drawRect(x - half - more, y - arm - more, 2.0f * (half + more), 2.0f * (arm + more), color, alpha);
    }
}

void drawRow(const std::vector<Status>& row, f32 x, f32 y, f32 size, f32 iconHeight, f32 step, u32 heldId, u8 alpha,
             int maxIcons = kRowIcons) {
    const int hidden = getHiddenCount(row.size(), maxIcons);
    const int count = static_cast<int>(row.size()) - hidden;
    for (int i = 0; i < count; i++) {
        const Status& status = row[static_cast<size_t>(i)];
        drawIcon(status, status.id == heldId, x + step * static_cast<f32>(i), y, size, iconHeight, alpha);
    }
    if (hidden > 0) {
        // In the font of the level, which has no plus
        const f32 height = size * 0.6f, arm = height * 0.19f, middle = y + iconHeight * 0.6f;
        const f32 left = x + step * static_cast<f32>(count) + 1.0f, right = left + arm * 2.0f;
        drawPlus(left + arm, middle, arm, alpha);
        page_drawing::drawNumber(static_cast<u32>(hidden), right + 1.0f, middle, height, page_drawing::kPlain, alpha,
                                 page_drawing::Align::Left, CUICfManager::getBattleFont03());
    }
}

// The buffs above the debuffs
void drawRows(const Rows& rows, f32 x, f32 y, f32 width, f32 height, u8 alpha) {
    constexpr f32 kGap = 1.0f;
    drawRow(rows.buffs, x, y, width, height, width + kGap, rows.heldId, alpha);
    drawRow(rows.debuffs, x, y + height + kGap, width, height, width + kGap, 0, alpha);
}

} // namespace

bool isDetailed() {
    switch (monado::config::getDetailedStatusIcons()) {
    case monado::config::DetailedStatusIcons::On: return true;
    case monado::config::DetailedStatusIcons::Off: return false;
    case monado::config::DetailedStatusIcons::Enhanced: break;
    }
    return monado::profiles::isEnhanced();
}

bool isSilent(const cf::CBattleStateEntry& entry) {
    const bool isCustom = entry.mId >= cf::BATTLE_STATUS_VANILLA_COUNT || entry.mGroup >= cf::BATTLE_STATUS_VANILLA_COUNT;
    return isCustom ? (entry.mFlags & cf::CBattleStateEntry::FLAG_SILENT) != 0
                    : entry.mFlags == cf::CBattleStateEntry::FLAG_SILENT;
}

bool isInMark(u32 id) {
    return id == cf::BATTLE_STATUS_FAINT || id == cf::BATTLE_STATUS_DOWN || id == cf::BATTLE_STATUS_BREAK ||
           (id != 0 && (id == cf::topple_lockout::getCrushedStatusId() || id == cf::topple_lockout::getUnstoppableStatusId()));
}

Mark getMark(cf::CfObjectActor* actor) {
    Mark mark;
    const u32 crushed = cf::topple_lockout::getCrushedStatusId();
    Steps steps;
    steps.isDazed = actor->isStatusActive(cf::BATTLE_STATUS_FAINT);
    steps.isAsleep = actor->isStatusActive(cf::BATTLE_STATUS_SLEEP);
    steps.isToppled = actor->isStatusActive(cf::BATTLE_STATUS_DOWN);
    steps.isCrushed = cf::topple_lockout::isCrushed(actor);
    steps.isBroken = actor->isStatusActive(cf::BATTLE_STATUS_BREAK);
    mark.step = getStep(steps);
    switch (mark.step) {
    case Step::Daze: mark.stepStatus = findStatus(actor, cf::BATTLE_STATUS_FAINT); break;
    case Step::Sleep: mark.stepStatus = findStatus(actor, cf::BATTLE_STATUS_SLEEP); break;
    case Step::Topple: mark.stepStatus = findStatus(actor, cf::BATTLE_STATUS_DOWN); break;
    case Step::Crushed: mark.stepStatus = findStatus(actor, crushed); break;
    case Step::Break: mark.stepStatus = findStatus(actor, cf::BATTLE_STATUS_BREAK); break;
    case Step::None: break;
    }
    if (cf::topple_lockout::isUnstoppable(actor)) {
        mark.unstoppable = findStatus(actor, cf::topple_lockout::getUnstoppableStatusId());
    }
    return mark;
}

Rows getRows(cf::CfObjectActor* actor) {
    Rows rows;
    for (int i = 0; i < 0x20; i++) {
        addEntry(rows.buffs, actor->getBuffEntry(i));
        addEntry(rows.debuffs, actor->getDebuffEntry(i));
    }
    if (actor->mHeldStatusId != 0) {
        rows.heldId = static_cast<u32>(actor->mHeldStatusId);
        addStatus(rows.buffs, findStatus(actor, rows.heldId).value_or(Status{static_cast<u16>(rows.heldId), 0.0f, 0.0f, false}));
    }
    return rows;
}

bool hasOwnMark(const Mark& mark) {
    return (isDetailed() && mark.step != Step::None) || mark.step == Step::Crushed || mark.unstoppable.has_value();
}

void drawMark(const Mark& mark, u8 alpha) {
    using namespace page_drawing;
    constexpr f32 kStepRing = 16.6f, kStepWidth = 1.8f, kLockoutRing = 20.0f, kLockoutWidth = 1.5f; // the outer radii
    const auto draw = [&](const char* name, f32 size, const Style& style = kPlain) {
        drawPicture(getCommonPicture(name), size * -0.5f, size * -0.5f, size, size, alpha, style);
    };
    // Both run out clockwise, and a faint ring stays where they were
    const auto drawTime = [&](const Status& status, f32 outer, f32 width, u32 color) {
        const f32 over = getPartOver(status);
        drawRing(0.0f, 0.0f, outer - width, outer, 0.0f, over, color, static_cast<u8>(alpha / 5));
        drawRing(0.0f, 0.0f, outer - width, outer, over, 1.0f, color, alpha);
    };
    const bool hasStepRing = isDetailed() && mark.stepStatus && mark.stepStatus->hasLimit;
    if (hasStepRing || mark.unstoppable) {
        drawRing(0.0f, 0.0f, 0.0f, mark.unstoppable ? kLockoutRing : kStepRing, 0.0f, 1.0f, 0x100C08A0, alpha);
    }
    if (mark.unstoppable) {
        drawTime(*mark.unstoppable, kLockoutRing, kLockoutWidth, 0xFFD048FF);
    }
    if (hasStepRing) {
        drawTime(*mark.stepStatus, kStepRing, kStepWidth, getStepColor(mark.step));
    }
    constexpr f32 kStepSize = 26.0f;
    switch (mark.step) {
    case Step::Daze: draw("mf71_btl00_pnmk00.tpl", kStepSize); break;
    case Step::Sleep: draw("mf71_btl00_pnmk01.tpl", kStepSize); break;
    case Step::Topple: draw("mf71_btl00_pnmk02.tpl", kStepSize); break;
    case Step::Break: draw("mf71_btl00_pnmk03.tpl", kStepSize); break;
    case Step::Crushed: // the fist of the item categories on a flash, in the orange that the other steps do not have
        draw("mf00_reg00_winef01.tpl", 34.0f, {0xFF5A1400, 0xFF9628FF, 0xFFFFFFFF, 0xFFFFFFFF});
        draw("mf00_reg20_cat03.tpl", 21.0f, {0x5A0A0000, 0xFFBE5AFF, 0xFFFFFFFF, 0xFFFFFFFF});
        break;
    case Step::None: // the arrow for Topple, crossed out
        draw("mf71_btl02_pnmk00.tpl", 23.0f);
        draw("mf00_icon00.tpl", 29.0f, {0x3C000000, 0xEB3C28FF, 0xFFFFFFFF, 0xFFFFFFFF});
        break;
    }
}

// Between the level and the mark, above the name
void drawEnemyRows(const Rows& rows, u8 alpha) { drawRows(rows, -26.0f, -104.0f, 17.0f, 17.0f, alpha); }

void drawNameplateRow(const Rows& rows, f32 left, f32 right, f32 y, f32 size, u8 alpha, int maxPlaces) {
    const f32 step = size + 1.0f;
    // Show all icons when they fit in `maxPlaces`; only reserve a slot for "+N" when overflowing.
    const auto limitFor = [maxPlaces](size_t count) {
        return static_cast<int>(count) <= maxPlaces ? maxPlaces : std::max(maxPlaces - 1, 1);
    };
    const int buffLimit = limitFor(rows.buffs.size());
    const int debuffLimit = limitFor(rows.debuffs.size());
    drawRow(rows.buffs, left, y, size, size, step, rows.heldId, alpha, buffLimit);
    const int hidden = getHiddenCount(rows.debuffs.size(), debuffLimit);
    // The number of those left out takes about the place of an icon
    const int places = static_cast<int>(rows.debuffs.size()) - hidden + (hidden > 0 ? 1 : 0);
    drawRow(rows.debuffs, right - step * static_cast<f32>(places) + 1.0f, y, size, size, step, 0, alpha, debuffLimit);
}

// Between the HP and the top of the panel, left of the face. The pictures are higher than wide, for the small arrow on top
void drawPartyRows(const Rows& rows, u8 alpha) { drawRows(rows, -35.0f, -20.0f, 16.0f, 18.3f, alpha); }

} // namespace status_icons
