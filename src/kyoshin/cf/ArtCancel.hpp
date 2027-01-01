#pragma once

#include <types.h>
#include "kyoshin/cf/ArtCancelRules.hpp"

namespace cf {

class CfObjectActor;
class CActParamAnimGame;
class CAttackParam;

namespace art_cancel {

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

// Whether the actor's active move was a timed cancel, which does more damage or heals more (ArtCancelRules.hpp).
bool isActiveMoveTimedCancel(const CfObjectActor* actor);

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
