#pragma once

// Remote control for tests and agents: newline-delimited JSON over TCP on the loopback interface.
//
// Only with --test-rpc <port> or MONADO_TEST_RPC=<port>; otherwise nothing is opened. Port 0 lets the
// system choose. The line "[test_rpc] listening on 127.0.0.1:<port>" on stdout tells which it is.
//
// While a client is connected the game stands still between frames, and only its commands advance it.
// It goes on by itself once the client is gone. One client at a time; others wait for their turn.
//
//   {"cmd": "state"}
//   {"cmd": "step", "frames": 8, "buttons": ["a"], "lstick": [0, 1], "rstick": [0, 0]}
//   {"cmd": "step", "player2": {"buttons": ["a"], "lstick": [0, 1]}}    with second_player = gamepads
//     The first of them plugs the second controller in, {"player2": {"connected": false}} pulls it out.
//     "device": "playstation" says whose buttons a player has from then on, for button_prompts = auto.
//   {"cmd": "wait_until", "until": {"game.title_menu": true, "frame": {"ge": 100}}, "timeout_frames": 3600}
//   {"cmd": "jump", "map": 4, "area": 1, "position": [0, 10, 0], "yaw": 90, "timeout_frames": 3600}
//   {"cmd": "screenshot", "path": "/tmp/out.png", "timeout_frames": 600}
//   {"cmd": "set_party", "members": [1, 3, 4]}
//   {"cmd": "set_gambits", "char": 1, "slot": 1, "rules": [[1, 13, 65], [1, 15, 26, 25]]}
//     or {"cmd": "set_gambits", "reset": true} or {"cmd": "set_gambits", "state": "{...}"}
//   {"cmd": "set_story_progress", "value": 42}
//   {"cmd": "set_clock", "hour": 17, "minute": 30}
//   {"cmd": "play_cutscene", "name": "07160100"}
//   {"cmd": "open_tutorial", "tutorial": 17}
//   {"cmd": "set_hp", "of": "enemies", "value": 0}    of all "enemies" on the map, or of the "party"
//   {"cmd": "set_status", "status": 18, "seconds": 30}    a cf::BattleStatus for the enemy that the leader aims at,
//       from the leader. For one that does something again and again also "value" and "interval", in seconds.
//       "giver" is another place in the party, 0 to 2, and "target": "leader" gives it to the leader
//   {"cmd": "learn_arts", "arts": [2, 3]}    rows of pc_arts, for the leader
//   {"cmd": "party_arts"}    all rows of pc_arts
//   {"cmd": "equip_weapon", "type": 0}    the first one with this wpn_type for the leader; 0 is Shulk's Monado
//   {"cmd": "foresee_all", "value": true}    every enemy art starts a vision, until the battle ends
//   {"cmd": "change_vision", "talent_art": true, "physical": false}    what kind of art is foreseen
//   {"cmd": "fill_talent_gauge"}    of everybody in the party
//   {"cmd": "set_party_gauge", "value": 300}
//   {"cmd": "place_member", "member": 1, "position": [0, 10, 0]}    0: the leader
//   {"cmd": "give", "item": 2101, "count": 3} or {"cmd": "give", "money": 1000} or {"cmd": "give", "quest": 1}
//   or {"cmd": "give", "arts_points": 100, "skill_points": 5}: everybody has exactly that many then
//     A quest with "finished": true also ends with its first outcome.
//   {"cmd": "enemies"}    its reply has "enemies", those around the party. With "weaken": true the ready ones have 1 HP left then
//   {"cmd": "skip_tutorials"}
//   {"cmd": "open_window", "window": "quest", "entry": 1, "player": 1}
//     "quest" and "quest_reward" with the id of the quest, "tutorial" with its id, "party_notice", "crafting" or "save".
//     Even during a talk: with a player it is part of their talk, without one of nobody's.
//   {"cmd": "set_config", "key": "detailed_faces", "value": "true"}
//   {"cmd": "type", "key": "Return"} or {"cmd": "type", "text": "abc"}    on the keyboard, e.g. for the F1 menu
//   {"cmd": "record_start", "path": "/tmp/out.mp4", "height": 720, "quality": "high", "sound": false}
//   {"cmd": "record_stop"}
//   {"cmd": "timings_start"}
//   {"cmd": "timings_stop"}    its reply has "timings", in milliseconds for each picture of the game
//   {"cmd": "load_save", "slot": 1, "timeout_frames": 20000}
//     Without the menus, from the title screen or out of a running game, whatever goes on there. Nothing of that is left.
//     The newest save without a slot. The reply comes when the party can walk.
//   {"cmd": "reset_session"}    the settings, controllers and measurements are as when the client connected,
//     and what the game knows from the save directory is read again
//   {"cmd": "open_profile", "directory": "/tmp/nand", "mode": "vanilla"}    after reset_session: puts the saves there
//     into one profile, and uses it. With the mode "player" as for a player
//   {"cmd": "dump_save", "path": "/tmp/directory"}    what a save would have in it now, to compare
//   {"cmd": "quit"}
//
// Every reply has "ok", and "error" if that is false. An "id" in a request comes back in its reply.
// See tests/scenarios/README.md.
//
// Everything here is for the thread that runs the window. There is no other: the socket is polled once
// a frame. In plain types: Aurora's headers and the game's SDK headers must not meet, and neither gets
// along with those of Winsock.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace monado {
namespace test_rpc {

// What needs Aurora's headers
struct Host {
    void (*getWindowSize)(uint32_t& width, uint32_t& height); // in pixels

    // One picture at a time. Before the copy to the display; false if it cannot be captured.
    bool (*beginCapture)();
    // Once a frame after beginCapture, until it returns something else than Pending.
    enum class Capture { Pending, Written, Failed };
    Capture (*finishCapture)(const std::string& path);
    void (*cancelCapture)();

    // As if the window had got it from the keyboard. False if SDL knows no key with that name.
    bool (*pressKey)(const std::string& name);
    void (*enterText)(const std::string& text);
};

// What needs the game's headers
struct MemberState {
    int id = 0;
    std::vector<int> equipment; // the items by EquipSlots, the weapon last. 0: none
    float position[3] = {};
    uint32_t target = 0; // 0: none
    std::vector<float> targetPosition; // empty without a target
    float hp = 0.0f;
    float hpRatio = 0.0f;
    int action = 0;
    std::string currentArt; // name of actor->mCurrentAction.mArts if active
    int orbs = 0; // Melia's waiting elemental count (CPcEffect07)
    bool comeToMe = false; // CAIActionRing::RING_ORDER_GIVEN
    uint32_t orderTarget = 0; // CAIAction::mOrderTargetId ("Focus Attacks!")
    bool isInBattle = false;
    uint32_t heldStatus = 0;    // active held aura/stance id (mHeldStatusId)
    std::vector<int> statuses;  // active status IDs across mStatus.entries
    std::vector<int> artsCursor; // of a player: the slot, and what the middle one does (TalentMode). Empty without the arts
    uint32_t partRes[6] = {};   // rendered Head..Legg + Weapon resource tokens on field actor
    int artsPoints = 0;
    int level = 0;
    uint32_t exp = 0;           // since that level
    uint32_t reserveExp = 0;    // Expert Mode
    float maxHp = 0.0f;
    int strength = 0;
    int skillPoints = 0;        // for links, including what the links use
    std::vector<int> artsLevels; // of all that the character can have, 0: not learned
    std::vector<int> links;     // the linked skills
    uint16_t equipRows[6] = {}; // real equipped BDAT rows (Head..Legg + Weapon)
};

// Somebody who can be talked to, around the players
struct PersonState {
    int row = 0;         // in FLD_npclist
    std::string service; // "shop", "trade" or empty
    float position[3] = {};
};

// Not part of the state, which would have to look at all of them each time
struct PartyArt {
    int row = 0; // in pc_arts
    std::string name;
    std::vector<std::pair<std::string, int>> columns;
};

struct EnemyState {
    int row = 0; // in BTL_enelist
    int level = 0;
    int hp = 0;
    int agi = 0;
    int group = 0; // enemies with the same one can chain; 0 without one
    bool isReady = false; // has a model
    float position[3] = {};
};

// A talk, shop or trade that goes on
struct TalkState {
    int player = 0;       // 0: the leader
    bool isWaiting = false; // for something else that has the whole screen
};

// Something the player has to answer or close; not the display of the field, nor notices that go away by themselves
struct WindowState {
    std::string name; // see getWindowName in game_commands.cpp; "other" for the rare ones
    int player = -1;  // -1: it belongs to nobody in particular
    std::string cursor; // where it is in the main menu and the party page, while they take buttons; see the README
};

// The page of Expert Mode that a player has open: the stats that it shows for the level chosen there
struct LevelPreviewState {
    int player = 0;
    int character = 0;
    int level = 0;
    int maxHp = 0;
    int strength = 0;
};

// A challenge of Time Attack
struct TimeAttackState {
    std::string phase; // see getPhaseName in TimeAttack.cpp; empty without one
    bool isPortalThere = false;
    bool canUsePortal = false;
    int wave = 0; // from 1
    uint32_t frames = 0; // that the clock has run
    std::vector<uint32_t> result; // by monado::time_attack::Category
};

struct ItemState {
    uint32_t id = 0;
    uint32_t count = 0;
};

struct GameState {
    bool running = false;   // the game's main task exists
    uint32_t bootFrames = 0;
    bool titleMenu = false; // the title screen is open, or still loading
    // What waits for a button on the way to a saved game: "title" (any button), "title_new_game", "title_continue",
    // "title_options" (the entry with the cursor), "saves", "load_no", "load_yes" (the answer with the cursor),
    // "delete_question" (of a broken save), "load_result", or empty
    std::string menu;
    bool missionRunning = false;
    uint32_t map = 0; // of the running mission
    uint32_t mapArea = 0;
    std::string mission;
    std::string busy; // why the commands of Game would be refused now; empty if they are not
    uint32_t storyProgress = 0;
    int levelCap = 0; // of the option hasBossLevelCap, 0: none
    std::vector<uint32_t> clock; // hour and minute of the day; empty without a mission
    std::vector<int> party; // the characters, the leader first
    std::vector<MemberState> members; // those on the field, the leader first
    std::vector<float> cameras; // place and target of each, three numbers each; the second one in split screen
    std::vector<int> cameraLock; // per-player enhanced locked camera state (0=off, 1=armed, 2=tracking)
    std::string bestiaryJson; // rows of BTL_enelist that have been beaten (monado::bestiary::writeJson)
    std::string gambitsJson; // non-default gambit state JSON (monado::gambits::writeGambitsJson)
    struct ArtCancelState {
        uint32_t totalCancels = 0;
        uint32_t timedCancels = 0;
        uint32_t artToArtCancels = 0;
        bool leaderHitResolved = false;
        int32_t leaderFramesSinceHit = -1;
        uint16_t customSkills[5] = {};
    } artCancel;
    struct HitstopState {
        uint32_t totalTriggers = 0;
        uint32_t activeCount = 0;
        bool leaderActive = false;
        float leaderRemaining = 0.0f;
        float lastAttackerSeconds = 0.0f;
        float lastTargetSeconds = 0.0f;
    } hitstop;
    struct BattleHookState { // how often effects could do something, also without any
        uint32_t hits = 0;
        uint32_t kills = 0;
        uint16_t lastKiller = 0;
        uint32_t ticks = 0;
    } battleHooks;
    struct BdatRowCounts { // active row counts of key BDAT tables (Vanilla matches retail Wii)
        int skillList = 0;
        int buffList = 0;
        int pcList = 0;
        int eneList = 0;
        int growList = 0;
        int itemList = 0;
    } bdatRows;
    struct BdatHashes { // canonical endian-independent FNV-1a 64-bit hashes of numeric cells
        std::string skillList;
        std::string buffList;
        std::string pcList;
        std::string eneList;
        std::string growList;
        std::string itemList;
    } bdatHashes;
    uint32_t improvedAiDecisions = 0;
    struct ElementalAutoState {
        uint16_t customSkills[6] = {};
        uint8_t leaderElement = 0;
        int32_t leaderConversion = 0;
        uint32_t hitsApplied = 0;
        uint8_t lastElement = 0;
        int32_t lastConversion = 0;
        int32_t lastAppliedDamage = 0;
        float lastDamageRateDelta = 0.0f;
    } elementalAuto;
    struct CombatRebalanceState {
        uint32_t pcDefRolls = 0;
        int32_t pcLastAtk = 0;
        int32_t pcLastDef = 0;
        int32_t pcLastLevel = 0;
        float pcLastEffectiveAtk = 0.0f;
        uint32_t pcEvadeRolls = 0;
        float pcLastEvadeRate = 0.0f;
        int32_t pcLastEntropy = -1;
        uint32_t pcAttackRolls = 0;
        float pcLastAttackMissRate = 0.0f;
        int32_t pcLastAttackAttackerLevel = 0;
        int32_t pcLastAttackTargetLevel = 0;
        uint32_t nightVisionCritRolls = 0;
        int32_t lastNightVisionCritBonus = 0;
        uint32_t precalcEntropyCommits = 0;
    } combatRebalance;
    std::vector<int> paletteArts; // rows of pc_arts in the slots of the leader's palette, 0: empty
    bool visionShown = false; // the battle shows what a vision foresees
    std::vector<int> vision; // that the leader can change: whether it is a talent art, whether physical, the level,
                             // whether it does damage, whether its target has Monado Armour. Or empty
    std::vector<int> chanceArts; // the slots of the leader's palette, 0 to 7, that have a "!"
    std::vector<float> riverCurrents; // of Better Water, along x and z in meters a second, for each kind and picture
    std::vector<int> indoors; // for each of the cameras whether its light is that of a room (1)
    std::vector<float> nearestEnemy; // its position; empty without enemies
    int nearestEnemyRow = 0; // in BTL_enelist
    std::vector<float> nearestNpc;
    std::vector<PersonState> people;
    std::vector<TalkState> talks;
    std::vector<WindowState> windows;
    std::vector<LevelPreviewState> levelPreviews;
    TimeAttackState timeAttack;
    std::vector<std::string> voices; // files of the lines that are being said
    uint32_t money = 0;
    std::vector<ItemState> items; // materials and collectables, which can be traded and collected
    // Of the cutscene that plays. Loading does not count yet.
    std::string cutscene;
    uint32_t cutsceneFrame = 0; // since it began
    uint32_t cutsceneStep = 0;  // the shot, from 0
    uint32_t cutsceneStepFrame = 0;
    float black = 0.0f;       // how much of the scene is faded out, 0 to 1
    bool fastLoading = false; // this frame, see fast_loading.hpp
    uint32_t fieldMap = 0; // where the party is, or the map that is loading
    uint32_t fieldArea = 0;
    uint32_t enemies = 0; // on the map around the party
    uint32_t enemiesReady = 0; // of these, the ones with a model
    uint32_t npcsReady = 0;
    bool inBattle = false;
    int partyGauge = 0;
    bool isChainRunning = false; // a chain attack
    bool isChainSelecting = false; // it waits for an art of the player
    int chainReady = 0; // members of the party who would take part in one now
    int chainMember = 0; // whose turn it is
    int chainLinks = 0; // arts in a row whose colors go together
    float chainMultiplier = 1.0f;
    int chainPrompts = 0; // button prompts so far
    int chainPromptState = 0; // CMenuZeal::State
    float chainPromptFrame = -1.0f; // of the open one
    int chainDamage = 0; // so far, 9999999 at most
    std::string chainCounter; // what the counter at the edge of the screen shows; empty without one, and at its full mark
    std::vector<std::pair<std::string, int>> chainBonuses, chainGains; // the list on the screen: percent, points
    int chainChance = -1; // of the next roll; -1 without one
    bool isChainSaved = false;
    float targetHp = 0.0f;
    struct TargetStatus {
        int id = 0;
        float timeLeft = 0.0f;
        int value = 0; // of a poison: what it takes each time
    };
    std::vector<TargetStatus> targetStatuses; // on leader's target
    // What the displays show of them, see StatusIcons.hpp
    bool hasDetailedIcons = false;
    std::string targetMark;    // "daze", "sleep", "topple", "crushed", "break" or nothing
    float targetMarkRing = 0.0f; // the part of its ring that is left, 0 without one
    float targetRing = 0.0f;     // the same of the ring for Unstoppable
    float leaderHeldLeft = 0.0f; // the part that is left of the leader's aura or stance, 0 without a time limit
    std::vector<int> targetBuffIcons, targetDebuffIcons, leaderBuffIcons, leaderDebuffIcons;
    struct NameplateHalf {
        bool shown = false;
        uint32_t targetId = 0;
        bool drewMark = false;
    };
    bool hasTopEnemyNameplate = false;
    std::array<NameplateHalf, 2> nameplateHalves{};
    // The largest free piece in KB: MEM1, MEM2, the four parts of the scene's memory (models, (P), (S), (A)), and the work
    // heap, which holds the tasks and menus and never starts anew
    std::array<uint32_t, 7> freeMemory{};
    // Effect files that the effect system knows, but that no loaded file of the field has. Menus and events have some of
    // their own while they are open; any others are of a mission that is over, and their memory is gone
    uint32_t strayEffectFiles = 0;
};

struct Jump {
    uint32_t map = 0;
    uint32_t area = 0;
    float position[3] = {};
    float yaw = 0.0f; // in degrees
    int storyProgress = -1; // the step of the story there, -1 to keep it
};

struct WindowRequest {
    std::string window;
    uint32_t entry = 0; // of the quest or the tutorial
    int player = -1; // in whose talk; -1: beside all of them
};

struct CustomStatusSubEffect {
    uint16_t statusId = 0;
    std::string statusKey;
    int32_t value = 0;
    int16_t value2 = 0;
    int16_t value3 = 0;
    float interval = 0.0f;
    bool useParentValue = false;
    bool silent = false;
    bool applyToGiver = false;
};

struct CustomStatusRequest {
    std::string key;
    std::string name;
    std::string helpText;
    uint8_t kind = 0; // 0=buff, 1=debuff, 2=other, 3=held
    uint8_t element = 0;
    uint16_t iconId = 0;
    int32_t effectSlot = -1;
    bool isEnemyAura = false;
    bool isInstantEvent = false;
    float defaultInterval = 0.0f;
    uint16_t customIconWidth = 0;
    uint16_t customIconHeight = 0;
    std::vector<uint8_t> customIconRgba;
    std::vector<CustomStatusSubEffect> subEffects;
};

struct CustomStatusInfo {
    uint16_t id = 0;
    std::string key;
    std::string name;
    uint8_t kind = 0;
    uint8_t element = 0;
    uint16_t iconId = 0;
    bool hasHelp = false;
    bool hasCustomIcon = false;
    bool isBuiltin = false;
    bool isEnemyAura = false;
};

// Commands return an error, or an empty string if they succeeded.
struct Game {
    void (*update)(); // once a frame
    GameState (*getState)();
    std::string (*setParty)(const std::vector<int>& members);
    std::string (*setStoryProgress)(uint32_t value);
    std::string (*setFlag)(uint32_t flag, uint32_t value); // a number of cf::GameFlag
    std::string (*playCutscene)(const std::string& name);
    std::string (*openTutorial)(uint32_t id);
    // Changes the map as soon as the game can.
    std::string (*startJump)(const Jump& jump);
    // Whether it is done. If not, `obstacle` is what it waits for.
    bool (*hasArrived)(std::string& obstacle);
    void (*cancelJump)();
    std::string (*setClock)(int hour, int minute);
    std::string (*placeMember)(int member, const float (&position)[3]);
    std::string (*giveItem)(uint32_t id, uint32_t count);
    std::string (*setHp)(bool ofEnemies, int value);
    std::string (*setStatus)(int status, int seconds, bool toLeader, int value, int interval, int giver, bool viaEvent); // to the leader or the enemy the leader aims at
    std::string (*setLockoutTag)(const std::string& tag); // auto, none, elite, boss on leader's targeted enemy
    std::string (*startEnemyChain)(); // by the enemy that the leader aims at, with its group
    std::string (*registerCustomStatus)(const CustomStatusRequest& req, uint16_t& outId);
    std::vector<CustomStatusInfo> (*listCustomStatuses)();
    std::string (*clearCustomStatuses)();
    std::string (*learnArts)(const std::vector<int>& arts, int level); // level 0 leaves it; // the leader, who puts them into free slots of the palette
    // The first weapon of this wpn_type that the leader can have; for Shulk 0 is the Monado. With a damage above 0 the
    // strongest one that does not do more than that
    std::string (*equipWeapon)(int type, int damage);
    std::string (*foreseeAll)(bool isOn); // every enemy art starts a vision, until the battle ends
    std::string (*changeVision)(bool isTalentArt, bool isPhysical); // what kind of art is foreseen
    std::string (*fillTalentGauge)(); // of everybody in the party
    std::string (*setPartyGauge)(int value);
    std::string (*setChainRoll)(bool isSuccess); // all rolls of the running chain
    std::string (*giveMoney)(uint32_t amount);
    std::string (*giveHpGem)(int percent); // the leader wears it
    std::string (*giveWeaponGem)(uint16_t skill, int value, int slot); // slotted on the leader's weapon
    std::string (*giveExp)(uint32_t exp); // to everybody in the party, as after a fight
    std::string (*givePoints)(int arts, int skills); // to everybody, who has exactly that many then. -1: as before
    std::string (*giveQuest)(uint32_t id, bool isFinished); // as if somebody had accepted it, and finished it
    std::string (*skipTutorials)();
    std::vector<PartyArt> (*getPartyArts)(); // all rows of pc_arts with a name
    std::vector<EnemyState> (*getEnemies)(bool isWeakening); // the living ones around the party
    std::string (*openWindow)(const WindowRequest& request);
    std::string (*startLoad)(int slot); // 1 to 3, 0 for the newest
    // Whether it is over, with an `error` if it failed. If not, `obstacle` is what it waits for.
    bool (*hasLoaded)(std::string& error, std::string& obstacle);
    void (*cancelLoad)();
    bool (*isSaving)(); // whether save files are read or written
    std::string (*dumpSave)(const std::string& directory);
};

// Starts to listen on "<port>" or "<host>:<port>", where the host has to be this computer. False with
// `error` if that fails.
bool start(const std::string& endpoint, const Host& host, std::string& error);
void setGame(const Game& game);

// Between two frames; does not return while a client keeps the game waiting. False if the process
// should end.
bool onFrame(uint32_t frame, uint32_t copyCount, bool black);
// GXCopyDisp is about to copy the picture.
void beforeDisplayCopy();
// True while a screenshot or video recording requires the next frame to be rendered.
bool wantsRender();

// Closes the connection. Harmless without start().
void shutdown();

} // namespace test_rpc
} // namespace monado
