/* Drives RT_SETJMP / RT_LONGJMP (runtime/rt.h) the way recompiled code uses them; exits 0 when both return paths and
 * the callee-saved registers behave. */
#include "rt.h"
#include <stdio.h>
#include <stdlib.h>

static void *buf[32];   /* the size of RtJmp.hb */
static volatile int returns;
static volatile long int_seed = 1000;
static volatile double fp_seed = 0.5;

static void check(int ok, const char *what) {
    if (!ok) { fprintf(stderr, "FAILED: %s\n", what); exit(1); }
}

/* Overwrite every callee-saved register the compiler lets us name, a few frames below the setjmp, then jump back. */
__attribute__((noinline)) static void jump_from(int depth) {
    volatile char frame[256];
    frame[0] = (char)depth;
    if (depth > 0) { jump_from(depth - 1); check(0, "longjmp returned to its caller"); }
#if defined(__aarch64__)
    __asm__ volatile(
        "mov x19, #-1\n mov x20, #-1\n mov x21, #-1\n mov x22, #-1\n mov x23, #-1\n"
        "mov x24, #-1\n mov x25, #-1\n mov x26, #-1\n mov x27, #-1\n mov x28, #-1\n"
        "movi d8, #0\n movi d9, #0\n movi d10, #0\n movi d11, #0\n movi d12, #0\n movi d13, #0\n movi d14, #0\n movi d15, #0\n"
        ::: "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28",
            "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
#elif defined(__x86_64__)
    __asm__ volatile("mov $-1, %%rbx\n mov $-1, %%r12\n mov $-1, %%r13\n mov $-1, %%r14\n mov $-1, %%r15\n"
                     ::: "rbx", "r12", "r13", "r14", "r15");
#endif
    RT_LONGJMP(buf);
}

__attribute__((noinline)) static void set_and_jump(void) {
    if (RT_SETJMP(buf) == 0) {
        returns++;
        jump_from(3);
    }
    returns++;
}

int main(void) {
    /* Live across the call, so the compiler keeps as many as it can in callee-saved registers. set_and_jump returns
     * normally after the jump and only restores what it saved itself: the rest must come from the longjmp. */
    long a = int_seed + 1, b = int_seed + 2, c = int_seed + 3, d = int_seed + 4, e = int_seed + 5;
    long f = int_seed + 6, g = int_seed + 7, h = int_seed + 8, i = int_seed + 9, j = int_seed + 10;
    double p = fp_seed + 1, q = fp_seed + 2, r = fp_seed + 3, s = fp_seed + 4;
    double t = fp_seed + 5, u = fp_seed + 6, v = fp_seed + 7, w = fp_seed + 8;
    set_and_jump();
    check(returns == 2, "RT_SETJMP did not return twice");
    /* One check per value: comparing them together gets vectorized, and the values then wait on the stack instead. */
#define KEPT(x, want) check((x) == (want), #x " was not preserved across the longjmp")
    KEPT(a, 1001); KEPT(b, 1002); KEPT(c, 1003); KEPT(d, 1004); KEPT(e, 1005);
    KEPT(f, 1006); KEPT(g, 1007); KEPT(h, 1008); KEPT(i, 1009); KEPT(j, 1010);
    KEPT(p, 1.5); KEPT(q, 2.5); KEPT(r, 3.5); KEPT(s, 4.5); KEPT(t, 5.5); KEPT(u, 6.5); KEPT(v, 7.5); KEPT(w, 8.5);
    return 0;
}
