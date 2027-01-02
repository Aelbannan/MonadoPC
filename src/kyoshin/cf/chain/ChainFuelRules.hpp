#pragma once

// PC version (Enhanced mode): the rules of chain attacks that run on the party gauge.
//
// Each art costs one bar and then earns fuel back. The chain goes on while a whole bar is left. Only calculations, without
// the game's headers, so that unit tests can use them. CChain calls them.

#include <algorithm>
#include <types.h>

namespace cf::chain_fuel {

inline constexpr s32 kBar = 100;
inline constexpr s32 kGaugeMax = 300;

// What every art earns, 73 at most with a perfect press. The flat part is most of it, so that chains work early in the
// game, and the rest is small, so that they do not go on for ever at its end.
inline constexpr s32 kFlatFuel = 35;
inline constexpr s32 kTensionFuel[5] = {0, 1, 2, 4, 5}; // by TensionLevel
inline constexpr s32 kAffinityFuelMax = 8;
inline constexpr s32 kAffinityForMax = 2500;
inline constexpr s32 kPerfectFuel = 20;

// What an art can earn on top, each once per art. More for support arts makes
// the chains at the end of the game much longer, and their buffs make those hit harder, too.
inline constexpr s32 kHoldFuel = 10;
inline constexpr s32 kComboFuel = 15;
inline constexpr s32 kConditionFuel = 15;
inline constexpr s32 kDebuffFuel = 15;

// Happy Happy, once per chain.
inline constexpr s32 kGaugeArtMax = 100;

// CAttackParam::mChainType.
enum Color : u8 {
    COLOR_NONE = 0,
    COLOR_RED = 1,
    COLOR_PURPLE = 2,
    COLOR_PINK = 3,
    COLOR_GREEN = 4,
    COLOR_YELLOW = 5,
    COLOR_BLUE = 6,
    COLOR_ORANGE = 7,
    COLOR_WHITE = 8,
};

// The reactions that earn kComboFuel.
enum class Combo : u8 { None, Break, Topple, Daze, Crush, Burst };

// What fuel comes from, for the list on the screen.
enum class Source : u8 {
    GaugeArt, // Happy Happy
    Perfect, SupportArt, Break, Topple, Daze, Crush, Burst, Condition, Debuff,
    Base, Tension, Affinity, Skill, // every art has these
    Count
};

inline constexpr Source getSource(Combo combo) {
    return static_cast<Source>(static_cast<int>(Source::Break) + static_cast<int>(combo) - static_cast<int>(Combo::Break));
}
static_assert(getSource(Combo::Burst) == Source::Burst);

// What an art has done so far.
struct Turn {
    bool isPaid = false;    // the bar is spent, so the art earns fuel
    bool isHold = false;    // a blue or orange art without a blow
    Combo combo = Combo::None; // the first that has landed
    bool isCondition = false; // the condition of the art was met
    bool isDebuff = false;  // another debuff has landed
};

// The two skills for longer chains (Chain of Friendship, Ties of Friendship) give 5 together.
inline s32 skillFuel(s32 skillCount) { return skillCount <= 0 ? 0 : skillCount == 1 ? 3 : 5; }

inline s32 tensionFuel(s32 level) { return kTensionFuel[std::clamp(level, 0, 4)]; }
inline s32 affinityFuel(s32 affinity) { return kAffinityFuelMax * std::clamp(affinity, 0, kAffinityForMax) / kAffinityForMax; }

// Calls add(source, points) for all that an art earns, and returns the sum. First what the player has done for it.
template <class Add>
s32 forEachFuel(const Turn& turn, bool isPerfect, s32 tensionLevel, s32 affinity, s32 skillCount, Add&& add) {
    s32 sum = 0;
    const auto earn = [&](Source source, s32 points) {
        if (points <= 0) return;
        add(source, points);
        sum += points;
    };
    if (isPerfect) earn(Source::Perfect, kPerfectFuel);
    if (turn.isHold) earn(Source::SupportArt, kHoldFuel);
    if (turn.combo != Combo::None) earn(getSource(turn.combo), kComboFuel);
    if (turn.isCondition) earn(Source::Condition, kConditionFuel);
    if (turn.isDebuff) earn(Source::Debuff, kDebuffFuel);
    earn(Source::Base, kFlatFuel);
    earn(Source::Tension, tensionFuel(tensionLevel));
    earn(Source::Affinity, affinityFuel(affinity));
    earn(Source::Skill, skillFuel(skillCount));
    return sum;
}

inline bool canGoOn(s32 gauge) { return gauge >= kBar; }

// A missed prompt leaves less than a bar, or a chain could be left on purpose to begin the next one.
inline s32 gaugeAfterMiss(s32 gauge) { return std::min(gauge, kBar - 1); }

inline bool isSupportHold(u8 color, bool hasBlow) { return !hasBlow && (color == COLOR_BLUE || color == COLOR_ORANGE); }

// Arts in a row whose colors go together, 5 at most.
struct Link {
    int color = COLOR_NONE;
    int count = 0;

    // White goes with every color. A support art changes nothing.
    void add(int newColor, bool isHold) {
        if (isHold) return;
        if (newColor != color && newColor != COLOR_WHITE && color != COLOR_WHITE) count = 0;
        color = newColor;
        count = std::min(count + 1, 5);
    }
};

inline f32 linkMultiplier(int count) {
    constexpr f32 multipliers[6] = {1.0f, 1.0f, 1.5f, 2.5f, 3.5f, 5.0f};
    return multipliers[std::clamp(count, 0, 5)];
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

} // namespace cf::chain_fuel
