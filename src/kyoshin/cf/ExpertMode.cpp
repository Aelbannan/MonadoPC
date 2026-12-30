// See ExpertMode.hpp.

#include "kyoshin/cf/ExpertMode.hpp"

#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/plugin/ocBdat.hpp"
#include "monado/profiles.hpp"

#include <algorithm>

namespace cf {
namespace expert_mode {
namespace {

namespace rules = monado::expert_mode;

rules::State s_state{};

rules::LevelExp getLevelExp() {
    rules::LevelExp table{};
    for (int level = 2; level <= rules::kMaxLevel; level++) {
        table[level] = getBdatStringColumnValue(CfBdat::spBtlGrowListFileData, "level_exp", level).w;
    }
    return table;
}

bool isCharacter(int character) { return character >= CHARA_SHULK && character <= CHARA_FIORA_MECHON; }

// With the values of the one in the field, who may have changed meanwhile
CtrlObjectParamEntry* getEntry(int character) {
    CtrlObjectParamEntry* entry = CtrlObjectParamWork::getCharEntry(character);
    entry->copyParamFromActor();
    return entry;
}

rules::Progress getProgress(CtrlObjectParamEntry* entry) {
    return {static_cast<int>(entry->getTableLevel()), entry->mParam.getExp()};
}

} // namespace

bool isEnabled() { return monado::profiles::isEnhanced(); }

const rules::State& getState() { return s_state; }

void setState(const rules::State& state) { s_state = state; }

bool reachLevel(int character, int level) {
    return character < 0 || character >= rules::kMaxCharacters || rules::noteReached(s_state[character], level);
}

void forgetHighestLevel(int character) { s_state[character].highestLevel = 0; }

void moveReserve(int from, int to) {
    rules::addReserve(s_state[to], s_state[from].reserve);
    s_state[from].reserve = 0;
}

void gainReward(CtrlObjectParamEntry* entry, u32 exp, u32 ap, u32 sp) {
    if (!isEnabled() || !monado::profiles::getOptions().keepsRewards || !isCharacter(entry->mCharaId)) {
        entry->gainExpApSp(exp, ap, sp);
        return;
    }
    if (entry->mCharaId == CHARA_FIORA && CfGameManager::getStoryProgress() >= 0x1D) {
        return; // as in gainExpApSp
    }
    if (entry->mCharaId == CHARA_FIORA_MECHON && CfGameManager::getStoryProgress() < 0x1D &&
        !CfGameManager::isCharJoined(CHARA_FIORA_MECHON)) {
        return; // Fiora gets it now, and brings it along: moveReserve
    }
    rules::addReserve(s_state[entry->mCharaId], exp);
    if (ap != 0 || sp != 0) {
        entry->gainExpApSp(0, ap, sp);
    }
}

int getLevel(int character) { return static_cast<int>(getEntry(character)->getTableLevel()); }

int getLowestLevel(int character) {
    return std::max<int>(getBdatStringColumnValue(CfBdat::spBtlPcListFileData, "lv", character).b, 1);
}

Preview getPreview(int character, int level) {
    Preview preview;
    if (!isCharacter(character)) {
        return preview;
    }
    CtrlObjectParamEntry* entry = getEntry(character);
    rules::Progress progress = getProgress(entry);
    preview.reserve = s_state[character].reserve;
    preview.isPossible = level >= getLowestLevel(character) &&
                         rules::moveTo(getLevelExp(), level, progress, preview.reserve);

    constexpr f32 kMaxHp = 9999.0f; // as in CActorParam::updateStats
    const CActorStats current = *entry->mParam.getCurrentStats();
    preview.stats = {static_cast<int>(current.maxHp), current.str, current.eth, current.agi};
    if (preview.isPossible && level != static_cast<int>(entry->getTableLevel())) {
        // Armour and skills add to the stats of the level, and a share of the sum
        const CActorStats before = *entry->mParam.getTableStats();
        const CActorStats after = entry->getStatsAt(level);
        const CActorStatRates rates = *entry->mParam.getRateBonus2();
        const auto change = [](int& value, f32 from, f32 to, int rate) {
            value += static_cast<int>((to - from) * static_cast<f32>(100 + rate) / 100.0f);
        };
        const f32 hp = (entry->mParam.mTotalStats.maxHp + after.maxHp - before.maxHp) * static_cast<f32>(100 + rates.maxHp) / 100.0f;
        preview.stats.hp = static_cast<int>(std::clamp(hp, 0.0f, kMaxHp) + 0.5f); // the current one may be cut off
        change(preview.stats.strength, before.str, after.str, rates.str);
        change(preview.stats.ether, before.eth, after.eth, rates.eth);
        change(preview.stats.agility, before.agi, after.agi, rates.agi);
    }
    return preview;
}

bool changeLevel(int character, int level) {
    if (!isCharacter(character) || level < getLowestLevel(character)) {
        return false;
    }
    CtrlObjectParamEntry* entry = getEntry(character);
    const rules::LevelExp table = getLevelExp();
    rules::Character& state = s_state[character];
    rules::Progress progress = getProgress(entry);
    const int before = progress.level;
    if (!rules::moveTo(table, level, progress, state.reserve)) {
        return false;
    }
    if (level == before) {
        return true;
    }
    if (level < before) {
        rules::noteLowered(state, before);
    }
    entry->changeLevel(static_cast<u16>(level), rules::getExpUpTo(table, level), progress.exp);
    for (int reached = before + 1; reached <= level; reached++) {
        if (reachLevel(character, reached)) {
            entry->addLinkPoints(1);
        }
    }
    return true;
}

} // namespace expert_mode
} // namespace cf
