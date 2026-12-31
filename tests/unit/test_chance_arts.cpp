// The rules for the "!" on arts whose special effect would take place now.

#include "kyoshin/cf/ChanceArtRules.hpp"
#include "test_support.hpp"

#include <string>

namespace {

using namespace cf::chance_arts;

Art makeArt(int condition) {
    Art art;
    art.condition = condition;
    art.isForEnemy = true;
    return art;
}

Situation makeFight() {
    Situation now;
    now.target.exists = true;
    return now;
}

void testSides() {
    const HitSide sides[] = {HitSide::Front, HitSide::Side, HitSide::Back};
    const int conditions[] = {kCondFront, kCondSide, kCondBack};
    for (int side = 0; side < 3; side++) {
        Situation now = makeFight();
        now.target.side = sides[side];
        for (int i = 0; i < 3; i++) CHECK_NOTE(isChance(makeArt(conditions[i]), now) == (i == side), std::to_string(i));
        now.target.exists = false;
        CHECK(!isChance(makeArt(conditions[side]), now));
    }
}

void testArmour() {
    Situation now = makeFight();
    now.target.side = HitSide::Side;
    const Art buster = makeArt(kCondTargetArmoured), peekaboo = makeArt(kCondSideArmoured);
    CHECK(!isChance(buster, now) && !isChance(peekaboo, now));
    now.target.family = kFamilyArmoured;
    CHECK(isChance(buster, now) && isChance(peekaboo, now));
    now.target.family = kFamilyFullyArmoured; // Buster needs an Enchant that pierces it
    CHECK(!isChance(buster, now) && isChance(peekaboo, now));
    now.target.isFullArmourPierced = true;
    CHECK(isChance(buster, now));
    now.target.side = HitSide::Back;
    CHECK(isChance(buster, now) && !isChance(peekaboo, now));
}

void testStates() {
    Situation now = makeFight();
    CHECK(!isChance(makeArt(kCondNone), now));
    CHECK(!isChance(makeArt(kCondCombo), now));
    CHECK(!isChance(makeArt(kCondTargetDown), now));
    CHECK(!isChance(makeArt(kCondTargetAimsAtUser), now));
    CHECK(!isChance(makeArt(kCondTargetLowHp), now));
    now.isUserInCombo = now.target.isDown = now.target.aimsAtUser = true;
    now.target.hpRatio = 0.1f;
    CHECK(isChance(makeArt(kCondCombo), now));
    CHECK(isChance(makeArt(kCondTargetDown), now));
    CHECK(isChance(makeArt(kCondTargetAimsAtUser), now));
    CHECK(isChance(makeArt(kCondTargetLowHp), now));
    CHECK(!isChance(makeArt(kCondKills), now)); // nobody knows before the blow

    now.weather = 3;
    CHECK(isChance(makeArt(kCondWeatherFirst + 2), now));
    CHECK(!isChance(makeArt(kCondWeatherFirst + 3), now));
}

void testToppleAndDaze() {
    Art topple = makeArt(kCondNone);
    topple.status = kStatusDown;
    Art daze = makeArt(kCondNone);
    daze.status = kStatusFaint;
    Art sideDaze = makeArt(kCondTargetDown);
    sideDaze.proc = kProcFaint;

    Situation now = makeFight();
    CHECK(!isChance(topple, now) && !isChance(daze, now) && !isChance(sideDaze, now));
    now.target.isBroken = true;
    CHECK(isChance(topple, now) && !isChance(daze, now) && !isChance(sideDaze, now));
    now.target.isDown = true;
    CHECK(isChance(topple, now) && isChance(daze, now) && isChance(sideDaze, now));
    now.target.fallsOnlyInChain = true;
    CHECK(!isChance(topple, now) && !isChance(daze, now) && !isChance(sideDaze, now));
    now.isUserInChain = true;
    CHECK(isChance(topple, now) && isChance(daze, now) && isChance(sideDaze, now));
    now.isUserInChain = false;
    topple.ignoresGuard = daze.ignoresGuard = true;
    CHECK(isChance(topple, now) && isChance(daze, now));
    now.target.fallsOnlyInChain = false;
    now.target.isDownImmune = now.target.isFaintImmune = true;
    CHECK(!isChance(topple, now) && !isChance(daze, now) && !isChance(sideDaze, now));
}

void testThunderAndStarlightKick() {
    Art thunder = makeArt(kCondNone), kick = makeArt(kCondCombo);
    thunder.status = kStatusFaintByHeldStatus;
    kick.proc = kProcDown3Seconds;
    Situation now = makeFight();
    CHECK(!isChance(thunder, now) && !isChance(kick, now));
    now.hasUserHeldStatus = now.isUserInCombo = true;
    CHECK(isChance(thunder, now) && isChance(kick, now));
    now.target.fallsOnlyInChain = true; // both ignore that
    CHECK(isChance(thunder, now) && isChance(kick, now));
    now.target.isDownImmune = now.target.isFaintImmune = true;
    CHECK(!isChance(thunder, now) && !isChance(kick, now));
    now.target = {}; // nobody to hit
    now.weather = 1;
    CHECK(!isChance(thunder, now) && !isChance(kick, now) && !isChance(makeArt(kCondWeatherFirst), now));
}

void testVisions() {
    Art shield, speed, armour;
    shield.isMonado = speed.isMonado = armour.isMonado = true;
    shield.status = kStatusArtsGuard;
    shield.level = 2; // its status has the value 0 on the disc
    speed.status = kStatusEvade;
    armour.status = kStatusAllResistUp;

    Situation now;
    CHECK(!isChance(shield, now) && !isChance(speed, now) && !isChance(armour, now));

    now.vision.isOpen = now.vision.isTalentArt = now.vision.hasDamage = true;
    now.vision.artLevel = 2;
    CHECK(isChance(shield, now) && !isChance(speed, now) && isChance(armour, now));
    now.vision.artLevel = 3; // too strong for this shield
    CHECK(!isChance(shield, now));
    now.vision.artLevel = 2;
    now.vision.guardLevel = 2; // already protected
    CHECK(!isChance(shield, now) && !isChance(armour, now));

    now.vision = {};
    now.vision.isOpen = now.vision.isPhysical = now.vision.hasDamage = true;
    CHECK(!isChance(shield, now) && isChance(speed, now) && isChance(armour, now));
    now.vision.hasDamage = false; // only a status
    CHECK(!isChance(armour, now));
    now.vision.hasDamage = true;
    now.vision.alwaysHits = true; // nobody can evade it
    CHECK(!isChance(speed, now) && isChance(armour, now));
    now.vision.alwaysHits = false;
    now.vision.hasEvade = now.vision.hasArmour = true;
    CHECK(!isChance(speed, now) && !isChance(armour, now));
}

} // namespace

int main() {
    testSides();
    testArmour();
    testStates();
    testToppleAndDaze();
    testThunderAndStarlightKick();
    testVisions();
    return test::finish("test_chance_arts");
}
