/* settings.c - wzm_settings.ini next to wzm.exe (written by the launcher), e.g.
 *   [display]  width=1920  height=1080  mode=borderless        (windowed | borderless)
 *   [overlay]  enabled=1  position=top-left  scale=1.0  opacity=60  fps=1 frametime=1 graph=1 cpu=1 ram=1 threads=1 textures=1 boot=1
 * Lines are "key=value". "#" or ";" start a comment at the beginning of a line or after a space; inside a value they belong to it, as for the
 * launchers (player name "Name#1", the key ";"). Environment variables still win where they exist (WZM_WIDTH, ...). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <unistd.h>

typedef struct { char sec[32], key[48], val[480]; int dirty; } SetEnt;   /* dirty: changed by the game since the last save */
static SetEnt ents[512];   /* the game's and both launchers' own keys are about 220, more come with [dvars] */
static int nents, loaded;
static pthread_mutex_t set_mu = PTHREAD_MUTEX_INITIALIZER; static volatile int set_gen = 1;
static void trim(char *s) { char *e = s + strlen(s); while (e > s && isspace((unsigned char)e[-1])) *--e = 0; char *b = s; while (isspace((unsigned char)*b)) b++; if (b != s) memmove(s, b, strlen(b) + 1); }
static char *comment_at(char *line) {   /* where the comment of a line begins, NULL = none */
    char *eq = strchr(line, '='), *p = line, *k = line; size_t n; while (isspace((unsigned char)*k)) k++;
    if (*k == '#' || *k == ';') return k;
    if (eq) { p = eq + 1; for (n = (size_t)(eq - k); n && isspace((unsigned char)k[n - 1]); ) n--;
              if ((n == 11 && !strncmp(k, "player_name", n)) || (n == 6 && !strncmp(k, "folder", n))) return NULL; }   /* free text: "Name #1", "D:\\Videos #2" */
    for (; (p = strpbrk(p, "#;")) != NULL; p++) if (isspace((unsigned char)p[-1])) return p;
    return NULL;
}
/* [equnread] a file that is there but cannot be opened (another program holds it for a moment) is not a missing one: tried for half a second */
static FILE *open_ini(const char *name, int *missing) {
    FILE *f; *missing = 0;
    for (int i = 0; (errno = 0, f = fopen(name, "rb")) == NULL && i < 50; i++) { if (errno == ENOENT) { *missing = 1; break; } usleep(10000); }
    return f;
}
static void read_ini(void) {
    int missing; FILE *f = open_ini("wzm_settings.ini", &missing); if (!f) return;
    char line[512], sec[32] = "";
    while (fgets(line, sizeof line, f) && nents < (int)(sizeof ents / sizeof ents[0])) {
        char *c = comment_at(line); if (c) *c = 0; trim(line); if (!line[0]) continue;
        if (line[0] == '[') { char *e = strchr(line, ']'); if (e) { *e = 0; snprintf(sec, sizeof sec, "%s", line + 1); trim(sec); } continue; }
        char *eq = strchr(line, '='); if (!eq) continue; *eq = 0;
        SetEnt *s = &ents[nents++]; snprintf(s->sec, sizeof s->sec, "%s", sec); snprintf(s->key, sizeof s->key, "%s", line); snprintf(s->val, sizeof s->val, "%s", eq + 1);
        trim(s->key); trim(s->val);
    }
    fclose(f);
    fprintf(stderr, "[settings] wzm_settings.ini: %d values\n", nents);
}
/* a second thread waits until the file is read (it got the default of every setting before) */
static void load(void) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    if (__atomic_load_n(&loaded, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&mu); if (!loaded) { read_ini(); __atomic_store_n(&loaded, 1, __ATOMIC_RELEASE); } pthread_mutex_unlock(&mu);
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
 * its section (a new section at the end of the file).
 * [setkeep] Only the keys the game changed itself are written; every other line stays as it is in the file now. The launcher
 * writes the same file while the game runs: the game used to put back all values from its own start, e.g. channel=stable
 * after the player had joined the beta. File missing: everything is written. */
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
    if (i == nents) { if (nents >= (int)(sizeof ents / sizeof ents[0])) { pthread_mutex_unlock(&set_mu); return 0; } nents++; snprintf(ents[i].sec, sizeof ents[i].sec, "%s", sec); snprintf(ents[i].key, sizeof ents[i].key, "%s", key); }
    snprintf(ents[i].val, sizeof ents[i].val, "%s", val); ents[i].dirty = 1;
    for (int k = 0; k < ndels; k++) if (!strcmp(dels[k].sec, sec) && !strcmp(dels[k].key, key)) { dels[k] = dels[--ndels]; break; }
    __atomic_add_fetch(&set_gen, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&set_mu);
    return 1;
}
/* The new file takes the place of the old one, whose text goes into .bak. In one step: with two there was a moment without the file, and a launcher that
 * read it then wrote a new one with only its own keys. A virus scanner can hold either of them for a moment: tried for half a second, else the old one stays. */
/* [powercut] The new file is on the drive before that: else a power cut right after a save can leave wzm_settings.ini with only zeros in it. */
#ifdef _WIN32
#include <io.h>
#define ON_DRIVE(f) (fflush(f) == 0 && _commit(_fileno(f)) == 0)
#else
#define ON_DRIVE(f) (fflush(f) == 0 && fsync(fileno(f)) == 0)
#endif
#ifdef _WIN32
__declspec(dllimport) int __stdcall MoveFileExA(const char *, const char *, unsigned long);
#define REPLACE(a, b) (MoveFileExA(a, b, 1) != 0)
#else
#define REPLACE(a, b) (rename(a, b) == 0)
#endif
static int new_file_in(const char *old, size_t n) {
    if (old) { FILE *f = fopen("wzm_settings.ini.bak", "wb"); if (f) { fwrite(old, 1, n, f); fclose(f); } }
    for (int i = 0; i < 50; i++) { if (i) usleep(10000); if (REPLACE("wzm_settings.ini.tmp", "wzm_settings.ini")) return 1; }
    return 0;
}
int rt_settings_save(void) {
    load();
    pthread_mutex_lock(&set_mu);
    char *old = NULL; size_t n = 0;
    int missing; FILE *f = open_ini("wzm_settings.ini", &missing);
    int whole = f || missing;
    if (f) { fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET); if (L > 0) { old = malloc((size_t)L + 1); n = old ? fread(old, 1, (size_t)L, f) : 0; whole = old && n == (size_t)L; if (old) old[n] = 0; } fclose(f); }
    if (!whole) {   /* the file's other lines are not known now: it stays, our changes wait for the next save */
        pthread_mutex_unlock(&set_mu); free(old); fprintf(stderr, "[settings] the settings file cannot be read now: not saved\n"); fflush(stderr); return 0; }
    size_t cap = n + (size_t)nents * sizeof(SetEnt) + 64; char *out = malloc(cap); size_t o = 0;
    char *done = calloc((size_t)nents + 1, 1), sec[32] = "";
    if (old) for (int k = 0; k < nents; k++) if (!ents[k].dirty) done[k] = 2;   /* 2: not ours to write, the file's line (or its absence) counts */
    #define FLUSH_SEC() do { for (int k = 0; k < nents; k++) if (!done[k] && !strcmp(ents[k].sec, sec) && sec[0]) { \
            o += (size_t)snprintf(out + o, cap - o, "%s=%s\n", ents[k].key, ents[k].val); done[k] = 1; } } while (0)
    for (char *p = old; p && *p; ) {
        char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p + 1) : strlen(p);
        char line[512]; size_t ln = len < sizeof line - 1 ? len : sizeof line - 1; memcpy(line, p, ln); line[ln] = 0;
        char t[512]; snprintf(t, sizeof t, "%s", line); char *c = comment_at(t); if (c) *c = 0; trim(t);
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
                    if (done[k] == 2) break;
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
    if (f) { ok = fwrite(out, 1, o, f) == o && ON_DRIVE(f); ok = (fclose(f) == 0) && ok; }
    if (ok) ok = new_file_in(old, n);
    if (ok) { for (int k = 0; k < nents; k++) ents[k].dirty = 0; ndels = 0; }   /* on disk: a later change by the launcher wins */
    pthread_mutex_unlock(&set_mu);
    free(old); free(out); free(done);
    fprintf(stderr, "[settings] wzm_settings.ini %s\n", ok ? "saved" : "could not be saved"); fflush(stderr);
    return ok;
}
