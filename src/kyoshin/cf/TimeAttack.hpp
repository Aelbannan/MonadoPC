#pragma once

#include <types.h>

#include <vector>

#include "monado/time_attack.hpp"

struct CfNandPartySnapshot;

// PC version: the mode Time Attack of the Definitive Edition, for one player and in Enhanced profiles. A portal at Leg Pass in
// Tephra Cave opens its page (CMenuTimeAttack), and that leads to an arena on another map, where waves of enemies come one
// after the other while a clock runs. The game is copied before (CfNandManager::copyGame), and afterwards the party goes on
// from that copy: nothing of the challenge stays.
namespace scenery_lamps {
struct Glow;
}

namespace cf {

class CfObjectActor;
class CfObjectEne;
class CAttackParam;
struct CBattleStateEntry;

namespace time_attack {

enum class Phase {
    None, // the game goes on as always, perhaps with the portal
    Leaving, // the screen turns black, then the party goes to the arena or back
    Entering, // the arena loads
    Fighting,
    Won, // a moment before the results
    Results,
    Defeated, // a moment before the question whether to try again
    Asking, // that, or whether to give up. The time stands still
    Interrupted, // something else took the party away: back as soon as that is over
    Returning // the map before the challenge loads
};

bool isEnabled();
// From the start until the party is back: no saving, no menu and no other way out.
bool isActive();
Phase getPhase();
const char* getPhaseName();
const monado::time_attack::Challenge& getChallenge();
int getWave(); // from 0
u32 getFrames(); // that the clock has run
void writeTime(wchar_t (&text)[16], u32 seconds); // as on the clock
const monado::time_attack::Result& getResult();
// Whether the portal is on this map, and whether the leader stands in it and could open the page.
bool isPortalThere();
// The light of the portal, where the map has lamps
void addGlow(std::vector<scenery_lamps::Glow>& glows);
bool canUsePortal();

// What the page asks for. False if it cannot begin now.
bool start();
void finish();
// The button of the main menu, which is closed during a challenge
void askToLeave();

// Once a frame of the field, after its scripts.
void update();
// At the end of a mission, and when a save is loaded.
void reset();

// From the engine:

// The party goes on from a copy or a save. The first one is for each, and forgets the challenge if the save is another one.
// The second one puts the arena in the place of where the copy was made, and returns whether it has.
void beginContinue();
bool changeDestination(u32& mapId, u32& areaId, CfNandPartySnapshot& places);
// Only the enemies of the challenge are in the arena.
bool hidesOtherEnemies();
// The enemy has loaded its values.
void changeEnemy(CfObjectEne& enemy);
// The whole party is beaten. Whether that is a matter of the challenge and no game over.
bool handleDefeat();

// What counts for the score
void noteHeal(CfObjectActor& actor, f32 hp);
void noteChainAttack();
void noteChainArt();
void noteVisionTag();
void noteStatus(CfObjectActor* giver, CfObjectActor& target, const CBattleStateEntry& status);
void noteChanceArt(CfObjectActor& actor, const CAttackParam* art);

} // namespace time_attack
} // namespace cf
