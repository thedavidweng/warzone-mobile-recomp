/* rt_event.h - the engine's events, for the hooks of each game version (shims_pthread.c) */
#ifndef RT_EVENT_H
#define RT_EVENT_H
#include "rt.h"
void rt_guest_event_init(uint64_t ev, int manual, int set);
void rt_guest_event_set(uint64_t ev);
void rt_guest_event_reset(uint64_t ev);
int rt_guest_event_wait(Ctx *c, uint64_t ev, uint32_t ms);   /* ms = 0xffffffff: no limit; 1 = signalled, 0 = timed out */
#endif
