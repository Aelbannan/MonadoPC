#!/usr/bin/env python3
"""Unified runner for all Replica Monado in-game test suites and JSON scenarios.

Examples:
    # List all tags across all suites:
    python3 tests/scenarios/run_tests.py --list-tags

    # List all tests matching a tag:
    python3 tests/scenarios/run_tests.py --tag smoke --list

    # Run all tests with tag 'smoke':
    python3 tests/scenarios/run_tests.py --binary <bin> --disc <rvz> --save <nand> --tag smoke

    # Run tests with multiple tags (any match by default; add --require-all-tags for intersection):
    python3 tests/scenarios/run_tests.py --binary <bin> --disc <rvz> --save <nand> --tag transmog --tag graphics

    # Run everything except slow/combat tests:
    python3 tests/scenarios/run_tests.py --binary <bin> --disc <rvz> --save <nand> --exclude-tag combat
"""

import argparse
import concurrent.futures
import importlib
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    game_slot,
    SuiteRegistry,
    add_common_cli_args,
    filter_tests,
    matches_tags,
    parse_tags,
    run_specs,
    summarize_tag_sets,
)
from run_scenarios import ScenarioError, ScenarioFailure, load_scenario, run_scenario  # noqa: E402

SKIP_MODULES = {"harness", "live", "run_scenarios", "run_tests", "test_harness"}


def discover_python_tests():
    """Discovers all *.py suites in tests/scenarios/ that expose a SuiteRegistry named REGISTRY."""
    specs = []
    for path in sorted(HERE.glob("*.py")):
        if path.stem in SKIP_MODULES or path.stem.startswith("_"):
            continue
        mod = importlib.import_module(path.stem)
        registry = getattr(mod, "REGISTRY", None)
        if isinstance(registry, SuiteRegistry):
            specs.extend(registry.all())
    return specs


def discover_json_scenarios():
    scenarios = []
    seen = set()
    for path in sorted(HERE.glob("*.json")):
        sc = load_scenario(path)
        if sc["name"] in seen:
            raise ScenarioError(f"two scenarios have the same name: {sc['name']}")
        seen.add(sc["name"])
        scenarios.append(sc)
    return scenarios


def filter_json_scenarios(scenarios, *, names=(), suites=(), include_tags=(), exclude_tags=(), require_all_tags=False):
    if suites and "scenarios" not in suites:
        return []
    result = []
    for sc in scenarios:
        if names and sc["name"] not in names and f"scenarios.{sc['name']}" not in names:
            continue
        stags = set(sc.get("tags", [])) | {"scenarios"}
        if matches_tags(stags, include_tags, exclude_tags, require_all_tags):
            result.append(sc)
    return result


def repeat_scenarios(scenarios, times):
    """Each so many times, with a directory of its own for what a run leaves."""
    if times <= 1:
        return scenarios
    return [{**sc, "name": f"{sc['name']}_run{number}", "golden_name": sc["name"]} for number in range(1, times + 1) for sc in scenarios]


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Unified runner for Replica Monado in-game test suites and JSON scenarios.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    add_common_cli_args(parser, default_output="build/scenario_output")
    parser.add_argument("--suite", action="append", default=[],
                        help="run only tests from these suites (e.g. split_screen, transmog, graphics, procedural_cave, scenarios)")
    parser.add_argument("--goldens", help="golden screenshot directory for JSON scenarios")
    parser.add_argument("--update-goldens", action="store_true", help="update JSON scenario goldens")
    parser.add_argument("--saves", help="saves directory for JSON scenarios that declare a 'save' field")
    parser.add_argument("--realtime", action="store_true", help="run JSON scenarios at Wii speed")
    parser.add_argument("--no-scenarios", action="store_true", help="skip JSON scenarios")
    args = parser.parse_args()

    py_specs = discover_python_tests()
    try:
        json_scenarios = [] if args.no_scenarios else discover_json_scenarios()
    except ScenarioError as exc:
        print(exc, file=sys.stderr)
        return 2

    if args.list_tags:
        tag_sets = [spec.tags for spec in py_specs] + [
            set(sc.get("tags", [])) | {"scenarios"} for sc in json_scenarios
        ]
        for tag, count in summarize_tag_sets(tag_sets).items():
            print(f"{tag} ({count})")
        return 0

    try:
        include_tags = parse_tags(args.tag)
        exclude_tags = parse_tags(args.exclude_tag)
    except ValueError as exc:
        parser.error(str(exc))

    # Split names between python tests and JSON scenarios so specifying a JSON scenario name works too
    json_names = {sc["name"] for sc in json_scenarios} | {f"scenarios.{sc['name']}" for sc in json_scenarios}
    py_names = [n for n in args.tests if n not in json_names]
    sc_names = [n for n in args.tests if n in json_names]

    selected_scenarios = filter_json_scenarios(
        json_scenarios,
        names=sc_names if args.tests else (),
        suites=args.suite,
        include_tags=include_tags,
        exclude_tags=exclude_tags,
        require_all_tags=args.require_all_tags,
    ) if (not args.tests or sc_names) else []

    py_suites = [s for s in args.suite if s != "scenarios"]
    if args.suite and not py_suites:
        selected_py = []
    elif args.tests and not py_names:
        selected_py = []
    else:
        try:
            selected_py = filter_tests(
                py_specs,
                names=py_names,
                suites=py_suites,
                include_tags=include_tags,
                exclude_tags=exclude_tags,
                require_all_tags=args.require_all_tags,
            )
        except ValueError as exc:
            parser.error(str(exc))

    if args.list:
        for sc in selected_scenarios:
            tags = sorted(set(sc.get("tags", [])) | {"scenarios"})
            print(f"scenarios.{sc['name']}\t[{', '.join(tags)}]")
        for spec in selected_py:
            print(f"{spec.full_name}\t[{', '.join(sorted(spec.tags))}]")
        print(f"\n{len(selected_scenarios) + len(selected_py)} test(s)")
        return 0

    total = (len(selected_scenarios) + len(selected_py)) * max(args.repeat, 1)
    if total == 0:
        print("0 tests matched the requested filters", file=sys.stderr)
        return 2

    if args.update_goldens and not args.goldens:
        parser.error("--update-goldens needs --goldens")

    for opt_name, path in (("--binary", args.binary), ("--disc", args.disc)):
        if not path:
            parser.error(f"{opt_name} is required to run tests")
        if not os.path.exists(path):
            parser.error(f"there is no {path}")
    if selected_py and any(s.needs_save for s in selected_py):
        if not args.save:
            parser.error("--save is required for tests that load a save")
        if not os.path.exists(args.save):
            parser.error(f"there is no {args.save}")

    failed = 0
    passed = 0

    def run_json_scenarios():
        sc_passed = 0
        sc_failed = 0
        args.skipped_goldens = 0
        for sc in repeat_scenarios(selected_scenarios, args.repeat):
            print(f"scenarios.{sc['name']}", flush=True)
            try:
                with game_slot():
                    run_scenario(sc, args)
                sc_passed += 1
                print(f"passed scenarios.{sc['name']}", flush=True)
            except Exception as exc:
                sc_failed += 1
                print(f"FAILED scenarios.{sc['name']}: {exc}", flush=True)
        return sc_passed, sc_failed

    if selected_scenarios and selected_py and args.jobs > 1 and not args.realtime:
        with concurrent.futures.ThreadPoolExecutor(max_workers=1) as sc_pool:
            sc_future = sc_pool.submit(run_json_scenarios)
            results = run_specs(
                selected_py,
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
            sc_passed, sc_failed = sc_future.result()
        passed += sc_passed + sum(1 for r in results if r.passed)
        failed += sc_failed + sum(1 for r in results if not r.passed)
    else:
        if selected_scenarios:
            sc_passed, sc_failed = run_json_scenarios()
            passed += sc_passed
            failed += sc_failed
        if selected_py:
            results = run_specs(
                selected_py,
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
            passed += sum(1 for r in results if r.passed)
            failed += sum(1 for r in results if not r.passed)

    print(f"\nSummary: {passed} of {total} passed" + (f" ({failed} failed)" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
