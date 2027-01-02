#include "kyoshin/cf/EnhancedBdat.hpp"

#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/GemRegistry.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"
#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monado/profiles.hpp"

#include <revolution/OS.h>
#include <string>

namespace cf::enhanced_bdat {
namespace {

std::vector<u8> sExtendedSkillTable;
std::vector<u8> sExtendedPassiveSkillHelpTable;
std::vector<u8> sExtendedArtsTable;
std::vector<u8> sExtendedPassiveSkillTable;

void buildSkillListTable() {
    const BdatHeader* baseSkills = CBdat::getBaseFP("BTL_skilllist");
    if (baseSkills == nullptr) {
        return;
    }

    monado::bdat::TableExtender ext(baseSkills);
    if (!ext.isValid()) {
        return;
    }
    if (ext.nextRowId() > gems::kFirstId) {
        OSReport("Enhanced gems: BTL_skilllist already has the row %u\n", gems::kFirstId);
        return;
    }

    // Row 1 (a weapon skill of the element fire) has what the menus expect in the other columns.
    const s32 templateRow = static_cast<s32>(CBdat::getRowBase(baseSkills));

    for (const gems::GemSpec& gem : gems::kGems) {
        // The numbers of the gems are fixed, so there are empty rows in between.
        while (ext.nextRowId() < static_cast<u16>(gem.id)) {
            ext.addRow();
        }
        auto row = ext.addRowFrom(templateRow);
        row.setString("name", gem.name)
            .setString("cylinder_name", gem.name)
            .setString("rvs_caption", gem.caption)
            .setU8("atr_type", gem.element)
            .setU8("attach", 1) // SKILL_FITS_WEAPON
            .setU8("accum", 1)
            .setU8("val_type", 0)
            .setU8("rvs_type", static_cast<u8>(gem.format))
            .setU16("rvs_status", 0) // no status: GemRegistry.hpp has the effect
            .setU16("max", gem.maxValue)
            .setU16("money", 1500);
        static constexpr char kRanks[gems::kRankCount + 1] = "EDCBAS";
        for (size_t i = 0; i < gems::kRankCount; i++) {
            const std::string rank(1, kRanks[i]);
            row.setU8(("lower_" + rank).c_str(), gem.lowest[i])
                .setU8(("upper_" + rank).c_str(), gem.highest[i])
                .setU8(("percent_" + rank).c_str(), 100);
        }
    }

    sExtendedSkillTable = ext.build();
    if (!sExtendedSkillTable.empty()) {
        CBdat::setTableOverride("BTL_skilllist", reinterpret_cast<BdatHeader*>(sExtendedSkillTable.data()));
    }
}

} // namespace

void rebuildBuffListTable() {
    const BdatHeader* baseBuffs = CBdat::getBaseFP("BTL_bufflist");
    BdatHeader* extended = cf::custom_statuses::rebuildBuffListTable(baseBuffs, monado::profiles::isEnhanced());
    CBdat::setTableOverride("BTL_bufflist", extended);
    if (cf::CfBdat::spBtlBuffListFileData != nullptr) {
        cf::CfBdat::spBtlBuffListFileData = CBdat::getInstance()->getFP("BTL_bufflist");
    }
}

void rebuildPassiveSkillHelpTable() {
    if (!monado::profiles::isEnhanced()) {
        CBdat::setTableOverride("MNU_PSskil", nullptr);
        sExtendedPassiveSkillHelpTable.clear();
        return;
    }
    if (!sExtendedPassiveSkillHelpTable.empty()) {
        CBdat::setTableOverride("MNU_PSskil", reinterpret_cast<BdatHeader*>(sExtendedPassiveSkillHelpTable.data()));
        return;
    }
    const BdatHeader* baseHelp = CBdat::getBaseFP("MNU_PSskil");
    const BdatHeader* basePsvSkills = CBdat::getBaseFP("BTL_PSVskill");
    sExtendedPassiveSkillHelpTable = patchPassiveSkillHelpTable(baseHelp, basePsvSkills, true);
    if (!sExtendedPassiveSkillHelpTable.empty()) {
        CBdat::setTableOverride("MNU_PSskil", reinterpret_cast<BdatHeader*>(sExtendedPassiveSkillHelpTable.data()));
    }
}

void registerAll() {
    CBdat::clearTableOverrides();
    sExtendedSkillTable.clear();
    sExtendedPassiveSkillHelpTable.clear();
    sExtendedArtsTable.clear();
    sExtendedPassiveSkillTable.clear();
    cf::custom_statuses::resetHelpShown();
    // In either kind of profile, so that the list does not depend on the profiles played before. Only Enhanced ones
    // give them ids, without which they cannot be applied.
    cf::topple_lockout::registerBuiltinStatuses();

    if (!monado::profiles::isEnhanced()) {
        cf::custom_statuses::rebuildBuffListTable(nullptr, false);
        return;
    }

    buildSkillListTable();
    sExtendedArtsTable = patchPoisonArts(CBdat::getBaseFP("pc_arts"), true);
    if (!sExtendedArtsTable.empty()) {
        CBdat::setTableOverride("pc_arts", reinterpret_cast<BdatHeader*>(sExtendedArtsTable.data()));
    }
    sExtendedPassiveSkillTable = patchChainSkills(CBdat::getBaseFP("BTL_PSVskill"), true);
    if (!sExtendedPassiveSkillTable.empty()) {
        CBdat::setTableOverride("BTL_PSVskill", reinterpret_cast<BdatHeader*>(sExtendedPassiveSkillTable.data()));
    }
    rebuildBuffListTable();
}

bool hasGems() { return !sExtendedSkillTable.empty(); }

std::vector<u16> getGemIdsOfElement(u8 element) {
    return hasGems() ? gems::getIdsOfElement(element) : std::vector<u16>{};
}

} // namespace cf::enhanced_bdat
