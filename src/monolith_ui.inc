/* MONOLITH_V1: the MONOLITH main screen, included by ui.c (uses its drawing helpers).
 * The visual fills the screen; the stream-style HUD sits on top; the two decks'
 * waveforms are always at the bottom. Every DJ control keeps working. */

static const Col MONO_OR = { 255, 90, 31, 255 }, MONO_MG = { 255, 61, 154, 255 };

static struct { int x, w, y, rh, nx, ok; } g_mono_hit;
static struct { int x, y, w, h; } g_mono_chip, g_mono_swap;
static struct { int x, y, tw, th, gap, cols, n; } g_mono_grid;
static struct { int x[MONO_NLAYER], w[MONO_NLAYER], y, h, sx, sw, sy, sh; } g_mono_lay;   /* LAYERS_V1 */   /* PICK_V1: image trigger grid */

static int g_mono_help;                               /* HELP_V1: the controls screen is up */
static struct { int x, y, w, h; } g_mono_helpchip;
void mono_help_toggle(void) { g_mono_help = !g_mono_help; }

/* TOUCH_V1: finger / mouse on the faders. what: 0 down, 1 move, 2 up */
static void draw_mono_dj(void); static void dj_topbar(void);   /* DJTAB_V1: monolith_dj.inc */
static float g_djs, g_djsy; static int g_ndjhit;
int mono_touch(int x, int y, int what) {
    MonoState *g = &g_mono;
    if (!g_mono_help && mono_dj_touch(x, y, what)) return 1;      /* DJTAB_V1: tabs, clips, console */
    if (!g_mono_help) return what == 0;                              /* STACK_V1: VISUAL is a tab like the others now */
    if (g_mono_help) { if (what == 0) g_mono_help = 0; return 1; }   /* HELP_V1: a tap closes it */
    if (what == 0 && x >= g_mono_helpchip.x && x < g_mono_helpchip.x + g_mono_helpchip.w && y >= g_mono_helpchip.y && y < g_mono_helpchip.y + g_mono_helpchip.h) {
        g_mono_help = 1; return 1;
    }
    int vtop = g_mono_hit.nx, vbot = g_mono_hit.ok;
    if (g->drag == 100) {                           /* LAYERS_V1: dragging the dry / wet slider */
        if (what == 2) { g->drag = -1; return 1; }
        mono_layer_set_wet((float)(x - g_mono_lay.sx) / (g_mono_lay.sw > 0 ? g_mono_lay.sw : 1));
        return 1;
    }
    if (what == 0 && y >= g_mono_lay.y && y < g_mono_lay.y + g_mono_lay.h) {
        for (int i = 0; i < MONO_NLAYER; i++) if (x >= g_mono_lay.x[i] && x < g_mono_lay.x[i] + g_mono_lay.w[i]) { mono_layer_tap(i); return 1; }
    }
    if (what == 0 && g_mono_lay.sw && mono_layer_sel() >= 0 && y >= g_mono_lay.sy && y < g_mono_lay.sy + g_mono_lay.sh
        && x >= g_mono_lay.sx - 20 && x < g_mono_lay.sx + g_mono_lay.sw + 20) {
        g->drag = 100; mono_layer_set_wet((float)(x - g_mono_lay.sx) / g_mono_lay.sw); return 1;
    }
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
    if (g_mono_grid.n && x >= g_mono_grid.x && y >= g_mono_grid.y) {   /* PICK_V1: tap a thumbnail */
        int c = (x - g_mono_grid.x) / (g_mono_grid.tw + g_mono_grid.gap), r = (y - g_mono_grid.y) / (g_mono_grid.th + g_mono_grid.gap);
        int k = r * g_mono_grid.cols + c;
        if (c < g_mono_grid.cols && k <= g_mono_grid.n + 1) {
            if (k == 0) { mono_auto_toggle(); ui_toast(mono_auto() ? "IMAGES: AUTO (every 4 bars)" : "IMAGES: MANUAL (tap to trigger)"); }
            else if (k == 1) { char pm[160]; mono_paste(pm, sizeof pm); ui_toast("%s", pm); }   /* PASTE_V1 */
            else if (k - 2 == mono_current()) { mono_look_reset(); ui_toast("IMAGE %02d  LOOK RESET", k - 1); }   /* LOOKS_V1 */
            else mono_pick(k - 2);
            return 1;
        }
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
    /* PATHNAME_V1: a track with no tags got its whole file path as title (C:\USERS\...): show only the file name */
    const char *dot = NULL;
    if ((s[0] && s[1] == ':') || s[0] == '/' || s[0] == '\\') {
        const char *b = s; for (const char *q = s; *q; q++) if (*q == '\\' || *q == '/') b = q + 1;
        if (*b) { s = b; dot = strrchr(s, '.'); if (dot && strlen(dot) > 5) dot = NULL; }
    }
    for (; *s && s != dot && i + 1 < n; s++) o[i++] = (*s >= 'a' && *s <= 'z') ? *s - 32 : *s;
    o[i] = 0;
}

static void mono_bar(int x, int y, int w, float v, Col c) {
    cola(WHITE_, 40); fill(x, y, w, 2);
    int f = (int)(w * (v < 0 ? 0 : v > 1 ? 1 : v));
    col(c); fill(x, y, f, 2); fill(x + f - 1, y - 4, 2, 10);
}

/* HELP_V1: the controls, like a game's controls screen: pad on the left, keyboard on the right */
static void draw_mono_help(int big) {
    const int f1 = big ? 16 : 12, f2 = big ? 22 : 16, f3 = big ? 40 : 28, lh = f2 + (big ? 14 : 10);
    cola(BLACK_, 215); fill(0, 0, SCREEN_W, SCREEN_H);
    int x0 = (int)(SCREEN_W * 0.06f), y = (int)(SCREEN_H * 0.07f);
    col(WHITE_); fill(x0 - 18, y, 5, f3 + 20);
    text(F_SEMI, f1, x0, y, (Col){ 170, 170, 170, 255 }, "MONOLITH  //  CONTROLS");
    text(F_BOLD, f3, x0, y + f1 + 6, WHITE_, "GAMEPAD  +  KEYBOARD");
    text_r(F_SEMI, f1, SCREEN_W - x0, y + 6, (Col){ 150, 150, 150, 255 }, "TAP ANYWHERE / F1 TO CLOSE");
    y += f3 + f1 + (big ? 50 : 34);
    static const char *ROWS[][3] = {
        { "DECKS", "", "" },
        { "TOP FACE BUTTON",     "S",          "PLAY A" },
        { "LEFT FACE BUTTON",    "A",          "CUE A" },
        { "RIGHT FACE BUTTON",   "L",          "PLAY B" },
        { "BOTTOM FACE BUTTON",  "K",          "CUE B" },
        { "L1  /  R1",           "Q  /  O",    "SYNC A  /  SYNC B" },
        { "L2  /  R2",           "W  /  P",    "LOOP A  /  LOOP B" },
        { "L3  /  R3",           "Z  /  M",    "JUMP A  /  JUMP B" },
        { "D-PAD  LEFT / RIGHT", "ARROWS",     "CROSSFADER" },
        { "D-PAD  UP / DOWN",    "ARROWS",     "WAVE ZOOM" },
        { "STICKS",              "",           "FX ON EACH DECK  (UP / DOWN)" },
        { "MODIFIERS", "", "" },
        { "START  (TAP)",        "ENTER",      "FINDER: TRACKS, SETS, SOULSEEK" },
        { "START  (HOLD) + BUTTON", "",        "HOT CUES / STEMS" },
        { "SELECT  (TAP)",       "LEFT SHIFT", "PAGE: DJ1 DECKS > DJ2 LOOP > DJ3 HOTCUE > DJ4 FX" },
        { "SELECT  (HOLD 0.5 s)","F8",         "MONOLITH VIEW / DECKS VIEW" },
        { "SELECT + STICK",      "",           "TEMPO (LEFT / RIGHT)  -  VOLUME (UP / DOWN)" },
        { "SELECT + L3 / R3",    "",           "TEMPO BACK TO 0" },
        { "START + SELECT",      "F5",         "AUTOMIX ON / OFF" },
        { "SELECT + START  2 s", "ESC x2",     "QUIT (CONFIRM WITH A)" },
        { "MONOLITH", "", "" },
        { "",                    "F6",         "SETS" },
        { "",                    "F9 / F10",   "CLEAN OUTPUT  /  SWAP SCREENS" },
        { "",                    "CTRL + V",   "PASTE AN IMAGE FROM THE CLIPBOARD" },
        { "",                    "F11",        "FULLSCREEN" },
        { "TOUCH",               "MOUSE",      "FADERS, FX LAYERS, IMAGES: TAP / DRAG" },
        { "",                    "",           "EACH IMAGE KEEPS ITS LOOK (LOCKED FADERS + FX). TAP IT AGAIN = RESET" },
    };
    int n = (int)(sizeof ROWS / sizeof ROWS[0]);
    int c1 = x0, c2 = x0 + (int)(SCREEN_W * 0.27f), c3 = x0 + (int)(SCREEN_W * 0.40f);
    int avail = SCREEN_H - y - (int)(SCREEN_H * 0.05f), need = n * lh;
    int lh2 = need > avail ? avail / n : lh;
    text(F_SEMI, f1, c1, y - f1 - 10, MONO_MG, "GAMEPAD");
    text(F_SEMI, f1, c2, y - f1 - 10, MONO_MG, "KEYBOARD");
    text(F_SEMI, f1, c3, y - f1 - 10, MONO_MG, "DOES");
    for (int i = 0; i < n; i++) {
        int yy = y + i * lh2;
        if (!ROWS[i][1][0] && !ROWS[i][2][0]) {           /* a section title */
            cola(WHITE_, 40); fill(c1, yy + lh2 - 4, SCREEN_W - 2 * x0, 1);
            text(F_BOLD, f1, c1, yy + lh2 - f1 - 8, (Col){ 150, 150, 150, 255 }, ROWS[i][0]);
            continue;
        }
        if (ROWS[i][0][0]) text(F_BOLD, f2, c1, yy, WHITE_, ROWS[i][0]);
        if (ROWS[i][1][0]) { int w = (int)text_w(F_BOLD, f2 - 2, ROWS[i][1]) + 16; cola(WHITE_, 30); fill(c2 - 8, yy - 3, w, f2 + 6); cola(WHITE_, 120); frame(c2 - 8, yy - 3, w, f2 + 6);
                             text(F_BOLD, f2 - 2, c2, yy, WHITE_, ROWS[i][1]); }
        text(F_SEMI, f2, c3, yy, (Col){ 210, 210, 210, 255 }, ROWS[i][2]);
    }
}

static void draw_monolith(void) {
    static double last;
    double now = now_seconds();
    float dt = last > 0 ? (float)(now - last) : 1 / 60.f; if (dt > 0.1f) dt = 0.1f; last = now;
    mono_update(dt, now);
    const int SH = mono_strip_h(), strips = 2 * SH + 4;
    mono_draw(R, 0, 0, SCREEN_W, SCREEN_H);
    if (!g_mono_help) { draw_mono_dj(); return; }   /* DJTAB_V1, STACK_V1: VISUAL too */
    const MonoMods *m = &g_mono.mods;
    const int big = SCREEN_H >= 1000;
    if (g_mono_help) { draw_mono_help(big); return; }   /* HELP_V1: alone, text is drawn in its own pass */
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
    int hx = 24, hy = 20 + (int)(80 * SCREEN_H / 720.f);   /* DJTAB_V1: under the tab bar */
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
    int px = SCREEN_W - 24, py = 20 + (int)(80 * SCREEN_H / 720.f), ph = f3 + 12;
    for (int i = 3; i >= 0; i--) {
        float w = text_w(F_BOLD, f3, PG[i]) + 22;
        px -= (int)w;
        if (i == g_ui.sel_mode) { col(WHITE_); fill(px, py, (int)w, ph); text(F_BOLD, f3, px + 11, py + 6, BLACK_, PG[i]); }
        else { cola(BLACK_, 150); fill(px, py, (int)w, ph); cola(WHITE_, 70); frame(px, py, (int)w, ph); text(F_BOLD, f3, px + 11, py + 6, (Col){ 190, 190, 190, 255 }, PG[i]); }
        px -= 6;
    }
    {   /* HELP_V1: the CONTROLS chip, left of the pages */
        const char *hc = "?  CONTROLS";
        int w = (int)text_w(F_BOLD, f3, hc) + 22, x = px - w;
        g_mono_helpchip.x = x; g_mono_helpchip.y = py - 8; g_mono_helpchip.w = w; g_mono_helpchip.h = ph + 16;
        col(MONO_MG); fill(x, py, w, ph); text(F_BOLD, f3, x + 11, py + 6, BLACK_, hc);
    }
    text_r(F_SEMI, f1, SCREEN_W - 24, py + ph + 8, (Col){ 150, 150, 150, 255 }, "SELECT > PAGE   START > FINDER   HOLD SELECT > DECKS VIEW   F1 / ? > CONTROLS   HOLD SELECT+START 2 s > QUIT");

    /* ---- FX layers (top right, LAYERS_V1): tap = on / select / off, slider = dry / wet of the selected one ---- */
    {
        int lh = big ? 48 : 36, ly = py + ph + f1 + 22, lx = SCREEN_W - 24, gap = 6;
        g_mono_lay.y = ly; g_mono_lay.h = lh;
        for (int i = MONO_NLAYER - 1; i >= 0; i--) {
            const char *nm = mono_layer_name(i);
            int w = (int)text_w(F_BOLD, f3, nm) + (big ? 34 : 24);
            lx -= w; g_mono_lay.x[i] = lx; g_mono_lay.w[i] = w;
            int on = mono_layer_on(i), sel = mono_layer_sel() == i;
            if (on) { col(MONO_MG); fill(lx, ly, w, lh); } else { cola(BLACK_, 160); fill(lx, ly, w, lh); cola(WHITE_, 80); frame(lx, ly, w, lh); }
            if (sel) { col(WHITE_); frame(lx - 2, ly - 2, w + 4, lh + 4); frame(lx - 3, ly - 3, w + 6, lh + 6); }
            text_c(F_BOLD, f3, lx + w / 2, ly + lh / 2 - f3 * 0.62f, on ? BLACK_ : WHITE_, nm);
            if (on) { int ww = (int)((w - 8) * mono_layer_wet(i)); col(BLACK_); fill(lx + 4, ly + lh - 6, ww, 3); }
            lx -= gap;
        }
        text_r(F_SEMI, f1, lx - 10, ly + lh / 2 - f1 * 0.6f, (Col){ 150, 150, 150, 255 }, "FX LAYERS");
        int s = mono_layer_sel();
        if (s >= 0) {
            int sx = g_mono_lay.x[0] + 70, sw = SCREEN_W - 24 - 70 - sx, sy = ly + lh + 14, sh = big ? 44 : 34;
            g_mono_lay.sx = sx; g_mono_lay.sw = sw; g_mono_lay.sy = sy; g_mono_lay.sh = sh;
            cola(BLACK_, 150); fill(g_mono_lay.x[0], sy, SCREEN_W - 24 - g_mono_lay.x[0], sh);
            text(F_BOLD, f1, g_mono_lay.x[0] + 10, sy + sh / 2 - f1 * 0.6f, (Col){ 160, 160, 160, 255 }, "DRY");
            text_r(F_BOLD, f1, SCREEN_W - 34, sy + sh / 2 - f1 * 0.6f, MONO_MG, "WET");
            float v = mono_layer_wet(s);
            cola(WHITE_, 50); fill(sx, sy + sh / 2 - 2, sw, 4);
            col(MONO_MG); fill(sx, sy + sh / 2 - 2, (int)(sw * v), 4);
            fill(sx + (int)(sw * v) - 5, sy + 6, 10, sh - 12);
            char vb[48]; snprintf(vb, sizeof vb, "%s  %03d", mono_layer_name(s), (int)lroundf(v * 100));
            text_c(F_SEMI, f1 - 2, sx + sw / 2, sy - f1 + 2, (Col){ 200, 200, 200, 255 }, vb);
        } else g_mono_lay.sw = 0;
    }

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

    /* ---- image trigger grid (left, PICK_V1): tap = that image now; first tile = AUTO on / off ---- */
    {
        int n = m->nimg, gx = 24, gy = hy + hh + (big ? 44 : 32), gw = px0 - 8 - 24 - gx;
        int gbot = SCREEN_H - strips - f1 - 40, gap = big ? 8 : 6;
        int cols = 5, tw3 = (gw - (cols - 1) * gap) / cols, th3 = tw3 * 9 / 16;
        int rows = (n + 2 + cols - 1) / cols;
        while (rows * (th3 + gap) + f1 + 10 > gbot - gy && cols < 10) {
            cols++; tw3 = (gw - (cols - 1) * gap) / cols; th3 = tw3 * 9 / 16; rows = (n + 2 + cols - 1) / cols;
        }
        if (n > 0 && tw3 > 24) {
            text(F_SEMI, f1, gx, gy, (Col){ 150, 150, 150, 255 }, "IMAGES   TAP = TRIGGER   TAP AGAIN = RESET LOOK   CTRL+V / PASTE = ADD");
            gy += f1 + 10;
            g_mono_grid.x = gx; g_mono_grid.y = gy; g_mono_grid.tw = tw3; g_mono_grid.th = th3; g_mono_grid.gap = gap; g_mono_grid.cols = cols; g_mono_grid.n = n;
            int cur = mono_current();
            for (int k = 0; k <= n + 1; k++) {
                int x = gx + (k % cols) * (tw3 + gap), y = gy + (k / cols) * (th3 + gap);
                if (k == 0) {
                    int on = mono_auto();
                    if (on) col(WHITE_); else cola(BLACK_, 170);
                    fill(x, y, tw3, th3); cola(WHITE_, 120); frame(x, y, tw3, th3);
                    text_c(F_BOLD, f3, x + tw3 / 2, y + th3 / 2 - f3, on ? BLACK_ : WHITE_, "AUTO");
                    text_c(F_SEMI, f1 - 2, x + tw3 / 2, y + th3 / 2 + 2, on ? BLACK_ : (Col){ 160, 160, 160, 255 }, on ? "4 BARS" : "OFF");
                    continue;
                }
                if (k == 1) {                                   /* PASTE_V1 */
                    cola(BLACK_, 170); fill(x, y, tw3, th3); cola(WHITE_, 120); frame(x, y, tw3, th3);
                    text_c(F_BOLD, f3, x + tw3 / 2, y + th3 / 2 - f3, WHITE_, "PASTE");
                    text_c(F_SEMI, f1 - 2, x + tw3 / 2, y + th3 / 2 + 2, (Col){ 160, 160, 160, 255 }, "CLIPBOARD");
                    continue;
                }
                mono_thumb(R, k - 2, x, y, tw3, th3);
                if (k - 2 == cur) { col(MONO_OR); frame(x - 2, y - 2, tw3 + 4, th3 + 4); frame(x - 3, y - 3, tw3 + 6, th3 + 6); }
                else { cola(BLACK_, 90); fill(x, y, tw3, th3); }
                char nb[12]; snprintf(nb, sizeof nb, "%02d", k - 1);
                text(F_BOLD, f1 - 2, x + 5, y + 4, WHITE_, nb);
                if (mono_look_saved(k - 2)) { col(MONO_MG); fill(x + tw3 - 14, y + 4, 10, 10); }   /* LOOKS_V1: has its own look */
            }
        } else g_mono_grid.n = 0;
    }

    /* ---- image counter, kick (bottom left, over the strips) ---- */
    char ic[160];
    snprintf(ic, sizeof ic, "%s   IMG %02d/%02d   KICK", mono_one_screen() ? "CLEAN FEED" : mono_clean_open() ? "CLEAN ON" : "CLEAN OFF", m->img, m->nimg);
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
    g_djs = SCREEN_W / 1280.f; g_djsy = SCREEN_H / 720.f; g_ndjhit = 0; dj_topbar();   /* DJTAB_V1 */
}
