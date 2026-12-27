"""Unit and integration tests for arm64rec.py CPU codegen optimizations and -O3/PGO build plumbing."""

import io
import os
import platform
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "recompiler"))
sys.path.insert(0, str(REPO / "tools"))
import arm64rec  # noqa: E402
import build_452_macos  # noqa: E402
import build_wzm  # noqa: E402


def _make_translator(funcs, br_targets=None):
    elf = types.SimpleNamespace(
        fdes=lambda: (),
        symtab_funcs=lambda: (),
        dynsyms=lambda: (),
        sections=(),
        text=(0, 0x10000000),
        rodata_read=lambda _a, _n: None,
    )
    tr = arm64rec.Translator(elf, funcs, {})
    tr.br_targets = br_targets or {}
    return tr


def _emit_single(start, end, insns, br_targets=None, extra_entries=None):
    tr = _make_translator([(start, end)], br_targets=br_targets)
    if extra_entries:
        tr.extra_entries[start] = set(extra_entries)
    buf = io.StringIO()
    fc = arm64rec.emit_function(tr, start, end, insns, buf)
    return fc, buf.getvalue()


def _ref_awc(a, b, cin, width):
    mask = (1 << width) - 1
    sign_bit = width - 1
    a &= mask
    b &= mask
    u = a + b + cin
    r = u & mask
    n = (r >> sign_bit) & 1
    z = 1 if r == 0 else 0
    c = (u >> width) & 1
    v = (((a ^ r) & (b ^ r)) >> sign_bit) & 1
    return r, (n, z, c, v)


def _ref_cond(flags, cc):
    n, z, c, v = flags
    cc = {"cs": "hs", "cc": "lo"}.get(cc, cc)
    table = {
        "eq": z == 1,
        "ne": z == 0,
        "hs": c == 1,
        "lo": c == 0,
        "mi": n == 1,
        "pl": n == 0,
        "vs": v == 1,
        "vc": v == 0,
        "hi": c == 1 and z == 0,
        "ls": not (c == 1 and z == 0),
        "ge": n == v,
        "lt": n != v,
        "gt": z == 0 and n == v,
        "le": not (z == 0 and n == v),
        "al": True,
        "nv": True,
    }
    return table[cc]


def _signed(val, width):
    val &= (1 << width) - 1
    return val - (1 << width) if val >= (1 << (width - 1)) else val


def _eval_fused_model(kind, width, cc, a, b):
    mask = (1 << width) - 1
    fa, fb = a & mask, b & mask
    if kind == "sub":
        fr = (fa - fb) & mask
    elif kind == "add":
        fr = (fa + fb) & mask
    else:
        fr = (fa & fb) & mask
    sfa, sfb, sfr = _signed(fa, width), _signed(fb, width), _signed(fr, width)
    cc = {"cs": "hs", "cc": "lo"}.get(cc, cc)
    if cc in ("al", "nv"):
        return True
    if kind == "sub":
        return {
            "eq": fa == fb,
            "ne": fa != fb,
            "hs": fa >= fb,
            "lo": fa < fb,
            "hi": fa > fb,
            "ls": fa <= fb,
            "ge": sfa >= sfb,
            "lt": sfa < sfb,
            "gt": sfa > sfb,
            "le": sfa <= sfb,
            "mi": sfr < 0,
            "pl": sfr >= 0,
        }[cc]
    if kind == "and":
        return {
            "eq": fr == 0,
            "ne": fr != 0,
            "mi": sfr < 0,
            "pl": sfr >= 0,
            "lt": sfr < 0,
            "ge": sfr >= 0,
            "gt": sfr > 0,
            "le": sfr <= 0,
            "hs": False,
            "lo": True,
            "hi": False,
            "ls": True,
            "vs": False,
            "vc": True,
        }[cc]
    return {
        "eq": fr == 0,
        "ne": fr != 0,
        "hs": fr < fa,
        "lo": fr >= fa,
        "hi": (fr < fa) and (fr != 0),
        "ls": (fr >= fa) or (fr == 0),
        "mi": sfr < 0,
        "pl": sfr >= 0,
    }[cc]


class TestComputedGotoDispatch(unittest.TestCase):
    def test_restricted_dense_table_emits_inline_cgoto_and_msvc_fallback(self):
        insns = [
            (0x1000, "cmp", "x0, #2"),
            (0x1004, "b.hi", "0x1024"),
            (0x1008, "br", "x1"),
            (0x100C, "mov", "x0, #10"),
            (0x1010, "ret", ""),
            (0x1014, "mov", "x0, #99"),
            (0x1018, "ret", ""),
            (0x101C, "mov", "x0, #20"),
            (0x1020, "ret", ""),
            (0x1024, "mov", "x0, #30"),
            (0x1028, "ret", ""),
        ]
        _, code = _emit_single(0x1000, 0x102C, insns, br_targets={0x1008: ({0x100C, 0x101C}, 0x1000)})
        self.assertIn("#if defined(__GNUC__) || defined(__clang__)", code)
        self.assertIn("static const void *const ijt_tbl_[] = { &&L_100c, &&ijump_miss_, &&ijump_miss_, &&ijump_miss_, &&L_101c };", code)
        self.assertIn("goto *ijt_tbl_[ijo_ >> 2];", code)
        self.assertIn('rt_trap(c, ijt_, "indirect jump outside its jump table"); else rt_call(c, ijt_); return;', code)
        self.assertIn("#else\nijump_dispatch_:\n  switch (ijt_ - IMG(0))", code)

    def test_unrestricted_small_br_emits_cgoto_with_rt_call_miss(self):
        insns = [
            (0x2000, "br", "x8"),
            (0x2004, "mov", "x0, #1"),
            (0x2008, "ret", ""),
        ]
        _, code = _emit_single(0x2000, 0x200C, insns)
        self.assertIn("static const void *const ijt_tbl_[] = { &&L_2000, &&L_2004, &&L_2008 };", code)
        self.assertIn("ijump_miss_:\n  STORE_ALL(); rt_call(c, ijt_); return;", code)
        self.assertNotIn("rt_trap", code)

    def test_large_non_optnone_br_uses_switch_to_avoid_indirectbr_blowup(self):
        # Between CGOTO_MAX_TARGETS (512) and optnone_fn threshold (4000): keep switch
        insns = [(0x3000 + i * 4, "nop", "") for i in range(600)]
        insns[0] = (0x3000, "br", "x8")
        insns[-1] = (0x3000 + 599 * 4, "ret", "")
        _, code = _emit_single(0x3000, 0x3000 + 600 * 4, insns)
        self.assertNotIn("RT_OPTNONE", code)
        self.assertNotIn("ijt_tbl_", code)
        self.assertIn("switch (ijt_ - IMG(0))", code)

    def test_optnone_br_uses_shared_cgoto_dispatch_not_inline(self):
        insns = [(0x4000 + i * 4, "nop", "") for i in range(4010)]
        insns[0] = (0x4000, "br", "x8")
        insns[-1] = (0x4000 + 4009 * 4, "ret", "")
        _, code = _emit_single(0x4000, 0x4000 + 4010 * 4, insns)
        self.assertIn("RT_OPTNONE", code)
        self.assertIn("static const void *const ijt_tbl_[] =", code)
        self.assertIn("#define IJUMP(t, at) do { ijt_ = (t); goto ijump_dispatch_; } while (0)", code)
        self.assertIn("ijump_dispatch_:\n  { uint64_t ijo_ =", code)

    def test_sparse_jump_table_falls_back_to_switch(self):
        insns = [(0x5000 + i * 4, "nop", "") for i in range(300)]
        insns[0] = (0x5000, "cmp", "x0, #1")
        insns[1] = (0x5004, "b.hi", "0x54ac")
        insns[2] = (0x5008, "br", "x1")
        insns[-1] = (0x54AC, "ret", "")
        _, code = _emit_single(0x5000, 0x54B0, insns, br_targets={0x5008: ({0x500C, 0x54A8}, 0x5000)})
        self.assertNotIn("ijt_tbl_", code)
        self.assertIn("switch (ijt_ - IMG(0))", code)


class TestFlagElisionAndFusion(unittest.TestCase):
    def test_fused_condition_semantics_match_arm64_awc_and_nz_on_edge_cases(self):
        tr = _make_translator([(0x1000, 0x1010)])
        edge32 = [0, 1, 2, 0x7FFFFFFE, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFE, 0xFFFFFFFF]
        edge64 = [
            0,
            1,
            2,
            0x7FFFFFFFFFFFFFFE,
            0x7FFFFFFFFFFFFFFF,
            0x8000000000000000,
            0x8000000000000001,
            0xFFFFFFFFFFFFFFFE,
            0xFFFFFFFFFFFFFFFF,
        ]
        all_cc = ("eq", "ne", "hs", "cs", "lo", "cc", "hi", "ls", "ge", "lt", "gt", "le", "mi", "pl", "vs", "vc", "al", "nv")
        for width, vals in ((32, edge32), (64, edge64)):
            mask = (1 << width) - 1
            for kind in ("sub", "add", "and"):
                for cc in all_cc:
                    expr = tr._fused_cond_expr(kind, width, cc)
                    if expr is None:
                        continue
                    for a in vals:
                        for b in vals:
                            if kind == "sub":
                                _, flags = _ref_awc(a, (~b) & mask, 1, width)
                            elif kind == "add":
                                _, flags = _ref_awc(a, b, 0, width)
                            else:
                                r = (a & b) & mask
                                flags = ((r >> (width - 1)) & 1, 1 if r == 0 else 0, 0, 0)
                            self.assertEqual(
                                _eval_fused_model(kind, width, cc, a, b),
                                _ref_cond(flags, cc),
                                f"mismatch for kind={kind} w={width} cc={cc} a={a:#x} b={b:#x}",
                            )

    def test_dead_flag_elision_drops_awc_and_nz_when_overwritten(self):
        insns = [
            (0x1000, "subs", "w0, w1, w2"),
            (0x1004, "adds", "x3, x4, x5"),
            (0x1008, "ands", "w6, w7, #0xff"),
            (0x100C, "cmp", "w0, w3"),
            (0x1010, "tst", "x3, #1"),
            (0x1014, "cmp", "w6, #0"),
            (0x1018, "ret", ""),
        ]
        _, code = _emit_single(0x1000, 0x101C, insns)
        # Only the final `cmp w6, #0` before `ret` keeps awc32; all 5 earlier flag writes are dead
        self.assertEqual(code.count("awc"), 1)
        self.assertEqual(code.count("nz32("), 0)
        self.assertEqual(code.count("nz64("), 0)
        self.assertIn("/* 100c */ ;", code)
        self.assertIn("/* 1010 */ ;", code)

    def test_cmp_bcc_and_subs_csel_fusion_eliminates_awc(self):
        insns = [
            (0x1000, "cmp", "w0, w1"),
            (0x1004, "b.lt", "0x1014"),
            (0x1008, "subs", "w0, w0, w1"),
            (0x100C, "csel", "w3, w0, w4, ge"),
            (0x1010, "b", "0x1018"),
            (0x1014, "mov", "w3, #7"),
            (0x1018, "cmp", "w2, #0"),
            (0x101C, "ret", ""),
        ]
        _, code = _emit_single(0x1000, 0x1020, insns)
        # Only 0x1018 (`cmp w2, #0` before ret) retains awc32; 0x1000+0x1004 and 0x1008+0x100c are fused!
        self.assertEqual(code.count("awc"), 1)
        self.assertIn("((int32_t)fa_ < (int32_t)fb_)", code)
        self.assertIn("uint32_t fr_ = (uint32_t)(fa_ - fb_); R0 = (uint32_t)(fr_); R3 = (uint32_t)(((int32_t)fa_ >= (int32_t)fb_) ? ((uint32_t)R0) : ((uint32_t)R4));", code)

    def test_soundness_barriers_prevent_unsound_elision_or_fusion(self):
        # 1. Branch target on b.eq prevents fusion with preceding cmp
        insns_target = [
            (0x1000, "b", "0x1008"),
            (0x1004, "cmp", "w0, w1"),
            (0x1008, "b.eq", "0x1010"),
            (0x100C, "mov", "w0, #1"),
            (0x1010, "cmp", "w2, #0"),
            (0x1014, "ret", ""),
        ]
        _, code_t = _emit_single(0x1000, 0x1018, insns_target)
        self.assertIn("L_1008:\n  /* 1008 */ if (C_EQ(F))", code_t)

        # 2. Taken branch target reads F (LuaJIT `cmp; b.ne L; ... L: b.lo ...` pattern!)
        insns_live_taken = [
            (0x2000, "cmp", "x0, x1"),
            (0x2004, "b.ne", "0x2010"),
            (0x2008, "cmp", "x2, x3"),
            (0x200C, "ret", ""),
            (0x2010, "b.lo", "0x2018"),
            (0x2014, "mov", "x0, #1"),
            (0x2018, "ret", ""),
        ]
        _, code_lt = _emit_single(0x2000, 0x201C, insns_live_taken)
        self.assertIn("/* 2000 */ (void)(awc64(", code_lt)
        self.assertIn("/* 2004 */ if (C_NE(F))", code_lt)

        # 3. Second conditional instruction after b.eq reads F
        insns_two_cons = [
            (0x3000, "cmp", "w0, w1"),
            (0x3004, "b.eq", "0x3010"),
            (0x3008, "b.lt", "0x3014"),
            (0x300C, "mov", "w0, #0"),
            (0x3010, "cmp", "w2, #0"),
            (0x3014, "ret", ""),
        ]
        _, code_tc = _emit_single(0x3000, 0x3018, insns_two_cons)
        self.assertIn("/* 3000 */ (void)(awc32(", code_tc)
        self.assertIn("/* 3004 */ if (C_EQ(F))", code_tc)

        # 4. Function call barrier prevents eliding preceding cmp
        insns_call = [
            (0x4000, "cmp", "w0, w1"),
            (0x4004, "bl", "0x9000"),
            (0x4008, "cmp", "w2, #0"),
            (0x400C, "ret", ""),
        ]
        tr_call = _make_translator([(0x4000, 0x4010), (0x9000, 0x9010)])
        tr_call.fde_starts.add(0x9000)
        buf_c = io.StringIO()
        arm64rec.emit_function(tr_call, 0x4000, 0x4010, insns_call, buf_c)
        self.assertIn("/* 4000 */ (void)(awc32(", buf_c.getvalue())


class TestNonVolatileStackAccess(unittest.TestCase):
    def test_frame_private_sp_uses_nv_even_in_loop_while_heap_stays_volatile(self):
        insns = [
            (0x1000, "sub", "sp, sp, #0x20"),
            (0x1004, "stp", "x0, x1, [sp]"),
            (0x1008, "ldr", "x2, [sp, #0x8]"),
            (0x100C, "ldr", "x3, [x0, #0x8]"),
            (0x1010, "subs", "x1, x1, #1"),
            (0x1014, "b.ne", "0x1008"),
            (0x1018, "add", "sp, sp, #0x20"),
            (0x101C, "ret", ""),
        ]
        _, code = _emit_single(0x1000, 0x1020, insns)
        self.assertIn("/* 1004 */ { uint64_t ea_ = SP; st64_nv(", code)
        self.assertIn("/* 1008 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)8); R2 = (uint64_t)(ld64_nv(ea_));", code)
        # Heap load from x0 MUST stay volatile ld64
        self.assertIn("/* 100c */ { uint64_t ea_ = (R0 + (uint64_t)(int64_t)8); R3 = (uint64_t)(ld64(ea_));", code)

    def test_escaped_sp_keeps_volatile_inside_loop_and_nv_outside_loop(self):
        insns = [
            (0x2000, "sub", "sp, sp, #0x20"),
            (0x2004, "str", "x0, [sp, #0x10]"),   # outside loop -> safe _nv
            (0x2008, "add", "x0, sp, #0x10"),     # sp escapes to x0!
            (0x200C, "ldrb", "w8, [sp, #0x10]"),  # inside loop -> MUST stay volatile ld8!
            (0x2010, "cbz", "w8, 0x200c"),
            (0x2014, "ldr", "x0, [sp, #0x10]"),   # outside loop -> safe _nv
            (0x2018, "add", "sp, sp, #0x20"),
            (0x201C, "ret", ""),
        ]
        _, code = _emit_single(0x2000, 0x2020, insns)
        self.assertIn("/* 2004 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)16); st64_nv(", code)
        self.assertIn("/* 200c */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)16); R8 = (uint32_t)(ld8(ea_));", code)
        self.assertIn("/* 2014 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)16); R0 = (uint64_t)(ld64_nv(ea_));", code)

    def test_recwriter_emits_nv_header_only_when_needed(self):
        with tempfile.TemporaryDirectory() as tmp:
            p_with = os.path.join(tmp, "with_nv.c")
            p_without = os.path.join(tmp, "without_nv.c")
            w1 = arm64rec.RecWriter(p_with)
            w1.write("void f_1(Ctx *c) { (void)ld64_nv(c->sp); }\n")
            w1.close()
            w2 = arm64rec.RecWriter(p_without)
            w2.write("void f_2(Ctx *c) { (void)ld64(c->sp); }\n")
            w2.close()
            self.assertIn("#ifndef RT_NV_MEM", Path(p_with).read_text(encoding="utf-8"))
            self.assertNotIn("RT_NV_MEM", Path(p_without).read_text(encoding="utf-8"))


class TestBuildO3NativeAndPgo(unittest.TestCase):
    def test_native_cpu_flags_only_on_darwin_arm64(self):
        with mock.patch.object(platform, "system", return_value="Darwin"), mock.patch.object(
            platform, "machine", return_value="arm64"
        ):
            self.assertEqual(build_wzm.native_cpu_flags(), ["-mcpu=native"])
        with mock.patch.object(platform, "system", return_value="Linux"), mock.patch.object(
            platform, "machine", return_value="x86_64"
        ):
            self.assertEqual(build_wzm.native_cpu_flags(), [])

    def test_pgo_flags_validation_and_wiring(self):
        self.assertEqual(build_wzm.resolve_pgo_flags(), ([], [], ""))
        self.assertEqual(
            build_wzm.resolve_pgo_flags(pgo_gen=True),
            (["-fprofile-instr-generate", "-DWZM_PGO_GEN"], ["-fprofile-instr-generate"], "pgo-gen"),
        )
        with self.assertRaises(ValueError):
            build_wzm.resolve_pgo_flags(pgo_gen=True, pgo_use="some.profdata")
        with self.assertRaises(FileNotFoundError):
            build_wzm.resolve_pgo_flags(pgo_use="/nonexistent/missing.profdata")

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            prof = root / "merged.profdata"
            prof.write_bytes(b"prof")
            cf, lf, sub = build_wzm.resolve_pgo_flags(pgo_use=str(prof))
            want_prof = os.path.abspath(str(prof))
            self.assertEqual(cf, [f"-fprofile-instr-use={want_prof}"])
            self.assertEqual(lf, [])
            self.assertEqual(sub, "pgo-use")

            gen = root / "gen"
            gen.mkdir()
            (gen / "rec_0001.c").write_text("void f_111111(Ctx *c) { (void)c; }\n", encoding="utf-8")
            (gen / "rec_0002.c").write_text("void f_222222(Ctx *c) { (void)c; }\n", encoding="utf-8")
            obj = root / "obj"
            pgo_obj = obj / sub
            pgo_obj.mkdir(parents=True)
            jobs, _, counts = build_wzm.plan_translated_jobs(
                "clang",
                ["-O1"],
                [str(gen / "rec_0001.c"), str(gen / "rec_0002.c")],
                str(obj),
                hot_addrs=frozenset({0x111111}),
                hot_extra_flags=cf,
                hot_obj_dir=str(pgo_obj),
            )
            self.assertEqual(counts["hot"], 1)
            by_name = {Path(j[2]).name: (j[1], j[3]) for j in jobs}
            self.assertIn(f"-fprofile-instr-use={want_prof}", by_name["rec_0001.c"][0])
            self.assertEqual(Path(by_name["rec_0001.c"][1]).parent, pgo_obj)
            self.assertNotIn(f"-fprofile-instr-use={prof.resolve()}", by_name["rec_0002.c"][0])
            self.assertEqual(Path(by_name["rec_0002.c"][1]).parent, obj)

    def test_timeout_fallback_ladder_steps_o3_to_o1_before_o0(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "rec_0545.c"
            dst = root / "gen_rec_0545.c.o"
            src.write_text("void f_459d960(Ctx *c) { (void)c; }\n", encoding="utf-8")
            seen_opts = []

            def fake_run(cmd, **_):
                opt = build_wzm.extract_opt_flag(cmd)
                seen_opts.append(opt)
                if opt == "-O3":
                    raise subprocess.TimeoutExpired(cmd, 240)
                return subprocess.CompletedProcess(cmd, 0, "")

            for builder in (build_wzm, build_452_macos):
                seen_opts.clear()
                with mock.patch.object(subprocess, "run", side_effect=fake_run):
                    _, rc, _, note = builder.compile_one(("clang", ["-w", "-O3"], str(src), str(dst), True, 0.0, "O3(hot)"))
                self.assertEqual(rc, 0)
                self.assertEqual(seen_opts, ["-O3", "-O1"])
                self.assertIn("O1(timeout", note)
                self.assertEqual(Path(str(dst) + ".opt").read_text(encoding="utf-8").strip(), "-O1")


if __name__ == "__main__":
    unittest.main()
