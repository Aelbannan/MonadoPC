# Scenarios

A scenario plays a piece of the real game by itself, then checks the game's state and its picture.
Scenarios need a disc image, unlike the unit tests in `tests/unit`.

```sh
python3 tests/scenarios/run_scenarios.py \
    --binary build/macos-arm64-relwithdebinfo/ReplicaMonado --disc game.rvz \
    --goldens ../MonadoPC-test-data/goldens/macos-metal
```

- Without file names it runs every `*.json` in this directory. `--check` only validates them.
- It needs Python 3.9, and numpy and Pillow (`pip install numpy Pillow`) to compare pictures.
- The binary has to be built with `MONADO_HAS_TEST_RPC=1`.
- Each run has its own settings file and an empty save directory. Your own ones are not touched.
- The game runs as fast as it can. `--realtime` gives it the speed of the Wii. Without it the window only shows about four
  pictures a second, because waiting for the screen would take most of the time. All pictures are drawn, and screenshots
  and videos have them.
- Logs, screenshots and pictures of the differences go to `build/scenario_output/<scenario>/` (`--output`),
  which git ignores.
- Exit code: 0 if all passed, 1 if one failed, 2 for wrong usage or a broken scenario file.

**Never commit screenshots, saves or disc images to this repository.** It is public, and they contain
the game's copyrighted material. They belong in the private `MonadoPC-test-data`.

## Writing a scenario

```json
{
  "name": "smoke_title",
  "description": "Boots to the title screen.",
  "steps": [
    {"wait_until": {"game.title_menu": true}, "timeout_frames": 7200},
    {"step": 8, "buttons": ["a"], "lstick": [0, 1]},
    {"assert": {"black": false, "copy_count": {"ge": 300}}},
    {"screenshot": "title", "golden": true, "min_ssim": 0.95, "region": [0.44, 0.54, 0.55, 0.86]}
  ]
}
```

| Step | Meaning |
| --- | --- |
| `step` | Lets that many frames pass. `buttons`, `lstick` and `rstick` are held meanwhile. `player2` has those of the second player, e.g. `{"lstick": [0, 1]}`. See below. |
| `wait_until` | Lets frames pass until all conditions hold. Fails after `timeout_frames` (3600). |
| `jump` | Goes to that map, its `area` and the `position` `[x, y, z]` there, facing `yaw` degrees. With `story_progress` it is that step of the story there. Waits until no event, talk, battle or menu is in the way, and until the party stands on the new map. Fails after `timeout_frames` (3600). |
| `assert` | Fails unless all conditions hold now. |
| `screenshot` | Saves the game's next picture. With `"golden": true` it is compared with `<goldens>/<scenario>/<screenshot>.png`. `min_ssim` is 0.95 by default. `region` is the part to compare, `[left, top, right, bottom]` from 0 to 1. |
| `set_party` | Replaces the party, e.g. `[1, 3, 4]`. See below. |
| `set_story_progress` | Moves the story to that step, from 0 to 999. |
| `set_flag` | Gives the flag of the game with that number (`enum GameFlag` in `CfGameFlag.hpp`) the `value`, as the game does, e.g. `12589` and `1` for an achievement. |
| `set_clock` | Changes the time of day to `[hour, minute]`, e.g. `[17, 30]`. The light follows within about 60 frames. |
| `play_cutscene` | Plays the cutscene of that name, e.g. `"07160100"`. See below. |
| `open_tutorial` | Opens the pages of the tutorial with that number, e.g. `17`. |
| `place_member` | Puts a member of the party (0 is the leader, 1 the second player) at `position` on the same map, also while somebody else talks. |
| `set_hp` | Gives all living `enemies` on the map, or everybody of the `party`, `value` HP, at most their maximum. With 0 they die in the usual way. |
| `give` | `{"item": 2101, "count": 3}`, `{"money": 1000}`, `{"exp": 500}` to everybody in the party as after a fight, `{"hp_gem": 40}`, a gem with 40% more HP that the leader wears, `{"weapon_gem": 206, "value": 50, "slot": 0}`, a rank-6 weapon gem slotted on the leader's weapon (slot 0..2), or `{"quest": 1}`, which accepts it, and with `"finished": true` ends it. A crystal comes with a skill, so that two make a gem. `{"arts_points": 100, "skill_points": 5}` is what everybody on the field then has; with the second they also have all skills of their first three trees and all places for links. |
| `skip_tutorials` | `true`: no tutorial comes up by itself any more. |
| `open_window` | Opens a window as a script or a talk would, also during a talk. See below. |
| `set_config` | Changes settings while the game runs, e.g. `{"detailed_faces": "true"}`. |
| `record_start` | Starts a video with that name, which goes to the screenshots. `height`, `quality` (`normal` or `high`) and `sound` are optional. See below. |
| `record_stop` | `true` completes it. |

Every step can have a `comment`. A scenario can also have:

- `config`: settings as in `monado.ini`, e.g. `{"controller": "nunchuk"}`
- `save`: a directory below `--saves` that is copied and used as the save directory
- `timeout_seconds`: how long a single step may take in real time (300)

`config` also takes `profile`, which is no setting: `vanilla` (default) or `enhanced` puts all saves of the directory into
one profile with that mode, `profile-1`. With `player` the game does what it does for a player: it sorts the saves into
profiles, or asks for one. `game.profile` has the name and mode of the current one, and `Session.profile_dir` its files.

A condition is a value, or an object with `eq`, `ne`, `lt`, `le`, `gt`, `ge`. Its name is a field of the
state, with dots for nested ones.

Advice:

- **Wait for a state instead of counting frames.** Loading takes equally many frames in each run (see "Steady frames"),
  but any change to the game can change that number. Count only for animations that follow a state.
- **Hold a button for 2 frames.** The game reads the buttons every second frame, so that is exactly one press, however
  fast or busy the computer is: what a step holds goes to the game with its frames and not in real time. A single frame
  counts as well, but can count one read later. Between two presses of the same button leave at least 2 frames without
  it, and 4 after a press of a single frame. Hold it for longer only
  where the game wants that. With `player2` in the same step both players press in the same frame.
- **With `--realtime` loading and sound take real time,** so two runs can differ: a fight waits for some of the voices.
- **Compare a region that stands still.** On the title screen two good runs have an SSIM of only 0.90
  over the whole picture, because the grass sways, and a missing sword still has 0.97. With the
  sword's region it is 0.98 against 0.55.

### Characters and cutscenes

```json
{"wait_until": {"game.busy": ""}},
{"set_party": [1, 3, 4], "comment": "Shulk leads, with Fiora and Dunban"},
{"wait_until": {"game.busy": ""}},
{"play_cutscene": "07160100"},
{"wait_until": {"game.cutscene": "07160100", "game.cutscene_frame": {"ge": 200}}},
{"screenshot": "melia"}
```

The first three members are on the field, and the first one leads. The characters are 1 Shulk, 2 Reyn,
3 Fiora, 4 Dunban, 5 Sharla, 6 Riki, 7 Melia and 8 Fiora as a Mechon. Those who join get their usual
equipment. **The game has Fiora (3) only before step 42 of the story, and the Mechon (8) only from there
on**; the wrong one would crash it. So for the Mechon, first take 3 out of the party, then use
`set_story_progress`.

The names of the cutscenes are in `sCTaskREventNameSuffixes` in `src/kyoshin/cf/CTaskREvent.cpp`. The game
goes to the map of the cutscene by itself, and stays there afterwards. `game.cutscene` is empty until the
cutscene has loaded. A cutscene with speech runs at the speed of its sound, also in a game that runs as
fast as it can, and can skip frames to keep up: compare frames with `ge`, not with a number alone.
In the split screen `play_cutscene` also works while a player has a menu open in their half.

`set_story_progress` changes the step at once, and the scripts of the area run on, which can crash the game or show the
people of the old step. Where that matters use `story_progress` of `jump`, also to the same place. At some steps a
cutscene is waiting there, and `jump` fails with "waiting for an event".

`game.people` lists those around the players who can be talked to, with `row` (in `FLD_npclist`), `position` and
`service`: `"shop"`, `"trade"` or empty. The shopkeeper of Colony 9:

```json
{"jump": 1, "area": 1, "position": [-240, 1, 80], "story_progress": 6}
```

These commands need a party that stands in the field. While `game.busy` has a text, which says why, they
fail with that text and change nothing. They do not make the rest of the game fit: enemies, people and the
state of quests stay as they were.

The second player needs the setting `"second_player": "gamepads"`. The first `step` with `player2` plugs in their
controller, `{"connected": false}` pulls it out. `game.members` has the party from the leader on, with `id`,
`position`, `target`, `target_position` (empty without a target), `hp`, `hp_ratio`, `action`, `in_battle` and
`equipment`, the rows in ITM_itemlist of what they wear from the head to the feet and of the weapon, 0 for nothing. They
also have `arts_cursor` (of a player whose arts are shown: the slot, 4 is the middle one, and what that does: 0 begins
the battle, 1 ends it, 2 lures, 3 is the chain attack, 4 the talent art), `level`, `exp` since that level, `max_hp`, `strength`, `skill_points` (affinity coins) and `reserve_exp`
(Expert Mode). `game.nearest_enemy` and `game.nearest_npc`
are the positions of the enemy and of the person next to the leader. `game.cameras` has three numbers for the
place of the camera and three for what it looks at, and with a second player six more for theirs. `game.nearest_enemy_row`
is the row of that enemy in `BTL_enelist`, 0 without one.

### Talks, trades and windows

`game.talks` lists who talks, shops or trades: `player` (0 is the leader) and `waiting`, which is true while something
else has the whole screen. `game.windows` has what a player has to answer or close: `name` and `player`, or -1 if it
belongs to nobody in particular. The names are `talk`, `question`, `message`, `shop`, `shop_buy`, `shop_sell`,
`trade`, `quest`, `items`, `party_notice`, `tutorial`, `main_menu`, `quest_log`, `collectopaedia`, `heart_to_hearts`,
`achievements`, `tutorial_list`, `item_list`, `arts`, `skills`, `map`, `affinity_chart`, `crafting`, `save`, `options`,
`skip_time`, `enhancements`, `expert_mode`, `bestiary`, `time_attack`, `quick_map` (Minus) and `other`.
The third entry, `cursor`, tells where the cursor is in the main menu, on the party page and on Enhancements, and is empty in all other windows
and while a button would be lost because the page still opens, closes or loads:

- main menu: `map`, `items`, `arts`, `party`, `records`, `other` or `system`, with `/` and the number of the entry in an open column
- party page: `members`; on Change Equipment `equipment/` or `appearance/` with `weapon`, `head`, `body`, `arms`, `waist` or `legs`
  and `_gem` for a slot (`weapon_gem_1`), then `/` and the number of the item in an open list, or `/tabs`
- Enhancements: `enhancements/`, the name of the setting, `/` and its value as the page shows it, like `enhancements/hud_scale/100%`

Wait for the cursor instead of a number of frames: `get_cursor` and `move_cursor` in `harness.py` do that. A picture is no good
to tell where a cursor is as long as people move behind it.

`game.level_previews` has an entry for each open page of Expert Mode, with what it shows: `player`, `character`, the
`level` chosen there, and the `max_hp` and `strength` that the character would have.
`game.bestiary` has the rows in `BTL_enelist` of all enemies that were beaten in an Enhanced profile. On its page the cursor is
`<map>/<row, 0 while it is locked>/<0, or 1 for the super rare drops>/<1 while its model is shown, or 0>/<number of its drops>`.

`game.time_attack` tells how a challenge goes (only in Enhanced profiles, config `"profile": "enhanced"`): `phase` (empty without one, else `leaving`,
`entering`, `fighting`, `won`, `results`, `defeated`, `asking`, `interrupted` or `returning`), whether the `portal` is there
and `can_use_portal`, the `wave` from 1, the `frames` that the clock has run, and `result`: the seconds, healed HP, chain
attacks, arts in them, vision tags, statuses, chance arts and topples.
`game.voices` has the files of the lines that somebody says at the moment, like `snd/ahx/pc01/pc01_15_01.ahx`: the
character, then the number of the line. They end in real time, however fast the game runs.
`game.battle_hooks` counts how often effects of Enhanced mode (`src/kyoshin/cf/BattleHooks.hpp`) could do something, with or
without one: `hits`, `kills`, `last_killer` (a character), and `ticks`, one a frame for each member in battle.
`game.bdat_rows` has the active row counts (`CBdat::getMaxRow`) of `BTL_skilllist`, `BTL_bufflist`, `BTL_pclist`,
`BTL_enelist`, `BTL_growlist`, and `ITM_itemlist` (`0` while no mission is running or when a table is not loaded).
`game.bdat_hashes` has canonical endian-independent FNV-1a 64-bit hex digests of all numeric cells and column layout
in those same six BDAT tables (empty string while no mission is running or when a table is not loaded).
`game.improved_ai_decisions` counts how many Enhanced-mode Improved Party AI decisions were enqueued since mission start
(`0` in Vanilla profiles).

`game.money` and `game.items` (the number of each material, collectable, crystal and gem; a crafted crystal is 1) tell
what a purchase, a trade or crafting did.

`open_window` knows `quest` and `quest_reward` with the number of the quest as `entry`, `tutorial` with its number,
`party_notice`, `crafting` and `save`. With `player` it opens from the talk that this player has, without it from
nobody's; `crafting` then belongs to whoever has the controls. Only the windows of quests and crafting are listed as
theirs in `game.windows`. A window that has to wait for another
one opens later, so look for it in `game.windows`. `quest_reward` finishes the quest.

### Running all in-game suites and filtering by tag

`run_tests.py` is the unified entry point for all Python in-game suites (`split_screen.py`, `transmog.py`,
`graphics.py`, `procedural_cave.py`, `time_attack.py`, `bestiary.py`, `long_play.py`) and JSON scenarios (`*.json`). Every test can carry multiple tags:

```sh
# List all available tags and test counts (no disc or binary needed)
python3 tests/scenarios/run_tests.py --list-tags

# List tests matching a tag
python3 tests/scenarios/run_tests.py --tag smoke --list

# Run all tests with tag 'smoke'
python3 tests/scenarios/run_tests.py --binary <ReplicaMonado> --disc game.rvz --save <save directory> --tag smoke

# Run tests with multiple tags (any match by default; add --require-all-tags for intersection)
python3 tests/scenarios/run_tests.py --binary <ReplicaMonado> --disc game.rvz --save <save directory> \
    --tag graphics --tag procedural_cave

# Exclude a tag or force a fresh game process per test
python3 tests/scenarios/run_tests.py --binary <ReplicaMonado> --disc game.rvz --save <save directory> \
    --tag split_screen --exclude-tag combat --fresh-session
```

Tests with the same settings share a game, as its start takes several times as long as a reset. Around every test with
`isolated=True` the game is **reset**: the files of the save, the settings and the controllers are put back, the running
mission ends whatever goes on in it, and another one begins from the save, without the menus. `reset.py` checks
that nothing is left of the one before. On any failure or crash, the game is ended immediately
so subsequent tests start clean, and `failure.png`, `failure.json`, and `game.log` are saved under
`build/scenario_output/<suite>/<test>/`. After each test, the harness automatically scans newly logged
lines in `game.log` for fatal/assertion/validation errors, checks `free_memory` arena health, and calls
`game.quit()` at the end of each session to verify clean shutdown.

When the game crashes on Windows, it writes a dump for a debugger and a text file with the stack into `build/crashes`, and the
stack into `game.log`, so that it is also in the message of the failed test. The 10 newest are kept. The names of functions in
the text file stay right when the game is built again; for the dump, keep the `.exe` and `.pdb` of that build. Without the
tests the files are in `%APPDATA%\ReplicaMonado\crashes`. `MONADO_CRASH_DIR` changes the directory.

If a test fails now and then, `--repeat 10` runs it so often with a reset around each run, and tells which runs failed:
every second one points to something that a reset leaves behind. It then belongs into `reset.py`.
If a test only fails after others, or only passes after them, `--shuffle <number>` finds more of these, and
`--fresh-session` starts the game for every test. If a reset leaves something behind, put it back in `reset_session` or
`load_save` and add it to the states in `reset.py`; do not work around it in the test.

**Steady frames.** Tests start the game with `MONADO_STEADY_FRAMES=1`: it waits for a file within the frame, so a load
takes equally many frames however busy the computer is, and the same buttons after a load lead to the same place, the
same enemies and the same random numbers. The threads for sound and streams do their work at the retraces, one after the
other, while the game waits, so a voice lasts equally many frames too. There is no sound to hear then. The game of a
player never waits like that. `set_read_delay` makes the reads in
the background slower, to find a test that depends on fast ones. `same_every_time` and `many_times` in `reset.py` check all this.
So a run of `long_play` with the same seed is the same to its end, and what went wrong late can be repeated. Only the
first load of a game differs from the later ones. If two runs ever differ again, note each call of `MTRand` with its
caller: the first difference leads to the cause.

At most 4 games of tests run on a computer, in all worktrees together. Other runs wait for a place and say so.
`MONADO_GAME_SLOTS` changes the number, for every run that has it, and with it how many games start without
`--jobs`, except in the suites that start only 2. `live.py` and `run_scenarios.py` do not count.
The game of a run that was killed ends by itself (`MONADO_TEST_RPC_QUIT=1`).
A higher number is slower on a Mac: with ten games, loading a save took minutes instead of 10 to 20 seconds, as the system
has compiled shaders ready only for the first few games that run at the same time.

The games of tests compile only the shaders that they draw with (`MONADO_SKIP_SHADER_WARMUP=1`), and skip GPU drawing on
frames without a screenshot, recording, timings capture, or open UI (`MONADO_SKIP_RENDER=1`). Pass `--full-render` (or set
`MONADO_SKIP_RENDER=0`) to render every frame on the GPU. A test with `warmup=True` compiles all shaders at its start, as
the game of a player does. `realtime=True` runs the test at the speed for a player instead of as fast as possible, for what
is about time.

A test that changes what the next one could notice, like items, money, quests or points, needs `isolated=True`. The
others need no reset between them. `fresh=True` is for the few that need a process of their own, and with
`loads_save=False` a test begins at the start of the game, for the title screen. Tests that compare pictures should have
`config={"async_shaders": "false"}`: otherwise a picture can miss what is still being compiled.

Standalone suite scripts (`split_screen.py`, `transmog.py`, `graphics.py`, `procedural_cave.py`, `time_attack.py`) all use
the same shared `harness.py` and accept the same `--tag`, `--exclude-tag`, `--require-all-tags`, `--list`,
`--list-tags`, `--jobs`, and `--fresh-session` flags.

### The split screen

`split_screen.py` plays talks, shops, trades, windows and a fight with two players, and some of it with one:

```sh
python3 tests/scenarios/split_screen.py --binary <ReplicaMonado> --disc game.rvz --save <save directory>
```

It runs as many games at a time as there are places for (4), or fewer with `--jobs`. Names of tests or `--tag`
filters after the options run only those.
Any save works that stands in the field: the tests change the party, the story, the items and the money of their copy.
A test that fails leaves a picture, state dump, and log in `build/scenario_output/split_screen/<test>/`. **Run it
after changes to talks, windows, menus, the controls or fights**, and add a test for every bug that you fix there.

`profiles.py` tests the Profiles page of the title screen, and the save files of the two modes. `game.menu` is `profiles/<id or new>` there, followed by the
action under the cursor: `/use`, `/copy`, `/vanilla` or `/enhanced`.

Appearances, loadouts, Expert Mode and changing the character in a fight need an Enhanced profile: `config={"profile": "enhanced"}`.
The tests of Expert Mode start with `expert_`. With `"quest_exp": "reserve"` the EXP of quests goes into the reserve,
and with `"level_cap": "story_boss"` all that is beyond `game.level_cap`. `game.set_profile_options` changes both. `give` with `exp` raises
levels as a fight does, `open_window` with `quest_reward` fills it then, and so does `set_flag` for an achievement.
For somebody who joins anew, as in New Game+, take them out of the party, clear their bit in `FLAG_JOINED_CHARS` and set
`FLAG_GAME_CLEAR`. HP come back by themselves, 5% about once a second, so compare them right before and after a change.

The tests with the tag `bosses` go to the story bosses, each at their step, and compare the level cap with the level that the
boss has there. `game.get_enemies()` lists the enemies around the party, and `get_enemies(weaken=True)` leaves those that are ready 1 HP, to
win a fight quickly. At a boss the fight begins on arrival, so `jump` fails with "waiting for ..." although the party is there.

### Videos

To look at motion, an animation or a transition, record it. From Python:

```python
game.start_recording("/tmp/jump.mp4", height=720)
game.step(120, lstick=[0, 1])
video = game.stop_recording()["recording"]  # path, seconds, pictures, lost, width, height, bytes
```

The video has the speed of the Wii however fast the game runs, and leaves out the time that you take between
two commands. Meanwhile the window only shows about four pictures a second, because waiting for it would slow the
game down; the video has them all. For pictures of it: `ffmpeg -i /tmp/jump.mp4 -vf "fps=6,scale=480:-1,tile=4x3" strip.png`.

It has no sound, because that always plays in real time. With `"sound": true` the video shows what a player
would see and hear, with every pause, so use `--realtime` (`realtime=True`) and as few commands as possible.
The volume does not matter, and neither does a missing sound device.

A file at the path is replaced. `record_stop` lets a few frames pass, for the last pictures. A video also
ends with the connection. `recording` in the state has the `error` if there was one. So far only the
Mac version can record; the others answer with an error.

### Letting an agent record one

`--record` passes JSON lines from stdin on to a running game and prints its replies. At the end of the
input, or with `quit`, it writes everything that succeeded as a scenario:

```sh
python3 tests/scenarios/run_scenarios.py --binary <ReplicaMonado> --disc game.rvz --record tests/scenarios/new_game.json
{"cmd": "wait_until", "until": {"game.title_menu": true}, "timeout_frames": 7200}
{"cmd": "step", "frames": 8, "buttons": ["a"]}
{"cmd": "screenshot", "path": "/tmp/menu.png"}
{"cmd": "assert", "that": {"game.title_menu": true}}
{"cmd": "quit"}
```

Look at each screenshot before the next step. Afterwards remove the detours, replace long `step`s with
`wait_until`, and add `"golden": true` to the screenshots that matter. From Python, use the class
`Session` in `run_scenarios.py`, which has `export()`.

### Keeping a game open

Starting the game and loading a save takes 10 seconds or more. To try things out, start it once, and use
`game.load_save()` to go back to the save:

```sh
python3 tests/scenarios/live.py start --binary <ReplicaMonado> --disc game.rvz --save <save directory>
python3 tests/scenarios/live.py run <<'END'
game.jump(3, 1, [335, 45, 91], yaw=261)
game.set_clock(17)
game.step(60)
game.screenshot("/tmp/plain.png")
END
python3 tests/scenarios/live.py stop
```

`game` is the `Session` of `run_scenarios.py`. Variables stay for the next `run`, and an error does not end the game.
`--name` gives a second game a name of its own. With `--save` the newest save is loaded, without it the game waits at
the title screen. The save is copied, so yours does not change.

### Comparing a setting off and on

```python
print(compare(game, {"soft_highlights": "false"}, {"soft_highlights": "true"}, "/tmp/pictures", "noon"))
```

`compare` in `live.py` first lets both compile their shaders, takes each picture twice, and leaves out what moves by
itself. Look at the pictures too: a number says nothing about a black screen or a missing wall. Keep the setting
`async_shaders` at `false`, as it is here by default, or what has no shader yet is missing in the picture.

### Measuring what takes time

```python
print(compare_timings(game, {"better_water": "false"}, {"better_water": "true"}))  # what a setting costs
print(game.measure(120))                                                           # what takes time now
```

All times are milliseconds for each picture of the game. `game.measure(frames)` returns:

| Key | Meaning |
| --- | --- |
| `pictures`, `picture_ms` | How many pictures the game made, and the time from one to the next, with all waiting |
| `gpu_ms`, `gpu` | The GPU's total, and its render passes. `has_gpu` is false if the graphics card cannot be timed |
| `cpu` | The parts of the main thread's work. They add up to `picture_ms`, with the rows that begin with "Waiting" |
| `render_thread_ms` | The CPU's work to pass the pictures on to the GPU, at the same time as the main thread |
| `draw_buffers` | No time: how full the fullest buffer for vertices and such was in the largest picture, 0 to 1. Almost the same in every run |

- `compare_timings` takes turns between both settings. `change` is the median of the rounds, and `+-` how much it varies by
  itself: a change that is not clearly larger says nothing. More `rounds` help.
  Both sides have to name the same settings, or the game would keep the value of the other side.
- `EFB: A + B` is a pass that draws to the picture itself, with these effects in it. They cannot be told apart. With one of
  them off the pass has another name, so look at `GPU total` too.
- A pass counts from the end of the one before it, because GPUs work on several at once.
- Run one game at a time. Other games on the same computer make all times longer. A GPU with little to do slows its clock
  down, which has the same effect.

The setting `timing_overlay` ("Timing Overlay") shows the same list in the game. Screenshots of a scenario leave it out.

New code shows up by itself if it draws with `register_draw_type`. Otherwise give it a name: `gfx::name_pass` after
`gfx::create_pass`, `gfx::time_pass` for the `timestampWrites` of a pass in an encoder task (`drawStep` does it), and a
`monado::timings::Scope` for work of the CPU's main thread. See `include/monado/timings.hpp`.

### Goldens

`--update-goldens` writes the pictures to `--goldens` instead of comparing them. Look at them before you
commit them to `MonadoPC-test-data`. Graphics drivers differ, and so does the size of the window in
pixels, so every platform has a directory of its own. For CI's, run this on Linux with
`mesa-vulkan-drivers` and `xvfb`:

```sh
VK_DRIVER_FILES=$(echo /usr/share/vulkan/icd.d/lvp_icd*.json) SDL_VIDEO_DRIVER=x11 \
    xvfb-run -a -s "-screen 0 1280x720x24" python3 tests/scenarios/run_scenarios.py \
    --binary build/linux-x64-relwithdebinfo/ReplicaMonado --disc game.rvz \
    --goldens ../MonadoPC-test-data/goldens/linux-lavapipe --update-goldens
```

## The protocol

`ReplicaMonado --test-rpc <port>`, or `MONADO_TEST_RPC=<port>`, listens on `127.0.0.1` only. Without it nothing
is opened. With port 0 the system chooses one, and the game prints
`[test_rpc] listening on 127.0.0.1:<port>`.

Requests and replies are JSON objects, one per line. While a client is connected **the game stands
still**, and only commands advance it. It runs on by itself once the client is gone. There is no
password: every program on the computer can connect, and screenshots go to any path. So only use it for
tests.

| Request | Reply comes |
| --- | --- |
| `{"cmd": "state"}` | at once |
| `{"cmd": "step", "frames": 8, "buttons": ["a"], "lstick": [0, 1], "rstick": [0, 0]}` | after these frames |
| `{"cmd": "wait_until", "until": {"game.map": 1}, "timeout_frames": 3600}` | when it holds, or with an error |
| `{"cmd": "jump", "map": 4, "area": 1, "position": [0, 10, 0], "yaw": 90, "timeout_frames": 3600}` | when the party stands there, or with an error that says what it waited for |
| `{"cmd": "screenshot", "path": "/tmp/out.png", "timeout_frames": 600}` | when the file is written |
| `{"cmd": "set_party", "members": [1, 3, 4]}` | at once; wait until `game.busy` is empty |
| `{"cmd": "set_gambits", "char": 1, "slot": 1, "rules": [[1, 13, 65], [1, 15, 26, 25]]}` (or `"reset": true`, `"state": "{...}"`, `"preset": 5`) | at once |
| `{"cmd": "set_story_progress", "value": 42}` | at once |
| `{"cmd": "set_flag", "flag": 12589, "value": 1}` | at once |
| `{"cmd": "set_clock", "hour": 17, "minute": 30}` | at once; `minute` can be left out |
| `{"cmd": "play_cutscene", "name": "07160100"}` | at once; wait until `game.cutscene` is that name |
| `{"cmd": "open_tutorial", "tutorial": 17}` | at once; the pages take about a second to appear |
| `{"cmd": "place_member", "member": 1, "position": [0, 10, 0]}` | at once |
| `{"cmd": "set_hp", "of": "enemies", "value": 0}`, or of the `party` | at once |
| `{"cmd": "set_status", "status": 18, "seconds": 30}`: a `cf::BattleStatus` from the leader for the enemy that they aim at. With `"value"` and `"interval"` in seconds, one that does something again and again, like bleed; `"giver"` is another place in the party (0 to 2), and `"target": "leader"` gives it to the leader instead. `game.chance_arts` has the slots of the palette, 0 to 7, with a "!", `game.palette_arts` the arts in them, `game.vision_shown` whether the battle shows a vision now, and `game.vision` the foreseen art that the leader can still change (talent art, physical, level, does damage, its target has Monado Armour), or nothing. `game.status_icons` is what the displays show: the `mark` at the bar of the target (`break`, `topple`, `daze`, `sleep`, `crushed`) with the part of its ring that is left (`mark_ring`), that of the `ring` for Unstoppable, the ids of all icons of the target and the leader, and the part that is left of the leader's aura or stance (`leader_held`, 0 without a time limit). `game.nameplate` reports whether `top_enemy_nameplate` is `enabled` and, per half in `halves`, whether the top nameplate is `shown`, the last drawn `target_id`, and whether it `drew_mark` | at once |
| `{"cmd": "learn_arts", "arts": [2, 3]}` (rows of `pc_arts`; also `"level": 10`), `{"cmd": "equip_weapon", "type": 0}` (a `wpn_type`; 0 is Shulk's Monado; with `"damage": 200` the strongest one that does not do more), both for the leader | at once |
| `{"cmd": "party_arts"}`: all rows of `pc_arts`, with the columns that say what they do | at once |
| `{"cmd": "foresee_all", "value": true}`: every enemy art starts a vision, until the battle ends | at once |
| `{"cmd": "change_vision", "talent_art": true, "physical": false}`: what kind of art is foreseen, while there is a vision; ether if not physical | at once |
| `{"cmd": "fill_talent_gauge"}`, of everybody in the party | at once |
| `{"cmd": "set_party_gauge", "value": 300}` | at once. `game.chain` in the state has the chain attack: `running`, `selecting`, `ready` (how many would take part now), `member` (whose turn it is, from 0), `links`, `multiplier`, `damage`, `counter` (the text that the screen shows for the links), `prompts`, `prompt_state` (3: the button can be pressed), `prompt_frame`; in Enhanced profiles also the list on the screen: `chance` of the next roll (-1: none), `bonuses` (what raises it), `gains` (for the gauge), and `saved` |
| `{"cmd": "set_chain_roll", "success": true}` | at once; all rolls of the running chain attack succeed or fail, until it ends; only in Enhanced profiles |
| `{"cmd": "start_enemy_chain"}`: by the enemy that the leader aims at and its group, of which two have to be in the battle | at once, or an error when it cannot chain now |
| `{"cmd": "give", "item": 2101, "count": 3}` or `{"cmd": "give", "money": 1000}` or `{"cmd": "give", "quest": 1}` or `{"cmd": "give", "arts_points": 100}` or `{"cmd": "give", "exp": 500}` or `{"cmd": "give", "hp_gem": 40}` or `{"cmd": "give", "weapon_gem": 206, "value": 50, "slot": 0}` | at once |
| `{"cmd": "skip_tutorials"}` | at once |
| `{"cmd": "enemies", "weaken": false}` | at once, with `enemies`: the living ones around the party with `row` (of BTL_enelist), `level`, `hp`, `group` (those of one can chain; 0 without one), `ready` and `position`. `weaken` leaves the ready ones 1 HP, but not during a scene of a fight, so repeat it |
| `{"cmd": "open_window", "window": "quest", "entry": 1, "player": 1}` | at once; wait until it is in `game.windows` |
| `{"cmd": "set_config", "key": "detailed_faces", "value": "true"}` | at once |
| `{"cmd": "timings_start"}` | at once |
| `{"cmd": "timings_stop"}` | at once, with `timings`: how long the CPU and the GPU worked on each part of a picture |
| `{"cmd": "record_start", "path": "/tmp/out.mp4", "height": 720, "quality": "high", "sound": false}` | when the file is open; all but `path` can be left out |
| `{"cmd": "record_stop"}` | when the file is complete, or with an error |
| `{"cmd": "load_save", "slot": 1, "timeout_frames": 20000}` | when the party can walk, or with an error. Without a slot the newest save. From the title screen or out of a running game, whatever goes on there. The random numbers begin anew |
| `{"cmd": "reset_session"}` | when no save file is being read or written; the settings and controllers are as when the client connected. `Session.reset` does this, the files and `load_save` |
| `{"cmd": "type", "key": "F1"}`, `{"cmd": "type", "text": "abc"}` | at once; the window gets it from the keyboard with the next frame, e.g. for the F1 menu. The names of the keys are those of SDL. The menu is drawn much less often than the game: wait until `ui_frames` in the state is 5 higher before the next one |
| `{"cmd": "open_profile", "directory": "/tmp/nand", "mode": "vanilla"}` | at once; after `reset_session`: all saves of that directory are in one profile then, see `profile` above |
| `{"cmd": "set_read_delay", "ms": 20}` | at once; every read that the game does in the background, like maps, characters and menus, takes that much longer, up to 1000 ms. `reset_session` ends it. `delayed_reads` in the state counts them |
| `{"cmd": "dump_save", "path": "/tmp/directory"}` | at once; writes what a save would have in it now (also that of an Enhanced profile, whatever the mode is), the settings, and what a fight leaves in the characters (`battle`, as text), one file for each part, to compare |
| `{"cmd": "quit"}` | at once; then the game ends with exit code 0 |

Buttons: `a b x y plus minus home l r zl zr up down left right`. Sticks are `[x, y]` from -1 to 1, with y up.
Input adds to that of real controllers. A screenshot is the game's own picture, without the settings
window and without the black of `"black": true`. Relative paths are relative to the game's working
directory.

```json
{"ok": true, "frame": 1908, "copy_count": 1650, "delayed_reads": 0, "black": false, "ui_open": false, "draw_buffers": 0.1, "window": [1280, 720],
 "game": {"running": true, "boot_frames": 630, "title_menu": true, "menu": "title", "mission_running": false,
          "map": 0, "map_area": 0, "mission": "", "busy": "no mission is running", "story_progress": 0, "clock": [],
          "party": [], "cutscene": "", "cutscene_frame": 0, "cutscene_step": 0, "cutscene_step_frame": 0,
          "black": 1.0, "fast_loading": false,
          "field_map": 0, "field_area": 0, "enemies": 0,
          "enemies_ready": 0, "npcs_ready": 0, "in_battle": false,
          "members": [], "cameras": [], "river_currents": [], "nearest_enemy": [], "nearest_npc": [],
          "people": [], "talks": [], "windows": [], "level_previews": [], "voices": [], "money": 0, "items": {},
          "free_memory": [0, 0, 0, 0, 0, 0, 0], "stray_effect_files": 0},
 "recording": {"state": "idle", "path": "", "error": "", "width": 0, "height": 0, "seconds": 0, "pictures": 0,
               "lost": 0, "bytes": 0}}
```

If `ok` is false there is an `error`. An `id` in the request comes back in the reply. `map`, `map_area` and
`mission` are only set while `mission_running` is true. `menu` is what waits for a button on the way to a saved game,
see `test_rpc.hpp`; `title_menu` is already true while the title screen loads. `cutscene_step` is the shot, counted from 0, and
`cutscene_step_frame` the frame of it.
`black` tells how much of the scene is faded out, and `fast_loading` whether the setting of that name speeds this frame up. To add a field, extend `GameState` in
`src/monado/test_rpc/test_rpc.hpp`, `getState` in `test_rpc.cpp` and `getState` in `game_commands.cpp`.

## Setting up CI

`.github/workflows/scenarios.yml` runs on pushes to `main` and by hand, never for pull requests. Without
the secrets it only prints a warning.

1. In Cloudflare, create a **private** R2 bucket. Do not turn on its public URL.
2. Upload the disc image, which is too large for the web page, with the AWS CLI:

   ```sh
   aws s3 cp game.rvz s3://<bucket>/<key>.rvz --endpoint-url https://<account id>.r2.cloudflarestorage.com
   ```

3. Create an R2 API token with **Object Read only** for just this bucket. (The upload needs another one
   that can write; delete it afterwards.)
4. Create the private repository `Aelbannan/MonadoPC-test-data`:

   ```
   goldens/linux-lavapipe/<scenario>/<screenshot>.png   what CI compares with
   goldens/macos-metal/...                              for your own computer
   saves/<name>/                                        a save directory, as MONADO_SAVE_DIR has it
   ```

5. Create a fine-grained personal access token for only that repository, with **Contents: Read-only**.
6. In the settings of ReplicaMonado, under *Secrets and variables > Actions*, add:

   | Secret | Value |
   | --- | --- |
   | `R2_ACCOUNT_ID` | the Cloudflare account ID |
   | `R2_ACCESS_KEY_ID`, `R2_SECRET_ACCESS_KEY` | of the read-only R2 token |
   | `R2_BUCKET` | the name of the bucket |
   | `R2_DISC_KEY` | the name of the disc image in it |
   | `TEST_DATA_TOKEN` | the personal access token |

Until `goldens/linux-lavapipe` exists, CI checks the states but no pictures, and says so in a warning. The
workflow uploads no screenshots, because everybody can download the artifacts of a public repository.
