#ifndef PSO_ASYNC_H
#define PSO_ASYNC_H
#include <stddef.h>
#include <stdint.h>
/* Pipeline creation for MoltenVK (macOS), see pso_async.c. */
typedef void (*PsoDestroyFn)(void *dev, uint64_t handle, const void *alloc);
typedef struct {
    int32_t (*create_cache)(void *dev, const void *ci, const void *alloc, uint64_t *out);
    int32_t (*merge_caches)(void *dev, uint64_t dst, uint32_t n, const uint64_t *src);
    int32_t (*create_graphics)(void *dev, uint64_t cache, uint32_t n, const void *cis, const void *alloc, uint64_t *out);
    int32_t (*create_compute)(void *dev, uint64_t cache, uint32_t n, const void *cis, const void *alloc, uint64_t *out);
    PsoDestroyFn destroy_cache, destroy_pipeline;
} PsoDriver;
#define PSO_CACHE_MERGE_SYNC 8u   /* VK_PIPELINE_CACHE_CREATE_INTERNALLY_SYNCHRONIZED_MERGE_BIT_KHR: every cache passed in here needs it */
#define PSO_NOTE_SIZE 48
typedef void (*PsoDoneFn)(uint64_t pipe, const void *note);

void rt_pso_init(void *dev, const PsoDriver *drv);
int32_t rt_pso_build(uint64_t cache, int graphics, uint32_t n, const uint8_t *cis, uint64_t *out, int prio);
long long rt_pso_built(double *secs);
void rt_pso_load(uint64_t cache, void *data, size_t n);
int rt_pso_loading(void);
void rt_pso_collect(uint64_t cache);
uint64_t rt_pso_defer(uint64_t cache, const uint8_t *ci, double wait_s, PsoDoneFn done, const void *note);
static inline int rt_pso_is_deferred(uint64_t handle) { return (int)(handle & 1); }
uint64_t rt_pso_resolve(uint64_t handle);
void rt_pso_destroy(uint64_t handle);
int rt_pso_hold(PsoDestroyFn destroy, uint64_t handle);
void rt_pso_drain(void);
#endif
