/* fxhost: FREEZE delay (own) + minimal CLAP host, per deck and on the master.
 *
 * FREEZE: every slot records its input into a ring. When armed, it fires on the
 * next downbeat (beat index % 4 == 0 of the deck's grid) and loops the LAST
 * 1, 2, 4 or 8 beats, so the loop ends exactly on that downbeat and repeats in
 * time. The seam is crossfaded (3 ms) with the audio that led into the loop
 * start, so it never clicks; going in and out glides over 6 ms. While frozen the
 * ring stops recording, so the loop stays intact however long it is held.
 *
 * CLAP: the plugin is created, initialised and activated on the main thread;
 * start_processing / process / stop_processing run on the audio thread, as the
 * CLAP threading rules ask. No events, no transport, one stereo port in / out.  */
#include "fxhost.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <stdint.h>
#include <clap/clap.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#define FX_MAXN   64
#define RING_SEC  20

typedef struct {
    float *ring; int len, w;              /* ring (stereo interleaved), write index */
    int    state;                         /* audio thread: 0 off 1 armed 2 frozen 3 releasing */
    int    lstart, llen, p, beats;        /* loop start index, length (frames), play index */
    float  g, mix;                        /* wet gain (smoothed), mix target */
    double last_beat;                     /* floor(phase) of the previous sample */
    atomic_int req, req_beats, pub_state; /* control -> audio, audio -> control */
    atomic_int mixq;                      /* mix * 1000 */
} Freeze;

typedef struct {
    void *lib; const clap_plugin_entry_t *entry; const clap_plugin_t *pl;
    char name[96]; int started; atomic_int bypass, ready; int64_t steady;
} Clap;

static Freeze g_fz[FXS_N];
static Clap   g_cl[FXS_N];
static int    g_rate = 48000;

int fxhost_slot(char c) { return c == 'A' || c == 'a' ? FXS_A : c == 'B' || c == 'b' ? FXS_B : c == 'M' || c == 'm' ? FXS_M : -1; }

void fxhost_init(int rate) {
    g_rate = rate > 0 ? rate : 48000;
    for (int s = 0; s < FXS_N; s++) {
        Freeze *f = &g_fz[s];
        free(f->ring);
        f->len = g_rate * RING_SEC; f->ring = calloc((size_t)f->len * 2, sizeof(float));
        f->w = 0; f->state = 0; f->g = 0; f->mix = 1; f->beats = 4; f->last_beat = -1e18;
        atomic_store(&f->req, 0); atomic_store(&f->req_beats, 4); atomic_store(&f->pub_state, 0);
        atomic_store(&f->mixq, 1000);
    }
}

void fxhost_freeze(int s, int on, int beats) {
    if (s < 0 || s >= FXS_N) return;
    if (beats != 1 && beats != 2 && beats != 4 && beats != 8) beats = 4;
    atomic_store(&g_fz[s].req_beats, beats);
    atomic_store(&g_fz[s].req, on ? 1 : 0);
}
void fxhost_freeze_mix(int s, float mix) {
    if (s < 0 || s >= FXS_N) return;
    if (mix < 0) mix = 0;
    if (mix > 1) mix = 1;
    atomic_store(&g_fz[s].mixq, (int)lroundf(mix * 1000));
}
int fxhost_freeze_state(int s) { return s >= 0 && s < FXS_N ? atomic_load(&g_fz[s].pub_state) : 0; }
int fxhost_freeze_beats(int s) { return s >= 0 && s < FXS_N ? g_fz[s].beats : 0; }

static inline int ridx(const Freeze *f, int i) { i %= f->len; return i < 0 ? i + f->len : i; }

static void freeze_run(Freeze *f, float *buf, int n, double bpm, double phase0) {
    if (!f->ring) return;
    int req = atomic_load(&f->req);
    f->mix = atomic_load(&f->mixq) / 1000.f;
    if (req && f->state == 0) { f->state = 1; f->beats = atomic_load(&f->req_beats); f->last_beat = -1e18; }
    if (!req && (f->state == 1)) f->state = 0;
    if (!req && f->state == 2) f->state = 3;
    double bps = bpm > 0 ? bpm / 60.0 / g_rate : 0;       /* beats per output frame */
    float gs = 1.f / (0.006f * g_rate);                    /* 6 ms glide */
    int X = (int)(0.003f * g_rate); if (X < 8) X = 8;      /* 3 ms seam */
    for (int i = 0; i < n; i++) {
        float l = buf[2 * i], r = buf[2 * i + 1];
        if (f->state == 1) {                               /* armed: wait for a downbeat */
            int fire = 0;
            if (bps <= 0) fire = 1;                        /* no grid: fire now, 4 beats at 120 */
            else {
                double ph = phase0 + i * bps, fb = floor(ph);
                if (f->last_beat > -1e17 && fb != f->last_beat && (((long long)fb % 4) + 4) % 4 == 0) fire = 1;
                f->last_beat = fb;
            }
            if (fire) {
                double beat_frames = bps > 0 ? 1.0 / bps : 0.5 * g_rate;
                int L = (int)llround(f->beats * beat_frames);
                if (L > f->len - X - 16) L = f->len - X - 16;
                f->llen = L; f->lstart = ridx(f, f->w - L); f->p = 0; f->state = 2;
            }
        }
        if (f->state != 2) {                               /* record (not while frozen) */
            f->ring[2 * f->w] = l; f->ring[2 * f->w + 1] = r;
            f->w = (f->w + 1) % f->len;
        }
        float target = f->state == 2 ? f->mix : 0;
        if (f->g < target) { f->g += gs; if (f->g > target) f->g = target; }
        else if (f->g > target) { f->g -= gs; if (f->g < target) f->g = target; }
        if (f->state == 3 && f->g <= 0) f->state = 0;
        if (f->g > 0 && f->llen > 0) {
            int j = ridx(f, f->lstart + f->p);
            float wl = f->ring[2 * j], wr = f->ring[2 * j + 1];
            int tail = f->llen - f->p;                     /* crossfade into the loop start */
            if (tail <= X) {
                float a = 1.f - (float)tail / X;
                int k = ridx(f, f->lstart - tail);
                wl = wl * (1 - a) + f->ring[2 * k] * a; wr = wr * (1 - a) + f->ring[2 * k + 1] * a;
            }
            buf[2 * i] = l * (1 - f->g) + wl * f->g; buf[2 * i + 1] = r * (1 - f->g) + wr * f->g;
            if (++f->p >= f->llen) f->p = 0;
        }
    }
    atomic_store(&f->pub_state, f->state);
}

/* ---- CLAP ------------------------------------------------------------------------ */
static const void *h_ext(const clap_host_t *h, const char *id) { (void)h; (void)id; return NULL; }
static void h_noop(const clap_host_t *h) { (void)h; }
static const clap_host_t g_host = {
    CLAP_VERSION_INIT, NULL, "decks4all", "MONTON", "", "1.2-fx", h_ext, h_noop, h_noop, h_noop
};
static uint32_t ev_size(const clap_input_events_t *l) { (void)l; return 0; }
static const clap_event_header_t *ev_get(const clap_input_events_t *l, uint32_t i) { (void)l; (void)i; return NULL; }
static bool ev_push(const clap_output_events_t *l, const clap_event_header_t *e) { (void)l; (void)e; return true; }
static const clap_input_events_t  g_in_ev  = { NULL, ev_size, ev_get };
static const clap_output_events_t g_out_ev = { NULL, ev_push };

static void *lib_open(const char *p) {
#ifdef _WIN32
    return (void *)LoadLibraryA(p);
#else
    return dlopen(p, RTLD_NOW | RTLD_LOCAL);
#endif
}
static void *lib_sym(void *l, const char *s) {
#ifdef _WIN32
    return (void *)GetProcAddress((HMODULE)l, s);
#else
    return dlsym(l, s);
#endif
}
static void lib_close(void *l) {
#ifdef _WIN32
    FreeLibrary((HMODULE)l);
#else
    dlclose(l);
#endif
}

static int clap_open(int s, const char *path, int index) {
    Clap *c = &g_cl[s];
    c->lib = lib_open(path);
    if (!c->lib) { fprintf(stderr, "fxhost: %c: cannot open %s\n", "ABM"[s], path); return 0; }
    c->entry = (const clap_plugin_entry_t *)lib_sym(c->lib, "clap_entry");
    if (!c->entry || !clap_version_is_compatible(c->entry->clap_version) || !c->entry->init(path)) goto fail_lib;
    const clap_plugin_factory_t *fac = c->entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
    if (!fac || index < 0 || (uint32_t)index >= fac->get_plugin_count(fac)) goto fail_entry;
    const clap_plugin_descriptor_t *d = fac->get_plugin_descriptor(fac, (uint32_t)index);
    if (!d) goto fail_entry;
    c->pl = fac->create_plugin(fac, &g_host, d->id);
    if (!c->pl || !c->pl->init(c->pl)) goto fail_entry;
    if (!c->pl->activate(c->pl, (double)g_rate, 1, FX_MAXN)) { c->pl->destroy(c->pl); goto fail_entry; }
    snprintf(c->name, sizeof c->name, "%s", d->name ? d->name : d->id);
    c->started = 0; c->steady = 0;
    atomic_store(&c->bypass, 0); atomic_store(&c->ready, 1);
    fprintf(stderr, "fxhost: %c: CLAP %s\n", "ABM"[s], c->name);
    return 1;
fail_entry:
    c->entry->deinit();
fail_lib:
    lib_close(c->lib); memset(c, 0, sizeof *c);
    fprintf(stderr, "fxhost: %c: %s is not a usable CLAP plugin\n", "ABM"[s], path);
    return 0;
}

void fxhost_load_clap(const char *data_dir) {
    char p[1100]; snprintf(p, sizeof p, "%s/clap.conf", data_dir ? data_dir : ".");
    FILE *f = fopen(p, "r");
    if (!f) return;                                       /* no file: no plugins */
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        char *q = line; while (*q == ' ' || *q == '\t') q++;
        if (*q == '#' || !*q) continue;
        int s = fxhost_slot(*q); if (s < 0 || g_cl[s].pl) continue;
        q++; while (*q == ' ' || *q == '\t' || *q == '=') q++;
        char *e = q + strlen(q); while (e > q && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        int idx = 0; char *sp = strrchr(q, ' ');
        if (sp && sp[1] >= '0' && sp[1] <= '9') { idx = atoi(sp + 1); *sp = 0; }
        if (*q) clap_open(s, q, idx);
    }
    fclose(f);
}

const char *fxhost_clap_name(int s) { return s >= 0 && s < FXS_N && atomic_load(&g_cl[s].ready) ? g_cl[s].name : ""; }
int fxhost_clap_bypass(int s, int on) {
    if (s < 0 || s >= FXS_N) return 0;
    if (on >= 0) atomic_store(&g_cl[s].bypass, on ? 1 : 0);
    return atomic_load(&g_cl[s].bypass);
}

static void clap_run(Clap *c, float *buf, int n) {
    if (!atomic_load(&c->ready) || atomic_load(&c->bypass) || n <= 0 || n > FX_MAXN) return;
    if (!c->started) { if (!c->pl->start_processing(c->pl)) { atomic_store(&c->bypass, 1); return; } c->started = 1; }
    float il[FX_MAXN], ir[FX_MAXN], ol[FX_MAXN], orr[FX_MAXN];
    for (int i = 0; i < n; i++) { il[i] = buf[2 * i]; ir[i] = buf[2 * i + 1]; }
    float *ich[2] = { il, ir }, *och[2] = { ol, orr };
    clap_audio_buffer_t in = { ich, NULL, 2, 0, 0 }, out = { och, NULL, 2, 0, 0 };
    clap_process_t pr = { c->steady, (uint32_t)n, NULL, &in, &out, 1, 1, &g_in_ev, &g_out_ev };
    clap_process_status st = c->pl->process(c->pl, &pr);
    c->steady += n;
    if (st == CLAP_PROCESS_ERROR) { atomic_store(&c->bypass, 1); return; }
    for (int i = 0; i < n; i++) {
        float a = ol[i], b = orr[i];
        if (!isfinite(a) || !isfinite(b)) { atomic_store(&c->bypass, 1); return; }
    }
    for (int i = 0; i < n; i++) { buf[2 * i] = ol[i]; buf[2 * i + 1] = orr[i]; }
}

void fxhost_process(int s, float *buf, int n, double bpm, double phase0) {
    if (s < 0 || s >= FXS_N) return;
    freeze_run(&g_fz[s], buf, n, bpm, phase0);
    clap_run(&g_cl[s], buf, n);
}

void fxhost_shutdown(void) {             /* call with the audio stopped */
    for (int s = 0; s < FXS_N; s++) {
        Clap *c = &g_cl[s];
        if (c->pl) {
            atomic_store(&c->ready, 0);
            if (c->started) c->pl->stop_processing(c->pl);
            c->pl->deactivate(c->pl); c->pl->destroy(c->pl);
            c->entry->deinit(); lib_close(c->lib);
        }
        memset(c, 0, sizeof *c);
        free(g_fz[s].ring); g_fz[s].ring = NULL;
    }
}
