"""On an arm64 host the translated code runs the game's SIMD and FP instructions as they are (RT_SIMD in rt.h). This
compares each of them, bit for bit, with the C that models it on other hosts. A float compare merged with the branch or
select that uses it is compared with the unmerged pair the same way."""

import platform
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "recompiler"))
import arm64rec  # noqa: E402

RUNTIME = REPO / "runtime"

HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include "rt.h"
uint64_t rt_img_base;
%(estimates)s
typedef struct { V128 v[4]; uint64_t r[4]; } St;
#define FN(name, ...) static __attribute__((noinline)) void name(St *s) { \
    V128 V0 = s->v[0], V1 = s->v[1], V2 = s->v[2], V3 = s->v[3]; uint64_t R0 = s->r[0], R1 = s->r[1]; Flags F = {0}; \
    __VA_ARGS__ s->v[0] = V0; s->v[1] = V1; s->v[2] = V2; s->v[3] = V3; s->r[0] = R0; s->r[1] = R1; }
%(native)s
#undef RT_SIMD
#define RT_SIMD(asm_, ...) __VA_ARGS__
%(model)s
static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static const uint32_t F[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc12345, 0x7f812345,
    0xff800001, 1, 0x80000001, 0x007fffff, 0x00800000, 0x7f7fffff, 0x3f000000, 0x40200000, 0xc0200000, 0x4f000000, 0xcf000000};
static const uint64_t D[] = {0, 1ull << 63, 0x3ff0000000000000, 0xbff0000000000000, 0x7ff0000000000000, 0xfff0000000000000,
    0x7ff8000000000000, 0xfff8000012345678, 0x7ff0000012345678, 1, 0x000fffffffffffff, 0x0010000000000000, 0x7fefffffffffffff,
    0x3fe0000000000000, 0x4004000000000000, 0x43e0000000000000, 0xc3e0000000000000, 0x41e0000000000000, 0x380fffffffffffff};
static void lane(V128 *v) {
    switch (rnd() %% 5) {
    case 0: v->d[0] = rnd(); v->d[1] = rnd(); break;
    case 1: for (int i = 0; i < 4; i++) v->s[i] = F[rnd() %% (sizeof F / 4)]; break;
    case 2: for (int i = 0; i < 2; i++) v->d[i] = D[rnd() %% (sizeof D / 8)]; break;
    case 3: for (int i = 0; i < 4; i++) v->f[i] = (float)(int32_t)rnd() / 65536.0f; break;
    default: for (int i = 0; i < 16; i++) v->b[i] = (uint8_t)((rnd() %% 3) * 127 + rnd() %% 3);
    }
}
static const struct { const char *text; void (*native)(St *), (*model)(St *); } T[] = { %(table)s };
int main(void) {
    int bad = 0;
    for (unsigned t = 0; t < sizeof T / sizeof *T; t++) for (int k = 0; k < 4000; k++) {
        St in, a, b;
        for (int i = 0; i < 4; i++) { lane(&in.v[i]); in.r[i] = k & 1 ? rnd() : (uint64_t)(int64_t)(int8_t)rnd(); }
        a = b = in; T[t].native(&a); T[t].model(&b);
        if (memcmp(&a, &b, sizeof a)) {
            printf("%%s | V0 %%016llx%%016llx V1 %%016llx%%016llx V2 %%016llx%%016llx V3 %%016llx | native %%016llx%%016llx %%llx model %%016llx%%016llx %%llx\n", T[t].text,
                in.v[0].d[1], in.v[0].d[0], in.v[1].d[1], in.v[1].d[0], in.v[2].d[1], in.v[2].d[0], in.v[3].d[0], a.v[0].d[1], a.v[0].d[0], a.r[0], b.v[0].d[1], b.v[0].d[0], b.r[0]);
            bad = 1; break;
        }
    }
    return bad;
}
"""


def estimates():
    """The reciprocal estimate functions of rt.c, which are not inline in rt.h."""
    src = (RUNTIME / "rt.c").read_text(encoding="utf-8")
    first = src.index("static uint64_t recip_est_calc(")
    last = re.search(r"^double frsqrte_d\(.*$", src, re.M).end()
    return src[first:last]


def run_pairs(pairs, tmp):
    """Run both versions of each (text, code, code) on random and special values; returns a line for each that differs.
    The second version is always compiled as C."""
    src = Path(tmp) / "simd.c"
    src.write_text(HARNESS % {
        "estimates": estimates(),
        "native": "\n".join(f"FN(n{i}, {a})" for i, (_, a, _) in enumerate(pairs)),
        "model": "\n".join(f"FN(m{i}, {b})" for i, (_, _, b) in enumerate(pairs)),
        "table": ",\n".join(f'{{"{t}", n{i}, m{i}}}' for i, (t, _, _) in enumerate(pairs))}, encoding="utf-8")
    exe = Path(tmp) / "simd"
    subprocess.run(["clang", "-w", "-O1", "-march=armv8-a", "-ffp-contract=off", f"-I{RUNTIME}", str(src), "-o", str(exe), "-lm"],
                   check=True)
    run = subprocess.run([str(exe)], capture_output=True, text=True)
    lines = run.stdout.splitlines()
    assert run.returncode == bool(lines), f"the comparison stopped early: exit code {run.returncode}"
    return lines


def mismatches(insns, tmp):
    """Compare the two forms of each instruction (destination register 0, sources 1 to 3)."""
    tr = arm64rec.Translator.__new__(arm64rec.Translator)
    pairs = []
    for text in insns:
        mn, ops = text.split(" ", 1)
        code = " ".join(tr.emit(None, 0, mn, ops))
        assert code.startswith("RT_SIMD("), f"{text}: no native form"
        pairs.append((text, code, code))
    return run_pairs(pairs, tmp)


# operands -> instructions
FORMS = {
    "v0.4s, v1.4s, v2.4s": """fadd fsub fmul fdiv fmla fmls fmax fmin fmaxnm fminnm fabd frecps frsqrts fcmeq fcmge fcmgt
        facge facgt faddp fmaxp fminp fmaxnmp fminnmp add sub mul mla mls umax umin smax smin uabd sabd uaba urhadd uhadd
        srhadd shadd uqadd uqsub sqadd sqsub ushl sshl urshl srshl uqshl sqshl sqdmulh sqrdmulh cmeq cmhi cmhs cmgt cmge
        cmtst zip1 zip2 uzp1 uzp2 trn1 trn2 addp umaxp uminp smaxp sminp""",
    "v0.2d, v1.2d, v2.2d": "fadd fsub fmul fdiv fmla fmls fmax fmin fcmeq fcmge fcmgt faddp add sub cmeq cmhi cmgt zip1 zip2 addp",
    "v0.2s, v1.2s, v2.2s": "fadd fsub fmul fmla fmls faddp add mul zip1 uzp2 cmgt frecps frsqrts",
    "v0.16b, v1.16b, v2.16b": "and orr eor bic orn bsl bit bif add cmeq umax pmul",
    "v0.8b, v1.8b, v2.8b": "and orr eor bsl bit bif add cmeq",
    "v0.4s, v1.4s": "fsqrt fneg fabs frecpe frsqrte frintn frintp frintm frintz frinta fcvtzs fcvtzu fcvtas scvtf ucvtf neg abs clz cls rev64",
    "v0.2d, v1.2d": "fsqrt fneg fabs frecpe frsqrte frintm fcvtzs fcvtzu scvtf ucvtf neg",
    "v0.16b, v1.16b": "mvn cnt rbit rev16 rev32 rev64",
    "v0.4s, v1.4s, v2.s[3]": "fmul fmla fmls mul mla",
    "v0.4h, v1.4h, v2.h[5]": "mul mla",
    "v0.4s, v1.4s, #0x5": "shl ushr sshr usra ssra urshr srshr sli sri",
    "v0.4s, v1.4s, #0.0": "fcmeq fcmge fcmgt fcmle fcmlt",
    "v0.4s, v1.4s, #0": "cmeq cmge cmgt cmle cmlt",
    "v0.4s, #0x80, lsl #24": "orr bic",
    "v0.4s, v1.4h": "uxtl sxtl fcvtl", "v0.4s, v1.8h": "uxtl2 sxtl2 fcvtl2 uaddlp saddlp uadalp",
    "v0.4s, v1.4h, v2.4h": "umull smull umlal smlal umlsl uaddl ssubl uabdl",
    "v0.4s, v1.8h, v2.8h": "umull2 smull2 umlal2 smlal2 uaddl2",
    "v0.4h, v1.4s": "xtn sqxtn uqxtn sqxtun fcvtn", "v0.8h, v1.4s": "xtn2 sqxtn2 uqxtn2 sqxtun2 fcvtn2",
    "v0.4h, v1.4s, #0x3": "shrn rshrn sqshrn uqshrn sqrshrun", "v0.8h, v1.4s, #0x3": "shrn2 rshrn2",
    "v0.16b, v1.16b, v2.16b, #0x5": "ext", "v0.4s, v1.s[2]": "dup", "v0.4s, w1": "dup",
    "s0, v1.4s": "addv umaxv uminv smaxv sminv fmaxv fminv fmaxnmv fminnmv", "d0, v1.4s": "uaddlv saddlv",
    "s0, v1.2s": "faddp fmaxp fminp", "d0, v1.2d": "faddp addp",
    "s0, s1, s2": "fadd fsub fmul fdiv fnmul fmax fmin fmaxnm fminnm fabd frecps frsqrts fcmeq fcmge fcmgt",
    "d0, d1, d2": "fadd fsub fmul fdiv fnmul fmax fmin fmaxnm fminnm fabd frecps frsqrts add sub cmeq cmgt",
    "s0, s1, v2.s[1]": "fmul fmla fmls",
    "s0, s1, s2, s3": "fmadd fmsub fnmadd fnmsub", "d0, d1, d2, d3": "fmadd fmsub fnmadd fnmsub",
    "s0, s1": "fsqrt fneg fabs frecpe frsqrte frintn frintp frintm frintz frinta fcvtzs scvtf ucvtf",
    "d0, d1": "fsqrt fneg fabs frecpe frsqrte frintm fcvtzs scvtf ucvtf neg abs",
    "d0, s1": "fcvt", "s0, d1": "fcvt", "s0, h1": "fcvt", "h0, s1": "fcvt",
    "w0, s1": "fcvtzs fcvtzu fcvtms fcvtps fcvtns fcvtas", "x0, d1": "fcvtzs fcvtzu fcvtas", "w0, s1, #0x10": "fcvtzs",
    "s0, w1": "scvtf ucvtf", "d0, x1": "scvtf ucvtf", "s0, x1": "scvtf ucvtf", "s0, w1, #0x8": "scvtf ucvtf",
}


@unittest.skipUnless(platform.machine() in ("arm64", "aarch64"), "needs an arm64 host")
class NativeSimdTests(unittest.TestCase):
    def test_native_instructions_match_the_c_model(self):
        insns = [f"{mn} {ops}" for ops, mns in FORMS.items() for mn in mns.split()]
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(mismatches(insns, tmp), [])

    def test_merged_float_compare_matches_the_pair(self):
        tr = arm64rec.Translator.__new__(arm64rec.Translator)
        fc = type("Func", (), {})()
        pairs = []
        for cc in ("eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le"):
            for ops in ("s1, s2", "d1, d2", "s1, #0.0"):
                for use in (f"w0, {cc}", f"s0, s2, s3, {cc}"):
                    mn = "cset" if use[0] == "w" else "fcsel"
                    merged = tr._try_fuse_flag_pair(fc, 0, "fcmp", ops, 4, mn, use)
                    self.assertIsNotNone(merged)
                    pair = tr.emit_c(fc, 0, "fcmp", ops) + tr.emit_c(fc, 4, mn, use)
                    pairs.append((f"fcmp {ops}; {mn} {use}", " ".join(merged), " ".join(pair)))
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(run_pairs(pairs, tmp), [])


if __name__ == "__main__":
    unittest.main()
