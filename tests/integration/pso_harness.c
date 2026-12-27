/* Drives runtime/pso_async.c against a stub driver. The stub's compiler blocks until a scenario opens the gate. */
#include "pso_async.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define GAME_CACHE 1000u
#define PTR(b, o, v) (*(void **)((b) + (o)) = (void *)(v))
#define U32(b, o) (*(uint32_t *)((char *)(b) + (o)))
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int gate, compiling, peak, compiled, copy_ok, merged, noted; static uint64_t next_cache = 2000, busy[8], destroyed, dep_destroyed;

static int32_t create_cache(void *d, const void *ci, const void *a, uint64_t *out) { (void)d; (void)a; pthread_mutex_lock(&m); while (U32(ci, 24) && !gate) pthread_cond_wait(&cv, &m); *out = next_cache++; pthread_mutex_unlock(&m); return 0; }
static int32_t merge(void *d, uint64_t dst, uint32_t n, const uint64_t *src) { (void)d; (void)src; CHECK(dst == GAME_CACHE); merged += (int)n; return 0; }
static void destroy_cache(void *d, uint64_t h, const void *a) { (void)d; (void)h; (void)a; }
static void destroy_pipeline(void *d, uint64_t h, const void *a) { (void)d; (void)a; destroyed = h; }
static void destroy_dep(void *d, uint64_t h, const void *a) { (void)d; (void)a; dep_destroyed = h; }

/* a VkGraphicsPipelineCreateInfo with one stage, a specialization constant and a dynamic viewport */
typedef struct { _Alignas(8) uint8_t ci[144], stage[48], spec[32], entry[16], dyn[32], vp[48]; uint32_t value, dyns[1]; char name[8]; } Info;
static void fill(Info *i) {
    memset(i, 0, sizeof *i); strcpy(i->name, "main"); i->value = 77; U32(i->ci, 0) = 28; U32(i->ci, 20) = 1; PTR(i->ci, 24, i->stage);
    U32(i->stage, 20) = 1; PTR(i->stage, 32, i->name); PTR(i->stage, 40, i->spec);
    U32(i->spec, 0) = 1; PTR(i->spec, 8, i->entry); U32(i->spec, 16) = 4; PTR(i->spec, 24, &i->value);
    PTR(i->ci, 48, 0x10);                                                   /* tessellation state without its stages: ignored, may be garbage */
    PTR(i->ci, 96, i->dyn); U32(i->dyn, 20) = 1; PTR(i->dyn, 24, i->dyns);  /* VK_DYNAMIC_STATE_VIEWPORT */
    PTR(i->ci, 56, i->vp); U32(i->vp, 20) = 1; PTR(i->vp, 24, 0x10);        /* so pViewports is ignored too */
}
static int32_t create(void *d, uint64_t cache, uint32_t n, const void *cis, const void *a, uint64_t *out) {
    (void)d; (void)a; CHECK(n == 1); const uint8_t *ci = cis; *out = 0;
    if (U32(ci, 16) & 0x100) { CHECK(cache == GAME_CACHE); return 1000297000; }
    pthread_mutex_lock(&m);
    CHECK(cache != GAME_CACHE);
    for (int i = 0; i < compiling; i++) CHECK(busy[i] != cache);
    busy[compiling++] = cache; if (compiling > peak) peak = compiling;
    pthread_cond_broadcast(&cv); while (!gate) pthread_cond_wait(&cv, &m);
    const uint8_t *st = *(uint8_t **)(ci + 24), *sp = *(uint8_t **)(st + 40);
    copy_ok = !strcmp(*(char **)(st + 32), "main") && **(uint32_t **)(sp + 24) == 77;
    compiling--; *out = 4096u + 16u * (uint64_t)++compiled;
    pthread_mutex_unlock(&m); return 0;
}
static void done(uint64_t pipe, const void *note) { CHECK(pipe && *(const int *)note == 5); noted++; }
static void open_gate(void) { pthread_mutex_lock(&m); gate = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&m); }
static void wait_compiling(int n) { pthread_mutex_lock(&m); while (compiling < n) pthread_cond_wait(&cv, &m); pthread_mutex_unlock(&m); }
static void *open_later(void *p) { usleep(50000); CHECK(!merged); open_gate(); return p; }
static void *build_one(void *p) { Info i; uint64_t out; fill(&i); CHECK(rt_pso_build(GAME_CACHE, 1, 1, i.ci, &out, p ? 2 : 0) == 0 && out); return p; }

int main(int argc, char **argv) {
    (void)argc; const char *t = argv[1]; int note[PSO_NOTE_SIZE / 4] = { 5 }; Info i; fill(&i);
    PsoDriver d = { create_cache, merge, create, create, destroy_cache, destroy_pipeline }; rt_pso_init(NULL, &d);
    if (!strcmp(t, "parallel")) {
        pthread_t a, b; pthread_create(&a, NULL, build_one, NULL); pthread_create(&b, NULL, build_one, NULL);
        wait_compiling(2); open_gate(); pthread_join(a, NULL); pthread_join(b, NULL);
        rt_pso_collect(GAME_CACHE); CHECK(merged == 2);
    } else if (!strcmp(t, "frame_first")) {
        pthread_t a, b; pthread_create(&a, NULL, build_one, &a); wait_compiling(1); pthread_create(&b, NULL, build_one, NULL);
        usleep(50000); open_gate(); pthread_join(a, NULL); pthread_join(b, NULL); CHECK(peak == 1 && compiled == 2);
    } else if (!strcmp(t, "defer")) {
        uint64_t h = rt_pso_defer(GAME_CACHE, i.ci, 0, done, note);
        CHECK(rt_pso_is_deferred(h) && rt_pso_resolve(h) == 0);
        memset(&i, 0xee, sizeof i);                                         /* the caller's memory is gone after the call */
        CHECK(rt_pso_hold(destroy_dep, 9) == 1 && dep_destroyed == 0);
        open_gate(); rt_pso_drain();
        CHECK(rt_pso_resolve(h) && copy_ok && noted == 1);
        while (__atomic_load_n(&dep_destroyed, __ATOMIC_SEQ_CST) != 9) usleep(1000);
        CHECK(rt_pso_hold(destroy_dep, 10) == 0);
        uint64_t real = rt_pso_resolve(h); rt_pso_destroy(h); CHECK(destroyed == real);
    } else if (!strcmp(t, "quick_build_is_ready")) {
        open_gate(); uint64_t h = rt_pso_defer(GAME_CACHE, i.ci, 5, done, note); CHECK(rt_pso_resolve(h));
    } else if (!strcmp(t, "destroy_while_pending")) {
        uint64_t h = rt_pso_defer(GAME_CACHE, i.ci, 0, done, note); wait_compiling(1); rt_pso_destroy(h); CHECK(!destroyed);
        open_gate(); while (!__atomic_load_n(&destroyed, __ATOMIC_SEQ_CST)) usleep(1000);
    } else if (!strcmp(t, "drain_waits_for_load")) {
        pthread_t a; rt_pso_load(GAME_CACHE, calloc(1, 64), 64); CHECK(rt_pso_loading()); pthread_create(&a, NULL, open_later, NULL);
        rt_pso_drain(); CHECK(merged == 1 && !rt_pso_loading()); pthread_join(a, NULL);
    } else if (!strcmp(t, "deferred_builds_count")) {
        double s; CHECK(rt_pso_built(&s) == 0); rt_pso_defer(GAME_CACHE, i.ci, 0, done, note); open_gate(); rt_pso_drain(); CHECK(rt_pso_built(&s) == 1);
    } else if (!strcmp(t, "unknown_extension")) {
        _Alignas(8) uint8_t ext[16] = {0}; U32(ext, 0) = 123; PTR(i.ci, 8, ext); CHECK(rt_pso_defer(GAME_CACHE, i.ci, 0, done, note) == 0);
    } else return 2;
    return 0;
}
