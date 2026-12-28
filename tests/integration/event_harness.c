/* The engine's events (runtime/shims_pthread.c): exits 0 when no wake-up is lost and timeouts hold. */
#include "../../runtime/shims_pthread.c"
#include <unistd.h>

/* what the rest of shims_pthread.c links to; the events do not use it */
uint64_t rt_img_base;
void rt_call(Ctx *c, uint64_t fn) { (void)c; (void)fn; abort(); }
int rt_cur_thread_tid(void) { abort(); }
Ctx *rt_new_thread_ctx(void) { abort(); }
void rt_release_thread_ctx(Ctx *c) { (void)c; abort(); }
void rt_set_thread_name(const char *name) { (void)name; }
int rt_setting_int(const char *sec, const char *key, int def) { (void)sec; (void)key; return def; }
void rt_wait_begin(Ctx *c, const char *what) { (void)c; (void)what; }
void rt_wait_end(void) {}

enum { ROUNDS = 100000 };
static _Alignas(8) uint8_t ping[0x60], pong[0x60], gate[0x60];
static volatile int passed;
#define AT(e) ((uint64_t)(uintptr_t)(e))

static void check(int ok, const char *what) { if (!ok) { fprintf(stderr, "FAILED: %s\n", what); exit(1); } }
static void *answer(void *p) {
    Ctx c = {0}; (void)p;
    for (int i = 0; i < ROUNDS; i++) { rt_guest_event_wait(&c, AT(ping), ~0u); rt_guest_event_set(AT(pong)); }
    return NULL;
}
static void *pass(void *p) { Ctx c = {0}; (void)p; rt_guest_event_wait(&c, AT(gate), ~0u); __atomic_add_fetch(&passed, 1, __ATOMIC_SEQ_CST); return NULL; }

int main(void) {
    Ctx c = {0}; pthread_t t, w[8];
    rt_guest_event_init(AT(ping), 0, 0); rt_guest_event_init(AT(pong), 0, 0); rt_guest_event_init(AT(gate), 1, 0);

    pthread_create(&t, NULL, answer, NULL);
    for (int i = 0; i < ROUNDS; i++) { rt_guest_event_set(AT(ping)); check(rt_guest_event_wait(&c, AT(pong), 10000), "a wake-up was lost"); }
    pthread_join(t, NULL);

    rt_guest_event_set(AT(ping));
    check(rt_guest_event_wait(&c, AT(ping), 0), "a signalled event is taken at once");
    check(!rt_guest_event_wait(&c, AT(ping), 0), "auto reset: only one wait passes");
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    check(!rt_guest_event_wait(&c, AT(ping), 50), "nobody set it: timeout");
    clock_gettime(CLOCK_MONOTONIC, &b);
    check((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 >= 49, "the timeout is not shorter than asked");

    for (int i = 0; i < 8; i++) pthread_create(&w[i], NULL, pass, NULL);
    usleep(20000); check(!passed, "a closed gate holds");
    rt_guest_event_set(AT(gate));
    for (int i = 0; i < 8; i++) pthread_join(w[i], NULL);
    check(passed == 8 && rt_guest_event_wait(&c, AT(gate), 0), "manual reset: everybody passes and it stays set");
    rt_guest_event_reset(AT(gate)); check(!rt_guest_event_wait(&c, AT(gate), 0), "reset closes it again");
    return 0;
}
