"""Integration tests for tiered -O3 / baseline / -O0 compilation in build_wzm.py and build_452_macos.py."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import build_452_macos  # noqa: E402
import build_wzm  # noqa: E402


def _write_synthetic_chunks(gen_dir: Path, m1_dir: Path) -> None:
    gen_dir.mkdir(parents=True, exist_ok=True)
    m1_dir.mkdir(parents=True, exist_ok=True)
    # Chunk defining a hot function
    (gen_dir / "rec_0001.c").write_text(
        'void f_aaaaaa(Ctx *c);\nvoid f_111111(Ctx *RT_RESTRICT c) { (void)c; }\n',
        encoding="utf-8",
    )
    # Chunk defining only a cold function, plus a prototype for the hot and slow functions
    (gen_dir / "rec_0002.c").write_text(
        'void f_111111(Ctx *c);\nvoid f_222222(Ctx *c);\nvoid f_333333(Ctx *c) { (void)c; }\n',
        encoding="utf-8",
    )
    # Chunk defining a slow RT_OPTNONE function (and also a hot one: slow must win)
    (gen_dir / "rec_0003.c").write_text(
        'RT_OPTNONE static void fb_222222(Ctx *RT_RESTRICT c, int e) { (void)c; (void)e; }\n'
        'void f_111111(Ctx *c) { (void)c; }\n',
        encoding="utf-8",
    )
    (gen_dir / "functable.c").write_text("int ft = 0;\n", encoding="utf-8")
    (gen_dir / "imports_table.c").write_text("int imp = 0;\n", encoding="utf-8")
    (m1_dir / "m1_rec_0000.c").write_text("void m1_f_900000(Ctx *c) { (void)c; }\n", encoding="utf-8")
    (m1_dir / "m1_functable.c").write_text("int m1_ft = 0;\n", encoding="utf-8")
    (m1_dir / "m1_imports_table.c").write_text("int m1_imp = 0;\n", encoding="utf-8")


def _write_tier_lists(tier_dir: Path) -> dict[str, str]:
    tier_dir.mkdir(parents=True, exist_ok=True)
    (tier_dir / "hot_functions.txt").write_text(
        "# profiled hot functions\n0x111111  # main loop\n",
        encoding="utf-8",
    )
    (tier_dir / "slow_files.txt").write_text(
        "# oversized chunks\n222222\n",
        encoding="utf-8",
    )
    return {"hot_functions": "hot_functions.txt", "slow_files": "slow_files.txt"}


def _collect_tier_flags(builder, argv: list[str], tier_dir: Path, tier_cfg: dict[str, str]) -> dict[str, tuple[list[str], str]]:
    recorded: dict[str, tuple[list[str], str]] = {}

    def record_compile(job):
        _, flags, src, _, _, _, *rest = job
        recorded[Path(src).name] = (list(flags), rest[0] if rest else "")
        return (src, 0, "", rest[0] if rest else "")

    def touch_output(cmd, **_):
        Path(cmd[cmd.index("-o") + 1]).write_bytes(b"ok")
        return subprocess.CompletedProcess(cmd, 0, "")

    loaded_tiers = builder.load_target_tiers(str(tier_dir), tier_cfg)
    with (
        mock.patch.object(sys, "argv", argv),
        mock.patch.object(builder, "load_target_tiers", return_value=loaded_tiers),
        mock.patch.object(builder, "compile_one", record_compile),
        mock.patch.object(subprocess, "check_call"),
        mock.patch.object(subprocess, "check_output", return_value=""),
        mock.patch.object(subprocess, "run", touch_output),
    ):
        rc = builder.main()
        if rc != 0:
            raise AssertionError(f"{builder.__name__}.main() exited with {rc}")
    return recorded


class TestTieredCompile(unittest.TestCase):
    def _assert_all_three_tiers(self, recorded: dict[str, tuple[list[str], str]]) -> None:
        hot_flags, hot_note = recorded["rec_0001.c"]
        self.assertIn("-O3", hot_flags)
        self.assertNotIn("-O2", hot_flags)
        self.assertNotIn("-O1", hot_flags)
        self.assertNotIn("-O0", hot_flags)
        self.assertEqual(hot_note, "O3(hot)")

        cold_flags, cold_note = recorded["rec_0002.c"]
        self.assertIn(build_wzm.BASELINE_OPT_FLAG, cold_flags)
        self.assertEqual(cold_note, "")

        slow_flags, slow_note = recorded["rec_0003.c"]
        self.assertEqual(build_wzm.extract_opt_flag(slow_flags), build_wzm.SLOW_OPT_FLAG)
        self.assertEqual(slow_note, build_wzm.SLOW_OPT_FLAG[1:] + "(slow)")

        m1_flags, m1_note = recorded["m1_rec_0000.c"]
        self.assertIn("-O2", m1_flags)
        self.assertEqual(m1_note, "O2(m1)")

    def test_heavy_files_are_not_compiled_together(self):
        jobs = [(f"rec_{i}.c", "O1(slow)" if i < 3 else "O1(large)" if i == 3 else "") for i in range(23)]
        spread = build_wzm.spread_heavy_jobs(jobs)
        self.assertEqual(sorted(spread), sorted(jobs))
        self.assertEqual([i for i, job in enumerate(spread) if job[1]], [0, 5, 10, 15])
        self.assertEqual(build_wzm.spread_heavy_jobs(jobs[4:]), jobs[4:])

    def test_helpers_resolve_hot_baseline_slow_and_oversized(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tier_cfg = _write_tier_lists(root / "tiers")
            hot, slow = build_wzm.load_target_tiers(str(root / "tiers"), tier_cfg)
            self.assertEqual(hot, frozenset({0x111111}))
            self.assertEqual(slow, frozenset({0x222222}))

            gen = root / "gen"
            _write_synthetic_chunks(gen, root / "gen_m1")
            oversized = gen / "rec_0004.c"
            oversized.write_text("void f_444444(Ctx *c) { (void)c; }\n" + "/*x*/" * 40, encoding="utf-8")

            base = ["-w", "-O1"]
            f_hot, n_hot = build_wzm.resolve_chunk_opt_flags(str(gen / "rec_0001.c"), base, hot, slow)
            f_cold, n_cold = build_wzm.resolve_chunk_opt_flags(str(gen / "rec_0002.c"), base, hot, slow)
            f_slow, n_slow = build_wzm.resolve_chunk_opt_flags(str(gen / "rec_0003.c"), base, hot, slow)
            f_big, n_big = build_wzm.resolve_chunk_opt_flags(
                str(oversized), base, hot, slow, large_bytes=100
            )

            self.assertEqual((f_hot, n_hot), (["-w", "-O3"], "O3(hot)"))
            self.assertEqual((f_cold, n_cold), (["-w", "-O1"], ""))
            self.assertEqual((f_slow, n_slow), (["-w", build_wzm.SLOW_OPT_FLAG], build_wzm.SLOW_OPT_FLAG[1:] + "(slow)"))
            self.assertEqual((f_big, n_big), (["-w", build_wzm.SLOW_OPT_FLAG], build_wzm.SLOW_OPT_FLAG[1:] + "(large)"))

    def test_objects_are_reused_by_content_not_by_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "rec_0001.c"
            dst = root / "gen_rec_0001.c.o"
            src.write_text("void f_111111(Ctx *c) { (void)c; }\n", encoding="utf-8")

            def compile_with(flags, deps="headers"):
                with mock.patch.object(subprocess, "run", side_effect=lambda cmd, **_: (dst.write_bytes(b"obj"), subprocess.CompletedProcess(cmd, 0, ""))[1]):
                    return build_wzm.compile_one(("clang", flags, str(src), str(dst), True, deps, "built"))[3]

            self.assertEqual(compile_with(["-O2", "-I", "/old/place"]), "built")
            os.utime(src)  # an update rewrites the file with the same contents
            self.assertEqual(compile_with(["-O2", "-I", "/new/place"]), "cached")
            self.assertEqual(compile_with(["-O1"]), "built")
            self.assertEqual(compile_with(["-O1"], deps="other headers"), "built")
            src.write_text("void f_111111(Ctx *c) { c->x[0] = 1; }\n", encoding="utf-8")
            os.utime(src, (1000, 1000))  # older than the object, as files unpacked from an archive are
            self.assertEqual(compile_with(["-O1"], deps="other headers"), "built")

    def test_build_452_macos_applies_all_three_tiers(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tr = root / "translated"
            _write_synthetic_chunks(tr / "gen", tr / "gen_m1")
            tier_cfg = _write_tier_lists(root / "tiers")
            out = root / "build"
            argv = [
                "build_452_macos.py",
                "--translated", str(tr),
                "--bins", str(root),
                "--out", str(out),
                "--jobs", "1",
            ]
            recorded = _collect_tier_flags(build_452_macos, argv, root / "tiers", tier_cfg)
            self._assert_all_three_tiers(recorded)

    def test_build_wzm_applies_all_three_tiers(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out = root / "out"
            _write_synthetic_chunks(out / "translated" / "gen", out / "translated" / "gen_m1")
            tier_cfg = _write_tier_lists(root / "tiers")
            argv = [
                "build_wzm.py",
                "--apk", str(root),
                "--out", str(out),
                "--skip-translate",
                "--jobs", "1",
            ]
            with (
                mock.patch.object(build_wzm, "find_tool", lambda name, _: name),
                mock.patch.object(build_wzm.target_detect, "inspect_input", return_value={"matched_target": "4.5.2"}),
                mock.patch.object(build_wzm, "extract_bundle", return_value=[]),
                mock.patch.object(build_wzm, "apply_code_patches"),
                mock.patch.object(build_wzm, "setup_run_dir"),
            ):
                recorded = _collect_tier_flags(build_wzm, argv, root / "tiers", tier_cfg)
            self._assert_all_three_tiers(recorded)

    def test_tier_scan_cache_reuses_defined_addrs_and_refreshes_on_change(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gen = root / "gen"
            obj = root / "obj"
            obj.mkdir()
            _write_synthetic_chunks(gen, root / "gen_m1")
            srcs = [str(gen / "rec_0001.c"), str(gen / "rec_0002.c")]

            _, _, counts1 = build_wzm.plan_translated_jobs(
                "clang", ["-O1"], srcs, str(obj), hot_addrs=frozenset({0x111111}), max_workers=1
            )
            self.assertEqual(counts1["hot"], 1)
            self.assertTrue((obj / "tier_scan_cache.json").is_file())

            # Second pass with different hot_addrs must not re-read unchanged C chunks
            with mock.patch.object(build_wzm, "scan_defined_addrs", side_effect=AssertionError("unexpected rescan")):
                _, _, counts2 = build_wzm.plan_translated_jobs(
                    "clang", ["-O1"], srcs, str(obj), hot_addrs=frozenset({0x333333}), max_workers=1
                )
            self.assertEqual(counts2["hot"], 1)

            # Mutating rec_0001.c invalidates its cache entry and picks up the new function address
            (gen / "rec_0001.c").write_text("void f_444444(Ctx *c) { (void)c; }\n", encoding="utf-8")
            _, _, counts3 = build_wzm.plan_translated_jobs(
                "clang", ["-O1"], srcs, str(obj), hot_addrs=frozenset({0x444444}), max_workers=1
            )
            self.assertEqual(counts3["hot"], 1)

    def test_shipped_target_tier_lists_load_cleanly(self):
        t452_dir = REPO / "targets" / "4.5.2"
        t452_cfg = json.loads((t452_dir / "target.json").read_text(encoding="utf-8"))
        hot_452, slow_452 = build_wzm.load_target_tiers(str(t452_dir), t452_cfg)
        self.assertIn(0x459D960, hot_452)
        self.assertGreaterEqual(len(slow_452), 10)
        self.assertIn(0x116537C, slow_452)
        self.assertIn(0x36CD02C, slow_452)

        t310_dir = REPO / "targets" / "3.10"
        t310_cfg = json.loads((t310_dir / "target.json").read_text(encoding="utf-8"))
        hot_310, slow_310 = build_wzm.load_target_tiers(str(t310_dir), t310_cfg)
        self.assertGreater(len(hot_310), 50)
        self.assertGreater(len(slow_310), 0)

    def test_sl_sites_pre_indexed_translates_before_load(self):
        import types

        sys.path.insert(0, str(REPO / "recompiler"))
        import arm64rec

        elf = types.SimpleNamespace(
            fdes=lambda: (),
            symtab_funcs=lambda: (),
            dynsyms=lambda: (),
            sections=(),
            text=(0, 0x10000000),
            rodata_read=lambda _a, _n: None,
        )
        tr = arm64rec.Translator(elf, [(0x3C8C650, 0x3C8F384)], {})
        tr.sl_sites = {0x3C8F37C: 22, 0x3C8D53C: 9, 0x3C8C650: 0}
        tr.sl_sites_done = set()
        insns = [
            (0x3C8C650, "add", "x0, x26, #0x14"),
            (0x3C8D53C, "ldr", "w8, [x9], #0x14"),
            (0x3C8F37C, "ldrb", "w8, [x22, #0x14]!"),
            (0x3C8F380, "ret", ""),
        ]
        _, body = tr.translate_function(0x3C8C650, 0x3C8F384, insns)
        by_addr = {a: " ".join(ls) for a, ls in body}

        # Pre-indexed load translates ea_ BEFORE ld8(ea_) so both loaded byte and writeback reg see external text
        self.assertIn("ea_ = rt_sl_translate((R22 + (uint64_t)(int64_t)20));", by_addr[0x3C8F37C])
        self.assertNotIn("R22 = rt_sl_translate(R22);", by_addr[0x3C8F37C])
        # Post-indexed load reads header at node+0 first, then translates written-back R9 (node+0x14)
        self.assertIn("R9 = rt_sl_translate(R9);", by_addr[0x3C8D53C])
        # Direct add translates destination register R0
        self.assertIn("R0 = rt_sl_translate(R0);", by_addr[0x3C8C650])


if __name__ == "__main__":
    unittest.main()
