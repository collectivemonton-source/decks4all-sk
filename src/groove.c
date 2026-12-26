/* groove.c -- MONOLITH "track C": beat event queue (hyperedits / loopjumps),
 * clip launchers (4x4 per deck, 8x8 for the 808) and synthesized voices. GPL-3.0-or-later, like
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
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("fast-math")          /* the voices: expf / sinf per sample */
#endif
#include "od2.h"
#include "room.h"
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
/* SKIP_V1: at the next bar jump `beats` ahead and stay there (the jump fades like the others).
 * Gamepad mode X, Monton 12-25: "es como adelantar con mix y faders". Never lands in the last 16 beats. */
int hyper_skip(int k, double beats) {
    double bf, o; if (!ready(k) || !grid_of(k, &bf, &o)) return 0;
    Deck *d = &g_eng.deck[k];
    double p0 = next_beat(k, 1), dst = p0 + beats * bf, end = (double)d->track->total_frames - 16 * bf;
    if (p0 < 0 || dst >= end) return 0;
    hq_push(k, p0, dst);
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

#include "groove_snd.inc"   /* SYNTH_V1, RACK_V1 */

/* ======================================================================
 *  voices
 * ====================================================================== */
enum { V_KICK, V_SNARE, V_CLAP, V_CH, V_OH, V_TOM, V_COW, V_BASS, V_SYN, NVOICE };
static const float HAT_HZ[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };

typedef struct {
    int   kind;
    float level, decay, tune, drive;       /* params 0..1 (owned by the track) */
    int   on;
    float t, vel, f0, f1, ph, ph2, ph3, hp_z, hp_z2, bp1, bp2, lp1, lp2;
    float hph[6];
    float e[4], k[4], dr, dri;            /* envelopes, multiplied per sample */
    uint32_t rnd;
    const GrooveSmp *smp; double sp, sinc; float last, dk;   /* BEATKITS_V1: the one-shot playing, its position, declick */
    const Snd *snd; float att; int note;     /* SYNTH_V1: the track's sound, attack in seconds, the note it plays */
} Voice;
static int g_vrate = 48000;

static inline float frand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return (int32_t)*s * (1.f / 2147483648.f); }
static inline float dtime(float p, float lo, float hi) { return lo * powf(hi / lo, p); }
static inline float note_hz(int note) { return 440.f * powf(2.f, (note - 69) / 12.f); }

/* envelopes are multiplied each sample (e[i] *= k[i]), set up at the trigger */
static inline float ekf(float tau, float inv_rate) { return expf(-inv_rate / (tau > 1e-4f ? tau : 1e-4f)); }
static inline float fsin1(float ph) {                  /* sin(2 pi ph), ph in 0..1, parabolic approximation */
    float x = ph < 0.5f ? ph * 4.f - 1.f : 3.f - ph * 4.f;   /* triangle -1..1 */
    x *= 1.5707963f;
    float x2 = x * x;
    return x * (1.f - x2 * (0.16666667f - x2 * 0.0083333f));   /* sin of -pi/2..pi/2 */
}
static void voice_trig(Voice *v, float vel, int note) {
    float inv = 1.f / g_vrate;
    if (!v->on) v->last = 0;
    v->smp = NULL; v->on = 1; v->t = 0; v->vel = vel; v->ph = v->ph2 = v->ph3 = 0;
    float hz = note_hz(note) * powf(2.f, (v->tune - 0.5f) * 2.f);
    v->f1 = hz; v->f0 = v->kind == V_BASS || (v->kind == V_SYN && v->snd->type == 3) ? hz * 1.6f : hz;
    float dec = 0.3f;
    for (int i = 0; i < 4; i++) { v->e[i] = 1; v->k[i] = 1; }
    switch (v->kind) {
    case V_KICK:  dec = dtime(v->decay, 0.12f, 1.2f); v->f1 = 38.f * powf(2.f, (v->tune - 0.5f) * 1.5f);
                  v->k[0] = ekf(dec, inv); v->k[1] = ekf(dec * 1.4f, inv); v->k[2] = ekf(0.035f, inv); break;
    case V_SNARE: dec = dtime(v->decay, 0.06f, 0.4f); v->f1 = 180.f * powf(2.f, (v->tune - 0.5f) * 2.f);
                  v->k[0] = ekf(dec * 0.7f, inv); v->k[1] = ekf(dec, inv); v->k[2] = ekf(0.02f, inv); break;
    case V_TOM:   dec = dtime(v->decay, 0.12f, 0.8f); v->f1 = 110.f * powf(2.f, (v->tune - 0.5f) * 2.f);
                  v->k[0] = ekf(dec * 0.7f, inv); v->k[1] = ekf(dec, inv); v->k[2] = ekf(0.02f, inv); break;
    case V_CLAP:  dec = dtime(v->decay, 0.08f, 0.5f); v->k[0] = ekf(dec, inv); v->k[1] = ekf(0.002f, inv); break;
    case V_CH:    v->k[0] = ekf(dtime(v->decay, 0.02f, 0.15f), inv); break;
    case V_OH:    v->k[0] = ekf(dtime(v->decay, 0.15f, 0.9f), inv); break;
    case V_COW:   v->k[0] = ekf(dtime(v->decay, 0.08f, 0.5f), inv); break;
    case V_BASS:  v->k[0] = ekf(dtime(v->decay, 0.2f, 2.5f), inv); v->k[2] = ekf(0.03f, inv); break;
    case V_SYN: { static const float LO[4] = { 0, 0.08f, 0.6f, 0.2f }, HI[4] = { 0, 0.8f, 4.f, 2.5f }; int ty = v->snd->type;
                  dec = dtime(v->decay, LO[ty], HI[ty]); v->k[0] = ekf(dec, inv); v->k[1] = ekf(dec * 0.5f, inv); v->k[2] = ekf(0.03f, inv);
                  v->att = snd_attack_s(v->snd); v->dk = v->last; break; }     /* a retrigger fades the old note out */
    }
    float dr = 1.f + v->drive * 6.f;
    v->dr = dr; v->dri = dr > 1.05f ? 1.f / tanhf(dr) : 1.f;
}

/* BEATKITS_V1: play a one-shot. PITCH = +-1 octave; DECAY at 100 = the whole sound, lower = shorter */
static void voice_trig_smp(Voice *v, float vel, const GrooveSmp *s) {
    v->dk = v->on ? v->last : 0;                       /* a retrigger fades the old value out instead of clicking */
    v->smp = s; v->sp = 0; v->on = 1; v->t = 0; v->vel = vel;
    v->sinc = s->rate / g_vrate * powf(2.f, (v->tune - 0.5f) * 2.f);
    v->e[0] = 1; v->k[0] = v->decay > 0.98f ? 1.f : ekf(dtime(v->decay, 0.015f, 1.2f), 1.f / g_vrate);
    float dr = 1.f + v->drive * 6.f;
    v->dr = dr; v->dri = dr > 1.05f ? 1.f / tanhf(dr) : 1.f;
}
static inline float voice_tick_smp(Voice *v) {
    const GrooveSmp *s = v->smp;
    int i = (int)v->sp; float y = 0;
    if (i + 1 < s->n && v->e[0] > 1e-4f) {
        float f = (float)(v->sp - i);
        y = (s->x[i] + (s->x[i + 1] - s->x[i]) * f) * v->e[0];
        if (v->dr > 1.05f) y = tanhf(y * v->dr) * v->dri;
        y *= v->vel * v->level * 1.4f;                 /* as loud as the synth voices */
        v->sp += v->sinc; v->e[0] *= v->k[0];
    } else if (fabsf(v->dk) < 1e-4f) { v->on = 0; v->last = 0; return 0; }
    y += v->dk; v->dk *= 0.985f;
    return v->last = y;
}

static inline float voice_tick(Voice *v, float inv_rate) {
    if (!v->on) return 0;
    if (v->smp) return voice_tick_smp(v);
    float t = v->t, y = 0;
    switch (v->kind) {
    case V_KICK: {
        float hz = v->f1 * (1 + 3.f * v->e[2]);
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        v->ph2 += hz * 0.5f * inv_rate; if (v->ph2 >= 1) v->ph2 -= 1;
        y = fsin1(v->ph) * v->e[0] + 0.35f * fsin1(v->ph2) * v->e[1];
        y += (t < 0.004f ? (1 - t / 0.004f) * 0.7f : 0);
        break; }
    case V_SNARE: case V_TOM: {
        int sn = v->kind == V_SNARE;
        float hz = v->f1 * (1 + 0.5f * v->e[2]);
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        v->ph2 += hz * 1.83f * inv_rate; if (v->ph2 >= 1) v->ph2 -= 1;
        float body = (fsin1(v->ph) + (sn ? 0.5f * fsin1(v->ph2) : 0)) * v->e[0];
        if (sn) { float n = frand(&v->rnd), hp = n - v->hp_z; v->hp_z = n; y = body * 0.6f + hp * 0.5f * v->e[1]; }
        else y = body;
        break; }
    case V_CLAP: {
        float n = frand(&v->rnd);
        v->bp1 += 0.25f * (n - v->bp1); v->bp2 += 0.25f * (v->bp1 - v->bp2);
        float bp = (v->bp1 - v->bp2) * 3.f, env;
        if (t < 0.03f) { if (v->ph3 <= 0) { v->e[1] = 1; v->ph3 = 0.01f; } v->ph3 -= inv_rate; env = v->e[1]; }
        else env = v->e[0] * 2.f;
        y = bp * env;
        break; }
    case V_CH: case V_OH: case V_COW: {
        float tn = 1.f + (v->tune - 0.5f) * 0.7f, s = 0;
        if (v->kind == V_COW) {
            v->hph[0] += 540.f * tn * inv_rate; if (v->hph[0] >= 1) v->hph[0] -= 1;
            v->hph[1] += 800.f * tn * inv_rate; if (v->hph[1] >= 1) v->hph[1] -= 1;
            s = (v->hph[0] < 0.5f ? 1.f : -1.f) + (v->hph[1] < 0.5f ? 1.f : -1.f);
            v->bp1 += 0.35f * (s - v->bp1); v->bp2 += 0.06f * (v->bp1 - v->bp2);
            y = (v->bp1 - v->bp2) * 0.5f * v->e[0];
        } else {
            for (int i = 0; i < 6; i++) {
                v->hph[i] += HAT_HZ[i] * 2.f * tn * inv_rate; if (v->hph[i] >= 1) v->hph[i] -= 1;
                s += v->hph[i] < 0.5f ? 1.f : -1.f;
            }
            float h1 = s - v->hp_z; v->hp_z = s;
            float h2 = h1 - v->hp_z2; v->hp_z2 = h1;
            y = h2 * 0.12f * v->e[0];
        }
        break; }
    case V_BASS: {
        float hz = v->f1 + (v->f0 - v->f1) * v->e[2];
        v->ph += hz * inv_rate; if (v->ph >= 1) v->ph -= 1;
        float p2 = v->ph * 2.f; p2 -= (int)p2;
        float p3 = v->ph * 3.f; p3 -= (int)p3;
        y = (fsin1(v->ph) + 0.25f * fsin1(p2) + 0.12f * fsin1(p3)) * v->e[0];
        break; }
    case V_SYN: {                                          /* SYNTH_V1: tracks B, C, D */
        const Snd *s = v->snd;
        float att = t < v->att ? t / v->att : 1.f, dt = (v->f1 + (v->f0 - v->f1) * v->e[2]) * s->pit * inv_rate, det = 0.02f * s->p[P_DETUNE];
        int w = snd_opt(s->p[P_WAVE], PW_N);
        float d2 = dt * (1 + det), d3 = dt * (1 - det) * 2.f, th = SND_PRE[s->type][s->pre].third;
        v->ph += dt; if (v->ph >= 1) v->ph -= 1;
        v->ph2 += d2; if (v->ph2 >= 1) v->ph2 -= 1;
        v->ph3 += d3; if (v->ph3 >= 1) v->ph3 -= 1;
        v->hph[0] += dt * 0.5f; if (v->hph[0] >= 1) v->hph[0] -= 1;
        float x = osc_wave(w, v->ph, dt) + osc_wave(w, v->ph2, d2) + 1.6f * s->p[P_SUB] * fsin1(v->hph[0]);
        if (th > 0) x += (s->type == 3 ? 2 : 1) * th * osc_wave(w, v->ph3, d3);
        if (s->p[P_FON] >= 0.5f) {                         /* state-variable low-pass */
            float g = s->g + s->ge * v->e[1]; if (g > 6) g = 6;
            float a1 = 1.f / (1.f + g * (g + s->k)), v3 = x * s->inscale - v->lp2, v1 = a1 * (v->lp1 + g * v3), v2 = v->lp2 + g * v1;
            v->lp1 = 2 * v1 - v->lp1; v->lp2 = 2 * v2 - v->lp2; x = v2;
        }
        y = x * 0.3f * att * v->e[0] * s->a;
        break; }
    }
    for (int i = v->kind == V_SYN && t < v->att - 0.15f; i < 3; i++) v->e[i] *= v->k[i];   /* a slow attack: the decay waits for it */
    if (v->dr > 1.05f) { float z = y * v->dr; z = z > 3 ? 3 : z < -3 ? -3 : z; float z2 = z * z; y = z * (27 + z2) / (27 + 9 * z2) * v->dri; }   /* tanh, rational */
    v->t = t + inv_rate;
    if (v->t > 5.f || (v->t > 0.05f && v->e[0] < 1e-4f && (v->kind != V_SYN || t > v->att))) v->on = 0;
    y *= v->vel * v->level;
    if (v->kind == V_SYN) { y += v->dk; v->dk *= 0.998f; v->last = y; }
    return y;
}

/* ======================================================================
 *  groups, tracks, clips
 *  group 0 = deck L, 1 = deck R (tracks A-D, played inside the deck's channel),
 *  group 2 = 808 (tracks A-H, its own channel)
 * ====================================================================== */
#define NG 3
#define NT 8
#define NC 8
#define NR 4                                       /* drum rows per clip */
#define NS 48                                      /* SCALE_V1: rows of a melodic clip = semitones over the key's lowest root */
#define NV 8                                       /* voices per track: drums one per row, the others by note */
#define NST 128                                    /* LONGCLIP_V1: 8 bars of 16 steps */
typedef struct {
    uint8_t  vel[NS][NST];
    int      bars;                             /* 1, 2, 4 or 8 */
    int      n;                                /* steps in use */
    int      own;                              /* changed by the user: saved */
    int      remixed;                          /* REMIX MIDI changed it since: g_keep holds the user's own */
    uint16_t mini[4];                          /* the picture on the clip button: 4 lanes x 16, the whole loop */
} Clip;
typedef struct {
    int    kind;                               /* GK_* */
    int    rv[NR];                             /* voice kind per row */
    int8_t note[NR];                           /* note per row (drums) */
    int    base;                               /* SCALE_V1: MIDI note of row 0 in A; 0 = drums */
    float  level, decay, tune, drive;
    Voice  v[NV];
    _Atomic int start;                         /* LONGCLIP_V1: the 1/16 where the playing clip began */
    _Atomic(GrooveSmp *) smp;                  /* BEATKITS_V1: row 0 plays this instead of the synth */
    float  syn[3]; int sampled;                /* the synth's decay, tune, drive while a sample is in */
    Clip   clip[NC];
    _Atomic int play, want;
    _Atomic int aud;                           /* INST_V1: row + 1 to sound now (tap on a row name); melodic: semitone row + 1 */                    /* -1 stopped, want -2 = nothing queued */
} Trk;
typedef struct {
    int    ntr;
    Trk    t[NT];
    float  sgone; int ahold;                   /* ahold: samples an audition may ring while stopped */                              /* DECK34_V1: 0 sounding .. 1 silenced after a stop */
    int    fxring;
    float  level, gain, eq[3], filter;         /* channel strip (808); level used for the decks too */
    float  lo_z[2], hi_z[2], f1[2], f2[2];
    float  vu;
    int    autof, auto_last_bar, nhist, auto_n;
    unsigned hist[8];
    char   formula[64];
    /* GLITCH_V1: beat-synced breakage on the group's output */
    float  glitch;                             /* 0..1 how broken */
    float  dry;                                /* DRYWET_V1: 0 = all through the glitch (as before), 1 = clean beat */
    float  burst;                              /* extra glitch for the bar after a drop, 0..1 */
    float *ring; int rlen, w;                  /* the last seconds of the group's sound */
    int    gmode, gleft, gslice, glen, ghold, gbits, gcount;
    double gr, grate, gdrate;
    float  gsh, gfade;
    uint32_t grnd;
} Grp;

static struct {
    int    rate;
    double beat, free_bpm, cur_bpm;
    double blk0, binc;                         /* SYNTH_V1: beat at the start of this block, beats per sample */
    int    locked, last_step, any;
    _Atomic int bar;
    int    nev, ev_off[8], ev_step[8], ev_abs[8];         /* step boundaries inside this block */
    Grp    g[NG];
    unsigned seed;
    int    autoh, autoh_last_bar;
} G;

enum { GK_DRUMS, GK_SYNTH, GK_PAD, GK_BASS, GK_ONE };
static const char *GK_NAME[] = { "DRUMS", "SYNTH", "PAD", "BASS", "808" };

/* pattern helpers: 'X' 127, 'x' 90, other non-dot 60 */
static void clip_mini(Clip *c, int melodic) {              /* after any change */
    int lo = NS, hi = -1, rows = melodic ? NS : NR, w = c->bars; uint16_t m[4] = { 0 };
    c->n = 0;
    for (int r = 0; r < rows; r++) for (int s = 0; s < NST; s++) if (c->vel[r][s]) { c->n++; if (s < 16 * c->bars) { if (r < lo) lo = r; if (r > hi) hi = r; } }
    for (int r = 0; r < rows && hi >= 0; r++) {
        int lane = !melodic ? r : hi == lo ? 2 : 3 - (r - lo) * 3 / (hi - lo);          /* high notes on top */
        for (int s = 0; s < 16 * c->bars; s++) if (c->vel[r][s]) m[lane] |= (uint16_t)(1u << (s / w));
    }
    memcpy(c->mini, m, sizeof m);
}
static void pat(Clip *c, int row, const char *p) {
    for (int i = 0; i < 16 && p[i]; i++) c->vel[row][i] = p[i] == 'X' ? 127 : p[i] == 'x' ? 90 : p[i] == '.' ? 0 : 60;
}

static void bank_808(Grp *g) {
    static const char *P[NT][NC] = {
        { "X...X...X...X...", "X...X...X...X.x.", "X..x..X...X..x..", "X.......X.......", "X...X...X..xX...", "X..X..X..X..X.x.", "X...............", "X.x.X...X.x.X..." },
        { "....X.......X...", "....X.......X..x", "....X..x....X...", "........X.......", "....X...x...X.xx", ".x..X..x.x..X...", "xxxxXxxxXxxxXXXX", "....X.......X.X." },
        { "....X.......X...", "....X..X....X...", "...........X....", "....X.......XXXX", "..X...X...X...X.", "....X.x.....X.x.", "X.X.X.X.X.X.X.X.", "............X..." },
        { "..X...X...X...X.", "x.X.x.X.x.X.x.X.", "xxXxxxXxxxXxxxXx", "X.x.X.x.X.x.X.x.", "..X.x.X...X.x.Xx", "x.xXx.xXx.xXx.xX", "XxXxXxXxXxXxXxXx", "..x...x...x..xX." },
        { "..X...X...X...X.", "......X.......X.", "..X.......X.....", "..............X.", "..X..X....X..X..", "X.......X.......", "..X.X.X.X.X.X.X.", "...........X...X" },
        { "..........X..X..", "X..X..X.........", "......x.x.X.X.X.", "...X......X.....", "x..x..x..x..x..x", "............XxXx", "..X...X...X...X.", "X.....X.....X..." },
        { "....X.......X...", "..X...X...X...X.", "X..X..X.X..X..X.", "......X.......X.", "X.x.X.x.X.x.X.x.", "...X...X...X...X", "..XX..XX..XX..XX", "X..............." },
        { "X..X..X...X..X..", "..X...X...X...X.", "X.......X..X....", "X..X....X..X..X.", "..XX..XX..XX..XX", "X...X...X...X...", "X.X.X.X.X.X.X.X.", "X......X........" },
    };
    static const int VK[NT] = { V_KICK, V_SNARE, V_CLAP, V_CH, V_OH, V_TOM, V_COW, V_BASS };
    static const float LV[NT] = { 0.9f, 0.55f, 0.5f, 0.35f, 0.3f, 0.45f, 0.3f, 0.7f };
    g->ntr = NT;
    for (int t = 0; t < NT; t++) {
        Trk *k = &g->t[t];
        k->kind = GK_ONE; k->level = LV[t]; k->decay = t == 0 ? 0.62f : t == 7 ? 0.55f : 0.5f; k->tune = 0.5f; k->drive = t == 0 ? 0.55f : t == 7 ? 0.6f : 0.2f;
        for (int r = 0; r < NR; r++) { k->rv[r] = VK[t]; k->note[r] = 33; }
        for (int c = 0; c < NC; c++) { k->clip[c].bars = 1; pat(&k->clip[c], 0, P[t][c]); clip_mini(&k->clip[c], 0); }
    }
}

/* a deck group: A drums, B synth, C pad, D bass. Rows are notes over A minor. */
static void bank_deck(Grp *g, int side) {
    g->ntr = 4;
    static const char *KICK[NC] = { "X...X...X...X...", "X...X...X...X.x.", "X..x..X...X..x..", "X.......X.......", "X...X...X..xX...", "X..X..X..X..X.x.", "X...X...X...X...", "X.x.X...X.x.X..." };
    static const char *SNR[NC]  = { "....X.......X...", "....X.......X..x", "....X..x....X...", "........X.......", "....X...x...X.xx", ".x..X..x.x..X...", "....X.......XXXX", "....X.......X.X." };
    static const char *CHH[NC]  = { "..X...X...X...X.", "x.X.x.X.x.X.x.X.", "xxXxxxXxxxXxxxXx", "X.x.X.x.X.x.X.x.", "..X.x.X...X.x.Xx", "x.xXx.xXx.xXx.xX", "XxXxXxXxXxXxXxXx", "..x...x...x..xX." };
    static const char *OHH[NC]  = { "................", "......X.......X.", "..X.......X.....", "..............X.", "..X..X....X..X..", "X.......X.......", "..X.X.X.X.X.X.X.", "...........X...X" };
    static const char *SY[NC][NR] = {
        { "X.....X.........", "...X.......X....", "........X.....X.", ".............X.." },
        { "X.X.X.X.X.X.X.X.", "................", "................", "................" },
        { "X...............", "....X...........", "........X.......", "............X..." },
        { "X..X..X.........", "..........X..X..", "................", "......X........." },
        { "X.......X.......", "..X.......X.....", "....X.......X...", "......X.......X." },
        { "XxXx....XxXx....", "....XxXx....XxXx", "................", "................" },
        { "X..............X", "...X........X...", "......X..X......", "................" },
        { "X.X...X.X...X.X.", "................", "....X.......X...", "................" } };
    static const char *PD[NC][NR] = {
        { "X...............", "X...............", "X...............", "........X......." },
        { "X.......X.......", "X.......X.......", "X.......X.......", "................" },
        { "X...............", "........X.......", "X...............", "........X......." },
        { "X...X...X...X...", "................", "X...X...X...X...", "................" },
        { "X.......X.......", "X...............", "........X.......", "X.......X......." },
        { "X...............", "X...............", "................", "X..............." },
        { "X..X..X..X..X...", "X..X..X..X..X...", "................", "................" },
        { "X...............", "....X...........", "........X.......", "............X..." } };
    static const char *BS[NC][NR] = {
        { "X..X..X...X..X..", "................", "......X.........", "................" },
        { "..X...X...X...X.", "................", "................", "..............X." },
        { "X.......X.......", "...........X....", "................", "................" },
        { "X..X............", "........X..X....", "..............X.", "................" },
        { "..XX..XX..XX....", "............XX..", "................", "................" },
        { "X...X...X...X...", "................", "................", "................" },
        { "X.X.X.X.........", "........X.X.....", "............X.X.", "................" },
        { "X......X........", "................", "................", "..........X....." } };
    /* L and R get different chords so the two decks do not double each other */
    static const int8_t SYN[2][NR] = { { 69, 72, 76, 79 }, { 74, 77, 81, 84 } };        /* MIDI notes, all in A minor */
    static const int8_t PAN[2][NR] = { { 57, 60, 64, 67 }, { 62, 65, 69, 72 } };
    static const int8_t BAN[2][NR] = { { 33, 36, 40, 31 }, { 38, 41, 45, 36 } };
    for (int t = 0; t < 4; t++) {
        Trk *k = &g->t[t];
        k->decay = 0.5f; k->tune = 0.5f; k->drive = 0.1f;
        for (int c = 0; c < NC; c++) { memset(&k->clip[c], 0, sizeof k->clip[c]); k->clip[c].bars = 1; }
        switch (t) {
        case 0:
            k->kind = GK_DRUMS; k->level = 0.8f;
            k->rv[0] = V_KICK; k->rv[1] = V_SNARE; k->rv[2] = V_CH; k->rv[3] = V_OH;
            for (int c = 0; c < NC; c++) { pat(&k->clip[c], 0, KICK[c]); pat(&k->clip[c], 1, SNR[c]); pat(&k->clip[c], 2, CHH[c]); pat(&k->clip[c], 3, OHH[c]); }
            break;
        case 1:
            k->kind = GK_SYNTH; k->level = 0.45f; k->decay = 0.35f;
            k->base = 45;
            for (int c = 0; c < NC; c++) for (int r = 0; r < NR; r++) pat(&k->clip[c], SYN[side][r] - k->base, SY[c][r]);
            break;
        case 2:
            k->kind = GK_PAD; k->level = 0.35f;
            k->base = 45;
            for (int c = 0; c < NC; c++) for (int r = 0; r < NR; r++) pat(&k->clip[c], PAN[side][r] - k->base, PD[c][r]);
            break;
        default:
            k->kind = GK_BASS; k->level = 0.7f; k->drive = 0.25f; k->decay = 0.4f;
            k->base = 21;
            for (int c = 0; c < NC; c++) for (int r = 0; r < NR; r++) pat(&k->clip[c], BAN[side][r] - k->base, BS[c][r]);
        }
        for (int c = 0; c < NC; c++) clip_mini(&k->clip[c], k->base);
    }
}

static void voices_sync(Trk *k, int seed) {
    int g = seed / 8, t = seed % 8; const Snd *s = g < 2 && t < 4 ? &g_snd[g][t] : NULL;
    float drive = s && s->p[P_DON] < 0.5f ? 0 : k->drive, dr = 1.f + drive * 6.f;
    for (int r = 0; r < NV; r++) {
        Voice *v = &k->v[r];
        v->kind = k->base ? V_SYN : r < NR ? k->rv[r] : V_KICK; v->level = k->level; v->decay = k->decay; v->tune = k->tune; v->drive = drive;
        v->snd = s; if (v->kind == V_SYN) { v->dr = dr; v->dri = dr > 1.05f ? 1.f / tanhf(dr) : 1.f; }        /* DRIVE is heard at once on long notes */
        if (!v->rnd) v->rnd = 0x1234567u + seed * 7919u + r * 104729u;
    }
}

static void inst_load(void); static void inst_save_now(void);   /* INSTSAVE_V1 */
void groove_init(int rate) {
    inst_save_now();
    float *keep[NG]; for (int g = 0; g < NG; g++) keep[g] = G.g[g].ring;
    int keep_len = G.rate * 4;
    memset(&G, 0, sizeof G);
    for (int g = 0; g < NG; g++) if (keep[g] && keep_len == (rate > 0 ? rate : 48000) * 4) G.g[g].ring = keep[g]; else free(keep[g]);
    G.rate = rate > 0 ? rate : 48000; g_vrate = G.rate;
    G.free_bpm = 124; G.last_step = -1; G.seed = 0x4d4f4e4fu;
    for (int g = 0; g < 2; g++) for (int t = 0; t < 4; t++) { Snd *s = &g_snd[g][t]; s->type = t; snd_preset(s, 0); snd_alloc(s, G.rate); }
    bank_deck(&G.g[0], 0); bank_deck(&G.g[1], 1); bank_808(&G.g[2]);
    for (int g = 0; g < NG; g++) {
        Grp *p = &G.g[g];
        p->level = g == 2 ? 0.18f : 0.2f;   /* decks 3 / 4: fader 0.4 */ p->gain = 0.5f; p->eq[0] = p->eq[1] = p->eq[2] = 0.5f; p->filter = 0;
        p->glitch = g == 2 ? 0.65f : 0.3f; p->grnd = 0xC0FFEEu + g * 977u;
        p->rlen = G.rate * 4;
        if (!p->ring) p->ring = calloc((size_t)p->rlen, sizeof(float));
        for (int t = 0; t < NT; t++) { atomic_store(&p->t[t].play, -1); atomic_store(&p->t[t].want, -2); voices_sync(&p->t[t], g * 8 + t); }
    }
    kits_reapply();                                    /* BEATKITS_V1 */
    inst_load();                                       /* INSTSAVE_V1: sounds, scales and clips survive a new audio device */
}

/* ---- formulas --------------------------------------------------------- */
int groove_formula_g(int g, const char *f) {
    if (g < 0 || g >= NG) return 0;
    Grp *p = &G.g[g];
    int want[NT]; for (int t = 0; t < NT; t++) want[t] = -1;
    int n = 0;
    for (const char *s = f; *s; ) {
        while (*s == ' ' || *s == '+') s++;
        if (*s == '@' || !*s) break;
        char L = *s; if (L >= 'a' && L <= 'h') L -= 32;
        if (L < 'A' || L >= 'A' + p->ntr) { s++; continue; }
        s++;
        if (*s == '-') { want[L - 'A'] = -1; s++; n++; continue; }
        int c = atoi(s); while (*s >= '0' && *s <= '9') s++;
        if (c >= 1 && c <= NC) { want[L - 'A'] = c - 1; n++; }
    }
    if (!n) return 0;
    for (int t = 0; t < p->ntr; t++) atomic_store(&p->t[t].want, want[t]);
    snprintf(p->formula, sizeof p->formula, "%s", f);
    return n;
}
int groove_formula(const char *f) { return groove_formula_g(2, f); }
void groove_stop_g(int g) { if (g >= 0 && g < NG) for (int t = 0; t < G.g[g].ntr; t++) atomic_store(&G.g[g].t[t].want, -1); }
void groove_stop(void) { groove_stop_g(2); }
void groove_launch_g(int g, int t, int c) {
    if (g < 0 || g >= NG || t < 0 || t >= G.g[g].ntr) return;
    atomic_store(&G.g[g].t[t].want, c >= 0 && c < NC ? c : -1);
}
void groove_launch(int t, int c) { groove_launch_g(2, t, c); }
int  groove_playing_g(int g, int t) { return g >= 0 && g < NG && t >= 0 && t < G.g[g].ntr ? atomic_load(&G.g[g].t[t].play) : -1; }
int  groove_queued_g(int g, int t)  { return g >= 0 && g < NG && t >= 0 && t < G.g[g].ntr ? atomic_load(&G.g[g].t[t].want) : -2; }
int  groove_playing(int t) { return groove_playing_g(2, t); }
int  groove_bar(void) { return atomic_load(&G.bar); }
int  groove_ntracks(int g) { return g >= 0 && g < NG ? G.g[g].ntr : 0; }
double groove_beat(void) { return G.beat; }
float groove_vu(int g) { if (g < 0 || g >= NG) return 0; float v = G.g[g].vu; G.g[g].vu = 0; return v; }
int  groove_auto_on(int g) { return g >= 0 && g < NG ? G.g[g].autof : 0; }
int  groove_kind(int g, int t) { return g >= 0 && g < NG && t >= 0 && t < NT ? G.g[g].t[t].kind : 0; }
const char *groove_kind_name(int g, int t) { return GK_NAME[groove_kind(g, t)]; }
/* velocity of a clip's row / step, for drawing */
int groove_step(int g, int t, int c, int row, int step) {
    if (g < 0 || g >= NG || t < 0 || t >= NT || c < 0 || c >= NC || row < 0 || row >= NR || step < 0 || step >= 16) return 0;
    return G.g[g].t[t].clip[c].vel[row][step];
}
static uint32_t g_inst_dirty;
static uint8_t g_keep[2][4][NC][NS][NST];
static void clip_edited(int g, int t, int c) {
    Clip *k = &G.g[g].t[t].clip[c]; clip_mini(k, G.g[g].t[t].base);
    if (g < 2) { k->own = 1; k->remixed = 0; g_inst_dirty = SDL_GetTicks() | 1; }
}
void groove_step_toggle(int g, int t, int c, int row, int step) {
    if (g < 0 || g >= NG || t < 0 || t >= NT || c < 0 || c >= NC || row < 0 || row >= NR || step < 0 || step >= 16) return;
    uint8_t *v = &G.g[g].t[t].clip[c].vel[row][step];
    *v = *v ? 0 : 110; clip_edited(g, t, c);
}
int  groove_clip_used(int g, int t, int c) {
    return g >= 0 && g < NG && t >= 0 && t < NT && c >= 0 && c < NC && G.g[g].t[t].clip[c].n > 0;
}

/* the formula from the clips playing (queued = 0) or what comes next (queued = 1) */
void groove_formula_text_g(int g, int queued, char *b, int n) {
    b[0] = 0; if (g < 0 || g >= NG) return;
    int any = 0, diff = 0;
    for (int t = 0; t < G.g[g].ntr; t++) {
        int p = atomic_load(&G.g[g].t[t].play), w = atomic_load(&G.g[g].t[t].want);
        int c = queued ? (w != -2 ? w : p) : p;
        if (queued && w != -2 && w != p) diff = 1;
        if (c < 0) continue;
        int l = (int)strlen(b); snprintf(b + l, n - l, "%s%c%d", any ? "+" : "", 'A' + t, c + 1); any = 1;
    }
    if (queued && !diff) b[0] = 0;
}
const char *groove_formula_text(void) { return G.g[2].formula; }

/* ---- parameters (names for a later modulation matrix) -----------------
 * "level" (808 bus), "L.level", "808.gain", "808.hi|mid|low", "808.filter",
 * "808.A.decay" (track params: level decay tune drive; on L / R also the names in SND_ID), also "A.decay" = 808 */
static float *param_ptr(const char *id, float *lo, float *hi) {
    *lo = 0; *hi = 1;
    int g = 2; const char *p = id;
    if (!strncmp(p, "L.", 2)) { g = 0; p += 2; } else if (!strncmp(p, "R.", 2)) { g = 1; p += 2; } else if (!strncmp(p, "808.", 4)) { g = 2; p += 4; }
    Grp *q = &G.g[g];
    if (!strcmp(p, "level")) return &q->level;
    if (!strcmp(p, "gain")) return &q->gain;
    if (!strcmp(p, "hi")) return &q->eq[0];
    if (!strcmp(p, "mid")) return &q->eq[1];
    if (!strcmp(p, "low")) return &q->eq[2];
    if (!strcmp(p, "filter")) { *lo = -1; return &q->filter; }
    if (!strcmp(p, "glitch")) return &q->glitch;
    if (!strcmp(p, "dry")) return &q->dry;   /* DRYWET_V1 */
    if (strlen(p) > 2 && p[1] == '.' && p[0] >= 'A' && p[0] < 'A' + q->ntr) {
        Trk *k = &q->t[p[0] - 'A']; const char *s = p + 2;
        if (!strcmp(s, "level")) return &k->level;
        if (!strcmp(s, "decay")) return &k->decay;
        if (!strcmp(s, "tune")) return &k->tune;
        if (!strcmp(s, "drive")) return &k->drive;
        if (g < 2) for (int i = 0; i < P_N; i++) if (!strcmp(s, SND_ID[i])) return &g_snd[g][p[0] - 'A'].p[i];   /* RACK_V1 */
    }
    return NULL;
}
int groove_param_set(const char *id, float v) {
    float lo, hi; float *p = param_ptr(id, &lo, &hi);
    if (!p) return 0;
    *p = v < lo ? lo : v > hi ? hi : v;
    if ((id[0] == 'L' || id[0] == 'R') && strlen(id) > 4 && id[3] == '.') g_inst_dirty = SDL_GetTicks() | 1;   /* INSTSAVE_V1 */
    for (int g = 0; g < NG; g++) for (int t = 0; t < G.g[g].ntr; t++) voices_sync(&G.g[g].t[t], g * 8 + t);
    return 1;
}
float groove_param_get(const char *id) { float lo, hi; float *p = param_ptr(id, &lo, &hi); return p ? *p : 0; }

/* ======================================================================
 *  audio
 * ====================================================================== */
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
static int group_live(const Grp *p) {
    for (int t = 0; t < p->ntr; t++) {
        if (atomic_load_explicit(&p->t[t].play, memory_order_relaxed) >= 0 || atomic_load_explicit(&p->t[t].want, memory_order_relaxed) >= 0) return 1;
        for (int r = 0; r < NV; r++) if (p->t[t].v[r].on) return 1;
        if (atomic_load_explicit(&p->t[t].aud, memory_order_relaxed)) return 1;
    }
    return p->fxring;                                  /* RACK_V1: echoes still to fade out */
}

/* once per sub-block, before the decks: advance the shared clock and note
 * where in the block each 1/16 step starts */
void groove_block_begin(int n, const double *ph, const float *gain) {
    G.nev = 0;
    int any = 0; for (int g = 0; g < NG; g++) any |= group_live(&G.g[g]);
    G.any = any;
    int k = lead_deck(gain);
    if (!any && k < 0) { G.locked = 0; return; }
    double bpm = G.free_bpm;
    if (k >= 0 && ph[k] > -1e8) {
        Deck *d = &g_eng.deck[k];
        bpm = deck_bpm(d); G.free_bpm = bpm;
        double e = ph[k] - G.beat, ef = e - floor(e + 0.5);
        if (!G.locked) { G.beat = ph[k] - 1e-6; G.locked = 1; G.last_step = (int)floor(G.beat * 4) - 1; }
        else if (hyper_pending(k) == 0 && !d->loop_on && fabs(ef) < 0.2) G.beat += ef * 0.05;
    } else G.locked = 0;
    double inc = bpm / 60.0 / G.rate;
    G.cur_bpm = bpm;
    double b0 = G.beat;
    G.blk0 = b0; G.binc = inc;
    G.beat += inc * n;
    int s1 = (int)floor(G.beat * 4);
    while (G.last_step < s1 && G.nev < 8) {
        G.last_step++;
        double at = (G.last_step / 4.0 - b0) / inc;
        int off = at < 0 ? 0 : at >= n ? n - 1 : (int)at;
        G.ev_off[G.nev] = off; G.ev_step[G.nev] = ((G.last_step % 16) + 16) % 16; G.ev_abs[G.nev] = G.last_step; G.nev++;
        if (G.ev_step[G.nev - 1] == 0) {                /* a bar starts: queued clips take over in every group */
            for (int g = 0; g < NG; g++) for (int t = 0; t < G.g[g].ntr; t++) {
                int w = atomic_exchange(&G.g[g].t[t].want, -2);
                if (w != -2 && w != atomic_exchange(&G.g[g].t[t].play, w)) atomic_store(&G.g[g].t[t].start, G.last_step);   /* a new clip starts at its first bar */
            }
            atomic_fetch_add(&G.bar, 1);
            for (int g = 0; g < NG; g++) G.g[g].burst *= 0.4f;   /* the post-drop burst fades bar by bar */
        }
    }
}


/* ---- GLITCH_V1: "musica descompuesta" ---------------------------------
 * The group's sound goes through a ring buffer. On a 1/16 step, a seeded
 * coin (weighted by `glitch`, more at the end of bars and phrases) picks a
 * break for the next 1-4 steps: STUTTER (repeat 1/2, 1/4 or 1/8 of a step,
 * sometimes pitching up or down), REVERSE (the last step backwards), CRUSH
 * (few bits + sample hold), TAPESTOP (slows to a halt), GATE (1/32 chops),
 * SKIP (a scratch-like jump back half a beat). Always on the grid, so the
 * groove holds; every change fades over 2 ms. */
enum { GL_NONE, GL_STUTTER, GL_REVERSE, GL_CRUSH, GL_TAPESTOP, GL_GATE, GL_SKIP };
static unsigned grnd(Grp *p) { p->grnd ^= p->grnd << 13; p->grnd ^= p->grnd >> 17; p->grnd ^= p->grnd << 5; return p->grnd; }
static void glitch_decide(Grp *p, int step) {
    if (p->gleft > 0 || !p->ring) return;
    float amt = p->glitch + p->burst; if (amt > 1) amt = 1;
    if (amt <= 0.01f) return;
    int bar = atomic_load_explicit(&G.bar, memory_order_relaxed);
    float w = 0.08f + 0.25f * (step >= 12) + 0.2f * (step == 14 || step == 15) + 0.25f * ((bar % 4) == 3 && step >= 8);
    if ((grnd(p) % 1000) / 1000.f > w * amt * 1.6f) return;
    double sl = G.rate * 60.0 / (G.cur_bpm > 1 ? G.cur_bpm : 124) / 4;     /* one step, samples */
    unsigned r = grnd(p);
    int mode = 1 + (int)(r % 6), steps = 1 + (int)((r >> 4) % (amt > 0.6f ? 4 : 2));
    if (step + steps > 16) steps = 16 - step;
    p->gmode = mode; p->gleft = (int)(steps * sl); p->gcount = 0; p->gfade = 0;
    p->grate = 1; p->gdrate = 0;
    switch (mode) {
    case GL_STUTTER: {
        static const float DIV[3] = { 0.5f, 0.25f, 0.125f };
        p->glen = (int)(sl * DIV[(r >> 8) % 3]); if (p->glen < 64) p->glen = 64;
        p->gslice = (p->w - p->glen + p->rlen) % p->rlen; p->gr = 0;   /* repeat what just played */
        int pr = (int)((r >> 12) % 4);                 /* 0, 1 flat; 2 up; 3 down */
        if (pr == 2) p->gdrate = 1.0 / p->gleft; else if (pr == 3) p->gdrate = -0.5 / p->gleft;
        break; }
    case GL_REVERSE: p->gslice = p->w; p->gr = 0; p->glen = (int)sl; break;
    case GL_CRUSH: p->gbits = 3 + (int)((r >> 8) % 4); p->ghold = 4 + (int)((r >> 12) % 12); break;
    case GL_TAPESTOP: p->gslice = p->w; p->gr = 0; p->grate = 1; p->gdrate = -1.0 / p->gleft; break;
    case GL_GATE: p->glen = (int)(sl / 2); if (p->glen < 32) p->glen = 32; break;
    case GL_SKIP: p->gslice = (p->w - (int)(sl * 2) + p->rlen) % p->rlen; p->gr = 0; break;
    }
}
static inline float ring_at(const Grp *p, double i) {
    int a = (int)floor(i); float f = (float)(i - a);
    a %= p->rlen; if (a < 0) a += p->rlen;
    int b = a + 1 == p->rlen ? 0 : a + 1;
    return p->ring[a] + (p->ring[b] - p->ring[a]) * f;
}
static inline float glitch_tick(Grp *p, float x) {
    if (!p->ring) return x;
    p->ring[p->w] = x;
    int w = p->w; p->w = p->w + 1 == p->rlen ? 0 : p->w + 1;
    if (p->gleft <= 0) {
        if (p->gmode) { p->gfade -= 1.f / 96.f; if (p->gfade <= 0) { p->gmode = 0; p->gfade = 0; } }
        else return x;
    } else { p->gleft--; if (p->gfade < 1) p->gfade += 1.f / 96.f; }
    float y = x;
    switch (p->gmode) {
    case GL_STUTTER: {
        y = ring_at(p, p->gslice + fmod(p->gr, p->glen));
        float pos = (float)fmod(p->gr, p->glen), e = pos < 32 ? pos / 32 : pos > p->glen - 32 ? (p->glen - pos) / 32 : 1;
        y *= e; p->gr += p->grate; p->grate += p->gdrate; if (p->grate < 0.25) p->grate = 0.25;
        break; }
    case GL_REVERSE: {
        double i = p->gslice - 1 - fmod(p->gr, p->glen); y = ring_at(p, i); p->gr += 1;
        break; }
    case GL_CRUSH: {
        if (p->gcount++ % p->ghold == 0) { float q = (float)(1 << p->gbits); p->gsh = floorf(x * q) / q; }
        y = p->gsh;
        break; }
    case GL_TAPESTOP: {
        y = ring_at(p, p->gslice + p->gr) * (float)(p->grate > 0.05 ? 1 : p->grate * 20);
        p->gr += p->grate; p->grate += p->gdrate; if (p->grate < 0) p->grate = 0;
        break; }
    case GL_GATE: y = (p->gcount++ / p->glen) % 2 ? 0 : x; break;
    case GL_SKIP: y = ring_at(p, p->gslice + p->gr); p->gr += 1; break;
    }
    (void)w;
    return x + (y - x) * p->gfade;
}

/* SCALE_V1: play semitone row r of a melodic track, moved to the nearest note of the scale */
static int row_midi(int g, int t, int semi);
static void trk_note(Trk *k, int midi, float vel) {
    Voice *b = NULL;
    for (int i = 0; i < NV && !b; i++) if (k->v[i].on && k->v[i].note == midi) b = &k->v[i];
    for (int i = 0; i < NV && !b; i++) if (!k->v[i].on) b = &k->v[i];
    if (!b) { b = &k->v[0]; for (int i = 1; i < NV; i++) if (k->v[i].t > b->t) b = &k->v[i]; }      /* all busy: the oldest */
    b->note = midi; voice_trig(b, vel, midi);
}
static inline void trk_trig(Trk *k, int r, float vel) {
    const GrooveSmp *s = r == 0 ? atomic_load_explicit(&k->smp, memory_order_acquire) : NULL;
    if (s) voice_trig_smp(&k->v[r], vel, s); else voice_trig(&k->v[r], vel, k->note[r]);
}
/* RACK_V1: a drum hit of deck group g; the LFO's pitch is taken at the hit */
static void drum_trig(int g, Trk *k, int r, float vel, double beat) {
    float tune = k->v[r].tune, d = g < 2 ? snd_depth(&g_snd[g][0], PT_PITCH) : 0;
    if (d > 0) k->v[r].tune = tune + d * d * 0.5f * snd_lfo(&g_snd[g][0], beat);
    trk_trig(k, r, vel); k->v[r].tune = tune;
}
static void step_fire(Grp *p, int step, int abs16) {
    int g = (int)(p - G.g); (void)step;
    for (int t = 0; t < p->ntr; t++) {
        int c = atomic_load_explicit(&p->t[t].play, memory_order_relaxed);
        if (c < 0) continue;
        const Clip *cl = &p->t[t].clip[c];
        int len = 16 * cl->bars; step = (abs16 - atomic_load_explicit(&p->t[t].start, memory_order_relaxed)) % len; if (step < 0) step += len;
        if (p->t[t].base) {
            for (int r = 0; r < NS; r++) if (cl->vel[r][step]) trk_note(&p->t[t], row_midi(g, t, r), cl->vel[r][step] / 127.f);
            continue;
        }
        for (int r = 0; r < NR; r++) if (cl->vel[r][step]) {
            drum_trig(g, &p->t[t], r, cl->vel[r][step] / 127.f, abs16 / 4.0);
            if (p == &G.g[2] && t == 3 && p->t[4].v[0].on && p->t[4].v[0].smp) p->t[4].v[0].k[0] = ekf(0.008f, 1.f / g_vrate);   /* the closed hat chokes the open one */
        }
    }
}

static inline float onepole(float *z, float x, float a) { *z += a * (x - *z); return *z; }

/* render group g, added to o[2n]. Deck groups go inside the deck channel
 * (call after the deck's gain stage); the 808 has its own strip and goes
 * to the master. */
void groove_group_render(int g, float *o, int n) {
    if (g < 0 || g >= NG || !G.any) return;
    Grp *p = &G.g[g];
    if (!group_live(p)) return;
    float inv = 1.f / G.rate;
    int e = 0;
    float gl = p->level * powf(4.f, p->gain - 0.5f);              /* DECK34_V1: gain on every group */
    int playing = 0; for (int t = 0; t < p->ntr; t++) playing |= atomic_load_explicit(&p->t[t].play, memory_order_relaxed) >= 0;
    if (!playing && p->gleft > 0) p->gleft = 0;                     /* clips stopped: no glitch replays the past */
    float aL = 1 - expf(-6.2831853f * 250.f * inv), aH = 1 - expf(-6.2831853f * 2500.f * inv);
    float gH = 0, gM = 0, gLo = 0;
    gH = eq_band_gain(p->eq[0]); gM = eq_band_gain(p->eq[1]); gLo = eq_band_gain(p->eq[2]);
    float fa = 0; int fmode = 0;
    if (fabsf(p->filter) > 0.02f) {
        fmode = p->filter < 0 ? -1 : 1;                 /* - low-pass, + high-pass */
        float hz = fmode < 0 ? 18000.f * powf(150.f / 18000.f, -p->filter) : 20.f * powf(4000.f / 20.f, p->filter);
        fa = 1 - expf(-6.2831853f * hz * inv);
    }
    for (int t = 0; t < p->ntr; t++) {                  /* INST_V1: audition a row */
        int a = atomic_exchange_explicit(&p->t[t].aud, 0, memory_order_relaxed);
        if (a > 0 && a <= (p->t[t].base ? NS : NR)) { if (p->t[t].base) trk_note(&p->t[t], row_midi(g, t, a - 1), 0.9f); else trk_trig(&p->t[t], a - 1, 0.9f); p->sgone = 0; p->ahold = G.rate * 2; }
    }
    int aud_only = p->ahold > 0; if (p->ahold > 0) p->ahold -= n;
    float pk = 0;
    for (int i = 0; i < n; i++) {
        while (e < G.nev && G.ev_off[e] <= i) { if (playing) glitch_decide(p, G.ev_step[e]); step_fire(p, G.ev_step[e], G.ev_abs[e]); e++; }
        float y = 0;
        for (int t = 0; t < p->ntr; t++) {
            if (g < 2) snd_advance(&g_snd[g][t], G.blk0 + G.binc * i, G.binc, G.rate);
            float x = 0; for (int r = 0; r < NV; r++) if (p->t[t].v[r].on) x += voice_tick(&p->t[t].v[r], inv);
            y += g < 2 ? snd_fx(&g_snd[g][t], x) : x;                       /* RACK_V1 */
        }
        if (!playing && !aud_only) { p->sgone += inv / 0.12f; if (p->sgone > 1) p->sgone = 1; } else p->sgone = 0;   /* stopped: tails fade out in 120 ms */
        { float yw = glitch_tick(p, y); y = yw + (y - yw) * p->dry; }   /* DRYWET_V1 */
        y = y * gl * (1 - p->sgone);                    /* GLITCH_V1; the level after it, so a fader at 0 is silence */
        {
            float lo = onepole(&p->lo_z[0], y, aL), hi = y - onepole(&p->hi_z[0], y, aH), mid = y - lo - hi;
            y = lo * gLo + mid * gM + hi * gH;
            if (fmode < 0) y = onepole(&p->f2[0], onepole(&p->f1[0], y, fa), fa);
            else if (fmode > 0) { float l1 = onepole(&p->f1[0], y, fa); y = y - l1; }
        }
        o[2 * i] += y; o[2 * i + 1] += y;
        float a = fabsf(y); if (a > pk) pk = a;
    }
    if (pk > p->vu) p->vu = pk;
    p->fxring = g < 2 && p->sgone < 1;
    if (!playing && p->sgone >= 1) for (int t = 0; t < p->ntr; t++) {
        for (int r = 0; r < NV; r++) p->t[t].v[r].on = 0;
        if (g < 2) snd_silence(&g_snd[g][t]);
    }
}

/* v1 entry point, kept for callers: the 808 alone */
void groove_render(float *o, int n, const double *ph, const float *gain) {
    groove_block_begin(n, ph, gain);
    groove_group_render(2, o, n);
}

/* ======================================================================
 *  control thread: auto formulas + auto hyperedits
 * ====================================================================== */
static unsigned rnd(void) { G.seed ^= G.seed << 13; G.seed ^= G.seed >> 17; G.seed ^= G.seed << 5; return G.seed; }
static unsigned fhash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }

void groove_auto_g(int g, int on) {
    if (g < 0 || g >= NG) return;
    G.g[g].autof = on; G.g[g].auto_last_bar = atomic_load(&G.bar);
    char cur[64]; groove_formula_text_g(g, 0, cur, sizeof cur);
    if (on && !cur[0]) groove_formula_g(g, g == 2 ? "A1+D1+H1" : "A1+D1");
}
void groove_room_auto(int g, int on) { if (g >= 0 && g < NG) { G.g[g].autof = on; G.g[g].auto_last_bar = atomic_load(&G.bar); } }   /* ROOM_V1: a guest only shows it */
void groove_auto(int on, unsigned seed) { if (seed) G.seed = seed; groove_auto_g(2, on); }
void hyper_auto(int on) { G.autoh = on; G.autoh_last_bar = atomic_load(&G.bar); }

static void auto_mutate(int g) {
    Grp *p = &G.g[g];
    p->auto_n++;
    if (g == 2 && p->auto_n % 4 == 3) {               /* BREAK: kick and bass out, hats and claps keep going */
        char b[64]; snprintf(b, sizeof b, "C%d+D%d+E%d", 1 + (int)(rnd() % NC), 1 + (int)(rnd() % NC), 1 + (int)(rnd() % NC));
        groove_formula_g(g, b); od2_log("groove: 808 break %s", b);
        return;
    }
    if (g == 2 && p->auto_n % 4 == 0) {               /* DROP: everything back on the bar, with a glitch burst */
        char b[64]; snprintf(b, sizeof b, "A%d+B%d+D%d+F%d+H%d", 1 + (int)(rnd() % 3), 1 + (int)(rnd() % NC), 1 + (int)(rnd() % NC), 1 + (int)(rnd() % NC), 1 + (int)(rnd() % NC));
        groove_formula_g(g, b); p->burst = 0.8f; od2_log("groove: 808 drop %s", b);
        return;
    }
    int c[NT]; for (int t = 0; t < NT; t++) c[t] = t < p->ntr ? atomic_load(&p->t[t].play) : -1;
    char out[64];
    for (int tries = 0; tries < 12; tries++) {
        int n2[NT]; memcpy(n2, c, sizeof n2);
        int changes = 1 + (int)(rnd() % 2);
        for (int j = 0; j < changes; j++) {
            int t = (int)(rnd() % p->ntr);
            if (t == 0 && n2[0] >= 0 && rnd() % 4) t = 1 + (int)(rnd() % (p->ntr - 1));   /* the beat changes less */
            int r = (int)(rnd() % (NC + 2));
            n2[t] = r >= NC ? -1 : r;
        }
        int floor_t = g == 2 ? 7 : 3;
        if (n2[0] < 0 && n2[floor_t] < 0) n2[0] = 0;
        out[0] = 0; int any = 0;
        for (int t = 0; t < p->ntr; t++) if (n2[t] >= 0) { int l = (int)strlen(out); snprintf(out + l, sizeof out - l, "%s%c%d", any ? "+" : "", 'A' + t, n2[t] + 1); any = 1; }
        unsigned h = fhash(out); int seen = 0;
        for (int i = 0; i < p->nhist; i++) if (p->hist[i] == h) seen = 1;
        if (!seen || tries == 11) {
            if (p->nhist < 8) p->hist[p->nhist++] = h; else { memmove(p->hist, p->hist + 1, 7 * sizeof *p->hist); p->hist[7] = h; }
            groove_formula_g(g, out);
            od2_log("groove: %s formula %s", g == 2 ? "808" : g ? "R" : "L", out);
            return;
        }
    }
}

static void auto_gesture(int bar) {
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

#include "groove_inst.inc"   /* SCALE_V1, LONGCLIP_V1, INSTSAVE_V1 */

void groove_tick(void) {
    if (room_guest()) return;                          /* ROOM_V1: the host changes and saves */
    if (g_inst_dirty && SDL_GetTicks() - g_inst_dirty > 1500) inst_save_now();   /* once the hand rests */
    int bar = atomic_load(&G.bar);
    for (int g = 0; g < NG; g++) {
        Grp *p = &G.g[g];
        if (p->autof && bar - p->auto_last_bar >= 8) { p->auto_last_bar = bar; auto_mutate(g); }
    }
    if (G.autoh && bar != G.autoh_last_bar) { G.autoh_last_bar = bar; auto_gesture(bar); }
}

/* ---- TABS_V1: helpers for the 808 / LIVE tabs ---------------------------- */
void groove_variation(int g) { if (g >= 0 && g < NG) auto_mutate(g); }
int  hyper_auto_on(void) { return G.autoh; }
void groove_step_set(int g, int t, int c, int row, int step, int vel) {
    if (g < 0 || g >= NG || t < 0 || t >= NT || c < 0 || c >= NC || row < 0 || row >= NR || step < 0 || step >= 16) return;
    G.g[g].t[t].clip[c].vel[row][step] = (uint8_t)(vel < 0 ? 0 : vel > 127 ? 127 : vel); clip_edited(g, t, c);
}
void groove_clip_clear(int g, int t, int c) {
    if (g < 0 || g >= NG || t < 0 || t >= NT || c < 0 || c >= NC) return;
    memset(G.g[g].t[t].clip[c].vel, 0, sizeof G.g[g].t[t].clip[c].vel); clip_edited(g, t, c);
}
/* REMIX_V1: a variation of the clips playing in group g, in place: some
 * off-beat steps flip, a row may shift by one 16th; downbeats stay. */
void groove_remix_g(int g) {
    if (g < 0 || g >= NG) return;
    Grp *p = &G.g[g];
    for (int t = 0; t < p->ntr; t++) {
        int c = atomic_load(&p->t[t].play); if (c < 0) continue;
        Clip *k = &p->t[t].clip[c];
        int len = 16 * k->bars;
        if (g < 2 && k->own && !k->remixed) { memcpy(g_keep[g][t][c], k->vel, sizeof k->vel); k->remixed = 1; }      /* the clip the user wrote is what gets saved */
        for (int r = 0; r < (p->t[t].base ? NS : NR); r++) {
            int any = 0; for (int s = 0; s < len; s++) any |= k->vel[r][s];
            if (!any) continue;
            if (rnd() % 4 == 0 && !(t == 0 && r == 0)) {          /* shift the row by one 16th */
                uint8_t tmp = k->vel[r][len - 1]; memmove(&k->vel[r][1], &k->vel[r][0], len - 1); k->vel[r][0] = tmp;
            }
            int flips = k->bars * (1 + (int)(rnd() % 3));
            for (int i = 0; i < flips; i++) {
                int s = (int)(rnd() % len); if (s % 4 == 0) s++;      /* never a downbeat */
                k->vel[r][s] = k->vel[r][s] ? 0 : (uint8_t)(rnd() % 2 ? 90 : 120);
            }
        }
        clip_mini(k, p->t[t].base);
    }
    p->burst = 0.35f;                                         /* a little glitch on the change */
}

/* BEATKITS_V1: a sampled track starts from the sound as recorded (PITCH 0, DECAY 100, no drive);
 * swapping one sample for another keeps what the user dialled in;
 * going back to the synth brings back its own three values. */
void groove_sample_set(int t, GrooveSmp *s) {
    if (t < 0 || t >= NT) return;
    Trk *k = &G.g[2].t[t];
    if (s && !k->sampled) { k->syn[0] = k->decay; k->syn[1] = k->tune; k->syn[2] = k->drive; }
    if (s && !k->sampled) { k->decay = 1; k->tune = 0.5f; k->drive = 0; }
    else if (!s && k->sampled) { k->decay = k->syn[0]; k->tune = k->syn[1]; k->drive = k->syn[2]; }
    k->sampled = s != NULL;
    voices_sync(k, 16 + t);
    atomic_store_explicit(&k->smp, s, memory_order_release);
}
/* INST_V1: the step under the playhead (0..15) */
int groove_cur_step(void) { int s = G.last_step % 16; return s < 0 ? s + 16 : s; }
void groove_audition(int g, int t, int r) {
    if (g < 0 || g >= NG || t < 0 || t >= NT || r < 0 || r >= NS) return;
    atomic_store(&G.g[g].t[t].aud, r + 1);
}
const char *groove_row_name(int g, int t, int r, char *b, int n) {
    static const char *DR[4] = { "KICK", "SNARE", "HAT", "OPEN HAT" };
    static const char *NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (g < 0 || g >= NG || t < 0 || t >= NT || r < 0 || r >= NR) { snprintf(b, n, "-"); return b; }
    if (groove_kind(g, t) == 0) snprintf(b, n, "%s", r < 4 ? DR[r] : "PERC");
    else { int m = G.g[g].t[t].note[r]; snprintf(b, n, "%s%d", NN[((m % 12) + 12) % 12], m / 12 - 1); }
    return b;
}

/* ROOM_V1: clips between MONOLITHs: [group][track][clip][bars] then (row, step, velocity) */
unsigned groove_room_hash(int g, int t, int c) {
    const Clip *k = &G.g[g].t[t].clip[c]; uint64_t h = 1469598103934665603ull ^ (uint64_t)k->bars, w;
    for (size_t i = 0; i + 8 <= sizeof k->vel; i += 8) { memcpy(&w, (const uint8_t *)k->vel + i, 8); h = (h ^ w) * 1099511628211ull; h ^= h >> 29; }
    return (unsigned)(h ^ h >> 32);
}
int groove_room_pack(int g, int t, int c, uint8_t *b, int cap) {
    const Clip *k = &G.g[g].t[t].clip[c]; int n = 0; if (cap < 5) return 0;
    b[n++] = (uint8_t)g; b[n++] = (uint8_t)t; b[n++] = (uint8_t)c; b[n++] = (uint8_t)k->bars; b[n++] = 0;
    for (int r = 0; r < NS; r++) for (int s = 0; s < NST; s++) if (k->vel[r][s]) { if (n + 3 > cap) return 0; b[n++] = (uint8_t)r; b[n++] = (uint8_t)s; b[n++] = k->vel[r][s]; }
    return n;
}
void groove_room_unpack(const uint8_t *b, int n) {
    if (n < 5 || b[0] >= NG || b[1] >= NT || b[2] >= NC || (b[3] != 1 && b[3] != 2 && b[3] != 4 && b[3] != 8)) return;
    static uint8_t v[NS][NST]; memset(v, 0, sizeof v);
    for (int i = 5; i + 3 <= n; i += 3) if (b[i] < NS && b[i + 1] < NST) v[b[i]][b[i + 1]] = b[i + 2] & 127;
    Clip *k = &G.g[b[0]].t[b[1]].clip[b[2]]; memcpy(k->vel, v, sizeof v); k->bars = b[3];
    if (room_guest()) clip_mini(k, G.g[b[0]].t[b[1]].base); else clip_edited(b[0], b[1], b[2]);
}
void groove_room_stash(int on) {                       /* a guest's own clips wait here */
    static Clip *mine;
    if (on) {
        if (g_inst_dirty) inst_save_now();
        if (!mine) mine = malloc(sizeof(Clip) * NG * NT * NC);
        for (int i = 0; mine && i < NG * NT * NC; i++) mine[i] = G.g[i / 64].t[i / 8 % 8].clip[i % 8];
    } else if (mine) {
        for (int i = 0; i < NG * NT * NC; i++) G.g[i / 64].t[i / 8 % 8].clip[i % 8] = mine[i];
        free(mine); mine = NULL; g_inst_dirty = 0;
    }
}
