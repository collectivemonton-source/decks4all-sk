/* MONOLITH_V1: the MONOLITH main screen, included by ui.c (uses its drawing helpers).
 * The visual fills the screen; the stream-style HUD sits on top; the two decks'
 * waveforms are always at the bottom. Every DJ control keeps working. */

static const Col MONO_OR = { 255, 90, 31, 255 }, MONO_MG = { 255, 61, 154, 255 };

static struct { int x, w, y, rh, nx, ok; } g_mono_hit;
static struct { int x, y, w, h; } g_mono_chip, g_mono_swap;

/* TOUCH_V1: finger / mouse on the faders. what: 0 down, 1 move, 2 up */
int mono_touch(int x, int y, int what) {
    MonoState *g = &g_mono;
    int vtop = g_mono_hit.nx, vbot = g_mono_hit.ok;
    if (what == 2) {
        if (g->drag >= 0) { g->held[g->drag] = 0; if (!g->lock[g->drag]) g->rel_at[g->drag] = now_seconds(); g->drag = -1; return 1; }
        return 0;
    }
    if (what == 1) {
        if (g->drag < 0) return 0;
        float v = (float)(vbot - y) / (vbot > vtop ? vbot - vtop : 1);
        g->ovr[g->drag] = v < 0 ? 0 : v > 1 ? 1 : v;
        return 1;
    }
    if (x >= g_mono_chip.x && x < g_mono_chip.x + g_mono_chip.w && y >= g_mono_chip.y && y < g_mono_chip.y + g_mono_chip.h) {
        mono_clean_toggle(); return 1;               /* CLEAN_V1: tap the chip */
    }
    if (g_mono_swap.w && x >= g_mono_swap.x && x < g_mono_swap.x + g_mono_swap.w && y >= g_mono_swap.y && y < g_mono_swap.y + g_mono_swap.h) {
        mono_screens_swap(); return 1;               /* SWAP_V1 */
    }
    if (!g_mono_hit.w || y < g_mono_hit.y - 8 || y > g_mono_hit.rh + 8 || x < g_mono_hit.x) return 0;
    int i = (x - g_mono_hit.x) / g_mono_hit.w;
    if (i < 0 || i >= MO_N) return 0;
    if (y > vbot + 4) {                             /* the name: lock / unlock */
        g->lock[i] = !g->lock[i];
        if (g->lock[i]) { const MonoMods *m = &g->mods; float cur[MO_N] = { m->warp, m->sat, m->pixel, m->blur, m->trails, m->stutter, m->mosh, m->split, m->xf };
                          if (!g->held[i] && g->rel_at[i] <= 0) g->ovr[i] = cur[i]; }
        else g->rel_at[i] = now_seconds();
        return 1;
    }
    g->drag = i; g->held[i] = 1; g->rel_at[i] = 0;
    return mono_touch(x, y, 1);
}

static int mono_strip_h(void) { int h = SCREEN_H / 10; return h < 44 ? 44 : h > 96 ? 96 : h; }

static void mono_upper(char *o, size_t n, const char *s) {
    size_t i = 0;
    for (; *s && i + 1 < n; s++) o[i++] = (*s >= 'a' && *s <= 'z') ? *s - 32 : *s;
    o[i] = 0;
}

static void mono_bar(int x, int y, int w, float v, Col c) {
    cola(WHITE_, 40); fill(x, y, w, 2);
    int f = (int)(w * (v < 0 ? 0 : v > 1 ? 1 : v));
    col(c); fill(x, y, f, 2); fill(x + f - 1, y - 4, 2, 10);
}

static void draw_monolith(void) {
    static double last;
    double now = now_seconds();
    float dt = last > 0 ? (float)(now - last) : 1 / 60.f; if (dt > 0.1f) dt = 0.1f; last = now;
    mono_update(dt, now);
    const int SH = mono_strip_h(), strips = 2 * SH + 4;
    mono_draw(R, 0, 0, SCREEN_W, SCREEN_H);
    const MonoMods *m = &g_mono.mods;
    const int big = SCREEN_H >= 1000;
    const int f1 = big ? 15 : 12, f2 = big ? 34 : 24, f3 = big ? 17 : 13;

    /* ---- now playing (top left) ---- */
    int lead = m->lead;
    const Deck *d = &g_eng.deck[lead];
    char title[300] = "NO TRACK", sub[200] = "START > FINDER";
    if (d->track) {
        char a[260], t[260];
        mono_upper(t, sizeof t, d->track->title[0] ? d->track->title : "UNTITLED");
        mono_upper(a, sizeof a, d->track->artist);
        if (strchr(a, '\\') || strchr(a, '/') || strchr(a, ':')) a[0] = 0;   /* a folder path, not an artist */
        snprintf(title, sizeof title, "%s", t);
        double bpm = d->track->bpm * (1 + d->tempo);
        snprintf(sub, sizeof sub, "%s%sDECK %c  /  %.1f BPM%s%s%s", a, a[0] ? "  //  " : "", 'A' + lead, bpm,
                 d->track->key[0] ? "  /  " : "", d->track->key, automix_on() ? "  /  AUTOMIX" : "");
    }
    int hx = 24, hy = 20;
    float tw = text_w(F_BOLD, f2, title); if (tw > SCREEN_W * 0.55f) tw = SCREEN_W * 0.55f;
    float sw = text_w(F_SEMI, f3, sub); if (sw > tw) tw = sw;
    int hh = f1 + f2 + f3 + 40;
    cola(BLACK_, 150); fill(hx, hy, (int)tw + 40, hh);
    col(WHITE_); fill(hx, hy, 4, hh);
    text(F_SEMI, f1, hx + 18, hy + 8, (Col){ 170, 170, 170, 255 }, "MONOLITH  //  NOW PLAYING");
    text_fit(F_BOLD, f2, hx + 18, hy + 10 + f1 + 2, SCREEN_W * 0.55f, WHITE_, title);
    text_fit(F_SEMI, f3, hx + 18, hy + 14 + f1 + f2, SCREEN_W * 0.6f, (Col){ 150, 150, 150, 255 }, sub);
    /* phrase blocks: bar within the 8-bar phrase */
    if (d->track && deck_has_grid(d)) {
        double sec = g_disp[lead];
        double beat = (sec - d->track->first_beat) * d->track->bpm / 60.0;
        int bar = (int)floor(beat / 4); bar = ((bar % 8) + 8) % 8;
        int bx = hx + 18, by = hy + hh + 6, bs = big ? 12 : 9;
        for (int i = 0; i < 8; i++) {
            if (i <= bar) col(i == bar ? MONO_OR : WHITE_); else cola(WHITE_, 50);
            fill(bx + i * (bs + 4), by, bs, bs);
        }
    }

    /* ---- pages (top right): SELECT steps them ---- */
    static const char *PG[4] = { "DJ1 DECKS", "DJ2 LOOP", "DJ3 HOTCUE", "DJ4 FX" };
    int px = SCREEN_W - 24, py = 20, ph = f3 + 12;
    for (int i = 3; i >= 0; i--) {
        float w = text_w(F_BOLD, f3, PG[i]) + 22;
        px -= (int)w;
        if (i == g_ui.sel_mode) { col(WHITE_); fill(px, py, (int)w, ph); text(F_BOLD, f3, px + 11, py + 6, BLACK_, PG[i]); }
        else { cola(BLACK_, 150); fill(px, py, (int)w, ph); cola(WHITE_, 70); frame(px, py, (int)w, ph); text(F_BOLD, f3, px + 11, py + 6, (Col){ 190, 190, 190, 255 }, PG[i]); }
        px -= 6;
    }
    text_r(F_SEMI, f1, SCREEN_W - 24, py + ph + 8, (Col){ 150, 150, 150, 255 }, "SELECT > PAGE   START > FINDER   HOLD SELECT > DECKS VIEW   TAP CLEAN > CLEAN OUTPUT   HOLD SELECT+START 2 s > QUIT");

    /* ---- modifiers (bottom right): big vertical touch faders with data (TOUCH_V1) ---- */
    struct { const char *n; float v; const char *src; } R8[MO_N] = {
        { "WARP", m->warp, "EQ LOW" }, { "SAT", m->sat, "EQ MID" }, { "PIXEL", m->pixel, "EQ HIGH" },
        { "BLUR", m->blur, "LPF" }, { "TRAILS", m->trails, "ECHO" }, { "STUTTER", m->stutter, "LOOP" },
        { "MOSH", m->mosh, "GATE" }, { "SPLIT", m->split, "KICK VOC" }, { "MIX A/B", m->xf, "XFADER" },
    };
    int pw = (int)(SCREEN_W * 0.62f), cw = pw / MO_N, px0 = SCREEN_W - 20 - cw * MO_N;
    int pbot = SCREEN_H - strips - 14, ptop = pbot - (int)(SCREEN_H * 0.40f);
    int vtop = ptop + f3 + 14, vbot = pbot - 2 * f1 - 20;      /* fader travel */
    g_mono_hit.x = px0; g_mono_hit.w = cw; g_mono_hit.y = ptop; g_mono_hit.rh = pbot; g_mono_hit.nx = vtop; g_mono_hit.ok = vbot;
    cola(BLACK_, 140); fill(px0 - 8, ptop - 8, cw * MO_N + 16, pbot - ptop + 16);
    col(WHITE_); fill(px0 - 8, ptop - 8, 4, pbot - ptop + 16);
    for (int i = 0; i < MO_N; i++) {
        int x = px0 + i * cw, cx = x + cw / 2;
        int ovr = mono_overridden(i), act = R8[i].v > 0.03f && i != MO_MIX;
        Col c = ovr ? MONO_MG : act ? MONO_OR : WHITE_;
        if (g_mono.drag == i) { cola(MONO_MG, 45); fill(x + 2, ptop - 4, cw - 4, pbot - ptop + 8); }
        float v = R8[i].v < 0 ? 0 : R8[i].v > 1 ? 1 : R8[i].v;
        char vb[8]; snprintf(vb, sizeof vb, "%03d", (int)lroundf(v * 100));
        text_c(F_BOLD, f3, cx, ptop, c, vb);
        int tw2 = big ? 8 : 6, hy = vbot - (int)((vbot - vtop) * v), hh2 = big ? 18 : 14;
        cola(WHITE_, 45); fill(cx - tw2 / 2, vtop, tw2, vbot - vtop);
        col(c); fill(cx - tw2 / 2, hy, tw2, vbot - hy);
        if (ovr || act || i == MO_MIX) fill(x + 8, hy - hh2 / 2, cw - 16, hh2);
        else { cola(WHITE_, 140); fill(x + 12, hy - 1, cw - 24, 3); }
        text_c(F_BOLD, f1, cx, vbot + 10, c, R8[i].n);
        const char *src = g_mono.lock[i] ? "LOCK" : g_mono.held[i] || g_mono.rel_at[i] > 0 ? "TOUCH" : R8[i].src;
        text_c(F_SEMI, f1 - 2, cx, vbot + 12 + f1, ovr ? MONO_MG : (Col){ 140, 140, 140, 255 }, src);
    }
    text_r(F_SEMI, f1, SCREEN_W - 20, ptop - f1 - 16, (Col){ 150, 150, 150, 255 }, "DRAG = TOUCH OVERRIDE   TAP NAME = LOCK");

    /* ---- image counter, kick (bottom left, over the strips) ---- */
    char ic[160];
    snprintf(ic, sizeof ic, "%s   IMG %02d/%02d   KICK", mono_clean_open() ? "CLEAN ON" : "CLEAN OFF", m->img, m->nimg);
    int iy = SCREEN_H - strips - f1 - 12;
    g_mono_chip.x = 18; g_mono_chip.y = iy - 14; g_mono_chip.w = (int)text_w(F_SEMI, f1, ic) + 90; g_mono_chip.h = f1 + 30;
    cola(BLACK_, 140); fill(18, iy - 4, (int)text_w(F_SEMI, f1, ic) + 90, f1 + 10);
    if (mono_clean_open()) {
        col(MONO_MG); fill(18, iy - 4, 3, f1 + 10);
        int sx = 18 + g_mono_chip.w + 8, sw2 = (int)text_w(F_BOLD, f1, "SWAP SCREENS") + 24;
        g_mono_swap.x = sx; g_mono_swap.y = iy - 14; g_mono_swap.w = sw2; g_mono_swap.h = f1 + 30;
        cola(BLACK_, 160); fill(sx, iy - 4, sw2, f1 + 10); cola(WHITE_, 90); frame(sx, iy - 4, sw2, f1 + 10);
        text(F_BOLD, f1, sx + 12, iy, WHITE_, "SWAP SCREENS");
    } else g_mono_swap.w = 0;
    text(F_SEMI, f1, 24, iy, (Col){ 200, 200, 200, 255 }, ic);
    mono_bar((int)(24 + text_w(F_SEMI, f1, ic) + 10), iy + f1 / 2, 56, m->kick, MONO_MG);

    /* ---- the two decks, always at the bottom ---- */
    int y0 = SCREEN_H - strips;
    col(BLACK_); fill(0, y0, SCREEN_W, strips);
    if (g_wr[0].px) draw_wave(&g_eng.deck[0], y0 + 1, SH);
    if (g_wr[1].px) draw_wave(&g_eng.deck[1], y0 + SH + 3, SH);
}
