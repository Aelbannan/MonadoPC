// See PartyChanges.hpp.

#include "kyoshin/cf/PartyChanges.hpp"

#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/Talks.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"

namespace cf {
namespace party_changes {
namespace {

bool hasTime(CfObjectActor* member) {
    return !member->isDead() && !fights::isOccupied(member) && !talks::isTalker(member) && !talks::isSpeaker(member);
}

// The one in the field, with separate fights only
CfObjectActor* findMember(int character) {
    for (int i = 0; fights::areSeparate() && i < 3; i++) {
        auto* member = static_cast<CfObjectActor*>(CfGameManager::getPlayer(i));
        if (member != nullptr && member->mDataIndex == character) {
            return member;
        }
    }
    return nullptr;
}

} // namespace

bool canEquip(int character) {
    CfObjectActor* member = findMember(character);
    return member == nullptr || hasTime(member);
}

bool canTakeOff(int character) {
    CfObjectActor* member = findMember(character);
    return member == nullptr || hasTime(member) || member == talks::getTalker();
}

} // namespace party_changes
} // namespace cf
