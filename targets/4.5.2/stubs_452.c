/* targets/4.5.2/stubs_452.c — Minimal stubs for 3.10-only hooks not yet ported to 4.5.2. */
#include "rt.h"
#include <stdio.h>

volatile int lab_nk_live = 0;

int lab_br_hook(Ctx *c, uint64_t off) { (void)c; (void)off; return 0; }
int lab_variant_exists(Ctx *c) { (void)c; return 0; }
int lab_mapready_diag(Ctx *c) { (void)c; return 0; }
int lab_lua_bridge(Ctx *c) { (void)c; return 0; }
int lab_lobby_oob_hook(Ctx *c) { (void)c; return 0; }
int lab_lobby_info_hook(Ctx *c) { (void)c; return 0; }
void lab_side_keep_frame(Ctx *c) { (void)c; }
void lab_side_keep_set(int v) { (void)v; }
void lab_lobby_drop(int kind, int reason) { (void)kind; (void)reason; }
int rt_sl_pool_hook(Ctx *c, uint64_t off) { (void)c; (void)off; return 0; }
int rt_oldmap_tool(int argc, char **argv) { (void)argc; (void)argv; fprintf(stderr, "[oldmap] not enabled for 4.5.2\n"); return 1; }
