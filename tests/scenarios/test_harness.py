#!/usr/bin/env python3
"""Unit tests for the in-game test harness, multi-tag filtering, RGB SSIM, and invariants.

Runs without a disc image or game binary:
    python3 -m unittest tests/scenarios/test_harness.py
"""

import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from harness import (  # noqa: E402
    SuiteRegistry,
    _build_chunks,
    check_log_errors,
    check_memory_health,
    filter_tests,
    parse_tags,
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

    def test_session_chunking_respects_isolation_and_reuse(self):
        chunks_reused = _build_chunks(self.specs, jobs=2, reuse_session=True)
        # t_isolated gets its own chunk; remaining 3 compatible tests split across 2 workers
        self.assertTrue(any(len(c) == 1 and c[0].name == "t_isolated" for c in chunks_reused))
        self.assertEqual(sum(len(c) for c in chunks_reused), 4)
        self.assertEqual(len(chunks_reused), 3)

        chunks_fresh = _build_chunks(self.specs, jobs=2, reuse_session=False)
        self.assertEqual(len(chunks_fresh), 4)
        self.assertTrue(all(len(c) == 1 for c in chunks_fresh))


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
