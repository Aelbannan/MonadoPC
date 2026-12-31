#include "monado/gambits.hpp"

#include <cctype>
#include <cstdlib>
#include <mutex>

namespace monado {
namespace gambits {
namespace {

constexpr uint16_t kCharShulk = 1;
constexpr uint16_t kCharReyn = 2;
constexpr uint16_t kCharFiora = 3;
constexpr uint16_t kCharDunban = 4;
constexpr uint16_t kCharSharla = 5;
constexpr uint16_t kCharRiki = 6;
constexpr uint16_t kCharMelia = 7;
constexpr uint16_t kCharSeven = 8;

std::mutex g_mutex;
bool g_initialized = false;
ActiveState g_state{};

void ensureInitializedLocked() {
    if (!g_initialized) {
        g_state = makeDefaultState();
        g_initialized = true;
    }
}

bool isMonadoAction(Action a) {
    return a >= Action::MonadoShield && a <= Action::MonadoBuster;
}

bool isShulkOnlyAction(Action a) {
    return isMonadoAction(a) || a == Action::RoleBattleSoul;
}

bool isMeliaOnlyAction(Action a) {
    return a == Action::RoleReflection || a == Action::RoleSummonBuff ||
           a == Action::RoleSummonDot || a == Action::RoleBurstArt;
}

bool isMeliaCondition(Condition c) {
    return c == Condition::OrbsZeroOrOne || c == Condition::OrbsTwo ||
           c == Condition::OrbsThree || c == Condition::InElementalBurst;
}

struct JsonReader {
    const char* p;
    const char* end;

    void skipWs() {
        while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
    }

    char peek() {
        skipWs();
        return (p < end) ? *p : '\0';
    }

    bool consume(char ch) {
        skipWs();
        if (p < end && *p == ch) {
            ++p;
            return true;
        }
        return false;
    }

    bool readInt(int& out) {
        skipWs();
        if (p >= end) return false;
        char* next = nullptr;
        long val = std::strtol(p, &next, 10);
        if (next == p) return false;
        p = next;
        out = static_cast<int>(val);
        return true;
    }

    bool readString(std::string& out) {
        if (!consume('"')) return false;
        out.clear();
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) {
                ++p;
            }
            out.push_back(*p++);
        }
        return consume('"');
    }

    bool readConfig(CharacterConfig& out) {
        CharacterConfig cfg{};
        int modeVal = 0;
        if (!consume('[') || !readInt(modeVal) || !consume(',') || !consume('[')) {
            return false;
        }
        if (modeVal >= 0 && modeVal < static_cast<int>(Mode::Count)) {
            cfg.mode = static_cast<Mode>(modeVal);
        }
        int ruleIdx = 0;
        if (!consume(']')) {
            while (true) {
                int en = 0, condVal = 0, actVal = 0;
                if (!consume('[') || !readInt(en) || !consume(',') ||
                    !readInt(condVal) || !consume(',') || !readInt(actVal) ||
                    !consume(']')) {
                    return false;
                }
                if (ruleIdx < kMaxRules) {
                    const Condition c = static_cast<Condition>(condVal);
                    const Action a = static_cast<Action>(actVal);
                    if (condVal >= 0 && condVal < static_cast<int>(Condition::Count) &&
                        actVal >= 0 && actVal < static_cast<int>(Action::Count) &&
                        isValidCondition(c) && isValidAction(a)) {
                        cfg.rules[ruleIdx] = Rule{en != 0, c, a};
                    }
                    ++ruleIdx;
                }
                if (consume(']')) break;
                if (!consume(',')) return false;
            }
        }
        if (!consume(']')) return false;
        out = cfg;
        return true;
    }
};

void appendConfigJson(std::string& json, const CharacterConfig& cfg) {
    json += "[";
    json += std::to_string(static_cast<int>(cfg.mode));
    json += ",[";
    // Trim only trailing blank rules so interior gaps keep their exact slot indices on reload.
    int lastNonEmpty = -1;
    for (int i = kMaxRules - 1; i >= 0; --i) {
        const Rule& r = cfg.rules[i];
        if (r.enabled || r.condition != Condition::Always || r.action != Action::None) {
            lastNonEmpty = i;
            break;
        }
    }
    for (int i = 0; i <= lastNonEmpty; ++i) {
        const Rule& r = cfg.rules[i];
        if (i != 0) json += ',';
        json += "[" + std::to_string(r.enabled ? 1 : 0) + "," +
                std::to_string(static_cast<int>(r.condition)) + "," +
                std::to_string(static_cast<int>(r.action)) + "]";
    }
    json += "]]";
}

} // namespace

const char* modeName(Mode mode) {
    switch (mode) {
    case Mode::SmartDefault: return "Smart AI";
    case Mode::Custom:       return "Custom Gambits";
    case Mode::Vanilla:      return "Vanilla AI";
    default:                 return "Smart AI";
    }
}

const char* conditionName(Condition cond) {
    switch (cond) {
    case Condition::Always:              return "Always";
    case Condition::VisionAny:           return "Any Vision";
    case Condition::VisionTalent:        return "White Vision";
    case Condition::VisionPhysical:      return "Red Vision";
    case Condition::VisionEther:         return "Blue Vision";
    case Condition::VisionOnSelf:        return "Vision on Self";
    case Condition::AllyHpBelow50:       return "Ally HP < 50%";
    case Condition::AllyHpBelow75:       return "Ally HP < 75%";
    case Condition::SelfHpBelow50:       return "Self HP < 50%";
    case Condition::SelfHpAbove75:       return "Self HP >= 75%";
    case Condition::EnemyIsMechon:       return "Enemy: Mechon";
    case Condition::EnemyHasSpikeOrAura: return "Enemy: Spike/Aura";
    case Condition::EnemyHasBuff:        return "Enemy: Buffed";
    case Condition::EnemyHasBreak:       return "Enemy: Break";
    case Condition::EnemyHasTopple:      return "Enemy: Toppled";
    case Condition::EnemyNotToppled:     return "Enemy: Not Toppled";
    case Condition::EnemyHpBelow25:      return "Enemy HP < 25%";
    case Condition::HoldingAggro:        return "Holding Aggro";
    case Condition::NotHoldingAggro:     return "No Aggro";
    case Condition::BehindTarget:        return "Behind Enemy";
    case Condition::BesideTarget:        return "Beside Enemy";
    case Condition::TpFull:              return "Talent Full";
    case Condition::TpBelow50:           return "Talent < 50%";
    case Condition::ComboActive:         return "Combo Ready";
    case Condition::OrbsZeroOrOne:       return "Elementals < 2";
    case Condition::OrbsTwo:             return "Elementals == 2";
    case Condition::OrbsThree:           return "Elementals == 3";
    case Condition::InElementalBurst:    return "Elemental Burst";
    default:                             return "Always";
    }
}

const char* actionName(Action action) {
    switch (action) {
    case Action::None:              return "---";
    case Action::RoleHeal:          return "Any Heal Art";
    case Action::RoleCureDebuff:    return "Cure Debuffs";
    case Action::RoleBreak:         return "Any Break Art";
    case Action::RoleTopple:        return "Any Topple Art";
    case Action::RoleDaze:          return "Any Daze Art";
    case Action::RoleAggroUp:       return "Aggro / Taunt";
    case Action::RoleAggroDown:     return "Shed Aggro";
    case Action::RoleAura:          return "Any Aura Art";
    case Action::RoleDebuff:        return "Debuff / DoT";
    case Action::RoleBackArt:       return "Back Art";
    case Action::RoleSideArt:       return "Side Art";
    case Action::RoleComboStarter:  return "Combo Starter";
    case Action::RoleComboFinisher: return "Combo Finisher";
    case Action::RoleBattleSoul:    return "Battle Soul";
    case Action::RoleReflection:    return "Reflection";
    case Action::RoleSummonBuff:    return "Summon Buff";
    case Action::RoleSummonDot:     return "Summon DoT";
    case Action::RoleBurstArt:      return "Burst Art";
    case Action::RoleAttackArt:     return "Any Attack Art";
    case Action::ArtSlot0:          return "Art Slot 1";
    case Action::ArtSlot1:          return "Art Slot 2";
    case Action::ArtSlot2:          return "Art Slot 3";
    case Action::ArtSlot3:          return "Art Slot 4";
    case Action::ArtSlot4:          return "Art Slot 5";
    case Action::ArtSlot5:          return "Art Slot 6";
    case Action::ArtSlot6:          return "Art Slot 7";
    case Action::ArtSlot7:          return "Art Slot 8";
    case Action::TalentArt:         return "Talent Art";
    case Action::MonadoShield:      return "Monado Shield";
    case Action::MonadoSpeed:       return "Monado Speed";
    case Action::MonadoEnchant:     return "Monado Enchant";
    case Action::MonadoPurge:       return "Monado Purge";
    case Action::MonadoEater:       return "Monado Eater";
    case Action::MonadoArmour:      return "Monado Armour";
    case Action::MonadoCyclone:     return "Monado Cyclone";
    case Action::MonadoBuster:      return "Monado Buster";
    case Action::MoveBehind:        return "Move Behind";
    case Action::MoveBeside:        return "Move Beside";
    default:                        return "---";
    }
}

const char* presetName(Preset preset) {
    switch (preset) {
    case Preset::CharacterDefault: return "Reset to Default";
    case Preset::SmartShulk:       return "Smart Shulk";
    case Preset::DotMelia:         return "DoT Melia";
    case Preset::SupportHealer:    return "Support / Heal";
    case Preset::TankAggro:        return "Tank / Aggro";
    case Preset::ClearAll:         return "Clear All";
    default:                       return "Reset to Default";
    }
}

ConditionGroup conditionGroup(Condition cond) {
    switch (cond) {
    case Condition::Always:
        return ConditionGroup::General;
    case Condition::VisionAny:
    case Condition::VisionTalent:
    case Condition::VisionPhysical:
    case Condition::VisionEther:
    case Condition::VisionOnSelf:
        return ConditionGroup::Visions;
    case Condition::AllyHpBelow50:
    case Condition::AllyHpBelow75:
    case Condition::SelfHpBelow50:
    case Condition::SelfHpAbove75:
        return ConditionGroup::Health;
    case Condition::EnemyIsMechon:
    case Condition::EnemyHasSpikeOrAura:
    case Condition::EnemyHasBuff:
    case Condition::EnemyHasBreak:
    case Condition::EnemyHasTopple:
    case Condition::EnemyNotToppled:
    case Condition::EnemyHpBelow25:
        return ConditionGroup::Enemy;
    case Condition::HoldingAggro:
    case Condition::NotHoldingAggro:
    case Condition::BehindTarget:
    case Condition::BesideTarget:
        return ConditionGroup::PositionAggro;
    case Condition::TpFull:
    case Condition::TpBelow50:
    case Condition::ComboActive:
        return ConditionGroup::TalentCombo;
    case Condition::OrbsZeroOrOne:
    case Condition::OrbsTwo:
    case Condition::OrbsThree:
    case Condition::InElementalBurst:
        return ConditionGroup::Elementals;
    default:
        return ConditionGroup::General;
    }
}

const char* conditionGroupName(ConditionGroup group) {
    switch (group) {
    case ConditionGroup::General:       return "General";
    case ConditionGroup::Visions:       return "Visions";
    case ConditionGroup::Health:        return "Health";
    case ConditionGroup::Enemy:         return "Enemy Status";
    case ConditionGroup::PositionAggro: return "Position & Aggro";
    case ConditionGroup::TalentCombo:   return "Talent & Combo";
    case ConditionGroup::Elementals:    return "Elementals";
    default:                            return "General";
    }
}

ActionGroup actionGroup(Action action) {
    if (action == Action::None) return ActionGroup::None;
    if (action >= Action::RoleHeal && action <= Action::RoleAttackArt) return ActionGroup::SmartRoles;
    if (action >= Action::ArtSlot0 && action <= Action::ArtSlot7) return ActionGroup::EquippedArts;
    if (action == Action::TalentArt || (action >= Action::MonadoShield && action <= Action::MonadoBuster)) {
        return ActionGroup::TalentMonado;
    }
    if (action == Action::MoveBehind || action == Action::MoveBeside) return ActionGroup::Positioning;
    return ActionGroup::None;
}

const char* actionGroupName(ActionGroup group) {
    switch (group) {
    case ActionGroup::None:         return "None";
    case ActionGroup::SmartRoles:   return "Smart Roles";
    case ActionGroup::EquippedArts: return "Equipped Arts";
    case ActionGroup::TalentMonado: return "Talent & Monado";
    case ActionGroup::Positioning:  return "Positioning";
    default:                        return "None";
    }
}

bool hasSmartAI(uint16_t charId) {
    return charId == kCharShulk || charId == kCharMelia;
}

bool isValidCondition(Condition cond) {
    switch (cond) {
    case Condition::Always:
    case Condition::VisionAny:
    case Condition::VisionTalent:
    case Condition::VisionPhysical:
    case Condition::VisionEther:
    case Condition::VisionOnSelf:
    case Condition::AllyHpBelow50:
    case Condition::AllyHpBelow75:
    case Condition::SelfHpBelow50:
    case Condition::SelfHpAbove75:
    case Condition::EnemyIsMechon:
    case Condition::EnemyHasSpikeOrAura:
    case Condition::EnemyHasBuff:
    case Condition::EnemyHasBreak:
    case Condition::EnemyHasTopple:
    case Condition::EnemyNotToppled:
    case Condition::EnemyHpBelow25:
    case Condition::HoldingAggro:
    case Condition::NotHoldingAggro:
    case Condition::BehindTarget:
    case Condition::BesideTarget:
    case Condition::TpFull:
    case Condition::TpBelow50:
    case Condition::ComboActive:
    case Condition::OrbsZeroOrOne:
    case Condition::OrbsTwo:
    case Condition::OrbsThree:
    case Condition::InElementalBurst:
        return true;
    default:
        return false;
    }
}

bool isValidAction(Action action) {
    switch (action) {
    case Action::None:
    case Action::RoleHeal:
    case Action::RoleCureDebuff:
    case Action::RoleBreak:
    case Action::RoleTopple:
    case Action::RoleDaze:
    case Action::RoleAggroUp:
    case Action::RoleAggroDown:
    case Action::RoleAura:
    case Action::RoleDebuff:
    case Action::RoleBackArt:
    case Action::RoleSideArt:
    case Action::RoleComboStarter:
    case Action::RoleComboFinisher:
    case Action::RoleBattleSoul:
    case Action::RoleReflection:
    case Action::RoleSummonBuff:
    case Action::RoleSummonDot:
    case Action::RoleBurstArt:
    case Action::RoleAttackArt:
    case Action::ArtSlot0:
    case Action::ArtSlot1:
    case Action::ArtSlot2:
    case Action::ArtSlot3:
    case Action::ArtSlot4:
    case Action::ArtSlot5:
    case Action::ArtSlot6:
    case Action::ArtSlot7:
    case Action::TalentArt:
    case Action::MonadoShield:
    case Action::MonadoSpeed:
    case Action::MonadoEnchant:
    case Action::MonadoPurge:
    case Action::MonadoEater:
    case Action::MonadoArmour:
    case Action::MonadoCyclone:
    case Action::MonadoBuster:
    case Action::MoveBehind:
    case Action::MoveBeside:
        return true;
    default:
        return false;
    }
}

bool isConditionValidForChar(uint16_t charId, Condition cond) {
    if (!isValidCondition(cond)) return false;
    if (isMeliaCondition(cond) && charId != kCharMelia) return false;
    return true;
}

bool isActionValidForChar(uint16_t charId, Action action) {
    if (!isValidAction(action)) return false;
    if (isShulkOnlyAction(action) && charId != kCharShulk) return false;
    if (isMeliaOnlyAction(action) && charId != kCharMelia) return false;
    return true;
}

Condition nextCondition(uint16_t charId, Condition current, int delta) {
    const int count = static_cast<int>(Condition::Count);
    const int step = (delta >= 0) ? 1 : -1;
    int idx = static_cast<int>(current);
    for (int tries = 0; tries < count; ++tries) {
        idx = (idx + step + count) % count;
        Condition c = static_cast<Condition>(idx);
        if (isConditionValidForChar(charId, c)) return c;
    }
    return Condition::Always;
}

Action nextAction(uint16_t charId, Action current, int delta) {
    const int count = static_cast<int>(Action::Count);
    const int step = (delta >= 0) ? 1 : -1;
    int idx = static_cast<int>(current);
    for (int tries = 0; tries < count; ++tries) {
        idx = (idx + step + count) % count;
        Action a = static_cast<Action>(idx);
        if (isActionValidForChar(charId, a)) return a;
    }
    return Action::None;
}

CharacterConfig makeDefaultForChar(uint16_t charId) {
    CharacterConfig cfg;
    cfg.mode = Mode::SmartDefault;
    int i = 0;
    auto add = [&](Condition c, Action a) {
        if (i < kMaxRules) {
            cfg.rules[i++] = Rule{true, c, a};
        }
    };

    switch (charId) {
    case kCharShulk:
        add(Condition::VisionTalent,        Action::MonadoShield);
        add(Condition::VisionPhysical,      Action::MonadoSpeed);
        add(Condition::VisionEther,         Action::MonadoArmour);
        add(Condition::AllyHpBelow50,       Action::RoleHeal);
        add(Condition::EnemyIsMechon,       Action::MonadoEnchant);
        add(Condition::EnemyHasSpikeOrAura, Action::MonadoPurge);
        add(Condition::EnemyHasBuff,        Action::MonadoEater);
        add(Condition::EnemyHasBreak,       Action::MonadoCyclone);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::HoldingAggro,        Action::RoleAggroDown);
        add(Condition::BehindTarget,        Action::RoleBackArt);
        add(Condition::BesideTarget,        Action::RoleSideArt);
        add(Condition::NotHoldingAggro,     Action::MoveBehind);
        add(Condition::EnemyNotToppled,     Action::RoleBreak);
        add(Condition::TpBelow50,           Action::RoleBattleSoul);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharMelia:
        add(Condition::VisionOnSelf,        Action::RoleReflection);
        add(Condition::ComboActive,         Action::RoleComboFinisher);
        add(Condition::AllyHpBelow50,       Action::RoleHeal);
        add(Condition::InElementalBurst,    Action::RoleBurstArt);
        add(Condition::OrbsThree,           Action::TalentArt);
        add(Condition::OrbsZeroOrOne,       Action::RoleSummonBuff);
        add(Condition::OrbsTwo,             Action::RoleSummonDot);
        add(Condition::EnemyNotToppled,     Action::RoleComboStarter);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharReyn:
        add(Condition::NotHoldingAggro,     Action::RoleAggroUp);
        add(Condition::NotHoldingAggro,     Action::TalentArt);
        add(Condition::EnemyHasBreak,       Action::RoleTopple);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::SelfHpBelow50,       Action::RoleAura);
        add(Condition::Always,              Action::RoleDebuff);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharFiora:
        add(Condition::HoldingAggro,        Action::RoleAggroDown);
        add(Condition::BehindTarget,        Action::RoleBackArt);
        add(Condition::BesideTarget,        Action::RoleSideArt);
        add(Condition::EnemyNotToppled,     Action::RoleBreak);
        add(Condition::NotHoldingAggro,     Action::MoveBehind);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharDunban:
        add(Condition::NotHoldingAggro,     Action::RoleAggroUp);
        add(Condition::SelfHpBelow50,       Action::RoleAura);
        add(Condition::ComboActive,         Action::RoleComboFinisher);
        add(Condition::EnemyHasBreak,       Action::RoleTopple);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::Always,              Action::RoleComboStarter);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharSharla:
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::AllyHpBelow50,       Action::RoleHeal);
        add(Condition::AllyHpBelow75,       Action::RoleHeal);
        add(Condition::Always,              Action::RoleCureDebuff);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::EnemyNotToppled,     Action::RoleBreak);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharRiki:
        add(Condition::AllyHpBelow50,       Action::RoleHeal);
        add(Condition::HoldingAggro,        Action::RoleAggroDown);
        add(Condition::EnemyHasBreak,       Action::RoleTopple);
        add(Condition::Always,              Action::RoleDebuff);
        add(Condition::BehindTarget,        Action::RoleBackArt);
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case kCharSeven:
        add(Condition::SelfHpBelow50,       Action::RoleHeal);
        add(Condition::SelfHpAbove75,       Action::RoleAura);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::EnemyNotToppled,     Action::RoleBreak);
        add(Condition::BehindTarget,        Action::RoleBackArt);
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    default:
        break;
    }
    return cfg;
}

CharacterConfig makePreset(Preset preset, uint16_t charId) {
    if (preset == Preset::CharacterDefault) {
        return makeDefaultForChar(charId);
    }

    CharacterConfig cfg;
    cfg.mode = Mode::Custom;
    int i = 0;
    auto add = [&](Condition c, Action a) {
        if (i < kMaxRules) {
            cfg.rules[i++] = Rule{true, c, a};
        }
    };

    switch (preset) {
    case Preset::SmartShulk:
        cfg = makeDefaultForChar(kCharShulk);
        cfg.mode = Mode::Custom;
        break;
    case Preset::DotMelia:
        cfg = makeDefaultForChar(kCharMelia);
        cfg.mode = Mode::Custom;
        break;
    case Preset::SupportHealer:
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::AllyHpBelow50,       Action::RoleHeal);
        add(Condition::AllyHpBelow75,       Action::RoleHeal);
        add(Condition::Always,              Action::RoleCureDebuff);
        add(Condition::Always,              Action::RoleDebuff);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case Preset::TankAggro:
        add(Condition::NotHoldingAggro,     Action::RoleAggroUp);
        add(Condition::EnemyHasBreak,       Action::RoleTopple);
        add(Condition::EnemyHasTopple,      Action::RoleDaze);
        add(Condition::SelfHpBelow50,       Action::RoleAura);
        add(Condition::TpFull,              Action::TalentArt);
        add(Condition::Always,              Action::RoleAttackArt);
        break;
    case Preset::ClearAll:
    default:
        break;
    }
    return cfg;
}

ActiveState makeDefaultState() {
    ActiveState state{};
    for (int ch = 0; ch < kMaxChars; ++ch) {
        state[ch].activeSlot = 0;
        state[ch].slots[0] = makeDefaultForChar(static_cast<uint16_t>(ch));
    }
    return state;
}

CharacterConfig getCharacter(uint16_t charId) {
    if (charId >= kMaxChars) return CharacterConfig{};
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    const int slot = g_state[charId].activeSlot < kLoadoutCount ? g_state[charId].activeSlot : 0;
    return g_state[charId].slots[slot];
}

void setCharacter(uint16_t charId, const CharacterConfig& cfg) {
    if (charId >= kMaxChars) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    const int slot = g_state[charId].activeSlot < kLoadoutCount ? g_state[charId].activeSlot : 0;
    g_state[charId].slots[slot] = cfg;
}

void applyPreset(uint16_t charId, Preset preset) {
    if (charId >= kMaxChars) return;
    setCharacter(charId, makePreset(preset, charId));
}

void resetCharacterToDefault(uint16_t charId) {
    if (charId >= kMaxChars) return;
    setCharacter(charId, makeDefaultForChar(charId));
}

int getActiveLoadoutSlot(uint16_t charId) {
    if (charId >= kMaxChars) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    return g_state[charId].activeSlot < kLoadoutCount ? g_state[charId].activeSlot : 0;
}

void setActiveLoadoutSlot(uint16_t charId, int slot) {
    if (charId >= kMaxChars || slot < 0 || slot >= kLoadoutCount) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    g_state[charId].activeSlot = static_cast<uint8_t>(slot);
}

CharacterConfig getLoadout(uint16_t charId, int slot) {
    if (charId >= kMaxChars || slot < 0 || slot >= kLoadoutCount) return CharacterConfig{};
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    return g_state[charId].slots[slot];
}

void setLoadout(uint16_t charId, int slot, const CharacterConfig& cfg) {
    if (charId >= kMaxChars || slot < 0 || slot >= kLoadoutCount) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    g_state[charId].slots[slot] = cfg;
}

void copyActiveState(ActiveState& out) {
    std::lock_guard<std::mutex> lock(g_mutex);
    ensureInitializedLocked();
    out = g_state;
}

void setActiveState(const ActiveState& state) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state = state;
    g_initialized = true;
}

void reset() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_state = makeDefaultState();
    g_initialized = true;
}

bool isEmpty(const ActiveState& state) {
    const ActiveState def = makeDefaultState();
    for (int ch = 0; ch < kMaxChars; ++ch) {
        if (state[ch] != def[ch]) return false;
    }
    return true;
}

std::string writeConfigJson(const CharacterConfig& cfg) {
    std::string json;
    appendConfigJson(json, cfg);
    return json;
}

bool parseConfigJson(const std::string& json, CharacterConfig& out) {
    JsonReader r{json.data(), json.data() + json.size()};
    return r.readConfig(out);
}

std::string writeGambitsJson(const ActiveState& state) {
    const ActiveState def = makeDefaultState();
    std::string json = "{";
    bool firstChar = true;
    for (int ch = 0; ch < kMaxChars; ++ch) {
        if (state[ch] == def[ch]) continue;
        if (!firstChar) json += ',';
        firstChar = false;
        json += "\"" + std::to_string(ch) + "\":{\"a\":";
        json += std::to_string(state[ch].activeSlot);
        json += ",\"s\":[";
        for (int s = 0; s < kLoadoutCount; ++s) {
            if (s != 0) json += ',';
            appendConfigJson(json, state[ch].slots[s]);
        }
        json += "]}";
    }
    json += "}";
    return json;
}

bool parseGambitsJson(const std::string& json, ActiveState& out) {
    ActiveState parsed = makeDefaultState();
    JsonReader r{json.data(), json.data() + json.size()};
    if (!r.consume('{')) return false;
    if (r.consume('}')) {
        out = parsed;
        return true;
    }
    while (true) {
        std::string key;
        if (!r.readString(key) || !r.consume(':')) return false;
        int ch = std::atoi(key.c_str());

        if (r.peek() == '{') {
            // New multi-loadout format: {"a": activeSlot, "s": [cfg0, cfg1, cfg2, cfg3]}
            if (!r.consume('{')) return false;
            CharacterGambits cg = (ch >= 0 && ch < kMaxChars) ? parsed[ch] : CharacterGambits{};
            if (!r.consume('}')) {
                while (true) {
                    std::string field;
                    if (!r.readString(field) || !r.consume(':')) return false;
                    if (field == "a") {
                        int slot = 0;
                        if (!r.readInt(slot)) return false;
                        if (slot >= 0 && slot < kLoadoutCount) {
                            cg.activeSlot = static_cast<uint8_t>(slot);
                        }
                    } else if (field == "s") {
                        if (!r.consume('[')) return false;
                        int sIdx = 0;
                        if (!r.consume(']')) {
                            while (true) {
                                CharacterConfig cfg{};
                                if (!r.readConfig(cfg)) return false;
                                if (sIdx < kLoadoutCount) {
                                    cg.slots[sIdx++] = cfg;
                                }
                                if (r.consume(']')) break;
                                if (!r.consume(',')) return false;
                            }
                        }
                    } else {
                        return false;
                    }
                    if (r.consume('}')) break;
                    if (!r.consume(',')) return false;
                }
            }
            if (ch >= 0 && ch < kMaxChars) {
                parsed[ch] = cg;
            }
        } else {
            // Legacy single-slot format: [mode, [[en, cond, act], ...]]
            CharacterConfig cfg{};
            if (!r.readConfig(cfg)) return false;
            if (ch >= 0 && ch < kMaxChars) {
                parsed[ch].activeSlot = 0;
                parsed[ch].slots[0] = cfg;
            }
        }

        if (r.consume('}')) break;
        if (!r.consume(',')) return false;
    }
    out = parsed;
    return true;
}

} // namespace gambits
} // namespace monado
