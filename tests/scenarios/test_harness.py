#!/usr/bin/env python3
"""Unit tests for the in-game test harness, multi-tag filtering, RGB SSIM, and invariants.

Runs without a disc image or game binary:
    python3 -m unittest tests/scenarios/test_harness.py
"""

import sys
import tempfile
import threading
import contextlib
import unittest
from unittest import mock
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    TestQueue,
    TestResult,
    _Worker,
    check_log_errors,
    check_memory_health,
    filter_tests,
    game_slot,
    parse_tags,
    repeat_specs,
    summarize_repeats,
    summarize_tags,
)
from run_scenarios import ScenarioFailure, compare_pictures  # noqa: E402
import run_tests  # noqa: E402


class TestTagsAndFiltering(unittest.TestCase):
    def setUp(self):
        self.reg = SuiteRegistry("demo", default_tags=("demo",))
        noop = lambda *_: None
        self.reg.register("t_smoke_ui", noop, tags=("smoke", "menus"))
        self.reg.register("t_smoke_combat", noop, tags=("smoke", "combat"))
        self.reg.register("t_vanilla", noop, tags=("vanilla", "menus"))
        self.reg.register("t_isolated", noop, tags=("combat",), isolated=True)
        self.specs = self.reg.all()

    def test_parse_tags_comma_and_repeatable(self):
        self.assertEqual(parse_tags(["smoke,menus", "combat"]), {"smoke", "menus", "combat"})
        with self.assertRaises(ValueError):
            parse_tags(["bad tag!"])

    def test_default_tags_merged_with_test_tags(self):
        spec = self.reg.tests["t_smoke_ui"]
        self.assertEqual(spec.tags, frozenset({"demo", "smoke", "menus"}))

    def test_include_any_tag(self):
        matched = filter_tests(self.specs, include_tags={"vanilla", "combat"})
        self.assertEqual([s.name for s in matched], ["t_smoke_combat", "t_vanilla", "t_isolated"])

    def test_include_all_tags(self):
        matched = filter_tests(self.specs, include_tags={"smoke", "menus"}, require_all_tags=True)
        self.assertEqual([s.name for s in matched], ["t_smoke_ui"])

    def test_exclude_tags(self):
        matched = filter_tests(self.specs, include_tags={"smoke"}, exclude_tags={"combat"})
        self.assertEqual([s.name for s in matched], ["t_smoke_ui"])

    def test_summarize_tags(self):
        counts = summarize_tags(self.specs)
        self.assertEqual(counts, {"combat": 2, "demo": 4, "menus": 2, "smoke": 2, "vanilla": 1})


class FakeGame:
    """Counts what the harness does with it."""

    started, log = 0, []
    fails_to_reset = fails_to_quit = False

    def __init__(self, binary, disc, config, save, timeout=0, warmup=False, realtime=False):
        FakeGame.started += 1
        self.launch_id, self.save_dir = FakeGame.started, None
        FakeGame.log.append("start with warmup" if warmup else "start")

    def load_save(self):
        FakeGame.log.append("load")

    def reset(self, save):
        FakeGame.log.append("reset")
        if FakeGame.fails_to_reset:
            raise ScenarioFailure("no reset")

    def quit(self):
        FakeGame.log.append("quit")
        if FakeGame.fails_to_quit:
            raise ScenarioFailure("no quit")

    def set_timeout(self, seconds): pass
    def close(self): pass
    def read_log(self): return ""
    def state(self): return {"game": {}}
    def save_failure_artifacts(self, output): pass


class TestSessions(unittest.TestCase):
    def setUp(self):
        self.reg = SuiteRegistry("demo")
        FakeGame.started, FakeGame.log, FakeGame.fails_to_reset = 0, [], False
        FakeGame.fails_to_quit = False
        # No game runs here, so none of the places of this computer is needed
        places = mock.patch("harness.game_slot", contextlib.nullcontext)
        places.start()
        self.addCleanup(places.stop)

    def add(self, name, fails=False, **options):
        def runner(*_):
            FakeGame.log.append(name)
            if fails:
                raise ScenarioFailure("as it should")
        return self.reg.register(name, runner, **options)

    def run_all(self, **options):
        results = []
        with tempfile.TemporaryDirectory() as tmp:
            _Worker(TestQueue(self.reg.all(), **options), results.append, binary="", disc="", save="", out_root=Path(tmp),
                    check_logs=True, check_memory=True, session_type=FakeGame).run()
        return {result.spec.name: result.passed for result in results}

    def test_reset_around_isolated_tests_only(self):
        self.add("changes", isolated=True)
        self.add("looks")
        self.add("looks_too")
        self.assertEqual(self.run_all(), {"changes": True, "looks": True, "looks_too": True})
        self.assertEqual(FakeGame.log, ["start", "load", "looks", "looks_too", "reset", "changes", "quit"])

    def test_new_game_after_a_failure(self):
        self.add("bad", fails=True, isolated=True)
        self.add("good", isolated=True)
        self.assertEqual(self.run_all(), {"bad": False, "good": True})
        self.assertEqual(FakeGame.log, ["start", "load", "bad", "start", "load", "good", "quit"])

    def test_failed_reset_is_reported_and_the_test_runs_all_the_same(self):
        self.add("first", isolated=True)
        self.add("second", isolated=True)
        FakeGame.fails_to_reset = True
        self.assertEqual(self.run_all(), {"first": True, "reset_after_first": False, "second": True})
        self.assertEqual(FakeGame.log, ["start", "load", "first", "reset", "start", "load", "second", "quit"])

    def test_failed_quit_between_two_tests_is_reported(self):
        self.add("first", isolated=True, needs_save=False)
        self.add("second", isolated=True, needs_save=False)
        FakeGame.fails_to_quit = True
        self.assertEqual(self.run_all(), {"first": True, "quit_after_first": False, "second": False})

    def test_fresh_tests_share_nothing(self):
        self.add("own", warmup=True)
        self.add("shared")
        self.run_all()
        self.assertEqual(FakeGame.log, ["start with warmup", "load", "own", "quit", "start", "load", "shared", "quit"])

    def test_no_reuse_starts_every_test(self):
        for name in ("one", "two"):
            self.add(name)
        self.run_all(reuse_session=False)
        self.assertEqual(FakeGame.log, ["start", "load", "one", "quit", "start", "load", "two", "quit"])

    def test_other_settings_need_another_game(self):
        self.add("plain")
        self.add("wide", config={"aspect_ratio": "21:9"})
        self.run_all()
        self.assertEqual(FakeGame.started, 2)

    def test_repeats_are_apart_and_tell_which_runs_failed(self):
        self.add("sometimes")
        self.add("never", isolated=True)
        specs = repeat_specs(self.reg.all(), 4)
        self.assertEqual(len({spec.full_name for spec in specs}), 8)
        self.assertTrue(all(spec.isolated for spec in specs))
        results = [TestResult(spec, spec.name not in ("sometimes_run2", "sometimes_run4"), 0.0, None) for spec in specs]
        self.assertEqual(summarize_repeats(results), ["demo.sometimes: 2 of 4 failed, runs [2, 4]", "demo.never: 0 of 4 failed"])
        self.assertEqual(repeat_specs(self.reg.all(), 1), self.reg.all())
        self.assertEqual(summarize_repeats([TestResult(self.reg.tests["never"], True, 0.0, None)]), [])

    def test_queue_gives_every_test_once_in_any_order(self):
        for number in range(20):
            self.add(f"t{number}", isolated=number % 2 == 0)
        for shuffle in (None, 1, 2):
            queue, names, last = TestQueue(self.reg.all(), shuffle=shuffle), [], None
            while (last := queue.take(last)) is not None:
                names.append(last.name)
            self.assertEqual(sorted(names), sorted(self.reg.tests))


class TestGameSlots(unittest.TestCase):
    def test_a_place_is_taken_until_it_is_given_back(self):
        with tempfile.TemporaryDirectory() as tmp:
            entered = threading.Event()

            def wait():
                with game_slot(1, Path(tmp), poll=0.01):
                    entered.set()

            with game_slot(1, Path(tmp)):
                thread = threading.Thread(target=wait)
                thread.start()
                self.assertFalse(entered.wait(0.2))
            self.assertTrue(entered.wait(5))
            thread.join()


class TestInvariants(unittest.TestCase):
    def test_log_error_scanner_detects_only_new_errors(self):
        old_log = "Validation Error: old startup noise\nnormal line\n"
        new_ok = old_log + "frame 100 ok\n"
        check_log_errors(new_ok, start_offset=len(old_log))

        new_bad = old_log + "ASSERTION FAILED: bad state\n"
        with self.assertRaises(ScenarioFailure):
            check_log_errors(new_bad, start_offset=len(old_log))

    def test_memory_health_detects_arena_exhaustion(self):
        check_memory_health([4096, 8192, 1024, 512, 512, 512], [4000, 8100, 900, 500, 500, 500])
        with self.assertRaises(ScenarioFailure):
            check_memory_health([4096, 8192, 1024, 512, 512, 512], [4000, 8100, 16, 500, 500, 500])
        # Across a map change, scene arenas may legitimately differ; only MEM1/MEM2 are checked
        check_memory_health([4096, 8192, 1024, 512, 512, 512], [4000, 8100, 16, 500, 500, 500], same_map=False)
        with self.assertRaisesRegex(ScenarioFailure, "work"):  # the work heap is that of all maps
            check_memory_health([4096, 8192, 1024, 512, 512, 512, 300], [4000, 8100, 900, 500, 500, 500, 20],
                                same_map=False)
        with self.assertRaises(ScenarioFailure):
            check_memory_health([4096, 8192, 1024, 512, 512, 512], [32, 8100, 900, 500, 500, 500], same_map=False)


class TestRgbSsim(unittest.TestCase):
    def test_rgb_ssim_catches_pure_color_swap_with_identical_luminance(self):
        try:
            import numpy as np
            from PIL import Image
        except ImportError:
            self.skipTest("numpy/Pillow not installed")

        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            # Build two images with very similar luminance but swapped red/blue channels
            y = np.linspace(40, 200, 64, dtype=np.uint8)
            grid = np.tile(y[:, None], (1, 64))
            img_a = np.stack([grid, np.full_like(grid, 120), 240 - grid], axis=2)
            img_b = np.stack([240 - grid, np.full_like(grid, 120), grid], axis=2)
            a_path = p / "a.png"
            b_path = p / "b.png"
            diff_path = p / "diff.png"
            Image.fromarray(img_a).save(a_path)
            Image.fromarray(img_b).save(b_path)

            # Identical image passes
            ssim_same = compare_pictures(a_path, a_path, diff_path, min_ssim=0.99)
            self.assertGreaterEqual(ssim_same, 0.999)

            # Color-swapped image fails RGB SSIM and writes diff image
            with self.assertRaises(ScenarioFailure) as ctx:
                compare_pictures(a_path, b_path, diff_path, min_ssim=0.90)
            self.assertIn("RGB SSIM", str(ctx.exception))
            self.assertTrue(diff_path.is_file())


class TestDiscovery(unittest.TestCase):
    def test_discover_all_suites_and_tags(self):
        py_specs = run_tests.discover_python_tests()
        suites = {s.suite for s in py_specs}
        self.assertTrue({"split_screen", "transmog", "graphics", "procedural_cave"} <= suites)
        tags = summarize_tags(py_specs)
        for expected_tag in ("smoke", "split_screen", "transmog", "graphics", "procedural_cave", "vanilla"):
            self.assertIn(expected_tag, tags)
            self.assertGreater(tags[expected_tag], 0)


if __name__ == "__main__":
    unittest.main()
