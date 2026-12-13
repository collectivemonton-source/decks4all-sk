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
} M;

static float side(int deck) { return deck ? 1.f : 0.f; }
static int playing(const Deck *d) { return d->playing || d->play_wait; }
static int analysed_ok(const Track *t) {
    return t && atomic_load(&t->analysed) == 1 && t->bpm > 0 && atomic_load(&t->decode_state) == 1 && t->wave;
}
static void toast_once(const char *s) { if (!M.told) { ui_toast("%s", s); M.told = 1; } }
static void go(int st) { M.st = st; M.told = 0; }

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
}

static void set_x(float x) { g_eng.xfade = x; M.x_set = x; M.x_owned = 1; }
static int x_touched(void) { return M.x_owned && fabsf(g_eng.xfade - M.x_set) > 0.06f; }

static int load_wanted(Deck *d, const char *cache) {
    if (d->track && !strcmp(d->track->path, M.wanted)) return 1;
    deck_load(d, track_load(M.wanted, g_eng.rate, cache, 1));
    return 1;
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
        } else if (!pick_next(c->track->path, i->track ? i->track->path : NULL, deck_bpm(c), M.wanted, sizeof M.wanted)) {
            toast_once("AUTOMIX: no unplayed track with a close tempo in this folder"); return;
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
        cue_incoming(i, &si);
        i->volume = 1; i->eq[0] = i->eq[1] = 0.5f; i->eq[2] = 0; M.killed[M.inc] = 1;
        set_x(side(M.cur));
        ui_toast("AUTOMIX: %s in at %d:%02d", i->track->title, (int)M.start / 60, (int)M.start % 60);
        go(ST_ARMED);
        return;
    }
    if (x_touched() || c->loop_on) { go(ST_HOLD); ui_toast("AUTOMIX: you have it"); return; }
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
        if (!playing(i) || i->loop_on) { go(ST_HOLD); return; }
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
            cue_incoming(me, &sm);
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
    if (!playing(me) || v_touched(me) || me->loop_on != (M.st == ST_WAITING)) { go(ST_HOLD); return; }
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
    int mode = g_set.automix;
    if (mode != M.mode) {                              /* switching modes: give back any bass it pulled */
        for (int k = 0; k < 2; k++) if (M.killed[k] && g_eng.deck[k].eq[2] < 0.5f) g_eng.deck[k].eq[2] = 0.5f;
        memset(&M, 0, sizeof M); M.mode = mode;
    }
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

const char *automix_state(void) {
    static const char *S[] = { "idle", "loading", "armed", "mixing", "hands off", "in", "waiting", "leaving" };
    return S[M.st];
}
