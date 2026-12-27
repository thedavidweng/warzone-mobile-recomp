/* Pipeline creation for MoltenVK (macOS).
 *
 * 1. Parallel builds. MoltenVK holds the lock of a VkPipelineCache while it converts and compiles a shader, so all
 *    threads that build with the game's cache compile one after another, and a frame that needs one pipeline waits for
 *    all of them. rt_pso_build asks the game's cache only for what is already in it (FAIL_ON_PIPELINE_COMPILE_REQUIRED)
 *    and compiles the rest with a private cache that no other thread uses at that moment. rt_pso_collect merges the
 *    private caches into the game's.
 * 2. Loading in the background. vkCreatePipelineCache compiles the Metal source of every cached shader before it
 *    returns: 0.2 s if macOS still has the results in its own cache, minutes if not.
 * 3. Deferred pipelines. A thread that records a frame gets a placeholder handle (bit 0 set) while worker threads
 *    build the pipeline; the caller leaves out the draws until rt_pso_resolve has the real one.
 *
 * Structures are read by offset, like in shims_vulkan.c. */
#include "pso_async.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define VK_PIPELINE_COMPILE_REQUIRED 1000297000
#define FAIL_ON_COMPILE 0x100u
#define DERIVATIVE 0x4u

static void *dev; static PsoDriver drv;
static uint32_t rd32(const void *p, int o) { return *(const uint32_t *)((const uint8_t *)p + o); }
static void *rdp(const void *p, int o) { return *(void *const *)((const uint8_t *)p + o); }
static void wrp(void *p, int o, void *v) { *(void **)((uint8_t *)p + o) = v; }

void rt_pso_init(void *device, const PsoDriver *d) { dev = device; drv = *d; }

/* ---------------- parallel builds ---------------- */
#define MAX_PRIVATE 64
static pthread_mutex_t priv_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t prio_cv = PTHREAD_COND_INITIALIZER; static int nbuild[3];
static uint64_t priv_free[MAX_PRIVATE]; static int npriv_free, npriv; static long long built_n; static double built_s;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

static uint64_t new_cache(const void *data, size_t n) {
    uint8_t ci[40] = {0}; uint64_t c = 0;   /* VkPipelineCacheCreateInfo: flags 16, initialDataSize 24, pInitialData 32 */
    *(int32_t *)ci = 17; *(uint64_t *)(ci + 24) = n; *(const void **)(ci + 32) = data;
    int32_t r = drv.create_cache(dev, ci, NULL, &c);
    if (r) fprintf(stderr, "[pcache] vkCreatePipelineCache with %zu KB failed (%d)\n", n >> 10, (int)r);
    return r ? 0 : c;
}
static uint64_t priv_take(void) {
    pthread_mutex_lock(&priv_mu);
    uint64_t c = npriv_free ? priv_free[--npriv_free] : 0;
    int make = !c && npriv < MAX_PRIVATE; npriv += make;
    pthread_mutex_unlock(&priv_mu);
    return make ? new_cache(NULL, 0) : c;
}
static void priv_give(uint64_t c) {
    if (!c) return;
    pthread_mutex_lock(&priv_mu); priv_free[npriv_free++] = c; pthread_mutex_unlock(&priv_mu);
}
/* prio: 0 = the game prepares it, 1 = draws are left out until it is there, 2 = a frame waits for it. No compile starts
 * while one of a higher priority runs, because macOS runs only a few at a time. */
int32_t rt_pso_build(uint64_t cache, int graphics, uint32_t n, const uint8_t *cis, uint64_t *out, int prio) {
    int32_t (*create)(void *, uint64_t, uint32_t, const void *, const void *, uint64_t *) = graphics ? drv.create_graphics : drv.create_compute;
    size_t size = graphics ? 144 : 96; int32_t res = 0; double t0 = now();
    for (uint32_t k = 0; k < n; k++) {
        uint8_t ci[144]; memcpy(ci, cis + size * k, size);
        uint32_t flags = rd32(ci, 16) & ~DERIVATIVE;   /* one at a time: a base index would point outside the call, and MoltenVK has no use for bases */
        *(uint32_t *)(ci + 16) = flags | FAIL_ON_COMPILE;
        int32_t r = create(dev, cache, 1, ci, NULL, &out[k]);
        if (r == VK_PIPELINE_COMPILE_REQUIRED) {
            *(uint32_t *)(ci + 16) = flags;
            uint64_t p = priv_take();
            pthread_mutex_lock(&priv_mu);
            while ((prio < 2 && nbuild[2]) || (prio < 1 && nbuild[1])) pthread_cond_wait(&prio_cv, &priv_mu);
            nbuild[prio]++;
            pthread_mutex_unlock(&priv_mu);
            r = create(dev, p, 1, ci, NULL, &out[k]);
            priv_give(p);
            pthread_mutex_lock(&priv_mu); if (!--nbuild[prio]) pthread_cond_broadcast(&prio_cv); pthread_mutex_unlock(&priv_mu);
        }
        if (r && !res) res = r;
    }
    pthread_mutex_lock(&priv_mu); built_n += n; built_s += now() - t0; pthread_mutex_unlock(&priv_mu);
    return res;
}
long long rt_pso_built(double *secs) { pthread_mutex_lock(&priv_mu); long long n = built_n; *secs = built_s; pthread_mutex_unlock(&priv_mu); return n; }
/* Private caches in use at this moment are merged the next time. They stay alive: a merged MoltenVK cache shares
 * specialized shader variants with its source, and both would free them. */
void rt_pso_collect(uint64_t cache) {
    uint64_t c[MAX_PRIVATE]; int n;
    pthread_mutex_lock(&priv_mu);
    n = npriv_free; memcpy(c, priv_free, sizeof *c * (size_t)n); npriv_free = 0;
    pthread_mutex_unlock(&priv_mu);
    if (n) drv.merge_caches(dev, cache, (uint32_t)n, c);
    for (int i = 0; i < n; i++) priv_give(c[i]);
}

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static int loading;   /* for the two parts below */
static pthread_cond_t work_cv = PTHREAD_COND_INITIALIZER, built_cv = PTHREAD_COND_INITIALIZER;   /* built_cv: also when a load ends */

/* ---------------- loading ---------------- */
typedef struct { uint64_t cache; void *data; size_t n; } Load;
static void *load_main(void *p) {
    Load *l = p; double t0 = now();
    uint64_t c = new_cache(l->data, l->n);
    if (c) { drv.merge_caches(dev, l->cache, 1, &c); drv.destroy_cache(dev, c, NULL); }   /* never built with: no variants to share */
    fprintf(stderr, "[pcache] %zu KB of cached shaders loaded in %.1f s\n", l->n >> 10, now() - t0);
    free(l->data); free(l);
    pthread_mutex_lock(&mu); loading = 0; pthread_cond_broadcast(&built_cv); pthread_mutex_unlock(&mu);
    return NULL;
}
void rt_pso_load(uint64_t cache, void *data, size_t n) {   /* takes data */
    Load *l = malloc(sizeof *l); *l = (Load){ cache, data, n };
    pthread_mutex_lock(&mu); loading = 1; pthread_mutex_unlock(&mu);
    pthread_t t;
    pthread_create(&t, NULL, load_main, l); pthread_detach(t);
}
int rt_pso_loading(void) { pthread_mutex_lock(&mu); int l = loading; pthread_mutex_unlock(&mu); return l; }

/* ---------------- deferred pipelines ---------------- */
typedef struct Job {
    uint64_t cache, pipe; int built, dead;
    void **mem; int nmem; uint8_t *ci;
    PsoDoneFn done; uint8_t note[PSO_NOTE_SIZE] __attribute__((aligned(8)));
    struct Job *next;
} Job;
static Job *queue; static int pending, workers;
static struct { PsoDestroyFn fn; uint64_t h; } *held; static int nheld, cap_held;
static Job *job_of(uint64_t h) { return (Job *)(uintptr_t)(h & ~1ull); }

static void *copy(Job *j, const void *p, size_t n) {
    if (!p || !n) return NULL;
    void *q = malloc(n); memcpy(q, p, n);
    j->mem = realloc(j->mem, sizeof *j->mem * (size_t)(j->nmem + 1)); j->mem[j->nmem++] = q;
    return q;
}
static void job_free(Job *j) { for (int i = 0; i < j->nmem; i++) free(j->mem[i]); free(j->mem); free(j); }
/* Copies the pNext chain of a structure that was copied already; 0 = there is a structure we do not know. */
static int dup_chain(Job *j, void *s) {
    static const struct { int32_t type; size_t size; } known[] = {   /* extension structures without pointers */
        { 1000226001, 32 },   /* PipelineFragmentShadingRateStateCreateInfoKHR */
        { 1000225001, 24 },   /* PipelineShaderStageRequiredSubgroupSizeCreateInfo */
        { 1000102001, 24 },   /* PipelineRasterizationDepthClipStateCreateInfoEXT */
        { 1000101001, 32 },   /* PipelineRasterizationConservativeStateCreateInfoEXT */
        { 1000117003, 24 },   /* PipelineTessellationDomainOriginStateCreateInfo */
        { 1000044002, 40 },   /* PipelineRenderingCreateInfo (formats copied below) */
    };
    for (void *node; (node = rdp(s, 8)); ) {
        size_t n = 0;
        for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i].type == *(int32_t *)node) n = known[i].size;
        if (!n) {
            static int said; if (!said++) fprintf(stderr, "[pso] a pipeline has the extension structure %d: built on the calling thread\n", *(int32_t *)node);
            return 0;
        }
        node = copy(j, node, n); wrp(s, 8, node);
        if (*(int32_t *)node == 1000044002) wrp(node, 24, copy(j, rdp(node, 24), 4ull * rd32(node, 20)));
        s = node;
    }
    return 1;
}
static void *dup_state(Job *j, void *ci, int off, size_t n, int *ok) {
    void *s = copy(j, rdp(ci, off), n); wrp(ci, off, s);
    if (s && !dup_chain(j, s)) *ok = 0;
    return s;
}
static void dup_array(Job *j, void *s, int count_off, int ptr_off, size_t size) { if (s) wrp(s, ptr_off, copy(j, rdp(s, ptr_off), size * rd32(s, count_off))); }
static int dup_graphics(Job *j, const uint8_t *src) {   /* VkGraphicsPipelineCreateInfo */
    uint8_t *ci = j->ci = copy(j, src, 144); int ok = dup_chain(j, ci); uint32_t ns = rd32(ci, 20), stages = 0;
    uint8_t *st = copy(j, rdp(ci, 24), 48ull * ns); wrp(ci, 24, st);
    for (uint32_t i = 0; i < ns; i++) {
        uint8_t *s = st + 48 * i; stages |= rd32(s, 20); ok &= dup_chain(j, s);
        const char *name = rdp(s, 32); wrp(s, 32, copy(j, name, strlen(name) + 1));
        void *sp = copy(j, rdp(s, 40), 32); wrp(s, 40, sp);   /* VkSpecializationInfo */
        if (sp) { dup_array(j, sp, 0, 8, 16); wrp(sp, 24, copy(j, rdp(sp, 24), (size_t)*(uint64_t *)((uint8_t *)sp + 16))); }
    }
    void *dy = dup_state(j, ci, 96, 32, &ok); dup_array(j, dy, 20, 24, 4);
    int dyn_vp = 0, dyn_sc = 0;
    if (dy) for (uint32_t i = 0; i < rd32(dy, 20); i++) { uint32_t d = ((uint32_t *)rdp(dy, 24))[i]; dyn_vp |= d == 0 || d == 1000267003; dyn_sc |= d == 1 || d == 1000267004; }
    void *vi = dup_state(j, ci, 32, 48, &ok); dup_array(j, vi, 20, 24, 12); dup_array(j, vi, 32, 40, 16);
    dup_state(j, ci, 40, 32, &ok);                                    /* input assembly */
    if (stages & 6) dup_state(j, ci, 48, 24, &ok); else wrp(ci, 48, NULL);   /* tessellation; ignored, maybe invalid, without its stages */
    void *vp = dup_state(j, ci, 56, 48, &ok);
    if (vp) { if (dyn_vp) wrp(vp, 24, NULL); else dup_array(j, vp, 20, 24, 24); if (dyn_sc) wrp(vp, 40, NULL); else dup_array(j, vp, 32, 40, 16); }
    dup_state(j, ci, 64, 64, &ok);                                    /* rasterization */
    void *ms = dup_state(j, ci, 72, 48, &ok); if (ms) wrp(ms, 32, copy(j, rdp(ms, 32), 4ull * ((rd32(ms, 20) + 31) / 32)));
    dup_state(j, ci, 80, 104, &ok);                                   /* depth stencil */
    void *cb = dup_state(j, ci, 88, 56, &ok); dup_array(j, cb, 28, 32, 32);
    return ok;
}
static void *worker_main(void *p) {
    (void)p;
#ifdef __APPLE__
    pthread_setname_np("pipeline build"); pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
    pthread_mutex_lock(&mu);
    for (;;) {
        while (!queue) pthread_cond_wait(&work_cv, &mu);
        Job *j = queue; queue = j->next;
        if (!j->dead) {
            pthread_mutex_unlock(&mu);
            uint64_t pipe = 0; int32_t r = rt_pso_build(j->cache, 1, 1, j->ci, &pipe, 1);
            if (r) { static int nfail; if (__atomic_fetch_add(&nfail, 1, __ATOMIC_RELAXED) < 25) fprintf(stderr, "[pso] a deferred pipeline FAILED -> %d, its draws stay out\n", (int)r); }
            else j->done(pipe, j->note);
            pthread_mutex_lock(&mu);
            __atomic_store_n(&j->pipe, pipe, __ATOMIC_RELEASE);
        }
        for (int i = 0; i < j->nmem; i++) free(j->mem[i]);
        free(j->mem); j->mem = NULL; j->nmem = 0; j->built = 1; pending--;
        uint64_t drop = j->dead ? j->pipe : 0; if (j->dead) job_free(j);
        void *list = NULL; int n = 0;
        if (!pending) { list = held; n = nheld; held = NULL; nheld = cap_held = 0; }
        pthread_cond_broadcast(&built_cv);
        if (drop || n) {
            pthread_mutex_unlock(&mu);
            if (drop) drv.destroy_pipeline(dev, drop, NULL);
            typeof(held) h = list; for (int i = 0; i < n; i++) h[i].fn(dev, h[i].h, NULL);
            pthread_mutex_lock(&mu);
        }
        free(list);
    }
    return NULL;
}
/* Returns a placeholder handle, or 0 if the pipeline cannot be copied. Waits up to wait_s for the result, so that one
 * that is quick to build is drawn in the frame that asked for it. */
uint64_t rt_pso_defer(uint64_t cache, const uint8_t *ci, double wait_s, PsoDoneFn done, const void *note) {
    Job *j = calloc(1, sizeof *j);
    if (!dup_graphics(j, ci)) { job_free(j); return 0; }
    j->cache = cache; j->done = done; memcpy(j->note, note, PSO_NOTE_SIZE);
    pthread_mutex_lock(&mu);
    if (!workers) {   /* the game needs the other cores, and more than two compiles at a time are hardly faster on macOS */
        workers = (int)sysconf(_SC_NPROCESSORS_ONLN) / 4; if (workers < 1) workers = 1;
        for (int i = 0; i < workers; i++) { pthread_t t; pthread_create(&t, NULL, worker_main, NULL); pthread_detach(t); }
    }
    j->next = queue; queue = j; pending++;   /* newest first: it is what the player looks at now */
    pthread_cond_signal(&work_cv);
    if (wait_s > 0) {
        struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
        long ns = t.tv_nsec + (long)(wait_s * 1e9); t.tv_sec += ns / 1000000000; t.tv_nsec = ns % 1000000000;
        while (!j->built && pthread_cond_timedwait(&built_cv, &mu, &t) == 0) ;
    }
    pthread_mutex_unlock(&mu);
    return (uint64_t)(uintptr_t)j | 1;
}
uint64_t rt_pso_resolve(uint64_t h) { return rt_pso_is_deferred(h) ? __atomic_load_n(&job_of(h)->pipe, __ATOMIC_ACQUIRE) : h; }
void rt_pso_destroy(uint64_t h) {
    if (!rt_pso_is_deferred(h)) { drv.destroy_pipeline(dev, h, NULL); return; }
    Job *j = job_of(h);
    pthread_mutex_lock(&mu);
    int built = j->built; j->dead = 1;
    pthread_mutex_unlock(&mu);
    if (!built) return;   /* the worker does it */
    if (j->pipe) drv.destroy_pipeline(dev, j->pipe, NULL);
    job_free(j);
}
/* The game may destroy a shader module, pipeline layout or render pass as soon as vkCreateGraphicsPipelines has
 * returned. 1 = kept until no build is pending any more. */
int rt_pso_hold(PsoDestroyFn fn, uint64_t h) {
    pthread_mutex_lock(&mu);
    int keep = h && pending > 0;
    if (keep) {
        if (nheld == cap_held) held = realloc(held, sizeof *held * (size_t)(cap_held = cap_held ? 2 * cap_held : 64));
        held[nheld].fn = fn; held[nheld++].h = h;
    }
    pthread_mutex_unlock(&mu);
    return keep;
}
void rt_pso_drain(void) {   /* before a cache is destroyed: builds and the load use it */
    pthread_mutex_lock(&mu); while (pending || loading) pthread_cond_wait(&built_cv, &mu); pthread_mutex_unlock(&mu);
}
