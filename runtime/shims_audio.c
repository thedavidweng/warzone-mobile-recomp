/* shims_audio.c - the game's sound output: AAudio (callback streams) on Windows WASAPI.
 *
 * The game opens AAudio output streams with a data callback and never writes itself. Each stream gets a host thread
 * that owns a shared-mode, event-driven WASAPI client in exactly the stream's format (sample rate, channels, float or
 * 16-bit; Windows converts to the device's mix format) and calls the game's callback whenever the device wants more.
 * Input streams (microphone) report "unavailable". A stream outlives its device: when the default output changes (headphones
 * plugged in) or goes away, the thread moves to the new one. While there is none the callback runs on by the clock and the
 * sound is dropped. The game itself is not told: it tried once to open a new stream, and without a device at that moment (a
 * Bluetooth headset that comes back a second later) it stayed silent until its next start.
 * Settings: [audio] enabled (1), latency_ms (WASAPI buffer, 30), volume (0-100, 100).
 * Linux: the same with SDL2 audio (PipeWire / PulseAudio / ALSA through SDL). */
#include "rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stddef.h>
#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#endif

#define A(i) (c->x[i])
#define P(i) ((void *)(uintptr_t)c->x[i])
#define RET(v) (c->x[0] = (uint64_t)(int64_t)(v))

#define AAUDIO_OK 0
#define AAUDIO_ERROR_DISCONNECTED (-899)
#define AAUDIO_ERROR_ILLEGAL_ARGUMENT (-898)
#define AAUDIO_ERROR_INVALID_STATE (-895)
#define AAUDIO_ERROR_UNAVAILABLE (-889)
#define AAUDIO_ERROR_TIMEOUT (-885)
enum { ST_UNINIT = 0, ST_OPEN = 2, ST_STARTING = 3, ST_STARTED = 4, ST_STOPPING = 9, ST_STOPPED = 10, ST_CLOSING = 11, ST_CLOSED = 12, ST_DISCONNECTED = 13 };
#define FMT_I16 1
#define FMT_FLOAT 2

extern const char *rt_setting(const char *sec, const char *key, const char *def);
Ctx *rt_new_thread_ctx(void);
void rt_release_thread_ctx(Ctx *c);

typedef struct {
    int32_t dir, rate, ch, fmt, perf, frames_per_cb, sharing;
    uint64_t data_cb, data_ud, err_cb, err_ud;
} Builder;

static int64_t mono_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec; }

void imp_AAudio_createStreamBuilder(Ctx *c) {
    Builder *b = calloc(1, sizeof *b); b->perf = 10; /* AAUDIO_PERFORMANCE_MODE_NONE */
    st64(A(0), (uint64_t)(uintptr_t)b); RET(AAUDIO_OK);
}
void imp_AAudioStreamBuilder_delete(Ctx *c) { free(P(0)); RET(AAUDIO_OK); }
#define BSET(n, f) void imp_AAudioStreamBuilder_##n(Ctx *c) { if (P(0)) ((Builder *)P(0))->f = (int32_t)A(1); }
BSET(setDirection, dir) BSET(setSampleRate, rate) BSET(setChannelCount, ch) BSET(setFormat, fmt) BSET(setPerformanceMode, perf)
BSET(setFramesPerDataCallback, frames_per_cb) BSET(setSharingMode, sharing)
void imp_AAudioStreamBuilder_setDataCallback(Ctx *c) { Builder *b = P(0); if (b) { b->data_cb = A(1); b->data_ud = A(2); } }
void imp_AAudioStreamBuilder_setErrorCallback(Ctx *c) { Builder *b = P(0); if (b) { b->err_cb = A(1); b->err_ud = A(2); } }
#define BNOP(n) void imp_AAudioStreamBuilder_##n(Ctx *c) { (void)c; }
BNOP(setAllowedCapturePolicy) BNOP(setContentType) BNOP(setInputPreset) BNOP(setSessionId) BNOP(setUsage)

#ifdef _WIN32
DEFINE_GUID(WZ_CLSID_MMDeviceEnumerator, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);
DEFINE_GUID(WZ_IID_IMMDeviceEnumerator, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
DEFINE_GUID(WZ_IID_IAudioClient, 0x1CB9AD4C, 0xDBFA, 0x4c32, 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2);
DEFINE_GUID(WZ_IID_IAudioRenderClient, 0xF294ACFC, 0x3146, 0x4483, 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2);
DEFINE_GUID(WZ_IID_IMMNotificationClient, 0x7991EEC9, 0x7E89, 0x4D85, 0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0);
DEFINE_GUID(WZ_KSDATAFORMAT_SUBTYPE_PCM, 0x00000001, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
DEFINE_GUID(WZ_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

#define SMAGIC 0x4d41455254534141ull
typedef struct {
    uint64_t magic;
    Builder b;
    int32_t rate, ch, fmt, frame_bytes, burst, buf_frames, buf_size;
    volatile LONG state, want;          /* want: 1 run, 0 stop, -1 quit */
    volatile LONG64 written, played_pos, played_ns, xruns;
    HANDLE thread, wake, ready; DWORD tid; HRESULT init_hr;
    volatile float volume;
    IMMNotificationClient note; volatile LONG moved;   /* the default output may have changed */
} Stream;

/* Windows tells us when the default output changes */
#define NOTE_STREAM(p) ((Stream *)((char *)(p) - offsetof(Stream, note)))
static HRESULT STDMETHODCALLTYPE nt_query(IMMNotificationClient *t, REFIID iid, void **o) {
    if (!o) return E_POINTER;
    static const GUID unk = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };   /* IID_IUnknown */
    if (!memcmp(iid, &unk, sizeof unk) || !memcmp(iid, &WZ_IID_IMMNotificationClient, sizeof unk)) { *o = t; return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE nt_ref(IMMNotificationClient *t) { (void)t; return 1; }   /* lives in the stream, taken off the list before the stream's thread ends */
static HRESULT STDMETHODCALLTYPE nt_state(IMMNotificationClient *t, LPCWSTR id, DWORD st) { (void)t; (void)id; (void)st; return S_OK; }
static HRESULT STDMETHODCALLTYPE nt_device(IMMNotificationClient *t, LPCWSTR id) { (void)t; (void)id; return S_OK; }
static HRESULT STDMETHODCALLTYPE nt_default(IMMNotificationClient *t, EDataFlow flow, ERole role, LPCWSTR id) {
    (void)id; if (flow == eRender && role == eConsole) { Stream *s = NOTE_STREAM(t); InterlockedExchange(&s->moved, 1); SetEvent(s->wake); }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE nt_prop(IMMNotificationClient *t, LPCWSTR id, const PROPERTYKEY key) { (void)t; (void)id; (void)key; return S_OK; }
static IMMNotificationClientVtbl nt_vtbl = { nt_query, nt_ref, nt_ref, nt_state, nt_device, nt_device, nt_default, nt_prop };

typedef struct { IMMDevice *dev; IAudioClient *ac; IAudioRenderClient *rc; UINT32 frames; LPWSTR id; } Out;
static void out_close(Out *o) {
    if (o->rc) IAudioRenderClient_Release(o->rc); if (o->ac) IAudioClient_Release(o->ac); if (o->dev) IMMDevice_Release(o->dev);
    if (o->id) CoTaskMemFree(o->id); memset(o, 0, sizeof *o);
}
static HRESULT out_open(Stream *s, IMMDeviceEnumerator *en, HANDLE ev, int lat_ms, Out *o) {   /* the default output in the stream's format */
    memset(o, 0, sizeof *o);
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &o->dev);
    if (SUCCEEDED(hr)) IMMDevice_GetId(o->dev, &o->id);
    if (SUCCEEDED(hr)) hr = IMMDevice_Activate(o->dev, &WZ_IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&o->ac);
    WAVEFORMATEXTENSIBLE wf; memset(&wf, 0, sizeof wf);
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE; wf.Format.nChannels = (WORD)s->ch; wf.Format.nSamplesPerSec = (DWORD)s->rate;
    wf.Format.wBitsPerSample = s->fmt == FMT_FLOAT ? 32 : 16; wf.Format.nBlockAlign = (WORD)s->frame_bytes;
    wf.Format.nAvgBytesPerSec = (DWORD)(s->rate * s->frame_bytes); wf.Format.cbSize = sizeof wf - sizeof wf.Format;
    wf.Samples.wValidBitsPerSample = wf.Format.wBitsPerSample;
    static const DWORD masks[9] = { 0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3f, 0x13f, 0x63f };
    wf.dwChannelMask = s->ch >= 1 && s->ch <= 8 ? masks[s->ch] : 0;
    wf.SubFormat = s->fmt == FMT_FLOAT ? WZ_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : WZ_KSDATAFORMAT_SUBTYPE_PCM;
    if (SUCCEEDED(hr)) hr = IAudioClient_Initialize(o->ac, AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
            (REFERENCE_TIME)lat_ms * 10000, 0, (WAVEFORMATEX *)&wf, NULL);
    if (SUCCEEDED(hr)) hr = IAudioClient_SetEventHandle(o->ac, ev);
    if (SUCCEEDED(hr)) hr = IAudioClient_GetBufferSize(o->ac, &o->frames);
    if (SUCCEEDED(hr)) hr = IAudioClient_GetService(o->ac, &WZ_IID_IAudioRenderClient, (void **)&o->rc);
    if (SUCCEEDED(hr) && !o->frames) hr = E_FAIL;
    if (FAILED(hr)) out_close(o);
    return hr;
}
static int out_moved(IMMDeviceEnumerator *en, Out *o) {   /* is another device the default now? */
    IMMDevice *d = NULL; LPWSTR id = NULL; int r = 0;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &d)) && d) {
        if (SUCCEEDED(IMMDevice_GetId(d, &id)) && id) { r = !o->id || wcscmp(id, o->id) != 0; CoTaskMemFree(id); }
        IMMDevice_Release(d); }
    return r;
}
static DWORD WINAPI stream_thread(LPVOID arg) {
    Stream *s = arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = NULL; Out o; memset(&o, 0, sizeof o);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    int lat_ms = atoi(rt_setting("audio", "latency_ms", "30")); if (lat_ms < 5) lat_ms = 5; if (lat_ms > 500) lat_ms = 500;
    HRESULT hr = CoCreateInstance(&WZ_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &WZ_IID_IMMDeviceEnumerator, (void **)&en);
    s->init_hr = hr;
    if (FAILED(hr)) {
        fprintf(stderr, "[audio] WASAPI output failed (hr %#lx): %d Hz, %d channels, %s\n", (unsigned long)hr, s->rate, s->ch, s->fmt == FMT_FLOAT ? "float" : "16-bit");
        SetEvent(s->ready); CloseHandle(ev); CoUninitialize(); return 1;
    }
    hr = out_open(s, en, ev, lat_ms, &o);
    int have = SUCCEEDED(hr), told = 0;   /* have: there is a device; told: its loss is in the log */
    REFERENCE_TIME per = 0, mper = 0; if (have) IAudioClient_GetDevicePeriod(o.ac, &per, &mper);
    s->buf_frames = have ? (int32_t)o.frames : s->rate * lat_ms / 1000; if (s->buf_frames < 64) s->buf_frames = 64;
    s->buf_size = s->buf_frames;
    s->burst = per > 0 ? (int32_t)((per * s->rate + 5000000) / 10000000) : s->rate / 100;
    if (s->burst < 32) s->burst = 32; if (s->burst > s->buf_frames) s->burst = s->buf_frames;
    if (!have) { told = 1; fprintf(stderr, "[audio] no sound output yet (hr %#lx): %d Hz, %d channels, %s, waiting for a device\n", (unsigned long)hr, s->rate, s->ch, s->fmt == FMT_FLOAT ? "float" : "16-bit"); }
    s->note.lpVtbl = &nt_vtbl; int noted = SUCCEEDED(IMMDeviceEnumerator_RegisterEndpointNotificationCallback(en, &s->note));
    SetEvent(s->ready);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    Ctx *c = rt_new_thread_ctx();
    int32_t most = s->b.frames_per_cb > s->buf_frames ? s->b.frames_per_cb : s->buf_frames;
    uint8_t *tmp = calloc((size_t)most + 4096, (size_t)s->frame_bytes);
    int running = 0, started = 0, ncb = 0; int64_t next_try = mono_ns() + 1000000000, t0 = mono_ns(), dropped = 0;
    #define LOST(wait_ns) do { out_close(&o); have = started = 0; t0 = mono_ns(); dropped = 0; next_try = t0 + (wait_ns); } while (0)
    for (;;) {
        LONG want = s->want;
        if (want < 0) break;
        if (InterlockedExchange(&s->moved, 0)) { if (!have) next_try = 0; else if (out_moved(en, &o)) { if (started) IAudioClient_Stop(o.ac); LOST(0); } }
        if (!have && running && mono_ns() >= next_try) {
            hr = out_open(s, en, ev, lat_ms, &o);
            if (SUCCEEDED(hr)) { have = 1; told = 0; fprintf(stderr, "[audio] the sound goes to the new output device\n"); fflush(stderr); }
            else { next_try = mono_ns() + 1000000000; if (!told) { told = 1; fprintf(stderr, "[audio] output device lost (hr %#lx): waiting for one\n", (unsigned long)hr); fflush(stderr); } }
        }
        if (want == 1 && !running) { running = 1; t0 = mono_ns(); dropped = 0; InterlockedExchange(&s->state, ST_STARTED); }
        else if (want == 0 && running) {
            if (started) { IAudioClient_Stop(o.ac); IAudioClient_Reset(o.ac); started = 0; }
            running = 0; InterlockedExchange(&s->state, ST_STOPPED);
        } else if (want == 0) InterlockedCompareExchange(&s->state, ST_STOPPED, ST_STOPPING);   /* stopped before it ran: it said "stopping" for ever */
        if (running && have && !started) { if (SUCCEEDED(IAudioClient_Start(o.ac))) started = 1; else LOST(1000000000); }
        HANDLE hs[2] = { ev, s->wake };
        WaitForMultipleObjects(2, hs, FALSE, !running ? INFINITE : have ? 200 : 10);
        if (!running || s->want != 1) continue;
        int32_t room; UINT32 pad = 0;
        int32_t n = s->b.frames_per_cb > 0 ? s->b.frames_per_cb : s->burst, top = have ? (int32_t)o.frames : s->buf_frames;
        if (n > top) n = top;
        if (have) {
            hr = IAudioClient_GetCurrentPadding(o.ac, &pad);
            if (FAILED(hr)) { LOST(0); continue; }   /* unplugged, or its format was changed */
            if (pad == 0 && ncb > 0) InterlockedIncrement64(&s->xruns);
            room = (int32_t)o.frames - (int32_t)pad;
        } else {   /* no device: as many frames as time went by */
            int64_t due = (mono_ns() - t0) / 1000 * s->rate / 1000000 - dropped;
            int64_t most = n > s->rate / 5 ? n : s->rate / 5; if (due > most) { dropped += due - most; due = most; }
            room = (int32_t)due;
        }
        /* timestamp: frames that reached the device ~ written - queued */
        InterlockedExchange64(&s->played_pos, s->written - pad); InterlockedExchange64(&s->played_ns, mono_ns());
        int stop_cb = 0;
        while (room >= n && !stop_cb) {
            int32_t r = 0;
            if (s->b.data_cb) {
                c->x[0] = (uint64_t)(uintptr_t)s; c->x[1] = s->b.data_ud; c->x[2] = (uint64_t)(uintptr_t)tmp; c->x[3] = (uint64_t)n; c->x[30] = 0;
                rt_call(c, s->b.data_cb); r = (int32_t)c->x[0];
                if (!ncb++) { fprintf(stderr, "[audio] first sound callback: %d frames\n", n); fflush(stderr); }
            } else memset(tmp, 0, (size_t)n * s->frame_bytes);
            float vol = s->volume;
            if (vol < 0.999f) {
                if (s->fmt == FMT_FLOAT) { float *f = (float *)tmp; for (int i = 0; i < n * s->ch; i++) f[i] *= vol; }
                else { int16_t *q = (int16_t *)tmp; for (int i = 0; i < n * s->ch; i++) q[i] = (int16_t)(q[i] * vol); }
            }
            if (have) {
                BYTE *dst = NULL; hr = IAudioRenderClient_GetBuffer(o.rc, (UINT32)n, &dst);
                if (SUCCEEDED(hr)) { memcpy(dst, tmp, (size_t)n * s->frame_bytes); IAudioRenderClient_ReleaseBuffer(o.rc, (UINT32)n, 0); }
                else if (hr == AUDCLNT_E_DEVICE_INVALIDATED) { LOST(0); room = 0; }
                else room = 0;
            } else dropped += n;
            InterlockedExchangeAdd64(&s->written, n); room -= n;
            if (r == 1) stop_cb = 1;          /* AAUDIO_CALLBACK_RESULT_STOP */
        }
        if (stop_cb) { if (started) IAudioClient_Stop(o.ac); started = running = 0; InterlockedExchange(&s->want, 0); InterlockedExchange(&s->state, ST_STOPPED); }
    }
    #undef LOST
    if (started) IAudioClient_Stop(o.ac);
    if (noted) IMMDeviceEnumerator_UnregisterEndpointNotificationCallback(en, &s->note);
    free(tmp);
    rt_release_thread_ctx(c);
    out_close(&o); IMMDeviceEnumerator_Release(en);
    CloseHandle(ev); CoUninitialize();
    return 0;
}

static Stream *S(Ctx *c) { Stream *s = P(0); return s && s->magic == SMAGIC ? s : NULL; }

/* the stream's thread gets ms to end. A sound driver that hangs (a device that goes away) can hold it longer: then its memory stays, it was freed
 * while the thread still used it */
static void stream_free(Stream *s, DWORD ms) {
    s->magic = 0;
    if (WaitForSingleObject(s->thread, ms) != WAIT_OBJECT_0) { CloseHandle(s->thread); fprintf(stderr, "[audio] the sound thread did not end in time: left alone\n"); fflush(stderr); return; }
    CloseHandle(s->thread); CloseHandle(s->wake); CloseHandle(s->ready); free(s);
}
void imp_AAudioStreamBuilder_openStream(Ctx *c) {
    Builder *b = P(0); if (A(1)) st64(A(1), 0);
    static int enabled = -1; if (enabled < 0) enabled = atoi(rt_setting("audio", "enabled", "1"));
    if (!b) { RET(AAUDIO_ERROR_ILLEGAL_ARGUMENT); return; }
    if (b->dir == 1 || !enabled) {   /* AAUDIO_DIRECTION_INPUT: no microphone offline */
        fprintf(stderr, "[audio] %s stream requested: unavailable\n", b->dir == 1 ? "input (microphone)" : "output (sound off in settings)");
        RET(AAUDIO_ERROR_UNAVAILABLE); return; }
    Stream *s = calloc(1, sizeof *s); s->magic = SMAGIC; s->b = *b;
    s->rate = b->rate > 0 ? b->rate : 48000; s->ch = b->ch > 0 ? b->ch : 2; s->fmt = b->fmt == FMT_I16 ? FMT_I16 : FMT_FLOAT;
    if (s->ch > 8) s->ch = 8;
    s->frame_bytes = s->ch * (s->fmt == FMT_FLOAT ? 4 : 2);
    { int v = atoi(rt_setting("audio", "volume", "100")); if (v < 0) v = 0; if (v > 100) v = 100; s->volume = v / 100.0f; }
    s->wake = CreateEventA(NULL, FALSE, FALSE, NULL); s->ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    s->thread = CreateThread(NULL, 1 << 20, stream_thread, s, 0, &s->tid);
    if (!s->thread) { RET(AAUDIO_ERROR_UNAVAILABLE); free(s); return; }
    WaitForSingleObject(s->ready, 5000);
    if (FAILED(s->init_hr) || !s->buf_frames) {
        InterlockedExchange(&s->want, -1); stream_free(s, 2000);
        RET(AAUDIO_ERROR_UNAVAILABLE); return; }
    s->state = ST_OPEN;
    fprintf(stderr, "[audio] output stream open: %d Hz, %d channels, %s, %d frames per callback, buffer %d frames (WASAPI shared)\n",
            s->rate, s->ch, s->fmt == FMT_FLOAT ? "float" : "16-bit", s->b.frames_per_cb > 0 ? s->b.frames_per_cb : s->burst, s->buf_frames);
    fflush(stderr);
    st64(A(1), (uint64_t)(uintptr_t)s); RET(AAUDIO_OK);
}
void imp_AAudioStream_requestStart(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (s->state == ST_DISCONNECTED) { RET(AAUDIO_ERROR_DISCONNECTED); return; }
    InterlockedExchange(&s->state, ST_STARTING); InterlockedExchange(&s->want, 1); SetEvent(s->wake);
    for (int i = 0; i < 200 && s->state == ST_STARTING; i++) Sleep(1);
    RET(AAUDIO_OK);
}
void imp_AAudioStream_requestStop(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (s->state == ST_STARTED || s->state == ST_STARTING) { InterlockedExchange(&s->state, ST_STOPPING); InterlockedExchange(&s->want, 0); SetEvent(s->wake); }
    if (GetCurrentThreadId() != s->tid) for (int i = 0; i < 200 && s->state == ST_STOPPING; i++) Sleep(1);
    RET(AAUDIO_OK);
}
void imp_AAudioStream_close(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    InterlockedExchange(&s->state, ST_CLOSING); InterlockedExchange(&s->want, -1); SetEvent(s->wake);
    if (GetCurrentThreadId() != s->tid) stream_free(s, 3000);
    else s->magic = 0;   /* closed from its own callback: the thread ends by itself; the small block stays allocated */
    RET(AAUDIO_OK);
}
void imp_AAudioStream_getState(Ctx *c) { Stream *s = S(c); RET(s ? s->state : ST_CLOSED); }
void imp_AAudioStream_getSampleRate(Ctx *c) { Stream *s = S(c); RET(s ? s->rate : 48000); }
void imp_AAudioStream_getChannelCount(Ctx *c) { Stream *s = S(c); RET(s ? s->ch : 2); }
void imp_AAudioStream_getFormat(Ctx *c) { Stream *s = S(c); RET(s ? s->fmt : FMT_FLOAT); }
void imp_AAudioStream_getFramesPerBurst(Ctx *c) { Stream *s = S(c); RET(s ? s->burst : 480); }
void imp_AAudioStream_getBufferSizeInFrames(Ctx *c) { Stream *s = S(c); RET(s ? s->buf_size : 0); }
void imp_AAudioStream_getBufferCapacityInFrames(Ctx *c) { Stream *s = S(c); RET(s ? s->buf_frames : 0); }
void imp_AAudioStream_setBufferSizeInFrames(Ctx *c) {   /* the WASAPI buffer is fixed at open: report what it is */
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    int32_t want = (int32_t)A(1); if (want > 0 && want <= s->buf_frames) s->buf_size = want; RET(s->buf_size);
}
void imp_AAudioStream_getFramesWritten(Ctx *c) { Stream *s = S(c); RET(s ? s->written : 0); }
void imp_AAudioStream_getXRunCount(Ctx *c) { Stream *s = S(c); RET(s ? (int32_t)s->xruns : 0); }
void imp_AAudioStream_getDeviceId(Ctx *c) { RET(S(c) ? 1 : 0); }
void imp_AAudioStream_getSessionId(Ctx *c) { (void)c; RET(-1); }
void imp_AAudioStream_getPerformanceMode(Ctx *c) { Stream *s = S(c); RET(s ? s->b.perf : 10); }
void imp_AAudioStream_getSharingMode(Ctx *c) { (void)c; RET(0); /* AAUDIO_SHARING_MODE_EXCLUSIVE */ }
void imp_AAudioStream_getTimestamp(Ctx *c) {   /* (stream, clockid, int64 *framePosition, int64 *timeNanoseconds) */
    Stream *s = S(c); if (!s || s->state != ST_STARTED || !s->played_ns) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (A(2)) st64(A(2), (uint64_t)s->played_pos); if (A(3)) st64(A(3), (uint64_t)s->played_ns); RET(AAUDIO_OK);
}
void imp_AAudioStream_waitForStateChange(Ctx *c) {   /* (stream, inputState, *nextState, timeoutNanos) */
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    int32_t in = (int32_t)A(1); int64_t to = (int64_t)A(3), t0 = mono_ns();
    while (s->state == in && mono_ns() - t0 < to) Sleep(1);
    if (A(2)) st32(A(2), (uint32_t)s->state);
    RET(s->state == in ? AAUDIO_ERROR_TIMEOUT : AAUDIO_OK);
}
#else   /* Linux: SDL2 audio. Same design as WASAPI above: one host thread per stream owns an SDL output device in the
         * stream's format (SDL converts to the device), keeps about latency_ms of sound queued and calls the game's data
         * callback for more. A lost device is opened again, the callback runs on by the clock meanwhile. */
#include <pthread.h>
#include <unistd.h>
#include <SDL.h>
#define SMAGIC 0x4d41455254534141ull
typedef struct {
    uint64_t magic;
    Builder b;
    int32_t rate, ch, fmt, frame_bytes, burst, buf_frames, buf_size;
    volatile int32_t state, want;          /* want: 1 run, 0 stop, -1 quit */
    volatile int64_t written, played_pos, played_ns, xruns;
    pthread_t thread, self; volatile int ready, ok, have_self;
    SDL_AudioDeviceID dev;
    volatile float volume;
} Stream;
static int sdl_audio_up(void) {
    static int st; static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mx);
    if (!st) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) { st = 1; fprintf(stderr, "[audio] SDL audio driver: %s\n", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?"); }
        else { st = -1; fprintf(stderr, "[audio] SDL audio unavailable: %s\n", SDL_GetError()); }
    }
    pthread_mutex_unlock(&mx);
    return st > 0;
}
static SDL_AudioDeviceID out_open(Stream *s) {   /* the default output in the stream's format */
    SDL_AudioSpec want, have; memset(&want, 0, sizeof want); memset(&have, 0, sizeof have);
    want.freq = s->rate; want.format = s->fmt == FMT_FLOAT ? AUDIO_F32SYS : AUDIO_S16SYS; want.channels = (Uint8)s->ch;
    want.samples = 512; want.callback = NULL;   /* queue mode: the stream's thread feeds it */
    return SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
}
static void *stream_thread(void *arg) {
    Stream *s = arg;
    s->self = pthread_self(); s->have_self = 1;
    int lat_ms = atoi(rt_setting("audio", "latency_ms", "30")); if (lat_ms < 5) lat_ms = 5; if (lat_ms > 500) lat_ms = 500;
    int up = sdl_audio_up(), told = 0; s->dev = up ? out_open(s) : 0;
    if (up) {
        s->burst = s->b.frames_per_cb > 0 ? s->b.frames_per_cb : s->rate / 100;
        if (s->burst < 32) s->burst = 32;
        s->buf_frames = s->rate * lat_ms / 1000; if (s->buf_frames < 2 * s->burst) s->buf_frames = 2 * s->burst;
        s->buf_size = s->buf_frames; s->ok = 1;
        if (!s->dev) { told = 1; fprintf(stderr, "[audio] no sound output yet (%s): waiting for a device\n", SDL_GetError()); }
    } else fprintf(stderr, "[audio] SDL output failed (%s): %d Hz, %d channels, %s\n", SDL_GetError(), s->rate, s->ch, s->fmt == FMT_FLOAT ? "float" : "16-bit");
    __atomic_store_n(&s->ready, 1, __ATOMIC_SEQ_CST);
    if (!up) return NULL;
    Ctx *c = rt_new_thread_ctx();
    uint8_t *tmp = calloc((size_t)s->burst + 4096, (size_t)s->frame_bytes);
    int running = 0, ncb = 0; int64_t next_try = mono_ns() + 1000000000, t0 = mono_ns(), dropped = 0;
    #define LOST() do { SDL_CloseAudioDevice(s->dev); s->dev = 0; t0 = mono_ns(); dropped = 0; next_try = 0; } while (0)
    for (;;) {
        int32_t w = s->want;
        if (w < 0) break;
        if (!s->dev && running && mono_ns() >= next_try) {
            s->dev = out_open(s);
            if (s->dev) { SDL_PauseAudioDevice(s->dev, 0); told = 0; fprintf(stderr, "[audio] the sound goes to the new output device\n"); fflush(stderr); }
            else { next_try = mono_ns() + 1000000000; if (!told) { told = 1; fprintf(stderr, "[audio] output device lost (%s): waiting for one\n", SDL_GetError()); fflush(stderr); } }
        }
        if (w == 1 && !running) { if (s->dev) SDL_PauseAudioDevice(s->dev, 0); running = 1; t0 = mono_ns(); dropped = 0; s->state = ST_STARTED; }
        else if (w == 0 && running) { if (s->dev) { SDL_PauseAudioDevice(s->dev, 1); SDL_ClearQueuedAudio(s->dev); } running = 0; s->state = ST_STOPPED; }
        if (!running) { usleep(2000); continue; }
        if (s->dev && SDL_GetAudioDeviceStatus(s->dev) == SDL_AUDIO_STOPPED) { LOST(); continue; }
        int32_t n = s->burst, queued, stop_cb = 0;
        if (s->dev) {
            queued = (int32_t)(SDL_GetQueuedAudioSize(s->dev) / (Uint32)s->frame_bytes);
            if (queued == 0 && ncb > 0) s->xruns++;
            s->played_pos = s->written - queued;
        } else {   /* no device: as many frames as time went by */
            int64_t due = (mono_ns() - t0) / 1000 * s->rate / 1000000 - dropped;
            int64_t most = n > s->rate / 5 ? n : s->rate / 5; if (due > most) { dropped += due - most; due = most; }
            queued = s->buf_size + n / 2 - (int32_t)due; s->played_pos = s->written;
        }
        s->played_ns = mono_ns();
        while (queued + n <= s->buf_size + n / 2 && !stop_cb && s->want == 1) {
            int32_t r = 0;
            if (s->b.data_cb) {
                c->x[0] = (uint64_t)(uintptr_t)s; c->x[1] = s->b.data_ud; c->x[2] = (uint64_t)(uintptr_t)tmp; c->x[3] = (uint64_t)n; c->x[30] = 0;
                rt_call(c, s->b.data_cb); r = (int32_t)c->x[0];
                if (!ncb++) { fprintf(stderr, "[audio] first sound callback: %d frames\n", n); fflush(stderr); }
            } else memset(tmp, 0, (size_t)n * s->frame_bytes);
            float vol = s->volume;
            if (vol < 0.999f) {
                if (s->fmt == FMT_FLOAT) { float *f = (float *)tmp; for (int i = 0; i < n * s->ch; i++) f[i] *= vol; }
                else { int16_t *q = (int16_t *)tmp; for (int i = 0; i < n * s->ch; i++) q[i] = (int16_t)(q[i] * vol); }
            }
            if (r == 1) stop_cb = 1;          /* AAUDIO_CALLBACK_RESULT_STOP */
            if (!s->dev) dropped += n;
            else if (SDL_QueueAudio(s->dev, tmp, (Uint32)(n * s->frame_bytes)) != 0) { LOST(); break; }
            s->written += n; queued += n;
        }
        if (stop_cb) { if (s->dev) SDL_PauseAudioDevice(s->dev, 1); running = 0; s->want = 0; s->state = ST_STOPPED; continue; }
        usleep(1000);
    }
    #undef LOST
    if (s->dev) { SDL_PauseAudioDevice(s->dev, 1); SDL_CloseAudioDevice(s->dev); s->dev = 0; }
    free(tmp);
    rt_release_thread_ctx(c);
    return NULL;
}
static int on_own_thread(Stream *s) { return s->have_self && pthread_equal(s->self, pthread_self()); }
static Stream *S(Ctx *c) { Stream *s = P(0); return s && s->magic == SMAGIC ? s : NULL; }
void imp_AAudioStreamBuilder_openStream(Ctx *c) {
    Builder *b = P(0); if (A(1)) st64(A(1), 0);
    static int enabled = -1; if (enabled < 0) enabled = atoi(rt_setting("audio", "enabled", "1"));
    if (!b) { RET(AAUDIO_ERROR_ILLEGAL_ARGUMENT); return; }
    if (b->dir == 1 || !enabled) {   /* AAUDIO_DIRECTION_INPUT: no microphone offline */
        fprintf(stderr, "[audio] %s stream requested: unavailable\n", b->dir == 1 ? "input (microphone)" : "output (sound off in settings)");
        RET(AAUDIO_ERROR_UNAVAILABLE); return; }
    Stream *s = calloc(1, sizeof *s); s->magic = SMAGIC; s->b = *b;
    s->rate = b->rate > 0 ? b->rate : 48000; s->ch = b->ch > 0 ? b->ch : 2; s->fmt = b->fmt == FMT_I16 ? FMT_I16 : FMT_FLOAT;
    if (s->ch > 8) s->ch = 8;
    s->frame_bytes = s->ch * (s->fmt == FMT_FLOAT ? 4 : 2);
    { int v = atoi(rt_setting("audio", "volume", "100")); if (v < 0) v = 0; if (v > 100) v = 100; s->volume = v / 100.0f; }
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 1 << 20);
    int e = pthread_create(&s->thread, &at, stream_thread, s); pthread_attr_destroy(&at);
    if (e) { s->magic = 0; free(s); RET(AAUDIO_ERROR_UNAVAILABLE); return; }
    for (int i = 0; i < 5000 && !__atomic_load_n(&s->ready, __ATOMIC_SEQ_CST); i++) usleep(1000);
    if (!s->ok) { pthread_join(s->thread, NULL); s->magic = 0; free(s); RET(AAUDIO_ERROR_UNAVAILABLE); return; }
    s->state = ST_OPEN;
    fprintf(stderr, "[audio] output stream open: %d Hz, %d channels, %s, %d frames per callback, %d frames queued (SDL)\n",
            s->rate, s->ch, s->fmt == FMT_FLOAT ? "float" : "16-bit", s->burst, s->buf_frames);
    fflush(stderr);
    st64(A(1), (uint64_t)(uintptr_t)s); RET(AAUDIO_OK);
}
void imp_AAudioStream_requestStart(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (s->state == ST_DISCONNECTED) { RET(AAUDIO_ERROR_DISCONNECTED); return; }
    s->state = ST_STARTING; s->want = 1;
    if (!on_own_thread(s)) for (int i = 0; i < 200 && s->state == ST_STARTING; i++) usleep(1000);
    RET(AAUDIO_OK);
}
void imp_AAudioStream_requestStop(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (s->state == ST_STARTED || s->state == ST_STARTING) { s->state = ST_STOPPING; s->want = 0; }
    if (!on_own_thread(s)) for (int i = 0; i < 200 && s->state == ST_STOPPING; i++) usleep(1000);
    RET(AAUDIO_OK);
}
void imp_AAudioStream_close(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    s->state = ST_CLOSING; s->want = -1;
    if (!on_own_thread(s)) { pthread_join(s->thread, NULL); s->magic = 0; free(s); }
    else pthread_detach(s->thread);   /* closed from its own callback: the thread ends by itself */
    RET(AAUDIO_OK);
}
void imp_AAudioStream_getState(Ctx *c) { Stream *s = S(c); RET(s ? s->state : ST_CLOSED); }
void imp_AAudioStream_getSampleRate(Ctx *c) { Stream *s = S(c); RET(s ? s->rate : 48000); }
void imp_AAudioStream_getChannelCount(Ctx *c) { Stream *s = S(c); RET(s ? s->ch : 2); }
void imp_AAudioStream_getFormat(Ctx *c) { Stream *s = S(c); RET(s ? s->fmt : FMT_FLOAT); }
void imp_AAudioStream_getFramesPerBurst(Ctx *c) { Stream *s = S(c); RET(s ? s->burst : 480); }
void imp_AAudioStream_getBufferSizeInFrames(Ctx *c) { Stream *s = S(c); RET(s ? s->buf_size : 0); }
void imp_AAudioStream_getBufferCapacityInFrames(Ctx *c) { Stream *s = S(c); RET(s ? s->buf_frames : 0); }
void imp_AAudioStream_setBufferSizeInFrames(Ctx *c) {
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    int32_t want = (int32_t)A(1); if (want >= 2 * s->burst && want <= s->buf_frames) s->buf_size = want; RET(s->buf_size);
}
void imp_AAudioStream_getFramesWritten(Ctx *c) { Stream *s = S(c); RET(s ? s->written : 0); }
void imp_AAudioStream_getXRunCount(Ctx *c) { Stream *s = S(c); RET(s ? (int32_t)s->xruns : 0); }
void imp_AAudioStream_getDeviceId(Ctx *c) { RET(S(c) ? 1 : 0); }
void imp_AAudioStream_getSessionId(Ctx *c) { (void)c; RET(-1); }
void imp_AAudioStream_getPerformanceMode(Ctx *c) { Stream *s = S(c); RET(s ? s->b.perf : 10); }
void imp_AAudioStream_getSharingMode(Ctx *c) { (void)c; RET(0); /* AAUDIO_SHARING_MODE_EXCLUSIVE */ }
void imp_AAudioStream_getTimestamp(Ctx *c) {   /* (stream, clockid, int64 *framePosition, int64 *timeNanoseconds) */
    Stream *s = S(c); if (!s || s->state != ST_STARTED || !s->played_ns) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    if (A(2)) st64(A(2), (uint64_t)s->played_pos); if (A(3)) st64(A(3), (uint64_t)s->played_ns); RET(AAUDIO_OK);
}
void imp_AAudioStream_waitForStateChange(Ctx *c) {   /* (stream, inputState, *nextState, timeoutNanos) */
    Stream *s = S(c); if (!s) { RET(AAUDIO_ERROR_INVALID_STATE); return; }
    int32_t in = (int32_t)A(1); int64_t to = (int64_t)A(3), t0 = mono_ns();
    while (s->state == in && mono_ns() - t0 < to) usleep(1000);
    if (A(2)) st32(A(2), (uint32_t)s->state);
    RET(s->state == in ? AAUDIO_ERROR_TIMEOUT : AAUDIO_OK);
}
#endif
