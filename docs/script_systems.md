# Replica Monado Scripting Systems & API Reference

> **Note**: Everything in this document is derived from reading the C/C++ engine source code in this repository. Shipped `.sb`, `.rev`, and `ai.bin` data files were not extracted or executed, so descriptions of typical usage per script slot are inferred from the engine's lifecycle and plugin implementations.

## Overview

Xenoblade Chronicles (Replica Monado) does not use a single monolithic scripting language. Its scriptable behavior is split across **one general-purpose bytecode VM (YVM2)** running three categories of `.sb` scripts, plus **three specialized non-VM script/rule formats** for cinematic cutscenes, battle AI, and engine camera commands.

```mermaid
flowchart TD
    subgraph YVM2["YVM2 Bytecode VM (Single Global VMState)"]
        direction TB
        S0["Slot 0: Map Script\n/script/jp/MMAAf.sb"]
        S1["Slots 1, 3, 4: Area / Town Scripts\n/script/jp/<town>am|pm.sb"]
        S2["Slot 2: Event Script\n/script/jp/<event>.sb"]
        REG["Shared Global API Registry\n15 Plugins (205 funcs) + 10 OCs + builtin"]
        S0 & S1 & S2 --> REG
    end

    subgraph NONVM["Specialized Non-YVM Script / Rule Systems"]
        direction TB
        REV["Realtime Cutscenes (.rev)\n/ev/realtime/<name>.rev\n(CTaskREvtSequence)"]
        AI["Battle AI Rules (ai.bin)\ndvddata/etc/ai.bin\n(CAIActionTable)"]
        CAM["Text Camera Commands\nCEventScript (ID 0x15)\n(CScriptCode -> CScnCameraMan)"]
    end

    subgraph DATA["Supporting Data / Manifests"]
        TFILE["Preload & Object Key Tables (.t)\nscript/MMAA.t, script/vs/vs*.t"]
        BDAT["BDAT Binary Tables\nbdat_*.bin"]
    end

    S0 & S1 & S2 -->|"bdat OC"| BDAT
    S0 & S1 & S2 -.->|"eve.realtimeEventPlay"| REV
    S0 & S1 & S2 -.->|"cfs.loadCfEvent"| S2
```

---

## 1. YVM2 Bytecode VM Runtime

The core scripting engine is **YVM2**, a stack-based, cooperatively multithreaded bytecode virtual machine implemented in `libs/monolib/src/vm/yvm2.c` and `libs/monolib/include/monolib/vm/yvm_types.h`, managed at startup by `libs/monolib/src/lib/CLibVM.cpp` and at runtime by `src/kyoshin/cf/CfScript.cpp`.

### VM Architecture & Limits
- **Single Global Instance**: `VMState vmState` (`libs/monolib/src/vm/yvm2.c`):
  - `MAX_PACKAGES = 8`: up to 8 `.sb` files linked simultaneously.
  - `MAX_THREADS = 16`: up to 16 concurrent cooperative script threads shared across all loaded scripts (`MAX_STACK_ENTRIES = 128` per thread).
  - `MAX_PLUGINS = 48`: static C function namespaces (`PLUGIN` / `PLUGIN_W` opcodes).
  - `MAX_OCS = 48` + 1 `builtinOC`: Object Command ("OC") classes (`GET_OC`, `GETTER`, `SETTER`, `SEND`).
- **Value Types (`VMTypes`)**: `nil`, `true`, `false`, `int` (32-bit), `fixed` (signed fixed-point with 12 fractional bits, i.e. `/ 4096.0f`), `string`, `array`, `function`, `plugin`, `OC`, `sys`.
- **`.sb` Binary Format (`SBHeader`, `0x40` bytes)** (`libs/monolib/include/monolib/vm/sb_types.h`):
  - Big-endian on disc, magic `"SB  "`, `version >= 2`.
  - Optional scrambling (`SB_FLAG_ENCRYPTED`) decoded on `vmLink()` for ID and string pools.
  - Contains code, ID/int/fixed/string/function/local pools, plugin/OC/far-function import tables, static variable descriptors, system attributes (sys attribute `1` = package name for `CALL_FAR`), user attributes, and debug symbols.
- **Linking, Entry Points & Thread Lifecycle**:
  - `vmLink()` (`libs/monolib/src/vm/yvm2.c`) resolves plugin, OC, and `CALL_FAR` imports by name, and initializes static variables (statics reset on load). **A single missing import fails `vmLink()` and the script silently never starts** (`CfScript.cpp`); any `CALL_FAR` target package must already be linked.
  - `vmStart()` does **not** look up `"main"` by name; it creates the initial thread at the function pool index stored in `SBHeader::codeOfs->entries`.
  - Scripts can spawn additional threads via `thread(funcRef)` (which creates a sleeping thread started by `start(args...)`) and call functions in other linked `.sb` packages via `CALL_FAR`.
  - `vmUnlink()` terminates all threads whose `startPackage` matches and frees the package slot.
- **Execution Model (`vmExec`)**:
  - Usually ticked once per frame by `CfGameManager` -> `CfScriptManager::updateScript()` -> `vmExec()`, **except**: skipped when `CfGameManager::isSceneStopped()` or the game task is exiting (`CfGameManager.cpp`), and ticked multiple times per frame during time skip (`CfGameManager.cpp`).
  - Each awake thread executes opcodes until:
    - `NEXT` (`VMC_RESULT_NEXT`): yields until the next tick.
    - `vmWaitModeSet()` (`VMC_RESULT_WAIT`): blocking plugin/OC rewinds `pc` to re-evaluate the same instruction next tick (with 3 per-thread `u32 work[3]` scratch slots).
    - `EXIT` (`VMC_RESULT_EXIT`): terminates the thread.
- **What Happens on a VM Error / Exception**:
  - YVM2 exceptions (`vmExceptionThrow` / `vmOCExceptionThrow` / `vmPluginExceptionThrow`) are **never caught**. `vmExceptionThrow` resets `pc` to the faulting instruction and sets `reg.exception` (which is only cleared when a new thread is created), while `vmHalt()` is a no-op unless `BUGFIX` is defined (derived from `DEBUG` in `build_settings.h`, off in release builds). Consequently, a runtime VM exception causes the thread to repeat the failing instruction indefinitely and can hang the game. Writing to a read-only OC property or calling a stub selector that returns no value when the caller expects one also raises an exception.

---

## 2. Every Kind of Script in the Game

### Summary Table

| # | Script Kind | Format | Location / Source | Owner / Runner | API Available |
|---|---|---|---|---|---|
| 1 | **Map Scripts** | YVM2 `.sb` | `/script/jp/%02d%02df.sb` or `%s_%02d.sb` (`script.pkh`) | `CfScriptManager` (`SLOT_MAP`, slot 0) | All 15 YVM2 plugins + 10 OCs + `builtin` |
| 2 | **Area / Town Scripts** | YVM2 `.sb` | `/script/jp/<town>am\|pm.sb` | `CfScriptManager` (`SLOT_AREA` = 1; PC `SLOT_MORE_AREAS` = 3–4 via `TownScripts`) | All 15 YVM2 plugins + 10 OCs + `builtin` |
| 3 | **Event Scripts** | YVM2 `.sb` | `/script/jp/<event>.sb` | `CfScriptManager` (`SLOT_EVENT`, slot 2) | All 15 YVM2 plugins + 10 OCs + `builtin` |
| 4 | **Realtime Cutscenes** | `.rev` binary records | `/ev/realtime/<name>.rev` | `CTaskREvent` / `CTaskREvtSequence` | Fixed binary record stream (11 record kinds + anim user-data) |
| 5 | **Battle AI Rules** | `ai.bin` rule tables | `dvddata/etc/ai.bin` (`static.arc`) | `CAIActionTable` / `CAIAction` | Declarative condition-action rule entries |
| 6 | **Text Camera Scripts** | Plain text (`\|`-delimited) | In-memory `CEventScript` (`ID_CAMERA = 0x15`) | `CScriptCode` -> `CScnCameraMan` | Single command: `camset` |
| 7 | **Supporting Data** | `.t` text tables & `BDAT` | `script/%02d%02d.t`, `script/vs/vs*.t`, `bdat_*.bin` | `CfTFile`, `CBdat`, `CfResBuffer` | Non-executable (preloading, `obj()` keys & data lookup) |

### YVM2 Script Slot Table (`src/kyoshin/cf/CfScript.hpp`)

| Slot | Enum | Buffer Size | Owner / Purpose | Load / Start | Clear |
|---|---|---|---|---|---|
| **0** | `SLOT_MAP` | `0x51000` (`getScriptWork0`) | Map script | `CfResBuffer::createMap()` / `enterMapArea()` | `clearMapScript()` on map exit/reset |
| **1** | `SLOT_AREA` | `0x46800` (`getScriptWork1`) | Town/area script (initial leader slot; `mAreaSlot` may move to 3–4 on handover) | `CfGameManager::startAreaScript()` on entering `AREA_TOWN` or day/night flip (blocked during events) | Area exit / day-night reload / map exit |
| **2** | `SLOT_EVENT` | `0x10000` (`getScriptWork2`) | Event script | `cfs.loadCfEvent()` -> `CfGameManager::loadCfEvent()` (ignored if event skip is active) | `CfResBuffer::endEvent()` or map exit |
| **3–4** | `SLOT_MORE_AREAS` | `0x46800` each (`getMoreScriptWork`) | PC-only extra town scripts for non-leader players (`TownScripts`) | `town_scripts::enter()` / `update()` | `town_scripts::leave()` / `clear()` |

---

### Kind 1: Map Scripts (YVM2 `.sb` — Slot 0)
- **Role (inferred from engine & plugins)**: Orchestrates map-level state — registering map-jump, warp, preload, town, and event trigger volumes (`cfs.setMapJumpArea*`, `cfs.setWarpArea`, `cfs.setTownArea`, `cfs.setEventArea`), controlling map gimmicks/elevators/weather/visibility, spawning map-level actors/objects/effects, watching story flags and battle states, and launching event scripts (`cfs.loadCfEvent`) or realtime cutscenes (`eve.realtimeEventPlay`).
- **Loading & Naming**:
  - Path: `/script/jp/<name>.sb`. Default name is `"%02d%02df"` (`mapId`, `areaId`, e.g., `0101f.sb`); maps entered by explicit name use `"%s_%02d"` (`CfGameManager.cpp`, `CfScript.cpp`).

### Kind 2: Area / Town Day-Night Scripts (YVM2 `.sb` — Slots 1, 3, 4)
- **Role (inferred)**: Spawns and manages town NPCs, their day/night schedules (`am`/`pm`), walk patrols, and NPC talk/quest interactions (using `unit("npc", ...)`, `msgNpc`, `ui.winTalk`, `eve.getFlag`/`setFlag`, etc.).
- **Loading & Lifecycle**:
  - Path: `/script/jp/<areaName>.sb`, where day and night names come from `CfObjectColl::mNames[0]` and `mNames[1]` on `AREA_TOWN` collision volumes (`src/kyoshin/cf/CfObjectManager.cpp`).
  - Triggered by `CfGameManager::startAreaScript()` (suppressed while an event is running) and reloaded when the clock crosses the day/night boundary (`mAreaScriptPeriod`).
  - **PC Multi-Player Extension**: `src/kyoshin/cf/TownScripts.cpp` keeps town scripts running in slots 3–4 for non-leader players, and `mAreaSlot` can move between slots 1, 3, and 4 on handover so NPCs don't despawn when players split across towns. NPCs spawned via `unit("npc", ...)` are automatically tagged with `mTown = cf::town_scripts::findTown(pThread->scriptData)` (`src/kyoshin/plugin/ocUnit.cpp`).

### Kind 3: Event Scripts (YVM2 `.sb` — Slot 2)
- **Role (inferred)**: Drives in-engine scripted story events, dialogue cutscenes, Heart-to-Hearts (Kizuna talks), boss intros, party/equipment/story-flag changes, scripted camera paths (`cam.*`), and transitions into/out of `.rev` realtime cutscenes (`eve.realtimeEventStart` / `realtimeEventPlay` / `realtimeEventEnd`).
- **Loading & Lifecycle**:
  - Path: `/script/jp/<eventName>.sb` (ignores reserved no-op names `"eventView"` and `"abcd_00"`, `src/kyoshin/cf/CfScript.cpp`).
  - Triggered by `cfs.loadCfEvent(name)` -> `CfGameManager::loadCfEvent()` (sets `GAME_FLAG_EVENT_SCRIPT`; no-op while event skip is active). Can be paused via `sleepEventScript()` (`vmThreadSleepAll()`) and cleared on `CfResBuffer::endEvent()` or map change.

### Kind 4: Realtime Event Cutscene Sequences (`.rev`)
- **What it does**: Full multi-cut cinematic cutscenes — choreographed camera cuts, character/map/object animations, dynamic lighting, particles, timed BGM/voice/weather cues, subtitles, and embedded `.sfd` movies.
- **Format & Loading**:
  - Path: `/ev/realtime/<name>.rev` (commonly `vs<8-digit-id>.rev`, plus title/demo names such as `vs00title0`, `vs00maXXXX`, `vs00demo01`; 174 event suffixes in `src/kyoshin/cf/CTaskREvent.cpp`, plus attract/title shuffle list).
  - Big-endian binary record stream (`EvtSeqData` / `CREvtRecord` linked list ending with `mType == -1`, `src/kyoshin/cf/CTaskREvtSequence.hpp`) with **LH-compressed** (`CXReadUncompLH`) per-step chunks (`EvtSeqStepData`).
  - **Decryption is always applied**: `EvtSeqDecode` always decodes the first `0x84` bytes and then up to `mCipherSize + 0x800` (bounded by its `limit` argument), using the file's base name as the key (`CTaskREvtSequence.cpp`).
  - Executed by `cf::CTaskREvtSequence` (10-state machine: `BootSequence` -> `ReadHeader` -> `ReadData` -> `CreateObjects` -> `WaitForObjects` -> `WaitForStep` -> `StartSequence` -> `UpdateStep` -> `UpdateLastStep` -> `FinishSequence`), driving `CREvtCamera`, `CREvtModel` (`Map`/`Obj`/`Pc`), `CREvtEffect`, `CREvtLight`, and `CREvtMovie` in `src/kyoshin/realtimeevt/`.
- **Available Record Kinds & Animation User-Data**:
  - Record kinds (`EvtSeqData::RecordKind`): `INFO` (`1`), `STEP` (`2`), `MODEL` (`3`), `CAMERA` (`4`), `EFFECT` (`5`), `RESOURCE` (`6`), `STREAM` (`0xA`), `SOUND_EVENT` (`0xB` — timestamped BGM/sub-BGM/volume/weather triggers), `LIGHT` (`0xC`), `LOD_PART` (`0xE`), `MOVIE` (`0xF` — `.sfd` playback).
  - Per-frame animation user-data hooks (`src/kyoshin/cf/EvtSeq.hpp`): `EvtSeqIsHiddenNow`, `EvtSeqGetUserString`, `EvtSeqGetUserFloat`, `EvtSeqGetUserInt`, `EvtSeqGetUserInts`. Known user-data keys read by cutscene objects include `Monochrome`, `noDynamics`, `HideLOD`, and `timevis` (`CREvtCamera.cpp`, `CREvtModel.cpp`, `CREvtEffect.cpp`).

### Kind 5: Battle AI Action Rule Tables (`dvddata/etc/ai.bin`)
- **What it does**: Controls all combat AI decision-making for party members (`'p'`), enemies (`'e'`), and common/shared behaviors (`'c'`). Rather than imperative bytecode, it is a **stateful, priority-queued rule engine**: each actor has up to 160 condition-action rules partitioned into up to **10 action sets (`mSet = 1..10`)**, allowing bosses and enemies to switch phases (`AI_ACTION_SET_1`..`AI_ACTION_SET_10`) and party AI to react to HP, debuffs, visions, chain attacks, positioning, and player battle orders.
- **Format & Loading**:
  - Little-endian binary table loaded from `dvddata/etc/ai.bin` inside `lang/jp/static.arc` (`"AIDAT"`, `src/kyoshin/main.cpp`) into `gAIActionTable`.
  - Owned per combatant by `cf::CAIAction` (`src/kyoshin/cf/object/CAIAction.hpp`, `CAIActionSlot.hpp`, `CAIAction.cpp`).
- **Rule Schema (`CAIActionSubEntry`, 12 bytes per rule)**:
  - **Phase / Set**: `mSet` (`1..10`) — only rules in the actor's active set are evaluated.
  - **Target Selection (`mTarget` + `mTargetFilter`)**: picks who the action targets (opponents, self, leader, leader's target, allies, actor/target of a vision, specific PC slots 1–8) filtered by criteria such as most/least hated, HP/TP thresholds (`10%..90%`, full, defeated), nearest, casting status, buffs/debuffs/auras, break/topple/daze/sleep, tension level, enemy family, or spike state.
  - **Check Target (`mCheckTarget` + `mCheckFilter`)**: optional secondary check requiring someone matching `mCheckTarget` to pass `mCheckFilter` (e.g., "only do this if an ally is below 50% HP or debuffed").
  - **Two Conditions (`mCond1`/`mCondValue1`, `mCond2`/`mCondValue2`)**: checks ally/opponent/group counts, timers/delays (`DELAY_SECONDS`, `DELAY_TENTHS`, `ATTACK_DELAY`), distance/height/facing (in front, side, behind), art readiness (`ARTS_0..15`), Melia's summoned element count, current weather, level difference, weapon/armor type, party gauge, player battle orders, and spikes.
  - **Action (`mType`) & Probability (`mRate`)**:
    - **Combat**: auto-attack (`ATTACK`, `ATTACK_2`, `DOUBLE_ATTACK`, `COUNTER`), attack slots (`ATTACK_SLOT_0..2`), specific arts (`ARTS_0..15`), talent arts (`TALENT_ARTS_0..7`), random/other ready arts (`RANDOM_ARTS`, `RANDOM_ATTACK_ARTS`, `RANDOM_READY_ATTACK_ARTS`, `OTHER_ARTS`, `OTHER_ATTACK_ARTS`), restarting recasts (`RESTART_RECAST_0..7`), enemy chain attack (`START_CHAIN`).
    - **Positioning**: `CIRCLE`, `BACK_OFF_5..25`, `APPROACH_0..10`, `PURSUE`, `GO_BESIDE`, `GO_BEHIND`, `WARP_BEHIND`, `FOLLOW_LEADER`, `STOP`.
    - **Support / Reactions**: `REVIVE`, `WAKE`, `HELP_UP`, `VISION_TELL`, `ENCOURAGE`, `LEVEL_UP`, `AIM_AT_ONE`, `SEND_STOCK`.
    - **Phase Switching**: `AI_ACTION_SET_1..10` — switches `ring.mSet` and clears the pending queue.

### Kind 6: `CScriptCode` Text Camera Command Scripts (`CEventScript`)
- **What it does**: Lightweight plain-text line/token interpreter in `monolib` (`libs/monolib/src/core/CScriptCode.cpp`) completely separate from YVM2. Splits lines on `'|'` (up to 8 segments) and matches format templates via `CToken::matchKeyWords()`.
- **Loading & Available Command**:
  - Delivered in memory via `CEventScript { mId = 0x15 (ID_CAMERA), mData, mDataSize }` (`libs/monolib/include/monolib/work/CEventScript.hpp`). No code in the repository constructs a `CEventScript`; it is only forwarded through `CDesktop` -> `CScn` -> `CScnCameraMan`.
  - **Only registered command in the codebase**: `CScnCameraMan` (`libs/monolib/src/scn/CScnCameraMan.cpp`) registers `"camset %d %v3 %v3 %f %f %f %f"` (camera rotation, position, FOV, near/far planes, and distance).

### Kind 7: Supporting Non-Executable Data/Manifests Used with Scripts
- **Map & Event `.t` Text Tables**: `src/kyoshin/cf/CfTFile.cpp` reads `script/%02d%02d.t` (for maps) and `script/vs/vs<digits>.t` (for events) into `CmTextTable`. Used both for `CfResBuffer` resource preloading and as model/motion key lookup tables for the `obj(modelKey, motionKey)` OC constructor (`CfGameManager.cpp`).
- **BDAT Binary Tables (`bdat_*.bin`)**: Relational binary tables queried both by C++ subsystems and directly by YVM2 `.sb` scripts via the `bdat` OC.
- **Help/Tutorial Triggers (`src/kyoshin/help/CHelp_*.cpp`, `src/kyoshin/cf/CHelpManager.cpp`)**: Hardcoded C++ condition subclasses (each holding a flag and a tutorial ID) polled every frame by `CHelpManager::update()` from C++ lists chosen by story progress. These are **independent** of the `help.*` script plugin (which opens tutorial menus directly via `CUICfManager::createTutorialMenu` / party-change notice).

---

## 3. API Scoping & Registration Lifecycle

> **Key takeaway**: All YVM2 `.sb` scripts (Map, Area/Town, and Event) share a single global `VMState` and have identical link-time access to all **15 plugin modules (205 functions)**, **10 Object Classes**, and **1 fallback `builtin` OC**. There is no per-slot sandboxing.

- **Registration Lifecycle**: `pluginRegist()` (`src/kyoshin/plugin/pluginMain.cpp`) is called **more than once**: at boot via `CLibVM::wkStandbyLogin()` -> `vmInitPluginRegistCallback()` (`src/kyoshin/main.cpp`), and again in `CfScriptManager::init()` (`src/kyoshin/cf/CfScript.cpp`). Each call first runs `vmInit()`, which wipes the entire VM registry, packages, and threads. Note that `CfScriptManager::resetScripts()` calls `vmInit()` *without* calling `pluginRegist()`, leaving the registry empty until the next `init()`.
- **How Scoping Works in Practice**:
  1. **By Script Engine**: Only `.sb` scripts run in YVM2 and can call plugins/OCs. `.rev`, `ai.bin`, and `CEventScript` each have their own closed binary/text schemas.
  2. **By Object Class Handle**: `GETTER`, `SETTER`, and `SEND` dispatch strictly against the handle's registered OC type (`unit`, `obj`, `point`, `effect`, `attr`, `bdat`, `thread`, `msgYuka`, `msgNpc`, `cfp`) with `builtin` as a fallback for `SEND`. Invalid property/selector names or writing to R/O properties raise VM exceptions.
  3. **By Runtime Object Kind & State**:
     - `unit`, `obj`, `point`, `effect`, and `attr` handles store `CfObject::mObjectId` resolved through `CScriptObjectTable` (`src/kyoshin/CScriptObjectTable.cpp`: 16 buckets × 46 entries plus a 1-entry cache for `"player"`; a full bucket silently drops insertion and lookup falls back to `findObjectById`; cleared on map entry).
     - Runtime checks vary by method: some throw on wrong `KIND_*` (e.g., `onEventAutoTalk` throws on non-NPCs), while others silently no-op or return `0`/`false` on null handles or non-`CfObjectActor*` (`HP` returns `0`; `invin` and `setBtlState` silently do nothing).
     - Many plugin calls branch on live game flags (`GAME_FLAG_EVENT`, `GAME_FLAG_EVENT_STARTED`, `GAME_FLAG_PARTY_TALK`, `PAUSE_FLAG_FIELD_VISION`, etc.), and `bdat(name)` only resolves tables currently loaded in `CBdat::sBdatTables`.
  4. **By Calling Script Context**: `unit("npc", ...)` inspects `pThread->scriptData` via `cf::town_scripts::findTown()` to bind spawned area NPCs to the town owning that script.

---

## 4. Complete YVM2 Script API Reference

### 4.1 VM-Level Language Operations (Opcodes)
No hidden C built-ins exist outside plugins/OCs; language-level primitives are opcodes in `libs/monolib/src/vm/yvm2.c`:
- `TYPEOF` — returns type name string (`"nil"`, `"true"`, `"false"`, `"int"`, `"fixed"`, `"string"`, `"array"`, `"function"`, `"plugin"`, `"OC"`, `"sys"`).
- `SIZEOF` — returns array length (or `1` for scalars).
- `NEXT` — yields thread until next tick.
- `EXIT` — ends current thread.
- `SWITCH` — binary-search jump table over 32-bit integer cases.
- `CALL` / `CALL_FAR` / `CALL_IND` — local, cross-package, and indirect function calls.

---

### 4.2 All 15 Plugin Namespaces (205 Functions)

#### 1. `game` — `src/kyoshin/plugin/pluginGame.cpp` (1 function)
- `cmd()` — stubbed no-op.

#### 2. `deb` — `src/kyoshin/plugin/pluginDeb.cpp` (3 functions)
- `put()`, `performanceStart(label)`, `performanceEnd(label)` — stubbed debug no-ops.

#### 3. `btl` — `src/kyoshin/plugin/pluginBtl.cpp` (18 functions)
- **Lifecycle & Observation**: `startObserve()`, `endObserve()`, `defeatingCount(key) -> int`, `isEnd() -> bool`, `end()`
- **Combat & Targeting**: `attack([begin=true])`, `attackEne([targetId=0])`, `selectTgt([ocObj])`
- **Visions, Voice Events & Gauges**: `vision([enable=true])`, `breakVision([unused])`, `voiceEvent([start=true])`, `isVoiceEvent() -> bool`, `unlockMonadoArts()`, `setTensionLv([level=3])`, `setTP([tp=100], [charId=0])`, `setPTG(ptg)`, `getPTG() -> int`, `test()`

#### 4. `unit` — `src/kyoshin/plugin/pluginUnit.cpp` (12 functions)
- **HP Queries**: `getPcHp(pcId) -> int`, `getPcHpRate(pcId) -> int`, `getEneHp(eneId) -> int`, `getEneHpRate(eneId) -> int`
- **Battle Statuses**: `setPcBtlState(pcId, state, [time, val, val2, interval])`, `clearPcBtlState(pcId, statusId)`, `setEneBtlState(eneId, state, [time, val, val2, interval])`, `clearEneBtlState(eneId, statusId)`
- **Arts, Visions & Partnering**: `onPcArtsAttack(pcId, artsId) -> bool`, `onEneArtsAttack(eneId, artsId, [mode=0]) -> bool` *(mode: `0`=any, `1`=active vision art, `2`=active vision art with `VISION_CHANGED`)*, `synchro(destEneId, srcEneId)`, `learnArts(artsId)`

#### 5. `wait` — `src/kyoshin/plugin/pluginWait.cpp` (1 function)
- `frame(frameCount)` — **blocking**: suspends thread for `frameCount` frames (NTSC/PAL normalized).

#### 6. `ui` — `src/kyoshin/plugin/pluginUi.cpp` (37 functions)
- **Dialogue & Talk**: `winTalk(objectId, text)`, `pcTalk(kind)`, `winTalkWait()` *(blocking)*, `winTalkNoName(text)`, `setLastTalkNpc(meetId)`, `isSETalkVoiceWait() -> bool`, `setSETalkVoiceWait()`, `clearSETalkVoiceWait()`
- **System Windows & Notices**: `winSys(text)`, `winSysSelect(text, choice1, choice2)`, `getSelectNum() -> int`, `setItemMulti([item1..4], [flag])`, `mesGetArts(charId, artId)`, `mesAddPT(charId)`, `mesSubPT(charId)`, `mesVisionON()`, `mesVisionOFF()`, `mesMonadoON()`, `mesMonadoOFF()`, `ptChangeNotice()`, `save()`, `gameClear()`, `isPrioReq() -> bool`
- **UI Fades**: `fadeIn(frames, [color])`, `fadeOut(frames, [color])`, `fadeWait()` *(blocking)*
- **Affinity, Heart-to-Hearts & Simple Events**: `setTrust(slotA, slotB, pair, change)`, `setKizunaTalk(id)`, `kizunaTalkStart()`, `kizunaTalkEnd()`, `simpleEventStart()`, `simpleEventEnd()`
- **Colony 6 Reconstruction**: `createCol6Sys()`, `createCol6Hint()`, `createCol6Invite(npcId, points, people)`, `createCol6Init()`, `checkCol6Bat()`

#### 7. `eve` — `src/kyoshin/plugin/pluginEve.cpp` (19 functions)
- **Flags & Awards**: `getFlag(packedRange, idx) -> int` *(`packedRange = (base << 16) | length`)*, `setFlag(packedRange, idx, value)`, `getAwardFlagF16(awardId) -> int`, `addAwardFlagF16(awardId, [add=1])`, `setAwardFlagF1(awardId)`
- **Realtime Events & Event State**: `realtimeEventStart([waitIfBusy=true])` *(blocking)*, `realtimeEventPlay(name)` *(blocking)*, `realtimeEventEnd()`, `waitRealtimeEvent()` *(blocking)*, `checkEvent(running)` *(sets event-running state despite its name)*, `clearEventSkip()`, `isEvent() -> bool`, `isTalkEvent() -> bool`, `isVisionEvent() -> bool`, `onTalk() -> bool`, `onTalkEnd() -> bool`
- **Scene Fades**: `fadeIn(frames, [color=0])`, `fadeOut(frames, [color=0])`, `fadeWait()` *(blocking)*

#### 8. `cfs` — `src/kyoshin/plugin/pluginCfs.cpp` (67 functions)
- **Map Transitions, Warps & Triggers (9)**:
  - `mapJump(mapId, areaId, x, y, z, yaw, [eventName], [bgmDay=0], [bgmNight=0])`
  - `setMapJumpArea(mapId, areaId, minX..Z, maxX..Z, radius, posAX..Z, posBX..Z, [yaw=360], [name], [visFlag=0], [bgmDay=0], [bgmNight=0])`
  - `setMapJumpAreaBox(mapId, areaId, boxX..Z, sizeX..Z, posX..Z, [yaw=360], [name], [visFlag=0], [bgmDay=0], [bgmNight=0])`
  - `setWarpArea(mapId, areaId, x, y, z, radius, top, bottom, posX..Z, effOut, sndOut, effIn, sndIn, [yaw=360], [name], [visFlag=0], [bgmDay=0], [bgmNight=0])`
  - `setMapPreloadArea(mapId, areaId, startX..Z, endX..Z, radius, [visFlag=0])`
  - `setMapPreloadArea2(mapId, areaId, x, y, z, radius, height, [visFlag=0])`
  - `setEventArea(eventName, x, y, z, radius, height, [tag], [visFlag=0])`
  - `delEventArea([name])`
  - `setTownArea(x, y, z, radius, height, name, [visFlag=0], [unused1], [unused2])`
- **Population, Time, Weather & Map Parts (10)**: `setPopSheet(sheetName)`, `addPopID(popId)`, `waitPop()` *(blocking)*, `setTimeSpeed(speed)`, `isTimeSkip() -> bool`, `delAttr(attrId)`, `setMono(enable)`, `setMapDispID(dispId, show, model, scene, effect)`, `setWeather(weatherId)`, `setWeatherArea(areaId)`
- **Events, Fades & Vision (8)**: `eventStart([eventId, param])`, `eventEnd([val])`, `battleEventStart()`, `loadCfEvent(name)`, `waitEventRes()` *(blocking)*, `waitCfEvent()` *(blocking)*, `setFade(r, g, b, a, [frames])`, `setFieldVision()`
- **Party & Characters (11)**: `changeWalker(charId)`, `isMainParty(charId) -> bool`, `isResvParty(charId) -> bool`, `addParty(charId)`, `delParty(charId)`, `makeParty(pc0..pc6, [respawn])`, `makeGuestParty([npc0..2])`, `partyMember(slot1to3) -> bool`, `partyWarp()`, `applyPcPrm(srcCharId, dstCharId)`, `setPcCtrl(enable)`
- **Inventory, Equipment, Gems & Money (14)**: `addItem(itemId) -> bool`, `delItem(itemId, [count=1])`, `totalItem(itemId) -> int`, `equipItem(charId, [head..legg])`, `equipWeapon(charId, weaponId)`, `getWeaponSlot(charId) -> int`, `setWeaponSlot(charId, slotNum) -> int`, `getWeaponID(charId) -> int`, `delHoldBox(charId)`, `clearEquipGem()`, `setMoney(amount)`, `addMoney(amount)`, `addItemLimit(limit)`, `clearItemLimit()`
- **Gimmicks, Map Objects, Actors & System (15)**: `setGimmick(gimmickId, state)` *(`0`=start, `1`=stop, `2`=finish)*, `setElvGim(gimmickId, value)`, `setActMapObj(mapObjId, state)`, `clearGimmickJump()`, `getMapID() -> int`, `setDispOffArea(ocObj, distance)`, `setScheduleType(ocObj, enable)`, `clearPartyGauge()`, `clearTbox()`, `saveNamedCount()`, `returnTitle()`, `dispLoading()`, `isPal() -> bool`, `setIgnorePal(val)`, `isVoiceJP() -> bool`

#### 9. `cam` — `src/kyoshin/plugin/pluginCam.cpp` (20 functions)
- **Mode & Transform**: `select(type)`, `restore([blend, behindTarget])`, `setPos(x, y, z)`, `setDir(pitchDeg, yawDeg)`, `setLookat(x, y, z)`, `setTarget(ocObj)`, `setRotX(deg)`, `setRotY(deg)`, `setFov(fov)`, `getPos(axis) -> fixed`, `getRot(axis) -> fixed`, `setPosOfs(ocObj, x, y, z, [joint])`, `setLookatOfs(ocObj, x, y, z, [joint])`
- **Keyframes & Shake**: `keyBegin(type, spline, [blendFrames, kind, ocTarget])`, `keyAdd(frame, posX..Z, lookatX..Z, [fov, kind])`, `keyEnd()`, `isKeyMove() -> bool`, `waitKeyMove()` *(blocking)*, `shake(swingLength, posX..Z, rotX..Z, duration, leadInFade, tailFade, endScale1, endScale2, flag)`, `stopShake()`

#### 10. `math` — `src/kyoshin/plugin/pluginMath.cpp` (1 function)
- `random(min, max) -> int` — random integer in **`[min, max)`** (`max` is exclusive; `MTRand.hpp`).

#### 11. `pad` — `src/kyoshin/plugin/pluginPad.cpp` (2 functions)
- `get([type=PRESSED]) -> int` — held/pressed/turbo button mask.
- `enable(flags, enable)` — enables/disables pad flags.

#### 12. `time` — `src/kyoshin/plugin/pluginTime.cpp` (2 functions)
- `range() -> int` — current time-of-day range (`CfGameManager::getTimeOfDay()`).
- `hour() -> int` — current in-game clock hour.

#### 13. `snd` — `src/kyoshin/plugin/pluginSnd.cpp` (18 functions)
- **BGM**: `playBgm(name, fadeTime, [fadeOld])`, `stopBgm([fadeTime])`, `setFieldBgm([day, night, fadeTime, fadeOld])`, `setTownBgm([day, night, fadeTime, fadeOld])`, `stopFieldBgm([fadeTime])`, `stopTownBgm([fadeTime])`, `forceFieldBgm()`, `setVolBgm(vol, [fadeTime])`
- **Event Voices (AHX)**: `playVoice(name)`, `stopVoice([name])`, `waitVoice()` *(blocking)*
- **Sound Effects & Listener**: `playSeCommon(id, [vol=1.0, fadeFrames=0])`, `playSeMap(id, [vol=1.0, fadeFrames=0])`, `volSeMap(row, [vol=1.0, fadeFrames=0])`, `stopSeCommon(id, fadeFrames)`, `stopSeMap(id, fadeFrames)`, `setCamPos(x, y, z, [unused1..3])`, `clearCamPos()`

#### 14. `voice` — `src/kyoshin/plugin/pluginVoice.cpp` (1 function)
- `play(charId, voiceId)` — triggers a character voice line on the matching alive party member.

#### 15. `help` — `src/kyoshin/plugin/pluginHelp.cpp` (3 functions)
- `gameStart()` *(blocking)* — shows game-start tutorial once.
- `itemVision()` *(blocking)* — shows item-vision tutorial once.
- `ptChange()` *(blocking)* — waits for tutorial close, then shows party-change notice.

---

### 4.3 All 10 Object Classes + `builtin` Fallback

| OC Class | Source | Constructor | Properties | Selectors (Methods) |
|---|---|---|---|---|
| **`builtin`** *(fallback)* | `src/kyoshin/plugin/ocBuiltin.cpp` | *(none — cannot be constructed; `SEND` fallback for all OCs)* | *(none)* | `isExistProperty(name)`, `isExistSelector(name)`, `getOCName()` |
| **`bdat`** | `src/kyoshin/plugin/ocBdat.cpp` | `bdat(tableName)` | *(none)* | `getVal(col, row)`, `getArrayVal(col, row, idx)`, `getArrayCount(col)`, `getVarType(col)`, `getIdCount()`, `getIdTop()`, `getFlagVal(col1, row, col2)` |
| **`thread`** | `src/kyoshin/plugin/ocThread.cpp` | `thread(funcRef)` | *(none)* | `start([args...])`, `end()`, `isAlive()`, `join()` *(blocking)*, `sleep()`, `wakeup()` |
| **`msgYuka`** | `src/kyoshin/plugin/ocMsg.cpp` | `msgYuka()` *(global 10-slot ring; no overflow/underflow check)* | `atr`, `no` *(R/W int)* | `send()`, `receive()`, `init()`, `isFull()`, `isEmpty()` |
| **`msgNpc`** | `src/kyoshin/plugin/ocMsg.cpp` | `msgNpc()` *(global 10-slot ring; no overflow/underflow check)* | `id`, `talk`, `dir` *(R/W int)* | `send()`, `receive()`, `init()`, `isFull()`, `isEmpty()` |
| **`cfp`** | `src/kyoshin/plugin/ocCfp.cpp` | `cfp()` *(game clock)* | `hour`, `min` *(R/W)*; `timeIdx` *(R/O, 0..7)* | `getTimeIdxMin(idx)`, `getTimeIdxMax(idx)` |
| **`unit`** | `src/kyoshin/plugin/ocUnit.cpp` | `unit(type, [idx], [spawnFlag])` (`"npc"`/`"FLD_npclist"`, `"ene"`/`"BTL_enelist"`, `"pc"`/`"BTL_pclist"`, `"player"`) | `x`, `y`, `z` *(R/W fixed; raw int = `val/4096`)*; `dir` *(R/W int)*; `name` *(R/W str)*; `bdid`, `ID`, `HP` *(R/O int)* | **47 selectors** (see below) |
| **`obj`** | `src/kyoshin/plugin/ocUnit.cpp` | `obj(modelKey, [motionKey], [spawnFlag])` *(keys in map/event `.t` file)* | `x`, `y`, `z` *(R/W fixed)* | `isValid`, `setGround`, `dispOn`, `dispOff`, `moveMode`, `isSetDir`, `setAct`, `setRot(rx, ry, rz)`, `gravity(enable)` |
| **`point`** | `src/kyoshin/plugin/ocUnit.cpp` | `point(name, pointId, [spawnFlag])` (`"point"`/`"FLD_pointlist"`, `"pointDirect"`) | `x`, `y`, `z` *(R/W fixed)*; `bdid` *(R/O int)* | `isValid`, `setGround`, `dispOn`, `dispOff`, `moveMode`, `isSetDir`, `isTalk`, `winTalk`, `onEvent`, `winTalkSelect`, `winTalkToSimpleEve` |
| **`effect`** | `src/kyoshin/plugin/ocUnit.cpp` | `effect(name, idx, [spawnFlag])` (`"map"`/`"em"`, `"common"`/`"er"`) | `x`, `y`, `z` *(R/W fixed)*; `bdid` *(R/O int)* | `isValid`, `setGround`, `dispOn`, `dispOff`, `isSetDir`, `signal([val])`, `setCas([tgt])`, `setTgt([tgt])`, `setWeaponCas([tgt])` |
| **`attr`** | `src/kyoshin/plugin/ocUnit.cpp` | `attr(unusedName, attrId)` | `x`, `y`, `z` *(R/W fixed)*; `bdid` *(R/O int)* | `isValid`, `setGround`, `dispOn`, `dispOff`, `isSetDir`, `setSize(r, h)`, `setBox(x, y, z, angle)`, `inside([tgt])`, `insideNormal([tgt])` |

> **Trap (`isValid`)**: `isValid()` on `unit`, `obj`, `point`, `effect`, and `attr` is a stub that returns **no value** (`ocUnit.cpp`). Calling it in a context that expects a return value raises a VM exception.

#### Complete `unit` OC Selectors (47)
- **Lifecycle / Visibility (6)**: `isValid()`, `setGround()`, `dispOn([flag])`, `dispOff([flag])`, `forceDispOff([useDisappear])`, `dispShadow(enable)`
- **Appearance / Physics (7)**: `dispWeapon(enable)`, `setPcNpcWeapon()`, `setPcNpcWeapon2()`, `setColi(enable)`, `setEye(target)`, `setGravity(enable)`, `setDyRstOff(enable)`
- **Movement & Patrol (13)**: `moveMode(idx)` *(`0`=STAND, `1`=WALK_AND_STAND, `2`=POINTS, `3`=WALK, `4`=LOOP_MOTION, `5`=CORP_MOTION)*, `getMoveMode()`, `isSetDir()`, `setModeChange(enable)`, `walkR(r)`, `walkIdleTime(sec)`, `initWalk(x, y, z)`, `movePoint(modeA, modeB, coords, [angle])`, `isMoveEnd()`, `waitMoveEnd()` *(blocking)*, `moveTo(frames, x, y, z, [angle, flag])`, `loopMotion(id)`, `corpMotion(main, alt1, alt2)`
- **Actions & Orientation (4)**: `setAct(id, [speed])`, `setActSpd(speed)`, `lookAt([tgt, snap, rotate])`, `turn(angleDeg)`
- **Dialogue & Events (8)**: `isTalk()`, `onEvent()`, `onEventAutoTalk()`, `winTalk(text)`, `holdTalk([hold])`, `winAutoTalk(text)`, `winTalkSelect()`, `winTalkToSimpleEve(text)`
- **Targeting & Type Queries (6)**: `getTargetOC()`, `getTargetID()`, `isPC()`, `isNPC()`, `isENE()`, `isPT()`
- **Battle / Status Effects (3)**: `invin([enable])`, `setBtlState(statusId, [time, val, val2, interval])`, `clearBtlState(statusId)`
