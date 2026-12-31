#include "kyoshin/cf/EnhancedBdat.hpp"

#include "kyoshin/cf/object/CBattleState.hpp"
#include "kyoshin/plugin/BdatExtend.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monado/profiles.hpp"

#include <vector>

namespace cf::enhanced_bdat {
namespace {

std::vector<u8> sExtendedSkillTable;
CancelGemIds sCancelGemIds{};

struct GemRowSpec {
    const char* name;
    const char* cylinderName;
    const char* caption;
    u8 element;
    u8 rvsType;
    u16 maxVal;
    u8 lowers[6];
    u8 uppers[6];
    u16 CancelGemIds::* outField;
};

constexpr u8 kRvsTypeNumber = 1;
constexpr u8 kRvsTypePercent = 3;

constexpr GemRowSpec kCancelGemSpecs[] = {
    {
        "Cancel Power",
        "Cancel Power",
        "Boosts damage and healing of timed art cancels by $1.",
        cf::ELEMENT_FIRE,
        kRvsTypePercent,
        50,
        {5, 10, 15, 20, 25, 30},
        {8, 13, 18, 23, 28, 30},
        &CancelGemIds::cancelPower,
    },
    {
        "Cancel Recast",
        "Cancel Recast",
        "Reduces art cooldown on timed art cancels by $1.",
        cf::ELEMENT_WIND,
        kRvsTypePercent,
        35,
        {5, 8, 12, 16, 20, 25},
        {7, 11, 15, 19, 23, 25},
        &CancelGemIds::cancelRecast,
    },
    {
        "Cancel Gauge",
        "Cancel Gauge",
        "Increases Talent and Party Gauge on timed cancels by $1.",
        cf::ELEMENT_WATER,
        kRvsTypeNumber,
        25,
        {3, 5, 7, 10, 12, 15},
        {4, 6, 9, 11, 14, 15},
        &CancelGemIds::cancelGauge,
    },
    {
        "Physical Cancel",
        "Physical Cancel",
        "Allows chaining up to $1 consecutive Physical art cancels.",
        cf::ELEMENT_EARTH,
        kRvsTypeNumber,
        4,
        {1, 1, 2, 2, 3, 4},
        {1, 1, 2, 2, 3, 4},
        &CancelGemIds::physicalCancel,
    },
    {
        "Ether Cancel",
        "Ether Cancel",
        "Allows chaining up to $1 consecutive Ether art cancels.",
        cf::ELEMENT_ELECTRIC,
        kRvsTypeNumber,
        4,
        {1, 1, 2, 2, 3, 4},
        {1, 1, 2, 2, 3, 4},
        &CancelGemIds::etherCancel,
    },
};

void buildSkillListTable() {
    const BdatHeader* baseSkills = CBdat::getBaseFP("BTL_skilllist");
    if (baseSkills == nullptr) {
        return;
    }

    monado::bdat::TableExtender ext(baseSkills);
    if (!ext.isValid()) {
        return;
    }

    // Use row 1 (Fire weapon skill) as a safe template for any auxiliary columns menus expect.
    const s32 templateRow = static_cast<s32>(CBdat::getRowBase(baseSkills));

    for (const auto& spec : kCancelGemSpecs) {
        auto row = ext.addRowFrom(templateRow);
        sCancelGemIds.*(spec.outField) = static_cast<u16>(row.rowId());
        row.setString("name", spec.name)
            .setString("cylinder_name", spec.cylinderName)
            .setString("rvs_caption", spec.caption)
            .setU8("atr_type", spec.element)
            .setU8("attach", 1) // SKILL_FITS_WEAPON
            .setU8("accum", 1)
            .setU8("val_type", 0)
            .setU8("rvs_type", spec.rvsType)
            .setU16("rvs_status", 0) // Read directly from CBattleState::mGems to avoid mStatusBits overflow
            .setU16("max", spec.maxVal)
            .setU16("money", 1500)
            .setU8("lower_E", spec.lowers[0])
            .setU8("upper_E", spec.uppers[0])
            .setU8("lower_D", spec.lowers[1])
            .setU8("upper_D", spec.uppers[1])
            .setU8("lower_C", spec.lowers[2])
            .setU8("upper_C", spec.uppers[2])
            .setU8("lower_B", spec.lowers[3])
            .setU8("upper_B", spec.uppers[3])
            .setU8("lower_A", spec.lowers[4])
            .setU8("upper_A", spec.uppers[4])
            .setU8("lower_S", spec.lowers[5])
            .setU8("upper_S", spec.uppers[5])
            .setU8("percent_E", 100)
            .setU8("percent_D", 100)
            .setU8("percent_C", 100)
            .setU8("percent_B", 100)
            .setU8("percent_A", 100)
            .setU8("percent_S", 100);
    }

    sExtendedSkillTable = ext.build();
    if (!sExtendedSkillTable.empty()) {
        CBdat::setTableOverride("BTL_skilllist", reinterpret_cast<BdatHeader*>(sExtendedSkillTable.data()));
    } else {
        sCancelGemIds = CancelGemIds{};
    }
}

} // namespace

void registerAll() {
    CBdat::clearTableOverrides();
    sExtendedSkillTable.clear();
    sCancelGemIds = CancelGemIds{};

    if (!monado::profiles::isEnhanced()) {
        return;
    }

    buildSkillListTable();
}

const CancelGemIds& getCancelGemIds() {
    return sCancelGemIds;
}

} // namespace cf::enhanced_bdat
