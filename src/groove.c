/* groove.c -- MONOLITH "track C": beat event queue (hyperedits / loopjumps),
 * an 8 x 8 clip launcher and eight 808-style voices. GPL-3.0-or-later, like
 * the rest of this fork.
 *
 * Threads
 *   control thread (UI / remote / test script) builds gestures and formulas;
 *   audio thread (engine_render) pops deck events and renders the groove.
 *   Deck events go through a single-producer / single-consumer ring per deck.
 *
 * Deck events (HYPER_V1)
 *   One primitive: JUMP -- when the deck reaches track frame `at`, continue
 *   at `to`. Rolls, loopjumps and hook loops are just lists of jumps computed
 *   ahead on the beat grid; each `at` is on the timeline left by the previous
 *   jump, so the list plays back in order. The audio side fades the last
 *   HY_FADE frames before the jump and the deck's own declick fades in after
 *   it, so splices never click, with or without keylock. The deck's own loop
 *   (loop_on) is never used, so AUTOMIX does not read these as a human HOLD.
 *
 * Groove (GROOVE_V1)
 *   8 tracks (A..H) x 8 clips, a clip = one bar of 16 steps. One clip plays
 *   per track; a launch waits for the next bar. A "formula" such as
 *   A1+B3+C2+D1 picks a clip per track (missing tracks stop). The clock
 *   follows the audible deck's beat grid, or runs free at the last tempo.
 *
 * Parameters are addressable by name (groove_param_set "A.decay" 0..1) so a
 * later modulation matrix can drive any of them. */
#include "od2.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ======================================================================
 *  deck event queue
 * ====================================================================== */
#define HYQ 256
#define HY_FADE 48
typedef struct { double at, to; } HyEv;
static struct {
    HyEv ev[HYQ];
    _Atomic unsigned head, tail;           /* producer writes head, consumer tail */
    _Atomic int cancel;
    _Atomic int busy;                      /* events pending (for the UI) */
} g_hq[2];

static int hq_push(int k, double at, double to) {
    unsigned h = atomic_load_explicit(&g_hq[k].head, memory_order_relaxed);
    unsigned t = atomic_load_explicit(&g_hq[k].tail, memory_order_acquire);
    if (h - t >= HYQ) return 0;
    g_hq[k].ev[h % HYQ] = (HyEv){ at, to };
    atomic_store_explicit(&g_hq[k].head, h + 1, memory_order_release);
    return 1;
}
int hyper_pending(int k) {
    return (int)(atomic_load(&g_hq[k].head) - atomic_load(&g_hq[k].tail));
}
void hyper_clear(int k) { atomic_store(&g_hq[k].cancel, 1); }

/* audio thread: the next event of deck k, 0 if none */
int hyper_peek(int k, double *at, double *to) {
    if (atomic_exchange_explicit(&g_hq[k].cancel, 0, memory_order_acq_rel))
        atomic_store_explicit(&g_hq[k].tail, atomic_load_explicit(&g_hq[k].head, memory_order_acquire), memory_order_release);
    unsigned t = atomic_load_explicit(&g_hq[k].tail, memory_order_relaxed);
    if (t == atomic_load_explicit(&g_hq[k].head, memory_order_acquire)) return 0;
    *at = g_hq[k].ev[t % HYQ].at; *to = g_hq[k].ev[t % HYQ].to;
    return 1;
}
void hyper_pop(int k) {
    unsigned t = atomic_load_explicit(&g_hq[k].tail, memory_order_relaxed);
    if (t != atomic_load_explicit(&g_hq[k].head, memory_order_acquire))
        atomic_store_explicit(&g_hq[k].tail, t + 1, memory_order_release);
}
int hyper_fade_frames(void) { return HY_FADE; }

/* ---- gestures (control thread) --------------------------------------- */
static int grid_of(int k, double *bf, double *o) {
    Deck *d = &g_eng.deck[k];
    if (!d->track || !deck_has_grid(d) || d->track->bpm <= 0) return 0;
    *bf = 60.0 / d->track->bpm * d->track->rate;
    *o = d->track->first_beat * d->track->rate;
    return 1;
}
/* the next beat (or bar when bar != 0) a little ahead of the play head */
static double next_beat(int k, int bar) {
    double bf, o; if (!grid_of(k, &bf, &o)) return -1;
    Deck *d = &g_eng.deck[k];
    double ahead = d->pos + 0.02 * d->track->rate;           /* 20 ms: never in the past */
    double b = ceil((ahead - o) / bf);
    if (bar) b = ceil(b / 4.0) * 4.0;
    return o + b * bf;
}
static int ready(int k) {
    Deck *d = &g_eng.deck[k];
    return d->track && d->playing && !d->loop_on && hyper_pending(k) == 0;
}

/* ROLL: from the next beat, repeat 1/div of a beat for `beats` beats, then
 * carry on where the track would have been (slip). */
int hyper_roll(int k, int div, double beats) {
    double bf, o; if (!ready(k) || !grid_of(k, &bf, &o)) return 0;
    if (div < 1) div = 1;
    if (div > 32) div = 32;
    double p0 = next_beat(k, 0), L = bf / div;
    int reps = (int)(beats * div + 0.5); if (reps < 2) reps = 2;
    for (int i = 1; i < reps; i++) hq_push(k, p0 + L, p0);
    hq_push(k, p0 + L, p0 + reps * L);
    return 1;
}
/* LOOPJUMP: at the next beat play `len` beats from `away` beats off (minus =
 * back), then come back in time. */
int hyper_loopjump(int k, double away, double len) {
    double bf, o; if (!ready(k) || !grid_of(k, &bf, &o)) return 0;
    double p0 = next_beat(k, 0), src = p0 + away * bf;
    if (src < o) src = o;
    hq_push(k, p0, src);
    hq_push(k, src + len * bf, p0 + len * bf);
    return 1;
}
/* HOOK: at the next beat play `len` beats from the hook (seconds), `times`
 * times, then come back in time. */
int hyper_hook(int k, double hook_s, double len, int times) {
    double bf, o; if (!ready(k) || !grid_of(k, &bf, &o)) return 0;
    Deck *d = &g_eng.deck[k];
    double h = o + round((hook_s * d->track->rate - o) / bf) * bf;
    if (h < o) h = o;
    double p0 = next_beat(k, 0);
    if (times < 1) times = 1;
    hq_push(k, p0, h);
    for (int i = 1; i < times; i++) hq_push(k, h + len * bf, h);
    hq_push(k, h + len * bf, p0 + times * len * bf);
    return 1;
}
/* FASTJUMP: quarter-beat cuts that hop between the next `beats` beats in a
 * seeded order, then back in time. */
int hyper_fastjump(int k, int beats, unsigned seed) {
    double bf, o; if (!ready(k) || !grid_of(k, &bf, &o)) return 0;
    double p0 = next_beat(k, 0), q = bf / 4, cur = p0;
    int n = beats * 4; if (n > 64) n = 64;
    unsigned s = seed ? seed : 0x9e3779b9u;
    for (int i = 0; i < n; i++) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        double dst = p0 + (s % (unsigned)n) * q;
        hq_push(k, i == 0 ? p0 : cur, dst);
        cur = dst + q;
    }
    hq_push(k, cur, p0 + n * q);
    return 1;
}

/* ======================================================================
 *  808 voices
 * ====================================================================== */
enum { V_KICK, V_SNARE, V_CLAP, V_CH, V_OH, V_TOM, V_COW, V_BASS, NVOICE };
static const char *VOICE_NAME[NVOICE] = { "KICK", "SNARE", "CLAP", "HAT", "OPEN HAT", "TOM", "COWBELL", "808 BASS" };
static const float HAT_HZ[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };

typedef struct {
    int   kind;
    float level, decay, tune, drive;       /* params 0..1 */
    /* voice state */
    int   on;
    float t, amp, vel, f0, f1, ph, ph2, hp_z, hp_z2, bp1, bp2;
    float hph[6];
    uint32_t rnd;
    int   note;
} Voice;

#define NT 8
#define NC 8
typedef struct { uint8_t vel[16]; int8_t note[16]; } Clip;

static struct {
    int    rate;
    float  level;                          /* bus level */
    int    run;                            /* clock runs even with no deck */
    double beat;                           /* groove clock, beats */
    double free_bpm;
    int    locked;                         /* following a deck */
    int    last_step;
    _Atomic int play[NT], want[NT];        /* clip playing / queued (-1 stop, -2 none) */
    _Atomic int bar;                       /* bars counted (for the control thread) */
    Clip   clip[NT][NC];
    Voice  v[NT];
    char   formula[64];
    /* auto formulas */
    int    autof, auto_every, auto_last_bar;
    unsigned seed;
    unsigned hist[8]; int nhist;
    /* auto hyperedits */
    int    autoh, autoh_last_bar;
} G;

static inline float frand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (int32_t)*s * (1.f / 2147483648.f); }
static inline float dtime(float p, float lo, float hi) { return lo * powf(hi / lo, p); }

static void voice_trig(Voice *v, float vel, int note) {
    v->on = 1; v->t = 0; v->vel = vel; v->amp = 1; v->ph = 0; v->ph2 = 0; v->note = note;
    if (v->kind == V_BASS) {
        float hz = 55.f * powf(2.f, (note - 33 + (v->tune - 0.5f) * 24) / 12.f);
        v->f1 = hz; v->f0 = hz * 1.6f;
    }
}

/* one sample of voice v, mono */
static inline float voice_tick(Voice *v, float inv_rate) {
    if (!v->on) return 0;
    float t = v->t, y = 0, dec;
    switch (v->kind) {
    case V_KICK: {
        dec = dtime(v->decay, 0.12f, 1.2f);
        float base = 38.f * powf(2.f, (v->tune - 0.5f) * 1.5f);
        float hz = base + base * 3.f * expf(-t / 0.035f);
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        y = sinf(6.2831853f * v->ph) * expf(-t / dec);
        y += (t < 0.003f ? (1 - t / 0.003f) * 0.5f : 0);       /* click */
        break; }
    case V_SNARE: case V_TOM: {
        int sn = v->kind == V_SNARE;
        dec = sn ? dtime(v->decay, 0.06f, 0.4f) : dtime(v->decay, 0.12f, 0.8f);
        float b = (sn ? 180.f : 110.f) * powf(2.f, (v->tune - 0.5f) * 2.f);
        float hz = b * (1 + 0.5f * expf(-t / 0.02f));
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        v->ph2 += hz * 1.83f * inv_rate; if (v->ph2 >= 1) v->ph2 -= 1;
        float body = (sinf(6.2831853f * v->ph) + (sn ? 0.5f * sinf(6.2831853f * v->ph2) : 0)) * expf(-t / (dec * 0.7f));
        float n = frand(&v->rnd);
        float hp = n - v->hp_z; v->hp_z = n;                   /* crude high-pass */
        y = sn ? body * 0.6f + hp * 0.5f * expf(-t / dec) : body;
        break; }
    case V_CLAP: {
        dec = dtime(v->decay, 0.08f, 0.5f);
        float n = frand(&v->rnd);
        /* band-pass around 1.1 kHz (two one-poles) */
        float a = 0.25f; v->bp1 += a * (n - v->bp1); v->bp2 += a * (v->bp1 - v->bp2);
        float bp = (v->bp1 - v->bp2) * 3.f;
        float env;
        if (t < 0.03f) { float u = fmodf(t, 0.01f); env = expf(-u / 0.002f); }
        else env = expf(-(t - 0.03f) / dec);
        y = bp * env;
        break; }
    case V_CH: case V_OH: case V_COW: {
        int cow = v->kind == V_COW;
        dec = v->kind == V_CH ? dtime(v->decay, 0.02f, 0.15f) : v->kind == V_OH ? dtime(v->decay, 0.15f, 0.9f) : dtime(v->decay, 0.08f, 0.5f);
        float tn = powf(2.f, (v->tune - 0.5f));
        float s = 0;
        if (cow) {
            v->hph[0] += 540.f * tn * inv_rate; if (v->hph[0] >= 1) v->hph[0] -= 1;
            v->hph[1] += 800.f * tn * inv_rate; if (v->hph[1] >= 1) v->hph[1] -= 1;
            s = (v->hph[0] < 0.5f ? 1.f : -1.f) + (v->hph[1] < 0.5f ? 1.f : -1.f);
            float a = 0.35f; v->bp1 += a * (s - v->bp1); v->bp2 += 0.06f * (v->bp1 - v->bp2);
            y = (v->bp1 - v->bp2) * 0.5f * expf(-t / dec);
        } else {
            for (int i = 0; i < 6; i++) {
                v->hph[i] += HAT_HZ[i] * 2.f * tn * inv_rate; if (v->hph[i] >= 1) v->hph[i] -= 1;
                s += v->hph[i] < 0.5f ? 1.f : -1.f;
            }
            /* two first-order high-passes: keep the metallic top */
            float h1 = s - v->hp_z; v->hp_z = s;
            float h2 = h1 - v->hp_z2; v->hp_z2 = h1;
            y = h2 * 0.12f * expf(-t / dec);
        }
        break; }
    case V_BASS: {
        dec = dtime(v->decay, 0.2f, 2.5f);
        float hz = v->f1 + (v->f0 - v->f1) * expf(-t / 0.03f);
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        y = sinf(6.2831853f * v->ph) * expf(-t / dec);
        break; }
    }
    float dr = 1.f + v->drive * 6.f;
    y = tanhf(y * dr) / (dr > 1.5f ? tanhf(dr) : 1.f);
    v->t = t + inv_rate;
    if (v->t > 4.f) v->on = 0;
    return y * v->vel * v->level;
}

/* ---- clips: a starting bank, 8 per track ------------------------------ */
static void steps(Clip *c, const char *pat, int note) {
    for (int i = 0; i < 16 && pat[i]; i++) {
        c->vel[i] = pat[i] == 'X' ? 127 : pat[i] == 'x' ? 90 : pat[i] == '.' ? 0 : 60;
        c->note[i] = (int8_t)note;
    }
}
static void bank_init(void) {
    static const char *P[NT][NC] = {
        /* A kick */   { "X...X...X...X...", "X...X...X...X.x.", "X..x..X...X..x..", "X.......X.......", "X...X...X..xX...", "X..X..X..X..X.x.", "X...............", "X.x.X...X.x.X..." },
        /* B snare */  { "....X.......X...", "....X.......X..x", "....X..x....X...", "........X.......", "....X...x...X.xx", ".x..X..x.x..X...", "xxxxXxxxXxxxXXXX", "....X.......X.X." },
        /* C clap */   { "....X.......X...", "....X..X....X...", "...........X....", "....X.......XXXX", "..X...X...X...X.", "....X.x.....X.x.", "X.X.X.X.X.X.X.X.", "............X..." },
        /* D hat */    { "..X...X...X...X.", "x.X.x.X.x.X.x.X.", "xxXxxxXxxxXxxxXx", "X.x.X.x.X.x.X.x.", "..X.x.X...X.x.Xx", "x.xXx.xXx.xXx.xX", "XxXxXxXxXxXxXxXx", "..x...x...x..xX." },
        /* E open */   { "..X...X...X...X.", "......X.......X.", "..X.......X.....", "..............X.", "..X..X....X..X..", "X.......X.......", "..X.X.X.X.X.X.X.", "...........X...X" },
        /* F tom */    { "..........X..X..", "X..X..X.........", "......x.x.X.X.X.", "...X......X.....", "x..x..x..x..x..x", "............XxXx", "..X...X...X...X.", "X.....X.....X..." },
        /* G cowbell */{ "....X.......X...", "..X...X...X...X.", "X..X..X.X..X..X.", "......X.......X.", "X.x.X.x.X.x.X.x.", "...X...X...X...X", "..XX..XX..XX..XX", "X..............." },
        /* H bass */   { "X..X..X...X..X..", "..X...X...X...X.", "X.......X..X....", "X..X....X..X..X.", "..XX..XX..XX..XX", "X...X...X...X...", "X.X.X.X.X.X.X.X.", "X......X........" },
    };
    /* bass lines: notes over A minor (33 = A1) */
    static const int8_t BN[NC][16] = {
        { 33,0,0,33,0,0,36,0,0,0,31,0,0,33,0,0 }, { 0,0,33,0,0,0,33,0,0,0,40,0,0,0,38,0 },
        { 33,0,0,0,0,0,0,0,36,0,0,35,0,0,0,0 },   { 33,0,0,33,0,0,0,0,31,0,0,31,0,0,28,0 },
        { 0,0,33,45,0,0,33,45,0,0,33,45,0,0,36,48 }, { 33,0,0,0,33,0,0,0,31,0,0,0,28,0,0,0 },
        { 33,0,45,0,33,0,45,0,36,0,48,0,31,0,43,0 }, { 33,0,0,0,0,0,0,40,0,0,0,0,0,0,0,0 } };
    memset(G.clip, 0, sizeof G.clip);
    for (int t = 0; t < NT; t++) for (int c = 0; c < NC; c++) {
        steps(&G.clip[t][c], P[t][c], 0);
        if (t == 7) for (int i = 0; i < 16; i++) G.clip[t][c].note[i] = BN[c][i] ? BN[c][i] : 33;
    }
}

static const int TRACK_VOICE[NT] = { V_KICK, V_SNARE, V_CLAP, V_CH, V_OH, V_TOM, V_COW, V_BASS };
static const float TRACK_LEVEL[NT] = { 0.9f, 0.55f, 0.5f, 0.35f, 0.3f, 0.45f, 0.3f, 0.7f };

void groove_init(int rate) {
    memset(&G, 0, sizeof G);
    G.rate = rate > 0 ? rate : 48000;
    G.level = 0.3f; G.free_bpm = 124; G.last_step = -1;
    G.auto_every = 8; G.seed = 0x4d4f4e4fu;
    for (int t = 0; t < NT; t++) {
        atomic_store(&G.play[t], -1); atomic_store(&G.want[t], -2);
        Voice *v = &G.v[t];
        v->kind = TRACK_VOICE[t]; v->level = TRACK_LEVEL[t]; v->decay = 0.5f; v->tune = 0.5f; v->drive = t == 0 || t == 7 ? 0.25f : 0.1f;
        v->rnd = 0x1234567u + t * 7919u;
    }
    bank_init();
}

/* ---- formulas --------------------------------------------------------- */
/* "A1+B3+C2+D1": missing tracks stop. "A-" stops A explicitly. Returns tracks set. */
int groove_formula(const char *f) {
    int want[NT]; for (int t = 0; t < NT; t++) want[t] = -1;
    int n = 0;
    for (const char *p = f; *p; ) {
        while (*p == ' ' || *p == '+') p++;
        if (*p == '@') break;
        char L = *p; if (L >= 'a' && L <= 'h') L -= 32;
        if (L < 'A' || L > 'H') { if (*p) p++; continue; }
        p++;
        if (*p == '-') { want[L - 'A'] = -1; p++; n++; continue; }
        int c = atoi(p); while (*p >= '0' && *p <= '9') p++;
        if (c >= 1 && c <= NC) { want[L - 'A'] = c - 1; n++; }
    }
    if (!n) return 0;
    for (int t = 0; t < NT; t++) atomic_store(&G.want[t], want[t]);
    snprintf(G.formula, sizeof G.formula, "%s", f);
    G.run = 1;
    return n;
}
const char *groove_formula_text(void) { return G.formula; }
void groove_stop(void) { for (int t = 0; t < NT; t++) atomic_store(&G.want[t], -1); }
void groove_launch(int t, int c) { if (t >= 0 && t < NT) { atomic_store(&G.want[t], c >= 0 && c < NC ? c : -1); G.run = 1; } }
int  groove_playing(int t) { return t >= 0 && t < NT ? atomic_load(&G.play[t]) : -1; }
int  groove_bar(void) { return atomic_load(&G.bar); }

/* the formula now playing, written back as text */
static void formula_now(char *b, int n) {
    b[0] = 0; int any = 0;
    for (int t = 0; t < NT; t++) {
        int w = atomic_load(&G.want[t]); int c = w != -2 ? w : atomic_load(&G.play[t]);
        if (c < 0) continue;
        int l = (int)strlen(b); snprintf(b + l, n - l, "%s%c%d", any ? "+" : "", 'A' + t, c + 1); any = 1;
    }
}

/* ---- parameters (names for a later modulation matrix) ----------------- */
int groove_param_set(const char *id, float v) {
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    if (!strcmp(id, "level")) { G.level = v; return 1; }
    if (strlen(id) > 2 && id[1] == '.' && id[0] >= 'A' && id[0] <= 'H') {
        Voice *x = &G.v[id[0] - 'A']; const char *p = id + 2;
        if (!strcmp(p, "level")) x->level = v;
        else if (!strcmp(p, "decay")) x->decay = v;
        else if (!strcmp(p, "tune")) x->tune = v;
        else if (!strcmp(p, "drive")) x->drive = v;
        else return 0;
        return 1;
    }
    return 0;
}
const char *groove_voice_name(int t) { return t >= 0 && t < NT ? VOICE_NAME[TRACK_VOICE[t]] : "?"; }

/* ---- audio ------------------------------------------------------------ */
/* the deck the groove follows: the louder playing one with a grid */
static int lead_deck(const float *gain) {
    int best = -1; float bg = 0.f;
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (!d->playing || !deck_has_grid(d)) continue;
        float g = gain[k] * d->volume + 1e-3f;
        if (g > bg) { bg = g; best = k; }
    }
    return best;
}

static void step_fire(int step) {
    for (int t = 0; t < NT; t++) {
        int c = atomic_load_explicit(&G.play[t], memory_order_relaxed);
        if (c < 0) continue;
        const Clip *cl = &G.clip[t][c];
        if (cl->vel[step]) voice_trig(&G.v[t], cl->vel[step] / 127.f, cl->note[step]);
    }
}
static void bar_start(void) {
    for (int t = 0; t < NT; t++) {
        int w = atomic_exchange(&G.want[t], -2);
        if (w != -2) atomic_store(&G.play[t], w);
    }
    atomic_fetch_add(&G.bar, 1);
}

/* add the groove to o[2n]. ph[k] = beat phase of deck k at the block start
 * (or < -1e8), gain[k] = its crossfader gain. Called once per sub-block. */
void groove_render(float *o, int n, const double *ph, const float *gain) {
    int any = 0;
    for (int t = 0; t < NT; t++) if (atomic_load_explicit(&G.play[t], memory_order_relaxed) >= 0 || atomic_load_explicit(&G.want[t], memory_order_relaxed) >= 0) any = 1;
    for (int t = 0; t < NT; t++) any |= G.v[t].on;
    int k = lead_deck(gain);
    if (!(any && G.run) && k < 0) { G.locked = 0; return; }    /* the clock runs with a deck, or with clips */
    double bpm = G.free_bpm;
    if (k >= 0 && ph[k] > -1e8) {
        Deck *d = &g_eng.deck[k];
        bpm = deck_bpm(d); G.free_bpm = bpm;
        double e = ph[k] - G.beat;
        double ef = e - floor(e + 0.5);                        /* phase error, -0.5..0.5 beat */
        if (!G.locked) {                                       /* first lock: take the deck's beat and bar */
            G.beat = ph[k] - 1e-6; G.locked = 1;
            G.last_step = (int)floor(G.beat * 4) - 1;
        } else if (hyper_pending(k) == 0 && !d->loop_on && fabs(ef) < 0.2) {
            G.beat += ef * 0.05;                               /* gentle pull, not during hyperedits */
        }
    } else G.locked = 0;
    double inc = bpm / 60.0 / G.rate;
    float inv = 1.f / G.rate;
    for (int i = 0; i < n; i++) {
        int s = (int)floor(G.beat * 4);
        while (G.last_step < s) {
            G.last_step++;
            int st = ((G.last_step % 16) + 16) % 16;
            if (st == 0) bar_start();
            step_fire(st);
        }
        float y = 0;
        if (any) for (int t = 0; t < NT; t++) y += voice_tick(&G.v[t], inv);
        y *= G.level;
        o[2 * i] += y; o[2 * i + 1] += y;
        G.beat += inc;
    }
}

/* ======================================================================
 *  control thread: auto formulas + auto hyperedits
 * ====================================================================== */
static unsigned rnd(void) { G.seed ^= G.seed << 13; G.seed ^= G.seed >> 17; G.seed ^= G.seed << 5; return G.seed; }
static unsigned fhash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }

void groove_auto(int on, unsigned seed) {
    G.autof = on; if (seed) G.seed = seed;
    G.auto_last_bar = atomic_load(&G.bar);
    if (on && !G.formula[0]) groove_formula("A1+D1+H1");
}
void hyper_auto(int on) { G.autoh = on; G.autoh_last_bar = atomic_load(&G.bar); }

static void auto_mutate(void) {
    char cur[64]; formula_now(cur, sizeof cur);
    int c[NT]; for (int t = 0; t < NT; t++) c[t] = -1;
    for (const char *p = cur; *p; p++) if (*p >= 'A' && *p <= 'H') c[*p - 'A'] = atoi(p + 1) - 1;
    char out[64];
    for (int tries = 0; tries < 12; tries++) {
        int n2[NT]; memcpy(n2, c, sizeof n2);
        int changes = 1 + (int)(rnd() % 2);
        for (int j = 0; j < changes; j++) {
            int t = (int)(rnd() % NT);
            if (t == 0 && n2[0] >= 0 && rnd() % 4) t = 1 + (int)(rnd() % 7);   /* the kick changes less */
            int r = (int)(rnd() % (NC + 2));
            n2[t] = r >= NC ? -1 : r;                          /* sometimes a track drops out */
        }
        if (n2[0] < 0 && n2[7] < 0) n2[0] = 0;                 /* keep a floor */
        out[0] = 0; int any = 0;
        for (int t = 0; t < NT; t++) if (n2[t] >= 0) { int l = (int)strlen(out); snprintf(out + l, sizeof out - l, "%s%c%d", any ? "+" : "", 'A' + t, n2[t] + 1); any = 1; }
        unsigned h = fhash(out); int seen = 0;
        for (int i = 0; i < G.nhist; i++) if (G.hist[i] == h) seen = 1;
        if (!seen || tries == 11) {
            G.hist[G.nhist < 8 ? G.nhist++ : (memmove(G.hist, G.hist + 1, 7 * sizeof *G.hist), 7)] = h;
            groove_formula(out);
            od2_log("groove: formula %s", out);
            ui_toast("MONOLITH // %s", out);
            return;
        }
    }
}

static void auto_gesture(int bar) {
    /* on the audible deck: 8-bar phrase, gestures on bars 4 and 8 */
    int k = -1; float best = 0;
    for (int i = 0; i < 2; i++) { Deck *d = &g_eng.deck[i]; if (d->playing && deck_has_grid(d) && d->volume > best) { best = d->volume; k = i; } }
    if (k < 0 || hyper_pending(k)) return;
    int ph = bar % 8;
    unsigned r = rnd();
    if (ph == 3) {
        if (r % 3 == 0) hyper_loopjump(k, -4, 2);
        else if (r % 3 == 1) hyper_fastjump(k, 2, r);
        else hyper_roll(k, 2, 2);
    } else if (ph == 7) {
        static const int D[4] = { 4, 8, 4, 16 };
        hyper_roll(k, D[r % 4], 1 + (r >> 8) % 2);
    }
}

void groove_tick(void) {
    int bar = atomic_load(&G.bar);
    if (G.autof && bar - G.auto_last_bar >= G.auto_every) { G.auto_last_bar = bar; auto_mutate(); }
    if (G.autoh && bar != G.autoh_last_bar) { G.autoh_last_bar = bar; auto_gesture(bar); }
}
