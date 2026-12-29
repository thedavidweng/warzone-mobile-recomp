"""Unit and integration tests for arm64rec.py CPU codegen optimizations and -O3/PGO build plumbing."""

import ast
import hashlib
import io
import operator
import os
import platform
import re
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
import build_wzm  # noqa: E402
import reglive  # noqa: E402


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


_CMP_OPS = {
    ast.Eq: operator.eq,
    ast.NotEq: operator.ne,
    ast.Lt: operator.lt,
    ast.LtE: operator.le,
    ast.Gt: operator.gt,
    ast.GtE: operator.ge,
}


def _eval_c_cond(expr, width, fa, fb, fr):
    """Evaluate the actual emitted C condition string returned by _fused_cond_expr."""
    mask = (1 << width) - 1
    py_expr = (
        expr.replace("(int32_t)", "_s32(")
        .replace("(int64_t)", "_s64(")
        .replace("&&", " and ")
        .replace("||", " or ")
    )
    py_expr = re.sub(r"(_s(?:32|64)\()([a-z_]+)", r"\1\2)", py_expr)
    names = {"fa_": fa & mask, "fb_": fb & mask, "fr_": fr & mask}
    tree = ast.parse(py_expr, mode="eval")

    def walk(node):
        if isinstance(node, ast.Expression):
            return walk(node.body)
        if isinstance(node, ast.Constant) and isinstance(node.value, int):
            return node.value
        if isinstance(node, ast.Name) and node.id in names:
            return names[node.id]
        if isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and len(node.args) == 1:
            if node.func.id == "_s32":
                return _signed(walk(node.args[0]), 32)
            if node.func.id == "_s64":
                return _signed(walk(node.args[0]), 64)
        if isinstance(node, ast.Compare) and len(node.ops) == 1 and len(node.comparators) == 1:
            return _CMP_OPS[type(node.ops[0])](walk(node.left), walk(node.comparators[0]))
        if isinstance(node, ast.BoolOp):
            vals = [bool(walk(v)) for v in node.values]
            return all(vals) if isinstance(node.op, ast.And) else any(vals)
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
            return not bool(walk(node.operand))
        raise AssertionError(f"Unsupported C condition AST in {expr!r}: {ast.dump(node)}")

    return bool(walk(tree))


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

    def test_listed_targets_limit_the_dispatch_of_a_sparse_function(self):
        insns = [(0x2000 + i * 4, "nop", "") for i in range(1000)]
        insns[10] = (0x2028, "br", "x8")
        insns[-1] = (0x2000 + 999 * 4, "ret", "")
        tr = _make_translator([(0x2000, 0x2000 + 4000)])
        tr.listed_br_targets[0x2000] = {0x2000, 0x2100}
        buf = io.StringIO()
        arm64rec.emit_function(tr, 0x2000, 0x2000 + 4000, insns, buf)
        code = buf.getvalue()
        self.assertEqual(code.count("\nL_"), 2)
        self.assertIn("goto *ijt_tbl_[ijo_ >> 2];", code)
        self.assertIn("indirect jump outside its jump table", code)

    def test_unrestricted_small_br_emits_cgoto_with_rt_call_miss(self):
        insns = [
            (0x2000, "eor", "x9, x0, x1"),
            (0x2004, "br", "x9"),
            (0x2008, "ret", ""),
        ]
        _, code = _emit_single(0x2000, 0x200C, insns)
        self.assertIn("static const void *const ijt_tbl_[] = { &&L_2000, &&L_2004, &&L_2008 };", code)
        self.assertIn("ijump_miss_:\n  STORE_ALL(); rt_call(c, ijt_); return;", code)
        self.assertNotIn("rt_trap", code)

    def test_br_through_an_argument_is_a_tail_call(self):
        insns = [(0x2000, "br", "x8"), (0x2004, "mov", "x0, #1"), (0x2008, "ret", "")]
        _, code = _emit_single(0x2000, 0x200C, insns)
        self.assertNotIn("ijt_tbl_", code)
        self.assertIn("else rt_call(c, ijt_); return;", code)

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
                                r, flags = _ref_awc(a, (~b) & mask, 1, width)
                            elif kind == "add":
                                r, flags = _ref_awc(a, b, 0, width)
                            else:
                                r = (a & b) & mask
                                flags = ((r >> (width - 1)) & 1, 1 if r == 0 else 0, 0, 0)
                            self.assertEqual(
                                _eval_c_cond(expr, width, a, b, r),
                                _ref_cond(flags, cc),
                                f"mismatch for kind={kind} w={width} cc={cc} expr={expr!r} a={a:#x} b={b:#x}",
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

    def test_cmp_fcsel_and_tst_bls_preserve_aarch64_pstate_nzcv_semantics(self):
        # AArch64 FCSEL reads PSTATE.NZCV (shared with integer CMP); TST sets C=0 so LS (!(C && !Z)) is always true.
        insns = [
            (0x1000, "cmp", "w0, w1"),
            (0x1004, "fcsel", "d0, d1, d2, eq"),
            (0x1008, "tst", "x0, #1"),
            (0x100C, "b.ls", "0x1014"),
            (0x1010, "mov", "x0, #0"),
            (0x1014, "cmp", "w2, #0"),
            (0x1018, "ret", ""),
        ]
        _, code = _emit_single(0x1000, 0x101C, insns)
        self.assertIn("V0 = vU64((fa_ == fb_) ? V1.d[0] : V2.d[0]);", code)
        self.assertIn("if (1) { goto L_1014; }", code)


class TestRegisterLiveness(unittest.TestCase):
    CALLER = [
        (0x1000, "stp", "x29, x30, [sp, #-0x20]!"),
        (0x1004, "str", "x19, [sp, #0x10]"),
        (0x1008, "mov", "x19, x0"),
        (0x100C, "mov", "x9, #7"),
        (0x1010, "mov", "x2, #5"),
        (0x1014, "bl", "0x2000"),
        (0x1018, "add", "x0, x0, x19"),
        (0x101C, "ldr", "x19, [sp, #0x10]"),
        (0x1020, "ldp", "x29, x30, [sp], #0x20"),
        (0x1024, "ret", ""),
    ]

    def emit_caller(self, callee, hooks=()):
        funcs = {(0x1000, 0x1028): self.CALLER, (0x2000, 0x2000 + 4 * len(callee)): callee}
        tr = _make_translator(list(funcs))
        summ = {}
        for (start, end), insns in funcs.items():
            plan = lambda brs, s=start, e=end, i=insns: arm64rec.br_plan(tr, s, e, i, brs, arm64rec.direct_targets(s, e, i))  # noqa: E731
            summ.update(reglive.summarize(tr, start, end, insns, False, plan))
        reads, after_calls, returned = reglive.close_c(tr, summ)
        may_read, changed = reglive.close_m(tr, summ, set(hooks), tr.listed_br_targets, reads)
        tr.live = reglive.Live(may_read, after_calls, returned, changed)
        buf = io.StringIO()
        arm64rec.emit_function(tr, 0x1000, 0x1028, self.CALLER, buf)
        code = buf.getvalue()
        macros = dict(re.findall(r"#define (\w+)\(\) (.*)", code))
        call = next(line for line in code.splitlines() if "f_2000(c)" in line)
        return re.sub(r"\b((?:ST|LD)_\d+_)\(\)", lambda m: macros[m.group(1)], call)

    def test_only_registers_the_callee_reads_are_written_back(self):
        call = self.emit_caller([(0x2000, "add", "x0, x0, x2"), (0x2004, "ret", "")])
        self.assertIn("c->x[2] = R2", call)
        self.assertNotIn("c->x[9] = R9", call)
        self.assertNotIn("LOAD_ALL", call)
        self.assertNotIn("R19 = c->x[19]", call)

    def test_a_callee_that_changes_a_saved_register_is_reloaded(self):
        call = self.emit_caller([(0x2000, "mov", "x19, #1"), (0x2004, "ret", "")])
        self.assertIn("R19 = c->x[19]", call)

    def test_a_store_that_moves_a_saved_register_is_a_change(self):
        for ops in ("x0, [x19], #8", "x0, [x19, #8]!"):
            call = self.emit_caller([(0x2000, "str", ops), (0x2004, "ret", "")])
            self.assertIn("R19 = c->x[19]", call)
        call = self.emit_caller([(0x2000, "str", "x0, [x19, #8]"), (0x2004, "ret", "")])
        self.assertNotIn("R19 = c->x[19]", call)

    def test_a_hooked_callee_gets_every_register(self):
        call = self.emit_caller([(0x2000, "add", "x0, x0, x2"), (0x2004, "ret", "")], hooks=[0x2000])
        self.assertIn("c->x[9] = R9", call)
        self.assertIn("R19 = c->x[19]", call)

    def summarize_unresolved_jump(self, address_instruction, entries=()):
        insns = [address_instruction, (0x2004, "br", "x8"), (0x2008, "add", "x0, x0, x9"), (0x200C, "ret", "")]
        tr = _make_translator([(0x2000, 0x2010)])
        tr.extra_entries = {0x2000: list(entries)}
        return reglive.summarize(tr, 0x2000, 0x2010, insns, False, lambda brs: (None, {}, None))[0x2000]

    def test_a_jump_through_a_pointer_may_stay_in_the_function(self):
        load = (0x2000, "ldr", "x8, [x1]")
        self.assertTrue(self.summarize_unresolved_jump(load, [0x2008])[0] & 1 << 9)
        self.assertFalse(self.summarize_unresolved_jump(load)[0] & 1 << 9)

    def test_an_unresolved_computed_jump_may_change_saved_registers(self):
        changed, saved = self.summarize_unresolved_jump((0x2000, "add", "x8, x8, x1"))[6:8]
        self.assertEqual(changed & ~saved, reglive.CS)

    def test_an_instruction_hook_sees_every_register(self):
        tr = _make_translator([(0x1000, 0x1028), (0x2000, 0x2008)])
        tr.insn_hooks = {0x1010}
        tr.live = reglive.Live({}, {}, {}, {})
        buf = io.StringIO()
        arm64rec.emit_function(tr, 0x1000, 0x1028, self.CALLER, buf)
        hook = next(line for line in buf.getvalue().splitlines() if "rt_insn_hook" in line)
        self.assertIn("STORE_ALL()", hook)
        self.assertIn("LOAD_ALL()", hook)


class TestJumpTableEntries(unittest.TestCase):
    def targets(self, load, extension, entry):
        base = 0x2020
        insns = [
            (0x2000, "and", "x8, x0, #0x0"),
            (0x2004, "adr", "x9, 0x100"),
            (0x2008, "adr", f"x11, {base:#x}"),
            (0x200C, load, "w10, [x9, x8]"),
            (0x2010, "add", f"x11, x11, {'x10' if extension.startswith('lsl') else 'w10'}, {extension} #2"),
            (0x2014, "br", "x11"),
        ] + [(a, "nop", "") for a in range(0x2018, 0x2500, 4)]
        tr = _make_translator([(0x2000, 0x2500)])
        tr.elf = types.SimpleNamespace(
            phdrs=[{"type": 1, "flags": 4, "va": 0, "filesz": 0x1000}],
            read=lambda _, n: bytes([entry]) * n,
        )
        return arm64rec.JtFlow(tr, 0x2000, 0x2500, insns, [0x2014]).solve()

    def test_an_extension_wider_than_the_entry_keeps_its_sign(self):
        self.assertEqual(self.targets("ldrb", "sxtw", 0xFF), {0x2014: {0x2020 + 0xFF * 4}})
        self.assertEqual(self.targets("ldrb", "sxtb", 0xFF), {0x2014: {0x2020 - 4}})
        self.assertEqual(self.targets("ldrsb", "sxtw", 0xFF), {0x2014: {0x2020 - 4}})


class TestNonVolatileStackAccess(unittest.TestCase):
    def test_frame_private_sp_uses_nv_within_allocated_frame_while_heap_stays_volatile(self):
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

    def test_pre_and_post_indexed_prologue_epilogue_track_frame_depth(self):
        insns = [
            (0x1100, "stp", "x29, x30, [sp, #-0x30]!"),
            (0x1104, "str", "x0, [sp, #0x20]"),
            (0x1108, "ldr", "x1, [sp, #0x30]"),   # caller frame (beyond 0x30) -> MUST stay volatile
            (0x110C, "ldp", "x29, x30, [sp], #0x30"),
            (0x1110, "ret", ""),
        ]
        _, code = _emit_single(0x1100, 0x1114, insns)
        self.assertIn("/* 1100 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)-48); st64_nv(", code)
        self.assertIn("/* 1104 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)32); st64_nv(", code)
        self.assertIn("/* 1108 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)48); R1 = (uint64_t)(ld64(ea_));", code)
        self.assertIn("/* 110c */ { uint64_t ea_ = SP; uint64_t t1_ = ld64_nv(ea_), t2_ = ld64_nv(ea_ + 8);", code)

    def test_caller_frame_without_local_allocation_stays_volatile(self):
        # Caller may have published its own SP before calling this leaf polling helper.
        insns = [
            (0x1200, "ldrb", "w0, [sp]"),
            (0x1204, "cbz", "w0, 0x1200"),
            (0x1208, "ret", ""),
        ]
        _, code = _emit_single(0x1200, 0x120C, insns)
        self.assertIn("/* 1200 */ { uint64_t ea_ = SP; R0 = (uint32_t)(ld8(ea_));", code)
        self.assertNotIn("_nv(", code)

    def test_escaped_sp_keeps_volatile_both_inside_and_outside_cycles(self):
        insns = [
            (0x2000, "sub", "sp, sp, #0x20"),
            (0x2004, "add", "x2, sp, #0x10"),     # sp escapes to x2!
            (0x2008, "str", "x2, [x3]"),          # publish stack pointer
            (0x200C, "ldrb", "w0, [sp, #0x10]"),  # outside loop -> MUST stay volatile!
            (0x2010, "ldrb", "w8, [x1]"),         # poll ready flag
            (0x2014, "cbz", "w8, 0x2010"),
            (0x2018, "ldrb", "w9, [sp, #0x10]"),  # outside loop -> MUST stay volatile!
            (0x201C, "add", "sp, sp, #0x20"),
            (0x2020, "ret", ""),
        ]
        _, code = _emit_single(0x2000, 0x2024, insns)
        self.assertIn("/* 200c */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)16); R0 = (uint32_t)(ld8(ea_));", code)
        self.assertIn("/* 2018 */ { uint64_t ea_ = (SP + (uint64_t)(int64_t)16); R9 = (uint32_t)(ld8(ea_));", code)
        self.assertNotIn("_nv(", code)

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
    def test_native_cpu_flags_follow_the_host(self):
        with mock.patch.object(platform, "system", return_value="Darwin"), mock.patch.object(
            platform, "machine", return_value="arm64"
        ):
            self.assertEqual(build_wzm.native_cpu_flags(), ["-mcpu=native"])
        with mock.patch.object(platform, "system", return_value="Linux"), mock.patch.object(
            platform, "machine", return_value="x86_64"
        ):
            self.assertEqual(build_wzm.native_cpu_flags(), ["-march=x86-64-v3"])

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
            prof.write_bytes(b"prof-v1")
            want_hash = hashlib.sha256(b"prof-v1").hexdigest()[:12]
            cf, lf, sub = build_wzm.resolve_pgo_flags(pgo_use=str(prof))
            want_prof = os.path.abspath(str(prof))
            self.assertEqual(cf, [f"-fprofile-instr-use={want_prof}"])
            self.assertEqual(lf, [])
            self.assertEqual(sub, f"pgo-use-{want_hash}")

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

    def test_pgo_profile_content_fingerprint_invalidates_hot_and_runtime_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            prof = root / "wzm.profdata"
            prof.write_bytes(b"profile-contents-v1")
            _, _, sub1 = build_wzm.resolve_pgo_flags(pgo_use=str(prof))
            _, _, sub1_again = build_wzm.resolve_pgo_flags(pgo_use=str(prof))
            self.assertEqual(sub1, sub1_again)
            self.assertTrue(sub1.startswith("pgo-use-"))

            # Same path with updated profile contents must produce a distinct cache subdir
            prof.write_bytes(b"profile-contents-v2")
            _, _, sub2 = build_wzm.resolve_pgo_flags(pgo_use=str(prof))
            self.assertNotEqual(sub1, sub2)
            self.assertTrue(sub2.startswith("pgo-use-"))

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

            with mock.patch.object(subprocess, "run", side_effect=fake_run):
                _, rc, _, note = build_wzm.compile_one(("clang", ["-w", "-O3"], str(src), str(dst), True, "", "O3(hot)"))
            self.assertEqual(rc, 0)
            self.assertEqual(seen_opts, ["-O3", "-O1"])
            self.assertIn("O1(timeout", note)


if __name__ == "__main__":
    unittest.main()
