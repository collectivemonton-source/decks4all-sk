/* TRANSPORT_V1 + AUDIOSET_V1 (proto 021): on-screen deck controls in the DJ tab and the AUDIO
 * screen in SETTINGS. Monton 2026-12-24: "le faltan los botones convencionales a los decks de
 * faders de tempo cue y play"; headphones "déjalo en el botón igual le conecto una interfaz".
 * Design approved ("Jala"): monolith-dj/ux/v8 v8_42, v8_43, v8_44, MEDIDAS_DJ_TRANSPORTE_AUDIO.md.
 * Included by monolith_tabs.inc after monolith_controls.inc. */

static struct {
    int open[2];                       /* ••• drawer per deck */
    int cue[2];                        /* CUE held by touch */
    int hot_k, hot_n, hot_done; Uint32 hot_ms;
    int song0[2], arm_row[2]; Uint32 arm_ms[2];
    double t0; int y0;                 /* TEMPO relative drag */
    int dev_scroll[2]; Uint32 main_arm_ms; int main_arm_dev;
    int ndev; char dev[24][128]; Uint32 dev_ms;
} g_tr = { { 0, 0 }, { 0, 0 }, -1 };

static int tr_drawer_open(int k) { return g_tr.open[k]; }
static void tr_cue_release(int k) { if (g_tr.cue[k]) { g_tr.cue[k] = 0; deck_cue_up(&g_eng.deck[k]); } }
void mono_transport_cancel(void) {      /* touch lost, focus lost or tab changed: never leave CUE playing */
    tr_cue_release(0); tr_cue_release(1);
    if (g_djdrag.kind == HT_TCUE || g_djdrag.kind == HT_TEMPO || g_djdrag.kind == HT_DHOT) g_djdrag.kind = -1;
    g_tr.hot_k = -1;
}

static void tr_box(int x, int y, int w, int h, int on, Col oc) {
    if (on) { col(oc); fill(x, y, w, h); } else { cola(BLACK_, 236); fill(x, y, w, h); cola(WHITE_, 46); frame(x, y, w, h); }
}
/* the row under the wave: CUE, PLAY, SYNC, LOOP -, LOOP, LOOP +, ••• */
static void dj_transport(int k) {
    const Deck *d = &g_eng.deck[k];
    int X = k ? UX(800) : UX(24), y = UY(210), h = UY(52);
    Col dc = k ? DJ_R : DJ_L, grey = { 150, 150, 150, 255 };
    /* CUE */
    int cx = X, cw = UX(80);
    tr_box(cx, y, cw, h, g_tr.cue[k] || d->cue_preview, dc);
    if (!d->playing && !g_tr.cue[k] && !d->cue_preview) { col(dc); frame(cx, y, cw, h); frame(cx + 1, y + 1, cw - 2, h - 2); }
    text_c(F_BOLD, UF(25), cx + cw / 2.f, y + h / 2.f - UF(25) * .62f, g_tr.cue[k] || d->cue_preview ? BLACK_ : !d->playing ? dc : WHITE_, "CUE");
    dj_hit(cx, y, cw, h, HT_TCUE, k, 0, 0);
    /* PLAY / pause */
    int px = X + UX(86), pw = UX(80), on = d->playing || d->play_wait;
    tr_box(px, y, pw, h, on, dc);
    Col ic = on ? BLACK_ : WHITE_; col(ic);
    int icx = px + pw / 2, icy = y + h / 2, s = UY(15);
    if (d->playing) { fill(icx - s * 2 / 3, icy - s, s / 2, 2 * s); fill(icx + s / 6, icy - s, s / 2, 2 * s); }
    else for (int r = -s; r <= s; r++) { int len = (s - abs(r)) * 3 / 2; fill(icx - s * 2 / 3, icy + r, len + 1, 1); }
    if (d->play_wait) text_c(F_SEMI, UF(13), icx, y + h - UF(13) - UY(2), BLACK_, "WAIT");
    dj_hit(px, y, pw, h, HT_TPLAY, k, 0, 0);
    /* SYNC */
    int sx = X + UX(172), sw = UX(62);
    tr_box(sx, y, sw, h, d->sync, WHITE_);
    text_c(F_BOLD, UF(22), sx + sw / 2.f, y + h / 2.f - UF(22) * .62f, d->sync ? BLACK_ : WHITE_, "SYNC");
    dj_hit(sx, y, sw, h, HT_TSYNC, k, 0, 0);
    /* LOOP - / LOOP n / LOOP + */
    int lx = X + UX(240);
    tr_box(lx, y, UX(46), h, 0, dc); col(WHITE_); fill(lx + UX(15), y + h / 2 - UY(2), UX(16), UY(3));
    dj_hit(lx, y, UX(46), h, HT_TLOOPM, k, 0, 0);
    int mx = X + UX(286), mw = UX(62);
    tr_box(mx, y, mw, h, d->loop_on, dc);
    char lb[16]; float b = d->loop_beats;
    if (b >= 1) snprintf(lb, sizeof lb, "%d", (int)lroundf(b)); else snprintf(lb, sizeof lb, "1/%d", (int)lroundf(1.f / (b > 0 ? b : 1)));
    text_c(F_SEMI, UF(14), mx + mw / 2.f, y + UY(4), d->loop_on ? BLACK_ : (Col){ 200, 200, 200, 255 }, "LOOP");
    text_c(F_BOLD, UF(23), mx + mw / 2.f, y + UY(21), d->loop_on ? BLACK_ : WHITE_, lb);
    dj_hit(mx, y, mw, h, HT_TLOOP, k, 0, 0);
    int ppx = X + UX(348);
    tr_box(ppx, y, UX(46), h, 0, dc); col(WHITE_); fill(ppx + UX(15), y + h / 2 - UY(2), UX(16), UY(3)); fill(ppx + UX(22), y + h / 2 - UY(9), UX(3), UY(17));
    dj_hit(ppx, y, UX(46), h, HT_TLOOPP, k, 0, 0);
    /* ••• */
    int ox = X + UX(400), ow = UX(56);
    tr_box(ox, y, ow, h, g_tr.open[k], WHITE_);
    if (g_tr.open[k]) { col(BLACK_); for (int i = -UY(13); i <= UY(13); i++) { fill(ox + ow / 2 + i - 1, y + h / 2 + i - 1, UY(4), UY(3)); fill(ox + ow / 2 + i - 1, y + h / 2 - i - 1, UY(4), UY(3)); } }
    else { col(WHITE_); for (int i = -1; i <= 1; i++) fill(ox + ow / 2 + i * UX(13) - UY(4), y + h / 2 - UY(4), UY(8), UY(8)); }
    dj_hit(ox, y, ow, h, HT_TMORE, k, 0, 0);
    (void)grey;
}

/* TEMPO: outside column, + down like a CDJ, relative drag; banks under it */
static void dj_tempo(int k) {
    const Deck *d = &g_eng.deck[k];
    int x = k ? UX(1196) : UX(24), w = UX(60);
    Col dc = k ? DJ_R : DJ_L;
    dj_panel(x, UY(268), w, UY(262), 236);
    text_c(F_BOLD, UF(17), x + w / 2.f, UY(271), WHITE_, "TEMPO");
    double pct = d->tempo * 100.0;
    char v[16]; if (fabs(pct) < 0.05) snprintf(v, sizeof v, "0.0"); else snprintf(v, sizeof v, "%+.1f", pct);
    text_c(F_BOLD, UF(21), x + w / 2.f, UY(290), d->sync ? (Col){ 150, 150, 150, 255 } : fabs(pct) < 0.05 ? WHITE_ : dc, v);
    dj_hit(x, UY(268), w, UY(48), HT_TEMPOV, k, 0, 0);
    int rx = x + w / 2, ry0 = UY(320), ry1 = UY(524), rc = UY(422);
    cola(WHITE_, 70); fill(rx - UX(2), ry0, UX(4), ry1 - ry0);
    for (int i = 0; i <= 8; i++) { int ty = ry0 + (ry1 - ry0) * i / 8; cola(WHITE_, 60); fill(rx - UX(12), ty, UX(24), 1); }
    col(WHITE_); fill(x + UX(6), rc - UY(1), w - UX(12), UY(3));
    double f = d->range > 0 ? d->tempo / d->range : 0; if (f > 1) f = 1; if (f < -1) f = -1;
    int ky = rc + (int)(f * (ry1 - rc)), kw = UX(44), kh = UY(28);
    Col kc = d->sync ? (Col){ 140, 140, 140, 255 } : WHITE_;
    col(kc); fill(rx - kw / 2, ky - kh / 2, kw, kh / 2 - UY(2)); fill(rx - kw / 2, ky + UY(2), kw, kh / 2 - UY(2));
    cola(dc, 255); fill(rx - kw / 2, ky - UY(1), kw, UY(2));
    dj_hit(x, UY(316), w, UY(214), HT_TEMPO, k, 0, 0);
    /* banks 1-4 / 5-8 */
    for (int bk = 0; bk < 2; bk++) {
        int y = UY(536 + 49 * bk), on = g_dj_bank[k] == bk;
        if (on) { col(dc); fill(x, y, w, UY(47)); }
        else { cola(BLACK_, 236); fill(x, y, w, UY(47)); cola(dc, 160); frame(x, y, w, UY(47)); }
        text_c(F_BOLD, UF(23), x + w / 2.f, y + UY(10), on ? BLACK_ : WHITE_, bk ? "5-8" : "1-4");
        dj_hit(x, y, w, UY(47), HT_BANK, k, bk, 0);
    }
}

/* the ••• drawer: HOT 1-4, LOAD, KEY LOCK, PHONES. Covers that deck's clips. */
static void dj_drawer(int k) {
    const Deck *d = &g_eng.deck[k];
    int X = k ? UX(800) : UX(90), W = UX(392);
    Col dc = k ? DJ_R : DJ_L;
    cola(BLACK_, 250); fill(X, UY(266), W, UY(368));
    dj_hit(X, UY(266), W, UY(368), HT_DBLK, k, 0, 0);
    /* HOT 1-4 */
    for (int n = 1; n <= 4; n++) {
        int hx = X + UX(98 * (n - 1)), hy = UY(268), hw = UX(92), hh = UY(84);
        double s = d->track ? deck_hot_seconds(d, n) : -1;
        int held = g_tr.hot_k == k && g_tr.hot_n == n;
        tr_box(hx, hy, hw, hh, s >= 0, dc);
        if (held) { col(WHITE_); frame(hx, hy, hw, hh); frame(hx + 1, hy + 1, hw - 2, hh - 2); }
        char t[16]; snprintf(t, sizeof t, "HOT %d", n);
        text(F_SEMI, UF(17), hx + UX(10), hy + UY(8), s >= 0 ? BLACK_ : WHITE_, t);
        if (s >= 0) snprintf(t, sizeof t, "%d:%02d", (int)s / 60, (int)s % 60); else snprintf(t, sizeof t, "SET");
        text(F_BOLD, UF(29), hx + UX(10), hy + UY(38), s >= 0 ? BLACK_ : WHITE_, t);
        dj_hit(hx, hy, hw, hh, HT_DHOT, k, n, 0);
    }
    /* LOAD TO L / R: three songs of the SEARCH list */
    sx_start(); ss_filter();
    if (g_tr.song0[k] < 0) g_tr.song0[k] = 0;
    if (g_tr.song0[k] > g_ss.nf - 3) g_tr.song0[k] = g_ss.nf - 3 < 0 ? 0 : g_ss.nf - 3;
    dj_panel(X, UY(358), W, UY(44), 240);
    text(F_BOLD, UF(23), X + UX(10), UY(366), WHITE_, k ? "LOAD TO R" : "LOAD TO L");
    int ax = X + W - UX(92);
    for (int a = 0; a < 2; a++) {
        int bx = ax + UX(49 * a), by = UY(358), bw = UX(43), bh = UY(44);
        cola(BLACK_, 236); fill(bx, by, bw, bh); cola(WHITE_, 120); frame(bx, by, bw, bh);
        col(WHITE_);
        for (int r = 0; r < UY(9); r++) { int len = a ? (UY(9) - r) * 2 : r * 2; fill(bx + bw / 2 - len / 2, by + bh / 2 - UY(5) + r, len + 1, 1); }
        dj_hit(bx, by, bw, bh, a ? HT_DLDDN : HT_DLDUP, k, 0, 0);
    }
    for (int i = 0; i < 3; i++) {
        int r = g_tr.song0[k] + i, ry = UY(406 + 46 * i), rh = UY(43);
        dj_panel(X, ry, W, rh, 238);
        if (r >= g_ss.nf) { if (!i) text(F_SEMI, UF(19), X + UX(10), ry + UY(10), (Col){ 140, 140, 140, 255 }, g_sx.done ? "NO SONGS IN SEARCH" : "READING SONGS..."); continue; }
        char t[300], s[300]; const char *path; int kind;
        ss_row(r, t, sizeof t, s, sizeof s, &path, &kind);
        int armed = g_tr.arm_row[k] == r && g_tr.arm_ms[k] && SDL_GetTicks() - g_tr.arm_ms[k] < 3000;
        if (armed) { col(dc); fill(X, ry, W, rh); }
        Col tc = armed ? BLACK_ : kind == LIB_TRACK ? WHITE_ : (Col){ 140, 140, 140, 255 };
        if (armed) text_r(F_BOLD, UF(18), X + W - UX(10), ry + UY(11), BLACK_, "TAP AGAIN");
        else if (s[0]) text_r(F_SEMI, UF(16), X + W - UX(10), ry + UY(13), (Col){ 170, 170, 170, 255 }, s);
        float sw = armed ? text_w(F_BOLD, UF(18), "TAP AGAIN") : s[0] ? fminf(text_w(F_SEMI, UF(16), s), UX(140)) : 0;
        text_fit(F_BOLD, UF(21), X + UX(10), ry + UY(9), W - UX(30) - (int)sw, tc, t);
        if (kind == LIB_TRACK) dj_hit(X, ry, W, rh, HT_DSONG, k, r, 0);
    }
    /* KEY LOCK / PHONES */
    int ky = UY(548), kw = UX(190), kh = UY(84);
    tr_box(X, ky, kw, kh, d->keylock, WHITE_);
    text_c(F_BOLD, UF(25), X + kw / 2.f, ky + UY(14), d->keylock ? BLACK_ : WHITE_, "KEY LOCK");
    text_c(F_SEMI, UF(18), X + kw / 2.f, ky + UY(48), d->keylock ? BLACK_ : (Col){ 170, 170, 170, 255 }, d->keylock ? "ON" : "OFF");
    dj_hit(X, ky, kw, kh, HT_DKEY, k, 0, 0);
    int phx = X + W - kw, setup = g_eng.out_mode == OUT_STEREO && !room_phones(), on = !setup && g_eng.pfl[k];
    tr_box(phx, ky, kw, kh, on, WHITE_);
    { Col ic = on ? BLACK_ : WHITE_; int cx = phx + UX(36), cy = ky + UY(44), r = UY(17);
      col(ic); for (int a = 0; a <= 40; a++) { double t = M_PI + M_PI * a / 40.0; fill(cx + (int)(r * cos(t)) - 1, cy + (int)(r * sin(t)) - 1, UY(4), UY(4)); }
      fill(cx - r - UY(2), cy, UY(8), UY(16)); fill(cx + r - UY(5), cy, UY(8), UY(16)); }
    text(F_BOLD, UF(24), phx + UX(66), ky + UY(14), on ? BLACK_ : WHITE_, "PHONES");
    text(F_SEMI, UF(18), phx + UX(66), ky + UY(48), on ? BLACK_ : setup ? DJ_PK : (Col){ 170, 170, 170, 255 }, setup ? "SET UP" : on ? "ON" : "OFF");
    dj_hit(phx, ky, kw, kh, HT_DPH, k, 0, 0);
}

/* hold a hot cue 1 s = clear it; called every frame from the DJ tab */
static void tr_tick(void) {
    if (g_tr.hot_k >= 0 && !g_tr.hot_done && SDL_GetTicks() - g_tr.hot_ms >= 1000) {
        deck_hot_set(&g_eng.deck[g_tr.hot_k], g_tr.hot_n, -1); g_tr.hot_done = 1;
        ui_toast("DECK %c: HOT %d CLEARED", g_tr.hot_k ? 'R' : 'L', g_tr.hot_n);
    }
    if (g_mono_tab != TAB_DJ || g_dj_8x8 || g_ctl_open) { if (g_tr.cue[0] || g_tr.cue[1]) mono_transport_cancel(); g_tr.open[0] = g_tr.open[1] = 0; }
}

static void audio_open(void) { g_ctl_open = 2; g_tr.dev_ms = 0; }

static int transport_touch_down(DjHit *h, int x, int y) {
    (void)x;
    Deck *d = h->kind >= HT_TCUE && h->kind <= HT_DBLK ? &g_eng.deck[h->a & 1] : NULL;
    int k = h->a & 1;
    switch (h->kind) {
    case HT_TCUE: deck_cue_down(d); g_tr.cue[k] = 1; g_djdrag.kind = HT_TCUE; g_djdrag.a = k; g_djdrag.x = h->x; g_djdrag.y = h->y; g_djdrag.w = h->w; g_djdrag.h = h->h; return 1;
    case HT_TPLAY: deck_play(d); return 1;
    case HT_TSYNC: deck_sync_toggle(d); return 1;
    case HT_TLOOPM: deck_loop_scale(d, .5f); return 1;
    case HT_TLOOP: deck_loop_toggle(d); return 1;
    case HT_TLOOPP: deck_loop_scale(d, 2.f); return 1;
    case HT_TMORE: g_tr.open[k] = !g_tr.open[k]; g_tr.arm_ms[k] = 0; if (g_tr.open[k]) { sx_start(); ss_filter(); g_tr.song0[k] = g_ss.sel; } return 1;
    case HT_TEMPOV: deck_tempo_reset(d); return 1;
    case HT_TEMPO: g_djdrag.kind = HT_TEMPO; g_djdrag.a = k; g_tr.t0 = d->tempo; g_tr.y0 = y; return 1;
    case HT_DHOT: deck_hot_press(d, h->b); g_tr.hot_k = k; g_tr.hot_n = h->b; g_tr.hot_ms = SDL_GetTicks(); g_tr.hot_done = 0; g_djdrag.kind = HT_DHOT; return 1;
    case HT_DLDUP: g_tr.song0[k] -= 3; g_tr.arm_ms[k] = 0; return 1;
    case HT_DLDDN: g_tr.song0[k] += 3; g_tr.arm_ms[k] = 0; return 1;
    case HT_DSONG: {
        int r = h->b;
        if (d->playing && !(g_tr.arm_row[k] == r && g_tr.arm_ms[k] && SDL_GetTicks() - g_tr.arm_ms[k] < 3000)) { g_tr.arm_row[k] = r; g_tr.arm_ms[k] = SDL_GetTicks(); return 1; }
        g_tr.arm_ms[k] = 0; ss_load_row(r, k); return 1; }
    case HT_DKEY: deck_keylock_toggle(d); return 1;
    case HT_DPH:
        if (g_eng.out_mode == OUT_STEREO && !room_phones()) { audio_open(); return 1; }
        g_eng.pfl[k] = !g_eng.pfl[k]; return 1;
    case HT_DBLK: return 1;
    }
    return 0;
}
static int transport_drag(int x, int y) {
    if (g_djdrag.kind == HT_TCUE) {              /* finger slid off CUE: let go */
        if (x < g_djdrag.x || x >= g_djdrag.x + g_djdrag.w || y < g_djdrag.y || y >= g_djdrag.y + g_djdrag.h) { tr_cue_release(g_djdrag.a); g_djdrag.kind = -1; }
        return 1;
    }
    if (g_djdrag.kind == HT_TEMPO) {
        Deck *d = &g_eng.deck[g_djdrag.a];
        double t = g_tr.t0 + (double)(y - g_tr.y0) / (UY(204) > 1 ? UY(204) : 1) * 2.0 * d->range;
        if (t > d->range) t = d->range; if (t < -d->range) t = -d->range;
        if (fabs(t) < 0.002) t = 0;
        if (t != d->tempo) deck_tempo_nudge(d, t - d->tempo);
        return 1;
    }
    if (g_djdrag.kind == HT_DHOT) return 1;
    if (g_djdrag.kind == HT_AMIX || g_djdrag.kind == HT_ALVL) {
        float v = (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1); v = v < 0 ? 0 : v > 1 ? 1 : v;
        int p = (int)lroundf(v * 100);
        if (g_djdrag.kind == HT_AMIX) { g_set.cue_mix = p; g_eng.cue_mix = p / 100.f; } else { g_set.cue_level = p; g_eng.cue_level = p / 100.f; }
        return 1;
    }
    return 0;
}
static void transport_up(void) {
    if (g_djdrag.kind == HT_TCUE) tr_cue_release(g_djdrag.a);
    if (g_djdrag.kind == HT_DHOT) g_tr.hot_k = -1;
    if (g_djdrag.kind == HT_AMIX || g_djdrag.kind == HT_ALVL) settings_save();
}

/* ---- SETTINGS > AUDIO ---------------------------------------------------------------- */
static void audio_devs(void) {
    if (g_tr.dev_ms && SDL_GetTicks() - g_tr.dev_ms < 3000) return;
    g_tr.dev_ms = SDL_GetTicks() | 1;
    int n = SDL_GetNumAudioDevices(0); if (n > 23) n = 23; if (n < 0) n = 0;
    g_tr.ndev = 1; g_tr.dev[0][0] = 0;                  /* 0 = system default */
    for (int i = 0; i < n; i++) { const char *nm = SDL_GetAudioDeviceName(i, 0); if (nm) snprintf(g_tr.dev[g_tr.ndev++], 128, "%s", nm); }
}
static void audio_row(int x, int y, int w, int h, int on, int dim, const char *t, const char *s, int kind, int a, int b) {
    if (on) { col(DJ_PK); fill(x, y, w, h); col(WHITE_); frame(x, y, w, h); frame(x + 1, y + 1, w - 2, h - 2); }
    else { cola(BLACK_, 236); fill(x, y, w, h); cola(WHITE_, 40); frame(x, y, w, h); }
    Col tc = on ? BLACK_ : dim ? (Col){ 110, 110, 110, 255 } : WHITE_;
    text_fit(F_BOLD, UF(23), x + UX(14), y + UY(10), w - UX(28), tc, t);
    text_fit(F_SEMI, UF(17), x + UX(14), y + UY(40), w - UX(28), on ? BLACK_ : dim ? (Col){ 100, 100, 100, 255 } : (Col){ 190, 190, 190, 255 }, s);
    if (kind >= 0) dj_hit(x, y, w, h, kind, a, b, 0);
}
static void audio_head(int x, const char *t, const char *s) {
    dj_panel(x, UY(84), UX(404), UY(54), 236);
    text(F_BOLD, UF(23), x + UX(12), UY(88), WHITE_, t);
    text(F_SEMI, UF(16), x + UX(12), UY(116), (Col){ 200, 200, 200, 255 }, s);
}
static void draw_audioset(void) {
    audio_devs();
    static const int MODE[4] = { OUT_TWO, OUT_QUAD, OUT_SPLIT, OUT_STEREO };
    static const char *MT[4] = { "TWO DEVICES", "ONE INTERFACE, 4 OUTS", "SPLIT CABLE", "OFF" };
    static const char *MS[4] = { "MAIN ON ONE, PHONES ON THE OTHER", "MAIN 1-2, PHONES 3-4", "ONE JACK, BOTH IN MONO", "NO HEADPHONE CUE" };
    audio_head(UX(24), "HEADPHONES", "HOW YOU LISTEN BEFORE THE CROWD");
    for (int i = 0; i < 4; i++) audio_row(UX(24), UY(144 + 76 * i), UX(404), UY(70), g_set.out_mode == MODE[i], 0, MT[i], MS[i], HT_AMODE, MODE[i], 0);
    audio_head(UX(438), "MAIN OUT", "WHAT THE CROWD HEARS");
    audio_head(UX(852), "PHONES OUT", g_set.out_mode == OUT_TWO ? "WHAT YOU HEAR" : "ONLY WITH TWO DEVICES");
    for (int c = 0; c < 2; c++) {
        int x = UX(c ? 852 : 438), sc = g_tr.dev_scroll[c];
        if (sc > g_tr.ndev - 4) sc = g_tr.ndev - 4; if (sc < 0) sc = 0; g_tr.dev_scroll[c] = sc;
        const char *cur = c ? g_set.cue_dev : g_set.out_dev, *other = c ? g_set.out_dev : g_set.cue_dev;
        int dim = c && g_set.out_mode != OUT_TWO;
        for (int i = 0; i < 4 && sc + i < g_tr.ndev; i++) {
            int di = sc + i; const char *nm = g_tr.dev[di];
            int on = !strcmp(cur, nm), taken = nm[0] && g_set.out_mode == OUT_TWO && !strcmp(other, nm);
            char up[160]; mono_upper(up, sizeof up, di ? nm : "SYSTEM DEFAULT");
            const char *sub = di == 0 ? "FOLLOWS WINDOWS" : taken ? (c ? "IN USE BY MAIN OUT" : "IN USE BY PHONES OUT") : on ? (c ? "READY" : "PLAYING") : "";
            int armed = !c && g_tr.main_arm_ms && g_tr.main_arm_dev == di && SDL_GetTicks() - g_tr.main_arm_ms < 3000;
            if (armed) sub = "TAP AGAIN, CUTS SOUND";
            audio_row(x, UY(144 + 76 * i), UX(404), UY(70), on && !dim, dim || (taken && !on), up, sub, dim || taken ? HT_ABLK : HT_ADEV, c, di);
        }
        if (g_tr.ndev > 4) {
            char m[32]; snprintf(m, sizeof m, "%d-%d OF %d", sc + 1, sc + 4, g_tr.ndev);
            text_r(F_SEMI, UF(15), x + UX(396), UY(90), (Col){ 200, 200, 200, 255 }, m);
            dj_btn(x + UX(404) - UX(96), UY(112), UX(44), UY(24), 0, WHITE_, "UP", UF(13), HT_ASCR, c, -1);
            dj_btn(x + UX(404) - UX(48), UY(112), UX(44), UY(24), 0, WHITE_, "DN", UF(13), HT_ASCR, c, 1);
        }
    }
    char v[24];
    snprintf(v, sizeof v, "CUE %d %%", g_set.cue_mix);
    dj_slider(UX(24), UY(454), UX(404), UY(112), "CUE / MAIN MIX", g_set.cue_mix / 100.f, v, HT_AMIX, 0);
    snprintf(v, sizeof v, "%d %%", g_set.cue_level);
    dj_slider(UX(438), UY(454), UX(404), UY(112), "PHONES LEVEL", g_set.cue_level / 100.f, v, HT_ALVL, 0);
    int st = g_set.out_mode == OUT_STEREO;
    col(st ? (Col){ 70, 70, 70, 255 } : WHITE_); fill(UX(852), UY(454), UX(404), UY(112));
    text_c(F_BOLD, UF(27), UX(852 + 202), UY(480), st ? (Col){ 160, 160, 160, 255 } : BLACK_, "TEST PHONES");
    if (st) text_c(F_SEMI, UF(16), UX(852 + 202), UY(520), (Col){ 200, 200, 200, 255 }, "PICK A HEADPHONES MODE FIRST");
    dj_hit(UX(852), UY(454), UX(404), UY(112), HT_ATEST, 0, 0, 0);
}
static int audio_touch_down(DjHit *h, int x, int y) {
    (void)y;
    switch (h->kind) {
    case HT_CAUDIO: audio_open(); return 1;
    case HT_CALLY: g_ctl_open = 1; return 1;
    case HT_AMODE: g_set.out_mode = h->a; audio_apply_routing(); settings_save(); ui_toast("HEADPHONES: %s", OUT_MODE_NAMES[h->a]); return 1;
    case HT_ADEV: {
        const char *nm = g_tr.dev[h->b];
        if (h->a == 0) {
            if (!strcmp(g_set.out_dev, nm)) return 1;
            int playing = g_eng.deck[0].playing || g_eng.deck[1].playing;
            if (playing && !(g_tr.main_arm_ms && g_tr.main_arm_dev == h->b && SDL_GetTicks() - g_tr.main_arm_ms < 3000)) { g_tr.main_arm_ms = SDL_GetTicks(); g_tr.main_arm_dev = h->b; return 1; }
            g_tr.main_arm_ms = 0;
            snprintf(g_set.out_dev, sizeof g_set.out_dev, "%s", nm);
        } else snprintf(g_set.cue_dev, sizeof g_set.cue_dev, "%s", nm);
        audio_apply_routing(); settings_save();
        ui_toast("%s: %s", h->a ? "PHONES OUT" : "MAIN OUT", nm[0] ? nm : "SYSTEM DEFAULT");
        return 1; }
    case HT_ASCR: g_tr.dev_scroll[h->a] += h->b; return 1;
    case HT_ABLK: return 1;
    case HT_AMIX: case HT_ALVL:
        g_djdrag.kind = h->kind; g_djdrag.x = h->x + UX(16); g_djdrag.w = h->w - UX(32);
        return transport_drag(x, y);
    case HT_ATEST:
        if (g_eng.out_mode == OUT_STEREO) { ui_toast("PICK A HEADPHONES MODE FIRST"); return 1; }
        g_eng.test_tone = (int)(0.6 * g_eng.rate); ui_toast("TEST TONE IN THE HEADPHONES"); return 1;
    }
    return 0;
}
