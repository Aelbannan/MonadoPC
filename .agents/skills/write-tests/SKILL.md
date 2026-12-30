---
name: write-tests
description: Write or fix automated tests for Replica Monado - choose between a unit test, a scenario and a split-screen test, make the test check its own result, and prove that it notices the bug. Use whenever a bug is fixed, a feature needs a test, a test fails, or tests are asked for.
---

# Writing tests

A test is only done when it **checks the result itself** and has been **seen to fail** without the fix.

## Choose the kind

| What it is about | Kind | Where |
| --- | --- | --- |
| Calculations, parsing, settings, file formats: works without the game | Unit test | `tests/unit`, in C++ |
| A fixed series of steps in the real game, or a picture that has to stay the same | Scenario | `tests/scenarios/*.json` |
| Crashes, leaks and stuck players that nobody has thought of | Long play | `tests/scenarios/long_play.py`, random but repeatable with `--seed` |
| Gameplay, UI, rendering toggles, dungeons, or two-player flows in the real game | Python suite | `tests/scenarios/*.py` (via `harness.py` & `run_tests.py`) |

Take the first kind that can show the bug. Unit tests take seconds and run on GitHub for Linux, Windows and macOS.
Everything with the real game needs a disc image. GitHub runs `*.json` scenarios and the `smoke` tag of Python suites on
`main` (and any chosen tag via `workflow_dispatch`) when the secrets are set up. Run the full suite or relevant `--tag`
locally with `python3 tests/scenarios/run_tests.py --binary ... --disc ... --save ... --tag <tag>`. Every test can
have multiple tags (e.g. `tags=("smoke", "vanilla")`).

## Unit test

1. Add it to a file in `tests/unit`, or make a new one with `test_support.hpp` and register it in
   `tests/CMakeLists.txt` with `monado_add_unit_test(<name> SOURCES ...)`. List only the sources that it looks at.
2. If the code cannot be compiled without the game, move the calculation into a header of its own and test that, like
   `src/kyoshin/cf/BakedShadingMath.hpp`.
   Check with `CHECK(...)`, or `CHECK_NOTE(..., which)` in a loop, not with `assert`, which release builds leave out.
   End `main` with `return test::finish("<name>");`.
3. `cmake --build <build> --target monado_unit_tests && ctest --test-dir <build> --output-on-failure`

## Test in the real game

Read `.agents/skills/control-game/SKILL.md` first: it has the binary, the disc, the save, and what to avoid on the
user's computer. All commands and fields of the state are in `tests/scenarios/README.md`.

1. **Try the steps by hand** in one open game (`tests/scenarios/live.py`). After each step print `game.state()["game"]`,
   and look at a screenshot. Note how many presses it takes and what changes in the state.
2. **Write the test.** Example for `split_screen.py`, where `team` has the helpers of `Players`:

   ```python
   @test("tutorial_over_trade")
   def tutorial_over_trade(team):
       """The press that closes a tutorial must not answer the question below it."""
       team.open_trade(1)
       before = team.items()
       team.game.open_window("tutorial", entry=TUTORIAL)
       team.step(90)
       expect("tutorial" in team.windows(), "there is no tutorial")
       team.press_until(1, "a", lambda: "tutorial" not in team.windows(), "the end of the tutorial")
       expect(team.items() == before, "the button that closed the tutorial has traded an item")
       team.finish_trade(1, before)
       team.expect_free(0, 1)
   ```

   Options in `@test` make variants of it: `who=0`, `players=1` for the game without a second player.
3. **Run it**, then several times and next to others (at most 4 games on the computer). Buttons do not depend on the
   speed of the computer, but loading does. A test that fails now and then has a wait of a fixed length for something
   that loads, or has found a bug.
4. **Prove that it notices the bug**, see below. Then run the tags of what you changed and `smoke`. All tests run before a
   release and after changes to what they share, see `AGENTS.md`.

```sh
MAIN=$(git worktree list --porcelain | sed -n '1s/^worktree //p')
python3 tests/scenarios/split_screen.py --binary build/macos-arm64-relwithdebinfo/ReplicaMonado \
    --disc "$(ls "$MAIN"/orig/us/*.rvz | head -1)" --save "$MAIN/saves/nand" tutorial_over_trade
```

## Buttons and waiting

What a step holds goes to the game with exactly these frames, not in real time. The game reads it every second frame.

- **A press is 2 frames**: `game.step(2, buttons=["a"])`, and always counts once. Never hold a button longer or press it
  again "to be sure": that hides a press that the game has lost, or makes two of one.
- **Say how many presses it takes.** In `split_screen.py` `press_once(who, button, is_done, what)` fails if one was not
  enough, and goes on as soon as it is done. `press_until` is only for a number that is not known, like the pages of a
  talk. `press(who, button, then)` is for a cursor, which the state does not show.
- **Two players at the same moment**: `press_both("a", "a")` presses in the same frame. For one right after the other use
  `press(who, "a", 0)` and then the other one. Try both wherever two players want the same thing.
- **Loading**: `wait_until` / `wait_for` with a state. It takes equally many frames in each run, but not after the next
  change to the game. Sounds take real time, so late in a fight two runs can differ.

## What the harness does (`tests/scenarios/harness.py`)

Use it for every Python suite; do not write your own. New state that outlives a mission, like a `static` in the game,
has to be put back by a reset: add it to the states in `tests/scenarios/reset.py`.

| For | Use |
| --- | --- |
| A check, waiting, a press, open windows, whether somebody can walk | `expect`, `wait_for`, `press(game, "a")`, `windows`, `expect_free` |
| A picture that shows something at all | `assert_not_black`; `team.picture(name)` does it in `split_screen.py` |
| Whether a graphics setting has an effect | `compare_setting_effect` |
| Pictures that are the same in every run | `config={"async_shaders": "false"}`; compare a `region` that stands still |
| Faster runs | `isolated=False`, which needs no reset of the game. Only if the test leaves no items, money, quests, points or party behind |
| A process of its own | `fresh=True`; `loads_save=False` to begin at the title screen. Rarely needed: a reset (`isolated=True`) is as good and much faster |
| Choosing tests | `tags`; `smoke` runs on GitHub, so keep those few and quick |

After every test it looks by itself for errors in the log and for memory that has run out, and that the game quits
cleanly. `--fresh-session` gives every test a game of its own: if a test only passes with it, another one leaves
something behind that the reset does not put back. Fix the reset and add the case to `tests/scenarios/reset.py`.

## Rules for a good check

- **Reaching the end is no result.** Without an `expect` a test only shows that the game did not crash or hang.
- **Check what the player gets:** money, items, positions, who talks, which windows are open. Check at the end that
  everybody can walk again (`expect_free`); that finds what is stuck.
- **Check that the situation is there** before you check that nothing bad happens in it. "Nothing was traded" is also
  true when the trade never opened. So do it once for real afterwards, like `finish_trade` above.
- **Do not depend on the save.** Set up the party, the step of the story, the place, items and money in the test.
- **Wait for a state**, not for a number of frames. Fixed waits are only for animations that the state does not show.
- **Close every window** before the next `jump`: it waits until no window, talk or battle is in the way.
- If the state does not show what you need, add a field or a command to `src/monado/test_rpc` (the README says where).
  A request that makes no sense at that point has to end with an error, never with a crash. Do not make a special build.

## Prove that it notices the bug

Take the fix out, in a copy of the source or as an edit that you put back at once, build, and run the test. It has to
fail, with the message that you expect. If it passes, it checks the wrong thing. Then put the fix back, look at
`git diff` to be sure, build again and see the test pass.

## When a test fails

1. Look at its picture and log first: `build/scenario_output/split_screen/<test>/failure.png`, `game.log` and
   `failure.json`, which has the state and the last requests.
2. Find out whether the game or the test is wrong, and say which. Do not raise a wait, loosen a check or repeat a run
   until it passes without knowing the cause.
3. If you suspect the computer, run the test alone. If you suspect your change, run it on a build without it.
4. Is it unclear what the right behaviour is? See what the game does with a single player, in the same situation: the
   same distance, timing, and companions.

## What to tell the user

Which tests ran, how many passed, whether you saw the new one fail without the fix, and what no test covers: opened by a
test command instead of real play, no real controllers, only one platform.

Never commit screenshots, saves or disc images. The repository is public.
