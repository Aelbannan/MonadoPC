#include "test_support.hpp"

#include "kyoshin/cf/ImprovedPartyAI.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"
#include "monado/gambits.hpp"

using namespace cf::topple_lockout;
using namespace cf::improved_ai;
using namespace monado::gambits;

namespace {

GenericAIState makeBaseState() {
    GenericAIState s{};
    s.selfId = 1;
    s.charId = 2; // Reyn
    s.hpRatio = 1.0f;
    s.lowestHpAllyId = 1;
    s.lowestHpAllyRatio = 1.0f;
    s.targetId = 100;
    s.targetAlive = true;
    s.targetHpRatio = 0.8f;

    // Slot 0: Wild Down (Topple)
    s.arts[0].equipped = true;
    s.arts[0].ready = true;
    s.arts[0].inRange = true;
    s.arts[0].artIdx = 0;
    s.arts[0].isAttack = true;
    s.arts[0].stType = kStDown;

    // Slot 1: Shield Bash (Daze)
    s.arts[1].equipped = true;
    s.arts[1].ready = true;
    s.arts[1].inRange = true;
    s.arts[1].artIdx = 1;
    s.arts[1].isAttack = true;
    s.arts[1].stType = kStFaint;

    // Slot 2: Sword Drive (plain damage)
    s.arts[2].equipped = true;
    s.arts[2].ready = true;
    s.arts[2].inRange = true;
    s.arts[2].artIdx = 2;
    s.arts[2].isAttack = true;
    return s;
}

void testTierResolution() {
    // Trash -> None (0s)
    CHECK(resolveLockoutTier(10, /*named=*/0, /*family=*/0, /*level=*/15) == LockoutTier::None);
    CHECK(getLockoutDurationSeconds(LockoutTier::None) == 0.0f);

    // Quest mini-boss & regular UM -> Elite (18s)
    CHECK(resolveLockoutTier(20, /*named=*/1, /*family=*/0, /*level=*/30) == LockoutTier::Elite);
    CHECK(resolveLockoutTier(21, /*named=*/2, /*family=*/0, /*level=*/55) == LockoutTier::Elite);
    CHECK(getLockoutDurationSeconds(LockoutTier::Elite) == kEliteLockoutSeconds);

    // Vanilla Superbosses (named == 2, level >= 100) -> Boss (35s)
    CHECK(resolveLockoutTier(30, /*named=*/2, /*family=*/0, /*level=*/100) == LockoutTier::Boss);
    CHECK(resolveLockoutTier(31, /*named=*/2, /*family=*/0, /*level=*/120) == LockoutTier::Boss);
    CHECK(getLockoutDurationSeconds(LockoutTier::Boss) == kBossLockoutSeconds);

    // Story bosses (named >= 3) -> Boss (35s)
    CHECK(resolveLockoutTier(40, /*named=*/3, /*family=*/0, /*level=*/42) == LockoutTier::Boss);
    CHECK(resolveLockoutTier(41, /*named=*/4, /*family=*/0, /*level=*/80) == LockoutTier::Boss);

    // Early Faced Mechon bosses (FAMILY_FULLY_ARMOURED, level <= 39) opt out -> None (0s)
    CHECK(resolveLockoutTier(50, /*named=*/3, kFamilyFullyArmoured, /*level=*/10) == LockoutTier::None);
    CHECK(resolveLockoutTier(51, /*named=*/3, kFamilyFullyArmoured, /*level=*/25) == LockoutTier::None);

    // Late Faced Mechon bosses (level >= 40) keep Boss lockout
    CHECK(resolveLockoutTier(52, /*named=*/3, kFamilyFullyArmoured, /*level=*/52) == LockoutTier::Boss);

    // Explicit internal LockoutTag overrides level/named heuristics:
    // Lv 110 enemy tagged Elite stays Elite (18s), not Boss.
    CHECK(resolveLockoutTier(60, /*named=*/2, /*family=*/0, /*level=*/110, LockoutTag::Elite) == LockoutTier::Elite);
    // Story boss explicitly opted out via LockoutTag::None -> None (0s).
    CHECK(resolveLockoutTier(61, /*named=*/3, /*family=*/0, /*level=*/75, LockoutTag::None) == LockoutTier::None);
    // Normal enemy explicitly tagged Boss -> Boss (35s).
    CHECK(resolveLockoutTier(62, /*named=*/0, /*family=*/0, /*level=*/50, LockoutTag::Boss) == LockoutTier::Boss);
}

void testStackingAndDazeGuards() {
    // Vanilla allows stacking and multiple dazes.
    CHECK(!shouldBlockStatusStacking(/*isEnemy=*/true, /*enhanced=*/false));
    CHECK(!shouldBlockDazeDuringTopple(/*isEnemy=*/true, /*hasFaint=*/true, /*dazeSpent=*/true, /*enhanced=*/false));

    // Enhanced blocks stacking on enemies, not PCs.
    CHECK(shouldBlockStatusStacking(/*isEnemy=*/true, /*enhanced=*/true));
    CHECK(!shouldBlockStatusStacking(/*isEnemy=*/false, /*enhanced=*/true));

    // Enhanced allows first Daze on Toppled enemy, blocks second Daze (active or spent).
    CHECK(!shouldBlockDazeDuringTopple(/*isEnemy=*/true, /*hasFaint=*/false, /*dazeSpent=*/false, /*enhanced=*/true));
    CHECK(shouldBlockDazeDuringTopple(/*isEnemy=*/true, /*hasFaint=*/true, /*dazeSpent=*/false, /*enhanced=*/true));
    CHECK(shouldBlockDazeDuringTopple(/*isEnemy=*/true, /*hasFaint=*/false, /*dazeSpent=*/true, /*enhanced=*/true));
    CHECK(!shouldBlockDazeDuringTopple(/*isEnemy=*/false, /*hasFaint=*/true, /*dazeSpent=*/true, /*enhanced=*/true));

    // Enhanced blocks Daze on Unstoppable enemies unless they are Crushed (which triggers Burst).
    CHECK(!shouldBlockDazeDuringUnstoppable(/*isEnemy=*/true, /*unstoppable=*/true, /*crushed=*/false, /*enhanced=*/false));
    CHECK(!shouldBlockDazeDuringUnstoppable(/*isEnemy=*/false, /*unstoppable=*/true, /*crushed=*/false, /*enhanced=*/true));
    CHECK(!shouldBlockDazeDuringUnstoppable(/*isEnemy=*/true, /*unstoppable=*/false, /*crushed=*/false, /*enhanced=*/true));
    CHECK(!shouldBlockDazeDuringUnstoppable(/*isEnemy=*/true, /*unstoppable=*/true, /*crushed=*/true, /*enhanced=*/true));
    CHECK(shouldBlockDazeDuringUnstoppable(/*isEnemy=*/true, /*unstoppable=*/true, /*crushed=*/false, /*enhanced=*/true));

    // Blocked Daze gives Resist feedback on clean hits, and stays silent if evaded/guarded or unblocked.
    CHECK(classifyBlockedDazeFeedback(/*blocked=*/true, /*evadedOrGuarded=*/false) == BlockedDazeFeedback::Resisted);
    CHECK(classifyBlockedDazeFeedback(/*blocked=*/true, /*evadedOrGuarded=*/true) == BlockedDazeFeedback::None);
    CHECK(classifyBlockedDazeFeedback(/*blocked=*/false, /*evadedOrGuarded=*/false) == BlockedDazeFeedback::None);
}

void testReactionTriggerTracker() {
    ReactionTriggerTracker tracker{};
    const u32 before = tracker.count;

    // No Crush/Burst recorded yet.
    CHECK(!tracker.triggeredSince(before, /*giverId=*/1, /*targetId=*/100));

    // Recording a Crush/Burst for (1, 100) matches only that (giver, target) pair.
    tracker.record(/*giverId=*/1, /*targetId=*/100);
    CHECK(tracker.triggeredSince(before, /*giverId=*/1, /*targetId=*/100));
    CHECK(!tracker.triggeredSince(before, /*giverId=*/2, /*targetId=*/100));
    CHECK(!tracker.triggeredSince(before, /*giverId=*/1, /*targetId=*/101));

    // A fresh snapshot after the trigger sees no new trigger.
    const u32 afterFirst = tracker.count;
    CHECK(!tracker.triggeredSince(afterFirst, /*giverId=*/1, /*targetId=*/100));

    // Counter wraparound still detects a new trigger.
    tracker.count = 0xFFFFFFFFu;
    const u32 nearWrap = tracker.count;
    tracker.record(/*giverId=*/3, /*targetId=*/200);
    CHECK(tracker.triggeredSince(nearWrap, /*giverId=*/3, /*targetId=*/200));
}

void testPresentationMetadataAndSfx() {
    // Non-empty names and help text ensure enterStatusEntry emits both floating debuff labels
    // (via CMenuBattleDamage::showLabel / getTelopString) and side notifications (NOTICE_BUFF).
    CHECK(kNameCrushed != nullptr && kNameCrushed[0] != '\0');
    CHECK(kHelpCrushed != nullptr && kHelpCrushed[0] != '\0');
    CHECK(kNameBurst != nullptr && kNameBurst[0] != '\0');
    CHECK(kHelpBurst != nullptr && kHelpBurst[0] != '\0');
    CHECK(kNameUnstoppable != nullptr && kNameUnstoppable[0] != '\0');
    CHECK(kHelpUnstoppable != nullptr && kHelpUnstoppable[0] != '\0');

    // Burst plays the same RECORD_COMMON SFX ID as Daze (0x194).
    CHECK(kBurstSoundId == 0x194u);
}

void testCrushAndBurstDamageMath() {
    // Base Crush = 50% of hit damage
    CHECK(computeCrushBonusDamage(1000.0f, 100.0f, 0, 0) == 500);
    // 100% Topple Plus doubles Crush bonus (50% -> 100%)
    CHECK(computeCrushBonusDamage(1000.0f, 100.0f, 100, 0) == 1000);
    // 100% Topple Plus + 100% Topple Up triples Crush bonus (50% -> 150%)
    CHECK(computeCrushBonusDamage(1000.0f, 100.0f, 100, 100) == 1500);
    // Fallback when triggering art dealt 0 damage
    CHECK(computeCrushBonusDamage(0.0f, 200.0f, 0, 0) == 100);

    // Base Burst = 75% of hit damage
    CHECK(computeBurstBonusDamage(1000.0f, 100.0f, 0, 0) == 750);
    // 100% Daze Plus doubles Burst bonus (75% -> 150%)
    CHECK(computeBurstBonusDamage(1000.0f, 100.0f, 100, 0) == 1500);
    // 100% Daze Plus + 100% Daze Up triples Burst bonus (75% -> 225%)
    CHECK(computeBurstBonusDamage(1000.0f, 100.0f, 100, 100) == 2250);
    // Negative gem values clamp cleanly to 0
    CHECK(computeBurstBonusDamage(1000.0f, 100.0f, -50, -25) == 750);
}

void testGambitsAndAiAntiReapply() {
    // New conditions are valid and belong to Enemy group
    CHECK(isValidCondition(Condition::EnemyHasUnstoppable));
    CHECK(isValidCondition(Condition::EnemyNotUnstoppable));
    CHECK(conditionGroup(Condition::EnemyHasUnstoppable) == ConditionGroup::Enemy);
    CHECK(conditionGroup(Condition::EnemyNotUnstoppable) == ConditionGroup::Enemy);

    CharacterConfig cfg{};
    cfg.rules[0] = Rule{true, Condition::EnemyHasBreak, Action::RoleTopple, Condition::Always};
    cfg.rules[1] = Rule{true, Condition::EnemyHasTopple, Action::RoleDaze, Condition::Always};
    cfg.rules[2] = Rule{true, Condition::Always, Action::RoleAttackArt, Condition::Always};

    auto acceptAll = [](const AIDecision&) { return true; };

    // 1. Target has Break + Unstoppable -> RoleTopple fires (triggers Crush)
    {
        GenericAIState s = makeBaseState();
        s.targetHasBreak = true;
        s.targetHasUnstoppable = true;
        CHECK(evaluateGambitCondition(s, Condition::EnemyHasUnstoppable));
        CHECK(!evaluateGambitCondition(s, Condition::EnemyNotUnstoppable));
        const AIDecision d = decideFromGambits(s, cfg, acceptAll);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 0);
    }

    // 2. Target is already Toppled -> AI does NOT reapply Topple, uses Daze instead
    {
        GenericAIState s = makeBaseState();
        s.targetHasBreak = true;
        s.targetHasDown = true;
        const AIDecision d = decideFromGambits(s, cfg, acceptAll);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1);
    }

    // 3. Target is Toppled and Daze was already spent -> AI does NOT reapply Topple or Daze, uses Sword Drive
    {
        GenericAIState s = makeBaseState();
        s.targetHasDown = true;
        s.targetDazeSpent = true;
        const AIDecision d = decideFromGambits(s, cfg, acceptAll);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 2);
    }

    // 4. Target is Crushed (during Unstoppable) -> EnemyHasTopple matches, AI uses Daze (triggers Burst), NOT Topple
    {
        GenericAIState s = makeBaseState();
        s.targetHasUnstoppable = true;
        s.targetHasCrushed = true;
        CHECK(evaluateGambitCondition(s, Condition::EnemyHasTopple));
        CHECK(!evaluateGambitCondition(s, Condition::EnemyNotToppled));
        const AIDecision d = decideFromGambits(s, cfg, acceptAll);
        CHECK(d.kind == DecisionKind::UseArt && d.artIdx == 1);
    }

    // 5. Explicit RoleTopple rule with Always condition still refuses to reapply Topple on Toppled/Crushed target
    {
        CharacterConfig toppleOnly{};
        toppleOnly.rules[0] = Rule{true, Condition::Always, Action::RoleTopple, Condition::Always};
        GenericAIState s = makeBaseState();
        s.targetHasDown = true;
        CHECK(decideFromGambits(s, toppleOnly, acceptAll).kind == DecisionKind::None);
        s.targetHasDown = false;
        s.targetHasCrushed = true;
        CHECK(decideFromGambits(s, toppleOnly, acceptAll).kind == DecisionKind::None);
    }

    // 6. Combo finisher (Melia Starlight Kick) is skipped when target is already Toppled or Crushed
    {
        CharacterConfig comboCfg{};
        comboCfg.rules[0] = Rule{true, Condition::ComboActive, Action::RoleComboFinisher, Condition::Always};
        GenericAIState s = makeBaseState();
        s.charId = 7;
        s.hasCombo = true;
        s.arts[0].stType = 0;
        s.arts[0].spCond = kCondCombo;
        s.arts[0].spProc = kProcDown3Seconds;
        s.arts[1].equipped = false;
        s.arts[2].equipped = false;

        // Fires when target is standing
        CHECK(decideFromGambits(s, comboCfg, acceptAll).kind == DecisionKind::UseArt);
        // Skipped when already Toppled or Crushed
        s.targetHasDown = true;
        CHECK(decideFromGambits(s, comboCfg, acceptAll).kind == DecisionKind::None);
        s.targetHasDown = false;
        s.targetHasCrushed = true;
        CHECK(decideFromGambits(s, comboCfg, acceptAll).kind == DecisionKind::None);
    }
}

} // namespace

int main() {
    testTierResolution();
    testStackingAndDazeGuards();
    testReactionTriggerTracker();
    testPresentationMetadataAndSfx();
    testCrushAndBurstDamageMath();
    testGambitsAndAiAntiReapply();
    return test::finish("test_topple_lockout");
}
