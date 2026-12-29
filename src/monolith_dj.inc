/* DJTAB_V1: the MONOLITH DJ tab, included by ui.c after monolith_ui.inc.
 * Layout from monolith-dj/ux/v7/MEDIDAS_DJ.md (1280 x 720 units, scaled to
 * the screen). Live visual behind everything, panels at 93 % black.
 * Decks L / R, tracks A-D, clip grids 4x4 (or one 8x8), console L / 808 / R,
 * 808 strip at the bottom. Text is English (Monton 2026-12-23). */

enum { TAB_DJ, TAB_LIVE, TAB_VISUAL, TAB_SAMPLER, TAB_808, TAB_SEARCH, NTABS };
#define BEAT_NAME "BEAT"   /* NAME_V1: the 808 channel's name, one place to change it */
static const char *TAB_NAME[NTABS] = { "DJ", "LIVE", "VISUAL", "SAMPLER", BEAT_NAME, "SEARCH" };
static int g_mono_tab = TAB_DJ;
static int g_ctl_open;                            /* MONOPAD_V1: CONTROLS is up (monolith_controls.inc) */
static int g_dj_8x8;                              /* 0: two 4x4 grids, 1: one 8x8 */
static int g_dj_bank[2];                          /* 0: clips 1-4, 1: clips 5-8 */

static int g_room_open;                           /* ROOM_V1: the ROOM panel is up (monolith_room.inc) */
static void room_open(void); static void room_shut(void); static void room_tap(int act, int n); static void draw_room(void); static void room_marks(void);
static void imp_leave(void);                   /* IMPORT_V1 */
void mono_tab_set(int t) {
    if (t < 0) t = NTABS - 1; if (t >= NTABS) t = 0;
    if (t != g_mono_tab) imp_leave();           /* a file only being listened to does not stay in the beat */
    g_mono_tab = t; g_ctl_open = 0; if (g_room_open) room_shut();
}
void mono_tab_step(int d) { mono_tab_set(g_mono_tab + d); }
int  mono_tab(void) { return g_mono_tab; }

static const Col DJ_L = { 47, 140, 255, 255 }, DJ_LT = { 90, 165, 255, 255 };
static const Col DJ_R = { 255, 90, 31, 255 }, DJ_RT = { 255, 122, 69, 255 };
static const Col DJ_PK = { 255, 61, 154, 255 }, DJ_PANEL = { 6, 4, 9, 255 }, DJ_PLUS = { 141, 135, 148, 255 };
static const Col DJ_TR[4]  = { { 255, 61, 154, 255 }, { 255, 90, 31, 255 }, { 155, 107, 255, 255 }, { 47, 140, 255, 255 } };
static const Col DJ_TRT[4] = { { 255, 61, 154, 255 }, { 255, 122, 69, 255 }, { 171, 130, 255, 255 }, { 90, 165, 255, 255 } };

/* g_djs, g_djsy: screen px per layout unit (declared in monolith_ui.inc) */
static inline int UX(float v) { return (int)lroundf(v * g_djs); }
static inline int UY(float v) { return (int)lroundf(v * g_djsy); }
static inline int UF(float v) { int p = (int)lroundf(v * g_djsy); return p < 9 ? 9 : p; }

/* ---- touch targets, rebuilt every frame ---- */
enum { HT_GPMODE = 899, HT_CARDBOARD, HT_ROOMGO, HT_ROOM, HT_TAB = 0, HT_GRIDMODE, HT_CLIP, HT_BANK, HT_SCENE, HT_KNOB, HT_FADER, HT_XF, HT_AI, HT_STEP, HT_808LVL, HT_STOPG, HT_REMIXG,
       HT_INST, HT_ICLOSE, HT_ITRK, HT_ISL, HT_ICLIP, HT_ISTEP, HT_IPLAY, HT_ICLR, HT_IDECK, HT_IROW,   /* INST_V1 */
       HT_ISYN, HT_ISEG, HT_IPRE, HT_IPSTEP, HT_IVIEW, HT_IKEY, HT_ISCALE, HT_IOCT, HT_IBARS, HT_IPAGE };   /* RACK_V1, SCALE_V1: monolith_rack.inc */
/* TRANSPORT_V1 + AUDIOSET_V1 (monolith_transport.inc) */
enum { HT_TCUE = 200, HT_TPLAY, HT_TSYNC, HT_TLOOPM, HT_TLOOP, HT_TLOOPP, HT_TMORE, HT_TEMPOV, HT_TEMPO, HT_DHOT, HT_DLDUP, HT_DLDDN,
       HT_DSONG, HT_DKEY, HT_DPH, HT_DBLK, HT_CAUDIO, HT_CALLY, HT_AMODE, HT_ADEV, HT_ASCR, HT_ABLK, HT_AMIX, HT_ALVL, HT_ATEST };
static void dj_transport(int k); static void dj_tempo(int k); static void dj_drawer(int k); static void tr_tick(void); static void draw_audioset(void);
static struct { int open, g, t, c; Uint32 clr_ms; int snd, low, page, key; } g_inst;   /* INST_V1: the instrument open from a track icon */
static void dj_inst(void);
typedef struct { int x, y, w, h, kind, a, b, c; } DjHit;
static void room_touched(const DjHit *h);
static DjHit g_djhit[256];
static int transport_touch_down(DjHit *h, int x, int y); static int transport_drag(int x, int y); static void transport_up(void);
static int tr_drawer_open(int k);
static void dj_hit(int x, int y, int w, int h, int kind, int a, int b, int c) {
    if (g_ndjhit < 256) g_djhit[g_ndjhit++] = (DjHit){ x, y, w, h, kind, a, b, c };
}
static struct { int kind, a, b, x, w, y, h; } g_djdrag = { -1, 0, 0, 0, 0, 0, 0 };
static int  tabs_touch_down(DjHit *h, int x, int y);   /* TABS_V1, monolith_tabs.inc */
static int  mm_tap(const DjHit *h); static void draw_midimap(void);   /* MIDIMAP_V1 */
static int  tabs_touch_move(int x, int y);
static void tabs_touch_up(int x, int y);
static void draw_gamepad(void); static void draw_tab_body(void); static void draw_controls(void); static void draw_macros(void); static void dj_strip(int k, int y, int h);
static void dj_header(const char *label, const char *title, const char *sub);

static void dj_panel(int x, int y, int w, int h, int a) { cola(DJ_PANEL, (Uint8)a); fill(x, y, w, h); }

/* track icons: pads, wave, granular, bars */
static void dj_icon(int kind, int x, int y, int s, Col c) {
    col(c);
    if (kind == 0) {                                   /* DRUMS: 2 x 3 pads */
        int q = s / 3 - 1;
        for (int r = 0; r < 2; r++) for (int k = 0; k < 3; k++) fill(x + k * (q + 2), y + r * (q + 2) + s / 6, q, q);
    } else if (kind == 1) {                            /* SYNTH: one sine */
        int px = x, py = y + s / 2;
        for (int i = 1; i <= s; i++) {
            int nx = x + i, ny = y + s / 2 - (int)(sinf(i * 6.2831853f / s) * s * 0.38f);
            SDL_RenderDrawLine(R, px, py, nx, ny); SDL_RenderDrawLine(R, px, py + 1, nx, ny + 1); px = nx; py = ny;
        }
    } else if (kind == 2) {                            /* PAD / GRANULAR: zigzag */
        int pts[7][2] = { {0,90}, {18,15}, {33,75}, {50,15}, {66,75}, {83,15}, {100,90} }, px = x, py = y + s * 90 / 100;
        for (int i = 1; i < 7; i++) {
            int nx = x + pts[i][0] * s / 100, ny = y + pts[i][1] * s / 100;
            SDL_RenderDrawLine(R, px, py, nx, ny); SDL_RenderDrawLine(R, px + 1, py, nx + 1, ny); px = nx; py = ny;
        }
    } else {                                           /* BASS: bars */
        static const int H[7] = { 90, 50, 70, 100, 60, 40, 20 };
        for (int i = 0; i < 7; i++) { int h = s * H[i] / 100; fill(x + i * s / 7, y + (s - h) / 2, s / 14 + 1, h); }
    }
}

/* the formula as colored letters: A1+B3 ... (track colors, gray +) */
static float dj_formula(int font, int px, float x, float y, const char *f, int dim, int right) {
    if (!f[0]) return 0;
    char tok[8]; float w = 0;
    /* measure first when right-aligned */
    if (right) {
        float tw = 0;
        for (const char *p = f; *p; ) {
            if (*p == '+') { tw += text_w(font, px, "+"); p++; continue; }
            int n = 0; while (p[n] && p[n] != '+' && n < 6) n++;
            memcpy(tok, p, n); tok[n] = 0; tw += text_w(font, px, tok); p += n;
        }
        x -= tw;
    }
    for (const char *p = f; *p; ) {
        if (*p == '+') { w += text(font, px, x + w, y, DJ_PLUS, "+"); p++; continue; }
        int n = 0; while (p[n] && p[n] != '+' && n < 6) n++;
        memcpy(tok, p, n); tok[n] = 0;
        int t = tok[0] - 'A'; Col c = t >= 0 && t < 4 ? DJ_TRT[t] : DJ_PK;
        w += text(font, px, x + w, y, dim ? WHITE_ : c, tok); p += n;
    }
    return w;
}

/* a small waveform from the track's analysis columns: zoomed view + whole track */
static void dj_wave(const Deck *d, int x, int y, int w, int h) {
    const Track *t = d->track;
    dj_panel(x, y, w, h, 237);
    if (!t || !t->wave) return;
    int cols = atomic_load(&((Track *)t)->wave_cols);
    if (cols <= 0) return;
    int zh = h * 7 / 10, oh = h - zh - UY(4), cy = y + zh / 2;
    double pos = g_disp[d->id];
    double span = deck_has_grid(d) ? 16 * 60.0 / t->bpm : 8.0;   /* 16 beats across */
    double spp = span / w;
    static SDL_Rect r[1024]; int n = 0;
    for (int i = 0; i < w && n < 1024; i++) {
        double s = pos + (i - w / 2) * spp;
        int c = (int)(s * WAVE_CPS);
        if (c < 0 || c >= cols) continue;
        const uint8_t *m = t->wave + c * NBANDS;
        int v = m[BAND_LOW] > m[BAND_MID] ? m[BAND_LOW] : m[BAND_MID]; if (m[BAND_HIGH] > v) v = m[BAND_HIGH];
        float g = t->wave_gain > 0 ? t->wave_gain : 1.f;
        int a = (int)(v * g * (zh / 2 - 2) / 255.f); if (a > zh / 2 - 1) a = zh / 2 - 1;
        r[n++] = (SDL_Rect){ x + i, cy - a, 1, 2 * a + 1 };
    }
    cola(DJ_PK, 230); SDL_RenderFillRects(R, r, n);
    /* beat lines */
    if (deck_has_grid(d)) {
        double per = 60.0 / t->bpm;
        long k0 = (long)ceil((pos - span / 2 - t->first_beat) / per), k1 = (long)floor((pos + span / 2 - t->first_beat) / per);
        for (long k = k0; k <= k1; k++) {
            int bx = x + w / 2 + (int)((t->first_beat + k * per - pos) / spp);
            cola(WHITE_, (k % 4 + 4) % 4 == 0 ? 120 : 40); fill(bx, y, 1, zh);
        }
    }
    col(WHITE_); fill(x + w / 2 - 1, y, 2, zh);
    /* whole track */
    double len = deck_length(d);
    if (len <= 0) return;
    int oy = y + zh + UY(4), ocy = oy + oh / 2; n = 0;
    for (int i = 0; i < w && n < 1024; i++) {
        int c = (int)((double)i / w * len * WAVE_CPS);
        if (c >= cols) break;
        const uint8_t *m = t->wave + c * NBANDS;
        int v = m[BAND_LOW] > m[BAND_MID] ? m[BAND_LOW] : m[BAND_MID];
        int a = v * (oh / 2) / 255; r[n++] = (SDL_Rect){ x + i, ocy - a, 1, 2 * a + 1 };
    }
    cola(DJ_PK, 150); SDL_RenderFillRects(R, r, n);
    int px = x + (int)(pos / len * w);
    cola(BLACK_, 110); fill(x, oy, px - x, oh);
    col(WHITE_); fill(px, oy, 2, oh);
}

/* one clip cell: notes (4 lanes), name bottom right, states */
static void dj_clip(int g, int t, int c, int x, int y, int w, int h, int fsz) {
    int used = groove_clip_used(g, t, c), play = groove_playing_g(g, t) == c, q = groove_queued_g(g, t) == c && !play;
    int tc = t & 3;
    dj_hit(x, y, w, h, HT_CLIP, g, t, c);
    if (!used) {
        cola(BLACK_, 36); fill(x, y, w, h); cola(WHITE_, 77); frame(x, y, w, h);
        text_c(F_BOLD, fsz, x + w / 2.f, y + h / 2.f - fsz * 0.6f, WHITE_, "+");
        return;
    }
    int stopping = play && groove_queued_g(g, t) == -1;
    if (stopping) { int blink = (SDL_GetTicks() / 250) % 2; cola(DJ_TR[tc], blink ? 255 : 120); fill(x, y, w, h); }
    else if (play) { col(DJ_TR[tc]); fill(x, y, w, h); }
    else { cola(BLACK_, 232); fill(x, y, w, h); cola(DJ_TR[tc], 48); fill(x, y, w, h); }
    /* notes: 4 lanes, 16 steps */
    int lx = x + UX(6), lw = w - UX(12), ly = y + UY(8), lh = (h - UY(8) - fsz - UY(10)) / 4;
    if (lh < 2) lh = 2;
    Col nc = play ? BLACK_ : DJ_TRT[tc];
    for (int r = 0; r < 4; r++) {
        cola(play ? BLACK_ : DJ_TRT[tc], 50); fill(lx, ly + r * lh + lh / 2, lw, 1);
        for (int s = 0; s < 16; s++) {
            if (!groove_mini(g, t, c, r, s)) continue;                       /* LONGCLIP_V1: the whole loop */
            cola(nc, (Uint8)(play ? 255 : 230)); fill(lx + s * lw / 16, ly + r * lh + 1, lw / 16 - 1 > 1 ? lw / 16 - 1 : 1, lh - 2 > 2 ? lh - 2 : 2);
        }
    }
    char nm[4] = { (char)('A' + (g == 2 ? t : tc)), (char)('1' + c), 0, 0 };
    text_r(F_BOLD, fsz, x + w - UX(7), y + h - UY(6) - fsz, play ? BLACK_ : WHITE_, nm);
    if (stopping) text(F_BOLD, UF(16), x + UX(6), y + h - UY(6) - fsz, BLACK_, "STOP");
    if (play) {
        col(WHITE_); frame(x, y, w, h); frame(x + 1, y + 1, w - 2, h - 2);
        double b = groove_beat(); float f = (float)(b / 4 - floor(b / 4)); int nb = groove_bars(g, t, c);
        if (nb > 1) { int p = groove_clip_pos(g, t); f = ((p < 0 ? 0 : p / 16) + f) / nb; }
        col(WHITE_); fill(x, y + h - UY(6), (int)(w * f), UY(6));
    } else if (q) {
        col(WHITE_); for (int i = 0; i < UX(4); i++) frame(x + i, y + i, w - 2 * i, h - 2 * i);
    }
}

/* a horizontal mini slider row of the console: label + rail + knob */
static void dj_knob_row(int x, int y, int w, const char *label, float v, int ch, int row, Col kc) {
    text(F_BOLD, UF(21), x, y, WHITE_, label);
    int ry = y + UY(27), rh = UY(4); if (rh < 2) rh = 2;
    cola(WHITE_, 60); fill(x, ry, w, rh);
    int kx = x + (int)(v * (w - UX(8)));
    float c = fabsf(v - 0.5f) > 0.02f ? 1 : 0;
    col(c ? kc : WHITE_); fill(kx, ry - UY(5), UX(8), UY(14));
    if (c) { cola(kc, 200); int a = x + w / 2, b = kx + UX(4); fill(a < b ? a : b, ry, abs(b - a), rh); }
    dj_hit(x - UX(4), y - UY(2), w + UX(8), UY(38), HT_KNOB, ch, row, 0);
}

/* DECK34_V1: console channels 0..3 = 3, L, R, 4. 3 / 4 are the clips of each side. */
static const char *KROW[5] = { "gain", "hi", "mid", "low", "filter" };
static int ch_deck(int ch) { return ch == 1 ? 0 : ch == 2 ? 1 : -1; }
static const char *ch_grp(int ch) { return ch == 0 ? "L" : "R"; }
static float dj_knob_get(int ch, int row) {
    int k = ch_deck(ch);
    if (k < 0) {
        char id[16]; snprintf(id, sizeof id, "%s.%s", ch_grp(ch), KROW[row]);
        float v = groove_param_get(id);
        return row == 4 ? (v + 1) / 2 : v;
    }
    Deck *d = &g_eng.deck[k];
    switch (row) {
    case 0: return (d->trim_db + 12.f) / 24.f;
    case 1: return d->eq[0];
    case 2: return d->eq[1];
    case 3: return d->eq[2];
    default: return (g_ui.touch_filter[k] + 1) / 2;
    }
}
static int g_knob_nosnap;   /* GPSTICK_V1 */
static void dj_knob_set(int ch, int row, float v) {
    if (v < 0) v = 0; if (v > 1) v = 1;
    if (!g_knob_nosnap && fabsf(v - 0.5f) < 0.03f) v = 0.5f;   /* snaps to the middle (not for the gamepad's small steps) */
    int k = ch_deck(ch);
    if (k < 0) {
        char id[16]; snprintf(id, sizeof id, "%s.%s", ch_grp(ch), KROW[row]);
        groove_param_set(id, row == 4 ? v * 2 - 1 : v);
        return;
    }
    Deck *d = &g_eng.deck[k];
    switch (row) {
    case 0: deck_trim(d, v * 24.f - 12.f); break;
    case 1: d->eq[0] = v; break;
    case 2: d->eq[1] = v; break;
    case 3: d->eq[2] = v; break;
    default: g_ui.touch_filter[k] = v * 2 - 1;
    }
}
static float dj_fader_get(int ch) {
    int k = ch_deck(ch);
    if (k >= 0) return g_eng.deck[k].volume;
    char id[16]; snprintf(id, sizeof id, "%s.level", ch_grp(ch)); return groove_param_get(id) / 0.5f;
}
static void dj_fader_set(int ch, float v) {
    if (v < 0) v = 0; if (v > 1) v = 1;
    int k = ch_deck(ch);
    if (k >= 0) { g_eng.deck[k].volume = v; return; }
    char id[16]; snprintf(id, sizeof id, "%s.level", ch_grp(ch)); groove_param_set(id, v * 0.5f);
}
static float f808_get(void) { return groove_param_get("808.level") / 0.5f; }
static void  f808_set(float v) { if (v < 0) v = 0; if (v > 1) v = 1; groove_param_set("808.level", v * 0.5f); }

static void dj_console(void) {
    int cx = UX(496), cy = UY(84), cw = UX(288), chh = UY(548);
    dj_panel(cx, cy, cw, chh, 237);
    static const char *CH[4] = { "3", "L", "R", "4" };
    const Col CC[4] = { DJ_LT, DJ_L, DJ_R, DJ_RT };
    static const char *ROW[5] = { "GAIN", "HI", "MID", "LOW", "FILT" };
    for (int c = 0; c < 4; c++) {
        int x = UX(502 + 70 * c), w = UX(64);
        if (c == 0 || c == 3) { cola(CC[c], 255); frame(x, UY(90), w, UY(32)); frame(x + 1, UY(91), w - 2, UY(30)); text_c(F_BOLD, UF(24), x + w / 2.f, UY(92), CC[c], CH[c]); }
        else { col(CC[c]); fill(x, UY(90), w, UY(32)); text_c(F_BOLD, UF(24), x + w / 2.f, UY(92), BLACK_, CH[c]); }
        for (int r = 0; r < 5; r++) dj_knob_row(x, UY(130 + 38 * r), w, ROW[r], dj_knob_get(c, r), c, r, CC[c]);
        /* fader + meter */
        int fy = UY(334), fh = UY(232), rx = x + UX(16);
        cola(WHITE_, 50); fill(rx, fy, UX(6), fh);
        float v = dj_fader_get(c);
        int ky = fy + (int)((1 - v) * (fh - UY(26)));
        cola(CC[c], 230); fill(rx, ky + UY(13), UX(6), fy + fh - ky - UY(13));
        col(WHITE_); fill(rx + UX(3) - UX(20), ky, UX(40), UY(26));
        col(BLACK_); fill(rx + UX(3) - UX(20), ky + UY(12), UX(40), UY(2));
        dj_hit(x, fy - UY(10), w, fh + UY(20), HT_FADER, c, 0, 0);
        float vu = c == 0 ? groove_vu(0) : c == 3 ? groove_vu(1) : g_ui.vu[c - 1];
        static float hold[4]; hold[c] = fmaxf(vu, hold[c] * 0.9f);
        int segs = 24, mx = x + w - UX(12), sh = fh / segs, lit = (int)(fminf(1.f, sqrtf(hold[c])) * segs);
        for (int s = 0; s < segs; s++) {
            int sy = fy + fh - (s + 1) * sh;
            if (s < lit) col(s >= segs - 2 ? DJ_R : CC[c]); else cola(WHITE_, 30);
            fill(mx, sy + 1, UX(8), sh - 2 > 1 ? sh - 2 : 1);
        }
    }
    /* crossfader: 1 + 3 against 2 + 4 */
    int xx = UX(508), xy = UY(578), xw = UX(264), xh = UY(46);
    text(F_BOLD, UF(20), xx - UX(4), xy + UY(10), DJ_LT, "L3");
    text_r(F_BOLD, UF(20), xx + xw + UX(4), xy + UY(10), DJ_RT, "R4");
    int rx0 = xx + UX(26), rw = xw - UX(52);
    cola(WHITE_, 50); fill(rx0, xy + xh / 2 - UY(2), rw, UY(4));
    int kx = rx0 + (int)(g_eng.xfade * (rw - UX(26)));
    col(WHITE_); fill(kx, xy + UY(3), UX(26), UY(40)); col(BLACK_); fill(kx + UX(12), xy + UY(3), UX(2), UY(40));
    dj_hit(rx0 - UX(10), xy, rw + UX(20), xh, HT_XF, 0, 0, 0);
}

/* one deck block: title, wave, formula, track headers, 4x4 clips, banks */
static void dj_deck(int k) {
    const Deck *d = &g_eng.deck[k];
    int x0 = k == 0 ? UX(24) : UX(800), w = UX(456);
    Col dc = k ? DJ_R : DJ_L;
    /* title */
    dj_panel(x0, UY(84), w, UY(38), 237);
    col(dc); fill(k ? x0 : x0, UY(84), UY(38), UY(38));
    text_c(F_BOLD, UF(26), x0 + UY(19), UY(86), BLACK_, k ? "R" : "L");
    char title[300] = "NO TRACK", tm[32] = "", bpm[32] = "";
    if (d->track) {
        mono_upper(title, sizeof title, d->track->title[0] ? d->track->title : "UNTITLED");
        double left = deck_length(d) - g_disp[k]; if (left < 0) left = 0;
        snprintf(tm, sizeof tm, "-%02d:%02d", (int)left / 60, (int)left % 60);
        if (deck_has_grid(d)) snprintf(bpm, sizeof bpm, "%.1f", deck_bpm(d));
    }
    float bw = text_w(F_BOLD, UF(27), bpm), tw2 = text_w(F_SEMI, UF(21), tm);
    text_r(F_BOLD, UF(27), x0 + w - UX(10), UY(87), WHITE_, bpm);
    text_r(F_SEMI, UF(21), x0 + w - UX(20) - bw, UY(92), (Col){ 200, 200, 200, 255 }, tm);
    text_fit(F_BOLD, UF(25), x0 + UY(38) + UX(12), UY(88), w - UY(38) - UX(40) - bw - tw2, WHITE_, title);
    /* wave */
    dj_wave(d, x0, UY(126), w, UY(80));
    /* TRANSPORT_V1: the formula is a tag on the wave, only while clips play */
    char now[64];
    groove_formula_text_g(k, 0, now, sizeof now);
    if (now[0]) { float fw = 0; for (const char *p = now; *p; p++) { char c1[2] = { *p, 0 }; fw += text_w(F_BOLD, UF(21), c1); }
                  if (fw > UX(300)) fw = UX(300);
                  cola(BLACK_, 215); fill(x0 + UX(4), UY(129), (int)fw + UX(14), UY(24)); dj_formula(F_BOLD, UF(21), x0 + UX(10), UY(130), now, 0, 0); }
    dj_transport(k);
    dj_tempo(k);
    if (tr_drawer_open(k)) { dj_drawer(k); return; }
    /* track headers + clips */
    int gx = k == 0 ? UX(90) : UX(800), cw = UX(92), cs = UX(98);
    for (int t = 0; t < 4; t++) {
        int x = gx + t * cs;
        dj_panel(x, UY(268), cw, UY(36), 237);
        char L[2] = { (char)('A' + t), 0 };
        text(F_BOLD, UF(26), x + UX(8), UY(269), DJ_TRT[t], L);
        dj_hit(x, UY(268), cw, UY(36), HT_INST, k, t, 0);   /* INST_V1: tap the icon = open the instrument */
        dj_icon(t, x + UX(36), UY(271), UY(29), DJ_TR[t]);
        col(DJ_TR[t]); fill(x, UY(301), cw, UY(3));
        for (int r = 0; r < 4; r++) dj_clip(k, t, g_dj_bank[k] * 4 + r, x, UY(308 + 68 * r), cw, UY(64), UF(22));
    }
    /* REMIX_V1: REMIX MIDI and STOP CLIPS under the grid */
    { int bw = UX(193), by = UY(584), bh = UY(48);
      col(WHITE_); fill(gx, by, bw, bh); text_c(F_BOLD, UF(21), gx + bw / 2.f, by + UY(12), BLACK_, "REMIX MIDI");
      dj_hit(gx, by, bw, bh, HT_REMIXG, k, 0, 0);
      int sx = gx + bw + UX(6), any = 0;
      for (int t = 0; t < 4; t++) any |= groove_playing_g(k, t) >= 0;
      col(WHITE_); fill(sx, by, bw, bh); text_c(F_BOLD, UF(21), sx + bw / 2.f, by + UY(12), any ? BLACK_ : (Col){ 140, 140, 140, 255 }, "STOP CLIPS");
      dj_hit(sx, by, bw, bh, HT_STOPG, k, 0, 0); }
    (void)dc;
}

/* the 8x8 view: L A-D and R A-D, 8 clips each, ROW buttons launch a whole row */
static void dj_grid8(void) {
    int x0 = UX(24), cw = UX(139), cs = UX(145), y0 = UY(84);
    for (int c8 = 0; c8 < 8; c8++) {
        int g = c8 / 4, t = c8 % 4, x = x0 + c8 * cs;
        dj_panel(x, y0, cw, UY(40), 237);
        dj_icon(t, x + UX(8), y0 + UY(6), UY(28), DJ_TR[t]);
        char L[2] = { (char)('A' + t), 0 };
        text(F_BOLD, UF(26), x + UX(46), y0 + UY(5), DJ_TRT[t], L);
        text_r(F_BOLD, UF(24), x + cw - UX(8), y0 + UY(6), g ? DJ_RT : DJ_LT, g ? "R" : "L");
        col(DJ_TR[t]); fill(x, y0 + UY(37), cw, UY(3));
        for (int c = 0; c < 8; c++) dj_clip(g, t, c, x, UY(130 + 56 * c), cw, UY(52), UF(22));
        dj_hit(x, y0, cw, UY(40), HT_INST, g, t, 0);
    }
    int rx = x0 + 8 * cs, rw = UX(1256) - rx;
    dj_panel(rx, y0, rw, UY(40), 237);
    text_c(F_BOLD, UF(24), rx + rw / 2.f, y0 + UY(6), WHITE_, "ROW");
    for (int c = 0; c < 8; c++) {
        int y = UY(130 + 56 * c);
        cola(BLACK_, 236); fill(rx, y, rw, UY(52));
        char nb[8]; snprintf(nb, sizeof nb, "%d", c + 1);
        text(F_BOLD, UF(24), rx + UX(14), y + UY(12), WHITE_, nb);
        tri(rx + UX(40), y + UY(14), rx + UX(40), y + UY(38), rx + UX(58), y + UY(26), WHITE_);
        dj_hit(rx, y, rw, UY(52), HT_SCENE, c, 0, 0);
    }
    /* both formulas */
    int fy = UY(582);
    cola(DJ_PANEL, 245); fill(x0, fy, UX(1232), UY(44));
    char now[64], nx[64]; float w;
    for (int g = 0; g < 2; g++) {
        float xx = x0 + UX(10) + g * UX(616);
        w = text(F_BOLD, UF(26), xx, fy + UY(7), g ? DJ_RT : DJ_LT, g ? "R" : "L") + UX(14);
        groove_formula_text_g(g, 0, now, sizeof now); groove_formula_text_g(g, 1, nx, sizeof nx);
        if (now[0]) w += dj_formula(F_BOLD, UF(32), xx + w, fy + UY(3), now, 0, 0) + UX(20);
        if (nx[0]) { w += text(F_SEMI, UF(22), xx + w, fy + UY(10), WHITE_, "NEXT") + UX(10); dj_formula(F_BOLD, UF(24), xx + w, fy + UY(9), nx, 1, 0); }
        int bx = (int)xx + UX(596) - UX(250), bw = UX(120);
        col(WHITE_); fill(bx, fy + UY(2), bw, UY(40)); text_c(F_BOLD, UF(18), bx + bw / 2.f, fy + UY(12), BLACK_, "REMIX MIDI");
        dj_hit(bx, fy, bw, UY(44), HT_REMIXG, g, 0, 0);
        col(WHITE_); fill(bx + bw + UX(6), fy + UY(2), bw, UY(40)); text_c(F_BOLD, UF(18), bx + bw * 1.5f + UX(6), fy + UY(12), BLACK_, "STOP CLIPS");
        dj_hit(bx + bw + UX(6), fy, bw, UY(44), HT_STOPG, g, 0, 0);
    }
}

/* 808 strip: AI / YOU, the playing pattern of kick, snare, hat, bass */
static void dj_808(void) {
    int y = UY(640), h = UY(80);
    dj_panel(0, y, SCREEN_W, h, 237);
    col(DJ_PK); fill(UX(24), y + UY(16), UX(8), UY(48));
    text(F_BOLD, UF(31), UX(44), y + UY(20), WHITE_, BEAT_NAME);
    int ai = groove_auto_on(2);
    int bx = UX(182), bw = UX(84);
    for (int b = 0; b < 2; b++) {
        int on = b == 0 ? ai : !ai, x = bx + b * bw;
        if (on) { col(DJ_PK); fill(x, UY(644), bw, UY(72)); } else { cola(BLACK_, 236); fill(x, UY(644), bw, UY(72)); }
        text_c(F_BOLD, UF(25), x + bw / 2.f, UY(666), on ? BLACK_ : WHITE_, b ? "YOU" : "AI");
        dj_hit(x, UY(644), bw, UY(72), HT_AI, b, 0, 0);
    }
    static const int ROWS[4] = { 0, 1, 3, 7 };       /* kick, snare, hat, 808 bass */
    int sx = UX(352), sw = UX(720), sy = UY(650), shh = UY(62), cw = sw / 16, rh = shh / 4;
    int cur = (int)floor(groove_beat() * 4); cur = ((cur % 16) + 16) % 16;
    for (int r = 0; r < 4; r++) {
        int t = ROWS[r], c = groove_playing_g(2, t);
        for (int s = 0; s < 16; s++) {
            int on = c >= 0 && groove_step(2, t, c, 0, s);
            if (on) col(s == cur ? WHITE_ : DJ_PK);
            else if (s == cur) cola(WHITE_, 90);
            else cola(WHITE_, s % 4 == 0 ? 64 : 28);
            fill(sx + s * cw + 1, sy + r * rh + 1, cw - 3, rh - 3);
            dj_hit(sx + s * cw, sy + r * rh, cw, rh, HT_STEP, t, s, 0);
        }
    }
    col(DJ_R); fill(sx + cur * cw - 1, sy - UY(4), 2, shh + UY(8));
    /* 808 level, right of the steps */
    int lx = UX(1272) - UX(0), lw = SCREEN_W - (sx + sw) - UX(40);
    if (lw > UX(40)) {
        lx = sx + sw + UX(20);
        text(F_BOLD, UF(15), lx, y + UY(6), DJ_PK, BEAT_NAME " VOL");
        float v = f808_get();
        cola(WHITE_, 50); fill(lx, y + h / 2 - UY(2), lw, UY(4));
        col(DJ_PK); fill(lx, y + h / 2 - UY(2), (int)(v * lw), UY(4));
        col(DJ_PK); fill(lx + (int)(v * (lw - UX(12))), y + h / 2 - UY(16), UX(12), UY(32));
        dj_hit(lx, y, lw, h, HT_808LVL, 0, 0, 0);
    }
}

/* top bar: MONOLITH, 4X4 / 8X8, tabs */
static void macros_topbar(void); static void controls_topbar(void); static int mono_macros_up(void);
static int dj_vr_button(void) { return mono_vr_button() && !g_ctl_open && !mono_macros_up() && !g_inst.open && (g_mono_tab == TAB_DJ || g_mono_tab == TAB_VISUAL); }
static void dj_topbar(void) {
    tr_tick();                                          /* TRANSPORT_V1 */
    int over = g_ctl_open || mono_macros_up();          /* MONOPAD_V1: MACROS / CONTROLS over the tab */
    if (g_ctl_open) controls_topbar(); else if (over) macros_topbar();
    if (!over && (g_mono_tab == TAB_DJ || g_mono_tab == TAB_VISUAL)) {
    if (g_inst.open) {                                  /* INST_V1: the instrument's name in the corner */
        char nm[48]; snprintf(nm, sizeof nm, "%c \xC2\xB7 %s", 'A' + g_inst.t, groove_kind_name(g_inst.g, g_inst.t));
        dj_panel(UX(24), UY(4), UX(440), UY(72), 236);
        col(WHITE_); fill(UX(24), UY(4), UX(5), UY(72));
        text(F_BOLD, UF(31), UX(44), UY(20), WHITE_, nm);
    } else {
    dj_panel(UX(24), UY(4), UX(190), UY(72), 236);
    col(WHITE_); fill(UX(24), UY(4), UX(5), UY(72));
    { int n = room_people(), ro = room_role(); char s[40];                  /* ROOM_V1 */
      if (ro == ROOM_HOST) snprintf(s, sizeof s, "ROOM %s - %d IN", room_pass(), n + 1); else if (ro == ROOM_GUEST) snprintf(s, sizeof s, "ROOM OF %.12s", room_person(0)); else snprintf(s, sizeof s, "ROOM");
      text(F_BOLD, UF(29), UX(44), UY(11), WHITE_, "MONOLITH");
      text(F_BOLD, UF(15), UX(44), UY(50), ro == ROOM_HOST || ro == ROOM_GUEST ? MONO_OR : (Col){ 170, 170, 170, 255 }, s);
      dj_hit(UX(24), UY(4), UX(190), UY(72), HT_ROOMGO, 0, 0, 0); }
    }
    }
    for (int b = 0; b < 2 && g_mono_tab == TAB_DJ && !g_inst.open && !over; b++) {
        int x = UX(330 + 72 * b), on = g_mono_tab == TAB_DJ && g_dj_8x8 == b;
        if (on) { col(WHITE_); fill(x, UY(4), UX(72), UY(72)); } else { cola(BLACK_, 236); fill(x, UY(4), UX(72), UY(72)); }
        text_c(F_BOLD, UF(24), x + UX(36), UY(26), on ? BLACK_ : WHITE_, b ? "8X8" : "4X4");
        dj_hit(x, UY(4), UX(72), UY(72), HT_GRIDMODE, b, 0, 0);
    }
    if (dj_vr_button()) {                    /* CARDBOARD_V1: the whole app in a phone headset */
        col(MONO_OR); fill(UX(478), UY(4), UX(84), UY(72));
        text_c(F_BOLD, UF(19), UX(520), UY(29), BLACK_, mono_vr_on() ? "EXIT VR" : "CARDBOARD");
        dj_hit(UX(478), UY(4), UX(84), UY(72), HT_CARDBOARD, 0, 0, 0);
    }
    for (int t = 0; t < NTABS; t++) {
        int x = UX(566 + 116 * t), on = g_mono_tab == t && !over;
        if (on) { col(WHITE_); fill(x, UY(4), UX(110), UY(72)); } else { cola(BLACK_, 236); fill(x, UY(4), UX(110), UY(72)); }
        if (over && g_mono_tab == t) { col(WHITE_); fill(x, UY(71), UX(110), UY(5)); }
        text_c(F_SEMI, UF(22), x + UX(55), UY(27), on ? BLACK_ : WHITE_, TAB_NAME[t]);
        dj_hit(x, UY(4), UX(110), UY(72), HT_TAB, t, 0, 0);
    }
}

/* the veil over the video: darker for bright images (control screen only) */
static void dj_veil(void) {
    float L = mono_luma(), a = 0.10f;
    if (L > 110) { float l2 = L * L / 255.f * 0.52f; float v = 1.f - 85.f / (l2 > 1 ? l2 : 1); if (v > a) a = v; }
    if (a > 0.6f) a = 0.6f;
    cola(BLACK_, (Uint8)(a * 255)); fill(0, 0, SCREEN_W, SCREEN_H);
}

static void draw_mono_dj(void) {
    g_djs = SCREEN_W / 1280.f; g_djsy = SCREEN_H / 720.f;
    g_ndjhit = 0;
    dj_veil();
    dj_topbar();
    if (g_room_open) { g_ndjhit = 0; draw_room(); draw_gamepad(); return; }   /* ROOM_V1 */
    if (g_ctl_open) { if (g_ctl_open == 2) draw_audioset(); else draw_controls(); dj_strip(0, UY(576), UY(72)); dj_strip(1, UY(648), UY(72)); draw_gamepad(); draw_midimap(); return; }   /* MONOPAD_V1 */
    if (mono_macros_up()) { draw_macros(); draw_gamepad(); draw_midimap(); return; }
    if (g_mono_tab == TAB_DJ) {
        if (g_inst.open) dj_inst();                 /* INST_V1 */
        else if (g_dj_8x8) dj_grid8();
        else { dj_deck(0); dj_deck(1); dj_console(); }
        if (!g_inst.open) dj_808();
    } else draw_tab_body();                            /* TABS_V1 */
    draw_gamepad();                                    /* MONOPAD_V1 */
    room_marks();                                      /* ROOM_V1 */
    draw_midimap();                                    /* MIDIMAP_V1 */
}

/* touch on the DJ tab. what: 0 down, 1 move, 2 up. Returns 1 if used. */
static int dj_drag_apply(int x, int y) {
    switch (g_djdrag.kind) {
    case HT_KNOB:  dj_knob_set(g_djdrag.a, g_djdrag.b, (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;
    case HT_FADER: dj_fader_set(g_djdrag.a, 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1)); return 1;
    case HT_XF: { float v = (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1); g_eng.xfade = v < 0 ? 0 : v > 1 ? 1 : v; return 1; }
    case HT_808LVL: f808_set((float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;
    }
    return 0;
}
void mono_hold_release(void);
int mono_dj_touch(int x, int y, int what) {
    if (what == 1) return g_djdrag.kind >= 0 ? (dj_drag_apply(x, y) || transport_drag(x, y) || tabs_touch_move(x, y)) : 0;
    if (what == 2) { int u = g_djdrag.kind >= 0; if (u) { transport_up(); tabs_touch_up(x, y); } g_djdrag.kind = -1; return u; }
    mono_hold_release();                                   /* FXSTUCK_V1: a new touch never leaves the last hold on */
    for (int i = g_ndjhit - 1; i >= 0; i--) {
        DjHit *h = &g_djhit[i];
        if (x < h->x || x >= h->x + h->w || y < h->y || y >= h->y + h->h) continue;
        if (mm_tap(h)) return 1;                           /* MIDIMAP_V1: picking, not playing */
        room_touched(h);
        switch (h->kind) {
        case HT_ROOMGO: room_open(); return 1;
        case HT_ROOM: room_tap(h->a, h->b); return 1;
        case HT_TAB: mono_tab_set(h->a); return 1;
        case HT_GPMODE: mono_gamepad_toggle(); return 1;
        case HT_CARDBOARD: mono_vr_toggle(R); return 1;
        case HT_GRIDMODE: g_mono_tab = TAB_DJ; g_dj_8x8 = h->a; return 1;
        case HT_BANK: g_dj_bank[h->a] = h->b; return 1;
        case HT_CLIP: {
            int g = h->a, t = h->b, c = h->c;
            if (groove_playing_g(g, t) == c) {          /* tap the playing clip: stop on the next bar; tap again: keep it */
                if (groove_queued_g(g, t) == -1) groove_launch_g(g, t, c); else groove_launch_g(g, t, -1);
            }
            else if (groove_queued_g(g, t) == c) groove_launch_g(g, t, groove_playing_g(g, t) >= 0 ? groove_playing_g(g, t) : -1);   /* tap a queued one: cancel */
            else if (groove_clip_used(g, t, c)) groove_launch_g(g, t, c);
            return 1; }
        case HT_STOPG: groove_auto_g(h->a, 0); groove_stop_g(h->a); ui_toast("%s CLIPS STOP ON THE NEXT BAR", h->a ? "R" : "L"); return 1;
        case HT_REMIXG: if (!room_cmd(RC_REMIX, h->a, 0)) groove_remix_g(h->a); ui_toast("REMIX MIDI ON %s", h->a ? "R" : "L"); return 1;
        case HT_SCENE: for (int g = 0; g < 2; g++) for (int t = 0; t < 4; t++) groove_launch_g(g, t, groove_clip_used(g, t, h->a) ? h->a : -1); return 1;
        case HT_AI: groove_auto_g(2, h->a == 0); return 1;
        case HT_STEP: {
            int t = h->a, c = groove_playing_g(2, t);
            if (c < 0) { c = 0; groove_launch_g(2, t, 0); }
            groove_step_toggle(2, t, c, 0, h->b);
            if (groove_auto_on(2)) groove_auto_g(2, 0);  /* a touch hands the 808 to YOU */
            return 1; }
        case HT_KNOB: case HT_FADER: case HT_XF: case HT_808LVL:
            g_djdrag.kind = h->kind; g_djdrag.a = h->a; g_djdrag.b = h->b;
            if (h->kind == HT_KNOB) { g_djdrag.x = h->x + UX(4); g_djdrag.w = h->w - UX(8); }
            else if (h->kind == HT_FADER) { g_djdrag.y = UY(334) + UY(13); g_djdrag.h = UY(232) - UY(26); }
            else if (h->kind == HT_XF) { g_djdrag.x = UX(508 + 26) + UX(13); g_djdrag.w = UX(264 - 52) - UX(26); }
            else { g_djdrag.x = h->x; g_djdrag.w = h->w; }
            return dj_drag_apply(x, y);
        default: if (transport_touch_down(h, x, y) || tabs_touch_down(h, x, y)) return 1;
        }
    }
    return 0;
}
int mono_dj_dragging(void) { return g_djdrag.kind >= 0; }

/* NANO_V1: factory map for the KORG nanoKONTROL2 (CC mode, its default). A CC he learned in
 * MIDI learn wins. Faders 1-4 = 3, L, R, 4; fader 5 = BEAT; fader 8 = crossfader.
 * Knobs 1-3 = L HI MID LOW, 4 = L filter; knobs 5-7 = R HI MID LOW, 8 = R filter.
 * M 1-5 = mute on / off of that fader. Soft takeover: a control only moves its target once the
 * physical position reaches the value on screen, so nothing jumps; if the screen moves it, it waits again. */
static struct { int armed; float sent, phys; } g_nano[128] = { [0 ... 127] = { 0, 0, -1 } };
static float g_nano_mute[5] = { -1, -1, -1, -1, -1 };
void mono_nano_reset(void) { for (int i = 0; i < 128; i++) { g_nano[i].armed = 0; g_nano[i].phys = -1; } }
/* faders follow the open page (Monton 12-24: "a la página se le asignan los faders"):
 * DJ / LIVE / BEAT / SEARCH = mixer; VISUAL = the selected layer (MIX + its params);
 * SAMPLER or the SELECT MACROS screen = the 8 macros. Knobs (EQ, filter) and M stay on the mixer. */
static int nano_page(void) { return mono_macros_open() || g_mono_tab == TAB_SAMPLER ? 2 : g_mono_tab == TAB_VISUAL ? 1 : 0; }
static float nano_get(int cc) {
    int pg = nano_page();
    if (cc <= 7 && pg == 2) return sampler_macro_get(cc);
    if (cc <= 7 && pg == 1 && mono_sh_panel() >= 0) return cc < mono_sh_npar(mono_sh_panel()) ? mono_sh_par01(mono_sh_panel(), cc) : -1;   /* SHADER_V1 */
    if (cc <= 7 && pg == 1) { int l = mono_st_sel(); if (cc == 0) return mono_st_wet(l); if (l < 0 || cc > mono_st_npar(l)) return -1; return mono_st_par01(l, cc - 1); }
    if (cc <= 3) return dj_fader_get(cc);
    if (cc == 4) return f808_get();
    if (cc == 7) return g_eng.xfade;
    if (cc >= 16 && cc <= 23) { int ch = cc < 20 ? 1 : 2, r = (cc - 16) % 4; return dj_knob_get(ch, r == 3 ? 4 : r + 1); }
    return -1;
}
static void nano_set(int cc, float v) {
    int pg = nano_page();
    if (cc <= 7 && pg == 2) { sampler_macro_set(cc, v); return; }
    if (cc <= 7 && pg == 1 && mono_sh_panel() >= 0) { mono_sh_parset01(mono_sh_panel(), cc, v); return; }
    if (cc <= 7 && pg == 1) { int l = mono_st_sel(); if (cc == 0) mono_st_set_wet(l, v); else mono_st_parset01(l, cc - 1, v); return; }
    if (cc <= 3) dj_fader_set(cc, v);
    else if (cc == 4) f808_set(v);
    else if (cc == 7) g_eng.xfade = v;
    else { int ch = cc < 20 ? 1 : 2, r = (cc - 16) % 4; dj_knob_set(ch, r == 3 ? 4 : r + 1, v); }
}
/* his nano may not be factory (it was lent out): a remap table, learned by moving each control
 * when asked. Starts by itself if a CC arrives that the factory nano does not send; remote_set
 * "nanolearn" starts it too. Saved in data/monolith_nano.conf ("cc role" lines). */
static const int NANO_ROLE[] = { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23, 48, 49, 50, 51, 52 };
#define NANO_NR ((int)(sizeof NANO_ROLE / sizeof NANO_ROLE[0]))
static int g_nremap[128], g_nremap_ok, g_nlearn = -1, g_nlearn_last = -1;
static char g_nano_path[1100];
static const char *nano_role_name(int r, char *b, int n) {
    int c = NANO_ROLE[r]; if (c <= 7) snprintf(b, n, "FADER %d", c + 1); else if (c <= 23) snprintf(b, n, "KNOB %d", c - 15); else snprintf(b, n, "M BUTTON %d", c - 47); return b; }
static void nano_remap_init(void) {
    if (g_nremap_ok) return; g_nremap_ok = 1;
    for (int i = 0; i < 128; i++) g_nremap[i] = i;       /* factory: each CC is its own role */
    snprintf(g_nano_path, sizeof g_nano_path, "%s/monolith_nano.conf", od2_data_dir());
    FILE *f = fopen(g_nano_path, "r"); if (!f) return;
    int a, b, any = 0; while (fscanf(f, "%d %d", &a, &b) == 2) if (a >= 0 && a < 128 && b >= -1 && b < 128) { if (!any) { for (int i = 0; i < 128; i++) g_nremap[i] = -1; any = 1; } g_nremap[a] = b; }
    fclose(f);
}
void mono_nano_learn(void) { nano_remap_init(); g_nlearn = 0; g_nlearn_last = -1; char b[24]; ui_toast("NANO LEARN: move %s", nano_role_name(0, b, sizeof b)); }
static int nano_learn_step(int cc, int val) {
    if (cc == g_nlearn_last) return 1;                     /* still the same control: wait for the next one */
    if (NANO_ROLE[g_nlearn] >= 48 && !val) return 1;       /* buttons: the press */
    if (g_nlearn == 0) for (int i = 0; i < 128; i++) g_nremap[i] = -1;
    g_nremap[cc] = NANO_ROLE[g_nlearn]; g_nlearn_last = cc; g_nlearn++;
    char b[24];
    if (g_nlearn >= NANO_NR) {
        g_nlearn = -1; FILE *f = fopen(g_nano_path, "w");
        if (f) { for (int i = 0; i < 128; i++) if (g_nremap[i] >= 0) fprintf(f, "%d %d\n", i, g_nremap[i]); fclose(f); }
        ui_toast("NANO LEARN: done, saved"); od2_log("nano: learned map saved");
    } else ui_toast("NANO LEARN: now move %s", nano_role_name(g_nlearn, b, sizeof b));
    return 1;
}
int mono_nano_cc(int cc, int val) {
    if (cc < 0 || cc > 127) return 0;
    nano_remap_init();
    if (g_nlearn >= 0) return nano_learn_step(cc, val);
    { int known = 0; for (int r = 0; r < NANO_NR; r++) if (NANO_ROLE[r] == cc) known = 1;
      if (g_nremap[cc] < 0 || (!known && g_nremap[cc] == cc)) {   /* a CC the map does not know: learn once */
          static int asked; if (!asked) { asked = 1; od2_log("nano: unknown CC %d, starting NANO LEARN", cc); mono_nano_learn(); }
          return 1; }
      cc = g_nremap[cc]; }
    static int page = -1, sel = -2;
    int what = mono_sh_panel() >= 0 ? 1000 + mono_sh_panel() : mono_st_sel();
    if (nano_page() != page || (page == 1 && what != sel)) {   /* new page, layer or shader: every fader picks up again */
        page = nano_page(); sel = what; for (int i = 0; i < 8; i++) g_nano[i].armed = 0; }
    if (cc >= 48 && cc <= 52) {                           /* M: mute toggles on press (always the mixer) */
        if (!val) return 1;
        if (nano_page()) { int f = cc - 48; float cur = f <= 3 ? dj_fader_get(f) : f808_get();
            if (g_nano_mute[f] < 0) { g_nano_mute[f] = cur; if (f <= 3) dj_fader_set(f, 0); else f808_set(0); } else { if (f <= 3) dj_fader_set(f, g_nano_mute[f]); else f808_set(g_nano_mute[f]); g_nano_mute[f] = -1; }
            ui_toast("NANO: %s %s", f == 4 ? "BEAT" : (const char *[]){ "3", "L", "R", "4" }[f], g_nano_mute[f] >= 0 ? "MUTE" : "ON"); return 1; }
        int f = cc - 48; float cur = nano_get(f);
        if (g_nano_mute[f] < 0) { g_nano_mute[f] = cur; nano_set(f, 0); ui_toast("NANO: %s MUTE", f == 4 ? "BEAT" : (const char *[]){ "3", "L", "R", "4" }[f]); }
        else { nano_set(f, g_nano_mute[f]); g_nano_mute[f] = -1; ui_toast("NANO: %s ON", f == 4 ? "BEAT" : (const char *[]){ "3", "L", "R", "4" }[f]); }
        g_nano[f].armed = 0;
        return 1;
    }
    float cur = nano_get(cc); if (cur < 0) return 0;
    float v = val / 127.f, last = g_nano[cc].phys; g_nano[cc].phys = v;
    if (g_nano[cc].armed && fabsf(cur - g_nano[cc].sent) > 0.02f) g_nano[cc].armed = 0;   /* moved on screen meanwhile */
    if (!g_nano[cc].armed) {
        int crossed = last >= 0 && ((last <= cur && v >= cur) || (last >= cur && v <= cur));
        if (fabsf(v - cur) <= 0.04f || crossed) g_nano[cc].armed = 1;
        else return 1;                                     /* not picked up yet: ignore, no jump */
    }
    if (cc <= 4 && !nano_page()) { int f = cc; if (g_nano_mute[f] >= 0) { g_nano_mute[f] = v; g_nano[cc].sent = cur; return 1; } }   /* muted: remember for un-mute */
    nano_set(cc, v); g_nano[cc].sent = nano_get(cc);
    return 1;
}
