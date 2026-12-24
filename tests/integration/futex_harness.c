/* Drives the emulated Linux futex syscall (runtime/shims_sys.c) through imp_syscall, the guest's libc syscall() entry.
 * Usage: futex_harness <scenario>; exits 0 when the Linux behaviour is observed. */
#include "rt.h"
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

enum { FUTEX_WAIT_ = 0, FUTEX_WAKE_ = 1, FUTEX_WAIT_BITSET_ = 9, PRIVATE = 128, CLOCK_RT = 256 };

void imp_syscall(Ctx *c);

#define STUB(name) void name(Ctx *c); void name(Ctx *c) { (void)c; abort(); }
STUB(imp_access) STUB(imp_close) STUB(imp_fcntl) STUB(imp_fstat) STUB(imp_fstatat) STUB(imp_ioctl) STUB(imp_lseek)
STUB(imp_mkdir) STUB(imp_mmap) STUB(imp_munmap) STUB(imp_openat) STUB(imp_pipe2) STUB(imp_poll) STUB(imp_pread)
STUB(imp_pthread_gettid_np) STUB(imp_read) STUB(imp_rmdir) STUB(imp_uname) STUB(imp_unlink) STUB(imp_write)
void (*rt_syscall_hook)(Ctx *, uint64_t);
void rt_wait_begin(Ctx *c, const char *what) { (void)c; (void)what; }
void rt_wait_end(void) {}

/* returns 0 or the Linux errno */
static int futex(uint32_t *addr, int op, uint32_t val, const int64_t *timeout) {
    Ctx c = {0};
    c.x[0] = 98; c.x[1] = (uint64_t)(uintptr_t)addr; c.x[2] = (uint64_t)op; c.x[3] = val; c.x[4] = (uint64_t)(uintptr_t)timeout;
    imp_syscall(&c);
    return c.x[0] == ~0ull ? errno : 0;
}

static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

static void check(int ok, const char *what) {
    if (!ok) { fprintf(stderr, "FAILED: %s\n", what); exit(1); }
}

typedef struct { pthread_t thread; uint32_t *addr; int result; int done; } Waiter;

static void *wait_main(void *p) {
    Waiter *w = p;
    const int64_t timeout[2] = { 3, 0 };
    w->result = futex(w->addr, FUTEX_WAIT_ | PRIVATE, 0, timeout);
    __atomic_store_n(&w->done, 1, __ATOMIC_SEQ_CST);
    return NULL;
}

static void start(Waiter *w, uint32_t *addr) {
    w->addr = addr;
    check(pthread_create(&w->thread, NULL, wait_main, w) == 0, "pthread_create");
    usleep(200000);   /* a futex has no way to ask whether the thread is blocked yet */
}

static int done(Waiter *w) { return __atomic_load_n(&w->done, __ATOMIC_SEQ_CST); }

/* Two words 256 bytes apart: a waiter on one must not consume a wake aimed at the other. */
static void wake_other_address(void) {
    static uint32_t words[128];
    Waiter a = {0}, b = {0};
    start(&a, &words[0]);
    start(&b, &words[64]);
    futex(&words[64], FUTEX_WAKE_ | PRIVATE, 1, NULL);
    pthread_join(b.thread, NULL);
    check(b.result == 0, "the woken address's waiter was not woken");
    check(!done(&a), "a waiter on another address was woken");
    futex(&words[0], FUTEX_WAKE_ | PRIVATE, 1, NULL);
    pthread_join(a.thread, NULL);
    check(a.result == 0, "second wake did not reach its waiter");
}

static void wake_count(void) {
    static uint32_t word;
    Waiter w[3] = {0};
    for (int i = 0; i < 3; i++) start(&w[i], &word);
    futex(&word, FUTEX_WAKE_ | PRIVATE, 2, NULL);
    usleep(300000);
    check(done(&w[0]) + done(&w[1]) + done(&w[2]) == 2, "FUTEX_WAKE(2) did not wake exactly two waiters");
    futex(&word, FUTEX_WAKE_ | PRIVATE, INT_MAX, NULL);
    for (int i = 0; i < 3; i++) { pthread_join(w[i].thread, NULL); check(w[i].result == 0, "waiter timed out"); }
}

static void wake_all(void) {
    static uint32_t word;
    Waiter w[4] = {0};
    for (int i = 0; i < 4; i++) start(&w[i], &word);
    futex(&word, FUTEX_WAKE_ | PRIVATE, INT_MAX, NULL);
    for (int i = 0; i < 4; i++) { pthread_join(w[i].thread, NULL); check(w[i].result == 0, "FUTEX_WAKE(INT_MAX) missed a waiter"); }
}

static void value_mismatch(void) {
    static uint32_t word = 1;
    check(futex(&word, FUTEX_WAIT_ | PRIVATE, 0, NULL) == 11 /* EAGAIN */, "expected EAGAIN");
}

/* `deadline_ms` from now on the op's clock (WAIT_BITSET), or a duration (WAIT). */
static void times_out(int op, int64_t deadline_ms, double min_s, double max_s) {
    static uint32_t word;
    struct timespec t = {0};
    if ((op & 0x7f) == FUTEX_WAIT_BITSET_) clock_gettime(op & CLOCK_RT ? CLOCK_REALTIME : CLOCK_MONOTONIC, &t);
    int64_t ns = (int64_t)t.tv_nsec + deadline_ms * 1000000;
    int64_t timeout[2] = { (int64_t)t.tv_sec + ns / 1000000000, ns % 1000000000 };
    if (timeout[1] < 0) { timeout[0]--; timeout[1] += 1000000000; }
    double t0 = seconds();
    check(futex(&word, op, 0, timeout) == 110 /* ETIMEDOUT */, "expected ETIMEDOUT");
    double took = seconds() - t0;
    fprintf(stderr, "timed out after %.3f s\n", took);
    check(took >= min_s && took <= max_s, "timed out at the wrong time");
}

int main(int argc, char **argv) {
    check(argc == 2, "usage: futex_harness <scenario>");
    alarm(20);   /* a lost wake or a misread deadline shows as a hang */
    const char *s = argv[1];
    if (!strcmp(s, "wake_other_address")) wake_other_address();
    else if (!strcmp(s, "wake_count")) wake_count();
    else if (!strcmp(s, "wake_all")) wake_all();
    else if (!strcmp(s, "value_mismatch")) value_mismatch();
    else if (!strcmp(s, "wait_relative")) times_out(FUTEX_WAIT_ | PRIVATE, 300, 0.25, 5);
    else if (!strcmp(s, "bitset_monotonic_deadline")) times_out(FUTEX_WAIT_BITSET_ | PRIVATE, 300, 0.25, 5);
    else if (!strcmp(s, "bitset_realtime_deadline")) times_out(FUTEX_WAIT_BITSET_ | PRIVATE | CLOCK_RT, 300, 0.25, 5);
    else if (!strcmp(s, "bitset_past_deadline")) times_out(FUTEX_WAIT_BITSET_ | PRIVATE, -1000, 0, 0.2);
    else check(0, "unknown scenario");
    return 0;
}
