/* SAMPLER_V1: the SAMPLER tab's sound. A part of the song on a deck plays
 * as a granular cloud, then a filter and an echo, on the master (not on the
 * crossfader). Eight macros move several parameters each.
 *
 * Parts: with two or more hot cues on the deck, the parts are the stretches
 * between them (CUE 1, CUE 2, ...). Without them the song is cut in seven
 * equal parts named by position (INTRO .. OUTRO) -- a guess, not an analysis.
 *
 * Threads: the UI writes the parameters (plain floats) and swaps the track
 * pointer; the audio thread reads them once per block. A replaced track is
 * released on the next change, long after the audio thread let go of it. */
#include "od2.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define SG_MAX   48
#define ECHO_S   4

typedef struct { int on; double pos; double step; int len, age; } Grain;

static struct {
    int rate;
    Track *_Atomic trk;          /* the part's song (one reference held) */
    Track *old;                  /* released on the next change */
    _Atomic int k, sec;          /* deck, part (-1: stopped) */
    double s0, s1;               /* part, frames */
    float  bpm;
    /* engine state (audio thread) */
    double ph; double spawn; float fade;
    Grain  g[SG_MAX];
    unsigned rnd;
    float  lp[2], bp[2];
    float *echo; int epos;
    float  vu;
} S;

/* parameters (the UI shows them; macros set them) */
static float P_pos = 0.0f, P_len = 1, P_pitch = 0, P_grain = 90, P_dens = 16, P_spray = 0.1f,
             P_cut = 1200, P_res = 0.3f, P_fmix = 0.7f, P_etime = 0.75f, P_fb = 0.55f, P_width = 0.25f, P_emix = 0.35f;
static float P_dw = 1;   /* DRYWET_V1 (Monton 12-25 "le hace falta un drywet al sampler"): 0 = the grain cloud alone, 1 = all through filter + echo (as before) */
static int   P_rev = 0, P_type = 1;   /* type 0 LP, 1 HP, 2 BP */
static float g_mac[8] = { 0.62f, 0.38f, 0.40f, 0.50f, 0.35f, 0.55f, 0.25f, 0.45f };

static const float LENS[6] = { 0.25f, 0.5f, 1, 2, 4, 8 };
static const float ETIM[6] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1 };
static void macros_apply(void) {
    float *m = g_mac;
    P_grain = 40 + m[0] * 260;  P_dens = 4 + m[0] * 36;                 /* 1 THICK */
    P_cut = 200.f * powf(80.f, m[1]);                                    /* 2 BRIGHT */
    P_spray = m[2] * 0.8f;      P_pos = m[2];                            /* 3 CLOUD */
    P_pitch = roundf((m[3] - 0.5f) * 24);                                /* 4 PITCH */
    P_res = m[4] * 0.9f;        P_fmix = fminf(1, m[4] * 2);             /* 5 FILTER */
    P_emix = m[5] * 0.7f;       P_fb = 0.2f + m[5] * 0.65f;              /* 6 ECHO */
    P_etime = ETIM[(int)fminf(5, m[6] * 6)]; P_width = m[6];             /* 7 AIR */
    P_len = LENS[(int)fminf(5, m[7] * 6)];                               /* 8 DECAY */
}
float sampler_macro_get(int i) { return i == 8 ? P_dw : i >= 0 && i < 8 ? g_mac[i] : 0; }   /* 8 = DRY / WET */
void  sampler_macro_set(int i, float v) { if (i == 8) { P_dw = v < 0 ? 0 : v > 1 ? 1 : v; return; } if (i < 0 || i >= 8) return; g_mac[i] = v < 0 ? 0 : v > 1 ? 1 : v; macros_apply(); }
int   sampler_macro_moves(int i) { (void)i; return 2; }   /* every macro moves two parameters */

/* ---- parts ---------------------------------------------------------- */
static int64_t trk_frames(const Track *t) {
    if (!t) return 0;
    if (atomic_load(&((Track *)t)->decode_state) == 1) return t->total_frames;
    return atomic_load(&((Track *)t)->frames_ready);
}
static int cues_sorted(const Deck *d, double *c) {
    int n = 0;
    for (int q = 0; q < 4; q++) if (d->hot[q] >= 0) c[n++] = d->hot[q];
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && c[j] < c[j - 1]; j--) { double x = c[j]; c[j] = c[j - 1]; c[j - 1] = x; }
    return n;
}
int sampler_parts(int k, int *by_cues) {
    const Deck *d = &g_eng.deck[k & 1];
    double c[4]; int n = d->track ? cues_sorted(d, c) : 0;
    if (by_cues) *by_cues = n >= 2;
    return n >= 2 ? n : 7;
}
const char *sampler_part_name(int k, int i, char *b, int n) {
    static const char *NM[7] = { "INTRO", "VERSE", "HOOK", "BREAK", "DROP", "HOOK 2", "OUTRO" };
    int cues; sampler_parts(k, &cues);
    if (cues) snprintf(b, n, "CUE %d", i + 1); else snprintf(b, n, "%s", i >= 0 && i < 7 ? NM[i] : "-");
    return b;
}
static void part_range(int k, int i, double *s0, double *s1) {
    const Deck *d = &g_eng.deck[k & 1];
    double tot = (double)trk_frames(d->track), c[4]; int n = cues_sorted(d, c);
    if (n >= 2) { *s0 = c[i]; *s1 = i + 1 < n ? c[i + 1] : tot; }
    else { *s0 = tot * i / 7; *s1 = tot * (i + 1) / 7; }
    if (*s1 > tot) *s1 = tot;
    if (*s1 - *s0 < 4096) *s1 = *s0 + 4096;
}

/* ---- control (UI thread) ---------------------------------------------- */
void sampler_play(int k, int i) {
    Deck *d = &g_eng.deck[k & 1];
    if (!d->track) { ui_toast("SAMPLER: LOAD A SONG ON DECK %c FIRST", k ? 'R' : 'L'); return; }
    if (S.old) { track_release(S.old); S.old = NULL; }
    Track *t = d->track; track_retain(t);
    double s0, s1; part_range(k, i, &s0, &s1);
    S.s0 = s0; S.s1 = s1;
    float bpm = (float)deck_bpm(d); S.bpm = bpm > 40 ? bpm : 124;
    Track *prev = atomic_exchange(&S.trk, t);
    S.old = prev;
    atomic_store(&S.k, k & 1); atomic_store(&S.sec, i);
}
void sampler_stop(void) { atomic_store(&S.sec, -1); }
int  sampler_playing(void) { return atomic_load(&S.sec); }
int  sampler_deck(void) { return atomic_load(&S.k); }
float sampler_vu(void) { float v = S.vu; S.vu *= 0.8f; return v; }
void sampler_toggle_rev(void) { P_rev = !P_rev; }
void sampler_cycle_type(void) { P_type = (P_type + 1) % 3; }
/* values for the screen: id 0..15 */
void sampler_values(float *v) {
    v[0] = P_pos; v[1] = P_len; v[2] = P_pitch; v[3] = (float)P_rev;
    v[4] = P_grain; v[5] = P_dens; v[6] = P_spray; v[7] = P_fmix;
    v[8] = P_cut; v[9] = P_res; v[10] = (float)P_type; v[11] = P_fmix;
    v[12] = P_etime; v[13] = P_fb; v[14] = P_width; v[15] = P_emix;
}

void sampler_init(int rate) {
    S.rate = rate > 0 ? rate : 48000;
    atomic_store(&S.sec, -1); S.rnd = 0x5A3D17u;
    if (!S.echo) S.echo = calloc((size_t)S.rate * ECHO_S * 2, sizeof(float));
    macros_apply();
}

/* ---- audio ------------------------------------------------------------ */
static inline float srnd(void) { S.rnd = S.rnd * 1664525u + 1013904223u; return (S.rnd >> 8) * (1.0f / 16777216.0f); }
static inline float tsamp(const Track *t, double f, int ch, int64_t tot) {
    if (f < 0 || f >= tot - 1) return 0;
    int64_t i = (int64_t)f; float a = (float)(f - i);
    return track_sample(t, i, ch) * (1 - a) + track_sample(t, i + 1, ch) * a;
}

void sampler_render(float *o, int n) {
    if (!S.echo) return;
    Track *t = atomic_load(&S.trk);
    int on = atomic_load(&S.sec) >= 0 && t;
    if (!on && S.fade <= 0) {            /* let the echo ring out, then nothing */
        float e = 0; for (int i = 0; i < 64; i++) e += fabsf(S.echo[(S.epos + i * 97) % (S.rate * ECHO_S * 2)]);
        if (e < 1e-4f) return;
    }
    int64_t tot = t ? trk_frames(t) : 0;
    double s0 = S.s0, s1 = S.s1; if (s1 > tot) s1 = (double)tot;
    double spb = S.rate * 60.0 / S.bpm;                         /* frames per beat */
    double wl = fmin(P_len * spb, s1 - s0); if (wl < 512) wl = 512;
    double ws = s0 + P_pos * (s1 - s0 - wl); if (ws < s0) ws = s0;
    double ratio = pow(2.0, P_pitch / 12.0) * (P_rev ? -1 : 1);
    int glen = (int)(P_grain * 0.001f * S.rate); if (glen < 64) glen = 64;
    double every = S.rate / (double)P_dens;
    float norm = 1.f / sqrtf(fmaxf(1.f, P_dens * P_grain * 0.001f));
    float fa = 2.f * sinf(3.14159265f * fminf(P_cut, S.rate * 0.2f) / S.rate), q = 1.f - P_res * 0.97f;
    int elen = (int)(P_etime * spb); if (elen > S.rate * ECHO_S - 1) elen = S.rate * ECHO_S - 1; if (elen < 1) elen = 1;
    int esz = S.rate * ECHO_S;
    float fst = 1.f / (0.02f * S.rate), pk = 0;
    if (S.ph < ws || S.ph >= ws + wl) S.ph = P_rev ? ws + wl - 1 : ws;
    for (int i = 0; i < n; i++) {
        if (on) { if (S.fade < 1) S.fade = fminf(1, S.fade + fst); } else if (S.fade > 0) S.fade = fmaxf(0, S.fade - fst);
        float xl = 0, xr = 0;
        if (S.fade > 0 && t) {
            S.ph += ratio;
            if (S.ph >= ws + wl) S.ph -= wl; else if (S.ph < ws) S.ph += wl;
            S.spawn -= 1;
            if (S.spawn <= 0) {
                S.spawn += every * (0.8 + 0.4 * srnd());
                for (int g = 0; g < SG_MAX; g++) if (!S.g[g].on) {
                    double p = S.ph + (srnd() * 2 - 1) * P_spray * wl;
                    if (p < ws) p += wl; if (p >= ws + wl) p -= wl;
                    S.g[g] = (Grain){ 1, p, ratio, glen, 0 }; break;
                }
            }
            for (int g = 0; g < SG_MAX; g++) if (S.g[g].on) {
                Grain *gr = &S.g[g];
                float w = 0.5f - 0.5f * cosf(6.2831853f * gr->age / gr->len);
                xl += tsamp(t, gr->pos, 0, tot) * w; xr += tsamp(t, gr->pos, 1, tot) * w;
                gr->pos += gr->step; if (++gr->age >= gr->len) gr->on = 0;
            }
            xl *= norm * S.fade; xr *= norm * S.fade;
        }
        /* filter (state variable, 0 LP / 1 HP / 2 BP), mixed */
        float in[2] = { xl, xr }, y[2];
        for (int c = 0; c < 2; c++) {
            float hp = in[c] - S.lp[c] - q * S.bp[c];
            S.bp[c] += fa * hp; S.lp[c] += fa * S.bp[c];
            if (fabsf(S.bp[c]) > 8) S.bp[c] = 0, S.lp[c] = 0;
            float f = P_type == 0 ? S.lp[c] : P_type == 1 ? hp : S.bp[c];
            y[c] = in[c] + (f - in[c]) * P_fmix;
        }
        /* echo, with width as ping-pong */
        int rp = S.epos - elen; if (rp < 0) rp += esz;
        float dl = S.echo[rp * 2], dr = S.echo[rp * 2 + 1];
        S.echo[S.epos * 2]     = y[0] + P_fb * (dl * (1 - P_width) + dr * P_width);
        S.echo[S.epos * 2 + 1] = y[1] + P_fb * (dr * (1 - P_width) + dl * P_width);
        if (++S.epos >= esz) S.epos = 0;
        float wl_ = y[0] + dl * P_emix, wr_ = y[1] + dr * P_emix;
        float ol = (in[0] + (wl_ - in[0]) * P_dw) * 1.6f, or_ = (in[1] + (wr_ - in[1]) * P_dw) * 1.6f;   /* DRYWET_V1 */
        o[2 * i] += ol; o[2 * i + 1] += or_;
        float a = fabsf(ol) > fabsf(or_) ? fabsf(ol) : fabsf(or_); if (a > pk) pk = a;
    }
    if (!on && S.fade <= 0) memset(S.g, 0, sizeof S.g);
    if (pk > S.vu) S.vu = pk;
}
