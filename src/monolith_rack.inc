/* RACK_V1, SCALE_V1, LONGCLIP_V1: the two views of an instrument (tracks A-D), included by
 * monolith_tabs.inc. Monton 12-25: "Mejoremos esta interfaz de escala y modificadores de sonido como
 * efectos en rack", "Que solo aparecen estas notas", "los loops pueden durar mas de sus 16 barras".
 *   RACK   8 presets over 8 cards; tap a card's name = on / off
 *   NOTES  8 clips, 8 rows of the scale (4 on the drums) x 16 steps, then key, scale, octave, bars, page
 * The sound itself is in groove_snd.inc, notes and saving in groove_inst.inc. */
enum { RK_WAVE, RK_DETUNE, RK_SUB, RK_TUNE, RK_FILTER, RK_CUTOFF, RK_RESO, RK_ENV, RK_ATTACK, RK_DECAY, RK_LEVEL, RK_LFO, RK_SHAPE, RK_TARGET, RK_RATE, RK_DEPTH,
       RK_DRV, RK_DRIVE, RK_TONE, RK_CRUSH, RK_BITS, RK_HOLD, RK_DELAY, RK_TIME, RK_FEEDBACK, RK_MIX, RK_REVERB, RK_SIZE, RK_WET, RK_N };
static const struct { const char *id, *label; int steps; } RK[RK_N] = {
    { "wave", "WAVE", 4 }, { "detune", "DETUNE", 0 }, { "sub", "SUB", 0 }, { "tune", "TUNE", 0 },
    { "filter", "FILTER", 2 }, { "cutoff", "CUTOFF", 0 }, { "reso", "RESO", 0 }, { "env", "ENV", 0 },
    { "attack", "ATTACK", 0 }, { "decay", "DECAY", 0 }, { "level", "LEVEL", 0 },
    { "lfo", "LFO", 2 }, { "shape", "SHAPE", 5 }, { "target", "MOVES", 3 }, { "rate", "RATE", 8 }, { "depth", "DEPTH", 0 },
    { "drv", "DRIVE", 2 }, { "drive", "AMOUNT", 0 }, { "tone", "TONE", 0 },
    { "crush", "CRUSH", 2 }, { "bits", "BITS", 0 }, { "hold", "RATE", 0 },
    { "delay", "DELAY", 2 }, { "time", "TIME", 6 }, { "feedback", "REPEAT", 0 }, { "mix", "MIX", 0 },
    { "reverb", "REVERB", 2 }, { "size", "SIZE", 0 }, { "wet", "MIX", 0 },
};
/* a card: its switch (-1 = always on) and up to four controls */
typedef struct { const char *name; int sw, c[4]; } RkCard;
static const RkCard RK_CARD[8] = {
    { "OSC", -1, { RK_WAVE, RK_DETUNE, RK_SUB, RK_TUNE } }, { "FILTER", RK_FILTER, { RK_CUTOFF, RK_RESO, RK_ENV, -1 } },
    { "AMP", -1, { RK_ATTACK, RK_DECAY, RK_LEVEL, -1 } },   { "LFO", RK_LFO, { RK_SHAPE, RK_TARGET, RK_RATE, RK_DEPTH } },
    { "DRIVE", RK_DRV, { RK_DRIVE, RK_TONE, -1, -1 } },     { "CRUSH", RK_CRUSH, { RK_BITS, RK_HOLD, -1, -1 } },
    { "DELAY", RK_DELAY, { RK_TIME, RK_FEEDBACK, RK_MIX, -1 } }, { "REVERB", RK_REVERB, { RK_SIZE, RK_WET, -1, -1 } },
};
static const RkCard RK_DRUMS[3] = { { "DRUMS", -1, { RK_TUNE, -1, -1, -1 } }, { "FILTER", RK_FILTER, { RK_CUTOFF, RK_RESO, -1, -1 } }, { "AMP", -1, { RK_DECAY, RK_LEVEL, -1, -1 } } };
static const char *RK_WAVES[4] = { "SAW", "SQUARE", "TRIANGLE", "SINE" }, *RK_SHAPES[5] = { "SINE", "TRI", "SAW", "SQUARE", "RANDOM" }, *RK_MOVES[3] = { "FILTER", "PITCH", "VOLUME" };
static const char *RK_RATES[8] = { "4 BARS", "2 BARS", "1 BAR", "1/2", "1/4", "1/8", "1/8 T", "1/16" }, *RK_TIMES[6] = { "1/16", "1/8 T", "1/8", "3/16", "1/4", "1/2" };

static void  rk_id(char *id, int n, int i) { snprintf(id, n, "%s.%c.%s", g_inst.g ? "R" : "L", 'A' + g_inst.t, RK[i].id); }
static float rk_get(int i) { char id[24]; rk_id(id, sizeof id, i); return groove_param_get(id); }
static void  rk_set(int i, float v) { char id[24]; rk_id(id, sizeof id, i); groove_param_set(id, v < 0 ? 0 : v > 1 ? 1 : v); }
static int   rk_steps(int i) { return i >= 0 && i < RK_N ? RK[i].steps : 0; }
static int   rk_opt(int i) { return (int)lroundf(rk_get(i) * (RK[i].steps - 1)); }
static const char *rk_text(int i, char *b, int n) {
    float v = rk_get(i);
    if (i == RK_RATE) snprintf(b, n, "%s", RK_RATES[rk_opt(i)]);
    else if (i == RK_TIME) snprintf(b, n, "%s", RK_TIMES[rk_opt(i)]);
    else if (i == RK_CUTOFF) { float hz = 80.f * powf(150.f, v); if (hz >= 1000) snprintf(b, n, "%.1fK", hz / 1000); else snprintf(b, n, "%d HZ", (int)hz); }
    else if (i == RK_ATTACK) { float ms = 3.f * powf(667.f, v); if (ms >= 1000) snprintf(b, n, "%.1f S", ms / 1000); else snprintf(b, n, "%d MS", (int)ms); }
    else if (i == RK_TUNE) snprintf(b, n, "%+.1f", (v - 0.5f) * 24);
    else snprintf(b, n, "%d", (int)lroundf(v * 100));
    return b;
}
/* a curve inside a box: kind 0 = waveform `s`, 1 = one LFO turn of shape `s` (RANDOM: four turns) */
static void rk_curve(int kind, int s, int x, int y, int w, int h, Col c) {
    int py = 0; col(c);
    for (int i = 0; i <= w; i++) {
        float f = i / (float)w * 0.999f, v = kind ? groove_lfo_draw(s, s == 4 ? f * 4 : f) : groove_osc_draw(s, f * 2 - (int)(f * 2));
        int yy = y + h / 2 - (int)lroundf(v * h * 0.46f);
        if (!i) py = yy;
        int a = yy < py ? yy : py, b = yy < py ? py : yy;
        fill(x + i, a, 1, b - a + UY(3)); py = yy;
    }
}
/* < text >: the left and right parts step */
static void sy_stepper(int x, int y, int w, int h, const char *txt, int px, int kind, int a) {
    int ar = UX(11), mid = y + h / 2, hw = w * 2 / 5;
    cola(BLACK_, 236); fill(x, y, w, h); cola(WHITE_, 40); frame(x, y, w, h);
    text_c(F_BOLD, px, x + w / 2.f, mid - px * 0.62f, WHITE_, txt);
    tri(x + UX(8), mid, x + UX(8) + ar, mid - UY(12), x + UX(8) + ar, mid + UY(12), WHITE_);
    tri(x + w - UX(8), mid, x + w - UX(8) - ar, mid - UY(12), x + w - UX(8) - ar, mid + UY(12), WHITE_);
    dj_hit(x, y, hw, h, kind, a, 0, -1); dj_hit(x + w - hw, y, hw, h, kind, a, 1, 1);
}

/* ---- RACK ------------------------------------------------------------------- */
#define RK_X(k) (24 + (k) * 154.6f)
static void inst_rack(Col tc) {
    int g = g_inst.g, t = g_inst.t, ed = 0, pre = groove_snd_preset(g, t, &ed);
    const Col OFF = { 128, 124, 134, 255 };
    for (int k = 0; k < 8; k++) {
        int x = UX(RK_X(k)), w = UX(150), y = UY(156), h = UY(54), on = k == pre && !ed;
        if (on) { col(tc); fill(x, y, w, h); } else { cola(BLACK_, 236); fill(x, y, w, h); }
        if (k == pre) { col(ed ? tc : WHITE_); for (int f = 0; f < 3; f++) frame(x + f, y + f, w - 2 * f, h - 2 * f); }
        text_c(F_BOLD, UF(24), x + w / 2.f, y + UY(13), on ? BLACK_ : WHITE_, groove_snd_name(t, k));
        dj_hit(x, y, w, h, HT_IPRE, k, 0, 0);
    }
    for (int k = 0; k < 8; k++) {
        const RkCard *cd = t == 0 && k < 3 ? &RK_DRUMS[k] : &RK_CARD[k];
        int x = UX(RK_X(k)), w = UX(150), y0 = UY(218), hh = UY(50), on = cd->sw < 0 || rk_get(cd->sw) >= 0.5f;
        dj_panel(x, y0, w, UY(414), 236);
        if (cd->sw >= 0 && on) { col(tc); fill(x, y0, w, hh); }
        else { cola(on ? tc : WHITE_, on ? 60 : 26); fill(x, y0, w, hh); }
        text(F_BOLD, UF(25), x + UX(12), y0 + UY(10), cd->sw >= 0 && on ? BLACK_ : on ? WHITE_ : OFF, cd->name);
        if (cd->sw >= 0) { text_r(F_BOLD, UF(17), x + w - UX(10), y0 + UY(15), on ? BLACK_ : OFF, on ? "ON" : "OFF"); dj_hit(x, y0, w, hh, HT_ISEG, cd->sw, 0, 0); }
        cola(on ? tc : WHITE_, on ? 150 : 40); frame(x, y0, w, UY(414));
        for (int j = 0; j < 4; j++) {
            int i = cd->c[j], y = UY(272 + 90 * j), h = UY(86); if (i < 0) continue;
            Col lc = on ? WHITE_ : OFF, vc = on ? DJ_PK : OFF; char b[16];
            text(F_BOLD, UF(18), x + UX(10), y + UY(8), lc, RK[i].label);
            if (i == RK_WAVE || i == RK_SHAPE || i == RK_TARGET) {      /* a choice: each tap takes the next */
                int o = rk_opt(i);
                cola(WHITE_, 20); fill(x + UX(6), y + UY(2), w - UX(12), h - UY(6)); text(F_BOLD, UF(18), x + UX(10), y + UY(8), lc, RK[i].label);
                const char *nm = i == RK_WAVE ? RK_WAVES[o] : i == RK_SHAPE ? RK_SHAPES[o] : RK_MOVES[o];
                if (i == RK_TARGET) text_c(F_BOLD, UF(26), x + w / 2.f, y + UY(38), on ? tc : OFF, nm);
                else {
                    text_r(F_BOLD, UF(18), x + w - UX(10), y + UY(8), vc, nm);
                    int cx = x + UX(16), cw = w - UX(32), cy = y + UY(38), ch = UY(36);
                    rk_curve(i == RK_SHAPE, o, cx, cy, cw, ch, on ? tc : OFF);
                    if (i == RK_SHAPE && on) {                          /* where the LFO is now */
                        double turn = groove_lfo_turn(g, t); float f = (float)(turn - floor(turn)), v = o == 4 ? groove_lfo_draw(4, floorf(f * 4)) : groove_lfo_draw(o, f);
                        col(WHITE_); fill(cx + (int)(f * cw) - UX(4), cy + ch / 2 - (int)(v * ch * 0.46f) - UY(3), UX(9), UY(9));
                    }
                }
                dj_hit(x, y, w, h, HT_ISEG, i, 0, 0);
                continue;
            }
            float v = rk_get(i); int rx = x + UX(12), rw = w - UX(24), ry = y + UY(56);
            text_r(F_BOLD, UF(18), x + w - UX(10), y + UY(8), vc, rk_text(i, b, sizeof b));
            cola(WHITE_, 60); fill(rx, ry, rw, UY(5));
            col(vc); fill(rx, ry, (int)(v * rw), UY(5)); fill(rx + (int)(v * (rw - UX(12))), ry - UY(13), UX(12), UY(31));
            dj_hit(x, y, w, h, HT_ISYN, i, 0, 0);
            if (g_djdrag.kind == HT_ISYN && g_djdrag.a == i) { g_djdrag.x = rx; g_djdrag.w = rw; }
        }
    }
}

/* ---- NOTES ------------------------------------------------------------------ */
#define NRW 8
/* the clip changed: show its lowest note and a page it has */
static void notes_view(void) {
    int g = g_inst.g, t = g_inst.t, c = g_inst.c, n = groove_octave_degrees(g), mx = groove_degrees(g) - NRW;
    int key = 1 + g + 2 * t + 8 * c + 64 * groove_scale(g);
    if (key != g_inst.key) {
        int lo, hi; groove_note_range(g, t, c, &lo, &hi);
        g_inst.low = lo < 0 ? n * 2 : hi - lo < NRW ? lo : hi - NRW + 1; g_inst.page = 0; g_inst.key = key;
    }
    if (g_inst.low > mx) g_inst.low = mx; if (g_inst.low < 0) g_inst.low = 0;
    if (g_inst.page >= groove_bars(g, t, c)) g_inst.page = 0;
}
static void inst_notes(Col tc) {
    int g = g_inst.g, t = g_inst.t, c = g_inst.c, mel = groove_melodic(g, t);
    int pl = groove_playing_g(g, t), qd = groove_queued_g(g, t), bars = groove_bars(g, t, c), pos = pl == c ? groove_clip_pos(g, t) : -1;
    const Col DIM = { 110, 110, 110, 255 };
    notes_view();
    for (int k = 0; k < 8; k++) {
        int x = UX(RK_X(k)), w = UX(150), y = UY(156), h = UY(54);
        char nb[8]; snprintf(nb, sizeof nb, "%c%d", 'A' + t, k + 1);
        int used = groove_clip_used(g, t, k), blink = (SDL_GetTicks() / 250) & 1, b = groove_bars(g, t, k);
        if (pl == k && !(qd == -1 && blink)) { col(tc); fill(x, y, w, h); }
        else if (qd == k && blink) { cola(tc, 120); fill(x, y, w, h); }
        else { cola(BLACK_, 236); fill(x, y, w, h); }
        if (k == c) { col(WHITE_); frame(x, y, w, h); frame(x + 1, y + 1, w - 2, h - 2); frame(x + 2, y + 2, w - 4, h - 4); }
        Col lc = pl == k ? BLACK_ : used ? WHITE_ : DIM;
        text_c(F_BOLD, UF(26), x + w / 2.f, y + UY(12), lc, nb);
        if (b > 1) { char bt[12]; snprintf(bt, sizeof bt, "%d BARS", b); text_r(F_BOLD, UF(14), x + w - UX(9), y + UY(33), lc, bt); }
        dj_hit(x, y, w, h, HT_ICLIP, k, 0, 0);
    }
    /* the grid, high notes on top; the name on the left is a key to listen to */
    int rows = mel ? NRW : 4, n = groove_octave_degrees(g); float rp = 344.f / rows;
    int cur = pos >= 0 && pos / 16 == g_inst.page ? pos % 16 : -1;
    for (int r = 0; r < rows; r++) {
        int d = mel ? g_inst.low + rows - 1 - r : r, y = UY(218 + rp * r), h = UY(rp - 4), root = mel && d % n == 0;
        char rn[16]; if (mel) groove_degree_name(g, t, d, rn, sizeof rn); else groove_row_name(g, t, r, rn, sizeof rn);
        if (root) { cola(tc, 90); fill(UX(24), y, UX(124), h); } else { cola(BLACK_, 236); fill(UX(24), y, UX(124), h); }
        cola(tc, 60); frame(UX(24), y, UX(124), h);
        text(F_BOLD, UF(24), UX(38), y + h / 2.f - UF(24) * 0.62f, WHITE_, rn);
        dj_hit(UX(24), y, UX(124), h, HT_IROW, d, 0, 0);
        for (int s = 0; s < 16; s++) {
            int st = g_inst.page * 16 + s, x = UX(154) + (int)(s * UX(69.1f)), w = UX(65.6f), v = mel ? groove_note(g, t, c, d, st) : groove_step(g, t, c, r, st);
            if (v) { cola(tc, (Uint8)(128 + v)); fill(x, y, w, h); }
            else { cola(BLACK_, (Uint8)(s % 4 == 0 ? 190 : 230)); fill(x, y, w, h); if (root) { cola(tc, 34); fill(x, y, w, h); } cola(WHITE_, s % 4 == 0 ? 60 : 26); frame(x, y, w, h); }
            if (s == cur) { cola(WHITE_, v ? 255 : 70); fill(x, y, w, h); if (v) { col(tc); fill(x + UX(6), y + UY(6), w - UX(12), h - UY(12)); } }
            dj_hit(x, y, w, h, HT_ISTEP, d, st, 0);
        }
    }
    /* key, scale, octave | bars | page | clear */
    int y = UY(566), h = UY(66);
    if (mel) {
        char kt[8]; snprintf(kt, sizeof kt, "%s", groove_key_name(groove_key(g)));
        sy_stepper(UX(24), y, UX(124), h, kt, UF(30), HT_IKEY, 0);
        sy_stepper(UX(154), y, UX(208), h, groove_scale_name(groove_scale(g)), UF(24), HT_ISCALE, 0);
        int lo, hi; groove_note_range(g, t, c, &lo, &hi);
        for (int k = 0; k < 2; k++) {                       /* lit when the clip has notes out of view that way */
            int x = UX(368 + 72 * k), w = UX(68), up = k == 1, more = up ? hi >= g_inst.low + NRW : lo >= 0 && lo < g_inst.low, end = up ? g_inst.low + NRW >= groove_degrees(g) : g_inst.low <= 0;
            if (more) { col(tc); fill(x, y, w, h); } else { cola(BLACK_, 236); fill(x, y, w, h); cola(WHITE_, 40); frame(x, y, w, h); }
            Col ic = more ? BLACK_ : end ? DIM : WHITE_; int cx = x + w / 2, a = UX(13);
            if (up) tri(cx, y + UY(10), cx - a, y + UY(28), cx + a, y + UY(28), ic); else tri(cx, y + UY(28), cx - a, y + UY(10), cx + a, y + UY(10), ic);
            text_c(F_BOLD, UF(17), cx, y + UY(38), ic, "OCT");
            dj_hit(x, y, w, h, HT_IOCT, up ? 1 : -1, 0, 0);
        }
    } else dj_slider(UX(24), y, UX(484), h, "LEVEL", rk_get(RK_LEVEL), NULL, HT_ISYN, RK_LEVEL);
    dj_panel(UX(516), y, UX(252), h, 236);
    text_c(F_BOLD, UF(18), UX(544), y + UY(23), WHITE_, "BARS");
    static const int BN[4] = { 1, 2, 4, 8 };
    for (int k = 0; k < 4; k++) { char b[4]; snprintf(b, sizeof b, "%d", BN[k]); dj_btn(UX(572 + 49 * k), y, UX(47), h, bars == BN[k], tc, b, UF(26), HT_IBARS, BN[k], 0); }
    for (int k = 0; k < bars && bars > 1; k++) {            /* pages: white = on screen, a bar underneath = playing */
        float pw = 376.f / bars; int x = UX(776 + pw * k), w = UX(pw - 3); char b[8]; snprintf(b, sizeof b, "%d", k + 1);
        dj_btn(x, y, w, h, k == g_inst.page, WHITE_, b, UF(24), HT_IPAGE, k, 0);
        if (pos >= 0 && pos / 16 == k) { col(tc); fill(x, y + h - UY(9), (int)(w * (pos % 16 + 1) / 16.f), UY(9)); }
    }
    int clr = g_inst.clr_ms && SDL_GetTicks() - g_inst.clr_ms < 1500;
    dj_btn(UX(1156), y, UX(100), h, clr, DJ_R, clr ? "SURE?" : "CLEAR", UF(22), HT_ICLR, 0, 0);
}
static int rack_touch_down(DjHit *h, int x) {
    int g = g_inst.g, t = g_inst.t, c = g_inst.c;
    switch (h->kind) {
    case HT_IVIEW: g_inst.snd = h->a; return 1;
    case HT_IPRE: groove_snd_load(g, t, h->a); return 1;
    case HT_IPSTEP: { int n = groove_snd_presets(); groove_snd_load(g, t, (groove_snd_preset(g, t, NULL) + h->c + n) % n); return 1; }
    case HT_ISEG: { int n = rk_steps(h->a); rk_set(h->a, (float)((rk_opt(h->a) + 1) % n) / (n - 1)); return 1; }
    case HT_ISYN: g_djdrag.kind = HT_ISYN; g_djdrag.a = h->a; g_djdrag.x = h->x + UX(12); g_djdrag.w = h->w - UX(24); rk_set(h->a, (float)(x - g_djdrag.x) / g_djdrag.w); return 1;
    case HT_IKEY: groove_key_set(g, groove_key(g) + h->c); return 1;
    case HT_ISCALE: groove_scale_set(g, groove_scale(g) + h->c); return 1;
    case HT_IOCT: g_inst.low += h->a * groove_octave_degrees(g); notes_view(); return 1;
    case HT_IBARS: groove_bars_set(g, t, c, h->a); return 1;
    case HT_IPAGE: g_inst.page = h->a; return 1;
    }
    return 0;
}
