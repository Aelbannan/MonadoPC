#pragma once

// PC version (Enhanced mode): the rules of the party's chain attacks.
//
// As in the original, a roll decides after each art from the third on whether the chain goes on. What the arts do raises the
// chance, and they fill the party gauge, of which one bar saves the chain once when a roll fails. Only calculations, without
// the game's headers, so that unit tests can use them. CChain calls them.

#include <algorithm>
#include <iterator>
#include <types.h>

namespace cf::enhanced_chain {

// The chance of a roll in percent. Tension, affinity and skills add to it as in the original (CChainChance). It has no
// limit, but each roll has less than the one before.
inline constexpr s32 kPerfectChance = 20; // as in the original
inline constexpr s32 kLinkChance = 10;    // the color goes with that of the art before
inline constexpr s32 kActionChance = 10;  // the art has done something to the enemy; once per art
inline constexpr s32 kDecay = 10;         // less for each roll before
inline constexpr s32 kPromptMax = 15;     // as in the original: no roll and no save after that

// What an art earns for the party gauge, each once per art.
inline constexpr s32 kSupportGauge = 35;
inline constexpr s32 kAttackGauge = 10;
inline constexpr s32 kCriticalGauge = 10;  // as outside chains
inline constexpr s32 kConditionGauge = 20; // as outside chains
inline constexpr s32 kGaugeArtMax = 100;   // Happy Happy, once per chain

inline constexpr s32 kBeatenGauge = 100;    // for each enemy, as in the original

inline constexpr s32 kSavePrice = 100;
inline constexpr s32 kGaugeLeftMax = 100; // after a chain

// The reactions that raise the chance.
enum class Combo : u8 { None, Break, Topple, Daze, Crush, Burst };

// The rows of the list on the screen.
enum class Source : u8 {
    // Percent for the next roll
    Perfect, Link, Break, Topple, Daze, Crush, Burst, ConditionChance, Debuff, Length,
    // Points for the party gauge
    GaugeArt, SupportArt, Attack, Critical, Condition, EnemyBeaten, Other, Save,
    Count
};

inline constexpr bool isChance(Source source) { return source < Source::GaugeArt; }

inline constexpr Source getSource(Combo combo) {
    return static_cast<Source>(static_cast<int>(Source::Break) + static_cast<int>(combo) - static_cast<int>(Combo::Break));
}
static_assert(getSource(Combo::Burst) == Source::Burst);

// What an art has done so far.
struct Turn {
    bool isStarted = false;
    bool isPaid = false;      // what it earns is in the gauge
    bool isSupport = false;   // a blue or orange art without a blow
    bool isLinked = false;    // its color goes with that of the art before
    bool isCritical = false;  // one of its blows was critical
    bool isCondition = false; // the condition of the art was met
    bool isDebuff = false;    // another debuff has landed
    Combo combo = Combo::None; // the first that has landed
};

// Calls add(source, percent) for all that raises the chance of the roll after the art, and returns the chance.
// `base` is the part of the original: tension, affinity and skills. `rollCount` is the number of rolls before this one.
template <class Add>
s32 getRollChance(const Turn& turn, s32 base, bool isPerfect, s32 rollCount, Add&& add) {
    s32 chance = base;
    const auto raise = [&](Source source, s32 points) {
        add(source, points);
        chance += points;
    };
    if (isPerfect) raise(Source::Perfect, kPerfectChance);
    if (turn.isLinked) raise(Source::Link, kLinkChance);
    if (turn.combo != Combo::None) {
        raise(getSource(turn.combo), kActionChance);
    } else if (turn.isCondition) {
        raise(Source::ConditionChance, kActionChance);
    } else if (turn.isDebuff) {
        raise(Source::Debuff, kActionChance);
    }
    if (rollCount > 0) raise(Source::Length, -kDecay * rollCount);
    return std::clamp(chance, 0, 100);
}

// Calls add(source, points) for all that an art earns for the gauge, and returns the sum.
template <class Add>
s32 forEachGain(const Turn& turn, Add&& add) {
    s32 sum = 0;
    const auto earn = [&](Source source, s32 points) {
        add(source, points);
        sum += points;
    };
    if (turn.isSupport) {
        earn(Source::SupportArt, kSupportGauge);
    } else {
        earn(Source::Attack, kAttackGauge);
    }
    if (turn.isCritical) earn(Source::Critical, kCriticalGauge);
    if (turn.isCondition) earn(Source::Condition, kConditionGauge);
    return sum;
}

inline bool canSave(s32 gauge, bool isSaved) { return !isSaved && gauge >= kSavePrice; }

// A chain that has not beaten the enemy it began with leaves nothing, or strong enemies could be chained again and again.
inline s32 gaugeAfterChain(s32 gauge, bool isTargetBeaten) { return isTargetBeaten ? std::min(gauge, kGaugeLeftMax) : 0; }

// CAttackParam::mChainType.
inline constexpr u8 kBlue = 6, kOrange = 7;

inline bool isSupportArt(u8 color, bool hasBlow) {
    return !hasBlow && (color == kBlue || color == kOrange);
}

// By the number of arts in a row whose colors go together, which CChainCombo counts up to kLinkMax.
inline constexpr f32 kLinkMultipliers[] = {1.0f, 2.0f, 3.0f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f, 7.0f, 7.5f, 8.0f};
inline constexpr int kLinkMax = std::size(kLinkMultipliers);

inline f32 linkMultiplier(int count) {
    return kLinkMultipliers[std::clamp(count, 1, kLinkMax) - 1];
}

// Speed of the button prompt, from step 0 on. The first four are those of the original, and then it goes on without a limit.
inline f32 promptSpeed(s32 step) {
    constexpr f32 speeds[4] = {1.0f, 1.2f, 1.4f, 1.6f};
    if (step < 4) return speeds[std::max(step, 0)];
    return 1.6f + 0.1f * static_cast<f32>(step - 3);
}

// Outside chains: a critical hit fills the gauge once per second for each character, and once per art.
inline constexpr f32 kCritGaugeWait = 1.0f;

struct CritGauge {
    f32 wait = 0.0f;
    bool isArtPaid = false;

    void advance(f32 seconds) { wait = std::max(wait - seconds, 0.0f); }
    void onArtsStart() { isArtPaid = false; }
    bool take(bool isArt) {
        if (wait > 0.0f || (isArt && isArtPaid)) return false;
        wait = kCritGaugeWait;
        if (isArt) isArtPaid = true;
        return true;
    }
};

} // namespace cf::enhanced_chain
