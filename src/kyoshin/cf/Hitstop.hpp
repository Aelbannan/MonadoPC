#pragma once

#include "kyoshin/cf/HitstopRules.hpp"
#include "types.h"

namespace cf {
class CfObjectActor;
struct CActorMove;

namespace hitstop {

struct Telemetry {
    u32 totalTriggers = 0;
    u32 activeCount = 0;
    bool leaderActive = false;
    f32 leaderRemaining = 0.0f;
    f32 lastAttackerSeconds = 0.0f;
    f32 lastTargetSeconds = 0.0f;
};

// Called once per frame from CBattleManager::update() with gmScene->getFrameDelta().
void update(f32 frameDelta);

// Called from CBattleManager::carryOutMove() after a blow/effect resolves.
// inflictedReaction is true when the hit inflicted Break, Topple, Daze, Crush, or Burst.
void onHit(CfObjectActor* attacker, CfObjectActor* target, const CActorMove* move, bool inflictedReaction);

// True while the actor's animation/action is frozen by hitstop.
bool isActorHitstopped(const CfObjectActor* actor);

// Clear hitstop state for a single actor (e.g. death / battle removal).
void resetActor(const CfObjectActor* actor);

// Clear all hitstop state (e.g. battle reset / game reset).
void resetAll();

Telemetry getTelemetry(const CfObjectActor* leader);

} // namespace hitstop
} // namespace cf
