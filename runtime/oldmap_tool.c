/* oldmap_tool.c - CLASSIC MAPS on Windows and Linux: builds a map converted from 2.11.3 from its recipe, like the phone
 * does (tools/android/oldmap.c, same plan format). Written by Claude 2026-12-10; Linux 2026-12-13.
 *   wzm(.exe) --oldmap <plan> <status>     (cwd = output/WZM; started by the launcher's CLASSIC MAPS page)
 * The launcher downloads the map's recipe pack, writes its ops files and the plan (paths relative to output/WZM), and
 * runs this. Downloads: WinHTTP on Windows, the system's curl (else wget) on Linux (2.11.3 zone files and stream chunks
 * from the game's CDNs); Oodle is the game's own OodleLZ_Decompress (libgame 0x545d7c4), called through the recompiled
 * image like the phone calls it.
 * Plan steps (one per line): G download, H byte range of a shard, L check, K decode KAPI chunks, R concatenate,
 * F fastfile -> zone stream, A recipe ops -> file (xxh64 checked), M rename, X delete. A run of >= 8 G / H lines is
 * downloaded by 4 threads.
 * Status file (rewritten every 0.3 s): "<state> <line> <lines> <bytes> <step bytes>\n<error>\n", state 1 running,
 * 2 done, 3 failed. The launcher stops the build by creating "<status>.stop". */
#include "rt.h"
#include "rt_dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if WZM_OLDMAPS && (defined(_WIN32) || defined(__linux__))
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <spawn.h>
#include <pthread.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
extern char **environ;
#endif

uint64_t rt_load_image(const char *path, uint64_t *init_array, size_t *init_count, size_t init_max);
Ctx *rt_new_thread_ctx(void);
typedef unsigned char B; typedef unsigned int U; typedef unsigned long long Q; typedef long long S64;
static volatile S64 ST[8];   /* 0 state, 1 line, 2 lines, 3 bytes, 4 step bytes, 5 stop */
static char ERR[256];
static void sfail(const char *a, const char *b) { if (ERR[0]) return; snprintf(ERR, sizeof ERR, "%s%s%s", a ? a : "", b ? ": " : "", b ? b : ""); }

/* ---- the operating system: files (UTF-8 paths, relative to the cwd), threads, time, HTTP */
#ifdef _WIN32
typedef HANDLE FH;
#define FH_BAD INVALID_HANDLE_VALUE
typedef HINTERNET HS;
typedef HANDLE THR;
#define THRFN(name) static DWORD WINAPI name(LPVOID arg_)
#define THR_RET return 0
static void add64(volatile S64 *p, S64 n) { InterlockedAdd64((volatile LONG64 *)p, n); }
static void set64(volatile S64 *p, S64 v) { InterlockedExchange64((volatile LONG64 *)p, v); }
static void inc64(volatile S64 *p) { InterlockedIncrement64((volatile LONG64 *)p); }
static void sleep_ms(unsigned ms) { Sleep(ms); }
static unsigned long tick_ms(void) { return GetTickCount(); }
static THR thr_start(LPTHREAD_START_ROUTINE fn, void *a) { return CreateThread(NULL, 0, fn, a, 0, NULL); }
static void thr_join(THR t) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
static FH fopen_w(const char *p, int rd, int app) {
    wchar_t w[1024]; if (!MultiByteToWideChar(CP_UTF8, 0, p, -1, w, 1024)) return INVALID_HANDLE_VALUE;
    HANDLE h = CreateFileW(w, rd ? GENERIC_READ : GENERIC_WRITE, FILE_SHARE_READ | (rd ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : 0), NULL,
                           rd ? OPEN_EXISTING : (app ? OPEN_ALWAYS : CREATE_ALWAYS), FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE && app) SetFilePointer(h, 0, NULL, FILE_END);
    return h;
}
static long f_pread(FH h, void *b, U n, S64 off) { OVERLAPPED o; memset(&o, 0, sizeof o); o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32); DWORD got = 0;
    if (!ReadFile(h, b, n, &got, &o)) return -1; return (long)got; }
static long f_read(FH h, void *b, U n) { DWORD got = 0; if (!ReadFile(h, b, n, &got, NULL)) return -1; return (long)got; }
static int f_write(FH h, const void *b, U n) { DWORD w = 0; return WriteFile(h, b, n, &w, NULL) && w == n; }
static void f_close(FH h) { CloseHandle(h); }
static S64 hsize(FH h) { LARGE_INTEGER s; return GetFileSizeEx(h, &s) ? s.QuadPart : -1; }
static void f_unlink(const char *p) { wchar_t w[1024]; if (MultiByteToWideChar(CP_UTF8, 0, p, -1, w, 1024)) DeleteFileW(w); }
static int f_rename(const char *a, const char *b) { wchar_t x[1024], y[1024]; if (!MultiByteToWideChar(CP_UTF8, 0, a, -1, x, 1024) || !MultiByteToWideChar(CP_UTF8, 0, b, -1, y, 1024)) return -1;
    return MoveFileExW(x, y, MOVEFILE_REPLACE_EXISTING) ? 0 : -1; }
#else
typedef int FH;
#define FH_BAD (-1)
typedef int HS;   /* no session: every download is one curl / wget run */
typedef pthread_t THR;
#define THRFN(name) static void *name(void *arg_)
#define THR_RET return NULL
static void add64(volatile S64 *p, S64 n) { __atomic_fetch_add(p, n, __ATOMIC_SEQ_CST); }
static void set64(volatile S64 *p, S64 v) { __atomic_store_n(p, v, __ATOMIC_SEQ_CST); }
static void inc64(volatile S64 *p) { __atomic_fetch_add(p, 1, __ATOMIC_SEQ_CST); }
static void sleep_ms(unsigned ms) { usleep(ms * 1000u); }
static unsigned long tick_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static THR thr_start(void *(*fn)(void *), void *a) { pthread_t t; return pthread_create(&t, NULL, fn, a) == 0 ? t : 0; }
static void thr_join(THR t) { pthread_join(t, NULL); }
static FH fopen_w(const char *p, int rd, int app) { return open(p, rd ? O_RDONLY : (O_WRONLY | O_CREAT | (app ? O_APPEND : O_TRUNC)), 0644); }
static long f_pread(FH h, void *b, U n, S64 off) { long d = 0; while (d < (long)n) { ssize_t r = pread(h, (B *)b + d, n - (U)d, off + d); if (r < 0 && errno == EINTR) continue; if (r <= 0) break; d += r; } return d; }
static long f_read(FH h, void *b, U n) { for (;;) { ssize_t r = read(h, b, n); if (r < 0 && errno == EINTR) continue; return (long)r; } }
static int f_write(FH h, const void *b, U n) { U d = 0; while (d < n) { ssize_t w = write(h, (const B *)b + d, n - d); if (w < 0 && errno == EINTR) continue; if (w <= 0) return 0; d += (U)w; } return 1; }
static void f_close(FH h) { close(h); }
static S64 hsize(FH h) { struct stat s; return fstat(h, &s) == 0 ? (S64)s.st_size : -1; }
static void f_unlink(const char *p) { unlink(p); }
static int f_rename(const char *a, const char *b) { return rename(a, b) == 0 ? 0 : -1; }
#endif
static void add_bytes(S64 n) { add64(&ST[3], n); }
static S64 fsize(const char *p) { FH h = fopen_w(p, 1, 0); if (h == FH_BAD) return -1; S64 n = hsize(h); f_close(h); return n; }
static S64 num(const char *s) { S64 v = 0; if (!s) return -1; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

/* ---- SHA-1 */
typedef struct { U h[5]; Q n; B b[64]; U k; } Sha;
static U rol(U v, int s) { return (v << s) | (v >> (32 - s)); }
static void sha_blk(Sha *c, const B *p) {
    U w[80], a, b, cc, d, e, t; int i;
    for (i = 0; i < 16; i++) w[i] = ((U)p[4 * i] << 24) | ((U)p[4 * i + 1] << 16) | ((U)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4];
    for (i = 0; i < 80; i++) {
        U f, k;
        if (i < 20) { f = (b & cc) | (~b & d); k = 0x5a827999; } else if (i < 40) { f = b ^ cc ^ d; k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & cc) | (b & d) | (cc & d); k = 0x8f1bbcdc; } else { f = b ^ cc ^ d; k = 0xca62c1d6; }
        t = rol(a, 5) + f + e + k + w[i]; e = d; d = cc; cc = rol(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}
static void sha_init(Sha *c) { c->h[0] = 0x67452301; c->h[1] = 0xefcdab89; c->h[2] = 0x98badcfe; c->h[3] = 0x10325476; c->h[4] = 0xc3d2e1f0; c->n = 0; c->k = 0; }
static void sha_add(Sha *c, const B *p, size_t n) { c->n += n; while (n) { if (c->k == 0) while (n >= 64) { sha_blk(c, p); p += 64; n -= 64; } if (!n) break; c->b[c->k++] = *p++; n--; if (c->k == 64) { sha_blk(c, c->b); c->k = 0; } } }
static void sha_hex(Sha *c, char *out) {
    Q bits = c->n * 8; B z = 0x80; sha_add(c, &z, 1); z = 0; while (c->k != 56) sha_add(c, &z, 1);
    B l[8]; int i; for (i = 0; i < 8; i++) l[i] = (B)(bits >> (56 - 8 * i)); sha_add(c, l, 8);
    const char *hx = "0123456789abcdef"; for (i = 0; i < 20; i++) { B v = (B)(c->h[i / 4] >> (24 - 8 * (i % 4))); out[2 * i] = hx[v >> 4]; out[2 * i + 1] = hx[v & 15]; } out[40] = 0;
}
static int fsha(const char *p, char *hex) { FH h = fopen_w(p, 1, 0); if (h == FH_BAD) return 0; B *b = malloc(1 << 20); if (!b) { f_close(h); return 0; }
    Sha c; sha_init(&c); long r; while ((r = f_read(h, b, 1 << 20)) > 0) sha_add(&c, b, (size_t)r); f_close(h); free(b); sha_hex(&c, hex); return 1; }

/* ---- XXH64 (streaming) */
#define P1 0x9E3779B185EBCA87ULL
#define P2 0xC2B2AE3D27D4EB4FULL
#define P3 0x165667B19E3779F9ULL
#define P4 0x85EBCA77C2B2AE63ULL
#define P5 0x27D4EB2F165667C5ULL
typedef struct { Q v[4]; Q n; B b[32]; U k; } Xx;
static Q r64(Q v, int s) { return (v << s) | (v >> (64 - s)); }
static Q rd64(const B *p) { Q v; memcpy(&v, p, 8); return v; }
static U rd32(const B *p) { U v; memcpy(&v, p, 4); return v; }
static Q xround(Q a, Q in) { a += in * P2; a = r64(a, 31); return a * P1; }
static void xx_init(Xx *x) { x->v[0] = P1 + P2; x->v[1] = P2; x->v[2] = 0; x->v[3] = 0 - P1; x->n = 0; x->k = 0; }
static void xx_add(Xx *x, const B *p, size_t n) {
    x->n += n;
    while (n) {
        if (x->k == 0 && n >= 32) { x->v[0] = xround(x->v[0], rd64(p)); x->v[1] = xround(x->v[1], rd64(p + 8)); x->v[2] = xround(x->v[2], rd64(p + 16)); x->v[3] = xround(x->v[3], rd64(p + 24)); p += 32; n -= 32; continue; }
        x->b[x->k++] = *p++; n--;
        if (x->k == 32) { x->v[0] = xround(x->v[0], rd64(x->b)); x->v[1] = xround(x->v[1], rd64(x->b + 8)); x->v[2] = xround(x->v[2], rd64(x->b + 16)); x->v[3] = xround(x->v[3], rd64(x->b + 24)); x->k = 0; }
    }
}
static Q xmerge(Q h, Q v) { v = xround(0, v); h ^= v; return h * P1 + P4; }
static Q xx_end(Xx *x) {
    Q h; U i = 0;
    if (x->n >= 32) { h = r64(x->v[0], 1) + r64(x->v[1], 7) + r64(x->v[2], 12) + r64(x->v[3], 18); h = xmerge(h, x->v[0]); h = xmerge(h, x->v[1]); h = xmerge(h, x->v[2]); h = xmerge(h, x->v[3]); }
    else h = x->v[2] + P5;
    h += x->n;
    for (; i + 8 <= x->k; i += 8) { h ^= xround(0, rd64(x->b + i)); h = r64(h, 27) * P1 + P4; }
    if (i + 4 <= x->k) { h ^= (Q)rd32(x->b + i) * P1; h = r64(h, 23) * P2 + P3; i += 4; }
    for (; i < x->k; i++) { h ^= x->b[i] * P5; h = r64(h, 11) * P1; }
    h ^= h >> 33; h *= P2; h ^= h >> 29; h *= P3; h ^= h >> 32; return h;
}

/* ---- buffered output */
typedef struct { FH h; B *buf; U n; Xx x; S64 tot; int bad; } Out;
static int out_open(Out *o, const char *p) { o->h = fopen_w(p, 0, 0); o->buf = malloc(1 << 20); o->n = 0; o->tot = 0; o->bad = 0; xx_init(&o->x); return o->h != FH_BAD && o->buf; }
static void out_flush(Out *o) { if (o->n && !f_write(o->h, o->buf, o->n)) o->bad = 1; o->n = 0; }
static void out_put(Out *o, const B *p, size_t n) { xx_add(&o->x, p, n); o->tot += (S64)n; add_bytes((S64)n);
    while (n) { size_t k = (1 << 20) - o->n; if (k > n) k = n; memcpy(o->buf + o->n, p, k); o->n += (U)k; p += k; n -= k; if (o->n == (1 << 20)) out_flush(o); } }
static int out_close(Out *o) { if (o->h != FH_BAD) { out_flush(o); f_close(o->h); } free(o->buf); return !o->bad && o->h != FH_BAD; }

/* ---- downloads: http_to(session, url, "a-b" or NULL, open output) -> 0 ok, 22 HTTP error, -1 network */
#ifdef _WIN32   /* WinHTTP; one session per thread keeps its connections alive */
static int http_to(HS s, const char *url, const char *range, FH out) {
    wchar_t wu[2048], host[256], path[2048]; if (!MultiByteToWideChar(CP_UTF8, 0, url, -1, wu, 2048)) return -1;
    URL_COMPONENTS u; memset(&u, 0, sizeof u); u.dwStructSize = sizeof u; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
    wchar_t extra[512] = L""; u.lpszExtraInfo = extra; u.dwExtraInfoLength = 512;
    if (!WinHttpCrackUrl(wu, 0, 0, &u)) return -1;
    wcsncat(path, extra, 2048 - wcslen(path) - 1);
    HINTERNET c = WinHttpConnect(s, host, u.nPort, 0); if (!c) return -1;
    HINTERNET r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    int rc = -1;
    if (r) {
        wchar_t hdr[128] = L""; if (range) swprintf(hdr, 128, L"Range: bytes=%hs\r\n", range);
        if (WinHttpSendRequest(r, range ? hdr : WINHTTP_NO_ADDITIONAL_HEADERS, range ? (DWORD)-1 : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
            DWORD st = 0, sl = sizeof st;
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &sl, WINHTTP_NO_HEADER_INDEX);
            if (st >= 400) rc = 22;
            else if (st == 200 || st == 206) {
                static __thread B *buf; if (!buf) buf = malloc(1 << 18);
                rc = buf ? 0 : -1;
                for (;;) { DWORD n = 0, w = 0; if (ST[5]) { rc = -1; break; }
                    if (!WinHttpReadData(r, buf, 1 << 18, &n)) { rc = -1; break; }
                    if (!n) break;
                    if (!WriteFile(out, buf, n, &w, NULL) || w != n) { rc = -1; break; }
                    add_bytes(n); }
            }
        }
        WinHttpCloseHandle(r);
    }
    WinHttpCloseHandle(c);
    return rc;
}
static HS http_session(void) {
    HINTERNET s = WinHttpOpen(L"Dalvik/2.1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (s) WinHttpSetTimeouts(s, 20000, 20000, 30000, 120000);
    return s;
}
static void http_close(HS s) { WinHttpCloseHandle(s); }
#else   /* Linux: the system's curl (else wget), its output straight into the open file; the bytes are counted from the
         * file's growth while it runs, and a stop asked by the launcher ends it */
static char g_dl_tool[512]; static int g_dl_kind = -1;   /* 1 curl, 2 wget, 0 neither */
static int find_in_path(const char *name, char *out, size_t n) {
    const char *pe = getenv("PATH"); char dirs[4096], *save = NULL;
    snprintf(dirs, sizeof dirs, "%s", pe && *pe ? pe : "/usr/local/bin:/usr/bin:/bin");
    for (char *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save)) { snprintf(out, n, "%s/%s", *d ? d : ".", name); if (access(out, X_OK) == 0) return 1; }
    return 0;
}
static HS http_session(void) {   /* finds the download tool (once, before any thread starts) */
    if (g_dl_kind < 0) {
        g_dl_kind = find_in_path("curl", g_dl_tool, sizeof g_dl_tool) ? 1 : find_in_path("wget", g_dl_tool, sizeof g_dl_tool) ? 2 : 0;
        if (g_dl_kind) fprintf(stderr, "[oldmap] downloads with %s\n", g_dl_tool);
        else { fprintf(stderr, "[oldmap] neither curl nor wget found\n"); sfail("install curl (needed for the downloads)", 0); }
    }
    return g_dl_kind > 0;
}
static void http_close(HS s) { (void)s; }
static int http_to(HS s, const char *url, const char *range, FH out) {
    (void)s; if (g_dl_kind <= 0) return -1;
    char *argv[32], rng[96]; int n = 0;
    if (g_dl_kind == 1) {
        static char *const A[] = { "curl", "-sS", "-L", "--fail", "--connect-timeout", "20", "--speed-limit", "1024", "--speed-time", "60", "-A", "Dalvik/2.1.0", "-o", "-" };
        for (unsigned i = 0; i < sizeof A / sizeof A[0]; i++) argv[n++] = A[i];
        if (range) { argv[n++] = "-r"; snprintf(rng, sizeof rng, "%s", range); argv[n++] = rng; }
    } else {
        static char *const A[] = { "wget", "-q", "-T", "60", "-t", "1", "-U", "Dalvik/2.1.0", "-O", "-" };
        for (unsigned i = 0; i < sizeof A / sizeof A[0]; i++) argv[n++] = A[i];
        if (range) { snprintf(rng, sizeof rng, "--header=Range: bytes=%s", range); argv[n++] = rng; }
    }
    argv[n++] = (char *)url; argv[n] = NULL;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, out, 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid; int rc = posix_spawn(&pid, g_dl_tool, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return -1;
    S64 seen = 0; int status = 0, stopped = 0;
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        S64 now = hsize(out); if (now > seen) { add_bytes(now - seen); seen = now; }
        if (w == pid) break;
        if (w < 0 && errno != EINTR) { status = -1; break; }
        if (ST[5] && !stopped) { kill(pid, SIGTERM); stopped = 1; }
        sleep_ms(100);
    }
    { S64 now = hsize(out); if (now > seen) add_bytes(now - seen); }
    if (stopped) return -1;
    int ex = status != -1 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (ex == 0) return 0;
    if ((g_dl_kind == 1 && ex == 22) || (g_dl_kind == 2 && ex == 8)) return 22;   /* the server answered with an error (404 ...) */
    return -1;
}
#endif
static int cut(const char *from, const char *to, S64 off, S64 len) {
    FH h = fopen_w(from, 1, 0); if (h == FH_BAD) return 0; Out o; if (!out_open(&o, to)) { f_close(h); out_close(&o); return 0; }
    B *b = malloc(1 << 20); S64 d = 0; int ok = b != 0;
    while (ok && d < len) { S64 k = len - d; if (k > (1 << 20)) k = 1 << 20; if (f_pread(h, b, (U)k, off + d) != (long)k) ok = 0; else { out_put(&o, b, (size_t)k); d += k; } }
    free(b); f_close(h); return out_close(&o) && ok;
}
static int step_get(HS *sp, const char *url, const char *path, S64 size, const char *sha, S64 off, S64 len, S64 whole) {
    char hex[41], tmp[600], rng[64]; int range = len >= 0;
    S64 want = range ? len : size;
    if (fsize(path) == want && (range || sha[0] == '-' || (fsha(path, hex) && !memcmp(hex, sha, 40)))) { add_bytes(want); return 1; }
    snprintf(tmp, sizeof tmp, "%s.part", path);
    if (range) snprintf(rng, sizeof rng, "%lld-%lld", off, off + len - 1);
    for (int tries = 0; tries < 3 && !ST[5]; tries++) {
        S64 st0 = ST[3];
        FH h = fopen_w(tmp, 0, 0); if (h == FH_BAD) { sfail("cannot write", tmp); return 0; }
        if (!*sp) *sp = http_session();
        if (!*sp) { f_close(h); sfail("no download session", 0); return 0; }
        int rc = http_to(*sp, url, range ? rng : NULL, h); f_close(h);
        S64 got = fsize(tmp);
        if (rc == 0 && got == want && (range || sha[0] == '-' || (fsha(tmp, hex) && !memcmp(hex, sha, 40)))) { f_unlink(path); f_rename(tmp, path); return 1; }
        if (range && rc == 0 && got == whole && fsha(tmp, hex) && !memcmp(hex, sha, 40)) { int ok = cut(tmp, path, off, len); f_unlink(tmp); if (ok) return 1; }
        set64(&ST[3], st0);
        if (rc == 22) break;
        sleep_ms(1000);
    }
    f_unlink(tmp); sfail("download failed", url); return 0;
}

/* ---- Oodle: the game's OodleLZ_Decompress(src, srclen, dst, dstlen, fuzzSafe 1, crc 0, verbose 0, decBufBase 0,
 * decBufSize 0, cb 0, cbData 0, decoderMemory, decoderMemorySize, threadPhase 3): 8 args in x0..x7, 6 on the stack */
static Ctx *g_c; static B *g_odmem;
static int oz(const B *src, long clen, B *dst, long dlen) {
    if (clen == dlen + 2 && (src[0] & 0x40)) { memcpy(dst, src + 2, (size_t)dlen); return 1; }
    if (clen == dlen) { memcpy(dst, src, (size_t)dlen); return 1; }
    if (!g_odmem) g_odmem = malloc(0x6d0d8 + 64);
    if (!g_odmem) return 0;
    Ctx *c = g_c; uint64_t sp0 = c->sp; c->sp = (sp0 - 0x100) & ~15ull;
    uint64_t *stk = (uint64_t *)HP(c->sp); stk[0] = 0; stk[1] = 0; stk[2] = 0; stk[3] = (uint64_t)(uintptr_t)g_odmem; stk[4] = 0x6d0d8; stk[5] = 3;
    c->x[0] = (uint64_t)(uintptr_t)src; c->x[1] = (uint64_t)clen; c->x[2] = (uint64_t)(uintptr_t)dst; c->x[3] = (uint64_t)dlen;
    c->x[4] = 1; c->x[5] = 0; c->x[6] = 0; c->x[7] = 0; c->x[30] = 0;
    rt_call(c, IMG(0x545d7c4));
    long r = (long)c->x[0]; c->sp = sp0;
    return r == dlen;
}
static int read_piece(const char *path, S64 off, S64 len, B *dst) {
    FH h = fopen_w(path, 1, 0); if (h == FH_BAD) { sfail("cannot read", path); return 0; }
    S64 d = 0; while (d < len) { S64 k = len - d; if (k > (1 << 30)) k = 1 << 30; long r = f_pread(h, dst + d, (U)k, off + d); if (r <= 0) break; d += r; }
    f_close(h); if (d != len) { sfail("short read", path); return 0; } return 1;
}
static int chunk_out(Out *o, B *c, S64 n) {
    if (n < 0x17 || c[0] != 0x1d || c[1] != 0xf0) { out_put(o, c, (size_t)n); return 1; }
    int nb = c[0x16], i; B *p = c + 0x17;
    for (i = 0; i < nb; i++, p += 21) {
        U comp = rd32(p + 1), dec = rd32(p + 5), off = rd32(p + 9);
        if ((S64)off + comp > n) { sfail("bad chunk", 0); return 0; }
        B *d = malloc((size_t)dec + 64); if (!d) { sfail("no memory", 0); return 0; }
        if (!oz(c + off, (long)comp, d, (long)dec)) { free(d); sfail("oodle failed in a chunk", 0); return 0; }
        out_put(o, d, dec); free(d);
    }
    return 1;
}
static int step_ff(const char *in, const char *outp) {
    FH h = fopen_w(in, 1, 0); if (h == FH_BAD) { sfail("cannot read", in); return 0; }
    B hd[0xe0 + 12]; if (f_pread(h, hd, sizeof hd, 0) != (long)sizeof hd || memcmp(hd, "IWffn100", 8)) { f_close(h); sfail("not a fastfile", in); return 0; }
    Q total = rd64(hd + 0x38); S64 pos = 0xe0 + 12; Out o; if (!out_open(&o, outp)) { f_close(h); out_close(&o); sfail("cannot write", outp); return 0; }
    B *cb = malloc(0x20000), *db = malloc(0x10000 + 64); int ok = cb && db;
    ST[4] = (S64)total;
    while (ok && (Q)o.tot < total && !ST[5]) {
        B bh[12]; if (f_pread(h, bh, 12, pos) != 12) { ok = 0; sfail("fastfile truncated", in); break; }
        U cs = rd32(bh), us = rd32(bh + 4); pos += 12;
        if (cs > 0x20000 || us > 0x10000 || !us) { ok = 0; sfail("bad fastfile block", in); break; }
        if (f_pread(h, cb, cs, pos) != (long)cs) { ok = 0; sfail("fastfile truncated", in); break; }
        if (!oz(cb, (long)cs, db, (long)us)) { ok = 0; sfail("oodle failed", in); break; }
        out_put(&o, db, us); pos += (cs + 3) & ~3U;
    }
    if (ST[5]) { ok = 0; sfail("stopped", 0); }
    f_close(h); free(cb); free(db);
    if (!out_close(&o)) { if (ok) sfail("write failed", outp); ok = 0; }
    return ok;
}
/* ---- recipe ops: 0 LIT n bytes, 1 COPY (zigzag delta from the last copy end, n), 2 FILL n byte */
typedef struct { FH h; B *buf; U p, n; } Rd;
static int rd_byte(Rd *r, B *v) { if (r->p == r->n) { long k = f_read(r->h, r->buf, 65536); if (k <= 0) return 0; r->n = (U)k; r->p = 0; } *v = r->buf[r->p++]; return 1; }
static int vget(Rd *r, Q *v) { Q x = 0; int sh = 0; B c; for (;;) { if (!rd_byte(r, &c)) return 0; x |= (Q)(c & 0x7f) << sh; sh += 7; if (!(c & 0x80)) break; if (sh > 63) return 0; } *v = x; return 1; }
static int step_apply(const char *ops, const char *outp, S64 size, const char *xhex, int ns, char **srcs) {
    FH sh[64]; S64 soff[65]; int i; soff[0] = 0;
    if (ns > 64) { sfail("too many sources", 0); return 0; }
    for (i = 0; i < ns; i++) { sh[i] = fopen_w(srcs[i], 1, 0); if (sh[i] == FH_BAD) { sfail("cannot read", srcs[i]); while (i--) f_close(sh[i]); return 0; } soff[i + 1] = soff[i] + hsize(sh[i]); }
    Rd r; r.h = fopen_w(ops, 1, 0); r.buf = malloc(65536); r.p = r.n = 0;
    Out o; int ok = 1;
    if (r.h == FH_BAD || !r.buf) { sfail("cannot open", ops); ok = 0; }
    if (ok && !out_open(&o, outp)) { sfail("cannot write", outp); ok = 0; out_close(&o); }
    int opened = ok;
    B *tb = malloc(1 << 20); Q prev = 0; ST[4] = size;
    while (ok && !ST[5]) {
        B t; if (!rd_byte(&r, &t)) break;
        Q a, n;
        if (t == 0) { if (!vget(&r, &n)) { ok = 0; break; }
            while (n) { if (r.p == r.n) { long k = f_read(r.h, r.buf, 65536); if (k <= 0) { ok = 0; break; } r.n = (U)k; r.p = 0; }
                U k = r.n - r.p; if (k > n) k = (U)n; out_put(&o, r.buf + r.p, k); r.p += k; n -= k; } }
        else if (t == 1) { if (!vget(&r, &a) || !vget(&r, &n)) { ok = 0; break; }
            S64 d = (S64)(a >> 1) ^ -(S64)(a & 1); Q sp = prev + (Q)d; prev = sp + n;
            int s = 0; while (s < ns - 1 && (Q)soff[s + 1] <= sp) s++;
            if (sp + n > (Q)soff[s + 1]) { ok = 0; sfail("copy outside its source", 0); break; }
            while (n) { U k = n > (1 << 20) ? (1 << 20) : (U)n; if (f_pread(sh[s], tb, k, (S64)(sp - (Q)soff[s])) != (long)k) { ok = 0; sfail("source read failed", srcs[s]); break; } out_put(&o, tb, k); sp += k; n -= k; } }
        else if (t == 2) { B v; if (!vget(&r, &n) || !rd_byte(&r, &v)) { ok = 0; break; }
            memset(tb, v, 1 << 16); while (n) { U k = n > (1 << 16) ? (1 << 16) : (U)n; out_put(&o, tb, k); n -= k; } }
        else { ok = 0; sfail("bad recipe op", ops); }
    }
    if (ST[5]) { ok = 0; sfail("stopped", 0); }
    if (!ok) sfail("recipe ops truncated", ops);
    if (r.h != FH_BAD) f_close(r.h);
    for (i = 0; i < ns; i++) f_close(sh[i]);
    free(r.buf); free(tb);
    if (opened) {
        Q h = xx_end(&o.x); S64 tot = o.tot;
        if (!out_close(&o) && ok) { ok = 0; sfail("write failed", outp); }
        if (ok && tot != size) { ok = 0; sfail("wrong size", outp); }
        if (ok) { char hx[17]; snprintf(hx, sizeof hx, "%016llx", (unsigned long long)h); if (memcmp(hx, xhex, 16)) { ok = 0; sfail("checksum mismatch", outp); } }
    }
    return ok;
}

/* ---- plan */
static char *tokn(char **pp) { char *t = *pp; while (*t == ' ' || *t == '\r') t++; if (!*t) { *pp = t; return 0; } char *s = t; while (*t && *t != ' ' && *t != '\r') t++; if (*t) *t++ = 0; *pp = t; return s; }
static int dl_line(HS *sp, char *l) {
    char *p = l, *op = tokn(&p);
    if (!op) return 1;
    if (op[0] == 'G') { char *u = tokn(&p), *pa = tokn(&p), *sz = tokn(&p), *sh = tokn(&p); if (!u || !pa || !sz || !sh) { sfail("bad plan line", op); return 0; } return step_get(sp, u, pa, num(sz), sh, 0, -1, 0); }
    char *u = tokn(&p), *pa = tokn(&p), *of = tokn(&p), *ln = tokn(&p), *wh = tokn(&p), *sh = tokn(&p);
    if (!u || !pa || !of || !ln || !wh || !sh) { sfail("bad plan line", op); return 0; }
    return step_get(sp, u, pa, 0, sh, num(of), num(ln), num(wh));
}
typedef struct { char **lines; int n, t, nt, fail; } DJ;
THRFN(dl_thread) {
    DJ *j = arg_; HS s = 0;
    for (int i = j->t; i < j->n; i += j->nt) { if (ST[5]) break; if (!dl_line(&s, j->lines[i])) { j->fail = 1; ST[5] = 1; break; } inc64(&ST[1]); }
    if (s) http_close(s);
    THR_RET;
}
static int run_plan(char *plan) {
    char *p = plan; int line = 0; HS s = 0;
    while (*p) {
        if ((p[0] == 'G' || p[0] == 'H') && p[1] == ' ') {   /* a run of >= 8 downloads: 4 threads */
            char *q = p; int n = 0; while ((q[0] == 'G' || q[0] == 'H') && q[1] == ' ') { n++; while (*q && *q != '\n') q++; if (!*q) break; q++; }
            if (n >= 8) {
                char **ls = malloc(sizeof(char *) * (size_t)n); DJ jb[4]; THR th[4]; int bad = 0;
                if (!ls) { sfail("no memory", 0); return 0; }
                q = p; for (int i = 0; i < n; i++) { ls[i] = q; while (*q && *q != '\n') q++; if (*q) *q++ = 0; }
                ST[3] = 0; ST[4] = 0;
#ifndef _WIN32
                if (!http_session()) { free(ls); return 0; }   /* find the download tool before the threads look for it */
#endif
                for (int i = 0; i < 4; i++) { jb[i].lines = ls; jb[i].n = n; jb[i].t = i; jb[i].nt = 4; jb[i].fail = 0; th[i] = thr_start(dl_thread, &jb[i]); if (!th[i]) dl_thread(&jb[i]); }
                for (int i = 0; i < 4; i++) { if (th[i]) thr_join(th[i]); if (jb[i].fail) bad = 1; }
                free(ls); line += n; ST[1] = line;
                if (bad || ST[5]) { sfail(ST[5] && !bad ? "stopped" : "download failed", 0); return 0; }
                p = q; continue;
            }
        }
        char *e = p; while (*e && *e != '\n') e++; int last = !*e; *e = 0; char *tp = p;
        char *op = tokn(&tp); ST[1] = ++line; ST[3] = 0; ST[4] = 0; int ok = 1;
        if (ST[5]) { sfail("stopped", 0); return 0; }
        if (!op) ok = 1;
        else if (op[0] == 'G') { char *u = tokn(&tp), *pa = tokn(&tp), *sz = tokn(&tp), *sh = tokn(&tp); ST[4] = num(sz); ok = u && pa && sz && sh && step_get(&s, u, pa, num(sz), sh, 0, -1, 0); if (!sh) sfail("bad plan line", op); }
        else if (op[0] == 'H') { char *u = tokn(&tp), *pa = tokn(&tp), *of = tokn(&tp), *ln = tokn(&tp), *wh = tokn(&tp), *sh = tokn(&tp); ST[4] = num(ln);
            ok = u && pa && of && ln && wh && sh && step_get(&s, u, pa, 0, sh, num(of), num(ln), num(wh)); if (!sh) sfail("bad plan line", op); }
        else if (op[0] == 'L') { char *pa = tokn(&tp), *sz = tokn(&tp), *sh = tokn(&tp); char hex[41];
            ok = pa && sh && fsize(pa) == num(sz) && (sh[0] == '-' || (fsha(pa, hex) && !memcmp(hex, sh, 40))); if (!ok) sfail("missing or changed", pa); }
        else if (op[0] == 'R') {
            char *out = tokn(&tp); S64 n = num(tokn(&tp)); Out o; B *b = malloc(1 << 20); ok = out && b && n >= 0 && out_open(&o, out);
            if (!ok) sfail("cannot write", out);
            for (S64 j = 0; ok && j < n; j++) { char *pp = tokn(&tp); S64 po = num(tokn(&tp)), pl = num(tokn(&tp)), d = 0;
                if (!pp || po < 0 || pl < 0) { ok = 0; sfail("bad plan line", op); break; }
                while (ok && d < pl) { S64 k = pl - d; if (k > (1 << 20)) k = 1 << 20; ok = read_piece(pp, po + d, k, b); if (ok) out_put(&o, b, (size_t)k); d += k; } }
            free(b);
            if (out && !out_close(&o) && ok) { ok = 0; sfail("write failed", out); }
        }
        else if (op[0] == 'K') {
            char *out = tokn(&tp); S64 n = num(tokn(&tp)); Out o; ok = out && n >= 0 && out_open(&o, out);
            if (!ok) sfail("cannot write", out);
            for (S64 i = 0; ok && i < n; i++) {
                S64 np = num(tokn(&tp)), tot = 0; char *pp[64]; S64 po[64], pl[64];
                if (np < 1 || np > 64) { ok = 0; sfail("bad plan line", op); break; }
                for (S64 j = 0; j < np; j++) { pp[j] = tokn(&tp); po[j] = num(tokn(&tp)); pl[j] = num(tokn(&tp)); if (!pp[j] || po[j] < 0 || pl[j] < 0) ok = 0; else tot += pl[j]; }
                if (!ok) { sfail("bad plan line", op); break; }
                B *c = malloc((size_t)tot + 64); if (!c) { ok = 0; sfail("no memory", 0); break; }
                S64 at = 0; for (S64 j = 0; ok && j < np; j++) { ok = read_piece(pp[j], po[j], pl[j], c + at); at += pl[j]; }
                if (ok) ok = chunk_out(&o, c, tot);
                free(c);
                if (ST[5]) { ok = 0; sfail("stopped", 0); }
            }
            if (out && !out_close(&o) && ok) { ok = 0; sfail("write failed", out); }
        }
        else if (op[0] == 'F') { char *a = tokn(&tp), *b = tokn(&tp); ok = a && b && step_ff(a, b); }
        else if (op[0] == 'A') { char *ops = tokn(&tp), *out = tokn(&tp), *sz = tokn(&tp), *xh = tokn(&tp); S64 n = num(tokn(&tp)); char *srcs[64];
            if (!ops || !out || !sz || !xh || n < 0 || n > 64) { ok = 0; sfail("bad plan line", op); }
            for (S64 i = 0; ok && i < n; i++) { srcs[i] = tokn(&tp); if (!srcs[i]) { ok = 0; sfail("bad plan line", op); } }
            if (ok) ok = step_apply(ops, out, num(sz), xh, (int)n, srcs); }
        else if (op[0] == 'M') { char *a = tokn(&tp), *b = tokn(&tp); if (b) f_unlink(b); ok = a && b && f_rename(a, b) == 0; if (!ok) sfail("rename failed", a); }
        else if (op[0] == 'X') { char *a = tokn(&tp); if (a) f_unlink(a); }
        else { ok = 0; sfail("unknown plan step", op); }
        if (!ok) { if (!ERR[0]) sfail("failed", op); if (s) http_close(s); return 0; }
        if (last) break; p = e + 1;
    }
    if (s) http_close(s);
    return 1;
}

/* ---- status file + stop flag */
static const char *g_status;
static void status_write(void) {
    char tmp[600], b[512]; snprintf(tmp, sizeof tmp, "%s.tmp", g_status);
    int n = snprintf(b, sizeof b, "%lld %lld %lld %lld %lld\n%s\n", ST[0], ST[1], ST[2], ST[3], ST[4], ERR);
    FH h = fopen_w(tmp, 0, 0); if (h == FH_BAD) return;
    f_write(h, b, (U)n); f_close(h); f_rename(tmp, g_status);
}
THRFN(status_thread) {
    (void)arg_; char stop[600]; snprintf(stop, sizeof stop, "%s.stop", g_status);
    while (ST[0] == 1) { status_write(); if (fsize(stop) >= 0) ST[5] = 1; sleep_ms(300); }
    THR_RET;
}

int rt_oldmap_tool(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: wzm --oldmap <plan> <status>\n"); return 2; }
    g_status = argv[3];
    { char stop[600]; snprintf(stop, sizeof stop, "%s.stop", g_status); f_unlink(stop); }
    FH h = fopen_w(argv[2], 1, 0); S64 n = h == FH_BAD ? -1 : hsize(h);
    char *plan = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (!plan || f_read(h, plan, (U)n) != (long)n) { if (h != FH_BAD) f_close(h); ST[0] = 3; sfail("cannot read the plan", argv[2]); status_write(); return 1; }
    f_close(h); plan[n] = 0;
    { S64 k = 0; for (char *q = plan; *q; q++) if (*q == '\n') k++; if (n && plan[n - 1] != '\n') k++; ST[2] = k; }
    extern uint64_t (*rt_resolve_data_import)(const char *); extern uint64_t rt_data_import(const char *);
    rt_resolve_data_import = rt_data_import;
    extern void rt_install_syscalls(void); rt_install_syscalls();
    static uint64_t ctors[8192]; size_t nctor = 0;
    rt_load_image("libgame.so", ctors, &nctor, 8192);
    g_c = rt_new_thread_ctx();
    ST[0] = 1; THR stt = thr_start(status_thread, NULL);
    fprintf(stderr, "[oldmap] building from %s (%lld steps)\n", argv[2], ST[2]); fflush(stderr);
    unsigned long t0 = tick_ms();
    int ok = run_plan(plan);
    ST[0] = ok ? 2 : 3;
    if (stt) thr_join(stt);
    status_write();
    fprintf(stderr, "[oldmap] %s after %lu s%s%s\n", ok ? "done" : "failed", (tick_ms() - t0) / 1000, ok ? "" : ": ", ok ? "" : ERR); fflush(stderr);
    free(plan);
    return ok ? 0 : 1;
}
#else
int rt_oldmap_tool(int argc, char **argv) { (void)argc; (void)argv; fprintf(stderr, "[oldmap] not in this build\n"); return 2; }
#endif
