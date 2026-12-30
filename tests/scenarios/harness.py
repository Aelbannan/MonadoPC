"""Shared harness for Replica Monado Python in-game tests.

Provides:
- Multi-tag test registration (`Registry`, `@suite.test(..., tags=[...])`)
- Tag filtering (`--tag`, `--exclude-tag`, `--require-all-tags`, `--list`, `--list-tags`)
- Session reuse across compatible tests with automatic crash/failure isolation and clean `game.quit()`
- Automatic post-test invariants (log error scanning, arena free-memory health)
- Shared gameplay and image assertion helpers
"""

import argparse
import concurrent.futures
from dataclasses import dataclass, field
import math
import os
import re
import sys
import time
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Set, Tuple

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from run_scenarios import (  # noqa: E402
    ScenarioFailure,
    Session,
    add_tag_cli_args,
    compare_settings,
    import_image_modules,
    is_name,
    matches_tags,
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
)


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
    isolated: bool = False
    timeout: int = 180
    description: str = ""

    @property
    def full_name(self) -> str:
        return f"{self.suite}.{self.name}"

    @property
    def session_key(self) -> Tuple[Any, ...]:
        return (self.suite, tuple(sorted(self.config.items())), self.needs_save)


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

    When a test jumped to a different map, only global arenas (MEM1, MEM2) are compared
    since scene-root arenas belong to a different scene.
    """
    if not before or not after or len(before) != len(after):
        return
    names = ("MEM1", "MEM2", "scene_models", "scene_P", "scene_S", "scene_A")
    limit = len(before) if same_map else min(2, len(before))
    low = []
    for idx in range(limit):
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
# Execution engine (with session reuse + parallelism)
# ---------------------------------------------------------------------------


@dataclass
class TestResult:
    spec: TestSpec
    passed: bool
    seconds: float
    error: Optional[str] = None


def _build_chunks(specs: Sequence[TestSpec], jobs: int, reuse_session: bool) -> List[List[TestSpec]]:
    """Groups tests into session chunks so compatible tests share a booted game while staying parallel."""
    if not reuse_session:
        return [[spec] for spec in specs]

    chunks: List[List[TestSpec]] = []
    buckets: Dict[Tuple[Any, ...], List[TestSpec]] = {}
    for spec in specs:
        if spec.isolated:
            chunks.append([spec])
        else:
            buckets.setdefault(spec.session_key, []).append(spec)

    workers = max(jobs, 1)
    for group in buckets.values():
        # Split each compatible group across up to `workers` chunks so parallelism is preserved.
        num_chunks = min(workers, len(group))
        for i in range(num_chunks):
            chunk = group[i::num_chunks]
            if chunk:
                chunks.append(chunk)
    return chunks


def _run_chunk(
    chunk: Sequence[TestSpec],
    *,
    binary: str,
    disc: Optional[str],
    save: Optional[str],
    out_root: Path,
    check_logs: bool,
    check_memory: bool,
) -> List[TestResult]:
    results: List[TestResult] = []
    game: Optional[Session] = None
    session_log: Optional[Path] = None

    def close_session(clean_quit: bool) -> Optional[str]:
        nonlocal game
        if game is None:
            return None
        quit_error = None
        try:
            if clean_quit:
                game.quit()
        except Exception as exc:
            quit_error = f"clean quit failed: {exc}"
        finally:
            game.close()
            game = None
        return quit_error

    try:
        for idx, spec in enumerate(chunk):
            test_out = out_root / spec.suite / spec.name
            test_out.mkdir(parents=True, exist_ok=True)
            for artifact in ("failure.png", "failure.json"):
                (test_out / artifact).unlink(missing_ok=True)

            start = time.monotonic()
            error: Optional[str] = None
            log_offset = 0
            try:
                if game is None:
                    # For multi-test reused chunks, let Session log to its own temp file so each
                    # test directory gets only its own log slice.
                    session_log = None if len(chunk) > 1 else test_out / "game.log"
                    game = Session(
                        binary,
                        disc,
                        spec.config,
                        save if spec.needs_save else None,
                        timeout=spec.timeout,
                        log_path=session_log,
                    )
                    if spec.needs_save:
                        game.load_save()

                log_offset = len(game.read_log())
                before_game = game.state()["game"] if spec.needs_save else {}
                mem_before = before_game.get("free_memory", [])
                map_before = before_game.get("field_map", 0)

                spec.runner(game, test_out, game.save_dir)

                if check_logs:
                    check_log_errors(game.read_log(), log_offset)
                if check_memory and mem_before:
                    after_game = game.state()["game"]
                    if after_game.get("mission_running"):
                        check_memory_health(
                            mem_before,
                            after_game.get("free_memory", []),
                            same_map=(after_game.get("field_map", 0) == map_before),
                        )

                if session_log != test_out / "game.log":
                    (test_out / "game.log").write_text(game.read_log()[log_offset:], encoding="utf-8")

                # If this is the last test in the chunk, verify clean shutdown now so any quit error
                # is attributed clearly.
                if idx == len(chunk) - 1:
                    quit_err = close_session(clean_quit=True)
                    if quit_err:
                        raise ScenarioFailure(quit_err)
            except Exception as exc:
                if game is not None:
                    game.save_failure_artifacts(test_out)
                    if session_log != test_out / "game.log":
                        try:
                            (test_out / "game.log").write_text(game.read_log()[log_offset:], encoding="utf-8")
                        except OSError:
                            pass
                close_session(clean_quit=False)
                error = f"{exc}\n    See {test_out}"

            elapsed = time.monotonic() - start
            results.append(TestResult(spec=spec, passed=error is None, seconds=elapsed, error=error))
    finally:
        close_session(clean_quit=False)

    return results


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
) -> List[TestResult]:
    """Runs the selected TestSpecs in parallel and prints live progress."""
    out_root = Path(output).resolve()
    chunks = _build_chunks(specs, jobs, reuse_session)
    all_results: List[TestResult] = []

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(jobs, 1)) as pool:
        futures = {
            pool.submit(
                _run_chunk,
                chunk,
                binary=binary,
                disc=disc,
                save=save,
                out_root=out_root,
                check_logs=check_logs,
                check_memory=check_memory,
            ): chunk
            for chunk in chunks
        }
        for fut in concurrent.futures.as_completed(futures):
            for res in fut.result():
                all_results.append(res)
                status = "passed" if res.passed else "FAILED"
                tags_str = ",".join(sorted(res.spec.tags))
                suffix = f": {res.error}" if res.error else ""
                print(
                    f"{status} {res.spec.full_name} [{tags_str}] ({res.seconds:.1f}s){suffix}",
                    flush=True,
                )
    return all_results


def add_common_cli_args(parser: argparse.ArgumentParser, default_output: str, default_jobs: int = 4) -> None:
    parser.add_argument("tests", nargs="*", metavar="test", help="specific test names to run")
    parser.add_argument("--binary", help="path to ReplicaMonado built with MONADO_HAS_TEST_RPC=1")
    parser.add_argument("--disc", default=os.environ.get("MONADO_DISC_PATH"), help="path to disc image (.rvz)")
    parser.add_argument("--save", help="save directory (a copy is used)")
    parser.add_argument("--output", default=default_output, help="directory for logs and failure artifacts")
    parser.add_argument("--jobs", type=int, default=default_jobs, help=f"parallel games ({default_jobs})")
    add_tag_cli_args(parser, item_label="tests")
    parser.add_argument("--fresh-session", action="store_true",
                        help="start a fresh game process for every test instead of reusing sessions")
    parser.add_argument("--no-log-check", action="store_true",
                        help="disable automatic game.log error scanning")
    parser.add_argument("--no-memory-check", action="store_true",
                        help="disable automatic free_memory health checking")
    parser.add_argument("--list", action="store_true", help="list matching tests and their tags, then exit")


def run_suite_cli(registry: SuiteRegistry, description: str, default_output: str, default_jobs: int = 4) -> int:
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
    )
    passed = sum(1 for r in results if r.passed)
    failed = len(results) - passed
    print(f"\n{passed} of {len(results)} passed")
    return 1 if failed else 0
