#pragma once

#include <types.h>
#include "kyoshin/cf/ArtCancelRules.hpp"

namespace cf {

class CfObjectActor;
class CActParamAnimGame;
class CAttackParam;

namespace art_cancel {

struct CustomSkillIds {
    u16 cancelPower = 0;
    u16 cancelRecast = 0;
    u16 cancelGauge = 0;
    u16 physicalCancel = 0;
    u16 etherCancel = 0;
};

// Registers Enhanced-mode BDAT extensions (5 cancel gems in BTL_skilllist), or clears overrides in Vanilla.
void registerEnhancedTables();

// Returns the registered BTL_skilllist row IDs for the 5 cancel gems (0 when Vanilla/uninitialized).
const CustomSkillIds& getCustomSkillIds();

// Returns the cancel gem skill ID matching a given cf::Element (or 0 if none / Vanilla).
u16 getCustomSkillIdForElement(u8 element);

// Reads the summed/capped value of a custom cancel gem from an actor's equipped gem table.
s32 getGemValue(const CfObjectActor* actor, u16 skillId);

// Per-frame tick from CActParamAnimGame::stepAnimFrame.
void onFrameTick(CfObjectActor* actor, bool hasActionInput, s32 requestedActionNo);

// Called from CBattleManager::hitTargets after a hit resolves.
void onHit(CfObjectActor* actor, bool landed);

// Called from CActParamAnimGame::tryArtCancel() during CActParamData::updateTrack().
// Returns 1 if an art cancel transition was started, 0 otherwise.
int tryCancel(CfObjectActor* actor, CActParamAnimGame* anim);

// Called from CfObjectImplMove::onTransition when an actor changes action kind.
void onTransition(CfObjectActor* actor, u32 prevKind, u32 nextKind);

// Called from CBattleManager::startMove to apply timed-cancel recast, gauge, and VFX/SFX.
void onStartMove(CfObjectActor* actor, CAttackParam* subObj);

// Returns the extra damage/heal rate (+0.10f + Cancel Power gem) if the actor's active move was a timed cancel.
f32 getActiveDamageBonus(const CfObjectActor* actor);
f32 getActiveHealBonus(const CfObjectActor* actor);

// Clears cancel tracking state for one actor or all actors.
void resetActor(const CfObjectActor* actor);
void resetAll();

// Telemetry snapshot for automated tests and verification.
struct Telemetry {
    u32 totalCancels = 0;
    u32 timedCancels = 0;
    u32 artToArtCancels = 0;
    bool leaderHitResolved = false;
    s32 leaderFramesSinceHit = -1;
};

Telemetry getTelemetry(const CfObjectActor* leader);

} // namespace art_cancel
} // namespace cf
