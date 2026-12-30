// See PartyChanges.hpp.

#include "kyoshin/cf/PartyChanges.hpp"

#include "kyoshin/MenuUtil.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfRes.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/Fights.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/Players.hpp"
#include "kyoshin/cf/Talks.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"

#include <algorithm>
#include <utility>

namespace cf {
namespace party_changes {
namespace {

constexpr f32 kWithRange = 25.0f; // in meters. As for those who weigh in on a talk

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

// The one who has the page open, when nothing else needs the party as it is
CfObjectActor* findReader() {
    const int owner = player_menus::getOwner();
    CfObjectActor* reader = owner >= 0 ? players::get(owner) : nullptr;
    for (int i = 0; i < players::getCount(); i++) {
        if (i != owner && player_menus::isReading(players::get(i))) {
            return nullptr; // on their page the characters are in the order of the party as well
        }
    }
    // The object of the leader runs the talks of all
    const bool isBusy = talks::countRunning() != 0 || fights::isAnybodyLeftAlone() || !talks::canBegin(reader) ||
                        CfGameManager::isInPresentation() || CfRes_isInRealtimeEvent() || !CfGameManager::isFieldReady();
    return reader != nullptr && !isBusy && reader->isReady() && hasTime(reader) ? reader : nullptr;
}

bool isInReserve(int character) {
    const int* ids = CtrlObjectParamWork::getSlots()->getIds();
    return std::find(ids, ids + players::kMaxCount, character) == ids + players::kMaxCount;
}

bool isGuest(int place) { return CtrlObjectParamWork::getCharEntry(getPartyPcId(place))->mParam.mNamed == 1; }

} // namespace

bool canEquip(int character) {
    CfObjectActor* member = findMember(character);
    return member == nullptr || hasTime(member);
}

bool canChangeLevel(int character) {
    return (player_menus::getAsker() == 0 || isOwnCharacter(character)) && canEquip(character);
}

bool isOwnCharacter(int character) {
    const CfObjectActor* own = players::get(player_menus::getAsker());
    return own != nullptr && own->mDataIndex == character;
}

bool canTakeOff(int character) {
    CfObjectActor* member = findMember(character);
    return member == nullptr || hasTime(member) || member == talks::getTalker();
}

bool canMove(int place) {
    if (!fights::areSeparate()) {
        return true;
    }
    CfObjectActor* reader = findReader();
    const int character = getPartyPcId(place);
    CfObjectActor* member = findMember(character);
    if (reader == nullptr || member == nullptr) {
        return reader != nullptr && isInReserve(character);
    }
    if (players::isPlayer(member)) {
        return member == reader;
    }
    return member->isReady() && hasTime(member) && (*member->getPosVector() - *reader->getPosVector()).lenSq() <= kWithRange * kWithRange;
}

bool canSwap(int first, int second) {
    if (!fights::areSeparate()) {
        return true;
    }
    for (const auto& [place, other] : {std::pair(first, second), std::pair(second, first)}) {
        const bool isOfPlayer = players::isPlayer(findMember(getPartyPcId(place)));
        if (!canMove(place) || (isOfPlayer && isGuest(other))) {
            return false; // nobody can steer a guest
        }
    }
    return true;
}

} // namespace party_changes
} // namespace cf
