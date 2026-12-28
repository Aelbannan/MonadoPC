#pragma once

struct CPad;

namespace cf {

class CfObject;

// PC version: with the setting coop a second person steers the second member of the party. The leader stays with
// the first one, who also has the camera, the menus and the conversations. See CtrlPartner.
namespace player_two {

// Takes over the second controller, once a frame. `enabledFlags`: the inputs that the game listens to.
void updatePad(u32 enabledFlags);
// Port 1 has to stay connected (CfPadTask).
bool isEnabled();
// The setting is on and there is a second controller.
bool isPresent();
CPad* getPad();

// Whether the second person steers this object.
bool isSteering(const CfObject* object);
// For now: events, chain attacks and visions move the whole party, also the member of the second person.
bool isLeftToComputer();
// Whether a person steers it right now and not the computer: the leader, or the second member.
bool isSteeredByPerson(const CfObject* object);

} // namespace player_two
} // namespace cf
