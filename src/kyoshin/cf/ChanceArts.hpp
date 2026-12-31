#pragma once

#include <types.h>

#include "kyoshin/cf/ChanceArtRules.hpp"

namespace cf {
class CfObjectActor;

namespace chance_arts {

// From which side a blow of the attacker would hit the target now. Also what CBattleManager::workOutMove goes by.
HitSide getHitSide(CfObjectActor* attacker, CfObjectActor* target);

// A bit for each of the eight slots of the user's arts whose special effect would take place now. 0 outside of a battle.
u32 getChances(CfObjectActor* user);

// The vision that the user can still change
Vision getVision(CfObjectActor* user);

} // namespace chance_arts
} // namespace cf
