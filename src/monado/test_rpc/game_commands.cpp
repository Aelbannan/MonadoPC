// The part of the test RPC that knows the game. See test_rpc.hpp.
//
// All of it runs between two frames, on the thread of the window, which is the game's main thread too.
// A command first checks everything that the game itself takes for granted: a request that makes no
// sense at this point has to end with an error, not with a crash.

// First: the SDK headers would include it inside extern "C"
#include <types.h>

#include "game_commands.hpp"

#include "monado/fast_loading.hpp"
#include "monado/gambits.hpp"
#include "monado/steady_frames.hpp"
#include "test_rpc.hpp"

#include "kyoshin/CMainMenu.hpp"
#include "kyoshin/CQuestWindow.hpp"
#include "kyoshin/CSaveLoad.hpp"
#include "kyoshin/CSysWinBuff.hpp"
#include "kyoshin/CSysWinScenarioLog.hpp"
#include "kyoshin/CSysWinSelect.hpp"
#include "kyoshin/CSystemWindow.hpp"
#include "kyoshin/CTalkWindow.hpp"
#include "kyoshin/CTaskGame.hpp"
#include "kyoshin/CUICfManager.hpp"
#include "kyoshin/CUIWindowManager.hpp"
#include "kyoshin/cf/CPcEffect07.hpp"
#include "kyoshin/cf/CTaskREvent.hpp"
#include "kyoshin/cf/CTaskREvtSequence.hpp"
#include "kyoshin/cf/CfBdat.hpp"
#include "kyoshin/cf/CfGameFlag.hpp"
#include "kyoshin/cf/CfGameManager.hpp"
#include "kyoshin/cf/CfGameManagerData.hpp"
#include "kyoshin/cf/CfPopManager.hpp"
#include "kyoshin/cf/CfObjectManager.hpp"
#include "kyoshin/cf/CfRes.hpp"
#include "kyoshin/cf/CItem.hpp"
#include "kyoshin/cf/CtrlObjectParam.hpp"
#include "kyoshin/cf/CameraLock.hpp"
#include "kyoshin/cf/ArtCancel.hpp"
#include "kyoshin/cf/Hitstop.hpp"
#include "kyoshin/cf/ImprovedPartyAI.hpp"
#include "kyoshin/cf/ElementalAutoAttack.hpp"
#include "kyoshin/cf/BattleEffects.hpp"
#include "kyoshin/cf/CustomStatuses.hpp"
#include "kyoshin/cf/ToppleLockout.hpp"
#include "kyoshin/cf/EnhancedBdat.hpp"
#include "kyoshin/menu/CMenuZeal.hpp"
#include "kyoshin/menu/EnhancedChainList.hpp"
#include "kyoshin/menu/CMenuBattleChain.hpp"
#include "kyoshin/cf/GemRegistry.hpp"
#include "kyoshin/cf/ChanceArts.hpp"
#include "kyoshin/menu/CMenuEnemyState.hpp"
#include "kyoshin/menu/StatusIcons.hpp"
#include "kyoshin/cf/ExpertMode.hpp"
#include "kyoshin/cf/PlayerMenus.hpp"
#include "kyoshin/cf/Talks.hpp"
#include "kyoshin/cf/TestJump.hpp"
#include "kyoshin/cf/TimeAttack.hpp"
#include "kyoshin/cf/CfMapEffectManager.hpp"
#include "kyoshin/cf/CfMapMineManager.hpp"
#include "kyoshin/cf/CfNandManager.hpp"
#include "kyoshin/cf/object/CfObjectActor.hpp"
#include "kyoshin/cf/object/CfObjectEne.hpp"
#include "kyoshin/cf/object/CfObjectMove.hpp"
#include "kyoshin/cf/object/CfObjectNpc.hpp"
#include "kyoshin/makecrystal/CMenuMakeCrystal.hpp"
#include "kyoshin/menu/CMenuArtsSelect.hpp"
#include "kyoshin/menu/CMenuArtsSet.hpp"
#include "kyoshin/menu/CMenuCollepedia.hpp"
#include "kyoshin/menu/CMenuEnhancements.hpp"
#include "kyoshin/menu/CMenuBestiary.hpp"
#include "kyoshin/menu/CMenuExpertMode.hpp"
#include "kyoshin/menu/CMenuItem.hpp"
#include "kyoshin/menu/CMenuPTState.hpp"
#include "kyoshin/menu/CMenuPassiveSkill.hpp"
#include "kyoshin/menu/CMenuGetItem.hpp"
#include "kyoshin/menu/CMenuGetItemMulti.hpp"
#include "kyoshin/menu/CMenuItemExchange.hpp"
#include "kyoshin/menu/CMenuKizunaTalkList.hpp"
#include "kyoshin/menu/CMenuKizunagram.hpp"
#include "kyoshin/menu/CMenuMapSelect.hpp"
#include "kyoshin/menu/CMenuMapSelectSC.hpp"
#include "kyoshin/menu/CMenuPTChangeNotice.hpp"
#include "kyoshin/menu/CMenuPlayAward.hpp"
#include "kyoshin/menu/CMenuQuestLog.hpp"
#include "kyoshin/menu/CMenuSave.hpp"
#include "kyoshin/menu/CMenuSkipTimer.hpp"
#include "kyoshin/menu/CMenuOption.hpp"
#include "kyoshin/menu/CMenuSelectShop.hpp"
#include "kyoshin/menu/CMenuShopBuy.hpp"
#include "kyoshin/menu/CMenuShopSell.hpp"
#include "kyoshin/menu/CMenuProfiles.hpp"
#include "kyoshin/menu/CMenuTitle.hpp"
#include "kyoshin/menu/CMenuTutorial.hpp"
#include "kyoshin/menu/CMenuTutorialList.hpp"
#include "kyoshin/menu/MenuSnd.hpp"
#include "monolib/device/CDeviceFile.hpp"
#include "monolib/math.hpp"
#include "monolib/scn/CScn.hpp"
#include "monolib/scn/CScnItemCamera.hpp"
#include "monolib/scn/CScnNw4r.hpp"
#include "monolib/scn/CScnRootNw4r.hpp"
#include "monolib/scn/SplitScreen.hpp"
#include "../../../libs/monolib/src/scn/Water.hpp"
#include "../save/save_sidecar.hpp"
#include "monolib/util/MemManager.hpp"
#include "monolib/work/CWorkThreadSystem.hpp"
#include "monolib/core/CEffectPool.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <optional>

namespace monado {
namespace test_rpc {
namespace {

using GameManager = cf::CfGameManager;

constexpr int kEventCount = 174; // of sCTaskREventNameSuffixes
constexpr int kBattleMembers = 3;
constexpr size_t kPartySize = 9; // what setParty reads
// The game has no model for Fiora from this step of the story on, and none for the Mechon before it:
// see CfGameManager::requestPartyResources. A party with the wrong one has a member that is never made.
constexpr u32 kMechonStoryProgress = 42;

int s_requestedCutscene = -1;

bool isMissionRunning() {
    const CTaskGame* game = CTaskGame::getInstance();
    return game != nullptr && game->mFlags.test(CTaskGame::FLAG_MISSION_RUNNING) &&
           GameManager::isManagerInitialized();
}

// Why the party cannot be replaced and no cutscene can start now. nullptr if both are possible.
// In the split screen one player can start something while another one is in a menu
const char* getBusyReason(bool allowsOwnMenu = false) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    if (GameManager::testGameFlags(GAME_FLAG_MAP_JUMP) || !GameManager::isFieldReady() ||
        GameManager::hasSceneCommands()) {
        return "the map is loading";
    }
    if (s_requestedCutscene >= 0 || cf::CTaskREvent::isActiveSeq() ||
        cf::CTaskREvtSequence::getInstance() != nullptr ||
        GameManager::testGameFlags(GAME_MASK_REALTIME_EVENT)) {
        return "a cutscene is loading or playing";
    }
    if (GameManager::testGameFlags(GAME_MASK_BUSY | GAME_MASK_EVENT_SCENE | GAME_FLAG_EVENT |
                                   GAME_FLAG_EVENT_QUIT | GAME_FLAG_GAME_OVER)) {
        return "an event, a talk or a treasure box is active";
    }
    if (GameManager::isInBattle()) {
        return "a battle is on";
    }
    if ((CMainMenu::isOpen() && !(allowsOwnMenu && cf::player_menus::isApart())) || CUIWindowManager::isBlocking(1) || GameManager::isSceneStopped() ||
        !cf::CTaskREvent::isFullyIdle()) {
        return "a menu or a window is open, or the game is paused";
    }
    const int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
    for (int i = 0; i < kBattleMembers; i++) {
        cf::CfObjectMove* player = GameManager::getPlayer(i);
        if (player == nullptr ? i == 0 || ids[i] != 0 : !player->isReady()) {
            return "the party is loading";
        }
    }
    return nullptr;
}

// An empty string if the character can be in the party at that step of the story.
std::string checkMember(int id, u32 storyProgress) {
    if (id == cf::CHARA_FIORA && storyProgress >= kMechonStoryProgress) {
        return "Fiora (3) only exists before step 42 of the story, which is at " +
               std::to_string(storyProgress) + ": take 8";
    }
    if (id == cf::CHARA_FIORA_MECHON && storyProgress < kMechonStoryProgress) {
        return "the Mechon Fiora (8) only exists from step 42 of the story on, which is at " +
               std::to_string(storyProgress) + ": use set_story_progress first, or take 3";
    }
    return "";
}

// Whether each of those who fight can get one of the game's few slots for characters. People of a scene can hold
// some, and the game does not check for a member that it could not make.
bool hasSlots(const std::vector<int>& members) {
    const size_t needed = std::min<size_t>(members.size(), kBattleMembers);
    const auto isWanted = [&](int id) {
        // Each Fiora takes over the slot of the other one
        const int other = id == cf::CHARA_FIORA          ? cf::CHARA_FIORA_MECHON
                          : id == cf::CHARA_FIORA_MECHON ? cf::CHARA_FIORA
                                                         : id;
        const auto end = members.begin() + needed;
        return std::find_if(members.begin(), end, [&](int member) { return member == id || member == other; }) != end;
    };
    size_t usable = 0;
    for (auto& slot : cf::CfRes::getInstance()->mPcSlots) {
        usable += slot.getRefCount() == 0 || isWanted(slot.getId());
    }
    return usable >= needed;
}

std::string setParty(const std::vector<int>& members) {
    if (const char* reason = getBusyReason()) {
        return reason;
    }
    if (members.empty() || members.size() > 7) {
        return "a party has 1 to 7 members";
    }
    const u32 storyProgress = GameManager::getStoryProgress();
    for (size_t i = 0; i < members.size(); i++) {
        if (members[i] < cf::CHARA_SHULK || members[i] > cf::CHARA_FIORA_MECHON) {
            return "there is no character " + std::to_string(members[i]) + ", only 1 to 8";
        }
        for (size_t j = 0; j < i; j++) {
            if (members[j] == members[i]) {
                return "character " + std::to_string(members[i]) + " is there twice";
            }
        }
        const std::string error = checkMember(members[i], storyProgress);
        if (!error.empty()) {
            return error;
        }
    }

    if (!hasSlots(members)) {
        return "other characters of the scene use the memory that the party needs";
    }

    ml::CVec3 positions[kBattleMembers];
    float angles[kBattleMembers];
    for (int i = 0; i < kBattleMembers; i++) {
        // Those who are new stand where the leader is
        cf::CfObjectMove* player = GameManager::getPlayer(i);
        cf::CfObjectMove* place = player != nullptr ? player : GameManager::getPlayer(0);
        positions[i] = *place->getPosVector();
        angles[i] = place->getRotY();
    }

    // Like the script command that changes the party. This also gives those who join their equipment,
    // without which a character has no weapon and the menus crash.
    s16 list[kPartySize] = {};
    for (size_t i = 0; i < members.size(); i++) {
        list[i] = static_cast<s16>(members[i]);
    }
    GameManager::setParty(list, 1);
    // Those who were there already keep their order, but the first one shall lead
    int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
    for (size_t i = 0; i < kPartySize; i++) {
        ids[i] = list[i];
    }
    GameManager::changeLeader(static_cast<u16>(list[0]), 1);

    for (int i = 0; i < kBattleMembers; i++) {
        if (cf::CfObjectMove* player = GameManager::getPlayer(i)) {
            player->setPos(&positions[i]);
            player->setRotY(angles[i]);
        }
    }
    return GameManager::getPlayer(0) != nullptr ? "" : "the game did not make the leader";
}

// Whether everybody in the party exists at that step of the story.
std::string checkParty(uint32_t value) {
    const int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
    for (size_t i = 0; i < kPartySize; i++) {
        if (!checkMember(ids[i], value).empty()) {
            return "character " + std::to_string(ids[i]) +
                   " does not exist at that step of the story: use set_party first";
        }
    }
    return "";
}

std::string setStoryProgress(uint32_t value) {
    if (const char* reason = getBusyReason()) {
        return reason;
    }
    if (std::string error = checkParty(value); !error.empty()) {
        return error;
    }
    GameManager::setStoryProgress(value, true);
    return "";
}

std::string setFlag(uint32_t flag, uint32_t value) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    setGameFlag(flag, value);
    return getGameFlag(flag) == value ? "" : "the flag cannot have that value";
}

std::string setClock(int hour, int minute) {
    if (const char* reason = getBusyReason()) {
        return reason;
    }
    GameManager::setClock(hour, minute, 1); // the people go where they are at that time
    return "";
}

std::string playCutscene(const std::string& name) {
    if (const char* reason = getBusyReason(true)) {
        return reason;
    }
    for (int i = 0; i < kEventCount; i++) {
        if (name == sCTaskREventNameSuffixes[i]) {
            // The game's own list of all events. It goes to the right map first.
            // In a real game the map changes after one that was skipped. Else the next one cannot be skipped
            gmPauseFlags &= ~PAUSE_FLAG_EVENT_SKIP;
            gEventMgr->mListIndex = i;
            s_requestedCutscene = i;
            return "";
        }
    }
    return "there is no cutscene '" + name + "'; see sCTaskREventNameSuffixes in CTaskREvent.cpp";
}

// CTutorial::load does not expect a missing file
bool hasTutorial(uint32_t id) {
    char path[0x40];
    std::snprintf(path, sizeof(path), "menu/jp/tpl/%c_ttrl_%03u.arc",
                  GameManager::isClassicController(-1) ? 'c' : 'r', static_cast<unsigned>(id));
    return CDeviceFile::getFileSize(path, 1) >= 0;
}

std::string openTutorial(uint32_t id) {
    if (const char* reason = getBusyReason()) {
        return reason;
    }
    if (!hasTutorial(id)) {
        return "there is no tutorial " + std::to_string(id);
    }
    return CUICfManager::createTutorialMenu(id, nullptr, 1) != nullptr ? "" : "the game refused to open it";
}

// --- Loading a save without the menus ---
//
// Like the load menu of the title screen, also out of a running game: the mission ends with all that belongs to it, and
// another one begins with the save. The load menu of the field would keep the managers of the old one.

enum class LoadStep { None, Waiting, ReadingSlots, Queued, Reading, Starting, Done, Failed };

LoadStep s_loadStep = LoadStep::None;
int s_loadSlot = 0; // 1 to 3, 0 for the newest
std::string s_loadError;
bool s_isLoadCancelled = false; // takes effect when the files that are being read have been read
CSLData s_loadSlots;

bool isLoading() {
    return s_loadStep != LoadStep::None && s_loadStep != LoadStep::Done && s_loadStep != LoadStep::Failed;
}

void failLoad(const std::string& error) {
    s_loadStep = LoadStep::Failed;
    s_loadError = error;
}

// The game looks at a request for another mission in these
bool canStartLoad() {
    const CTaskGame* game = CTaskGame::getInstance();
    return game != nullptr && gpCfNandManager != nullptr && !cf::CfNandManager::isQueueBusy() &&
           (game->isMoveFunc(&CTaskGame::moveTitle) || game->isMoveFunc(&CTaskGame::moveMission) ||
            game->isMoveFunc(&CTaskGame::moveLoadMenu) || game->isMoveFunc(&CTaskGame::moveOptionMenu) ||
            game->isMoveFunc(&CTaskGame::moveProfilesMenu));
}

// A test begins with the same random numbers, whether the game has just started, which takes them from the clock, or has
// used many already. Also with the same work in the first frame: some is done in every second frame only.
void startTheSame() {
    ml::math::mtInit(0);
    std::srand(1);
    gmFrameCounter = 0;
    monado::steady_frames::restartSound();
}

// Reads the slots for the load alone: a save menu can be open that has its own.
void onLoadSlotRead(u32, u32 slot, u32 ok, s32, void*) {
    s_loadSlots.mRead[slot - 1] = true;
    s_loadSlots.mValid[slot - 1] = ok != 0;
}

void readLoadSlots() {
    CSLData* const ofMenu = gCSLDataInstance;
    s_loadSlots = CSLData();
    s_loadSlots.allocBufs();
    gCSLDataInstance = ofMenu;
    for (int i = 0; i < 3; i++) {
        s_loadSlots.mRead[i] = false;
        cf::CfNandManager::queueSlotRead(s_loadSlots.mBuf[i], i + 1, &onLoadSlotRead);
    }
}

void freeLoadSlots() {
    CSLData* const ofMenu = gCSLDataInstance;
    s_loadSlots.freeBufs();
    gCSLDataInstance = ofMenu;
}

void onSaveRead(u32, u32, u32 ok, s32, void*) {
    if (s_loadStep != LoadStep::Reading) {
        return;
    }
    if (s_isLoadCancelled) {
        s_loadStep = LoadStep::None;
        return;
    }
    if (ok == 0) {
        failLoad("the save cannot be read");
        return;
    }
    s_requestedCutscene = -1;
    cf::test_jump::cancel();
    gSaveLoadOperation = CSaveLoad::OPERATION_LOAD;
    CTaskGame::startLoadedGame();
    s_loadStep = LoadStep::Starting;
}

void updateLoad() {
    if (s_isLoadCancelled && (s_loadStep == LoadStep::Waiting || s_loadStep == LoadStep::Queued)) {
        s_loadStep = LoadStep::None;
    }
    switch (s_loadStep) {
    case LoadStep::Waiting:
        if (canStartLoad()) {
            readLoadSlots();
            s_loadStep = LoadStep::ReadingSlots;
        }
        break;
    case LoadStep::ReadingSlots:
        if (s_loadSlots.isReady()) {
            const int newest = s_loadSlots.findNewestSlot() + 1;
            const bool isThere = s_loadSlot == 0 ? newest != 0 : s_loadSlots.getSlot(static_cast<u8>(s_loadSlot - 1)) != nullptr;
            freeLoadSlots();
            if (s_isLoadCancelled) {
                s_loadStep = LoadStep::None;
                break;
            }
            if (!isThere) {
                failLoad(s_loadSlot == 0 ? "there is no save" : "there is no save in slot " + std::to_string(s_loadSlot));
                break;
            }
            s_loadSlot = s_loadSlot != 0 ? s_loadSlot : newest;
            s_loadStep = LoadStep::Queued;
        }
        break;
    case LoadStep::Queued:
        if (canStartLoad()) {
            s_loadStep = LoadStep::Reading;
            cf::CfNandManager::queueLoad(s_loadSlot, &onSaveRead);
        }
        break;
    case LoadStep::Starting: {
        // The old mission still looks ready until the new one has taken over
        const CTaskGame* game = CTaskGame::getInstance();
        if (game == nullptr || (gmGameFlags & GAME_FLAG_MAP_ENTERED) == 0) {
            // Also for the enemies that the map begins with. The old mission has used some until its end.
            startTheSame();
        }
        if (game != nullptr && !game->mFlags.test(CTaskGame::FLAG_NEW_MISSION) &&
            game->isMoveFunc(&CTaskGame::moveMission) && getBusyReason() == nullptr) {
            startTheSame();
            s_loadStep = LoadStep::Done;
        }
        break;
    }
    default:
        break;
    }
}

std::string startLoad(int slot) {
    if (isLoading()) {
        return "a save is being loaded";
    }
    s_loadSlot = slot;
    s_loadError.clear();
    s_isLoadCancelled = false;
    s_loadStep = LoadStep::Waiting;
    return "";
}

// Once the new mission has begun it goes on.
void cancelLoad() { s_isLoadCancelled = true; }

bool isSaving() { return gpCfNandManager != nullptr && cf::CfNandManager::isQueueBusy(); }

bool hasLoaded(std::string& error, std::string& obstacle) {
    error = s_loadError;
    if (s_loadStep == LoadStep::Done || s_loadStep == LoadStep::Failed) {
        return true;
    }
    const char* reason = getBusyReason();
    obstacle = s_loadStep == LoadStep::Waiting || s_loadStep == LoadStep::Queued
                   ? "the title screen or a mission, and the end of other work with the saves"
               : s_loadStep == LoadStep::ReadingSlots || s_loadStep == LoadStep::Reading ? "the save file"
               : reason != nullptr                                                       ? reason
                                                                                         : "the new mission";
    return false;
}

// What a fight can leave behind in a character, a line for each value. Numbers of objects and pointers only by whether
// there is one, as they differ from one start of the game to the next.
// `isLive`: a character on the field, whose timer goes on with every frame.
void describeBattleState(std::string& text, const std::string& who, cf::CActorParam& param, bool isLive) {
    const auto add = [&](const std::string& what, double value) {
        char line[160]; // ten digits are enough for all 32 bits of a flag word
        std::snprintf(line, sizeof(line), "%s %s: %.10g\n", who.c_str(), what.c_str(), value);
        text += line;
    };
    const auto addMove = [&](const std::string& what, const cf::CActorMove& move) {
        add(what + ".action", static_cast<double>(move.mActionNo));
        add(what + ".branch", move.mActBranch);
        add(what + ".has_target", move.mTargetId != 0);
        add(what + ".has_art", move.mArts != nullptr);
        add(what + ".has_parent", move.mParent != nullptr);
        int targets = 0;
        for (const u32 id : move.mTargetIds) {
            targets += id != 0;
        }
        add(what + ".targets", targets);
        for (int i = 0; i < cf::CActorMove::ROLL_COUNT; ++i) {
            add(what + ".roll" + std::to_string(i), static_cast<double>(move.mRolls[i]));
        }
        add(what + ".base_damage", move.mBaseDamage);
        add(what + ".damage_rate", move.mDamageRate);
        add(what + ".added_damage", move.mAddedDamage);
        add(what + ".full_damage", move.mFullDamage);
        add(what + ".target_hp", move.mTargetHp);
        add(what + ".attacker_hp", move.mAttackerHp);
        add(what + ".hits_left", move.mHitsLeft);
        add(what + ".absorb_left", move.mAbsorbLeft);
        add(what + ".damage", move.mDamage);
        add(what + ".result", static_cast<double>(move.mFlags[0].flags));
        add(what + ".kind", static_cast<double>(move.mFlags[1].flags));
        add(what + ".serial", move.mSerial);
    };
    for (int i = 0; i < 10; ++i) {
        addMove("move" + std::to_string(i), param.mMoves[i]);
    }
    addMove("move_snapshot", param.mMoveSnapshot);
    addMove("selected_move", param.mSelectedMove);
    add("move_index", param.mMoveIndex);
    for (int i = 0; i < 8; ++i) {
        const cf::CActorHate& hate = param.mHateTable.mEntries[i];
        const std::string what = "hate" + std::to_string(i);
        add(what + ".has_actor", hate.mActorId != 0);
        add(what + ".fixed", hate.mFixed);
        add(what + ".timed1", hate.mTimed1);
        add(what + ".timed2", hate.mTimed2);
        add(what + ".loss1", hate.mLoss1);
        add(what + ".loss2", hate.mLoss2);
    }
    for (int i = 0; i < 0x68; ++i) {
        const cf::CBattleStateEntry& status = param.mStatus.entries[i];
        const std::string what = "status" + std::to_string(i);
        add(what + ".id", status.mId);
        add(what + ".value", status.mValue);
        add(what + ".time", status.mTime);
        add(what + ".value2", status.mValue2);
        add(what + ".value3", status.mValue3);
        add(what + ".max_value", status.mMaxValue);
        add(what + ".rate", status.mRate);
        add(what + ".source", static_cast<double>(status.mSource));
        add(what + ".interval", status.mInterval);
        add(what + ".group", status.mGroup);
        add(what + ".serial", status.mMoveSerial);
        add(what + ".has_giver", status.mGiverId != 0);
        if (!isLive) {
            add(what + ".time_left", status.mTimeLeft);
            add(what + ".interval_left", status.mIntervalLeft);
        }
        add(what + ".flags", static_cast<double>(status.mFlags));
    }
    add("held_status", static_cast<double>(param.mHeldStatusId));
    add("anti_state", param.mAntiState);
    add("resi_state", param.mResiState);
    add("has_last_target", param.mLastTargetId != 0);
    if (!isLive) {
        add("attack_timer", param.mAttackTimer);
    }
    add("down_gauge", param.mDownGauge);
    add("faint_gauge", param.mFaintGauge);
    add("tension", param.mTension.mValue);
    add("tension_level", param.mTension.mLevel);
    add("hp", param.getHp());
    add("actor_flags", static_cast<double>(param.mActorFlags));
}

// What a save would have in it now, one file for each part. Not the picture, the time played, and where everybody stands,
// which are never the same twice.
std::string dumpSave(const std::string& directory) {
    if (const char* reason = getBusyReason()) {
        return reason;
    }
    const auto write = [&](const char* name, const void* data, size_t size) {
        std::FILE* file = std::fopen((directory + "/" + name + ".bin").c_str(), "wb");
        if (file == nullptr) {
            return false;
        }
        const bool isWritten = std::fwrite(data, 1, size, file) == size;
        return std::fclose(file) == 0 && isWritten;
    };
    auto work = std::make_unique<CfNandWorkBuf>();
    std::memset(static_cast<void*>(work.get()), 0, sizeof(CfNandWorkBuf));
    work->pack();
    MineSaveRecord mines[150];
    std::memset(static_cast<void*>(mines), 0, sizeof(mines));
    cf::CfMapMineManager::saveToRecords(mines);
    std::vector<u32> expertMode; // one by one: the struct has unused bytes
    for (const monado::expert_mode::Character& character : cf::expert_mode::getState()) {
        expertMode.push_back(character.reserve);
        expertMode.push_back(character.highestLevel);
    }
    const auto loadouts = std::make_unique<monado::loadouts::ActiveState>(); // too large for the stack
    monado::loadouts::copyActiveState(*loadouts);
    const auto gambits = std::make_unique<monado::gambits::ActiveState>();
    monado::gambits::copyActiveState(*gambits);
    const std::string texts[] = {monado::save::writeTransmogJson(monado::transmog::getActiveState()),
                                 monado::transmog::writeUnlocksJson(monado::transmog::getUnlockedEquipRows(),
                                                                    monado::transmog::getUnlockedWeaponRows()),
                                 monado::loadouts::writeLoadoutsJson(*loadouts),
                                 monado::save::writeCameraLockJson(cf::camera_lock::getState()),
                                 monado::gambits::writeGambitsJson(*gambits),
                                 monado::bestiary::writeJson(cf::bestiary::getState())};
    std::string battle;
    for (int id = 1; id < 14; ++id) {
        describeBattleState(battle, "kept" + std::to_string(id), cf::CtrlObjectParamWork::getCharEntry(static_cast<u16>(id))->mParam, false);
    }
    for (int i = 0; i < 3; ++i) {
        if (cf::CfObjectActor* actor = getObjectActor(cf::CfGameManager::getPlayer(i))) {
            describeBattleState(battle, "member" + std::to_string(i), *actor, true);
        }
    }
    const bool isWritten = write("battle", battle.data(), battle.size()) &&
                           write("flags", getGameFlagData(), getGameFlagDataSize()) &&
                           write("characters_head", work->head, sizeof(work->head)) &&
                           write("characters", work->entry, sizeof(work->entry)) &&
                           write("items", spItemBlock, 0x12120) &&
                           write("mines", mines, sizeof(mines)) &&
                           write("expert_mode", expertMode.data(), expertMode.size() * sizeof(u32)) &&
                           write("transmog", texts[0].data(), texts[0].size()) &&
                           write("transmog_unlocks", texts[1].data(), texts[1].size()) &&
                           write("loadouts", texts[2].data(), texts[2].size()) &&
                           write("camera_lock", texts[3].data(), texts[3].size()) &&
                           write("gambits", texts[4].data(), texts[4].size()) &&
                           write("bestiary", texts[5].data(), texts[5].size()) &&
                           write("random", ml::MTRand::getInstance(), 625 * sizeof(u32)) /* without a pointer that may be old */ &&
                           write("options", CGameOption::getInstance(), 0x40);
    return isWritten ? "" : "cannot write into " + directory;
}

void update() {
    updateLoad();
    if (s_requestedCutscene < 0) {
        return;
    }
    if (gEventMgr == nullptr) {
        s_requestedCutscene = -1;
    } else if (gEventMgr->mListIndex != s_requestedCutscene) {
        // It was taken from the list, which would go on with the next one
        gEventMgr->mListIndex = -1;
        s_requestedCutscene = -1;
    }
}

std::string startJump(const Jump& jump) {
    if (jump.storyProgress >= 0) {
        if (std::string error = checkParty(static_cast<uint32_t>(jump.storyProgress)); !error.empty()) {
            return error;
        }
    }
    cf::test_jump::request(jump.map, jump.area,
                           ml::CVec3(jump.position[0], jump.position[1], jump.position[2]), jump.yaw,
                           jump.storyProgress);
    return "";
}

bool hasArrived(std::string& obstacle) {
    if (cf::test_jump::getState() == cf::test_jump::State::Arrived) {
        return true;
    }
    obstacle = cf::test_jump::getObstacle();
    if (obstacle.empty()) {
        obstacle = "the game";
    }
    return false;
}

std::string placeMember(int member, const float (&position)[3]) {
    if (!isMissionRunning() || GameManager::testGameFlags(GAME_FLAG_MAP_JUMP) || !GameManager::isFieldReady()) {
        return "the map is loading";
    }
    cf::CfObjectMove* object = GameManager::getPlayer(member);
    if (object == nullptr || !object->isReady()) {
        return "there is no member " + std::to_string(member);
    }
    if (cf::talks::isTalker(object)) {
        return "member " + std::to_string(member) + " is in a talk";
    }
    const ml::CVec3 place(position[0], position[1], position[2]);
    object->setPosOnGround(&place, 5.0f);
    return "";
}

// A crystal is nothing without a skill: each has the first one that gems can have, and two make a gem
bool addCrystals(uint32_t count) {
    BdatHeader* skills = cf::CfBdat::spBtlSkillListFileData;
    u16 skill = CBdat::getRowBase(skills);
    while (skill < CBdat::getRowBase(skills) + CBdat::getMaxRow(skills) && BdatGetU8Direct(skills, "lower_E", skill) == 0) {
        skill++;
    }
    for (uint32_t i = 0; i < count; i++) {
        CItemData crystal;
        crystal.initMadeCrystal(1);
        for (int slot = 0; slot < 4; slot++) {
            crystal.getImpl()->setSlotSkill(&crystal, slot, slot == 0 ? skill : 0);
            crystal.getImpl()->setSlotSkillValue(&crystal, slot, slot == 0 ? 60 : 0);
        }
        if (crystal.addToItemBlock(nullptr) == nullptr) {
            return false;
        }
    }
    return true;
}

std::string giveItem(uint32_t id, uint32_t count) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    const BdatHeader* list = cf::CfBdat::getItmItemList();
    if (list == nullptr || id < CBdat::getRowBase(list) || id >= CBdat::getRowBase(list) + CBdat::getMaxRow(list) ||
        BdatGetItemType(static_cast<u16>(id)) == 0) {
        return "there is no item " + std::to_string(id);
    }
    if (BdatGetItemType(static_cast<u16>(id)) == ITEM_KIND_CRYSTAL) {
        return addCrystals(count) ? "" : "there is no room for the crystals";
    }
    return CItemBlock::addItem(static_cast<u16>(id), count) != nullptr ? "" : "there is no room for the item";
}

std::string giveMoney(uint32_t amount) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    const u32 before = CItemBlock::getMoney();
    CItemBlock::addMoney(amount);
    return CItemBlock::getMoney() - before == amount ? "" : "there is no room for all of the money";
}

std::string setHp(bool ofEnemies, int value) {
    if (cf::CfGameManager::getPlayer(0) == nullptr) {
        return "the party is not there";
    }
    reslist<cf::CfObject*>* list = ofEnemies ? getEneObjList() : getPcObjList();
    for (cf::CfObject* object : *list) {
        cf::CfObjectActor* actor = getObjectActor(object);
        if (actor != nullptr && !actor->isDead()) {
            actor->setHp(std::min(static_cast<float>(value), actor->getMaxHp()));
        }
    }
    return "";
}

std::string setStatus(int status, int seconds, bool toLeader, int value, int interval, int giver, bool viaEvent) {
    if (status <= 0 || status >= cf::BATTLE_STATUS_COUNT) {
        return "there is no such status";
    }
    if (status >= cf::BATTLE_STATUS_VANILLA_COUNT && cf::custom_statuses::findById(status) == nullptr) {
        return "custom status is not registered";
    }
    cf::CfObjectActor* leader = getObjectActor(cf::CfGameManager::getPlayer(0));
    if (leader == nullptr || leader->isDead()) {
        return "there is no living leader";
    }
    cf::CfObjectActor* from = getObjectActor(cf::CfGameManager::getPlayer(giver));
    if (from == nullptr) {
        return "nobody is in the giver's place of the party";
    }
    cf::CfObjectActor* target = nullptr;
    if (toLeader) {
        target = leader;
    } else {
        const u32 id = leader->getTargetId();
        target = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
        if (target == nullptr || target->isDead() || (target->mKindFlags & cf::CfObject::KIND_ENE) == 0) {
            return "the leader aims at no enemy";
        }
    }
    cf::CBattleStateEntry entry{};
    entry.mGiverId = from->mObjectId;
    entry.mId = static_cast<u16>(status);
    entry.mValue = value;
    entry.mTime = entry.mTimeLeft = static_cast<float>(seconds);
    entry.mInterval = static_cast<float>(interval); // also the time until the first effect
    if ((viaEvent || status >= cf::BATTLE_STATUS_VANILLA_COUNT) && cf::CBattleManager::getInstance() != nullptr) {
        cf::CBattleManager::getInstance()->applyBattleEvent(from, target, &entry, nullptr);
        if (viaEvent || cf::custom_statuses::isInstantEvent(status)) {
            return "";
        }
    } else {
        target->enterStatusEntry(&entry);
    }
    return target->isStatusActive(status) ? "" : "the target did not take the status";
}

std::string setLockoutTag(const std::string& tag) {
    cf::CfObjectActor* leader = getObjectActor(cf::CfGameManager::getPlayer(0));
    if (leader == nullptr || leader->isDead()) {
        return "there is no living leader";
    }
    const u32 id = leader->getTargetId();
    cf::CfObjectActor* target = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
    if (target == nullptr || target->isDead() || (target->mKindFlags & cf::CfObject::KIND_ENE) == 0) {
        return "the leader aims at no enemy";
    }
    using cf::topple_lockout::LockoutTag;
    if (tag == "auto") target->setLockoutTag(LockoutTag::Auto);
    else if (tag == "none") target->setLockoutTag(LockoutTag::None);
    else if (tag == "elite") target->setLockoutTag(LockoutTag::Elite);
    else if (tag == "boss") target->setLockoutTag(LockoutTag::Boss);
    else return "tag must be auto, none, elite, or boss";
    return "";
}

// As the actions "send stock" and "start chain" of an enemy do, which has saved up enough for its arts.
std::string startEnemyChain() {
    cf::CfObjectActor* leader = getObjectActor(cf::CfGameManager::getPlayer(0));
    const u32 id = leader != nullptr && cf::CfGameManager::isInBattle() ? leader->getTargetId() : 0;
    cf::CfObjectActor* target = id != 0 ? getObjectActor(findObjectById(id)) : nullptr;
    cf::CfObjectEne* enemy = target != nullptr ? getObjectEne(target) : nullptr;
    if (enemy == nullptr || target->isDead()) {
        return "the leader aims at no enemy";
    }
    cf::CfPartyInfo* group = cf::CfPopManager::getInstance()->findParty(enemy->mPopSerial);
    if (group == nullptr) {
        return "the enemy has no group";
    }
    group->mFlags |= cf::CfPartyInfo::FLAG_STOCK;
    if (cf::CBattleManager::getInstance()->mChain.tryActivate(target) == 0) {
        return "the enemy cannot start a chain now";
    }
    for (cf::CfObject* object : *getEneObjList()) { // without enough for an art they would do nothing in their turn
        cf::CfObjectEne* member = getObjectEne(object);
        if (member != nullptr && member->mPopSerial == enemy->mPopSerial) {
            getObjectActor(object)->addTp(100.0f);
        }
    }
    return "";
}

std::string registerCustomStatus(const CustomStatusRequest& req, uint16_t& outId) {
    if (!monado::profiles::isEnhanced()) {
        return "custom statuses require Enhanced mode";
    }
    cf::custom_statuses::Spec spec;
    spec.key = req.key;
    spec.name = req.name;
    spec.helpText = req.helpText;
    spec.kind = static_cast<cf::custom_statuses::Kind>(req.kind);
    spec.element = req.element;
    spec.iconId = req.iconId;
    spec.effectSlot = req.effectSlot;
    spec.isEnemyAura = req.isEnemyAura;
    spec.isInstantEvent = req.isInstantEvent;
    spec.defaultInterval = req.defaultInterval;
    spec.customIconWidth = req.customIconWidth;
    spec.customIconHeight = req.customIconHeight;
    spec.customIconRgba = req.customIconRgba;
    for (const auto& sub : req.subEffects) {
        cf::custom_statuses::SubEffect se;
        se.statusId = sub.statusId;
        se.statusKey = sub.statusKey;
        se.value = sub.value;
        se.value2 = sub.value2;
        se.value3 = sub.value3;
        se.interval = sub.interval;
        se.useParentValue = sub.useParentValue;
        se.silent = sub.silent;
        se.applyToGiver = sub.applyToGiver;
        spec.subEffects.push_back(std::move(se));
    }
    if (!cf::custom_statuses::registerRuntime(std::move(spec))) {
        return "failed to register custom status (invalid spec, duplicate built-in key, or capacity reached)";
    }
    cf::enhanced_bdat::rebuildBuffListTable();
    outId = cf::custom_statuses::getIdByKey(req.key);
    if (outId == 0) {
        cf::custom_statuses::unregisterRuntime(req.key);
        cf::enhanced_bdat::rebuildBuffListTable();
        return "BTL_bufflist is not loaded or has no room for custom status";
    }
    return "";
}

std::vector<CustomStatusInfo> listCustomStatuses() {
    std::vector<CustomStatusInfo> out;
    for (const auto& cs : cf::custom_statuses::getAll()) {
        CustomStatusInfo info;
        info.id = cs.id;
        info.key = cs.spec.key;
        info.name = cs.spec.name;
        info.kind = static_cast<uint8_t>(cs.spec.kind);
        info.element = cs.spec.element;
        info.iconId = cs.spec.iconId;
        info.hasHelp = !cs.spec.helpText.empty();
        info.hasCustomIcon = !cs.customIconTpl.empty();
        info.isBuiltin = cs.isBuiltin;
        info.isEnemyAura = cs.spec.isEnemyAura;
        out.push_back(std::move(info));
    }
    return out;
}

std::string clearCustomStatuses() {
    // Clear any live custom status entries from active PC/enemy actors before mutating the registry
    // so mHeldStatusId, status bits, and VFX slots are cleaned up while metadata is still valid.
    auto clearActorCustomStatuses = [](reslist<cf::CfObject*>* list) {
        if (list == nullptr) return;
        for (cf::CfObject* obj : *list) {
            cf::CfObjectActor* actor = getObjectActor(obj);
            if (actor == nullptr) continue;
            for (const auto& cs : cf::custom_statuses::getAll()) {
                if (!cs.isBuiltin && cs.id >= cf::BATTLE_STATUS_VANILLA_COUNT) {
                    actor->clearStatusId(cs.id);
                }
            }
            if (actor->mHeldStatusId >= cf::BATTLE_STATUS_VANILLA_COUNT) {
                actor->clearHeldStatus();
            }
        }
    };
    if (isMissionRunning()) {
        clearActorCustomStatuses(getPcObjList());
        clearActorCustomStatuses(getEneObjList());
    }
    cf::custom_statuses::clearRuntime();
    cf::enhanced_bdat::rebuildBuffListTable();
    return "";
}

cf::CtrlObjectParamEntry* getLeaderEntry() {
    if (!isMissionRunning() || cf::CfGameManager::getPlayer(0) == nullptr) {
        return nullptr;
    }
    return cf::CtrlObjectParamWork::getCharEntry(cf::CtrlObjectParamWork::getSlots()->getIds()[0]);
}

std::string learnArts(const std::vector<int>& arts, int level) {
    cf::CtrlObjectParamEntry* leader = getLeaderEntry();
    if (leader == nullptr) {
        return "there is no leader";
    }
    BdatHeader* table = CBdat::getInstance()->getFP("pc_arts");
    const int first = CBdat::getRowBase(table), end = first + CBdat::getMaxRow(table);
    for (int art : arts) {
        if (art < first || art >= end || getBdatStringColumnValue(table, "pc", art).b != leader->mCharaId) {
            return "the leader cannot learn the art " + std::to_string(art);
        }
    }
    for (int art : arts) {
        leader->learnArts(art);
    }
    if (level > 0) {
        leader->copyParamFromActor();
        const int weaponType = leader->readWeaponType();
        for (int art : arts) {
            const int index = getBdatStringColumnValue(table, "idx", art).b;
            auto& known = leader->artsTable.rows[weaponType].arts;
            if (index < std::size(known)) known[index].mLevel = static_cast<u8>(level);
        }
        leader->updateParam(0);
        leader->copyParamToActor();
    }
    return "";
}

std::string equipWeapon(int type, int damage) {
    cf::CtrlObjectParamEntry* leader = getLeaderEntry();
    if (leader == nullptr) {
        return "there is no leader";
    }
    const std::string column = "equip_pc" + std::to_string(leader->mCharaId);
    const BdatHeader* items = cf::CfBdat::getItmItemList();
    const BdatHeader* weapons = cf::CfBdat::spItmWpnListFileData;
    const u32 end = CBdat::getRowBase(items) + CBdat::getMaxRow(items);
    u32 best = 0;
    int bestDamage = 0;
    for (u32 row = CBdat::getRowBase(items); row < end && (best == 0 || damage > 0); row++) {
        if (BdatGetItemType(static_cast<u16>(row)) != ITEM_KIND_WEAPON) continue;
        const u16 weapon = getBdatStringColumnValue(items, "itemID", row).h;
        if (getBdatStringColumnValue(weapons, "wpn_type", weapon).b != type ||
            getBdatStringColumnValue(weapons, column.c_str(), weapon).b == 0) continue;
        const int most = getBdatStringColumnValue(weapons, "dmg_hi", weapon).h;
        if (damage > 0 && (most > damage || most <= bestDamage)) continue;
        best = row;
        bestDamage = most;
    }
    if (best != 0) {
        CItemData* item = CItemBlock::addItem(static_cast<u16>(best), 1);
        if (item == nullptr) {
            return "there is no room for the weapon";
        }
        for (u16 i = 0; i < CItemBlock::countPlaces(ITEM_KIND_WEAPON); i++) {
            if (CItemBlock::getKindItem(ITEM_KIND_WEAPON, i) == item) {
                leader->copyParamFromActor();
                leader->setEquipWeapon(i);
                leader->updateParam(0);
                leader->copyParamToActor();
                return "";
            }
        }
        return "the weapon is not in the bag";
    }
    return "the leader has no weapon of that type";
}

std::string fillTalentGauge() {
    if (cf::CfGameManager::getPlayer(0) == nullptr) {
        return "there is no leader";
    }
    for (int i = 0; i < 3; i++) {
        if (cf::CfObjectActor* member = getObjectActor(cf::CfGameManager::getPlayer(i))) member->addTp(100.0f);
    }
    return "";
}

// For the running chain of an Enhanced profile.
std::string setChainRoll(bool isSuccess) {
    cf::CBattleManager* bm = isMissionRunning() ? cf::CBattleManager::getInstance() : nullptr;
    if (bm == nullptr || !bm->mChain.isEnhancedChain()) return "there is no chain attack of the party in Enhanced mode";
    bm->mChain.mChainChance.mForcedRoll = isSuccess ? 1 : 0;
    return "";
}

std::string setPartyGauge(int value) {
    cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    if (battle == nullptr || !isMissionRunning()) {
        return "no mission is running";
    }
    return battle->mPartyGauge.setClamped(value) == value ? "" : "the party gauge is locked until its tutorial";
}

std::string foreseeAll(bool isOn) {
    cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    if (battle == nullptr || !isMissionRunning()) {
        return "no mission is running";
    }
    battle->setFlag(cf::CBattleManager::BATTLE_FLAG_VISION_ALWAYS, isOn);
    return "";
}

std::string changeVision(bool isTalentArt, bool isPhysical) {
    cf::CBattleManager* battle = cf::CBattleManager::getInstance();
    cf::CVisionSub* vision = battle != nullptr && isMissionRunning() ? battle->getActiveVision() : nullptr;
    if (vision == nullptr || vision->mActorId == 0 || vision->mArts == nullptr) {
        return "there is no vision";
    }
    vision->mArts->mArtsType = isTalentArt ? 1 : 0;
    if (isTalentArt) {
        vision->mArts->mFlags |= cf::CAttackParam::ARTS_FLAG_TALENT;
    } else {
        vision->mArts->mFlags &= ~cf::CAttackParam::ARTS_FLAG_TALENT;
    }
    vision->mArts->mAtkType = isPhysical ? cf::CAttackParam::ARTS_ATK_TYPE_PHYSICAL : cf::CAttackParam::ARTS_ATK_TYPE_ETHER;
    return "";
}

// In the body armour, which gets a place for it if it has none
std::string giveHpGem(int percent) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    const BdatHeader* skills = cf::CfBdat::spBtlSkillListFileData;
    const u32 skillEnd = CBdat::getRowBase(skills) + CBdat::getMaxRow(skills);
    u32 skill = CBdat::getRowBase(skills);
    while (skill < skillEnd &&
           (getBdatStringColumnValue(skills, "rvs_status", skill).h != cf::BATTLE_STATUS_MAX_HP_UP ||
            getBdatStringColumnValue(skills, "atr_type", skill).b == 0)) {
        skill++;
    }
    const BdatHeader* items = cf::CfBdat::getItmItemList();
    u32 row = CBdat::getRowBase(items) + CBdat::getMaxRow(items) - 1;
    while (row != 0 && BdatGetItemType(static_cast<u16>(row)) != ITEM_KIND_GEM) {
        row--;
    }
    cf::CtrlObjectParamEntry* leader =
        cf::CtrlObjectParamWork::getCharEntry(cf::CtrlObjectParamWork::getSlots()->getIds()[0]);
    CItemData* armour = leader->equip.getItem(1);
    if (skill == skillEnd || row == 0 || armour == nullptr) {
        return "there is no such gem, or no armour for it";
    }
    CItemData gem;
    gem.initGem(row, skill, 6);
    gem.getImpl()->setSkillId(&gem, static_cast<u16>(skill));
    gem.getImpl()->setSkillValue(&gem, static_cast<u32>(percent));
    s16 place = -1;
    if (gem.addToItemBlock(&place) == nullptr) {
        return "there is no room for the gem";
    }
    if (armour->getImpl()->getSlotNum(armour) == 0) {
        armour->getImpl()->setSlotNum(armour, 1);
    }
    armour->getImpl()->setSlotGemId(armour, 0, place);
    leader->updateParam(0);
    return "";
}

std::string giveWeaponGem(uint16_t skill, int value, int slot) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    if (slot < 0 || slot >= 3) {
        return "slot out of range";
    }
    const BdatHeader* skills = cf::CfBdat::spBtlSkillListFileData;
    const u32 skillBase = CBdat::getRowBase(skills);
    const u32 skillEnd = skillBase + CBdat::getMaxRow(skills);
    if (skill < skillBase || skill >= skillEnd) {
        return "skill id out of range";
    }
    if (getBdatStringColumnValue(skills, "atr_type", skill).b == 0) {
        return "there is no gem with this skill";
    }
    const BdatHeader* items = cf::CfBdat::getItmItemList();
    u32 row = CBdat::getRowBase(items) + CBdat::getMaxRow(items) - 1;
    while (row != 0 && BdatGetItemType(static_cast<u16>(row)) != ITEM_KIND_GEM) {
        row--;
    }
    cf::CtrlObjectParamEntry* leader =
        cf::CtrlObjectParamWork::getCharEntry(cf::CtrlObjectParamWork::getSlots()->getIds()[0]);
    if (leader == nullptr) {
        return "there is no leader";
    }
    CItemData* weapon = leader->equip.getItem(cf::CtrlObjectParamEquipStats::SLOT_WEAPON);
    if (row == 0 || weapon == nullptr) {
        return "there is no gem item row, or no weapon";
    }
    CItemData gem;
    gem.initGem(row, skill, 6);
    gem.getImpl()->setSkillId(&gem, skill);
    gem.getImpl()->setSkillValue(&gem, static_cast<u32>(value));
    s16 place = -1;
    if (gem.addToItemBlock(&place) == nullptr) {
        return "there is no room for the gem";
    }
    if (weapon->getImpl()->getSlotNum(weapon) <= slot) {
        weapon->getImpl()->setSlotNum(weapon, static_cast<u8>(slot + 1));
    }
    weapon->getImpl()->setSlotGemId(weapon, slot, place);
    leader->updateParam(0);
    return "";
}

std::string giveExp(uint32_t exp) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    const int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
    for (size_t i = 0; i < kPartySize; i++) {
        if (ids[i] != 0) {
            cf::CtrlObjectParamWork::getCharEntry(ids[i])->gainExpApSp(exp, 0, 0);
        }
    }
    return "";
}

std::string givePoints(int arts, int skills) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    for (int i = 0; i < 3; i++) {
        cf::CfObjectActor* actor = getObjectActor(cf::CfGameManager::getPlayer(i));
        if (actor == nullptr) {
            continue;
        }
        cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(actor->mDataIndex);
        entry->copyParamFromActor();
        if (arts >= 0) {
            entry->mParam.setAp(static_cast<u32>(arts));
        }
        if (skills >= 0) {
            entry->mSkillTable.mLinkPoints = skills;
            for (auto& slot : entry->mSkillTable.linkedSlots) { // which open as the friendship grows
                for (int i = 1; i <= 5; i++) {
                    slot.entries[i].mFlag |= CActorSkillEntry::FLAG_OPEN;
                }
            }
            for (int tree = 0; tree < 3; tree++) { // only what somebody has learned can be linked
                for (int skill = 1; skill <= 5; skill++) {
                    entry->mSkillTable.storeSkill(tree, skill, skill + tree * 5 + (actor->mDataIndex - 1) * 25);
                }
            }
        }
        entry->copyParamToActor();
    }
    return "";
}

// They come up by themselves the first time that something happens
std::string skipTutorials() {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    for (u32 flag = FLAG_TUTORIAL + 1; flag < FLAG_TUTORIAL_READ; flag++) {
        setGameFlag(flag, 1);
    }
    return "";
}

// The place of the player's talk, or -1
int findTalk(int player) {
    for (int i = 0; i < cf::talks::kMaxCount; i++) {
        if (cf::talks::getTalkerAt(i) != nullptr && cf::talks::getOwnerAt(i) == player) {
            return i;
        }
    }
    return -1;
}

// Hidden ones do not count
bool hasQuest(uint32_t id) {
    BdatHeader* quests = id != 0 ? gQuestBdatTables[getQuestMapId(id)] : nullptr;
    return quests != nullptr && id >= CBdat::getRowBase(quests) &&
           id < CBdat::getRowBase(quests) + CBdat::getMaxRow(quests) &&
           BdatGetU8Direct(quests, "qst_genre", id) != QUEST_GENRE_HIDDEN;
}

std::string giveQuest(uint32_t id, bool isFinished) {
    if (!isMissionRunning()) {
        return "no mission is running";
    }
    if (!hasQuest(id)) {
        return "there is no quest " + std::to_string(id);
    }
    setGameFlag(FLAG_QUEST + id, QUEST_STATE_NONE); // so that it does not depend on the save
    setGameFlag(FLAG_QUEST + id, QUEST_STATE_ACCEPTED);
    if (isFinished) {
        setGameFlag(FLAG_QUEST + id, QUEST_STATE_FINISHED_A); // the window with the reward follows
    }
    return "";
}

std::string openQuestWindow(uint32_t id, bool isReward) {
    if (!hasQuest(id)) {
        return "there is no quest " + std::to_string(id) + " with a window";
    }
    if (!isReward) {
        // As the talk text does it. Without a window it waits for another one
        CUIWindowManager::createQuestWin(id, 0, 0);
        return "";
    }
    if (getGameFlag(FLAG_QUEST + id) >= QUEST_STATE_FINISHED_A) {
        setGameFlag(FLAG_QUEST + id, QUEST_STATE_NONE); // so that it does not depend on the save; without a notice
    }
    setGameFlag(FLAG_QUEST + id, QUEST_STATE_FINISHED_A); // the window follows from it
    return "";
}

// Why no window can open now. nullptr if one can. Some of them load their texts into the same memory.
// With `player` a talk of theirs opens it.
const char* getWindowObstacle(bool canQueue, bool isTutorial, int player) {
    if (!isMissionRunning() || GameManager::testGameFlags(GAME_FLAG_MAP_JUMP) || !GameManager::isFieldReady() ||
        CUICfManager::getArcResourceAccessor() == nullptr) {
        return "the map is loading";
    }
    if (s_requestedCutscene >= 0 || cf::CTaskREvent::isActiveSeq() || cf::CTaskREvtSequence::getInstance() != nullptr ||
        GameManager::testGameFlags(GAME_MASK_REALTIME_EVENT | GAME_MASK_EVENT_SCENE | GAME_FLAG_EVENT |
                                   GAME_FLAG_EVENT_QUIT | GAME_FLAG_GAME_OVER)) {
        return "a cutscene or an event is active";
    }
    const bool isOfTalk = player >= 0 && !cf::player_menus::isOpenOf(player);
    const bool isMenuInWay = cf::player_menus::isApart() ? !canQueue && !isTutorial && !isOfTalk : CMainMenu::isOpen();
    if (isMenuInWay ||
        (!canQueue && (hasQuestWindow() || CMenuTutorial::isCreated() || CMenuPTChangeNotice::isCreated() ||
                       CMenuGetItemMulti::isActive()))) {
        return "a menu or a window is open";
    }
    if (!canQueue && cf::talks::isRunning() && !cf::talks::isApart()) {
        return "somebody talks, and everything waits for it"; // nothing would keep the buttons from both
    }
    const bool isShopOpen = CMenuShopBuy::isCreated() || CMenuShopSell::isCreated() || CMenuItemExchange::isCreated();
    return isShopOpen && !cf::talks::isApart() ? "a shop is open" : nullptr;
}

std::string openWindow(const WindowRequest& request) {
    const std::string& window = request.window;
    const bool isQuest = window == "quest" || window == "quest_reward";
    if (const char* obstacle = getWindowObstacle(isQuest || window == "party_notice", window == "tutorial", request.player)) {
        return obstacle;
    }
    // Whose it is follows from the scope, as when a script or a talk opens it
    std::optional<cf::talks::TalkScope> talk;
    std::optional<cf::talks::ObjectScope> beside;
    std::optional<cf::talks::OutsideScope> outside;
    if (request.player >= 0) {
        const int index = findTalk(request.player);
        if (index < 0) {
            return "player " + std::to_string(request.player) + " is not in a talk";
        }
        talk.emplace(index);
    } else if (isQuest) {
        beside.emplace(nullptr);
    } else {
        outside.emplace();
    }
    if (isQuest) {
        return openQuestWindow(request.entry, window == "quest_reward");
    }
    if (window == "tutorial") {
        if (!hasTutorial(request.entry)) {
            return "there is no tutorial " + std::to_string(request.entry);
        }
        return CUICfManager::createTutorialMenu(request.entry, nullptr, 1) != nullptr ? "" : "the game refused to open it";
    }
    if (window == "party_notice") {
        CUIWindowManager::createPTChangeNotice(0); // without a window it waits for another one
        return "";
    }
    if (window == "crafting") {
        const cf::player_menus::OwnerScope owner(request.player);
        return CUICfManager::createMakeCrystalMenu() != nullptr ? "" : "the game refused to open it";
    }
    if (window == "save") {
        return CUICfManager::createSaveMenu(false, true) != nullptr ? "" : "the game refused to open it";
    }
    return "window has to be quest, quest_reward, tutorial, party_notice, crafting or save";
}

const char* getWindowName(IUIWindow* window) {
    return dynamic_cast<CTalkWindow*>(window) != nullptr           ? "talk"
           : dynamic_cast<CSysWinSelect*>(window) != nullptr       ? "question"
           : dynamic_cast<CSystemWindow*>(window) != nullptr       ? "message"
           : dynamic_cast<CMenuSelectShop*>(window) != nullptr     ? "shop"
           : dynamic_cast<CMenuItemExchange*>(window) != nullptr   ? "trade"
           : dynamic_cast<CQuestWindow*>(window) != nullptr        ? "quest"
           : dynamic_cast<CMenuPTChangeNotice*>(window) != nullptr ? "party_notice"
           : dynamic_cast<CMenuGetItemMulti*>(window) != nullptr   ? "items"
                                                                   : "other";
}

// Null for the display of the field, which is a list of menus as well
const char* getMenuName(IUICf* menu) {
    return dynamic_cast<CMenuShopBuy*>(menu) != nullptr          ? "shop_buy"
           : dynamic_cast<CMenuShopSell*>(menu) != nullptr       ? "shop_sell"
           : dynamic_cast<CMenuTutorial*>(menu) != nullptr       ? "tutorial"
           : dynamic_cast<CMainMenu*>(menu) != nullptr           ? "main_menu"
           : dynamic_cast<CMenuQuestLog*>(menu) != nullptr       ? "quest_log"
           : dynamic_cast<CMenuCollepedia*>(menu) != nullptr     ? "collectopaedia"
           : dynamic_cast<CMenuMapSelect*>(menu) != nullptr      ? "map"
           : dynamic_cast<CMenuMapSelectSC*>(menu) != nullptr    ? "quick_map"
           : dynamic_cast<CMenuKizunagram*>(menu) != nullptr     ? "affinity_chart"
           : dynamic_cast<CMenuItem*>(menu) != nullptr           ? "item_list"
           : dynamic_cast<CMenuArtsSet*>(menu) != nullptr        ? "arts"
           : dynamic_cast<CMenuPassiveSkill*>(menu) != nullptr   ? "skills"
           : dynamic_cast<CMenuPlayAward*>(menu) != nullptr      ? "achievements"
           : dynamic_cast<CMenuEnhancements*>(menu) != nullptr   ? "enhancements"
           : dynamic_cast<CMenuExpertMode*>(menu) != nullptr     ? "expert_mode"
           : dynamic_cast<CMenuTimeAttack*>(menu) != nullptr     ? "time_attack"
           : dynamic_cast<CMenuBestiary*>(menu) != nullptr       ? "bestiary"
           : dynamic_cast<CMenuKizunaTalkList*>(menu) != nullptr ? "heart_to_hearts"
           : dynamic_cast<CMenuTutorialList*>(menu) != nullptr   ? "tutorial_list"
           : dynamic_cast<CMenuMakeCrystal*>(menu) != nullptr    ? "crafting"
           : dynamic_cast<CMenuPTState*>(menu) != nullptr        ? "party"
           : dynamic_cast<CMenuSave*>(menu) != nullptr           ? "save"
           : dynamic_cast<CMenuOption*>(menu) != nullptr         ? "options"
           : dynamic_cast<CMenuProfiles*>(menu) != nullptr       ? "profiles"
           : dynamic_cast<CMenuSkipTimer*>(menu) != nullptr      ? "skip_time"
                                                                 : nullptr;
}

// Empty while the menu would ignore a button: on its way in or out, or with something on top. As in CMainMenu::moveMain.
std::string getMainMenuCursor(CMainMenu& menu) {
    const ml::task_owner::Scope scope(menu.getTaskOwner());
    if (CMainMenu::isAnyMenuOpen() || cf::player_menus::isWaiting() || CMenuTutorial::isCreated() ||
        CSysWinScenarioLog::getInstance() != nullptr || CSysWinBuff::getInstance() != nullptr) {
        return "";
    }
    static const char* const entries[] = {"map", "items", "arts", "party", "records", "other", "system"};
    if (menu.mCursor < 0 || menu.mCursor >= static_cast<s32>(std::size(entries))) {
        return "";
    }
    const std::string entry = entries[menu.mCursor];
    return menu.mState == CMainMenu::MAIN_MENU_STATE_SELECT       ? entry
           : menu.mState == CMainMenu::MAIN_MENU_STATE_SUB_SELECT ? entry + "/" + std::to_string(menu.mSubCursor)
                                                                   : "";
}

std::string getPartyCursor(CMenuPTState& menu) {
    const ml::task_owner::Scope scope(menu.getTaskOwner());
    CPartyStateWin& page = menu.mPartyStateWin;
    if (menu.mPhase != CMenuPTState::MENU_PT_PHASE_INPUT || cf::player_menus::isWaiting() || page.IsBusy()) {
        return "";
    }
    if (page.mState == CPartyStateWin::PARTY_STATE_PARTY) {
        return "members";
    }
    CEquipChange& equipment = page.mEquipChange;
    if (page.mState != CPartyStateWin::PARTY_STATE_EQUIP || !equipment.IsIdle()) {
        return "";
    }
    static const char* const places[] = {"weapon", "weapon_gem_1", "weapon_gem_2", "weapon_gem_3", "head", "head_gem", "body",
                                         "body_gem", "arms", "arms_gem", "waist", "waist_gem", "legs", "legs_gem"};
    if (equipment.mCursor < 0 || equipment.mCursor >= static_cast<s8>(std::size(places))) {
        return "";
    }
    const std::string place = std::string(equipment.IsAppearanceMode() ? "appearance/" : "equipment/") + places[equipment.mCursor];
    CEquipItemBox& list = equipment.mEquipItemBox;
    if (!list.isOpen()) {
        return place;
    }
    if (!list.isIdle() || list.mState != CEquipItemBox::EIB_STATE_OPEN || list.isCovered() || list.mMessageWin.isOpened() ||
        !list.mSortMenu.IsIdle()) {
        return "";
    }
    return list.mCursorRow < 0 ? place + "/tabs" : place + "/" + std::to_string(list.mGrid.mPageIndex * 30 + list.mCursorCol + list.mCursorRow * 5);
}

void addTalks(GameState& state) {
    for (int i = 0; i < cf::talks::kMaxCount; i++) {
        if (cf::talks::getTalkerAt(i) != nullptr) {
            state.talks.push_back({cf::talks::getOwnerAt(i), cf::talks::isWaitingAt(i)});
        }
    }
    if (CUIWindowManager* manager = CUIWindowManager::spInstance) {
        for (reslist<IUIWindow*>* list : {&manager->mWindowList, &manager->mTalkWindowList}) {
            for (IUIWindow* window : *list) {
                if (window->mIsBlocking && !window->mRemoveRequest) {
                    state.windows.push_back({getWindowName(window),
                                             window->mPlayer >= 0 ? window->mPlayer : cf::talks::getOwnerOfId(window->mTalkId)});
                }
            }
        }
    }
    state.timeAttack = {cf::time_attack::getPhaseName(), cf::time_attack::isPortalThere(), cf::time_attack::canUsePortal(),
                        cf::time_attack::isActive() ? cf::time_attack::getWave() + 1 : 0, cf::time_attack::getFrames(),
                        {cf::time_attack::getResult().begin(), cf::time_attack::getResult().end()}};
    if (CUICfManager* manager = CUICfManager::getInstance()) {
        for (IUICf* menu : manager->mMenuList) {
            const char* name = getMenuName(menu);
            auto* mainMenu = dynamic_cast<CMainMenu*>(menu);
            const bool isOpening = mainMenu != nullptr && mainMenu->mState <= CMainMenu::MAIN_MENU_STATE_IN;
            if (const auto* expertMode = dynamic_cast<CMenuExpertMode*>(menu)) {
                const cf::expert_mode::Stats& stats = expertMode->getPreview().stats;
                state.levelPreviews.push_back({menu->getTaskOwner(), expertMode->getCharacter(), expertMode->getTarget(),
                                               stats.hp, stats.strength});
            }
            if (name != nullptr && !menu->mRemoveRequest && !isOpening) {
                const bool isOfMainMenu = menu->mTalkId == 0 && dynamic_cast<CMenuTutorial*>(menu) == nullptr;
                auto* party = dynamic_cast<CMenuPTState*>(menu);
                auto* enhancements = dynamic_cast<CMenuEnhancements*>(menu);
                auto* bestiary = dynamic_cast<CMenuBestiary*>(menu);
                state.windows.push_back({name,
                                         isOfMainMenu ? menu->getTaskOwner() : cf::talks::getOwnerOfId(menu->mTalkId),
                                         mainMenu != nullptr ? getMainMenuCursor(*mainMenu)
                                         : party != nullptr  ? getPartyCursor(*party)
                                         : enhancements != nullptr ? enhancements->getCursor()
                                         : bestiary != nullptr ? bestiary->getCursor()
                                                                   : ""});
            }
        }
    }
}

void addVoices(GameState& state) {
    for (s32 i = MenuSndManager::SLOT_SE_FIRST; i <= MenuSndManager::SLOT_SE_LAST; i++) {
        if (MenuSndManager::isSlotLive(i)) {
            state.voices.push_back(MenuSndManager::getSlot(i)->live.name.c_str());
        }
    }
}

void addItems(GameState& state) {
    state.money = CItemBlock::getMoney();
    for (const u32 kind : {ITEM_KIND_MATERIAL, ITEM_KIND_COLLECT, ITEM_KIND_CRYSTAL, ITEM_KIND_GEM}) {
        for (u32 i = 0; i < CItemBlock::countPlaces(kind); i++) {
            CItemData* item = CItemBlock::getKindItem(kind, static_cast<s16>(i));
            if (item == nullptr || item->getId() == 0) {
                continue;
            }
            const auto same = std::find_if(state.items.begin(), state.items.end(),
                                           [&](const ItemState& other) { return other.id == item->getId(); });
            if (same == state.items.end()) {
                state.items.push_back({item->getId(), item->mNum});
            } else {
                same->count += item->mNum;
            }
        }
    }
}

std::vector<PartyArt> getPartyArts() {
    std::vector<PartyArt> arts;
    if (!isMissionRunning()) {
        return arts;
    }
    BdatHeader* table = CBdat::getInstance()->getFP("pc_arts");
    const u32 first = CBdat::getRowBase(table), end = first + CBdat::getMaxRow(table);
    for (u32 row = first; row < end; row++) {
        const char* name = getBdatStringColumnValue(table, "name", row).str;
        if (name == nullptr || name[0] == 0) {
            continue;
        }
        PartyArt art{static_cast<int>(row), name, {}};
        for (const char* column : {"pc", "idx", "tgt", "arts_type", "atk_type", "elem", "sp_cnd", "sp_proc", "chain_type", "st_val"}) {
            art.columns.emplace_back(column, getBdatStringColumnValue(table, column, row).b);
        }
        for (const char* column : {"flag", "st_type"}) {
            art.columns.emplace_back(column, getBdatStringColumnValue(table, column, row).h);
        }
        art.columns.emplace_back("sp_val1", getBdatStringColumnValue(table, "sp_val1", row).s);
        arts.push_back(std::move(art));
    }
    return arts;
}

std::vector<EnemyState> getEnemies(bool isWeakening) {
    std::vector<EnemyState> enemies;
    if (!isMissionRunning()) {
        return enemies;
    }
    for (cf::CfObject* object : *getEneObjList()) {
        cf::CfObjectActor* actor = getObjectActor(object);
        if (actor == nullptr || actor->isDead()) {
            continue;
        }
        if (isWeakening && object->isReady()) {
            actor->setHp(1.0f);
        }
        const ml::CVec3 position = *object->getPosVector();
        const cf::CfObjectEne* enemy = getObjectEne(object);
        enemies.push_back({object->getDataIndex(), static_cast<int>(actor->getBaseLevel()), static_cast<int>(actor->getHp()),
                           static_cast<int>(actor->getCurrentStats()->agi), enemy != nullptr ? static_cast<int>(enemy->mPopSerial) : 0,
                           object->isReady(),
                           {position.x, position.y, position.z}});
    }
    return enemies;
}

// The position of the living object of the list that is nearest to a place; empty without one. `row` gets that of its table.
std::vector<float> getNearest(reslist<cf::CfObject*>* list, const ml::CVec3& place, int* row = nullptr) {
    std::vector<float> nearest;
    float best = 0.0f;
    for (cf::CfObject* object : *list) {
        cf::CfObjectActor* actor = getObjectActor(object);
        if (!object->isVisible() || (actor != nullptr && actor->isDead())) {
            continue;
        }
        const ml::CVec3 position = *object->getPosVector();
        const float distance = (position - place).lenSq();
        if (nearest.empty() || distance < best) {
            best = distance;
            nearest = {position.x, position.y, position.z};
            if (row != nullptr) *row = static_cast<int>(object->mDataIndex);
        }
    }
    return nearest;
}

// What the menus on the way to a saved game wait for. Empty while they load or move.
std::string getMenu() {
    if (const CMenuProfiles* menu = CMenuProfiles::sInstance) {
        return menu->getCursor();
    }
    if (const CMenuSave* menu = CMenuSave::sInstance) {
        CSaveLoad& saves = CMenuSave::sInstance->mSaveLoad;
        if (menu->mState != CMenuSave::MENU_SAVE_STATE_INPUT || !menu->mIsLoad || !saves.isReady()) {
            return "";
        }
        if (saves.mResultWin.isOpened()) {
            return saves.mResultWin.isIdle() ? "load_result" : "";
        }
        if (saves.mConfirmWin.isOpened()) {
            if (saves.mState != CSaveLoad::SAVE_LOAD_STATE_SELECT) {
                return "";
            }
            return saves.mDeleteMode != 0 ? "delete_question" : saves.mConfirmCursor == 0 ? "load_yes" : "load_no";
        }
        return saves.isBusy() ? "" : "saves";
    }
    if (const CMenuTitle* menu = CMenuTitle::sInstance) {
        if (menu->isAtAnyKey()) {
            return "title";
        }
        if (menu->isAtSelection()) {
            const int entry = menu->getTitle().mCursor;
            return entry == ITitleMenu::TITLE_ENTRY_START  ? "title_new_game"
                   : entry == ITitleMenu::TITLE_ENTRY_LOAD ? "title_continue"
                   : entry == ITitleMenu::TITLE_ENTRY_PROFILES ? "title_profiles"
                                                               : "title_options";
        }
    }
    return "";
}

static std::vector<int> getIds(const std::vector<status_icons::Status>& row) {
    std::vector<int> ids;
    for (const status_icons::Status& status : row) {
        ids.push_back(status.id);
    }
    return ids;
}

static void describeTargetIcons(cf::CfObjectActor* target, GameState& state) {
    constexpr const char* kNames[] = {"", "daze", "sleep", "topple", "crushed", "break"};
    const status_icons::Mark mark = status_icons::getMark(target);
    state.targetMark = kNames[static_cast<int>(mark.step)];
    if (mark.unstoppable) {
        state.targetRing = 1.0f - status_icons::getPartOver(*mark.unstoppable);
    }
    if (!status_icons::isDetailed()) {
        return;
    }
    if (mark.stepStatus && mark.stepStatus->hasLimit) {
        state.targetMarkRing = 1.0f - status_icons::getPartOver(*mark.stepStatus);
    }
    const status_icons::Rows rows = status_icons::getRows(target);
    state.targetBuffIcons = getIds(rows.buffs);
    state.targetDebuffIcons = getIds(rows.debuffs);
}

GameState getState() {
    GameState state;
    if (const CTaskGame* game = CTaskGame::getInstance()) {
        state.running = true;
        state.bootFrames = game->mBootFrames;
        state.titleMenu = game->mMenuTitle != nullptr;
        state.missionRunning = game->mFlags.test(CTaskGame::FLAG_MISSION_RUNNING);
        if (state.missionRunning) {
            state.map = game->mMapId;
            state.mapArea = game->mMapSub;
            state.mission = game->mMissionName.c_str();
        }
    }
    state.menu = getMenu();
    state.fieldMap = gmMapId;
    state.fieldArea = gmAreaId;
    if (state.missionRunning) {
        const auto countReady = [](reslist<cf::CfObject*>& list) {
            uint32_t count = 0;
            for (cf::CfObject* object : list) {
                count += object->isReady() ? 1 : 0;
            }
            return count;
        };
        state.enemies = getEneObjList()->size();
        state.enemiesReady = countReady(*getEneObjList());
        if (cf::CBattleManager* bm = cf::CBattleManager::getInstance()) {
            state.partyGauge = bm->mPartyGauge.gaugeValue;
            state.isChainRunning = bm->mChain.isRunning();
            state.isChainSelecting = bm->mChain.isSelectingArts();
            // Only in a battle: the list keeps its actors after one, when their objects may be gone.
            cf::CfObjectActor* leader =
                GameManager::isInBattle() ? getObjectActor(GameManager::getPlayer(0)) : nullptr;
            if (leader != nullptr) {
                for (cf::CChainActor* actor : bm->mChain.mChainActorList.mChainActorList) {
                    const bool isMember = actor->mObj != nullptr && GameManager::isObjectAlive(actor->mObj) &&
                                          (actor->mObj->mKindFlags & cf::CfObject::KIND_PC) != 0;
                    state.chainReady += isMember && actor->checkReady(leader->getTargetId()) ? 1 : 0;
                }
            }
            state.chainMember = bm->mChain.mHead.mMemberIndex;
            state.chainLinks = bm->mChain.mChainCombo.mComboCount;
            state.chainMultiplier = 1.0f + bm->mChain.mChainCombo.mGauge.mVal0;
            state.chainDamage = bm->mChain.mChainChance.mTotalDamage.mValue;
            state.chainPrompts = bm->mChain.mChainChance.mRollCount;
            const auto describe = [](const std::vector<enhanced_chain_list::Row>& rows) {
                std::vector<std::pair<std::string, int>> texts;
                for (const enhanced_chain_list::Row& row : rows) {
                    const std::wstring_view label = enhanced_chain_list::getLabel(row.source);
                    texts.emplace_back(std::string(label.begin(), label.end()), row.points);
                }
                return texts;
            };
            state.chainBonuses = describe(enhanced_chain_list::getBonuses());
            state.chainGains = describe(enhanced_chain_list::getGains());
            state.chainChance = enhanced_chain_list::getChance();
            state.isChainSaved = bm->mChain.isSaved();
            if (const CMenuBattleChain* counter = CMenuBattleChain::sInstance; counter != nullptr && counter->mLayout != nullptr) {
                const auto* text = static_cast<nw4r::lyt::TextBox*>(counter->mLayout->GetRootPane()->FindPaneByName("txt_num", true));
                if (text->IsVisible() && text->GetString() != nullptr) {
                    const std::wstring_view shown = text->GetString();
                    state.chainCounter.assign(shown.begin(), shown.end());
                }
            }
            const CMenuZeal* prompt = CMenuZeal::getInstance();
            if (prompt != nullptr && prompt->mKind == CMenuZeal::KIND_CHAIN) {
                state.chainPromptState = prompt->mState;
                state.chainPromptFrame = prompt->mFrame;
            }
        }
        state.npcsReady = countReady(*getNpcObjList());
        state.inBattle = GameManager::isInBattle();
        state.visionShown = GameManager::testGameFlags(GAME_FLAG_VISION_EVENT) != 0;
        const auto getFree = [](u32 handle) { return mtl::MemManager::getMaxAllocSize(handle) / 1024; };
        state.freeMemory[0] = getFree(mtl::MemManager::getHandleMEM1());
        state.freeMemory[1] = getFree(mtl::MemManager::getHandleMEM2());
        const auto* root = static_cast<CScnRootNw4r*>(CTaskGame::getInstance()->getScene()->getRoot());
        for (u32 i = 0; i < 4; i++) {
            state.freeMemory[2 + i] = getFree(root->getMemHandle(i));
        }
        state.freeMemory[6] = getFree(CWorkThreadSystem::getWorkMem());
        if (const ResInfoTable* files = cf::CfRes::getTable()) {
            for (s32 i = 0; i < SchedRes_GetCount(); i++) {
                const SchedResData* file = SchedRes_GetKey(i);
                state.strayEffectFiles += file != nullptr && !files->hasEffectFile(file);
            }
        }
    }
    const char* reason = getBusyReason();
    state.busy = reason != nullptr ? reason : "";
    if (isMissionRunning()) {
        state.storyProgress = GameManager::getStoryProgress();
        state.levelCap = cf::expert_mode::getLevelCap();
        u16 hour = 0, minute = 0;
        GameManager::getClockTime(&hour, &minute);
        state.clock = {hour, minute};
        const int* ids = cf::CtrlObjectParamWork::getSlots()->getIds();
        for (size_t i = 0; i < kPartySize; i++) {
            if (ids[i] != 0) {
                state.party.push_back(ids[i]);
            }
        }
        for (int i = 0; i < 3; i++) {
            cf::CfObjectActor* actor = getObjectActor(cf::CfGameManager::getPlayer(i));
            if (actor == nullptr) {
                break;
            }
            MemberState member;
            const ml::CVec3& position = *actor->getPosVector();
            member.position[0] = position.x;
            member.position[1] = position.y;
            member.position[2] = position.z;
            member.id = actor->mDataIndex;
            member.target = actor->getTargetId();
            if (cf::CfObject* target = member.target != 0 ? findObjectById(member.target) : nullptr) {
                const ml::CVec3& place = *target->getPosVector();
                member.targetPosition = {place.x, place.y, place.z};
                if (i == 0) {
                    if (cf::CfObjectActor* targetActor = getObjectActor(target)) {
                        state.targetHp = targetActor->getHp();
                        for (int s = 0; s < 0x68; ++s) {
                            const cf::CBattleStateEntry& e = targetActor->mStatus.entries[s];
                            if (e.mId != 0) {
                                state.targetStatuses.push_back({static_cast<int>(e.mId), e.mTimeLeft, static_cast<int>(e.mValue)});
                            }
                        }
                        describeTargetIcons(targetActor, state);
                    }
                }
            }
            if (i == 0) {
                state.hasDetailedIcons = status_icons::isDetailed();
                if (state.hasDetailedIcons) {
                    const status_icons::Rows rows = status_icons::getRows(actor);
                    state.leaderBuffIcons = getIds(rows.buffs);
                    state.leaderDebuffIcons = getIds(rows.debuffs);
                    for (const status_icons::Status& status : rows.buffs) {
                        if (status.id == rows.heldId && status.hasLimit) {
                            state.leaderHeldLeft = 1.0f - status_icons::getPartOver(status);
                        }
                    }
                }
            }
            member.hp = actor->getHp();
            member.hpRatio = actor->getHpRatio();
            member.action = actor->getActionNo();
            if (actor->mCurrentAction.mArts != nullptr && !actor->mCurrentAction.mArts->mName.empty()) {
                member.currentArt = actor->mCurrentAction.mArts->mName.c_str();
            }
            if (actor->mDataIndex == cf::CHARA_MELIA) {
                member.orbs = cf::CPcEffect07::countWaiting();
            }
            member.comeToMe = actor->ring.testFlag(cf::CAIActionRing::RING_ORDER_GIVEN);
            member.orderTarget = actor->mOrderTargetId;
            member.isInBattle = actor->hasActorStatus(cf::ACTOR_STATE_IN_BATTLE);
            member.heldStatus = actor->mHeldStatusId;
            for (int s = 0; s < 0x68; ++s) {
                const u16 sid = actor->mStatus.entries[s].mId;
                if (sid != 0) {
                    member.statuses.push_back(static_cast<int>(sid));
                }
            }
            const CMenuArtsSelect* arts = i == 0   ? CMenuArtsSelect::getInstance()
                                          : i == 1 ? CMenuArtsSelect::getPartnerInstance()
                                                   : nullptr;
            if (arts != nullptr) {
                member.artsCursor = {arts->mSlot, arts->mTalentMode};
            }
            for (const u16 item : cf::CtrlObjectParamWork::getCharEntry(actor->mDataIndex)->mItemIds) {
                member.equipment.push_back(item);
            }
            for (int slot = 0; slot < 6; ++slot) {
                member.partRes[slot] = static_cast<uint32_t>(actor->getResId(slot + 1));
            }
            if (cf::CtrlObjectParamEntry* entry = cf::CtrlObjectParamWork::getCharEntry(actor->mDataIndex)) {
                for (int slot = 0; slot < 6; ++slot) {
                    member.equipRows[slot] = entry->mItemRows[slot];
                }
                member.level = static_cast<int>(actor->getBaseLevel());
                member.exp = actor->getExp();
                member.reserveExp = cf::expert_mode::getState()[actor->mDataIndex].reserve;
                member.maxHp = actor->getMaxHp();
                member.strength = actor->getCurrentStats()->str;
                member.artsPoints = static_cast<int>(entry->mParam.getAp());
                member.skillPoints = entry->mSkillTable.mLinkPoints;
                for (const auto& art : entry->getArtsTable()->rows[entry->getWeaponType()].arts) {
                    member.artsLevels.push_back(art.mLevel);
                }
                for (auto& slot : entry->mSkillTable.linkedSlots) {
                    for (int i = 1; i <= 5; i++) {
                        if (slot.entries[i].mRow != 0) {
                            member.links.push_back(slot.entries[i].mRow);
                        }
                    }
                }
            }
            state.members.push_back(member);
        }
        CScn* scene = cf::CfRes::getScene();
        for (int i = 0; scene != nullptr && i < (CSplitScreen::isActive() ? CSplitScreen::COUNT : 1); i++) {
            const CScnItemCamera* camera = scene->findCamera(i);
            state.indoors.push_back(scene->isIndoor(i) ? 1 : 0);
            for (const ml::CVec3& point : {camera->mTransform.mPrevPos, camera->mTarget}) {
                state.cameras.insert(state.cameras.end(), {point.x, point.y, point.z});
            }
        }
        for (int p = 0; p < monado::camera_lock::kMaxPlayers; p++) {
            const int lockState = cf::camera_lock::isTracking(p) ? 2 : (cf::camera_lock::isEnabled(p) ? 1 : 0);
            state.cameraLock.push_back(lockState);
        }
        {
            const auto gambits = std::make_unique<monado::gambits::ActiveState>();
            monado::gambits::copyActiveState(*gambits);
            state.gambitsJson = monado::gambits::writeGambitsJson(*gambits);
            state.bestiaryJson = monado::bestiary::writeJson(cf::bestiary::getState());
        }
        state.riverCurrents = better_water::getRiverCurrents();
        if (cf::CfObjectMove* leader = cf::CfGameManager::getPlayer(0)) {
            const ml::CVec3 place = *leader->getPosVector();
            state.nearestEnemy = getNearest(getEneObjList(), place, &state.nearestEnemyRow);
            state.nearestNpc = getNearest(getNpcObjList(), place);
            cf::CfObjectActor* actor = getObjectActor(leader);
            for (int i = 0; i < 8; i++) {
                state.paletteArts.push_back(actor->getArtsSet2()->getParamAt(i)->mArtsId);
            }
            if (cf::CBattleManager::getInstance() != nullptr) {
                const cf::chance_arts::Vision vision = cf::chance_arts::getVision(actor);
                if (vision.isOpen) state.vision = {vision.isTalentArt, vision.isPhysical, vision.artLevel, vision.hasDamage, vision.hasArmour};
            }
            if (const CMenuArtsSelect* palette = CMenuArtsSelect::getInstance()) {
                for (int i = 0; i < 8; i++) {
                    if (palette->getShownChances() & (1u << i)) state.chanceArts.push_back(i);
                }
            }
            const auto ac = cf::art_cancel::getTelemetry(static_cast<cf::CfObjectActor*>(leader));
            state.artCancel.totalCancels = ac.totalCancels;
            state.artCancel.timedCancels = ac.timedCancels;
            state.artCancel.artToArtCancels = ac.artToArtCancels;
            state.artCancel.leaderHitResolved = ac.leaderHitResolved;
            state.artCancel.leaderFramesSinceHit = ac.leaderFramesSinceHit;
            const auto hs = cf::hitstop::getTelemetry(static_cast<cf::CfObjectActor*>(leader));
            state.hitstop.totalTriggers = hs.totalTriggers;
            state.hitstop.activeCount = hs.activeCount;
            state.hitstop.leaderActive = hs.leaderActive;
            state.hitstop.leaderRemaining = hs.leaderRemaining;
            state.hitstop.lastAttackerSeconds = hs.lastAttackerSeconds;
            state.hitstop.lastTargetSeconds = hs.lastTargetSeconds;
            // What an auto-attack would have now
            cf::CActorMove autoAttack;
            autoAttack.mFlags[1].flags = cf::CActorMove::MOVE_ATTACK;
            const auto element = cf::battle_effects::getAttackElement(static_cast<cf::CfObjectActor*>(leader), &autoAttack);
            state.elementalAuto.leaderElement = element.element;
            state.elementalAuto.leaderConversion = element.percent;
        }
        if (cf::enhanced_bdat::hasGems()) {
            using cf::gems::GemId;
            const GemId cancels[] = {GemId::CancelPower, GemId::CancelRecast, GemId::CancelGauge, GemId::PhysicalCancel,
                                     GemId::EtherCancel};
            const GemId imbues[] = {GemId::FireImbue, GemId::WaterImbue, GemId::ElectricImbue, GemId::IceImbue,
                                    GemId::WindImbue, GemId::EarthImbue};
            for (size_t i = 0; i < std::size(cancels); i++) {
                state.artCancel.customSkills[i] = static_cast<uint16_t>(cancels[i]);
            }
            for (size_t i = 0; i < std::size(imbues); i++) {
                state.elementalAuto.customSkills[i] = static_cast<uint16_t>(imbues[i]);
            }
        }
        {
            const auto hooks = cf::battle_effects::getTelemetry();
            state.battleHooks.hits = hooks.hits;
            state.battleHooks.kills = hooks.kills;
            state.battleHooks.lastKiller = hooks.lastKiller;
            state.battleHooks.ticks = hooks.ticks;
        }
        state.hasTopEnemyNameplate = monado::config::getTopEnemyNameplate();
        if (const CMenuEnemyState* enemyState = CMenuEnemyState::getInstance()) {
            const int activeHalves = CSplitScreen::isActive() ? 2 : 1;
            for (int half = 0; half < activeHalves; half++) {
                state.nameplateHalves[half] = {
                    CMenuEnemyState::isNameplateShownInHalf(half),
                    enemyState->mLastNameplateTargetId[half],
                    enemyState->mLastNameplateDrewMark[half],
                };
            }
        }
        {
            auto tableRows = [](const char* name) -> int {
                const BdatHeader* hdr = CBdat::getInstance()->getFP(name);
                return hdr != nullptr ? static_cast<int>(CBdat::getMaxRow(hdr)) : 0;
            };
            auto hashTable = [](const char* name) -> std::string {
                const BdatHeader* hdr = CBdat::getInstance()->getFP(name);
                if (hdr == nullptr || (hdr->flags & BDAT_FLAG_NATIVE) == 0 || (hdr->flags & BDAT_FLAG_SCRAMBLED) != 0 ||
                    hdr->stride == 0) {
                    return {};
                }
                const auto* base = reinterpret_cast<const uint8_t*>(hdr);
                uint64_t h = 0xcbf29ce484222325ULL;
                constexpr uint64_t kPrime = 0x100000001b3ULL;
                auto feedByte = [&](uint8_t b) { h = (h ^ b) * kPrime; };
                auto feedU16BE = [&](uint16_t v) {
                    feedByte(static_cast<uint8_t>(v >> 8));
                    feedByte(static_cast<uint8_t>(v & 0xFF));
                };
                auto feedU32BE = [&](uint32_t v) {
                    feedByte(static_cast<uint8_t>(v >> 24));
                    feedByte(static_cast<uint8_t>((v >> 16) & 0xFF));
                    feedByte(static_cast<uint8_t>((v >> 8) & 0xFF));
                    feedByte(static_cast<uint8_t>(v & 0xFF));
                };
                auto loadU16 = [&](size_t off) -> uint16_t {
                    uint16_t v = 0;
                    std::memcpy(&v, base + off, sizeof(v));
                    return v;
                };
                auto loadU32 = [&](size_t off) -> uint32_t {
                    uint32_t v = 0;
                    std::memcpy(&v, base + off, sizeof(v));
                    return v;
                };

                feedU16BE(hdr->maxRow);
                feedU16BE(hdr->rowBase);
                feedU16BE(hdr->stride);
                feedU16BE(hdr->bucketCount);

                uint32_t rowCount = hdr->maxRow;
                if (hdr->strOff > hdr->dataOff) {
                    const uint32_t maxStored = (hdr->strOff - hdr->dataOff) / hdr->stride;
                    if (rowCount > maxStored) rowCount = maxStored;
                }
                for (uint16_t b = 0; b < hdr->bucketCount; ++b) {
                    uint16_t off = loadU16(hdr->hashBaseOff + static_cast<size_t>(b) * 2);
                    while (off != 0) {
                        const uint16_t colHdrRel = loadU16(off);
                        const uint16_t nextOff = loadU16(off + 2);
                        for (size_t i = off + 4;; ++i) {
                            feedByte(base[i]);
                            if (base[i] == 0) break;
                        }
                        const uint8_t colType = base[colHdrRel];
                        uint8_t elemType = 0;
                        uint16_t colDataOff = 0;
                        uint16_t count = 1;
                        if (colType == BDAT_COL_VALUE) {
                            elemType = base[colHdrRel + 1];
                            colDataOff = loadU16(colHdrRel + 2);
                        } else if (colType == BDAT_COL_ARRAY) {
                            elemType = base[colHdrRel + 1];
                            colDataOff = loadU16(colHdrRel + 2);
                            count = loadU16(colHdrRel + 4);
                        } else {
                            off = nextOff;
                            continue;
                        }
                        feedByte(colType);
                        feedByte(elemType);
                        feedU16BE(count);
                        size_t esize = 0;
                        if (elemType == BDAT_CELL_U8 || elemType == BDAT_CELL_S8) {
                            esize = 1;
                        } else if (elemType == BDAT_CELL_U16 || elemType == BDAT_CELL_S16) {
                            esize = 2;
                        } else if (elemType == BDAT_CELL_U32 || elemType == BDAT_CELL_S32 || elemType == BDAT_CELL_FIXED) {
                            esize = 4;
                        } else {
                            off = nextOff;
                            continue;
                        }
                        for (uint32_t r = 0; r < rowCount; ++r) {
                            const size_t cellBase = hdr->dataOff + static_cast<size_t>(r) * hdr->stride + colDataOff;
                            for (uint16_t i = 0; i < count; ++i) {
                                const size_t elemOff = cellBase + static_cast<size_t>(i) * esize;
                                if (esize == 1) {
                                    feedByte(base[elemOff]);
                                } else if (esize == 2) {
                                    feedU16BE(loadU16(elemOff));
                                } else {
                                    feedU32BE(loadU32(elemOff));
                                }
                            }
                        }
                        off = nextOff;
                    }
                }
                char hex[17];
                std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(h));
                return std::string(hex);
            };
            state.bdatRows.skillList = tableRows("BTL_skilllist");
            state.bdatRows.buffList = tableRows("BTL_bufflist");
            state.bdatRows.pcList = tableRows("BTL_pclist");
            state.bdatRows.eneList = tableRows("BTL_enelist");
            state.bdatRows.growList = tableRows("BTL_growlist");
            state.bdatRows.itemList = tableRows("ITM_itemlist");
            state.bdatHashes.skillList = hashTable("BTL_skilllist");
            state.bdatHashes.buffList = hashTable("BTL_bufflist");
            state.bdatHashes.pcList = hashTable("BTL_pclist");
            state.bdatHashes.eneList = hashTable("BTL_enelist");
            state.bdatHashes.growList = hashTable("BTL_growlist");
            state.bdatHashes.itemList = hashTable("ITM_itemlist");
            state.improvedAiDecisions = cf::improved_ai::getDecisionCount();
        }
        {
            const auto ea = cf::elemental_auto::getTelemetry();
            state.elementalAuto.hitsApplied = ea.hitsApplied;
            state.elementalAuto.lastElement = ea.lastElement;
            state.elementalAuto.lastConversion = ea.lastConversion;
            state.elementalAuto.lastAppliedDamage = ea.lastAppliedDamage;
            state.elementalAuto.lastDamageRateDelta = ea.lastDamageRateDelta;
        }
        {
            const auto cr = cf::enhanced_battle::getCombatTelemetry();
            state.combatRebalance.pcDefRolls = cr.pcDefRolls;
            state.combatRebalance.pcLastAtk = cr.pcLastAtk;
            state.combatRebalance.pcLastDef = cr.pcLastDef;
            state.combatRebalance.pcLastLevel = cr.pcLastLevel;
            state.combatRebalance.pcLastEffectiveAtk = cr.pcLastEffectiveAtk;
            state.combatRebalance.pcEvadeRolls = cr.pcEvadeRolls;
            state.combatRebalance.pcLastEvadeRate = cr.pcLastEvadeRate;
            state.combatRebalance.pcLastEntropy = cr.pcLastEntropy;
            state.combatRebalance.pcAttackRolls = cr.pcAttackRolls;
            state.combatRebalance.pcLastAttackMissRate = cr.pcLastAttackMissRate;
            state.combatRebalance.pcLastAttackAttackerLevel = cr.pcLastAttackAttackerLevel;
            state.combatRebalance.pcLastAttackTargetLevel = cr.pcLastAttackTargetLevel;
            state.combatRebalance.nightVisionCritRolls = cr.nightVisionCritRolls;
            state.combatRebalance.lastNightVisionCritBonus = cr.lastNightVisionCritBonus;
            state.combatRebalance.precalcEntropyCommits = cr.precalcEntropyCommits;
        }
        for (cf::CfObject* object : *getNpcObjList()) {
            if (!object->isNpcKind() || !object->isVisible()) {
                continue;
            }
            auto* npc = static_cast<cf::CfObjectNpc*>(static_cast<cf::CfObjectMove*>(object)->getNpc());
            PersonState person;
            person.row = object->mDataIndex;
            person.service = npc->getIconType() == cf::CfObjectNpc::ICON_TYPE_SHOP       ? "shop"
                             : npc->getIconType() == cf::CfObjectNpc::ICON_TYPE_EXCHANGE ? "trade"
                                                                                         : "";
            const ml::CVec3& position = *object->getPosVector();
            person.position[0] = position.x;
            person.position[1] = position.y;
            person.position[2] = position.z;
            state.people.push_back(person);
        }
        addTalks(state);
        addVoices(state);
        addItems(state);
    }
    if (gmScene != nullptr) {
        state.black = gmScene->getFadeColor()->a;
    }
    state.fastLoading = monado::fast_loading::isOn();
    if (cf::CTaskREvtSequence::isStarted()) {
        const cf::CTaskREvtSequence* sequence = cf::CTaskREvtSequence::getInstance();
        // "/ev/realtime/vs07160100.rev"
        const char* path = sequence->mPath.c_str();
        const char* slash = std::strrchr(path, '/');
        std::string name = slash != nullptr ? slash + 1 : path;
        name = name.substr(0, name.find('.'));
        state.cutscene = name.compare(0, 2, "vs") == 0 ? name.substr(2) : name;
        state.cutsceneFrame = sequence->mFrame;
        state.cutsceneStep = sequence->mStep;
        state.cutsceneStepFrame = sequence->mStepFrame;
    }
    return state;
}

} // namespace

void connectGame() {
    setGame({&update, &getState, &setParty, &setStoryProgress, &setFlag, &playCutscene, &openTutorial, &startJump, &hasArrived,
             &cf::test_jump::cancel, &setClock, &placeMember, &giveItem, &setHp, &setStatus, &setLockoutTag, &startEnemyChain, &registerCustomStatus, &listCustomStatuses, &clearCustomStatuses, &learnArts, &equipWeapon, &foreseeAll, &changeVision, &fillTalentGauge, &setPartyGauge, &setChainRoll, &giveMoney, &giveHpGem, &giveWeaponGem, &giveExp, &givePoints, &giveQuest, &skipTutorials, &getPartyArts, &getEnemies, &openWindow,
             &startLoad, &hasLoaded, &cancelLoad, &isSaving, &dumpSave});
}

} // namespace test_rpc
} // namespace monado
