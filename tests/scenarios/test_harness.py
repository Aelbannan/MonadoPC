#!/usr/bin/env python3
"""Unit tests for the in-game test harness, multi-tag filtering, RGB SSIM, and invariants.

Runs without a disc image or game binary:
    python3 -m unittest tests/scenarios/test_harness.py
"""

import argparse
import os
import subprocess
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
    DEFAULT_GAME_SLOTS,
    SuiteRegistry,
    TestQueue,
    TestResult,
    _Worker,
    add_common_cli_args,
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
import live  # noqa: E402
import long_play  # noqa: E402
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

    def __init__(self, binary, disc, config, save, timeout=0, warmup=False, realtime=False, shared=False, skip_render=True):
        FakeGame.started += 1
        self.launch_id, self.save_dir = FakeGame.started, None
        FakeGame.log.append("start with warmup" if warmup else "start")

    def load_save(self):
        FakeGame.log.append("load")

    def reset(self, save, config=None):
        FakeGame.log.append("reset with config" if config is not None else "reset")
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

    def test_runtime_settings_reuse_process_with_reset(self):
        self.add("plain")
        self.add("wide", config={"aspect_ratio": "21:9"})
        self.run_all()
        self.assertEqual(FakeGame.started, 1)
        self.assertIn("reset with config", FakeGame.log)

    def test_startup_only_settings_need_another_game(self):
        self.add("plain")
        self.add("packs", config={"texture_pack_dir": "/tmp/packs"})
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

    def test_lpt_orders_slowest_fresh_and_isolated_tests_first(self):
        self.add("fast_fresh", fresh=True)
        self.add("slow_fresh", fresh=True)
        self.add("warmup_fresh", warmup=True)
        self.add("fast_iso", isolated=True)
        self.add("slow_iso", isolated=True)
        self.add("non_iso", isolated=False)
        timings = {"demo.fast_fresh": 3.0, "demo.slow_fresh": 45.0, "demo.fast_iso": 2.0, "demo.slow_iso": 25.0}
        queue = TestQueue(self.reg.all(), timings=timings)
        order = []
        last = None
        while (last := queue.take(last)) is not None:
            order.append(last.name)
        # Fresh tests come first in LPT order: warmup (120+ heuristic) > slow_fresh (45s) > fast_fresh (3s)
        self.assertEqual(order[:3], ["warmup_fresh", "slow_fresh", "fast_fresh"])
        # Shared group: non-isolated first, then slow_iso before fast_iso
        self.assertEqual(order[3:], ["non_iso", "slow_iso", "fast_iso"])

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


    def test_a_run_takes_all_places_unless_told_otherwise(self):
        def get_jobs(*args, **options):
            parser = argparse.ArgumentParser()
            add_common_cli_args(parser, default_output="", **options)
            return parser.parse_args(args).jobs

        with mock.patch.dict("os.environ", {"MONADO_GAME_SLOTS": "7"}):
            self.assertEqual(get_jobs(), 7)
            self.assertEqual(get_jobs(default_jobs=2), 2)
            self.assertEqual(get_jobs("--jobs", "3"), 3)
        with mock.patch.dict("os.environ", {"MONADO_GAME_SLOTS": ""}):
            self.assertEqual(get_jobs(), DEFAULT_GAME_SLOTS)
        with mock.patch.dict("os.environ"):
            os.environ.pop("MONADO_GAME_SLOTS", None)
            self.assertEqual(get_jobs(), DEFAULT_GAME_SLOTS)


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


class TestProcessSize(unittest.TestCase):
    def test_size_grows_with_what_a_process_uses(self):
        code = "import sys; print(flush=True); sys.stdin.readline(); data = b'x' * (64 << 20); print(flush=True); sys.stdin.readline()"
        with subprocess.Popen([sys.executable, "-c", code], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as process:
            process.stdout.readline()
            before = long_play.get_process_size(process)
            process.stdin.write("\n")
            process.stdin.flush()
            process.stdout.readline()
            grown = long_play.get_process_size(process) - before
            process.stdin.write("\n")
        self.assertGreater(before, 1 << 20)
        self.assertAlmostEqual(grown / (1 << 20), 64, delta=8)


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


class TestSuiteScripts(unittest.TestCase):
    def test_every_suite_starts_on_its_own(self):
        for name in sorted({spec.suite for spec in run_tests.discover_python_tests()} - {"long_play"}):  # has its own options
            with self.subTest(suite=name):
                result = subprocess.run([sys.executable, str(HERE / f"{name}.py"), "--list"], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)


class TestLive(unittest.TestCase):
    """Tests live.py's cross-platform locking, TCP+token protocol, and stop-while-busy."""

    @contextlib.contextmanager
    def _fake_server(self, directory, name="testgame", *, block_load=None):
        """Starts live.serve in a thread with all mocks held on the main thread for its full lifetime."""
        class FakeProc:
            def __init__(self):
                self.code = None

            def poll(self):
                return self.code

            def kill(self):
                self.code = -9

            def wait(self, timeout=None):
                return self.code

        closed = threading.Event()
        proc = FakeProc()

        class FakeLiveSession:
            def __init__(self, *args, **kwargs):
                self._process = proc
                self._socket = None

            def wait_until(self, *args, **kwargs):
                if block_load is not None:
                    while not block_load.wait(0.05):
                        if proc.poll() is not None:
                            raise ScenarioFailure("aborted while loading")

            def load_save(self):
                self.wait_until()

            def close(self):
                closed.set()

        args = mock.MagicMock(binary="fake", disc=None, save=None, config=[], realtime=False)
        args.name = name

        with mock.patch.object(live, "get_directory", return_value=directory), \
             mock.patch.object(live, "Session", FakeLiveSession), \
             mock.patch.object(live, "_detach_stdio"):
            thread = threading.Thread(target=live.serve, args=(args,), daemon=True)
            thread.start()
            deadline = live.time.monotonic() + 5
            info = None
            while live.time.monotonic() < deadline:
                candidate = live.get_server_info(name)
                if candidate is not None and (block_load is not None or candidate.get("ready")):
                    info = candidate
                    break
                live.time.sleep(0.02)
            self.assertIsNotNone(info, "live.serve did not write connection info")
            try:
                yield thread, info, proc, closed
            finally:
                if block_load is not None:
                    block_load.set()
                if thread.is_alive():
                    with contextlib.suppress(OSError):
                        live._request(info, {"cmd": "stop"}, timeout=5)
                    thread.join(timeout=5)

    def test_lock_is_exclusive_until_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            with mock.patch.object(live, "get_directory", return_value=directory):
                first = live.lock("slot")
                self.assertIsNotNone(first)
                self.assertIsNone(live.lock("slot"))
                first.close()
                second = live.lock("slot")
                self.assertIsNotNone(second)
                second.close()

    def test_run_persists_state_rejects_bad_token_and_stops_cleanly(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            with self._fake_server(directory) as (thread, info, _, closed):
                # Wrong and non-ASCII tokens cannot run code or stop the server
                for bad_token in ("wrong", "bad-token-→"):
                    self.assertEqual(live._request({**info, "token": bad_token}, {"cmd": "run", "code": "print('pwned')"}, timeout=5), "")
                    self.assertEqual(live._request({**info, "token": bad_token}, {"cmd": "stop"}, timeout=5), "")

                # Valid run persists variables, handles UTF-8 & lone surrogates, and survives BaseException
                self.assertEqual(live._request(info, {"cmd": "run", "code": "x = 41\nprint(x)"}), "ok\n41\n")
                self.assertEqual(live._request(info, {"cmd": "run", "code": "print(f'{x + 1} → ok')"}), "ok\n42 → ok\n")
                surrogate = live._request(info, {"cmd": "run", "code": "print('\\ud800')"})
                self.assertEqual(surrogate, "ok\n\\ud800\n")
                err = live._request(info, {"cmd": "run", "code": "import asyncio; raise asyncio.CancelledError('boom')"})
                self.assertTrue(err.startswith("failed\n"))
                self.assertIn("CancelledError", err)
                self.assertEqual(live._request(info, {"cmd": "run", "code": "print('still alive')"}), "ok\nstill alive\n")

                # Stop cleans up Session, removes info file, and actually releases the lock
                self.assertEqual(live._request(info, {"cmd": "stop"}, timeout=5), "ok\n")
                thread.join(timeout=5)
                self.assertFalse(thread.is_alive())
                self.assertTrue(closed.is_set())
                self.assertFalse((directory / "testgame.json").exists())
                own = live.lock("testgame")
                self.assertIsNotNone(own, "lock was not released after stop")
                own.close()

    def test_stop_works_while_run_is_busy(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            entered = threading.Event()
            release = threading.Event()
            live._test_busy_events = (entered, release)
            run_result = []
            try:
                with self._fake_server(directory, name="busy") as (thread, info, _, closed):
                    def busy_run():
                        code = "import live; e, r = live._test_busy_events; e.set(); r.wait(30)"
                        try:
                            run_result.append(live._request(info, {"cmd": "run", "code": code}))
                        except OSError:
                            run_result.append("")

                    client_thread = threading.Thread(target=busy_run, daemon=True)
                    client_thread.start()
                    self.assertTrue(entered.wait(5), "busy run never entered user code")

                    t0 = live.time.monotonic()
                    self.assertEqual(live._request(info, {"cmd": "stop"}, timeout=5), "ok\n")
                    thread.join(timeout=5)
                    elapsed = live.time.monotonic() - t0

                    self.assertFalse(thread.is_alive(), "server did not stop while a run was busy")
                    self.assertLess(elapsed, 4.0)
                    self.assertTrue(closed.is_set(), "Session.close() did not run on stop")
                    client_thread.join(timeout=5)
                    self.assertFalse(client_thread.is_alive(), "busy run client did not unblock on stop")
                    self.assertEqual(run_result, [""])
            finally:
                release.set()
                delattr(live, "_test_busy_events")

    def test_stop_works_while_loading(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            block_load = threading.Event()
            with self._fake_server(directory, name="loading", block_load=block_load) as (thread, info, _, closed):
                self.assertFalse(info["ready"])
                self.assertIn("still starting", live._request(info, {"cmd": "run", "code": "print(1)"}, timeout=5))
                self.assertEqual(live._request(info, {"cmd": "stop"}, timeout=5), "ok\n")
                thread.join(timeout=5)
                self.assertFalse(thread.is_alive(), "server did not stop while loading")
                self.assertTrue(closed.is_set(), "Session.close() did not run when stopped during load")
                self.assertFalse((directory / "loading.json").exists())

    def test_server_exits_when_game_exits(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            with self._fake_server(directory, name="exits") as (thread, info, proc, closed):
                proc.code = 0
                thread.join(timeout=5)
                self.assertFalse(thread.is_alive(), "server did not exit after game exited")
                self.assertTrue(closed.is_set())
                self.assertFalse((directory / "exits.json").exists())


if __name__ == "__main__":
    unittest.main()
