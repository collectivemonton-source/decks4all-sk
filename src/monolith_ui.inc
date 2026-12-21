/* MONOLITH_V1: the MONOLITH main screen, included by ui.c (uses its drawing helpers).
 * The visual fills the screen; the stream-style HUD sits on top; the two decks'
 * waveforms are always at the bottom. Every DJ control keeps working. */

static const Col MONO_OR = { 255, 90, 31, 255 }, MONO_MG = { 255, 61, 154, 255 };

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
    text_r(F_SEMI, f1, SCREEN_W - 24, py + ph + 8, (Col){ 150, 150, 150, 255 }, "SELECT > PAGE   START > FINDER   HOLD SELECT > DECKS VIEW");

    /* ---- modifiers (right): thin sliders with data ---- */
    struct { const char *n; float v; const char *src; } R8[] = {
        { "WARP", m->warp, "EQ LOW" }, { "SATURATION", m->sat, "EQ MID" }, { "PIXEL", m->pixel, "EQ HIGH" },
        { "BLUR", m->blur, "LPF" }, { "TRAILS", m->trails, "ECHO" }, { "STUTTER", m->stutter, "LOOP" },
        { "DATAMOSH", m->mosh, "GATE" }, { "RGB SPLIT", m->split, "KICK VOC" }, { "MIX A/B", m->xf, "XFADER" },
    };
    int n8 = (int)(sizeof R8 / sizeof R8[0]);
    int rw = big ? 420 : 300, rx = SCREEN_W - 24 - rw, rh = f3 + 14, ry = py + ph + 34;
    cola(BLACK_, 120); fill(rx - 10, ry - 6, rw + 10, n8 * rh + 10);
    for (int i = 0; i < n8; i++) {
        int y = ry + i * rh;
        int act = R8[i].v > 0.03f && i != n8 - 1;
        Col c = act ? MONO_OR : WHITE_;
        col(act ? MONO_OR : (Col){ 230, 230, 230, 255 }); fill(rx - 10, y, 3, rh - 4);
        text(F_BOLD, f1, rx + 2, y + 2, act ? MONO_OR : WHITE_, R8[i].n);
        int bx = rx + (big ? 150 : 108), bw = rw - (big ? 150 : 108) - (big ? 120 : 92);
        mono_bar(bx, y + rh / 2 - 2, bw, R8[i].v, c);
        char v[8]; snprintf(v, sizeof v, "%03d", (int)lroundf(R8[i].v * 100));
        text_r(F_BOLD, f1, rx + rw - (big ? 66 : 50), y + 2, c, v);
        text_r(F_SEMI, f1 - 2, rx + rw, y + 3, (Col){ 130, 130, 130, 255 }, R8[i].src);
    }

    /* ---- image counter, kick (bottom left, over the strips) ---- */
    char ic[160];
    snprintf(ic, sizeof ic, "IMG %02d/%02d   KICK", m->img, m->nimg);
    int iy = SCREEN_H - strips - f1 - 12;
    cola(BLACK_, 140); fill(18, iy - 4, (int)text_w(F_SEMI, f1, ic) + 90, f1 + 10);
    text(F_SEMI, f1, 24, iy, (Col){ 200, 200, 200, 255 }, ic);
    mono_bar((int)(24 + text_w(F_SEMI, f1, ic) + 10), iy + f1 / 2, 56, m->kick, MONO_MG);

    /* ---- the two decks, always at the bottom ---- */
    int y0 = SCREEN_H - strips;
    col(BLACK_); fill(0, y0, SCREEN_W, strips);
    if (g_wr[0].px) draw_wave(&g_eng.deck[0], y0 + 1, SH);
    if (g_wr[1].px) draw_wave(&g_eng.deck[1], y0 + SH + 3, SH);
}
