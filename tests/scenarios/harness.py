"""Shared harness for Replica Monado Python in-game tests.

Provides:
- Multi-tag test registration (`Registry`, `@suite.test(..., tags=[...])`)
- Tag filtering (`--tag`, `--exclude-tag`, `--require-all-tags`, `--list`, `--list-tags`)
- One game for many tests: it is reset to the save between them, and replaced after a crash or a failure
- A limit for the number of games on this computer, for all runs together
- Automatic post-test invariants (log error scanning, arena free-memory health)
- Shared gameplay and image assertion helpers
"""

import argparse
from collections import deque
import concurrent.futures
import contextlib
import dataclasses
from dataclasses import dataclass, field
import json
import math
import os
import random
import re
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Set, Tuple

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from run_scenarios import (  # noqa: E402
    STARTUP_ONLY_CONFIG_KEYS,
    ScenarioFailure,
    Session,
    add_tag_cli_args,
    compare_settings,
    import_image_modules,
    is_name,
    matches_tags,
    parse_session_config,
    parse_tags,
    summarize_tag_sets,
    validate_tags,
)

# Log lines matching any of these patterns during a test fail the test automatically.
LOG_ERROR_PATTERNS = (
    re.compile(r"ASSERTION FAILED", re.IGNORECASE),
    re.compile(r"Validation Error:"),
    re.compile(r"\bFATAL\b"),
    re.compile(r"Segmentation fault"),
    re.compile(r"Abort trap"),
    re.compile(r"AddressSanitizer:"),
    re.compile(r"UndefinedBehaviorSanitizer:"),
    re.compile(r"gave up waiting for (a file|the other threads)"),
)


# On macOS (and when --full-render runs the GPU on every frame), more than 4 concurrent games contend on
# shader caches / GPU memory. With skip-render on non-macOS machines, CPU-only workers scale safely up to 8.
DEFAULT_GAME_SLOTS = 4 if sys.platform == "darwin" else min(max((os.cpu_count() or 4) // 2, 4), 8)


def expect(condition: Any, message: str) -> None:
    if not condition:
        raise ScenarioFailure(message)


@dataclass(frozen=True)
class TestSpec:
    name: str
    suite: str
    runner: Callable[[Session, Path, Path], None]
    tags: frozenset
    config: Dict[str, str] = field(default_factory=dict)
    needs_save: bool = True
    isolated: bool = False  # leaves something behind, and must not see what others left: the game is reset around it
    loads_save: bool = True  # False: the test begins while the game starts, with the save there. For `fresh` ones
    fresh: bool = False  # needs a process of its own
    warmup: bool = False  # and one that compiles all shaders at its start, as for a player
    realtime: bool = False  # at the speed for a player, for what is about time
    timeout: int = 180
    description: str = ""

    @property
    def full_name(self) -> str:
        return f"{self.suite}.{self.name}"

    @property
    def session_key(self) -> Tuple[Any, ...]:
        """Tests with the same session_key can share one long-lived game process (switching config via reset)."""
        startup = tuple(sorted((k, v) for k, v in self.config.items() if k in STARTUP_ONLY_CONFIG_KEYS))
        is_player_profile = self.config.get("profile") == "player"
        return (startup, is_player_profile, self.needs_save, self.realtime)

    @property
    def config_key(self) -> Tuple[Any, ...]:
        """Normalized runtime config + profile; non-isolated tests with the same config_key need no reset between them."""
        ini_config, profile, profile_options = parse_session_config(self.config)
        return (tuple(sorted(ini_config.items())), profile, tuple(sorted(profile_options.items())))


class SuiteRegistry:
    """Collects tests belonging to one suite with optional default tags."""

    def __init__(self, suite: str, default_tags: Sequence[str] = ()):
        if not is_name(suite):
            raise ValueError(f"invalid suite name '{suite}'")
        self.suite = suite
        self.default_tags = validate_tags(default_tags)
        self.tests: Dict[str, TestSpec] = {}

    def register(
        self,
        name: str,
        runner: Callable[[Session, Path, Path], None],
        *,
        tags: Sequence[str] = (),
        config: Optional[Dict[str, str]] = None,
        needs_save: bool = True,
        isolated: bool = False,
        fresh: bool = False,
        warmup: bool = False,
        loads_save: bool = True,
        realtime: bool = False,
        timeout: int = 180,
        description: str = "",
    ) -> TestSpec:
        if not is_name(name):
            raise ValueError(f"invalid test name '{name}'")
        if name in self.tests:
            raise ValueError(f"duplicate test '{name}' in suite '{self.suite}'")
        all_tags = self.default_tags | validate_tags(tags)
        spec = TestSpec(
            name=name,
            suite=self.suite,
            runner=runner,
            tags=all_tags,
            config=dict(config or {}),
            needs_save=needs_save,
            isolated=isolated,
            fresh=fresh or warmup or not loads_save,
            warmup=warmup,
            loads_save=loads_save,
            realtime=realtime,
            timeout=timeout,
            description=description,
        )
        self.tests[name] = spec
        return spec

    def all(self) -> List[TestSpec]:
        return list(self.tests.values())


def filter_tests(
    specs: Sequence[TestSpec],
    *,
    names: Sequence[str] = (),
    suites: Sequence[str] = (),
    include_tags: Iterable[str] = (),
    exclude_tags: Iterable[str] = (),
    require_all_tags: bool = False,
) -> List[TestSpec]:
    """Filters TestSpecs by explicit names, suites, and include/exclude tags."""
    by_name = {spec.name: spec for spec in specs}
    by_full = {spec.full_name: spec for spec in specs}
    known_suites = {spec.suite for spec in specs}

    if suites:
        unknown_suites = sorted(set(suites) - known_suites)
        if unknown_suites:
            raise ValueError(f"unknown suites: {', '.join(unknown_suites)}")
        selected = [spec for spec in specs if spec.suite in suites]
    else:
        selected = list(specs)

    if names:
        chosen = []
        unknown = []
        for requested in names:
            spec = by_full.get(requested) or by_name.get(requested)
            if spec is None:
                unknown.append(requested)
            elif spec not in chosen:
                chosen.append(spec)
        if unknown:
            raise ValueError(f"unknown tests: {', '.join(unknown)}")
        selected = [spec for spec in chosen if not suites or spec.suite in suites]

    return [
        spec for spec in selected
        if matches_tags(spec.tags, include_tags, exclude_tags, require_all_tags)
    ]


def summarize_tags(specs: Sequence[TestSpec]) -> Dict[str, int]:
    return summarize_tag_sets(spec.tags for spec in specs)


# ---------------------------------------------------------------------------
# Invariants & shared helpers
# ---------------------------------------------------------------------------


def check_log_errors(log_text: str, start_offset: int = 0) -> None:
    """Raises ScenarioFailure if newly logged lines contain fatal/assertion/validation errors."""
    chunk = log_text[start_offset:]
    bad_lines = []
    for line in chunk.splitlines():
        if any(pattern.search(line) for pattern in LOG_ERROR_PATTERNS):
            bad_lines.append(line.strip())
            if len(bad_lines) >= 5:
                break
    if bad_lines:
        raise ScenarioFailure("unexpected error(s) in game.log:\n    " + "\n    ".join(bad_lines))


def check_memory_health(
    before: Sequence[int],
    after: Sequence[int],
    min_free_kb: int = 64,
    *,
    same_map: bool = True,
) -> None:
    """Checks that no arena that started healthy collapsed below `min_free_kb`.

    When a test jumped to a different map, only global arenas (MEM1, MEM2, the work heap) are compared
    since scene-root arenas belong to a different scene.
    """
    if not before or not after or len(before) != len(after):
        return
    names = ("MEM1", "MEM2", "scene_models", "scene_P", "scene_S", "scene_A", "work")
    low = []
    for idx in range(len(before)):
        if not same_map and idx < len(names) and names[idx].startswith("scene_"):
            continue
        pre, post = before[idx], after[idx]
        if pre >= min_free_kb and post < min_free_kb:
            label = names[idx] if idx < len(names) else f"arena_{idx}"
            low.append(f"{label}: {pre} KB -> {post} KB")
    if low:
        raise ScenarioFailure("memory arena exhausted: " + ", ".join(low))


def windows(game: Session, player: Optional[int] = None) -> List[str]:
    """Open window names from `game.windows`, optionally filtered to one player (-1 for global)."""
    return [
        w["name"]
        for w in game.state()["game"]["windows"]
        if player in (None, w["player"])
    ]


def wait_for(game: Session, is_done: Callable[[], Any], what: str, frames: int = 900, step_size: int = 10) -> None:
    """Steps in small increments until `is_done()` becomes truthy or `frames` elapse."""
    for _ in range(0, frames, step_size):
        if is_done():
            return
        game.step(step_size)
    if not is_done():
        raise ScenarioFailure(f"{what} did not happen within {frames} frames")


def get_cursor(game: Session, player: int = 0) -> str:
    """Where the cursor of a player is, in the main menu or on the party page. Empty while a button would be lost there."""
    cursors = [w["cursor"] for w in game.state()["game"]["windows"] if w["player"] == player and w["cursor"]]
    return cursors[-1] if cursors else ""


def move_cursor(game: Session, button: str, target: str, frames: int = 900) -> None:
    """One press of the first player, which has to bring the cursor to `target`, however long the menus load."""
    wait_for(game, lambda: get_cursor(game), f"a cursor for the {button} to {target}", frames, step_size=2)
    before = get_cursor(game)
    press(game, button, then=4)  # so that the game sees it released, or the next press is none
    wait_for(game, lambda: get_cursor(game) not in ("", before), f"{button} from {before} to {target}", frames, step_size=2)
    expect(get_cursor(game) == target, f"{button} moved the cursor from {before} to {get_cursor(game)}, not to {target}")


def press(game: Session, button: str, then: int = 40, hold: int = 2) -> None:
    game.step(hold, buttons=[button])
    if then > 0:
        game.step(then)


def expect_free(game: Session, member: int = 0, min_distance: float = 0.2) -> None:
    state = game.state()["game"]
    expect(state["busy"] == "", f"game still busy: {state['busy']}")
    members = state["members"]
    expect(len(members) > member, f"member {member} not on field")
    way = 0.0
    for stick in ([0, 1], [0, -1], [1, 0]):
        before = game.state()["game"]["members"][member]["position"]
        game.step(25, lstick=stick)
        after = game.state()["game"]["members"][member]["position"]
        way = max(way, math.dist(before, after))
    game.step(10)
    expect(way > min_distance, f"member {member} is stuck and only moved {way:.3f}")


def assert_not_black(image_path: Path, min_peak: int = 16) -> None:
    """Fails if a saved screenshot is completely black / unrendered."""
    np, Image = import_image_modules()
    with Image.open(image_path) as image:
        pixels = np.asarray(image.convert("RGB"))
    peak = int(pixels.max())
    expect(peak >= min_peak, f"screenshot {image_path} is black (max pixel {peak} < {min_peak})")


def compare_setting_effect(
    game: Session,
    settings_off: Dict[str, str],
    settings_on: Dict[str, str],
    out_dir: Path,
    name: str,
    *,
    settle: int = 12,
    warm_up: int = 60,
    min_changed_pct: float = 0.05,
) -> Dict[str, float]:
    """Toggles a rendering setting off vs on, masks out self-moving pixels, and verifies a visible effect."""
    np, Image = import_image_modules()
    out_dir = Path(out_dir)
    result, change = compare_settings(
        game,
        settings_off,
        settings_on,
        out_dir,
        name=name,
        settle=settle,
        warm_up=warm_up,
        write_diff=False,
    )
    if result["over_4"] < min_changed_pct:
        Image.fromarray(np.clip(change * 10, 0, 255).astype("uint8")).save(out_dir / f"{name}_diff.png")
        raise ScenarioFailure(
            f"{name}: setting toggle had too little visible effect "
            f"(over_4={result['over_4']}% < {min_changed_pct}%, still={result['still']}%)"
        )
    return result


# ---------------------------------------------------------------------------
# Running the tests
# ---------------------------------------------------------------------------


@dataclass
class TestResult:
    spec: TestSpec
    passed: bool
    seconds: float
    error: Optional[str] = None


def _load_timings(path: Path) -> Dict[str, float]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        if isinstance(data, dict):
            return {str(k): float(v) for k, v in data.items() if isinstance(v, (int, float))}
    except (OSError, ValueError, TypeError):
        pass
    return {}


def _save_timings(path: Path, results: Sequence[TestResult], *, is_repeat: bool = False) -> None:
    if is_repeat:
        return
    updated = _load_timings(path)
    for res in results:
        if res.passed and res.seconds > 0:
            updated[res.spec.full_name] = round(res.seconds, 2)
    with contextlib.suppress(OSError):
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(updated, indent=1, sort_keys=True), encoding="utf-8")
        os.replace(tmp, path)


class TestQueue:
    """The tests that are left, by process group and runtime config. Several workers take from it."""

    def __init__(
        self,
        specs: Sequence[TestSpec],
        reuse_session: bool = True,
        shuffle: Optional[int] = None,
        timings: Optional[Dict[str, float]] = None,
    ):
        self._lock = threading.Lock()
        self._reuse_session = reuse_session
        self._timings = timings or {}
        # process_key -> {config_key -> deque[TestSpec]}
        self._groups: Dict[Tuple[Any, ...], Dict[Tuple[Any, ...], deque]] = {}
        ordered = list(specs)
        if shuffle is not None:
            random.Random(shuffle).shuffle(ordered)
        else:
            # Non-isolated tests first (no resets between them), then longest-first (LPT) to avoid end-of-run tail
            ordered.sort(key=lambda spec: (spec.isolated, -self._estimate(spec)))
        for spec in ordered:
            by_config = self._groups.setdefault(self.key(spec), {})
            by_config.setdefault(spec.config_key, deque()).append(spec)

    def _estimate(self, spec: TestSpec) -> float:
        """Expected duration in seconds, for longest-processing-time-first scheduling."""
        if spec.full_name in self._timings:
            return self._timings[spec.full_name]
        # Reasonable cold-cache heuristics: warmup (long_play) > realtime > longer timeout
        return (120.0 if spec.warmup else 0.0) + (50.0 if spec.realtime else 0.0) + spec.timeout * 0.01

    def key(self, spec: TestSpec) -> Tuple[Any, ...]:
        """Tests with the same one can share a game process."""
        return spec.session_key if self._reuse_session and not spec.fresh else ("fresh", spec.full_name)

    def take(self, last: Optional[TestSpec] = None) -> Optional[TestSpec]:
        """The next test: first same process + same config, then same process + other config, else next process."""
        with self._lock:
            if last is not None:
                by_config = self._groups.get(self.key(last))
                if by_config:
                    same_cfg = by_config.get(last.config_key)
                    if same_cfg:
                        return same_cfg.popleft()
                    non_empty = [q for q in by_config.values() if q]
                    if non_empty:
                        return max(non_empty, key=len).popleft()

            # Pick a new process group: non-realtime fresh tests first (warmup/long_play at t=0),
            # then realtime fresh tests (so wall-clock timing tests don't compete with initial shader warmups),
            # then largest remaining shared process group.
            candidates = []
            for by_config in self._groups.values():
                non_empty = [q for q in by_config.values() if q]
                if non_empty:
                    total = sum(len(q) for q in non_empty)
                    first_q = max(non_empty, key=len)
                    first = first_q[0]
                    tier = 2 if (first.fresh and not first.realtime) else (1 if first.fresh else 0)
                    weight = self._estimate(first) if first.fresh else float(total)
                    candidates.append((tier, weight, first_q))
            if not candidates:
                return None
            return max(candidates, key=lambda item: (item[0], item[1]))[2].popleft()


def needs_reset(last: TestSpec, spec: TestSpec) -> bool:
    return last.isolated or spec.isolated or last.config_key != spec.config_key


def _lock_file(file) -> bool:
    try:
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except OSError:
        return False


def get_slot_count() -> int:
    """How many games of tests may run on this computer at the same time."""
    return max(int(os.environ.get("MONADO_GAME_SLOTS") or DEFAULT_GAME_SLOTS), 1)


@contextlib.contextmanager
def game_slot(count: Optional[int] = None, directory: Optional[Path] = None, poll: float = 0.5):
    """Waits until fewer than `count` games of tests run on this computer, in all worktrees together. The system gives
    the place back when a run is killed. MONADO_GAME_SLOTS changes the number."""
    count = count or get_slot_count()
    user = os.getuid() if hasattr(os, "getuid") else "user"
    directory = Path(directory or Path(tempfile.gettempdir()) / f"monado_game_slots_{user}")
    directory.mkdir(parents=True, exist_ok=True)
    is_told = False
    while True:
        for number in range(count):
            file = open(directory / f"{number}.lock", "a+")
            if _lock_file(file):
                try:
                    yield number
                finally:
                    file.close()  # and unlocks it
                return
            file.close()
        if not is_told:
            print(f"waiting for one of the {count} places for games on this computer", flush=True)
            is_told = True
        time.sleep(poll)


class _Worker:
    """Runs tests one after the other in a game that it keeps as long as it can."""

    def __init__(self, queue: TestQueue, report: Callable[[TestResult], None], *, binary, disc, save, out_root,
                 check_logs, check_memory, skip_render=None, slot_count=None, session_type=Session):
        self.queue, self.report = queue, report
        self.binary, self.disc, self.save, self.out_root = binary, disc, save, out_root
        self.check_logs, self.check_memory = check_logs, check_memory
        self.skip_render = skip_render
        self.slot_count = slot_count
        self.session_type = session_type
        self.game: Optional[Session] = None
        self.slot = None
        self.starts = 0
        self.resets = 0
        self._last_slot_wait = 0.0

    def run(self) -> None:
        last: Optional[TestSpec] = None
        spec = self.queue.take()
        try:
            while spec is not None:
                result = self._run_test(spec, last)
                last, spec = spec, self.queue.take(spec)
                is_done = spec is None or self.queue.key(spec) != self.queue.key(last)
                if is_done and self.game is not None:
                    error = self._close(is_clean=True)
                    if error and result.passed:
                        result = TestResult(last, False, result.seconds, f"{error}\n    See {self._output(last)}")
                self.report(result)
        finally:
            self._close(is_clean=False)

    def _output(self, spec: TestSpec) -> Path:
        return self.out_root / spec.suite / spec.name

    def _start(self, spec: TestSpec) -> None:
        wait_start = time.monotonic()
        slot = game_slot(self.slot_count) if self.slot_count is not None else game_slot()
        slot.__enter__()
        self._last_slot_wait += time.monotonic() - wait_start
        self.slot = slot
        self.starts += 1
        shared = self.queue._reuse_session and not spec.fresh and spec.needs_save
        self.game = self.session_type(self.binary, self.disc, spec.config, self.save if spec.needs_save else None,
                                      timeout=spec.timeout, warmup=spec.warmup, realtime=spec.realtime,
                                      shared=shared, skip_render=self.skip_render)
        if spec.needs_save and spec.loads_save:
            self.game.load_save()

    def _close(self, is_clean: bool) -> Optional[str]:
        error = None
        if self.game is not None:
            try:
                if is_clean:
                    self.game.quit()
            except Exception as exc:
                error = f"clean quit failed: {exc}"
            finally:
                self.game.close()
                self.game = None
        if self.slot is not None:
            self.slot.__exit__(None, None, None)
            self.slot = None
        return error

    def _prepare(self, spec: TestSpec, last: Optional[TestSpec]) -> None:
        """The game as this test needs it."""
        if self.game is not None and last is not None and needs_reset(last, spec):
            if not spec.needs_save:
                error = self._close(is_clean=True)
                if error:
                    self._report_after(last, "quit", error)
            else:
                offset = len(self.game.read_log())
                try:
                    self.game.set_timeout(spec.timeout)
                    if spec.config_key != last.config_key:
                        self.game.reset(self.save, config=spec.config)
                    else:
                        self.game.reset(self.save)
                    self.resets += 1
                except Exception as exc:
                    # The test itself gets a new game, but this is a bug, of the reset or of what the last test did
                    output = self._output(last)
                    self.game.save_failure_artifacts(output)
                    self._write_log(output, offset, "reset.log")
                    self._close(is_clean=False)
                    self._report_after(last, "reset", f"the game could not be reset: {exc}")
        if self.game is None:
            self._start(spec)
        self.game.set_timeout(spec.timeout)

    def _run_test(self, spec: TestSpec, last: Optional[TestSpec]) -> TestResult:
        output = self._output(spec)
        output.mkdir(parents=True, exist_ok=True)
        for artifact in ("failure.png", "failure.json"):
            (output / artifact).unlink(missing_ok=True)
        start = time.monotonic()
        self._last_slot_wait = 0.0
        error: Optional[str] = None
        offset = 0
        try:
            launch_id, offset = (self.game.launch_id, len(self.game.read_log())) if self.game is not None else (0, 0)
            self._prepare(spec, last)
            if self.game.launch_id != launch_id:
                offset = 0
            state = self.game.state()["game"] if spec.needs_save and spec.loads_save else {}
            memory, field_map = state.get("free_memory", []), state.get("field_map", 0)

            spec.runner(self.game, output, self.game.save_dir)

            if self.check_logs:
                check_log_errors(self.game.read_log(), offset)
            if self.check_memory and memory:
                state = self.game.state()["game"]
                if state.get("mission_running"):
                    check_memory_health(memory, state.get("free_memory", []),
                                        same_map=state.get("field_map", 0) == field_map)
            self._write_log(output, offset)
        except Exception as exc:
            if self.game is not None:
                self.game.save_failure_artifacts(output)
                self._write_log(output, offset)
            self._close(is_clean=False)  # nobody knows what is left of it
            error = f"{exc}\n    See {output}"
        elapsed = max(0.0, time.monotonic() - start - self._last_slot_wait)
        return TestResult(spec, error is None, elapsed, error)

    def _report_after(self, last: TestSpec, what: str, error: str) -> None:
        """A failure between two tests, as one of its own, as `last` has been reported already."""
        pseudo = TestSpec(f"{what}_after_{last.name}", last.suite, last.runner, last.tags)
        self.report(TestResult(pseudo, False, 0.0, f"{error}\n    See {self._output(last)}"))

    def _write_log(self, output: Path, offset: int, name: str = "game.log") -> None:
        with contextlib.suppress(OSError):
            (output / name).write_text(self.game.read_log()[offset:], encoding="utf-8")


def repeat_specs(specs: Sequence[TestSpec], times: int) -> List[TestSpec]:
    """Each test so many times, with a reset around every one, so that one run does not see what the last has left."""
    if times <= 1:
        return list(specs)
    return [dataclasses.replace(spec, name=f"{spec.name}_run{number}", isolated=True)
            for number in range(1, times + 1) for spec in specs]


def summarize_repeats(results: Sequence[TestResult]) -> List[str]:
    """How often each test has failed, and in which runs: every second one is another bug than one now and then."""
    runs: Dict[str, List[Tuple[int, bool]]] = {}
    for result in results:
        name, separator, number = result.spec.full_name.rpartition("_run")
        if separator and number.isdigit():
            runs.setdefault(name, []).append((int(number), result.passed))
    lines = []
    for name, each in runs.items():
        failed = sorted(number for number, passed in each if not passed)
        lines.append(f"{name}: {len(failed)} of {len(each)} failed" + (f", runs {failed}" if failed else ""))
    return lines


def run_specs(
    specs: Sequence[TestSpec],
    *,
    binary: str,
    disc: Optional[str],
    save: Optional[str],
    output: Path,
    jobs: int = 4,
    reuse_session: bool = True,
    check_logs: bool = True,
    check_memory: bool = True,
    skip_render: Optional[bool] = None,
    shuffle: Optional[int] = None,
    repeat: int = 1,
) -> List[TestResult]:
    """Runs the selected TestSpecs in parallel and prints live progress."""
    specs = repeat_specs(specs, repeat)
    out_root = Path(output).resolve()
    timings_path = out_root / ".timings.json"
    prior_timings = _load_timings(timings_path)
    queue = TestQueue(specs, reuse_session, shuffle, timings=None if shuffle is not None else prior_timings)
    results: List[TestResult] = []
    lock = threading.Lock()

    def report(res: TestResult) -> None:
        with lock:
            results.append(res)
            status = "passed" if res.passed else "FAILED"
            suffix = f": {res.error}" if res.error else ""
            print(f"{status} {res.spec.full_name} [{','.join(sorted(res.spec.tags))}] ({res.seconds:.1f}s){suffix}",
                  flush=True)

    # Full-render mode contends on GPU/shader caches above 4 concurrent processes unless MONADO_GAME_SLOTS overrides.
    is_full_render = (skip_render is False) or (skip_render is None and os.environ.get("MONADO_SKIP_RENDER") == "0")
    slot_count = 4 if (is_full_render and not os.environ.get("MONADO_GAME_SLOTS")) else None

    start = time.monotonic()
    workers = [_Worker(queue, report, binary=binary, disc=disc, save=save, out_root=out_root,
                       check_logs=check_logs, check_memory=check_memory, skip_render=skip_render,
                       slot_count=slot_count)
               for _ in range(max(jobs, 1))]
    with concurrent.futures.ThreadPoolExecutor(max_workers=len(workers)) as pool:
        for future in [pool.submit(worker.run) for worker in workers]:
            future.result()
    _save_timings(timings_path, results, is_repeat=repeat > 1)
    minutes, seconds = divmod(round(time.monotonic() - start), 60)
    print(f"\n{len(results)} tests in {minutes}:{seconds:02d}, with {sum(w.starts for w in workers)} starts of the game "
          f"and {sum(w.resets for w in workers)} resets")
    for line in summarize_repeats(results):
        print(line)
    return results


def add_common_cli_args(parser: argparse.ArgumentParser, default_output: str, default_jobs: Optional[int] = None) -> None:
    """Without `default_jobs` a run takes all places for games that there are."""
    default_jobs = default_jobs or get_slot_count()
    parser.add_argument("tests", nargs="*", metavar="test", help="specific test names to run")
    parser.add_argument("--binary", help="path to ReplicaMonado built with MONADO_HAS_TEST_RPC=1")
    parser.add_argument("--disc", default=os.environ.get("MONADO_DISC_PATH"), help="path to disc image (.rvz)")
    parser.add_argument("--save", help="save directory (a copy is used)")
    parser.add_argument("--output", default=default_output, help="directory for logs and failure artifacts")
    parser.add_argument("--jobs", type=int, default=default_jobs, help=f"parallel games ({default_jobs})")
    add_tag_cli_args(parser, item_label="tests")
    parser.add_argument("--fresh-session", action="store_true",
                        help="start the game again for every test instead of resetting it")
    parser.add_argument("--shuffle", type=int, metavar="SEED",
                        help="run the tests in a random order, to find those that depend on another one")
    parser.add_argument("--repeat", type=int, default=1, metavar="TIMES",
                        help="run each test so often, with a reset around it, and tell how often it failed")
    parser.add_argument("--no-log-check", action="store_true",
                        help="disable automatic game.log error scanning")
    parser.add_argument("--no-memory-check", action="store_true",
                        help="disable automatic free_memory health checking")
    parser.add_argument("--full-render", action="store_true",
                        help="render every frame on the GPU instead of skipping non-screenshot frames")
    parser.add_argument("--list", action="store_true", help="list matching tests and their tags, then exit")


def run_suite_cli(registry: SuiteRegistry, description: str, default_output: str, default_jobs: Optional[int] = None) -> int:
    """Standard main() implementation for a standalone suite script."""
    parser = argparse.ArgumentParser(description=description)
    add_common_cli_args(parser, default_output=default_output, default_jobs=default_jobs)
    args = parser.parse_args()

    specs = registry.all()
    if args.list_tags:
        for tag, count in summarize_tags(specs).items():
            print(f"{tag} ({count})")
        return 0

    try:
        include_tags = parse_tags(args.tag)
        exclude_tags = parse_tags(args.exclude_tag)
        selected = filter_tests(
            specs,
            names=args.tests,
            include_tags=include_tags,
            exclude_tags=exclude_tags,
            require_all_tags=args.require_all_tags,
        )
    except ValueError as exc:
        parser.error(str(exc))

    if args.list:
        for spec in selected:
            print(f"{spec.name}\t[{', '.join(sorted(spec.tags))}]")
        print(f"\n{len(selected)} test(s)")
        return 0

    if not selected:
        print("0 tests matched the requested filters", file=sys.stderr)
        return 2

    required = [("--binary", args.binary), ("--disc", args.disc)]
    if any(spec.needs_save for spec in selected):
        required.append(("--save", args.save))
    for opt_name, path in required:
        if not path:
            parser.error(f"{opt_name} is required to run tests")
        if not os.path.exists(path):
            parser.error(f"there is no {path}")

    results = run_specs(
        selected,
        binary=args.binary,
        disc=args.disc,
        save=args.save,
        output=Path(args.output),
        jobs=args.jobs,
        reuse_session=not args.fresh_session,
        check_logs=not args.no_log_check,
        check_memory=not args.no_memory_check,
        skip_render=False if args.full_render else None,
        shuffle=args.shuffle,
        repeat=args.repeat,
    )
    passed = sum(1 for r in results if r.passed)
    failed = len(results) - passed
    print(f"\n{passed} of {len(results)} passed")
    return 1 if failed else 0
