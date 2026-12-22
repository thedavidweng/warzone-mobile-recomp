/* settings.c - wzm_settings.ini next to wzm.exe (written by the launcher), e.g.
 *   [display]  width=1920  height=1080  mode=borderless        (windowed | borderless)
 *   [overlay]  enabled=1  position=top-left  scale=1.0  opacity=60  fps=1 frametime=1 graph=1 cpu=1 ram=1 threads=1 textures=1 boot=1
 * Lines are "key=value"; "#" or ";" start comments. Environment variables still win where they exist (WZM_WIDTH, ...). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>

typedef struct { char sec[32], key[48], val[128]; } SetEnt;
static SetEnt ents[256]; static int nents, loaded;
static pthread_mutex_t set_mu = PTHREAD_MUTEX_INITIALIZER; static volatile int set_gen = 1;
static void trim(char *s) { char *e = s + strlen(s); while (e > s && isspace((unsigned char)e[-1])) *--e = 0; char *b = s; while (isspace((unsigned char)*b)) b++; if (b != s) memmove(s, b, strlen(b) + 1); }
static void load(void) {
    if (loaded) return; loaded = 1;
    FILE *f = fopen("wzm_settings.ini", "rb"); if (!f) return;
    char line[512], sec[32] = "";
    while (fgets(line, sizeof line, f) && nents < 256) {
        char *c = strpbrk(line, "#;"); if (c) *c = 0; trim(line); if (!line[0]) continue;
        if (line[0] == '[') { char *e = strchr(line, ']'); if (e) { *e = 0; snprintf(sec, sizeof sec, "%s", line + 1); trim(sec); } continue; }
        char *eq = strchr(line, '='); if (!eq) continue; *eq = 0;
        SetEnt *s = &ents[nents++]; snprintf(s->sec, sizeof s->sec, "%s", sec); snprintf(s->key, sizeof s->key, "%s", line); snprintf(s->val, sizeof s->val, "%s", eq + 1);
        trim(s->key); trim(s->val);
    }
    fclose(f);
    fprintf(stderr, "[settings] wzm_settings.ini: %d values\n", nents);
}
const char *rt_setting(const char *sec, const char *key, const char *def) {
    load();
    for (int i = 0; i < nents; i++) if (!strcmp(ents[i].sec, sec) && !strcmp(ents[i].key, key)) return ents[i].val;
    return def;
}
int rt_setting_int(const char *sec, const char *key, int def) { const char *v = rt_setting(sec, key, NULL); return v && *v ? atoi(v) : def; }
double rt_setting_num(const char *sec, const char *key, double def) { const char *v = rt_setting(sec, key, NULL); return v && *v ? atof(v) : def; }

/* Live changes (the in-game ADVANCED GRAPHICS menu): rt_setting_set stores a value in memory and bumps the change
 * counter (readers that cache a value re-read it when rt_settings_gen() moves); rt_settings_save writes the ini back,
 * keeping its comments, order and every other line: a changed key is replaced in place, a new key goes at the end of
 * its section (a new section at the end of the file). */
/* the idx-th key of a section (for free-form sections such as [dvars]); 0 when there is none. Copies out under the lock. */
int rt_settings_entry(const char *sec, int idx, char *key, size_t kn, char *val, size_t vn) {
    load();
    pthread_mutex_lock(&set_mu);
    int found = 0;
    for (int i = 0, k = 0; i < nents; i++) if (!strcmp(ents[i].sec, sec)) { if (k++ == idx) { snprintf(key, kn, "%s", ents[i].key); snprintf(val, vn, "%s", ents[i].val); found = 1; break; } }
    pthread_mutex_unlock(&set_mu);
    return found;
}
int rt_settings_gen(void) { return set_gen; }
/* keys removed with rt_setting_del: dropped from the ini at the next save */
static SetEnt dels[64]; static int ndels;
int rt_setting_del(const char *sec, const char *key) {
    load();
    pthread_mutex_lock(&set_mu);
    for (int i = 0; i < nents; i++) if (!strcmp(ents[i].sec, sec) && !strcmp(ents[i].key, key)) { memmove(&ents[i], &ents[i + 1], (size_t)(nents - i - 1) * sizeof *ents); nents--; break; }
    int k; for (k = 0; k < ndels; k++) if (!strcmp(dels[k].sec, sec) && !strcmp(dels[k].key, key)) break;
    if (k == ndels && ndels < 64) { snprintf(dels[ndels].sec, sizeof dels[0].sec, "%s", sec); snprintf(dels[ndels].key, sizeof dels[0].key, "%s", key); ndels++; }
    __atomic_add_fetch(&set_gen, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&set_mu);
    return 1;
}
int rt_setting_set(const char *sec, const char *key, const char *val) {
    load();
    pthread_mutex_lock(&set_mu);
    int i; for (i = 0; i < nents; i++) if (!strcmp(ents[i].sec, sec) && !strcmp(ents[i].key, key)) break;
    if (i == nents) { if (nents >= 256) { pthread_mutex_unlock(&set_mu); return 0; } nents++; snprintf(ents[i].sec, sizeof ents[i].sec, "%s", sec); snprintf(ents[i].key, sizeof ents[i].key, "%s", key); }
    snprintf(ents[i].val, sizeof ents[i].val, "%s", val);
    for (int k = 0; k < ndels; k++) if (!strcmp(dels[k].sec, sec) && !strcmp(dels[k].key, key)) { dels[k] = dels[--ndels]; break; }
    __atomic_add_fetch(&set_gen, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&set_mu);
    return 1;
}
int rt_settings_save(void) {
    load();
    pthread_mutex_lock(&set_mu);
    char *old = NULL; size_t n = 0;
    FILE *f = fopen("wzm_settings.ini", "rb");
    if (f) { fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET); if (L > 0) { old = malloc((size_t)L + 1); n = fread(old, 1, (size_t)L, f); old[n] = 0; } fclose(f); }
    size_t cap = n + (size_t)nents * 256 + 64; char *out = malloc(cap); size_t o = 0;
    char *done = calloc((size_t)nents + 1, 1), sec[32] = "";
    #define FLUSH_SEC() do { for (int k = 0; k < nents; k++) if (!done[k] && !strcmp(ents[k].sec, sec) && sec[0]) { \
            o += (size_t)snprintf(out + o, cap - o, "%s=%s\n", ents[k].key, ents[k].val); done[k] = 1; } } while (0)
    for (char *p = old; p && *p; ) {
        char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p + 1) : strlen(p);
        char line[512]; size_t ln = len < sizeof line - 1 ? len : sizeof line - 1; memcpy(line, p, ln); line[ln] = 0;
        char t[512]; snprintf(t, sizeof t, "%s", line); char *c = strpbrk(t, "#;"); if (c) *c = 0; trim(t);
        int replaced = 0;
        if (t[0] == '[') {
            /* new section: first append the keys the previous one is missing (before its trailing blank lines is not
             * worth the trouble) */
            FLUSH_SEC();
            char *q = strchr(t, ']'); if (q) { *q = 0; snprintf(sec, sizeof sec, "%s", t + 1); trim(sec); }
        } else if (t[0]) {
            char *eq = strchr(t, '=');
            if (eq) { *eq = 0; trim(t);
                for (int k = 0; k < nents; k++) if (!strcmp(ents[k].sec, sec) && !strcmp(ents[k].key, t)) {
                    if (!done[k]) o += (size_t)snprintf(out + o, cap - o, "%s=%s\n", ents[k].key, ents[k].val);
                    done[k] = 1; replaced = 1; break; }
                if (!replaced) for (int k = 0; k < ndels; k++) if (!strcmp(dels[k].sec, sec) && !strcmp(dels[k].key, t)) { replaced = 1; break; } }
        }
        if (!replaced) { if (o + len + 1 > cap) { cap = (o + len + 1) * 2; out = realloc(out, cap); } memcpy(out + o, p, len); o += len; if (!e) out[o++] = '\n'; }
        p += len;
    }
    FLUSH_SEC();
    for (int k = 0; k < nents; k++) if (!done[k]) {   /* sections the file does not have yet */
        snprintf(sec, sizeof sec, "%s", ents[k].sec);
        o += (size_t)snprintf(out + o, cap - o, "[%s]\n", sec);
        FLUSH_SEC();
    }
    #undef FLUSH_SEC
    int ok = 0;
    f = fopen("wzm_settings.ini.tmp", "wb");
    if (f) { ok = fwrite(out, 1, o, f) == o; ok = (fclose(f) == 0) && ok; }
    if (ok) { remove("wzm_settings.ini.bak"); rename("wzm_settings.ini", "wzm_settings.ini.bak"); ok = rename("wzm_settings.ini.tmp", "wzm_settings.ini") == 0; }
    pthread_mutex_unlock(&set_mu);
    free(old); free(out); free(done);
    fprintf(stderr, "[settings] wzm_settings.ini %s\n", ok ? "saved" : "could not be saved"); fflush(stderr);
    return ok;
}
