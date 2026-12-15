/* automix.c -- AUTOMIX and VS COMPUTER.
 *
 * Settings > Automix:
 *   OFF
 *   AUTOMIX      the computer runs both decks: it picks the next unplayed track
 *                from the folder on screen, loads it on the free deck and mixes
 *                it in on a phrase: start on a downbeat with SYNC, bass killed,
 *                crossfader to the centre, bass swap on the bar before the exit
 *                point, crossfader over in 8 bars, then it pauses the old deck.
 *                Off in multiplayer (single-deck layouts and Share Library).
 *   VS COMPUTER  the computer owns ONE deck (A or B) and plays against you. It
 *                never touches your deck or the crossfader: it brings its own
 *                track in with its own channel fader and its own LOW EQ, turns
 *                its SYNC off once it is in (so your next load cannot pull its
 *                tempo), and at its outro fades itself out if you are playing,
 *                or loops a bar until you are. Needs both decks on this screen:
 *                not on a one-deck multiplayer layout (that screen only renders
 *                its own deck) and not on a Share Library client.
 *
 * Turning it on and off: Settings > Automix, or the AUTOMIX button in the mixer
 * (tap / click), START + SELECT on the pad (hold START, press SELECT), F5 on a
 * keyboard, or MIDI note 96 on channel 1 (MIDI learn can move it, for example
 * to SHIFT + a pad on a controller). Turning it on with nothing playing starts
 * the loaded deck; turning it off leaves everything as it is: nothing stops,
 * no fader or EQ moves, and the mix in progress is yours.
 *
 * Whoever touches the controls wins: if the crossfader, a PLAY or a loop on a
 * deck the computer is driving changes without it, the computer steps back
 * until only one deck plays again (AUTOMIX) or its own deck is stopped
 * (VS COMPUTER).
 *
 * Phrase points come from the waveform's LOW band that the analysis already
 * keeps (NBANDS bytes per column, WAVE_CPS columns per second): bass energy per
 * bar, normalised by its 90th percentile; a bar with more than 0.6 is "full".
 * Intro = up to the first 4 full bars, outro = after the last 4, a break = 4 or
 * more bars without bass between them.
 *
 * Runs on the UI thread (automix_tick, every frame / test block). It only uses
 * the deck_* calls the pad and MIDI use, plus the same fields MIDI writes
 * (xfade, eq[], volume), so the audio thread sees nothing new.
 *
 * Contributed by Monton (Monton Collective). GPL-3.0-or-later, like decks4all. */
#include "od2.h"
#include "plat.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { AM_OFF, AM_SOLO, AM_VS_A, AM_VS_B, NAM };
const char *AUTOMIX_NAMES[NAM] = { "OFF", "AUTOMIX", "VS COMPUTER (CPU on deck A)", "VS COMPUTER (CPU on deck B)" };

enum { ST_IDLE, ST_LOADING, ST_ARMED, ST_RIDING, ST_HOLD, ST_ON, ST_WAITING, ST_OUT };
#define MAXBRK 24
typedef struct {
    double bar, t0, intro_end, outro_start, dur, bpm;
    int nbrk; double brk[MAXBRK];
} Shape;

static struct {
    int mode, st;
    int cur, inc;                 /* AUTOMIX: playing deck / incoming deck. VS: human / cpu */
    double start, exit_at, bar;   /* seconds on the cur deck's track */
    double out_at;                /* VS: where the CPU deck starts leaving (its own track seconds) */
    float x_set; int x_owned;     /* the crossfader value the computer last wrote */
    float v_set;                  /* VS: the CPU deck's channel fader the computer last wrote */
    int pressed;                  /* the incoming PLAY has been pressed */
    char wanted[1024];            /* path being loaded */
    int told;                     /* a toast was shown for this situation */
    int killed[2];                /* LOW EQ the computer pulled down and still has to give back */
    int tr, last_tr, prev_tr, energy_drop, gk, did_glitch, echo_wait;
    int loop_want[2], loop_strict, have_loop_save[2];
    float loop_beats_want[2], saved_loop_beats[2];
    int fx_own[2], fx_saved[2], fx_type_save[2][2];
    double fx_dry_at[2][2], echo_until;
    int rev_want[2], brake_on[2], saved_keylock[2], scratch_on[2], saved_vinyl[2];
    double saved_tempo[2], brake_tempo[2];
} M;
static struct { int abs_on[2], nudge_on[2]; double abs_pct[2], nudge_pct[2], touch[2], hold_until[2]; } Tq;
static int expressive(void) { return g_set.automix_style == 1; }
static int force_tr = -1;
void automix_force_style(int tr) { force_tr = tr; }
static void release_performance(int immediate);

static float side(int deck) { return deck ? 1.f : 0.f; }
static int playing(const Deck *d) { return d->playing || d->play_wait; }
static int analysed_ok(const Track *t) {
    return t && atomic_load(&t->analysed) == 1 && t->bpm > 0 && atomic_load(&t->decode_state) == 1 && t->wave;
}
static void toast_once(const char *s) { if (!M.told) { ui_toast("%s", s); M.told = 1; } }
static void go(int st) {
    if (st == ST_HOLD || st == ST_IDLE) release_performance(1);
    M.st = st; M.told = 0;
}

/* ---- phrase shape from the LOW band ------------------------------------- */
static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

static int shape_of(const Track *t, Shape *s) {
    memset(s, 0, sizeof *s);
    if (!analysed_ok(t)) return 0;
    int cols = atomic_load(&((Track *)t)->wave_cols);
    s->dur = t->total_frames / (double)t->rate; s->bpm = t->bpm;
    s->bar = 240.0 / t->bpm;
    s->t0 = fmod(t->first_beat, s->bar); if (s->t0 < 0) s->t0 += s->bar;
    int n = (int)((s->dur - s->t0) / s->bar);
    if (n < 16 || cols < 16) return 0;
    float *low = malloc(sizeof(float) * n * 2), *srt = low + n;
    if (!low) return 0;
    for (int i = 0; i < n; i++) {
        int a = (int)((s->t0 + i * s->bar) * WAVE_CPS), b = (int)((s->t0 + (i + 1) * s->bar) * WAVE_CPS);
        if (b > cols) b = cols;
        if (b <= a) b = a + 1;
        double acc = 0; int k = 0;
        for (int c = a; c < b && c < cols; c++, k++) acc += t->wave[(size_t)c * NBANDS + BAND_LOW];
        low[i] = k ? (float)(acc / k) : 0;
    }
    memcpy(srt, low, sizeof(float) * n); qsort(srt, n, sizeof(float), cmpf);
    float p90 = srt[(int)(n * 0.9)] + 1e-3f;
    #define FULL(i) (low[i] / p90 > 0.6f)
    int first = 0, last = n - 1;
    for (int i = 0; i + 3 < n; i++) if (FULL(i) && FULL(i + 1) && FULL(i + 2) && FULL(i + 3)) { first = i; break; }
    for (int i = n - 1; i >= 3; i--) if (FULL(i) && FULL(i - 1) && FULL(i - 2) && FULL(i - 3)) { last = i; break; }
    s->intro_end = s->t0 + first * s->bar;
    s->outro_start = s->t0 + (last + 1) * s->bar;
    for (int i = first; i < last && s->nbrk < MAXBRK; ) {
        if (!FULL(i)) {
            int j = i; while (j < n && !FULL(j)) j++;
            if (j - i >= 4 && j < n) s->brk[s->nbrk++] = s->t0 + i * s->bar;
            i = j;
        } else i++;
    }
    #undef FULL
    free(low);
    return 1;
}

/* ---- picking the next track --------------------------------------------- */
static int tempo_fits(double bpm, double target) {
    if (bpm <= 0 || target <= 0) return 0;
    double r = bpm / target;
    return fabs(r - 1) < 0.08 || fabs(r * 2 - 1) < 0.08 || fabs(r / 2 - 1) < 0.08;
}
/* the first analysed, unplayed track after `after` in the folder on screen whose tempo fits */
static int pick_next(const char *after, const char *not2, double bpm, char *out, size_t n) {
    int found = 0;
    SDL_LockMutex(g_lib.mu);
    int start = 0;
    for (int i = 0; i < g_lib.n; i++) if (after && !strcmp(g_lib.e[i].path, after)) { start = i + 1; break; }
    for (int k = 0; k < g_lib.n && !found; k++) {
        const LibEntry *e = &g_lib.e[(start + k) % g_lib.n];
        if (e->kind != LIB_TRACK || e->state != 1 || e->duration < 60) continue;
        if ((after && !strcmp(e->path, after)) || (not2 && !strcmp(e->path, not2))) continue;
        if (library_played(e->path) || !tempo_fits(e->bpm, bpm)) continue;
        snprintf(out, n, "%s", e->path); found = 1;
    }
    SDL_UnlockMutex(g_lib.mu);
    return found;
}

/* ---- GENIUS_V1: the next track by tempo, key and energy ------------------
 * Settings > Automix: next track = GENIUS. Instead of the next one in order it
 * scores every unplayed candidate (the active set, else the folder on screen)
 * on three things and takes the lowest score:
 *   tempo   distance to the playing tempo, halves and doubles allowed, must be
 *           within 8 % (the same limit as IN ORDER), weight 3;
 *   key     Camelot wheel: same key 0, +-1 or the relative major / minor 0.25,
 *           +2 (energy boost) 0.5, unknown 0.6, anything else 1, weight 2;
 *   energy  loud-part loudness (LUFS of the loudest 30 %) of the candidate vs
 *           the playing one + 0.5 dB (a gentle build), 3 dB = 1, weight 1;
 *   in a set, + 0.1 per place away from the set order, so ties keep the order.
 * Everything comes from the analysis cache. Set tracks that have never been
 * analysed are analysed in the background (one at a time, paused while a deck
 * loads) and join from the next pick. No candidate within 8 %: IN ORDER. */
extern _Atomic int g_loaders;   /* library.c */
static char g_why[200];
const char *automix_pick_why(void) { return g_why; }

static int camelot_cost(int a, int b) {        /* keys 0..23 (12.. minor), -1 unknown */
    if (a < 0 || b < 0) return 60;
    int na = key_camelot(a), nb = key_camelot(b), la = a >= 12, lb = b >= 12;
    int d = ((nb - na) % 12 + 12) % 12;        /* steps clockwise */
    if (la == lb && d == 0) return 0;
    if (la != lb && d == 0) return 25;         /* relative major / minor */
    if (la == lb && (d == 1 || d == 11)) return 25;
    if (la == lb && d == 2) return 50;         /* +2: energy boost */
    return 100;
}
static double tempo_dist(double bpm, double target) {
    if (bpm <= 0 || target <= 0) return 9;
    double r = bpm / target, d = fabs(r - 1);
    if (fabs(r * 2 - 1) < d) d = fabs(r * 2 - 1);
    if (fabs(r / 2 - 1) < d) d = fabs(r / 2 - 1);
    return d;
}

/* background analysis of set tracks with no cache yet */
#define GQ 64
static struct { char path[GQ][1024]; int n; char cache[1024]; SDL_Thread *th; _Atomic int busy; } G;
static int genius_worker(void *p) {
    (void)p;
    plat_lower_thread(15);
    for (int q = 0; q < G.n; q++) {
        while (atomic_load(&g_loaders) > 0) SDL_Delay(200);
        AnalysisResult r; memset(&r, 0, sizeof r);
        Decoder *dec = decoder_open(G.path[q], g_eng.rate ? g_eng.rate : 48000);
        if (!dec) continue;
        Analyzer *an = analyzer_new(g_eng.rate ? g_eng.rate : 48000, NULL);
        int16_t buf[4096 * 2]; int n;
        while ((n = decoder_read(dec, buf, 4096)) > 0) {
            analyzer_feed(an, buf, n);
            while (atomic_load(&g_loaders) > 0) SDL_Delay(100);
        }
        decoder_close(dec);
        if (analyzer_finish(an, &r) == 0) { cache_save(G.cache, G.path[q], &r); library_note(G.path[q], &r); }
        od2_log("genius: analysed %s -> %.2f BPM, key %d", G.path[q], r.bpm, r.key);
        free(r.wave);
        analyzer_free(an);
    }
    atomic_store(&G.busy, 0);
    return 0;
}
static void genius_queue(const char *cache, char (*miss)[1024], int nm) {
    if (!nm || atomic_load(&G.busy)) return;
    if (G.th) { SDL_WaitThread(G.th, NULL); G.th = NULL; }
    G.n = nm < GQ ? nm : GQ;
    for (int i = 0; i < G.n; i++) snprintf(G.path[i], sizeof G.path[i], "%s", miss[i]);
    snprintf(G.cache, sizeof G.cache, "%s", cache);
    atomic_store(&G.busy, 1);
    G.th = SDL_CreateThread(genius_worker, "genius", NULL);
    if (!G.th) atomic_store(&G.busy, 0);
    else od2_log("genius: analysing %d set track%s in the background", G.n, G.n == 1 ? "" : "s");
}

#define GMAX 600
static int genius_pick(const char *cache, const Deck *c, const char *not2, char *out, size_t n) {
    const Track *t = c->track;
        /* A target BPM lets faster tracks into the ±8 % window while the leader is still climbing. */
        double target = g_set.automix_target_bpm >= 60 ? (double)g_set.automix_target_bpm : deck_bpm(c);
    int ck = key_resolve(t->key, t->key_det);
    float ce = atomic_load(&t->loud_ok) && t->lufs_loud > LOUD_UNKNOWN + 1 ? t->lufs_loud : LOUD_UNKNOWN;
    static char path[GMAX][1024], miss[GQ][1024];
    static char tag[GMAX][16];
    static double lbpm[GMAX], ldur[GMAX]; static int lkey[GMAX];
    int np = 0, nm = 0, inset = sets_active() >= 0 && sets_tracks(sets_active()) > 0, cur_j = -1;
    if (inset) {
        int a = sets_active();
        for (int j = 0; j < sets_tracks(a) && np < GMAX; j++) {
            if (!strcmp(sets_path(a, j), t->path)) cur_j = j;
            snprintf(path[np], sizeof path[np], "%s", sets_path(a, j)); lbpm[np] = -1; np++;
        }
    } else {
        SDL_LockMutex(g_lib.mu);
        for (int i = 0; i < g_lib.n && np < GMAX; i++) {
            const LibEntry *e = &g_lib.e[i];
            if (e->kind != LIB_TRACK || e->state != 1) continue;
            snprintf(path[np], sizeof path[np], "%s", e->path); snprintf(tag[np], sizeof tag[np], "%s", e->key);
            lbpm[np] = e->bpm; ldur[np] = e->duration; lkey[np] = e->key_det; np++;
        }
        SDL_UnlockMutex(g_lib.mu);
    }
    double best = 1e9; int bi = -1, bk = -1; double bd = 0, bb = 0; float bE = LOUD_UNKNOWN;
    for (int j = 0; j < np; j++) {
        const char *pth = path[j];
        if (!strcmp(pth, t->path) || (not2 && !strcmp(pth, not2)) || library_played(pth)) continue;
        double bpm = lbpm[j], dur = ldur[j]; int kd = lkey[j]; float e = LOUD_UNKNOWN;
        double b2, d2; int k2; float e2;
        int have = cache_peek(cache, pth, &b2, &d2, &k2, &e2) == 0;
        if (have) { if (bpm <= 0) { bpm = b2; dur = d2; kd = k2; } e = e2; }
        if (!have && bpm <= 0) {
            if (inset && nm < GQ) { FILE *f = fopen(pth, "rb"); if (f) { fclose(f); snprintf(miss[nm++], 1024, "%s", pth); } }
            continue;
        }
        if (dur < 60) continue;
        char tg[16] = "";
        if (inset) { char ti[8], ar[8]; library_tags(pth, ti, sizeof ti, ar, sizeof ar, tg, sizeof tg); }
        else snprintf(tg, sizeof tg, "%s", tag[j]);
        int k = key_resolve(tg, kd);
        double td = tempo_dist(bpm, target);
        if (td >= 0.08) continue;
        double ep = 0.5;
        if (e > LOUD_UNKNOWN + 1 && ce > LOUD_UNKNOWN + 1) { ep = fabs(e - (ce + 0.5f)) / 3; if (ep > 1) ep = 1; }
        double sc = 3 * td / 0.08 + 2 * camelot_cost(ck, k) / 100.0 + ep;
        if (inset) { int pl = cur_j >= 0 ? ((j - cur_j - 1) % np + np) % np : j; sc += 0.1 * pl; }
        if (sc < best) { best = sc; bi = j; bk = k; bd = td; bb = bpm; bE = e; }
    }
    genius_queue(cache, miss, nm);
    /* set tracks still being analysed and time to spare: wait for them (-1) */
    double left = t->cached_dur > 0 ? t->cached_dur - deck_seconds(c) : (t->total_frames > 0 ? (double)t->total_frames / t->rate - deck_seconds(c) : 0);
    if ((nm || atomic_load(&G.busy)) && left > 150) { snprintf(g_why, sizeof g_why, "analysing the set (%d left)", nm ? nm : G.n); return -1; }
    if (bi < 0) { g_why[0] = 0; return 0; }
    snprintf(out, n, "%s", path[bi]);
    char k1[8] = "?", k2[8] = "?";
    if (ck >= 0) key_short(ck, k1, sizeof k1);
    if (bk >= 0) key_short(bk, k2, sizeof k2);
    char de[24] = "";
    if (bE > LOUD_UNKNOWN + 1 && ce > LOUD_UNKNOWN + 1) snprintf(de, sizeof de, ", %+.1f dB", bE - ce);
    snprintf(g_why, sizeof g_why, "%s -> %s, %.0f -> %.0f BPM (%.1f %%)%s", k1, k2, target, bb, bd * 100, de);
    od2_log("genius: %s : %s", out, g_why);
    return 1;
}

/* ---- planning ------------------------------------------------------------ */
/* exit point E on cur, entry `start` (a 4-bar phrase before E) -- cur seconds */
static int plan(const Deck *cur, const Shape *c, const Shape *in) {
    double p = deck_seconds(cur), bar = c->bar;
    int L = (int)(in->intro_end / in->bar / 4 + 0.5) * 4;
    if (L < 8) L = 8;
    if (L > 24) L = 24;
    double last = c->outro_start < c->dur - 10 * bar ? c->outro_start : c->dur - 10 * bar;  /* 8 bars out still fit */
    double E = -1;
    if (c->dur > 330)
        for (int i = 0; i < c->nbrk; i++)
            if (c->brk[i] >= 240 && c->brk[i] < c->outro_start - 20 && c->brk[i] - p > (L + 2) * bar) { E = c->brk[i]; break; }
    if (E < 0 && last - p > (L + 2) * bar) E = last;
    if (E < 0) {                                       /* late: a short mix on the next phrase */
        L = 8;
        double s0 = c->t0 + ceil((p + 2 * bar - c->t0) / (4 * bar)) * 4 * bar;
        if (s0 + (L + 8) * bar > c->dur - bar) return 0;
        E = s0 + L * bar;
    }
    M.bar = bar; M.exit_at = E;
    M.start = c->t0 + floor((E - L * bar - c->t0) / (4 * bar) + 0.5) * 4 * bar;
    if (M.start < p + bar) M.start += 4 * bar;
    return M.start < E - 2 * bar;
}

/* the incoming deck waits on its first downbeat at or after the first sound */
static void cue_incoming(Deck *d, const Shape *s) {
    double at = d->track->audio_start;
    double k = ceil((at - s->t0) / s->bar - 0.01);
    double x = s->t0 + (k < 0 ? 0 : k) * s->bar;
    deck_seek_seconds(d, x);
}

static void press_synced(Deck *d) {
    if (!d->sync) deck_sync_toggle(d);
    int q = g_eng.play_quant; g_eng.play_quant = 1;   /* starts on the lead's matching beat */
    deck_play(d);
    g_eng.play_quant = q;
    library_mark_played(d->track->path);              /* the played mark keeps it from being picked again */
}
/* a 1-bar loop from the downbeat just crossed (quantized whatever Settings say) */
static void loop_bar_here(Deck *d) {
    int q = g_eng.quantize; float lb = d->loop_beats;
    g_eng.quantize = 1; d->loop_beats = 4;
    deck_loop_toggle(d);
    g_eng.quantize = q; d->loop_beats = lb;
    M.loop_want[d->id] = d->loop_on ? 1 : 0;
    M.loop_beats_want[d->id] = d->loop_beats;
}

static void set_x(float x) { g_eng.xfade = x; M.x_set = x; M.x_owned = 1; }
static int x_touched(void) { return M.x_owned && fabsf(g_eng.xfade - M.x_set) > 0.06f; }

static int load_wanted(Deck *d, const char *cache) {
    if (d->track && !strcmp(d->track->path, M.wanted)) return 1;
    deck_load(d, track_load(M.wanted, g_eng.rate, cache, 1));
    return 1;
}

/* ---- expressive automix ----------------------------------------------------
 * Owned loops / FX / reverse / scratch / tape-stop do not count as hands off
 * and are released back to dry on hold, idle, skip, track end and mode switch.
 * Classic (automix_style absent or classic) never starts them, so the mix
 * above is unchanged. */

static int loop_user(const Deck *d) {
    int k = d->id, on = d->loop_on ? 1 : 0, want = M.loop_want[k] ? 1 : 0;
    if (on != want) return 1;
    if (M.loop_strict && want && fabsf(d->loop_beats - M.loop_beats_want[k]) > 0.03f) return 1;
    return 0;
}
static void loop_release(Deck *d) {
    int k = d->id;
    if (M.loop_want[k] && d->loop_on) deck_loop_toggle(d);
    M.loop_want[k] = 0;
    if (M.have_loop_save[k]) { d->loop_beats = M.saved_loop_beats[k]; M.have_loop_save[k] = 0; }
    M.loop_strict = 0;
}
static void loop_engage(Deck *d, float beats) {
    int k = d->id;
    if (beats < 1.f/32.f) beats = 1.f/32.f;
    if (beats > 64.f) beats = 64.f;
    if (!M.have_loop_save[k]) { M.saved_loop_beats[k] = d->loop_beats; M.have_loop_save[k] = 1; }
    if (!d->loop_on) {
        int q = g_eng.quantize; g_eng.quantize = 1; d->loop_beats = beats;
        deck_loop_toggle(d); g_eng.quantize = q;
    } else if (d->loop_beats > 0.001f && fabsf(d->loop_beats - beats) / d->loop_beats > 0.08f)
        deck_loop_scale(d, beats / d->loop_beats);
    M.loop_want[k] = d->loop_on ? 1 : 0;
    M.loop_beats_want[k] = d->loop_beats;
    M.loop_strict = 1;
}
static int fx_slot_for(int deck, int prefer) {
    if (!g_ui.fx_lock[deck][prefer]) return prefer;
    if (!g_ui.fx_lock[deck][!prefer]) return !prefer;
    return -1;
}
static void fx_release_slot(Deck *d, int slot, int immediate) {
    int k = d->id;
    if (slot < 0 || slot > 1) return;
    if (!(M.fx_own[k] & (1 << slot)) && !(M.fx_saved[k] & (1 << slot))) return;
    d->fx_amt[slot] = 0; g_ui.am_fx_amt[k][slot] = 0;
    if (g_eng.fx_type[k][slot] == FX_ECHO && !immediate) {
        M.fx_dry_at[k][slot] = now_seconds() + 2.2;
        g_ui.am_fx[k][slot] = 1;
        return;
    }
    if (M.fx_saved[k] & (1 << slot)) g_eng.fx_type[k][slot] = M.fx_type_save[k][slot];
    g_ui.am_fx[k][slot] = 0;
    M.fx_own[k] &= ~(1 << slot); M.fx_saved[k] &= ~(1 << slot); M.fx_dry_at[k][slot] = 0;
}
static void fx_set(Deck *d, int slot, int type, float amt) {
    int k = d->id;
    if (slot < 0) return;
    if (amt < 0) amt = 0; if (amt > 1) amt = 1;
    if (!(M.fx_saved[k] & (1 << slot))) { M.fx_type_save[k][slot] = g_eng.fx_type[k][slot]; M.fx_saved[k] |= 1 << slot; }
    g_eng.fx_type[k][slot] = type; d->fx_amt[slot] = amt;
    g_ui.am_fx[k][slot] = 1; g_ui.am_fx_amt[k][slot] = amt;
    M.fx_own[k] |= 1 << slot; M.fx_dry_at[k][slot] = 0;
}
static void fx_dry_pending(void) {
    double n = now_seconds();
    for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++)
        if (M.fx_dry_at[k][s] > 0 && n >= M.fx_dry_at[k][s]) fx_release_slot(&g_eng.deck[k], s, 1);
}
static void set_rev(Deck *d, int on) {
    engine_lock(); d->reverse = on ? 1 : 0; if (on) d->ws_active = 0; engine_unlock();
    M.rev_want[d->id] = on ? 1 : 0;
}
static void brake_begin(Deck *d) {
    int k = d->id; if (M.brake_on[k]) return;
    M.saved_tempo[k] = d->tempo; M.saved_keylock[k] = d->keylock; M.brake_on[k] = 1; M.brake_tempo[k] = d->tempo;
    engine_lock(); d->keylock = 0; d->ws_active = 0; d->brake = 1.f; engine_unlock();
}
static void brake_set(Deck *d, float ratio) {
    if (ratio < 0.12f) ratio = 0.12f; if (ratio > 1.f) ratio = 1.f;
    d->brake = ratio; M.brake_tempo[d->id] = d->tempo;
}
static void brake_end(Deck *d) {
    int k = d->id; if (!M.brake_on[k]) return;
    engine_lock(); d->brake = 0; d->keylock = M.saved_keylock[k]; d->ws_active = 0; engine_unlock();
    M.brake_on[k] = 0;
}
static void scratch_begin(Deck *d) {
    int k = d->id; if (M.scratch_on[k]) return;
    M.saved_vinyl[k] = d->vinyl; M.scratch_on[k] = 1;
    engine_lock(); d->vinyl = 1; engine_unlock();
}
static void scratch_end(Deck *d) {
    int k = d->id; if (!M.scratch_on[k]) return;
    engine_lock(); d->vinyl = M.saved_vinyl[k]; engine_unlock();
    d->jog = g_ui.jog_user[k]; M.scratch_on[k] = 0;
}
enum { TR_BLEND, TR_BASS, TR_ROLL, TR_ECHO, TR_FILTER, TR_GLITCH, NTR };
enum { GL_STUTTER, GL_GATE, GL_CRUSH, GL_BRAKE, GL_REVERSE, GL_SCRATCH, NGL };
static const char *TR_NAME[NTR] = { "blend", "bass", "roll", "echo", "filter", "glitch" };
static const char *GL_NAME[NGL] = { "stutter", "gate", "crush", "brake", "reverse", "scratch" };
static struct { int on, accent, kind, deck, used_loop, used_fx, used_rev, used_brake, used_scratch, fx_slot; double t0, beats; } Gl;
static int gclk_on, rclk_on;
static double gclk_acc, gclk_prev, rclk_acc, rclk_prev;

static void glitch_stop(int immediate) {
    if (!Gl.on) return;
    Deck *d = &g_eng.deck[Gl.deck];
    if (Gl.used_loop) loop_release(d);
    if (Gl.used_fx && Gl.fx_slot >= 0) fx_release_slot(d, Gl.fx_slot, immediate);
    if (Gl.used_rev) set_rev(d, 0);
    if (Gl.used_brake) brake_end(d);
    if (Gl.used_scratch) scratch_end(d);
    Gl.on = 0; gclk_on = 0;
}
static void release_performance(int immediate) {
    M.echo_wait = 0; gclk_on = rclk_on = 0;
    if (Gl.on) glitch_stop(immediate);
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        loop_release(d);
        for (int s = 0; s < 2; s++) fx_release_slot(d, s, immediate);
        if (M.rev_want[k]) set_rev(d, 0);
        brake_end(d); scratch_end(d);
    }
}
static int perf_user(const Deck *d) {
    int k = d->id;
    if (d->reverse != M.rev_want[k]) return 1;
    if (M.scratch_on[k] && fabsf(g_ui.jog_user[k]) > 0.15f) return 1;
    if (M.fx_own[k] && fabsf(g_ui.fx_stick[k]) > 0.12f) return 1;
    if (M.brake_on[k] && fabs(d->tempo - M.brake_tempo[k]) > 0.04 && now_seconds() - Tq.touch[k] > 0.3) return 1;
    return 0;
}
static float depth_now(void) {
    float t = g_set.automix_intensity / 100.f; if (t < 0) t = 0; if (t > 1) t = 1;
    return 0.35f + 0.65f * t;
}
static float gdepth_now(void) {
    float g = g_set.glitch_amount / 100.f; if (g < 0) g = 0; if (g > 1) g = 1;
    return depth_now() * (0.35f + 0.65f * g);
}
typedef struct { double rel; int fit, energy, last, prev, intensity, glitch; unsigned salt; } PickIn;
static int pick_style(const PickIn *in) {
    if (!in || in->intensity <= 0) return TR_BLEND;
    int sc[NTR];
    sc[TR_BLEND] = 46;
    sc[TR_BASS] = 20 + (in->fit >= 1 ? 28 : 0) + (in->rel < 0.03 ? 16 : 0) + (in->energy ? 0 : 10);
    sc[TR_ROLL] = 8 + (in->rel < 0.012 ? 40 : in->rel < 0.03 ? 14 : -24) + (in->energy ? 0 : 8);
    sc[TR_ECHO] = 16 + (in->energy ? 24 : 4) + (in->fit == 0 ? 14 : 0) + (in->rel > 0.03 ? 8 : 0);
    sc[TR_FILTER] = 14 + (in->rel > 0.025 ? 16 : 8) + (in->energy ? 6 : 12);
    sc[TR_GLITCH] = in->glitch <= 0 ? -1000 : 6 + in->glitch / 5 + (in->energy ? 8 : 0);
    if (in->glitch >= 80 && in->energy) sc[TR_GLITCH] += 42;
    if (in->intensity < 30) sc[TR_BLEND] += 36;
    if (in->last >= 0 && in->last < NTR) sc[in->last] -= 50;
    if (in->prev >= 0 && in->prev < NTR && in->prev != in->last) sc[in->prev] -= 12;
    sc[in->salt % NTR] += (int)(in->salt % 5);
    int best = 0; for (int i = 1; i < NTR; i++) if (sc[i] > sc[best]) best = i;
    if (best == TR_GLITCH && in->glitch <= 0) best = TR_BLEND;
    return best;
}
static int key_fit_tracks(const Track *a, const Track *b) {
    if (!a || !b) return 1;
    int ka = key_resolve(a->key, a->key_det), kb = key_resolve(b->key, b->key_det);
    if (ka < 0 || kb < 0) return 1;
    int ca = key_camelot(ka), cb = key_camelot(kb), dc = abs(ca - cb); if (dc > 6) dc = 12 - dc;
    if (dc == 0) return 2; if (dc == 1) return 1; return 0;
}
static double bpm_rel(double a, double b) {
    if (a <= 0 || b <= 0) return 0;
    double r = a / b; if (r > 1.5) r *= 0.5; if (r < 0.67) r *= 2;
    return fabs(r - 1);
}
typedef struct { double mix, drop, brk; int ok; } CuesEst;
static double snap_grid(const Shape *s, double t, double step) {
    if (!s || step <= 0) return t;
    return s->t0 + floor((t - s->t0) / step + 0.5) * step;
}
static CuesEst estimate_cues(const Shape *s, double audio_start) {
    CuesEst e = {0, 0, 0, 0};
    if (!s || s->bar <= 0) return e;
    double beat = s->bar / 4.0, grid = 16 * beat;
    double drop = snap_grid(s, s->intro_end > 0 ? s->intro_end : s->t0 + 8 * s->bar, grid);
    if (drop < s->t0) drop = s->t0;
    double k = ceil((audio_start - s->t0) / s->bar - 0.01); if (k < 0) k = 0;
    double first = s->t0 + k * s->bar, mix = drop - 32 * beat;
    if (mix < first) mix = first;
    mix = snap_grid(s, mix, grid);
    if (mix < s->t0) mix = s->t0;
    if (mix > drop - 16 * beat) mix = drop - 16 * beat;
    if (mix < s->t0) mix = s->t0;
    double brk = s->outro_start - 32 * beat;
    if (s->nbrk > 0) { double mid = s->dur * 0.5; brk = s->brk[0];
        for (int i = 1; i < s->nbrk; i++) if (fabs(s->brk[i] - mid) < fabs(brk - mid)) brk = s->brk[i]; }
    brk = snap_grid(s, brk, grid);
    if (brk < drop + 8 * beat) brk = drop + 32 * beat;
    if (brk > s->dur - 8 * beat) brk = s->dur - 16 * beat;
    if (brk < 0) brk = 0;
    e.mix = mix; e.drop = drop; e.brk = brk; e.ok = mix < drop && drop < s->dur;
    return e;
}
static void place_hotcues(Deck *d, const Shape *s) {
    if (!d || !d->track || !s) return;
    CuesEst e = estimate_cues(s, d->track->audio_start);
    if (!e.ok) return;
    double v[3] = { e.mix, e.drop, e.brk }; int wrote = 0;
    for (int i = 0; i < 3; i++) {
        if (deck_hot_seconds(d, i + 1) >= 0) continue;
        if (!(v[i] >= 0 && v[i] < s->dur)) continue;
        deck_hot_set(d, i + 1, v[i]); wrote = 1;
    }
    if (wrote) od2_log("automix cues: deck %c mix %.2f drop %.2f break %.2f", 'A' + d->id,
        deck_hot_seconds(d, 1), deck_hot_seconds(d, 2), deck_hot_seconds(d, 3));
}
static void cue_incoming_ex(Deck *d, const Shape *s) {
    double at = d->track->audio_start;
    CuesEst e = estimate_cues(s, at);
    double h = deck_hot_seconds(d, 1);
    if (h >= 0 && h < s->dur - 4) at = h;
    else if (e.ok) at = e.mix;
    if (at < 0) at = 0;
    deck_seek_seconds(d, at);
}
static void align_plan(const Shape *c, double now) {
    if (!c || c->bar <= 0) return;
    double beat = c->bar / 4.0, step = (g_set.automix_intensity >= 35 ? 32.0 : 16.0) * beat;
    double e = snap_grid(c, M.exit_at, step);
    if (fabs(e - M.exit_at) > 2 * c->bar) e = snap_grid(c, M.exit_at, 16 * beat);
    if (e < now + 24 * beat) return;
    double overlap = (e - now > 48 * beat && g_set.automix_intensity >= 35) ? 32 * beat : 16 * beat;
    double start = snap_grid(c, e - overlap, 16 * beat);
    if (start < now + beat) start += 16 * beat;
    if (start > e - 12 * beat) return;
    M.exit_at = e; M.start = start;
}
static int exit_is_soft(const Shape *c) {
    if (!c) return 0;
    if (fabs(M.exit_at - c->outro_start) < c->bar * 2) return 1;
    for (int i = 0; i < c->nbrk; i++) if (fabs(M.exit_at - c->brk[i]) < c->bar * 2) return 1;
    return 0;
}
static void choose_style(const Deck *cur, const Deck *inc) {
    double rel = (cur->track && inc->track) ? bpm_rel(deck_bpm(cur), inc->track->bpm) : 0;
    PickIn in = { rel, key_fit_tracks(cur->track, inc->track), M.energy_drop, M.last_tr, M.prev_tr,
        g_set.automix_intensity, g_set.glitch_amount,
        (unsigned)(M.exit_at * 10) ^ (unsigned)(rel * 1000) ^ (unsigned)(M.cur * 17) };
    int tr = pick_style(&in);
    if (force_tr >= 0 && force_tr < NTR) tr = force_tr;
    M.prev_tr = M.last_tr; M.last_tr = tr; M.tr = tr; M.did_glitch = 0;
    M.gk = (int)((in.salt + 3) % NGL);
    if (force_tr == TR_GLITCH) M.gk = GL_STUTTER;
    od2_log("automix style: %s", TR_NAME[tr]);
}
static int on_beat(const Deck *d) {
    if (!deck_has_grid(d)) return 1;
    double f = deck_beat_phase(d); f -= floor(f);
    return f < 0.12 || f > 0.88;
}
static double clamp_glitch_beats(int accent, double beats) {
    double cap = accent ? 8 : 16;
    if (beats < 1) beats = 1; if (beats > cap) beats = cap;
    return beats;
}
static double beat_clock(int *on, double *acc, double *prev, Deck *d) {
    double ph = deck_has_grid(d) ? deck_beat_phase(d) : *prev;
    if (!*on) { *on = 1; *acc = 0; *prev = ph; return 0; }
    double span = 16;
    if (d->loop_on && d->track && deck_bpm(d) > 0) {
        span = (d->loop_end - d->loop_start) / d->track->rate * deck_bpm(d) / 60.0;
        if (span < 0.05) span = 0.05; if (span > 64) span = 64;
    }
    double dph = ph - *prev;
    if (dph < -0.15) dph += span;
    if (dph > 0 && dph < 64) *acc += dph;
    *prev = ph;
    return *acc;
}
static void glitch_start(Deck *d, int kind, int accent, double beats) {
    if (Gl.on) glitch_stop(1);
    beats = clamp_glitch_beats(accent, beats); gclk_on = 0;
    memset(&Gl, 0, sizeof Gl);
    Gl.on = 1; Gl.accent = accent; Gl.kind = kind; Gl.deck = d->id; Gl.t0 = deck_seconds(d); Gl.beats = beats; Gl.fx_slot = -1;
    od2_log("automix glitch: %s deck %c %.2fs", GL_NAME[kind], 'A' + d->id, Gl.t0);
}
static void glitch_tick(Deck *d) {
    if (!Gl.on || !d || d->id != Gl.deck || !d->track) return;
    double eb = beat_clock(&gclk_on, &gclk_acc, &gclk_prev, d);
    double cap = Gl.accent ? 8 : 16;
    if (eb < 0) eb = 0;
    if (eb >= Gl.beats || eb >= cap) { glitch_stop(1); return; }
    float gd = gdepth_now();
    int slot = fx_slot_for(d->id, 0);
    switch (Gl.kind) {
    case GL_STUTTER:
        Gl.used_loop = 1;
        if (eb < 1) loop_engage(d, 0.25f);
        else if (eb < 2) loop_engage(d, 0.125f);
        else if (eb < 3) loop_engage(d, 0.0625f);
        else glitch_stop(1);
        break;
    case GL_GATE:
        if (slot < 0) { glitch_stop(1); break; }
        Gl.used_fx = 1; Gl.fx_slot = slot;
        fx_set(d, slot, FX_GATE, 0.42f + 0.52f * (float)(eb / (Gl.beats > 0 ? Gl.beats : 1)));
        break;
    case GL_CRUSH: {
        if (slot < 0) { glitch_stop(1); break; }
        float u = (float)(eb / (Gl.beats > 0 ? Gl.beats : 1));
        float tri = u < 0.5f ? u * 2 : (1 - u) * 2;
        Gl.used_fx = 1; Gl.fx_slot = slot;
        fx_set(d, slot, FX_CRUSH, tri * (0.28f + 0.42f * (g_set.glitch_amount / 100.f)));
        break;
    }
    case GL_BRAKE: {
        if (!Gl.used_brake) { brake_begin(d); Gl.used_brake = 1; }
        float u = (float)(eb / (Gl.beats > 0 ? Gl.beats : 1));
        float dip = u < 0.55f ? u / 0.55f : (1.f - u) / 0.45f;
        if (dip < 0) dip = 0; if (dip > 1) dip = 1;
        brake_set(d, 1.f - dip * (0.55f + 0.30f * gd));
        break;
    }
    case GL_REVERSE: Gl.used_rev = 1; set_rev(d, eb < Gl.beats * 0.5); break;
    case GL_SCRATCH:
        if (!Gl.used_scratch) { scratch_begin(d); Gl.used_scratch = 1; }
        d->jog = sinf((float)(eb * 6.2831853)) * (0.34f + 0.40f * gd);
        break;
    default: glitch_stop(1); break;
    }
}
static int accent_bar[2];
static int accent_blocked(const Deck *d) {
    if (M.st != ST_LOADING && M.st != ST_ARMED && M.st != ST_ON) return 1;
    if (M.st == ST_ARMED && M.bar > 0 && deck_seconds(d) > M.start - 2 * M.bar) return 1;
    return 0;
}
static void accent_service(Deck *d) {
    if (!expressive() || g_set.glitch_amount <= 0 || !d || !d->track) return;
    if (Gl.on && !Gl.accent) return;
    if (Gl.on && Gl.accent) { if (accent_blocked(d) || d->id != Gl.deck) glitch_stop(1); else glitch_tick(d); return; }
    if (accent_blocked(d) || !deck_has_grid(d) || !on_beat(d)) return;
    double ph = deck_beat_phase(d); if (ph < 32) return;
    int bar = (int)floor(ph / 4.0);
    if (accent_bar[d->id] == bar) return;
    int gap = 48 - g_set.glitch_amount / 3; if (gap < 16) gap = 16;
    unsigned salt = (unsigned)(d->track->bpm * 10) + (unsigned)d->id * 17u;
    if ((bar % gap) != (int)(salt % (unsigned)gap)) return;
    accent_bar[d->id] = bar;
    int kind = (int)((salt + (unsigned)bar) % NGL); if (kind == M.gk) kind = (kind + 1) % NGL;
    double beats = g_set.glitch_amount >= 60 ? 6 : 4;
    if (kind == GL_STUTTER) beats = 3;
    if (kind == GL_REVERSE) beats = g_set.glitch_amount >= 50 ? 2 : 1;
    if (kind == GL_SCRATCH) beats = 1;
    glitch_start(d, kind, 1, beats); glitch_tick(d);
}
static void finish_mix(Deck *c, Deck *i) {
    release_performance(1);
    set_x(side(M.inc));
    if (i->playing && !i->play_wait) {
        if (c->playing) deck_play(c);
        c->eq[2] = 0.5f; M.killed[M.cur] = 0;
        if (i->sync) deck_sync_toggle(i);
    }
    go(ST_IDLE);
}
static void ride_styled(Deck *c, Deck *i) {
    double p = deck_seconds(c), e = M.exit_at, beat = M.bar > 0 ? M.bar / 4.0 : 0.5;
    float dep = depth_now();
    if (M.tr == TR_BASS) {
        double sw = (1.0 + 3.0 * dep) * M.bar;
        if (p < e - sw) {
            double f = (p - M.start) / (e - sw - M.start); if (f < 0) f = 0; if (f > 1) f = 1;
            set_x(side(M.cur) + (0.5f - side(M.cur)) * (float)f * 0.55f);
            c->eq[2] = 0.5f; i->eq[2] = 0;
        } else if (p < e) {
            float f = (float)((p - (e - sw)) / sw); if (f < 0) f = 0; if (f > 1) f = 1;
            c->eq[2] = 0.5f * (1 - f); i->eq[2] = 0.5f * f; set_x(0.5f);
            M.killed[M.cur] = 1; M.killed[M.inc] = 0;
        } else if (p < e + 4 * M.bar) {
            c->eq[2] = 0; i->eq[2] = 0.5f;
            set_x(0.5f + (side(M.inc) - 0.5f) * (float)((p - e) / (4 * M.bar)));
        } else finish_mix(c, i);
        return;
    }
    if (M.tr == TR_ROLL) {
        double r0 = e - 8 * beat;
        if (!rclk_on && p < r0) {
            double f = (p - M.start) / (r0 - M.start); if (f < 0) f = 0; if (f > 1) f = 1;
            set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (float)f * 0.45f);
        } else {
            double eb = beat_clock(&rclk_on, &rclk_acc, &rclk_prev, c);
            if (eb < 8) {
                i->eq[2] = 0.5f; c->eq[2] = 0; M.killed[M.cur] = 1; M.killed[M.inc] = 0;
                if (eb < 4) loop_engage(c, 4); else if (eb < 6) loop_engage(c, 2); else loop_engage(c, 1);
                float f = (float)(eb / 8.0); if (f > 1) f = 1;
                set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (0.45f + 0.55f * f));
            } else if (eb < 24) {
                loop_release(c); c->eq[2] = 0.5f; i->eq[2] = 0.5f;
                set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (float)(0.7 + 0.3 * (eb - 8) / 16.0));
            } else { rclk_on = 0; finish_mix(c, i); }
        }
        return;
    }
    if (M.tr == TR_ECHO) {
        int slot = fx_slot_for(c->id, 0);
        if (!M.echo_wait && p < e - 4 * beat) {
            double f = (p - M.start) / (e - 4 * beat - M.start); if (f < 0) f = 0; if (f > 1) f = 1;
            set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (float)f * 0.72f);
        } else if (!M.echo_wait && p < e) {
            if (slot >= 0) fx_set(c, slot, FX_ECHO, 0.45f + 0.35f * dep);
            set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * 0.82f);
        } else if (!M.echo_wait) {
            if (slot >= 0) fx_set(c, slot, FX_ECHO, 0);
            M.echo_wait = 1; M.echo_until = deck_seconds(c) + 1.6 + dep;
            set_x(side(M.inc) * 0.82f + 0.5f * 0.18f);
        } else if (deck_seconds(c) < M.echo_until) set_x(side(M.inc) * 0.82f + 0.5f * 0.18f);
        else finish_mix(c, i);
        return;
    }
    if (M.tr == TR_FILTER) {
        double span = e - M.start; if (span < beat) span = beat;
        float f = (float)((p - M.start) / span); if (f < 0) f = 0; if (f > 1) f = 1;
        if (p < e + 4 * M.bar) {
            if (M.energy_drop) {
                int slot = fx_slot_for(c->id, 0);
                if (slot >= 0 && p < e) fx_set(c, slot, FX_HPF, f * 0.72f * dep);
                else if (slot >= 0) fx_release_slot(c, slot, 1);
            } else {
                int slot = fx_slot_for(i->id, 1);
                if (slot >= 0 && p < e) fx_set(i, slot, FX_LPF, (1.f - f) * 0.78f * dep);
                else if (slot >= 0) fx_release_slot(i, slot, 1);
            }
            if (p < e) set_x(side(M.cur) + (0.5f - side(M.cur)) * f);
            else set_x(0.5f + (side(M.inc) - 0.5f) * (float)((p - e) / (4 * M.bar)));
            if (p >= e - M.bar) { c->eq[2] = 0; i->eq[2] = 0.5f; M.killed[M.cur] = 1; M.killed[M.inc] = 0; }
        } else finish_mix(c, i);
        return;
    }
    if (M.tr == TR_GLITCH) {
        double g0 = e - 4 * beat;
        if (p < g0) {
            double f = (p - M.start) / (g0 - M.start); if (f < 0) f = 0; if (f > 1) f = 1;
            set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (float)f * 0.7f);
        } else if (p < e + 2 * M.bar) {
            if (!M.did_glitch && !Gl.on && g_set.glitch_amount > 0 && (on_beat(c) || p > g0 + beat)) {
                glitch_start(c, M.gk, 0, 4); M.did_glitch = 1;
            }
            if (Gl.on) glitch_tick(c);
            float f = (float)((p - g0) / (4 * beat + 2 * M.bar)); if (f < 0) f = 0; if (f > 1) f = 1;
            set_x(side(M.cur) + (side(M.inc) - side(M.cur)) * (0.7f + 0.3f * f));
        } else { glitch_stop(1); finish_mix(c, i); }
        return;
    }
    finish_mix(c, i);
}

static int deck_mid_mix(int k) {
    if (g_set.automix == AM_OFF) return 0;
    if (g_set.automix == AM_SOLO) return M.st == ST_RIDING;
    int cpu = g_set.automix == AM_VS_A ? 0 : 1;
    if (k != cpu) return 0;
    return M.st == ST_RIDING || M.st == ST_OUT || M.st == ST_WAITING;
}
static int deck_tempo_busy(int k) {
    if (k < 0 || k > 1) return 1;
    if (deck_mid_mix(k)) return 1;
    if (Gl.on && Gl.deck == k) return 1;
    return 0;
}
static void apply_tempo_percent(Deck *d, double percent, int absolute) {
    double t = absolute ? percent / 100.0 : d->tempo + percent / 100.0;
    if (t > d->range) t = d->range; if (t < -d->range) t = -d->range;
    if (d->sync) { engine_lock(); d->sync = 0; d->pll = 1; engine_unlock(); }
    d->tempo = t;
    Tq.touch[d->id] = now_seconds(); Tq.hold_until[d->id] = Tq.touch[d->id] + 8;
    od2_log("remote tempo: deck %c %+.2f%%", 'A' + d->id, t * 100);
    ui_toast("TEMPO %c %+0.1f%%", 'A' + d->id, t * 100);
}
void automix_tempo_command(int deck, double percent, int absolute) {
    if (deck < 0 || deck > 1) return;
    if (deck_tempo_busy(deck)) {
        if (absolute) { Tq.abs_on[deck] = 1; Tq.abs_pct[deck] = percent; Tq.nudge_on[deck] = 0; }
        else { Tq.nudge_on[deck] = 1; Tq.nudge_pct[deck] = percent; }
        od2_log("remote tempo: deck %c deferred (mid-mix)", 'A' + deck);
        return;
    }
    apply_tempo_percent(&g_eng.deck[deck], percent, absolute);
}
static void flush_tempo(void) {
    for (int k = 0; k < 2; k++) {
        if (deck_tempo_busy(k)) continue;
        if (Tq.abs_on[k]) { Tq.abs_on[k] = 0; apply_tempo_percent(&g_eng.deck[k], Tq.abs_pct[k], 1); }
        else if (Tq.nudge_on[k]) { Tq.nudge_on[k] = 0; apply_tempo_percent(&g_eng.deck[k], Tq.nudge_pct[k], 0); }
    }
}
int automix_parse_tempo(const char *line, int *deck, int *absolute, double *pct) {
    char b[200]; snprintf(b, sizeof b, "%s", line ? line : "");
    for (char *p = b; *p; p++) if (*p == '\t') *p = ' ';
    char cmd[32], side[8], num[32];
    if (sscanf(b, " %31s %7s %31s", cmd, side, num) != 3) return 0;
    for (char *p = cmd; *p; p++) *p = (char)tolower((unsigned char)*p);
    int abs = 0;
    if (!strcmp(cmd, "tempo")) abs = 1;
    else if (!strcmp(cmd, "tempo_nudge")) abs = 0;
    else return 0;
    char sd = (char)toupper((unsigned char)side[0]);
    if (sd != 'A' && sd != 'B') return 0;
    *deck = sd == 'B'; *absolute = abs; *pct = atof(num);
    return 1;
}
static double drift_tempo(double eff, double track_bpm, double target, double range, double tempo, double dt) {
    if (target < 60 || track_bpm <= 0 || eff <= 0 || dt <= 0) return tempo;
    double goal = target;
    while (goal > eff * 1.414 && goal > 40) goal *= 0.5;
    while (goal * 1.414 < eff) goal *= 2;
    double err = goal - eff;
    if (fabs(err) < 0.05) return tempo;
    double step = eff * 0.0004 * dt;
    if (step > fabs(err)) step = fabs(err);
    if (err < 0) step = -step;
    double t = (eff + step) / track_bpm - 1.0;
    if (t > range) t = range; if (t < -range) t = -range;
    return t;
}
static int tempo_leader(void) {
    if (g_set.automix == AM_OFF || g_set.automix_target_bpm < 60) return -1;
    if (M.st == ST_RIDING || M.st == ST_OUT || M.st == ST_WAITING || M.st == ST_HOLD) return -1;
    if (g_set.automix == AM_SOLO) {
        if (M.st == ST_LOADING || M.st == ST_ARMED) return M.cur;
        int a = playing(&g_eng.deck[0]), b = playing(&g_eng.deck[1]);
        if (a && !b) return 0; if (b && !a) return 1;
        return -1;
    }
    int cpu = g_set.automix == AM_VS_A ? 0 : 1;
    if (M.st == ST_ON && playing(&g_eng.deck[cpu]) && !g_eng.deck[cpu].sync) return cpu;
    return -1;
}
static void drift_leader(double dt) {
    int k = tempo_leader(); if (k < 0) return;
    Deck *d = &g_eng.deck[k];
    if (!d->track || d->sync || M.brake_on[k] || d->track->bpm <= 0) return;
    if (now_seconds() < Tq.hold_until[k]) return;
    double t = drift_tempo(deck_bpm(d), d->track->bpm, g_set.automix_target_bpm, d->range, d->tempo, dt);
    if (t == d->tempo) return;
    d->tempo = t;
    static double logged;
    if (now_seconds() - logged > 5) { logged = now_seconds();
        od2_log("automix tempo: deck %c drifting toward %d (now %.1f)", 'A' + k, g_set.automix_target_bpm, deck_bpm(d)); }
}
const char *automix_transition_name(void) {
    if (!expressive()) return "classic";
    if (M.st == ST_ARMED || M.st == ST_RIDING || M.st == ST_OUT) return TR_NAME[M.tr < NTR ? M.tr : 0];
    return "none";
}
const char *automix_glitch_name(void) { return Gl.on && Gl.kind >= 0 && Gl.kind < NGL ? GL_NAME[Gl.kind] : "off"; }

static int self_fail;
static void self_check(int cond, const char *msg) { if (!cond) { od2_log("amselftest: FAIL %s", msg); self_fail = 1; } }
void automix_selftest(void) {
    self_fail = 0;
    PickIn z = { 0.02, 1, 1, -1, -1, 0, 100, 1 };
    self_check(pick_style(&z) == TR_BLEND, "intensity 0");
    z.intensity = 80; z.glitch = 0;
    self_check(pick_style(&z) != TR_GLITCH, "glitch 0");
    z.glitch = 100; z.energy = 1; z.fit = 0; z.rel = 0.05;
    self_check(pick_style(&z) == TR_GLITCH, "glitch on a break");
    self_check(clamp_glitch_beats(1, 40) == 8 && clamp_glitch_beats(0, 40) == 16, "glitch length cap");
    int deck = 0, abs = 0; double pct = 0;
    self_check(automix_parse_tempo("tempo A 4.5", &deck, &abs, &pct) == 1 && deck == 0 && abs && fabs(pct - 4.5) < 1e-6, "tempo A");
    self_check(automix_parse_tempo("tempo_nudge B -0.5", &deck, &abs, &pct) == 1 && deck == 1 && !abs && fabs(pct + 0.5) < 1e-6, "tempo_nudge");
    self_check(automix_parse_tempo("genius\ton", &deck, &abs, &pct) == 0, "genius line stayed a set command");
    self_check(automix_parse_tempo("add\tNight\t/music/a.wav\tNight", &deck, &abs, &pct) == 0, "add line stayed a set command");
    g_eng.deck[0].range = 0.16; g_eng.deck[0].tempo = 0; g_eng.deck[0].sync = 0;
    g_set.automix = AM_OFF; M.st = ST_IDLE; Gl.on = 0;
    automix_tempo_command(0, 40, 1);
    self_check(fabs(g_eng.deck[0].tempo - 0.16) < 1e-6, "clamp");
    g_set.automix = AM_SOLO; M.mode = AM_SOLO; M.st = ST_RIDING;
    automix_tempo_command(0, 5, 1);
    self_check(Tq.abs_on[0] == 1 && fabs(g_eng.deck[0].tempo - 0.16) < 1e-6, "deferred during mix");
    M.st = ST_IDLE; flush_tempo();
    self_check(Tq.abs_on[0] == 0 && fabs(g_eng.deck[0].tempo - 0.05) < 1e-6, "applied after mix");
    double moved = (drift_tempo(114.7, 120, 130, 0.16, 114.7 / 120.0 - 1, 1) + 1) * 120 - 114.7;
    self_check(moved > 0.02 && moved < 0.12, "drift rate");
    self_check(fabs(drift_tempo(100, 100, 128, 0.16, 0, 0)) < 1e-9, "no drift at dt 0");
    g_set.automix = AM_OFF; M.st = ST_IDLE; M.mode = AM_OFF;
    od2_log("amselftest: %s", self_fail ? "FAIL" : "PASS");
}

/* ---- AUTOMIX (both decks) ------------------------------------------------ */
static void solo(const char *cache) {
    Deck *D = g_eng.deck;
    int pa = playing(&D[0]), pb = playing(&D[1]);
    if (M.st == ST_HOLD) {
        if (pa + pb == 1 && !D[pa ? 0 : 1].loop_on) go(ST_IDLE);
        return;
    }
    if (M.st == ST_IDLE) {
        if (pa + pb != 1) return;                      /* silence: you start; both: you are mixing */
        M.cur = pa ? 0 : 1; M.inc = !M.cur; M.x_owned = 0; M.pressed = 0;
        Deck *c = &D[M.cur], *i = &D[M.inc];
        if (M.killed[M.cur]) {                         /* a mix you took over left its bass down: back up, gently */
            if (c->eq[2] < 0.5f) { c->eq[2] = fminf(0.5f, c->eq[2] + 0.01f); return; }
            M.killed[M.cur] = 0;
        }
        M.killed[M.inc] = 0;
        if (c->sync) deck_sync_toggle(c);              /* keeps its tempo: loading the other deck cannot pull it */
        if (!analysed_ok(c->track)) return;
        if (i->track && strcmp(i->track->path, c->track->path) && !library_played(i->track->path)) {
            snprintf(M.wanted, sizeof M.wanted, "%s", i->track->path);   /* you loaded it: that one */
        } else {
            /* GENIUS_V1: closest tempo, key and energy in the set (else the folder); none: in order */
            static double g_next;                      /* while waiting, look again every 2 s (not every frame) */
            if (g_set.automix_pick && now_seconds() < g_next) return;
            int g = g_set.automix_pick ? genius_pick(cache, c, i->track ? i->track->path : NULL, M.wanted, sizeof M.wanted) : 0;
            if (g < 0) { g_next = now_seconds() + 2; toast_once("AUTOMIX GENIUS: analysing the set first"); return; }
            g_next = 0;
            if (g > 0) {
                load_wanted(i, cache); go(ST_LOADING);
                ui_toast("AUTOMIX GENIUS: %s", g_why);
                return;
            }
            /* SETS_V1: the active set, in its order; no set (or an empty one): the folder on screen */
            int r = sets_next(c->track->path, i->track ? i->track->path : NULL, M.wanted, sizeof M.wanted);
            if (r == 0) { toast_once("AUTOMIX: end of the set"); return; }
            if (r < 0 && !pick_next(c->track->path, i->track ? i->track->path : NULL, deck_bpm(c), M.wanted, sizeof M.wanted)) {
                toast_once("AUTOMIX: no unplayed track with a close tempo in this folder"); return;
            }
        }
        load_wanted(i, cache); go(ST_LOADING);
        return;
    }
    Deck *c = &D[M.cur], *i = &D[M.inc];
    if (!playing(c)) { go(ST_HOLD); return; }
    if (M.st == ST_LOADING) {
        if (playing(i)) { go(ST_HOLD); return; }
        Shape sc, si;
        if (!shape_of(c->track, &sc) || !shape_of(i->track, &si)) return;
        if (!plan(c, &sc, &si)) { toast_once("AUTOMIX: too late to mix this one in"); return; }
        if (expressive()) {
            place_hotcues(c, &sc); place_hotcues(i, &si);
            M.energy_drop = exit_is_soft(&sc);
            align_plan(&sc, deck_seconds(c));
            choose_style(c, i);
            cue_incoming_ex(i, &si);
            ui_toast("AUTOMIX: %s  %s in at %d:%02d", TR_NAME[M.tr], i->track->title, (int)M.start / 60, (int)M.start % 60);
        } else {
            cue_incoming(i, &si);
            ui_toast("AUTOMIX: %s in at %d:%02d", i->track->title, (int)M.start / 60, (int)M.start % 60);
        }
        i->volume = 1; i->eq[0] = i->eq[1] = 0.5f; i->eq[2] = 0; M.killed[M.inc] = 1;
        set_x(side(M.cur));
        go(ST_ARMED);
        return;
    }
    if (expressive()) accent_service(c);
    if (x_touched() || loop_user(c) || (expressive() && perf_user(c))) { go(ST_HOLD); ui_toast("AUTOMIX: you have it"); return; }
    double p = deck_seconds(c), beat = M.bar / 4;
    if (M.st == ST_ARMED) {
        if (playing(i)) { go(ST_HOLD); return; }       /* you started it yourself */
        if (p >= M.start - beat && p < M.start - 0.02) { press_synced(i); M.pressed = 1; go(ST_RIDING); }
        else if (p >= M.start) {                       /* missed it (a jump): next phrase */
            M.start += 4 * M.bar;
            if (M.start > M.exit_at - 2 * M.bar) go(ST_LOADING);
        }
        return;
    }
    if (M.st == ST_RIDING) {
        if (!playing(i) || loop_user(i) || (expressive() && perf_user(i))) { go(ST_HOLD); return; }
        if (expressive() && M.tr != TR_BLEND) { ride_styled(c, i); return; }
        double e = M.exit_at;
        if (p < e - M.bar) {
            double f = (p - M.start) / (e - M.bar - M.start); if (f < 0) f = 0;
            set_x(side(M.cur) + (0.5f - side(M.cur)) * (float)f);
        } else if (p < e) {
            float f = (float)((p - (e - M.bar)) / M.bar);
            c->eq[2] = 0.5f * (1 - f); i->eq[2] = 0.5f * f; set_x(0.5f);
            M.killed[M.cur] = 1; M.killed[M.inc] = 0;
        } else if (p < e + 8 * M.bar) {
            c->eq[2] = 0; i->eq[2] = 0.5f;
            set_x(0.5f + (side(M.inc) - 0.5f) * (float)((p - e) / (8 * M.bar)));
        } else {
            set_x(side(M.inc));
            if (i->playing && !i->play_wait) {
                deck_play(c);                          /* pause the old one: it is out of the mix */
                c->eq[2] = 0.5f; M.killed[M.cur] = 0;
                if (i->sync) deck_sync_toggle(i);      /* keeps the tempo; the next load cannot pull it */
            }
            go(ST_IDLE);
        }
    }
}

/* ---- VS COMPUTER (one deck) ---------------------------------------------- */
static int v_touched(const Deck *d) { return fabsf(d->volume - M.v_set) > 0.06f; }
static void set_v(Deck *d, float v) { d->volume = v; M.v_set = v; }

static void vs(int cpu, const char *cache) {
    Deck *h = &g_eng.deck[!cpu], *me = &g_eng.deck[cpu];
    M.cur = !cpu; M.inc = cpu;
    if (M.st == ST_HOLD) { if (!playing(me)) go(ST_IDLE); return; }
    if (M.st == ST_IDLE) {
        if (playing(me)) { go(ST_HOLD); return; }      /* you are playing my deck */
        if (!playing(h) || !analysed_ok(h->track)) return;
        if (me->track && strcmp(me->track->path, h->track->path) && !library_played(me->track->path))
            snprintf(M.wanted, sizeof M.wanted, "%s", me->track->path);   /* already on my deck, not played yet */
        else if (!pick_next(h->track->path, me->track ? me->track->path : NULL, deck_bpm(h), M.wanted, sizeof M.wanted)) {
            toast_once("VS COMPUTER: no unplayed track with a close tempo in this folder"); return;
        }
        load_wanted(me, cache); go(ST_LOADING);
        return;
    }
    if (M.st == ST_LOADING || M.st == ST_ARMED) {
        if (playing(me)) { go(ST_HOLD); return; }
        if (!playing(h)) return;                       /* wait for you */
        if (M.st == ST_LOADING) {
            Shape sh, sm;
            if (!shape_of(h->track, &sh) || !shape_of(me->track, &sm)) return;
            if (!plan(h, &sh, &sm)) return;
            if (expressive()) {
                place_hotcues(me, &sm);
                M.energy_drop = exit_is_soft(&sh);
                align_plan(&sh, deck_seconds(h));
                choose_style(h, me);
                cue_incoming_ex(me, &sm);
            } else cue_incoming(me, &sm);
            set_v(me, 0); me->eq[0] = me->eq[1] = 0.5f; me->eq[2] = 0;
            ui_toast("VS COMPUTER: deck %c comes in at %d:%02d of your track", 'A' + cpu, (int)M.start / 60, (int)M.start % 60);
            go(ST_ARMED);
            return;
        }
        double p = deck_seconds(h), beat = M.bar / 4;
        if (p >= M.start - beat && p < M.start - 0.02) { press_synced(me); go(ST_RIDING); }
        else if (p >= M.start) go(ST_LOADING);          /* you jumped: plan again */
        return;
    }
    if (expressive() && M.st == ST_ON) accent_service(me);
    if (!playing(me) || v_touched(me) || loop_user(me) || (expressive() && perf_user(me))) { go(ST_HOLD); return; }
    if (M.st == ST_RIDING) {                           /* my fader up to the exit, then my bass */
        double p = deck_seconds(h), e = M.exit_at;
        if (!playing(h)) p = e;                        /* you left: I am in */
        if (p < e - M.bar) { double f = (p - M.start) / (e - M.bar - M.start); set_v(me, (float)(f < 0 ? 0 : f)); }
        else if (p < e) { set_v(me, 1); me->eq[2] = 0.5f * (float)((p - (e - M.bar)) / M.bar); }
        else {
            set_v(me, 1); me->eq[2] = 0.5f;
            if (me->sync) deck_sync_toggle(me);        /* your next load cannot pull my tempo */
            Shape sm; M.out_at = shape_of(me->track, &sm) ? sm.outro_start : deck_length(me) - 16 * 240.0 / me->track->bpm;
            M.bar = sm.bar > 0 ? sm.bar : 240.0 / me->track->bpm;
            go(ST_ON);
        }
        return;
    }
    double q = deck_seconds(me);
    if (M.st == ST_ON && q >= M.out_at) {
        if (playing(h)) go(ST_OUT);
        else { loop_bar_here(me); go(ST_WAITING); toast_once("VS COMPUTER: your turn -- I loop until you play"); }
        return;
    }
    if (M.st == ST_WAITING && playing(h) && h->sync) {  /* you are in and synced: I leave from the loop */
        if (me->loop_on) deck_loop_toggle(me);
        M.loop_want[me->id] = 0;
        M.out_at = deck_seconds(me); go(ST_OUT);
        return;
    }
    if (M.st == ST_OUT) {
        float f = (float)((q - M.out_at) / (8 * M.bar));
        if (f < 1) set_v(me, 1 - f);
        else {
            deck_play(me); set_v(me, 1);
            go(ST_IDLE);
        }
    }
}

/* ---- entry ----------------------------------------------------------------- */
int automix_multiplayer(void) { return layout_single_multiplayer() || g_set.sharing == 3; }

void automix_tick(const char *cache_dir) {
    static int booted; if (!booted) { M.last_tr = M.prev_tr = -1; booted = 1; }
    static double last_tick;
    double now = now_seconds(), dt = now - last_tick;
    if (!(dt > 0 && dt < 0.5)) dt = 0.016;
    last_tick = now;
    fx_dry_pending();
    flush_tempo();
    int mode = g_set.automix;
    if (mode != M.mode) {                              /* switching modes: dry what automix owns; bass only when staying on */
        int last_tr = M.last_tr, prev_tr = M.prev_tr;
        release_performance(1);
        if (mode != AM_OFF)                            /* switching off leaves the mix exactly as it is */
            for (int k = 0; k < 2; k++) if (M.killed[k] && g_eng.deck[k].eq[2] < 0.5f) g_eng.deck[k].eq[2] = 0.5f;
        memset(&M, 0, sizeof M); M.mode = mode; M.last_tr = last_tr; M.prev_tr = prev_tr;
    }
    if (mode != AM_OFF) drift_leader(dt);
    if (mode == AM_OFF) return;
    if (mode == AM_SOLO) {
        if (automix_multiplayer()) { toast_once("AUTOMIX is off in multiplayer -- use VS COMPUTER"); return; }
        solo(cache_dir);
    } else {
        if (remote_library_client()) { toast_once("VS COMPUTER runs on the host"); return; }
        /* a one-deck multiplayer screen only renders its own deck: the computer has nowhere to play */
        if (layout_single_multiplayer()) { toast_once("VS COMPUTER needs both decks on this screen"); return; }
        vs(mode == AM_VS_A ? 0 : 1, cache_dir);
    }
}

int automix_on(void) { return g_set.automix == AM_SOLO; }

/* the one-press switch: AUTOMIX on, or off (from AUTOMIX or VS COMPUTER) */
void automix_toggle(void) {
    if (g_set.automix != AM_OFF) {
        g_set.automix = AM_OFF;
        ui_toast("AUTOMIX OFF -- the mix is yours");
        return;
    }
    if (automix_multiplayer() || remote_library_client()) { ui_toast("AUTOMIX is off in multiplayer"); return; }
    g_set.automix = AM_SOLO;
    Deck *D = g_eng.deck;
    int pa = playing(&D[0]), pb = playing(&D[1]);
    if (!pa && !pb) {                                  /* silence: start the loaded deck (A first) */
        int k = D[0].track ? 0 : D[1].track ? 1 : -1;
        char first[1024];
        if (k < 0 && sets_next(NULL, NULL, first, sizeof first) == 1) {   /* SETS_V1: nothing loaded: the set's first track */
            deck_load(&D[0], track_load(first, g_eng.rate, track_cache_dir(), 1));
            if (D[0].track) k = 0;
        }
        if (k >= 0) {
            g_eng.xfade = side(k);
            deck_play(&D[k]);
            if (D[k].track) library_mark_played(D[k].track->path);
            ui_toast(sets_active() >= 0 && sets_tracks(sets_active()) ? "AUTOMIX ON -- playing deck %c, then the set %s in order" : "AUTOMIX ON -- playing deck %c, then the folder on screen in order%s", 'A' + k, sets_active() >= 0 && sets_tracks(sets_active()) ? sets_name(sets_active()) : "");
        } else ui_toast("AUTOMIX ON -- load a track and press PLAY");
    } else if (sets_active() >= 0 && sets_tracks(sets_active())) ui_toast("AUTOMIX ON -- next: the set %s, in order", sets_name(sets_active()));
    else ui_toast("AUTOMIX ON -- next: the folder on screen, in order");
}

const char *automix_state(void) {
    static const char *S[] = { "idle", "loading", "armed", "mixing", "hands off", "in", "waiting", "leaving" };
    return S[M.st];
}
