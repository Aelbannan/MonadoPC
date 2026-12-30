#include "test_support.hpp"

#include "kyoshin/cf/BattleSwapEligibility.hpp"

namespace {

using cf::battle_swap::SwapCandidate;
using cf::battle_swap::SwapContext;
using cf::battle_swap::pickNextSwapTarget;

SwapContext makeThreeMemberContext(uint16_t currentCharId) {
    SwapContext ctx{};
    ctx.enabled = true;
    ctx.inBattle = true;
    ctx.blockedByState = false;
    ctx.currentCharId = currentCharId;
    ctx.slots[0] = {1, true, true, true, false}; // Shulk
    ctx.slots[1] = {2, true, true, true, false}; // Reyn
    ctx.slots[2] = {4, true, true, true, false}; // Sharla
    return ctx;
}

void testDisabledOrNotInBattle() {
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.enabled = false;
        CHECK(pickNextSwapTarget(ctx) == -1);
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.inBattle = false;
        CHECK(pickNextSwapTarget(ctx) == -1);
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.blockedByState = true;
        CHECK(pickNextSwapTarget(ctx) == -1);
    }
    {
        SwapContext ctx = makeThreeMemberContext(0);
        CHECK(pickNextSwapTarget(ctx) == -1);
    }
}

void testCyclesInStableSlotOrder() {
    CHECK(pickNextSwapTarget(makeThreeMemberContext(1), 1) == 1);  // Shulk -> Reyn
    CHECK(pickNextSwapTarget(makeThreeMemberContext(2), 1) == 2);  // Reyn -> Sharla
    CHECK(pickNextSwapTarget(makeThreeMemberContext(4), 1) == 0);  // Sharla -> Shulk
    CHECK(pickNextSwapTarget(makeThreeMemberContext(1), -1) == 2); // Shulk -> Sharla (prev)
    CHECK(pickNextSwapTarget(makeThreeMemberContext(4), -1) == 1); // Sharla -> Reyn (prev)
    CHECK(pickNextSwapTarget(makeThreeMemberContext(2), -1) == 0); // Reyn -> Shulk (prev)
}

void testSkipsDeadNotReadyAndP2() {
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].alive = false;
        CHECK(pickNextSwapTarget(ctx) == 2); // Skips dead Reyn -> Sharla
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].ready = false;
        CHECK(pickNextSwapTarget(ctx) == 2); // Skips unready Reyn -> Sharla
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].inBattle = false;
        CHECK(pickNextSwapTarget(ctx) == 2); // Skips Reyn not yet in battle -> Sharla
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].steeredByOtherPlayer = true;
        CHECK(pickNextSwapTarget(ctx) == 2); // Skips P2-steered Reyn -> Sharla
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].alive = false;
        ctx.slots[2].alive = false;
        CHECK(pickNextSwapTarget(ctx) == -1); // No living swap target
    }
    {
        SwapContext ctx = makeThreeMemberContext(1);
        ctx.slots[1].steeredByOtherPlayer = true;
        ctx.slots[2] = {}; // 2-person party with P2 on slot 1
        CHECK(pickNextSwapTarget(ctx) == -1);
    }
}

void testManualSwapWhileCurrentIsDowned() {
    // Current character (Reyn) is downed, but battle is still active (ctx.inBattle == true):
    // manual swap should still pick the next living member (Sharla).
    SwapContext ctx = makeThreeMemberContext(2);
    ctx.slots[1].alive = false;
    CHECK(pickNextSwapTarget(ctx) == 2);

    // If Sharla is also dead, wraps to living Shulk (slot 0).
    ctx.slots[2].alive = false;
    CHECK(pickNextSwapTarget(ctx) == 0);
}

void testGuestsAllowed() {
    SwapContext ctx = makeThreeMemberContext(1);
    ctx.slots[1] = {9, true, true, true, false}; // Dickson (guest ID)
    CHECK(pickNextSwapTarget(ctx) == 1);
}

} // namespace

int main() {
    testDisabledOrNotInBattle();
    testCyclesInStableSlotOrder();
    testSkipsDeadNotReadyAndP2();
    testManualSwapWhileCurrentIsDowned();
    testGuestsAllowed();
    return test::finish("battle_swap");
}
