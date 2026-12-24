/* MONOPAD_V1: the MACROS screen (SELECT tap opens it over the tab, another closes it)
 * and shared labels for buttons and actions. Designs monolith-dj/ux/v8 v8_29..v8_32,
 * measures MEDIDAS_MACROS_CONTROLS_GAMEPAD.md. Included by monolith_tabs.inc.
 * Button names are the ones printed on the Ally (the engine's B_ names come from
 * a Nintendo-style pad: B_Y is the Ally's X, B_X its Y, B_B its A, B_A its B). */

enum { HT_MPAGE = 130, HT_MCARD, HT_MMAC, HT_CTAB, HT_CBTN, HT_CLAYER, HT_CCAT, HT_CACT, HT_CMORE, HT_CCLEAR, HT_CUNDO,
       HT_CRESTORE, HT_CCOPY, HT_CDEF, HT_CQUIT, HT_CMORESET, HT_CCLOSE };
static struct { int open, page; } g_mac;
int  mono_macros_open(void) { return g_mac.open; }
void mono_macros_toggle(void) { g_mac.open = !g_mac.open; }
int  mono_macros_page(void) { return g_mac.page; }
static const char *MPAGE_NAME[MP_PAGES] = { "JUMP", "LOOP", "HOTCUE", "FX" };

static const char *pad_label(int b) {           /* the Ally's own names */
    static const char *N[B_COUNT] = { "B", "A", "Y", "X", "LB", "RB", "LT", "RT", "SELECT", "START", "LS", "RS", "UP", "DOWN", "LEFT", "RIGHT" };
    return b >= 0 && b < B_COUNT ? N[b] : "";
}
/* a short title and a second line for an action, in English like the rest of the UI */
static void act_label(int a, char *t, int tn, char *sub, int sn) {
    static const struct { const char *k, *t; } L[] = {
        { "PLAY", "PLAY" }, { "CUE", "CUE" }, { "SYNC", "SYNC" }, { "LOOP", "AUTO LOOP" }, { "LOOP_X2", "LOOP DOUBLE" }, { "LOOP_HALF", "LOOP HALF" },
        { "LOOP_BAR", "LOOP NEXT BAR" }, { "KEYLOCK", "KEY LOCK" }, { "HPF", "HIGH PASS" }, { "TEMPO0", "TEMPO 0" }, { "JUMP_FWD", "JUMP +" },
        { "JUMP_BACK", "JUMP -" }, { "PFL", "HEADPHONES" }, { "KILL_HI", "HIGH KILL" }, { "KILL_MID", "MID KILL" }, { "KILL_LOW", "LOW KILL" },
        { "EQ_RESET", "EQ FLAT" }, { "GAIN_UP", "GAIN +" }, { "GAIN_DOWN", "GAIN -" }, { "GAIN_RESET", "GAIN AUTO" }, { "HOT1", "HOT CUE 1" },
        { "HOT2", "HOT CUE 2" }, { "HOT3", "HOT CUE 3" }, { "HOT4", "HOT CUE 4" }, { "HOT_CLEAR", "CLEAR CUES" }, { "STEM_VOC", "MUTE VOCALS" },
        { "STEM_DRM", "MUTE DRUMS" }, { "STEM_BAS", "MUTE BASS" }, { "STEM_INS", "MUTE OTHER" }, { "STEMS_ALL", "ALL STEMS ON" },
        { "HJUMP", "LOOPJUMP" }, { "HROLL", "ROLL" }, { "HHOOK", "HOOK" }, { "HFAST", "FAST JUMP" },
        { "XF_LEFT", "FADE TO L" }, { "XF_RIGHT", "FADE TO R" }, { "XF_A", "CUT TO L" }, { "XF_B", "CUT TO R" }, { "XF_CENTRE", "FADER CENTRE" },
        { "ZOOM_IN", "ZOOM IN" }, { "ZOOM_OUT", "ZOOM OUT" }, { "QUANTIZE", "QUANTIZE" }, { "BROWSER", "SEARCH" }, { "MASTER_UP", "MASTER +" },
        { "MASTER_DOWN", "MASTER -" }, { "MASTER_RESET", "MASTER 0 DB" }, { "AUTOMIX", "AUTOMIX" }, { "SETS", "SETS" }, { "MIXER", "MIXER" },
        { "SYNC_MASTER", "BEAT MASTER" }, { "IMG_PREV", "PREV IMAGE" }, { "IMG_NEXT", "NEXT IMAGE" }, { "IMG_AUTO", "AUTO IMAGES" },
        { "LAYER_PREV", "LAYER UP" }, { "LAYER_NEXT", "LAYER DOWN" }, { "LAYER_EYE", "LAYER EYE" }, { "LAYER_WET_UP", "MORE WET" },
        { "LAYER_WET_DOWN", "LESS WET" },
    };
    if (a <= 0) { snprintf(t, tn, "--"); snprintf(sub, sn, "NOTHING"); return; }
    const char *k = action_key(a); int dk = -1;
    if ((k[0] == 'A' || k[0] == 'B') && k[1] == '_') { dk = k[0] == 'B'; k += 2; }
    const char *tt = NULL;
    for (size_t i = 0; i < sizeof L / sizeof L[0]; i++) if (!strcmp(L[i].k, k)) { tt = L[i].t; break; }
    if (tt) snprintf(t, tn, "%s", tt); else { snprintf(t, tn, "%s", k); for (char *p = t; *p; p++) if (*p == '_') *p = ' '; }
    if (dk >= 0) snprintf(sub, sn, "DECK %c", dk ? 'R' : 'L');
    else if (!strncmp(k, "XF", 2) || !strncmp(k, "MASTER", 6) || !strcmp(k, "SYNC_MASTER") || !strcmp(k, "MIXER")) snprintf(sub, sn, "MIX");
    else if (!strncmp(k, "IMG", 3) || !strncmp(k, "LAYER", 5)) snprintf(sub, sn, "VISUAL");
    else snprintf(sub, sn, "SYSTEM");
}
static void pad_badge(int b, int x, int y, int s, Col bg, Col fg) {   /* a rounded-looking button name */
    const char *n = pad_label(b);
    int w = (int)text_w(F_BOLD, UF(s * .52f), n) + UX(14); if (w < UX(s)) w = UX(s);
    col(bg); fill(x, y, w, UY(s)); text_c(F_BOLD, UF(s * .52f), x + w / 2.f, y + UY(s) / 2.f - UF(s * .52f) * .62f, fg, n);
}

/* ---- the MACROS screen ---- */
static const int MPG_L[MP_PAGES][6] = { { B_Y, B_X, B_L1, B_L2, -1 }, { B_Y, B_X, B_L1, B_L2, B_LEFT, B_RIGHT }, { B_Y, B_X, B_L1, B_L2, -1 }, { B_Y, B_X, B_L1, B_L2, B_L3, -1 } };
static const int MPG_R[MP_PAGES][6] = { { B_B, B_A, B_R1, B_R2, -1 }, { B_B, B_A, B_R1, B_R2, B_DOWN, B_UP }, { B_B, B_A, B_R1, B_R2, -1 }, { B_B, B_A, B_R1, B_R2, B_R3, -1 } };
static void mac_card(int b, int x, int y, int w, int h, int k) {
    int a = monopad_macro_action(g_mac.page, b), held = a && mapping_action_held(a);
    if (held) { col(DJ_PK); fill(x, y, w, h); col(WHITE_); for (int i = 0; i < 2; i++) frame(x + i, y + i, w - 2 * i, h - 2 * i); }
    else dj_panel(x, y, w, h, 236);
    char t[40], sub[40]; act_label(a, t, sizeof t, sub, sizeof sub);
    if (a >= ACT_A_HJUMP && a <= ACT_B_HFAST) {
        char sz[16], to[16]; monopad_hyper_info(k, sz, sizeof sz, to, sizeof to, NULL, NULL);
        int kind = (a - ACT_A_HJUMP) % 4;
        if (kind == 0) snprintf(sub, sizeof sub, "%s BEAT TO %s", sz, to);
        else if (kind == 1) snprintf(sub, sizeof sub, "%s BEAT", sz);
        else if (kind == 2) snprintf(sub, sizeof sub, "REPEATS %s BEAT", sz);
        else snprintf(sub, sizeof sub, "EVERY %s BEAT", sz);
    }
    pad_badge(b, x + UX(12), y + UY(14), 34, held ? BLACK_ : WHITE_, held ? WHITE_ : BLACK_);
    text_fit(F_BOLD, UF(22), x + UX(68), y + UY(18), w - UX(76), held ? BLACK_ : WHITE_, t);
    text_fit(F_BOLD, UF(18), x + UX(12), y + h - UY(36), w - UX(20), held ? BLACK_ : (Col){ 220, 220, 220, 255 }, sub);
    dj_hit(x, y, w, h, HT_MCARD, a, b, 0);
}
static void mac_deck(int k) {
    int X = UX(k ? 644 : 24), W = UX(612);
    const Deck *d = &g_eng.deck[k];
    dj_panel(X, UY(84), W, UY(42), 236);
    col(k ? DJ_R : DJ_L); fill(X, UY(84), UX(42), UY(42));
    text_c(F_BOLD, UF(24), X + UX(21), UY(93), WHITE_, k ? "R" : "L");
    char ti[200]; mono_upper(ti, sizeof ti, d->track ? (d->track->title[0] ? d->track->title : "UNTITLED") : "NO TRACK");
    text_fit(F_BOLD, UF(21), X + UX(56), UY(94), UX(380), WHITE_, ti);
    int h = monopad_hyper_held(k); char t[40] = "NO MACRO", sub[40];
    if (h) act_label(h, t, sizeof t, sub, sizeof sub);
    text_r(F_BOLD, UF(19), X + W - UX(14), UY(95), h ? DJ_PK : (Col){ 200, 200, 200, 255 }, t);
    const int *bl = k ? MPG_R[g_mac.page] : MPG_L[g_mac.page];
    int n = 0; while (n < 6 && bl[n] >= 0) n++;
    if (g_mac.page == 0) {                                  /* JUMP: 2 x 2, then the stick panel */
        int cw = (436 - 6) / 2;
        for (int i = 0; i < 4; i++) mac_card(bl[i], X + UX((i % 2) * (cw + 6)), UY(130 + (i / 2) * 107), UX(cw), UY(103), k);
        int px = X + UX(442), pw = UX(170), py = UY(130), ph = UY(210);
        if (h || !k) {
            dj_panel(px, py, pw, ph, 240); if (h) { col(DJ_PK); for (int i = 0; i < 2; i++) frame(px + i, py + i, pw - 2 * i, ph - 2 * i); }
            text(F_BOLD, UF(19), px + UX(12), py + UY(12), WHITE_, "LEFT STICK");
            char sz[16], to[16]; float s01, t01; monopad_hyper_info(k, sz, sizeof sz, to, sizeof to, &s01, &t01);
            text(F_BOLD, UF(17), px + UX(12), py + UY(52), WHITE_, "< > SIZE"); text_r(F_BOLD, UF(17), px + pw - UX(12), py + UY(52), DJ_PK, sz);
            cola(WHITE_, 60); fill(px + UX(12), py + UY(84), pw - UX(24), UY(4)); col(DJ_PK); fill(px + UX(12) + (int)(s01 * (pw - UX(34))), py + UY(76), UX(10), UY(20));
            text(F_BOLD, UF(17), px + UX(12), py + UY(106), WHITE_, "^ v TO"); text_r(F_BOLD, UF(17), px + pw - UX(12), py + UY(106), DJ_PK, to);
            cola(WHITE_, 60); fill(px + UX(12), py + UY(138), pw - UX(24), UY(4)); col(DJ_PK); fill(px + UX(12) + (int)(t01 * (pw - UX(34))), py + UY(130), UX(10), UY(20));
            text(F_SEMI, UF(15), px + UX(12), py + UY(170), (Col){ 200, 200, 200, 255 }, "RELEASE: CLEAN");
        } else {
            dj_panel(px, py, pw, ph, 200);
            text_c(F_SEMI, UF(16), px + pw / 2.f, py + UY(70), (Col){ 200, 200, 200, 255 }, "HOLD A MACRO");
            text_c(F_SEMI, UF(16), px + pw / 2.f, py + UY(94), (Col){ 200, 200, 200, 255 }, "TO CHANGE IT WITH");
            text_c(F_SEMI, UF(16), px + pw / 2.f, py + UY(118), (Col){ 200, 200, 200, 255 }, "THE LEFT STICK");
        }
        return;
    }
    int top = (n + 1) / 2, bot = n - top;
    for (int r = 0; r < 2; r++) {
        int cnt = r ? bot : top, cw = (612 - 6 * (cnt - 1)) / (cnt ? cnt : 1);
        for (int i = 0; i < cnt; i++) mac_card(bl[r ? top + i : i], X + UX(i * (cw + 6)), UY(130 + r * 107), UX(cw), UY(103), k);
    }
}
static void draw_macros(void) {
    mac_deck(0); mac_deck(1);
    static const char *MN[8] = { "THICK", "BRIGHT", "CLOUD", "PITCH", "FILTER", "ECHO", "AIR", "DECAY" };
    for (int i = 0; i < 8; i++) {
        int x = UX(24 + i * 154.6f), y = UY(348), w = UX(150), h = UY(220);
        float v = sampler_macro_get(i);
        dj_panel(x, y, w, h, 236);
        char nm[24], vb[8]; snprintf(nm, sizeof nm, "%d %s", i + 1, MN[i]); snprintf(vb, sizeof vb, "%d", (int)lroundf(v * 100));
        text(F_BOLD, UF(19), x + UX(10), y + UY(10), WHITE_, nm); text_r(F_BOLD, UF(19), x + w - UX(10), y + UY(10), DJ_PK, vb);
        int t0 = y + UY(44), t1 = y + h - UY(14), cx = x + w / 2, hy = t1 - (int)((t1 - t0) * v);
        cola(WHITE_, 50); fill(cx - UX(3), t0, UX(5), t1 - t0);
        col(DJ_PK); fill(cx - UX(3), hy, UX(5), t1 - hy); fill(x + UX(30), hy - UY(10), w - UX(60), UY(20));
        dj_hit(x, y, w, h, HT_MMAC, i, t0, t1 - t0);
    }
    dj_strip(0, UY(576), UY(72)); dj_strip(1, UY(648), UY(72));
}
static void macros_topbar(void) {
    dj_panel(UX(24), UY(4), UX(152), UY(72), 236);
    col(WHITE_); fill(UX(24), UY(4), UX(5), UY(72));
    text(F_BOLD, UF(26), UX(40), UY(12), WHITE_, "MACROS");
    text(F_SEMI, UF(14), UX(40), UY(50), (Col){ 200, 200, 200, 255 }, "SELECT CLOSES");
    static const int PX[MP_PAGES] = { 182, 250, 318, 408 }, PW[MP_PAGES] = { 68, 68, 90, 66 };
    for (int p = 0; p < MP_PAGES; p++) {
        int on = g_mac.page == p, x = UX(PX[p]), w = UX(PW[p]);
        if (on) { col(WHITE_); fill(x, UY(4), w, UY(72)); } else { cola(BLACK_, 236); fill(x, UY(4), w, UY(72)); }
        text_c(F_BOLD, UF(19), x + w / 2.f, UY(28), on ? BLACK_ : WHITE_, MPAGE_NAME[p]);
        dj_hit(x, UY(4), w, UY(72), HT_MPAGE, p, 0, 0);
    }
}
static int macros_touch_down(DjHit *h, int x, int y) {
    (void)x;
    switch (h->kind) {
    case HT_MPAGE: g_mac.page = h->a; return 1;
    case HT_MCARD: if (!h->a) return 1; mapping_action(h->a, 1); g_djdrag.kind = HT_MCARD; g_djdrag.a = h->a; return 1;
    case HT_MMAC: g_djdrag.kind = HT_MMAC; g_djdrag.a = h->a; g_djdrag.y = h->b; g_djdrag.h = h->c;
        sampler_macro_set(h->a, 1.f - (float)(y - h->b) / (h->c > 1 ? h->c : 1)); return 1;
    }
    return 0;
}
static int macros_touch_move(int x, int y) {
    (void)x;
    if (g_djdrag.kind == HT_MMAC) { sampler_macro_set(g_djdrag.a, 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1)); return 1; }
    return g_djdrag.kind == HT_MCARD;
}
static void macros_touch_up(void) { if (g_djdrag.kind == HT_MCARD) mapping_action(g_djdrag.a, 0); }

