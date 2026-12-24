/* MONOPAD_V1: CONTROLS (SETTINGS in SEARCH opens it). One button map per tab, plus the
 * SELECT MACROS pages. Press a button on the Ally (or tap its box) to pick it, then tap
 * what it does. Designs monolith-dj/ux/v8 v8_33, v8_34, v8_36, v8_37. Included by
 * monolith_tabs.inc after monolith_macros.inc. */

static struct { int tab, layer, btn, cat, pg, undo_btn, undo_act, undo_ok; Uint32 quit_ms, copy_ms; } g_ctl = { 0, 0, -1 };
int  mono_controls_open(void) { return g_ctl_open; }
static void mono_controls_show(void) { g_ctl_open = 1; g_ctl.btn = -1; g_ctl.tab = 0; g_ctl.layer = 0; }
static int ctl_map_tab(void) { return g_ctl.tab < MP_TABS ? g_ctl.tab : -1; }        /* -1 = SELECT MACROS */
static int ctl_get(int b) { return ctl_map_tab() < 0 ? monopad_macro_action(g_ctl.layer, b) : monopad_action(g_ctl.tab, g_ctl.layer, b); }
static int ctl_default(int b) { return ctl_map_tab() < 0 ? monopad_default(-1, g_ctl.layer, b) : monopad_default(g_ctl.tab, g_ctl.layer, b); }
void mono_controls_button(int b) {
    if (b == B_START || b == B_SELECT) { ui_toast("%s IS FIXED: %s", pad_label(b), b == B_START ? "NEXT TAB" : "MACROS"); return; }
    g_ctl.btn = b; g_ctl.pg = 0;
    int a = ctl_get(b), d = action_deck(a);
    g_ctl.cat = a >= ACT_A_HJUMP && a <= ACT_B_HFAST ? 3 : d == 0 ? 0 : d == 1 ? 1 : (a >= ACT_XF_LEFT && a <= ACT_MASTER_RESET) || a == ACT_SYNC_MASTER ? 2 : 4;
}

static const int CAT_L[] = { ACT_A_PLAY, ACT_A_CUE, ACT_A_SYNC, ACT_A_LOOP, ACT_A_LOOP_BAR, ACT_A_LOOP_HALF, ACT_A_LOOP_X2, ACT_A_JUMP_FWD, ACT_A_JUMP_BACK,
    ACT_A_KEYLOCK, ACT_A_HPF, ACT_A_TEMPO0, ACT_A_HOT1, ACT_A_HOT2, ACT_A_HOT3, ACT_A_HOT4, ACT_A_HOT_CLEAR, ACT_A_KILL_LOW, ACT_A_KILL_MID, ACT_A_KILL_HI,
    ACT_A_EQ_RESET, ACT_A_PFL, ACT_A_GAIN_UP, ACT_A_GAIN_DOWN, ACT_A_STEM_VOC, ACT_A_STEM_DRM, ACT_A_STEM_BAS, ACT_A_STEM_INS, ACT_A_STEMS_ALL, 0 };
static const int CAT_R[] = { ACT_B_PLAY, ACT_B_CUE, ACT_B_SYNC, ACT_B_LOOP, ACT_B_LOOP_BAR, ACT_B_LOOP_HALF, ACT_B_LOOP_X2, ACT_B_JUMP_FWD, ACT_B_JUMP_BACK,
    ACT_B_KEYLOCK, ACT_B_HPF, ACT_B_TEMPO0, ACT_B_HOT1, ACT_B_HOT2, ACT_B_HOT3, ACT_B_HOT4, ACT_B_HOT_CLEAR, ACT_B_KILL_LOW, ACT_B_KILL_MID, ACT_B_KILL_HI,
    ACT_B_EQ_RESET, ACT_B_PFL, ACT_B_GAIN_UP, ACT_B_GAIN_DOWN, ACT_B_STEM_VOC, ACT_B_STEM_DRM, ACT_B_STEM_BAS, ACT_B_STEM_INS, ACT_B_STEMS_ALL, 0 };
static const int CAT_M[] = { ACT_XF_LEFT, ACT_XF_RIGHT, ACT_XF_A, ACT_XF_B, ACT_XF_CENTRE, ACT_MASTER_UP, ACT_MASTER_DOWN, ACT_MASTER_RESET, ACT_SYNC_MASTER,
    ACT_QUANTIZE, ACT_ZOOM_IN, ACT_ZOOM_OUT, 0 };
static const int CAT_J[] = { ACT_A_HJUMP, ACT_A_HROLL, ACT_A_HHOOK, ACT_A_HFAST, ACT_B_HJUMP, ACT_B_HROLL, ACT_B_HHOOK, ACT_B_HFAST, 0 };
static const int CAT_S[] = { ACT_AUTOMIX, ACT_IMG_PREV, ACT_IMG_NEXT, ACT_IMG_AUTO, ACT_LAYER_PREV, ACT_LAYER_NEXT, ACT_LAYER_EYE, ACT_LAYER_WET_UP, ACT_LAYER_WET_DOWN, 0 };
static const int *CATS[5] = { CAT_L, CAT_R, CAT_M, CAT_J, CAT_S };
static const char *CAT_NAME[5] = { "DECK L", "DECK R", "MIX", "MACROS", "SYSTEM" };
static int cat_n(int c) { int n = 0; while (CATS[c][n]) n++; return n; }

static Col act_col(int a) { int d = action_deck(a); return d == 0 ? DJ_L : d == 1 ? DJ_R : (Col){ 150, 146, 156, 255 }; }
/* one button box at the side: badge, what it does, deck colour bar */
static void ctl_cell(int b, int x, int y, int w, int h) {
    int fixed = b == B_START || b == B_SELECT || b < 0, sel = b >= 0 && g_ctl.btn == b;
    char t[40], sub[40];
    if (b == -1 || b == -2) { snprintf(t, sizeof t, "FX"); snprintf(sub, sizeof sub, "DECK %c, FIXED", b == -1 ? 'L' : 'R'); }
    else if (b == -3 || b == -4) { snprintf(t, sizeof t, "SET A KEY"); snprintf(sub, sizeof sub, "IN ARMOURY"); }
    else if (b == B_START) { snprintf(t, sizeof t, "NEXT TAB"); snprintf(sub, sizeof sub, "FIXED"); }
    else if (b == B_SELECT) { snprintf(t, sizeof t, "MACROS"); snprintf(sub, sizeof sub, "FIXED"); }
    else act_label(ctl_get(b), t, sizeof t, sub, sizeof sub);
    if (sel) { col(DJ_PK); fill(x, y, w, h); col(WHITE_); for (int i = 0; i < 2; i++) frame(x + i, y + i, w - 2 * i, h - 2 * i); }
    else { dj_panel(x, y, w, h, fixed ? 200 : 236); if (fixed) { cola(WHITE_, 50); frame(x, y, w, h); } }
    const char *bn = b == -1 ? "L" : b == -2 ? "R" : b == -3 ? "M1" : b == -4 ? "M2" : pad_label(b);
    int bw = (int)text_w(F_BOLD, UF(17), bn) + UX(14); if (bw < UX(34)) bw = UX(34);
    col(sel ? BLACK_ : WHITE_); fill(x + UX(10), y + UY(12), bw, UY(34));
    text_c(F_BOLD, UF(17), x + UX(10) + bw / 2.f, y + UY(29) - UF(17) * .62f, sel ? WHITE_ : BLACK_, bn);
    text_fit(F_BOLD, UF(19), x + UX(16) + bw, y + UY(12), w - bw - UX(22), sel ? BLACK_ : fixed ? (Col){ 200, 200, 200, 255 } : WHITE_, t);
    text_fit(F_SEMI, UF(14), x + UX(16) + bw, y + UY(36), w - bw - UX(22), sel ? BLACK_ : (Col){ 190, 190, 190, 255 }, sub);
    if (!fixed && b >= 0) { col(act_col(ctl_get(b))); fill(x, y + h - UY(4), w, UY(4)); }
    if (!fixed && b >= 0 && ctl_map_tab() > 0 && monopad_differs(g_ctl.tab, g_ctl.layer, b)) { col(DJ_PK); fill(x + w - UX(14), y + UY(6), UX(8), UY(8)); }
    if (!fixed && b >= 0) dj_hit(x, y, w, h, HT_CBTN, b, 0, 0);
}
static void ctl_ally(int x, int y, int w, int h) {          /* a simple drawing of the Ally */
    dj_panel(x, y, w, h, 220);
    int bx = x + UX(30), by = y + UY(40), bw = w - UX(60), bh = h - UY(70);
    col(WHITE_); for (int i = 0; i < 3; i++) frame(bx + i, by + i, bw - 2 * i, bh - 2 * i);
    cola(WHITE_, 30); fill(bx + bw / 4, by + UY(20), bw / 2, bh - UY(40));
    text_c(F_SEMI, UF(15), bx + bw / 2.f, by + bh / 2.f - UF(15) * .6f, (Col){ 210, 210, 210, 255 }, "SCREEN");
    col(DJ_L); fill(bx + UX(30), by + UY(30), UX(50), UY(50));                 /* left stick */
    col(WHITE_); fill(bx + UX(46), by + bh - UY(100), UX(18), UY(54)); fill(bx + UX(28), by + bh - UY(82), UX(54), UY(18));   /* d-pad */
    col(DJ_R); fill(bx + bw - UX(80), by + bh - UY(84), UX(50), UY(50));       /* right stick */
    static const struct { int b, dx, dy; } FB[4] = { { B_X, 0, -1 }, { B_Y, -1, 0 }, { B_A, 1, 0 }, { B_B, 0, 1 } };
    for (int i = 0; i < 4; i++) {
        int cx = bx + bw - UX(56) + FB[i].dx * UX(24), cy = by + UY(56) + FB[i].dy * UY(24);
        col(action_deck(ctl_get(FB[i].b)) == 1 ? DJ_R : DJ_L); fill(cx - UX(11), cy - UY(11), UX(22), UY(22));
        text_c(F_BOLD, UF(13), cx, cy - UF(13) * .62f, WHITE_, pad_label(FB[i].b));
    }
    col(DJ_L); fill(bx + UX(20), by - UY(24), UX(60), UY(20)); fill(bx + UX(84), by - UY(18), UX(60), UY(14));
    col(DJ_R); fill(bx + bw - UX(80), by - UY(24), UX(60), UY(20)); fill(bx + bw - UX(144), by - UY(18), UX(60), UY(14));
    text_c(F_BOLD, UF(12), bx + UX(50), by - UY(22), WHITE_, "LT"); text_c(F_BOLD, UF(12), bx + UX(114), by - UY(18), WHITE_, "LB");
    text_c(F_BOLD, UF(12), bx + bw - UX(50), by - UY(22), WHITE_, "RT"); text_c(F_BOLD, UF(12), bx + bw - UX(114), by - UY(18), WHITE_, "RB");
    text_c(F_BOLD, UF(15), x + w / 2.f, y + h - UY(26), (Col){ 210, 210, 210, 255 }, "BLUE DECK L    ORANGE DECK R    GRAY MIX");
}
static void draw_controls(void) {
    /* row: which map */
    dj_panel(UX(24), UY(84), UX(105), UY(52), 236);
    text(F_BOLD, UF(17), UX(34), UY(100), WHITE_, "BUTTONS IN");
    for (int t = 0; t <= MP_TABS; t++) {
        int on = g_ctl.tab == t, x = t < MP_TABS ? UX(133 + t * 151) : UX(1039), w = UX(t < MP_TABS ? 146 : 217);
        if (on) { col(t < MP_TABS ? WHITE_ : DJ_PK); fill(x, UY(84), w, UY(52)); } else { cola(BLACK_, 236); fill(x, UY(84), w, UY(52)); }
        if (t == MP_TABS && !on) { col(DJ_PK); frame(x, UY(84), w, UY(52)); }
        text_c(F_BOLD, UF(20), x + w / 2.f, UY(110) - UF(20) * .62f, on ? BLACK_ : t == MP_TABS ? DJ_PK : WHITE_, t < MP_TABS ? TAB_NAME[t] : "SELECT MACROS");
        dj_hit(x, UY(84), w, UY(52), HT_CTAB, t, 0, 0);
    }
    /* the button boxes */
    static const int LB[5][2] = { { B_L2, B_L1 }, { B_UP, B_DOWN }, { B_LEFT, B_RIGHT }, { -1, B_L3 }, { B_SELECT, -3 } };
    static const int RB[5][2] = { { B_R1, B_R2 }, { B_Y, B_X }, { B_B, B_A }, { B_R3, -2 }, { -4, B_START } };
    for (int r = 0; r < 5; r++) for (int c = 0; c < 2; c++) {
        int y = UY(r < 4 ? 144 + 86 * r : 488), h = UY(r < 4 ? 82 : 80);
        ctl_cell(LB[r][c], UX(24 + c * 151), y, UX(147), h);
        ctl_cell(RB[r][c], UX(958 + c * 151), y, UX(147), h);
    }
    int X = UX(332), W = UX(616);
    char where[64]; snprintf(where, sizeof where, "IN %s, %s", ctl_map_tab() < 0 ? "SELECT MACROS" : TAB_NAME[g_ctl.tab],
                             ctl_map_tab() < 0 ? MPAGE_NAME[g_ctl.layer & 3] : g_ctl.layer == LAYER_START ? "HOLD START" : g_ctl.layer == LAYER_SELECT ? "HOLD SELECT" : "NORMAL");
    if (g_ctl.btn < 0) {
        dj_panel(X, UY(144), W, UY(62), 240); col(DJ_PK); frame(X, UY(144), W, UY(62)); frame(X + 1, UY(144) + 1, W - 2, UY(62) - 2);
        text_c(F_BOLD, UF(21), X + W / 2.f, UY(156), WHITE_, "PRESS A BUTTON ON YOUR ALLY  OR TAP IT HERE");
        text_c(F_SEMI, UF(14), X + W / 2.f, UY(184), (Col){ 200, 200, 200, 255 }, where);
        ctl_ally(X, UY(212), W, UY(294));
        int n = 5, bw = (616 - 4 * 4) / n;
        for (int i = 0; i < n; i++) {
            int x = X + UX(i * (bw + 4));
            if (ctl_map_tab() < 0 && i < 4) { dj_btn(x, UY(512), UX(bw), UY(56), g_ctl.layer == i, WHITE_, MPAGE_NAME[i], UF(19), HT_CLAYER, i, 0); continue; }
            if (i < 3) { static const int LY[3] = { LAYER_PLAIN, LAYER_START, LAYER_SELECT }; static const char *LN[3] = { "NORMAL", "HOLD START", "HOLD SELECT" };
                         dj_btn(x, UY(512), UX(bw), UY(56), g_ctl.layer == LY[i], WHITE_, LN[i], UF(17), HT_CLAYER, LY[i], 0); continue; }
            if (i == 3) { int armed = g_ctl.copy_ms && SDL_GetTicks() - g_ctl.copy_ms < 2500;
                          dj_btn(x, UY(512), UX(bw), UY(56), armed, DJ_PK, armed ? "TAP AGAIN" : "COPY TO ALL", UF(17), HT_CCOPY, 0, 0); continue; }
            dj_btn(x, UY(512), UX(bw), UY(56), 0, WHITE_, "DEFAULTS", UF(17), HT_CDEF, 0, 0);
        }
        return;
    }
    /* a button is picked: what it does */
    int b = g_ctl.btn, cur = ctl_get(b);
    char t[40], sub[40]; act_label(cur, t, sizeof t, sub, sizeof sub);
    dj_panel(X, UY(144), W, UY(62), 240); col(DJ_PK); frame(X, UY(144), W, UY(62)); frame(X + 1, UY(144) + 1, W - 2, UY(62) - 2);
    pad_badge(b, X + UX(12), UY(156), 38, WHITE_, BLACK_);
    char tt[64]; snprintf(tt, sizeof tt, "%s%s%s", t, action_deck(cur) == 0 ? " L" : action_deck(cur) == 1 ? " R" : "", "");
    text_fit(F_BOLD, UF(25), X + UX(80), UY(148), UX(300), WHITE_, tt);
    text(F_SEMI, UF(14), X + UX(80), UY(182), (Col){ 210, 210, 210, 255 }, where);
    text_r(F_SEMI, UF(14), X + W - UX(12), UY(156), (Col){ 210, 210, 210, 255 }, "PRESS ANY BUTTON");
    text_r(F_SEMI, UF(14), X + W - UX(12), UY(176), (Col){ 210, 210, 210, 255 }, "TO CHOOSE IT");
    dj_hit(X, UY(144), W, UY(62), HT_CCLOSE, 0, 0, 0);
    int cw = (616 - 16) / 5;
    for (int c = 0; c < 5; c++) dj_btn(X + UX(c * (cw + 4)), UY(212), UX(cw), UY(48), g_ctl.cat == c, WHITE_, CAT_NAME[c], UF(17), HT_CCAT, c, 0);
    int n = cat_n(g_ctl.cat), per = n > 12 ? 11 : 12, pages = (n + per - 1) / per; if (g_ctl.pg >= pages) g_ctl.pg = 0;
    for (int i = 0; i < 12; i++) {
        int x = X + UX((i % 3) * 206.4f), y = UY(266 + (i / 3) * 61), w = UX(202), h = UY(57);
        if (i == 11 && n > 12) { dj_btn(x, y, w, h, 0, WHITE_, "MORE  v", UF(18), HT_CMORE, 0, 0); continue; }
        int k = g_ctl.pg * per + i; if (k >= n) break;
        int a = CATS[g_ctl.cat][k], on = a == cur;
        act_label(a, t, sizeof t, sub, sizeof sub);
        if (on) { col(DJ_PK); fill(x, y, w, h); col(WHITE_); frame(x, y, w, h); } else dj_panel(x, y, w, h, 236);
        text_fit(F_BOLD, UF(18), x + UX(12), y + h / 2.f - UF(18) * .62f, w - UX(60), on ? BLACK_ : WHITE_, t);
        int hb = -1; for (int bb = 0; bb < B_COUNT && hb < 0; bb++) if (bb != b && ctl_get(bb) == a) hb = bb;
        if (on) hb = b;
        if (hb >= 0) { const char *bn = pad_label(hb); int bw = (int)text_w(F_BOLD, UF(13), bn) + UX(10); if (bw < UX(26)) bw = UX(26);
                       col(on ? BLACK_ : WHITE_); fill(x + w - bw - UX(8), y + UY(15), bw, UY(26)); text_c(F_BOLD, UF(13), x + w - bw / 2.f - UX(8), y + UY(28) - UF(13) * .62f, on ? WHITE_ : BLACK_, bn); }
        dj_hit(x, y, w, h, HT_CACT, a, 0, 0);
    }
    dj_btn(X, UY(512), UX(150), UY(56), 0, WHITE_, "CLEAR", UF(18), HT_CCLEAR, 0, 0);
    dj_btn(X + UX(154), UY(512), UX(150), UY(56), 0, WHITE_, g_ctl.undo_ok ? "UNDO" : "UNDO", UF(18), HT_CUNDO, 0, 0);
    dj_btn(X + UX(308), UY(512), W - UX(308), UY(56), 0, WHITE_, "RESTORE DEFAULT", UF(18), HT_CRESTORE, 0, 0);
}
static void controls_topbar(void) {
    dj_panel(UX(24), UY(4), UX(152), UY(72), 236);
    col(WHITE_); fill(UX(24), UY(4), UX(5), UY(72));
    text(F_BOLD, UF(26), UX(40), UY(12), WHITE_, g_ctl_open == 2 ? "AUDIO" : "CONTROLS");
    text(F_SEMI, UF(14), UX(40), UY(50), (Col){ 200, 200, 200, 255 }, "SETTINGS");
    int armed = g_ctl.quit_ms && SDL_GetTicks() - g_ctl.quit_ms < 3000;
    dj_btn(UX(182), UY(4), UX(72), UY(72), armed, DJ_PK, armed ? "SURE?" : "QUIT", UF(armed ? 17 : 21), HT_CQUIT, 0, 0);
    dj_btn(UX(260), UY(4), UX(66), UY(72), g_ctl_open == 1, WHITE_, "ALLY", UF(21), HT_CALLY, 0, 0);    /* AUDIOSET_V1 */
    dj_btn(UX(332), UY(4), UX(66), UY(72), g_ctl_open == 2, WHITE_, "AUDIO", UF(21), HT_CAUDIO, 0, 0);
    dj_btn(UX(404), UY(4), UX(66), UY(72), 0, WHITE_, "MORE", UF(21), HT_CMORESET, 0, 0);
}
static void ctl_set(int a) {
    int b = g_ctl.btn; if (b < 0) return;
    g_ctl.undo_btn = b; g_ctl.undo_act = ctl_get(b); g_ctl.undo_ok = 1;
    monopad_set(ctl_map_tab() < 0 ? -1 : g_ctl.tab, g_ctl.layer, b, a); monopad_save();
}
static int controls_touch_down(DjHit *h, int x, int y) {
    (void)x; (void)y;
    switch (h->kind) {
    case HT_CTAB: g_ctl.tab = h->a; g_ctl.layer = 0; g_ctl.btn = -1; return 1;
    case HT_CBTN: mono_controls_button(h->a); return 1;
    case HT_CLAYER: g_ctl.layer = h->a; g_ctl.btn = -1; return 1;
    case HT_CCAT: g_ctl.cat = h->a; g_ctl.pg = 0; return 1;
    case HT_CMORE: g_ctl.pg++; return 1;
    case HT_CACT: ctl_set(h->a); { char t[40], s[40]; act_label(h->a, t, sizeof t, s, sizeof s); ui_toast("%s = %s %s", pad_label(g_ctl.btn), t, action_deck(h->a) >= 0 ? s : ""); } return 1;
    case HT_CCLEAR: ctl_set(0); return 1;
    case HT_CUNDO: if (g_ctl.undo_ok) { g_ctl.btn = g_ctl.undo_btn; int a = g_ctl.undo_act; ctl_set(a); g_ctl.undo_ok = 0; } return 1;
    case HT_CRESTORE: ctl_set(ctl_default(g_ctl.btn)); return 1;
    case HT_CCLOSE: g_ctl.btn = -1; return 1;
    case HT_CCOPY:
        if (g_ctl.copy_ms && SDL_GetTicks() - g_ctl.copy_ms < 2500) { if (ctl_map_tab() >= 0) { monopad_copy_to_all(g_ctl.tab); monopad_save(); ui_toast("%s BUTTONS COPIED TO EVERY TAB", TAB_NAME[g_ctl.tab]); } g_ctl.copy_ms = 0; }
        else g_ctl.copy_ms = SDL_GetTicks();
        return 1;
    case HT_CDEF: monopad_tab_defaults(ctl_map_tab()); monopad_save(); ui_toast("%s BUTTONS BACK TO DEFAULT", ctl_map_tab() < 0 ? "SELECT MACROS" : TAB_NAME[g_ctl.tab]); return 1;
    case HT_CQUIT:
        if (g_ctl.quit_ms && SDL_GetTicks() - g_ctl.quit_ms < 3000) mono_quit();
        else g_ctl.quit_ms = SDL_GetTicks();
        return 1;
    case HT_CMORESET: g_ctl_open = 0; mono_open_settings(); return 1;
    }
    return 0;
}
