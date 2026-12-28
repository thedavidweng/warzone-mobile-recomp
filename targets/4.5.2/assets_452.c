/* targets/4.5.2/assets_452.c - faster versions of two steps the game repeats for every asset while it loads. */
#include "rt.h"
#include "symbols_452.h"
#include <stdint.h>
#include <stdlib.h>

/* Finds each asset of the job in the pack tables; the first table that has it wins. The assets are in hash order. A table is
 * sorted up to a point, and the game compares every asset that is not in that part with each of the rows after it. Here
 * those rows are looked up among the assets instead. */
void db_bind_packed_assets(uint64_t job) {
    uint32_t first = ld32(job + 0x10), end = ld32(job + 0x14), n = 0;
    if (first >= end) return;
    uint64_t assets = ld64(ld64(ld64(job)) + 0x3010);
    struct { uint64_t hash, asset; int32_t seen; } *open = malloc((end - first) * sizeof *open);
    if (!open) abort();
    for (uint32_t i = first; i < end; i++) {
        uint64_t asset = ld64(assets + 12ull * i + 4);
        if (!ld16(asset + 0xe)) { open[n].hash = ld64(asset); open[n].asset = asset; open[n].seen = -1; n++; }
    }
    int32_t tables = (int32_t)ld32(IMG(G_packTableCount));
    for (int32_t t = 0; t < tables && n; t++) {
        int32_t id = (int32_t)ld32(IMG(G_packTableOrder) + 4ull * (uint32_t)t);
        uint64_t table = IMG(G_packTables) + 0x1e8ull * (uint32_t)id, rows = ld64(table + 0xa8);
        uint64_t sorted = ld64(table + 0x98), count = ld64(table + 0xa0);
        uint64_t bound = (uint64_t)(uint16_t)id << 32 | (uint64_t)ld16(table + 0x1e0) << 48;
        uint64_t from = 0;
        for (uint32_t i = 0; i < n && from < sorted; i++) {
            uint64_t step = 1, hi = from;   /* both sides are in hash order, so the next row is close */
            while (hi < sorted && ld64(rows + 20 * hi) < open[i].hash) { from = hi + 1; hi += step; step *= 2; }
            if (hi > sorted) hi = sorted;
            while (from < hi) {
                uint64_t mid = from + (hi - from) / 2;
                if (ld64(rows + 20 * mid) < open[i].hash) from = mid + 1; else hi = mid;
            }
            if (from == sorted || ld64(rows + 20 * from) != open[i].hash) continue;
            st64(open[i].asset + 8, (uint32_t)from | bound);
            open[i].seen = t;
        }
        for (uint64_t row = sorted; row < count; row++) {
            uint64_t hash = ld64(rows + 20 * row);
            uint32_t lo = 0, hi = n;
            while (lo < hi) {
                uint32_t mid = lo + (hi - lo) / 2;
                if (open[mid].hash < hash) lo = mid + 1; else hi = mid;
            }
            for (; lo < n && open[lo].hash == hash; lo++) {
                if (open[lo].seen == t) continue;
                st64(open[lo].asset + 8, (uint32_t)row | bound);
                open[lo].seen = t;
            }
        }
        if (!(bound >> 48)) continue;
        uint32_t left = 0;
        for (uint32_t i = 0; i < n; i++) if (open[i].seen != t) open[left++] = open[i];
        n = left;
    }
    free(open);
}

/* Any free entry will do. The game always starts at the first one, so every new asset passes all the used ones. */
void db_find_free_asset_entry(Ctx *c) {
    enum { ENTRIES = 51200 };
    static uint32_t next;   /* the caller holds the asset table's write lock */
    uint64_t table = IMG(G_assetEntries);
    for (uint32_t n = 0; n < ENTRIES; n++) {
        uint32_t i = (next + n) % ENTRIES;
        if (ld8(table + 16ull * i) & 1) continue;
        next = i + 1;
        c->x[11] = table + 16ull * i;
        c->x[12] = -(uint64_t)i;
        return;
    }
}
