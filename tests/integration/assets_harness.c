/* targets/4.5.2/assets_452.c against the plain search the game does. */
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../../targets/4.5.2/assets_452.c"

uint64_t rt_img_base;
enum { ASSETS = 3000, TABLES = 6, ROWS = 900 };
static uint64_t asset[ASSETS][2], want[ASSETS];
static uint8_t rows[TABLES][ROWS * 20], list[ASSETS * 12], owner[0x3018];
static int cmp(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return (x > y) - (x < y); }

static void test_bind(void) {
    uint64_t *all = malloc(ASSETS * 8), job[3], owner_p = (uint64_t)owner, assets_p = (uint64_t)list;
    for (int i = 0; i < ASSETS; i++) all[i] = (uint64_t)rand() % 9000;   /* some hashes come up twice */
    qsort(all, ASSETS, 8, cmp);
    for (int i = 0; i < ASSETS; i++) { asset[i][0] = all[i]; st64((uint64_t)list + 12 * i + 4, (uint64_t)asset[i]); }
    memcpy(owner + 0x3010, &assets_p, 8);
    st32(IMG(G_packTableCount), TABLES);
    for (int t = 0; t < TABLES; t++) {
        int id = (t * 5 + 2) % TABLES, sorted = t == 1 ? 0 : t == 2 ? ROWS : ROWS / 2;
        uint64_t key[ROWS], table = IMG(G_packTables) + 0x1e8 * id;
        for (int r = 0; r < ROWS; r++) key[r] = (uint64_t)rand() % 9000;
        qsort(key, sorted, 8, cmp);
        for (int r = 0; r < ROWS; r++) st64((uint64_t)rows[t] + 20 * r, key[r]);
        st32(IMG(G_packTableOrder) + 4 * t, id);
        st64(table + 0x98, sorted); st64(table + 0xa0, ROWS); st64(table + 0xa8, (uint64_t)rows[t]);
        st16(table + 0x1e0, t == 3 ? 0 : 7 + t);   /* pack 0 leaves the asset open for the next table */
    }
    for (int i = 0; i < ASSETS; i++)
        for (int t = 0; t < TABLES && !(want[i] >> 48); t++) {
            uint64_t id = ld32(IMG(G_packTableOrder) + 4 * t), table = IMG(G_packTables) + 0x1e8 * id;
            for (int r = 0; r < ROWS; r++)
                if (ld64((uint64_t)rows[t] + 20 * r) == asset[i][0]) { want[i] = r | id << 32 | (uint64_t)ld16(table + 0x1e0) << 48; break; }
        }
    job[0] = (uint64_t)&owner_p;
    for (int i = 0; i < ASSETS; i += 1000) { job[2] = (uint64_t)(i + 1000) << 32 | (uint32_t)i; db_bind_packed_assets((uint64_t)job); }
    for (int i = 0; i < ASSETS; i++)
        if (asset[i][1] != want[i]) { fprintf(stderr, "asset %d: %llx, not %llx\n", i, (unsigned long long)asset[i][1], (unsigned long long)want[i]); exit(1); }
}

static void test_free_entry(void) {
    Ctx *c = calloc(1, sizeof *c);
    uint64_t table = IMG(G_assetEntries);
    for (int i = 0; i < 51200; i++) {
        db_find_free_asset_entry(c);
        uint64_t e = c->x[11];
        if (e != table - 16 * c->x[12] || ld8(e) & 1) { fprintf(stderr, "entry %d is wrong\n", i); exit(1); }
        st8(e, 1);
    }
    st8(table + 16 * 40000, 0);
    db_find_free_asset_entry(c);
    if (c->x[11] != table + 16 * 40000) { fprintf(stderr, "the only free entry was not found\n"); exit(1); }
}

int main(void) {
    void *m = mmap(NULL, 0xe000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED) return 2;
    rt_img_base = (uint64_t)m;
    test_bind(); test_free_entry();
    return 0;
}
