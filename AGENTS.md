# Agent Guidelines

## Guidelines

- **Keep vanilla behavior intact behind toggles**: Build new features and improvements behind a toggle whenever possible, so players who want to experience the vanilla game can do so.
- **Fix clearly wrong identifiers**: If you come across a variable, function, or class name that is clearly wrong or misleading, rename it to something accurate.
- **Cross-model review before committing**: Before committing new work, run a council review with two agents from a different model family than the implementation agents (e.g. `deepseek` and `neon` when implemented by Claude) and fix confirmed issues before committing.
- **Look at the running game**: `tests/scenarios/README.md` explains how to steer the game, take screenshots and record videos from a script or an agent. Before you start or control the game, read the skill `.agents/skills/control-game/SKILL.md`: it has the steps, the usual mistakes, and what to avoid on the user's computer.
- **Write tests that check something**: Before you write or fix a test, read the skill `.agents/skills/write-tests/SKILL.md`: which kind of test to choose, how to make it check its own result, and how to prove that it notices the bug. Add a test for every bug you fix, where one is possible.
- **Run the tests of what you changed, and all of them before a release**: While you work, run the unit tests and `run_tests.py` with the `--tag`s of what you changed and `--tag smoke`. Run everything before a versioned release, and after changes that no single tag covers: the harness, `src/monado/test_rpc`, Aurora, loading or saving, or how a mission starts and ends. If you change one of the last three or add state that outlives a mission, `--suite reset` has to pass too: all other tests depend on it.
- **Measure what takes time**: `compare_timings` tells what a setting costs on the GPU and the CPU, and the setting `timing_overlay` shows it in the game. See "Measuring what takes time" in `tests/scenarios/README.md`, also for how new effects get a name there.
- **Check the Mac build of a release**: A release (a `v*` tag) is published once Linux, Windows and Android have built, even when the macOS job in `.github/workflows/build.yml` fails or gets no runner. When the user asks for a versioned release, wait for that run to end. If there is no release, tell the user which job failed. If the release has no `ReplicaMonado-<tag>-macos-arm64.tar.gz`:
  1. Build it on this Mac from a clean checkout of the tag with its submodules, following the steps of the `macos` job with all its options, and `-DMONADO_VERSION=<tag without v>`.
  2. If it builds and the tests pass, rename the archive to `ReplicaMonado-<tag>-macos-arm64.tar.gz` and add it with `gh release upload <tag> <file>`. If not, upload nothing.
  3. Tell the user what you did, and why GitHub's build failed.
