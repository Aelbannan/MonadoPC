---
name: control-game
description: Start and steer Replica Monado from a script - load a save, jump to a map, set the time of day, press buttons, take screenshots, record videos, and compare a setting off and on. Use whenever a change has to be seen in the running game, for before and after pictures, for reproducing a bug in the game, or for measuring its speed.
---

# Controlling the game

`tests/scenarios/live.py` keeps one game open and runs Python in it, so a new try takes seconds. Details of every
command: `tests/scenarios/README.md`. Run everything from the root of the repository or worktree.

## Before you start

- **Binary:** `cmake --preset macos-arm64-relwithdebinfo` once, then
  `cmake --build build/macos-arm64-relwithdebinfo --target ReplicaMonado -j 6`. Use the build of *your* worktree.
- **Disc and save:** git ignores both, so a worktree has neither. They are in the main checkout, which is the first
  line of `git worktree list`: `orig/us/*.rvz` and `saves/nand`. If they are not there, ask the user.
- **Python** needs numpy and Pillow for `compare`.

## Steps

```sh
MAIN=$(git worktree list --porcelain | sed -n '1s/^worktree //p')
python3 tests/scenarios/live.py start --binary build/macos-arm64-relwithdebinfo/ReplicaMonado \
    --disc "$(ls "$MAIN"/orig/us/*.rvz | head -1)" --save "$MAIN/saves/nand" --name <your-task>

python3 tests/scenarios/live.py run --name <your-task> <<'END'
game.jump(3, 1, [335, 45, 91], yaw=261)          # map, area, place; waits until the party stands there
game.set_clock(17)                               # 5 in the afternoon
game.step(60)                                    # the light follows
game.screenshot("/tmp/evening.png")
print(game.state()["game"]["members"][0]["position"])
END

python3 tests/scenarios/live.py stop --name <your-task>
```

**Look at the first screenshot before you go on**, and always stop the game at the end.

| To do | Code |
| --- | --- |
| Walk, turn the camera, press a button | `game.step(60, lstick=[0, 1])`, `game.step(30, rstick=[0.5, 0])`, `game.step(2, buttons=["a"])` (2 frames are one press) |
| Player 2 (with `--config second_player=gamepads`) | `game.step(60, player2={"lstick": [0, 1]})`, `game.place_member(1, [-236, 1, 80])` |
| Items, money, windows | `game.give(item=2101, count=3)`, `game.skip_tutorials()`, `game.open_window("quest", entry=1)`; see `talks`, `windows`, `items` in the state |
| Change a setting | `game.set_config({"scenery_lamps": "true"})`; the values are strings |
| Wait for something | `game.wait_until({"game.busy": ""}, timeout_frames=1500)` |
| Levels, flags | `game.give(exp=500)`, `game.give(hp_gem=40)`, `game.set_flag(0x312C + 1, 1)` for an achievement; see `level`, `reserve_exp`, `max_hp` of the members |
| Choose the party | `game.set_party([1, 3, 4])`, then wait until `game.busy` is empty |
| Play a cutscene | `game.play_cutscene("07160100")` |
| Record a video | `game.start_recording("/tmp/a.mp4", height=720)`, `game.step(120)`, `game.stop_recording()` (Mac only) |
| See what takes time | `game.measure(120)`: milliseconds for each picture, of the parts of the CPU's and the GPU's work |
| Compare a setting | `print(compare(game, {"soft_highlights": "false"}, {"soft_highlights": "true"}, "/tmp/pictures", "noon"))` |
| See what a setting costs | `print(compare_timings(game, {"better_water": "false"}, {"better_water": "true"}))`: a table for the CPU and the GPU |

The maps are the ids in `include/monado/maps.hpp` without the last two digits: 101 is map 1, 1301 is map 13.

## Usual mistakes

- **A place over a gap kills the party**, and the game goes back to another map. Only jump to places that are known to
  be solid: those of the game's landmarks (`jump_posX/Y/Z`, `jump_rotY` in the table `landmarklist`), or positions
  that the state gave you. Check the position after the jump.
- **Repeating a jump that failed.** Its error says what it waited for. Take a screenshot and look at `game.busy`.
- **Measuring nonsense.** A black screen has no difference either. Check the picture before the numbers, and take the
  same picture twice to see how much moves by itself; `compare` does that.
- **`async_shaders` set to `true`** leaves walls and barrels out of the picture until their shaders are ready.
  Keep it at `false`, the default here.
- **Without a save** there is no way into the field: New Game leads into the opening. `start --save` loads the newest save.
- **Judging motion from one picture.** Record a video, or take a series, for grass, water and fades.

## Be careful with the computer

- Only windows, never `fullscreen`: it takes over the user's screen.
- Never repeat graphics calls many times in a frame to measure them. That can hang the computer.
- Measure speed with `compare_timings`, which takes turns between off and on, and with one game at a time. Say how busy
  the computer was. `tests/scenarios/README.md` explains the table. A time
  that is the same everywhere, like 8.33 ms, is a limit of the screen and hides what the setting costs.
- Never commit screenshots, saves or disc images. The repository is public.
