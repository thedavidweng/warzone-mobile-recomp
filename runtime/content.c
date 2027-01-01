/* content.c - where the downloaded game content is.
 *
 * tools/build_wzm.py writes the folder into content_path.txt next to the run folder's other files. The game's shard_cache
 * and the runtime's cdn_cache and manifest_decoded.json are then read there. Links would do the same, but exFAT has none
 * on Windows. Without the file they are in the run folder itself, as in older builds. */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static char root[1024];
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void init(void) {
    FILE *f = fopen("content_path.txt", "r");
    if (!f) return;
    if (!fgets(root, sizeof root, f)) root[0] = 0;
    root[strcspn(root, "\r\n")] = 0;
    fclose(f);
    fprintf(stderr, "[content] using %s\n", root);
}
/* rel, such as "cdn_cache/_missing.txt", as a path of the host */
const char *rt_content_path(const char *rel, char *out, size_t n) {
    pthread_once(&once, init);
    snprintf(out, n, "%s%s%s", root, root[0] ? "/" : "", rel);
    return out;
}
/* A guest path in the shard_cache of the app's files folder as a path of the host; NULL for any other path, or when the
 * folder is an ordinary one under fs/. */
const char *rt_content_shards(const char *guest, const char *pkg, char *out, size_t n) {
    pthread_once(&once, init);
    if (!root[0]) return NULL;
    char pre[256]; size_t l;
    if (!strncmp(guest, "/sdcard/", 8)) { l = (size_t)snprintf(pre, sizeof pre, "/sdcard/Android/data/%s/files/", pkg); }
    else l = (size_t)snprintf(pre, sizeof pre, "/storage/emulated/0/Android/data/%s/files/", pkg);
    if (strncmp(guest, pre, l) || strncmp(guest + l, "shard_cache", 11) || (guest[l + 11] && guest[l + 11] != '/')) return NULL;
    return rt_content_path(guest + l, out, n);
}
/* The optional scenario was left out of the download: tools/cdn_backup.py --skip-scenario names it in its summary. */
int rt_content_skipped(const char *scenario) {
    char path[1200], want[80], text[4096];
    snprintf(want, sizeof want, "\"%s\"", scenario);
    FILE *f = fopen(rt_content_path("backup_summary.json", path, sizeof path), "rb");
    if (!f) return 0;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    return strstr(text, want) != NULL;
}
