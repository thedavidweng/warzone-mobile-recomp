/* console.c - live boot console.
 * The full log goes to a file (stderr is redirected to wzm_log.txt and is far too noisy to read live). This thread
 * follows that file and prints the lines that matter -- boot stages, content installer (CDNi) states, zone loads,
 * Lab mod state, input, warnings and crashes -- in colour to the console window the game was started from, and keeps
 * the window title up to date ("WZM | 52 s | CDNi 0x18 | zone mp_frontend_mgl | private 3.1 GB").
 * WZM_CONSOLE=0 off, =all shows everything except the very chatty file/JNI/curl traffic. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <signal.h>

static int con_all;
static HANDLE con;
static double t_start;
static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static char st_cdni[16] = "-", st_zone[64] = "-", st_menu[48] = "-";
const char *rt_boot_status(void) {           /* for the overlay: installer state, last zone, Lab menu */
    static char b[160]; if (!strcmp(st_cdni, "-")) return "";
    snprintf(b, sizeof b, "CDNi %s  %.40s  %.40s", st_cdni, st_zone, st_menu); return b;
}

static int starts(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
/* colour: 0 skip, else VT colour code */
static int classify(const char *l) {
    if (starts(l, "[cdni] state ")) { sscanf(l + 13, "%15s", st_cdni); return 36; }
    if (starts(l, "[zone] load ")) { sscanf(l + 12, "%63s", st_zone); return 32; }
    if (starts(l, "[lab] menu=")) { const char *e = strchr(l + 11, ';'); size_t n = e ? (size_t)(e - (l + 11)) : strlen(l + 11);
        if (n >= sizeof st_menu) n = sizeof st_menu - 1; memcpy(st_menu, l + 11, n); st_menu[n] = 0; return 33; }
    if (starts(l, "[lab] equipment-save")) return 0;
    if (starts(l, "[lab]")) return 33;
    if (strstr(l, "crash") || strstr(l, "CRASH") || strstr(l, "EXCEPTION") || strstr(l, "fatal") || strstr(l, "FATAL") ||
        starts(l, "[guest]") || starts(l, "[who]") || starts(l, "[thread]") || strstr(l, "stack protector") || strstr(l, "abort")) return 91;
    if (starts(l, "[boot] -> ") || starts(l, "[boot] <- ") || starts(l, "[boot] constructors")) return 0;
    if (starts(l, "[boot]")) return 97;
    if (starts(l, "[cdnsrv]")) return strstr(l, "404") ? 93 : 0;
    if (starts(l, "[cdncache]")) return strstr(l, "served from disk (") && !strstr(l, "/android/") ? 90 : strstr(l, "saving") || strstr(l, "off") ? 90 : 0;
    if (starts(l, "[net] OFFLINE") || starts(l, "[net] networking") || starts(l, "[net] offline CDN")) return 96;
    if (starts(l, "[touch] ") && (strstr(l, " finger ") || strstr(l, "left mouse")) && strstr(l, "handled")) return 95;
    if (starts(l, "[touch] left mouse") || starts(l, "[key] keyboard")) return 95;
    if (starts(l, "[key] down") || starts(l, "[key] up")) return 95;
    if (starts(l, "[window] ") && (strstr(l, "window open") || strstr(l, "closed"))) return 95;
    if (starts(l, "[vk] vkCreateDevice") || starts(l, "[gpu]") || starts(l, "[selfimage]") || starts(l, "[vk] scaled present") ||
        starts(l, "[vk] vkCreateSwapchainKHR") || starts(l, "[astc] GPU cannot") || starts(l, "[pcache]")) return 94;
    if (starts(l, "[io] out of file") || starts(l, "[io]   ") || starts(l, "[astc] staging") || starts(l, "[astc] could not")) return 91;
    if (con_all) {
        if (starts(l, "[io]") || starts(l, "[pio]") || starts(l, "[jni]") || starts(l, "[curl") || starts(l, "[prop]") || starts(l, "[ff]") ||
            l[0] == '*' || l[0] == '<' || l[0] == '>' || starts(l, "[profile]") || starts(l, "[threads]") || starts(l, "[rt]   ")) return 0;
        return 37;
    }
    return 0;
}
static void con_write(const char *s, size_t n) { if (con != INVALID_HANDLE_VALUE && con) { DWORD w; WriteFile(con, s, (DWORD)n, &w, NULL); } }
/* Log pump: stderr (fd 2) is a pipe; this thread copies it to the real log file in large writes and feeds the
 * console filter. Writing a line costs the game thread only a pipe write instead of a file write (with the
 * antivirus filter in the path that was ~10-20 ms per JNI log line on the main thread). */
static HANDLE pipe_r, log_file; static volatile LONG pump_busy;
static void handle_line(char *line, double t_now) {
    int col = classify(line);
    if (col && con && con != INVALID_HANDLE_VALUE) {
        char out[4200];
        int n = snprintf(out, sizeof out, "\x1b[90m%6.1f\x1b[0m \x1b[%dm%.3900s\x1b[0m\r\n", t_now - t_start, col, line);
        if (n > 0) con_write(out, (size_t)(n < (int)sizeof out ? n : (int)sizeof out - 1));
    }
}
static DWORD WINAPI console_thread(LPVOID arg) {
    (void)arg;
    static char buf[1 << 16], line[4096]; size_t ll = 0; double next_title = 0;
    double acc_fps = 0, acc_avg = 0, acc_max = 0; int acc_n = 0; long tick = 0;
    for (;;) {
        DWORD got = 0, avail = 0;
        if (!PeekNamedPipe(pipe_r, NULL, 0, NULL, &avail, NULL)) break;
        if (avail) {
            InterlockedExchange(&pump_busy, 1);
            if (!ReadFile(pipe_r, buf, avail < sizeof buf ? avail : sizeof buf, &got, NULL)) { InterlockedExchange(&pump_busy, 0); break; }
            DWORD w; WriteFile(log_file, buf, got, &w, NULL);
            InterlockedExchange(&pump_busy, 0);
            if (con && con != INVALID_HANDLE_VALUE) {
                double now = mono_s();
                for (DWORD i = 0; i < got; i++) {
                    char ch = buf[i];
                    if (ch == '\n' || ll == sizeof line - 1) { line[ll] = 0; if (ll && line[ll - 1] == '\r') line[--ll] = 0; handle_line(line, now); ll = 0; }
                    else line[ll++] = ch;
                }
            }
        }
        double now = mono_s();
        if (con && con != INVALID_HANDLE_VALUE && now >= next_title) {
            next_title = now + 1.0;
            extern void rt_vk_frame_stats(int, double *, double *, double *, long long *);
            double fps, avg, mx; long long tot; rt_vk_frame_stats(0, &fps, &avg, &mx, &tot);
            acc_fps += fps; if (mx > acc_max) acc_max = mx; acc_avg += avg; acc_n++;
            char title[256]; snprintf(title, sizeof title, "WZM | %.0f s | %.0f fps | CDNi %s | zone %s | %s", now - t_start, fps, st_cdni, st_zone, st_menu);
            SetConsoleTitleA(title);
            if (++tick % 5 == 0 && tot) {
                extern void rt_mem_line(char *, size_t); extern void rt_astc_report(char *, size_t);
                extern int rt_thread_info(int, int *, const char **);
                char mem[200], astc[256]; rt_mem_line(mem, sizeof mem); rt_astc_report(astc, sizeof astc);
                int nth = 0; for (int i = 0; i < 1100; i++) { int t; if (rt_thread_info(i, &t, NULL)) nth++; }
                extern double rt_cpu_percent(int, int *); int ncores; double cpu = rt_cpu_percent(0, &ncores);
                extern void rt_pcache_report(char *, size_t); char pc[200]; rt_pcache_report(pc, sizeof pc);
                char out[1400];
                int n = snprintf(out, sizeof out, "\x1b[90m%6.1f\x1b[0m \x1b[35m[perf] %.1f fps (frame %.1f ms avg, %.0f ms worst) | %lld frames | CPU %.0f%% (%d cores = %d00%%) | %d threads%s\x1b[0m\r\n"
                                 "\x1b[90m%6.1f\x1b[0m \x1b[35m[perf] textures: %s | %s\x1b[0m\r\n",
                                 now - t_start, acc_fps / acc_n, acc_avg / acc_n, acc_max, tot, cpu, ncores, ncores, nth, mem, now - t_start, astc, pc);
                if (n > 0) con_write(out, (size_t)(n < (int)sizeof out ? n : (int)sizeof out - 1));
                acc_fps = acc_avg = acc_max = 0; acc_n = 0;
            }
        }
        if (!avail) Sleep(20);
    }
    return 0;
}
/* wait until everything written to stderr so far is in the log file (crash / exit paths) */
void rt_log_flush(void) {
    if (!pipe_r) return;
    fflush(stderr);
    for (int i = 0; i < 100; i++) { DWORD avail = 0; if (!PeekNamedPipe(pipe_r, NULL, 0, NULL, &avail, NULL)) return; if (!avail && !pump_busy) break; Sleep(10); }
    if (log_file) FlushFileBuffers(log_file);
}
static void on_abort(int sig) { (void)sig; rt_log_flush(); }
void rt_console_start(void) {
    const char *e = getenv("WZM_CONSOLE");
    int con_on = !(e && !strcmp(e, "0"));
    con_all = e && !strcmp(e, "all");
    t_start = mono_s();
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (err == INVALID_HANDLE_VALUE || !err || GetFileType(err) != FILE_TYPE_DISK) return;   /* stderr is the console itself */
    con = INVALID_HANDLE_VALUE;
    if (con_on) {
        con = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (con == INVALID_HANDLE_VALUE && AllocConsole())
            con = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (con != INVALID_HANDLE_VALUE) {
            DWORD mode = 0; if (GetConsoleMode(con, &mode)) SetConsoleMode(con, mode | 0x0004 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
            static const char hello[] = "\x1b[97mWZM live log\x1b[0m (important lines only; full log in wzm_log.txt; WZM_CONSOLE=all for more)\r\n";
            con_write(hello, sizeof hello - 1);
        }
    }
    /* stderr -> pipe -> pump thread -> log file */
    HANDLE w = NULL;
    if (!CreatePipe(&pipe_r, &w, NULL, 8 << 20)) { pipe_r = NULL; return; }
    int fd = _open_osfhandle((intptr_t)w, _O_WRONLY | _O_BINARY);
    if (fd < 0) { CloseHandle(pipe_r); CloseHandle(w); pipe_r = NULL; return; }
    fflush(stderr);
    /* keep our own handle to the log file: _dup2 below closes fd 2 and with it the original stderr handle */
    if (!DuplicateHandle(GetCurrentProcess(), err, GetCurrentProcess(), &log_file, 0, FALSE, DUPLICATE_SAME_ACCESS)) { CloseHandle(pipe_r); CloseHandle(w); pipe_r = NULL; return; }
    if (_dup2(fd, 2) != 0) { CloseHandle(log_file); log_file = NULL; pipe_r = NULL; return; }
    SetStdHandle(STD_ERROR_HANDLE, w);
    setvbuf(stderr, NULL, _IONBF, 0);
    signal(SIGABRT, on_abort);
    CreateThread(NULL, 0, console_thread, NULL, 0, NULL);
    fprintf(stderr, "[console] log pump active%s\n", con != INVALID_HANDLE_VALUE ? " (live log window on)" : "");
}
#else
void rt_console_start(void) {}
void rt_log_flush(void) {}
const char *rt_boot_status(void) { return ""; }
#endif
