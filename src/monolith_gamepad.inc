/* MONOPAD_V1: gamepad mode (START + SELECT 5 s): use everything with the pad alone.
 * SELMODE_V1 (Monton 12-26, on a call): MONOLITH always starts in this mode ("modo seleccion");
 * START + SELECT held 3 s switches to HOTKEYS (the button map fires directly) and back.
 * The focus moves over the touch targets of the screen: d-pad = nearest target that way,
 * A = choose (a fader: A enters, d-pad moves it, A leaves, B puts it back), B = up a level,
 * LB / RB = tabs. X, Y, LT, RT and the sticks keep their map. */
static struct { int on, has, kind, a, b, edit; float fx, fy, orig; Uint32 card_ms, ms; float tfx[NTABS], tfy[NTABS]; int thas[NTABS]; } g_gp = { .on = 1 };   /* SELMODE_V1: selection mode from the start */
int  mono_gamepad_on(void) { return g_gp.on; }
void mono_gamepad_toggle(void) {
    g_gp.on = !g_gp.on; g_gp.edit = 0;
    if (g_gp.on) g_gp.card_ms = SDL_GetTicks(); else g_gp.card_ms = 0;
    ui_toast(g_gp.on ? "SELECTION MODE: D-PAD MOVES, A CHOOSES  (START + SELECT 3 s: HOTKEYS)" : "HOTKEYS MODE: BUTTONS FIRE DIRECTLY  (START + SELECT 3 s: SELECTION)");
}
static int gp_drag_kind(int k) {
    return k == HT_KNOB || k == HT_FADER || k == HT_XF || k == HT_808LVL || k == HT_8SL || k == HT_ISL || k == HT_ISYN || k == HT_SMAC || k == HT_MMAC
        || k == HT_VWET || k == HT_VPAR || k == HT_VDJF || k == HT_AMIX || k == HT_ALVL || k == HT_VSHPAR;
}
static float gp_get(const DjHit *h) {
    switch (h->kind) {
    case HT_KNOB: return dj_knob_get(h->a, h->b);
    case HT_FADER: return dj_fader_get(h->a);
    case HT_XF: return g_eng.xfade;
    case HT_AMIX: return g_eng.cue_mix; case HT_ALVL: return g_eng.cue_level;
    case HT_808LVL: return f808_get();
    case HT_8SL: return t8_sl_get(h->a);
    case HT_ISL: { char id[24]; inst_id(id, sizeof id, h->a); return groove_param_get(id); }
    case HT_ISYN: return rk_get(h->a);              /* RACK_V1 */
    case HT_SMAC: case HT_MMAC: return sampler_macro_get(h->a);
    case HT_VWET: return mono_st_wet(h->a);
    case HT_VPAR: return h->a < 0 ? mono_st_wet(mono_st_sel()) : mono_st_par01(mono_st_sel(), h->a);
    case HT_VSHPAR: return mono_sh_par01(mono_sh_panel(), h->a);   /* SHADER_V1 */
    case HT_VDJF: return g_mono.held[h->a] || g_mono.lock[h->a] ? g_mono.ovr[h->a] : djf_val(h->a);
    }
    return 0;
}
static void gp_set(const DjHit *h, float v) {
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    switch (h->kind) {
    case HT_KNOB: g_knob_nosnap = 1; dj_knob_set(h->a, h->b, v); g_knob_nosnap = 0; break;
    case HT_FADER: dj_fader_set(h->a, v); break;
    case HT_XF: g_eng.xfade = v; break;
    case HT_AMIX: g_set.cue_mix = (int)lroundf(v * 100); g_eng.cue_mix = v; break;
    case HT_ALVL: g_set.cue_level = (int)lroundf(v * 100); g_eng.cue_level = v; break;
    case HT_808LVL: f808_set(v); break;
    case HT_8SL: t8_sl_set(h->a, v); break;
    case HT_ISL: inst_sl_set(h->a, v); break;
    case HT_ISYN: rk_set(h->a, v); break;
    case HT_SMAC: case HT_MMAC: sampler_macro_set(h->a, v); break;
    case HT_VWET: mono_st_set_wet(h->a, v); break;
    case HT_VPAR: if (h->a < 0) mono_st_set_wet(mono_st_sel(), v); else mono_st_parset01(mono_st_sel(), h->a, v); break;
    case HT_VSHPAR: mono_sh_parset01(mono_sh_panel(), h->a, v); break;
    case HT_VDJF: g_mono.ovr[h->a] = v; g_mono.held[h->a] = 1; g_mono.rel_at[h->a] = 0; break;
    }
}
static float gp_step(const DjHit *h) { return h->kind == HT_ISYN && rk_steps(h->a) ? 1.f / (rk_steps(h->a) - 1) : .02f; }   /* RACK_V1: one press = one LFO rate */
static int gp_find(void) {                     /* the focused target in this frame's list */
    if (!g_ndjhit) return -1;
    int best = -1; float bd = 1e18f;
    for (int i = 0; i < g_ndjhit; i++) {
        DjHit *h = &g_djhit[i];
        float cx = h->x + h->w / 2.f, cy = h->y + h->h / 2.f, d = (cx - g_gp.fx) * (cx - g_gp.fx) + (cy - g_gp.fy) * (cy - g_gp.fy);
        if (g_gp.has && h->kind == g_gp.kind && h->a == g_gp.a && h->b == g_gp.b) d *= 0.01f;   /* the same target wins */
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
void mono_gamepad_finger(void) { g_gp.ms = 0; }
static void gp_take(int i) { DjHit *h = &g_djhit[i]; g_gp.has = 1; g_gp.kind = h->kind; g_gp.a = h->a; g_gp.b = h->b; g_gp.fx = h->x + h->w / 2.f; g_gp.fy = h->y + h->h / 2.f; }
/* GPLIST_V1 (Monton 12-25 "hay que resolver el scroll", "con botón"): up / down on a list row walks the
 * list itself and scrolls it, so rows below the visible ones are reached; past the ends it moves on as usual.
 * VISUAL layer rows and the SEARCH list. */
static int gp_list_step(const DjHit *c, int dy) {
    if (!dy) return 0;
    if (g_mono_tab == TAB_VISUAL && !g_vis.add && (c->kind == HT_VEYE || c->kind == HT_VROW || c->kind == HT_VWET || c->kind == HT_VMOVE) && c->a >= 0) {
        int to = c->a + dy;
        if (to < 0 || to >= mono_st_count()) return 0;
        int s0 = g_vis.scroll; vis_show_row(to); g_gp.a = to;
        if (g_vis.scroll == s0) g_gp.fy += dy * UY(V_STEP);   /* no scroll: the focus moves one row */
        return 1;
    }
    if (g_mono_tab == TAB_SEARCH && !g_ss.kb && (c->kind == HT_SROW || (c->kind == HT_SBTN && c->y >= UY(S_LY)))) {
        int to = g_ss.sel + dy;
        if (to < 0 || to >= g_ss.nf) return 0;
        float s0 = g_ss.scroll; g_ss.sel = to; ss_show_sel();
        if (c->kind == HT_SBTN) { g_gp.b = to; if (g_ss.scroll == s0) g_gp.fy += dy * UY(S_RH); }
        return 1;
    }
    return 0;
}
static void gp_focus(int kind, int a, float x, float y) { g_gp.has = 1; g_gp.kind = kind; g_gp.a = a; g_gp.b = 0; g_gp.fx = x; g_gp.fy = y; g_gp.edit = 0; }   /* BEATKITS_V1 */
static void gp_move(int dx, int dy) {
    int cur = gp_find(); if (cur < 0) return;
    if (gp_list_step(&g_djhit[cur], dy)) return;
    DjHit *c = &g_djhit[cur]; float cx = c->x + c->w / 2.f, cy = c->y + c->h / 2.f;
    if (dy < 0 && g_mono_tab == TAB_808 && g_kitui.open >= 2 && c->y == UY(366)) {   /* BEATSND_V1: from the top row to the nearest button over it, even when none is straight above */
        int to = -1; float bd = 1e18f;
        for (int i = 0; i < g_ndjhit; i++) { DjHit *h = &g_djhit[i]; float d = fabsf(h->x + h->w / 2.f - cx); if (h->y == UY(308) && d < bd) { bd = d; to = i; } }
        if (to >= 0) { gp_take(to); return; }
    }
    int best = -1; float bs = 1e18f;
    for (int i = 0; i < g_ndjhit; i++) {
        DjHit *h = &g_djhit[i]; if (i == cur) continue;
        if (h->x == c->x && h->y == c->y && h->w == c->w && h->h == c->h) continue;
        float hx = h->x + h->w / 2.f, hy = h->y + h->h / 2.f, p = dx ? (hx - cx) * dx : (hy - cy) * dy, q = dx ? fabsf(hy - cy) : fabsf(hx - cx);
        /* edges must be past the current box in that direction */
        if (dx > 0 && h->x < c->x + c->w - 2) continue; if (dx < 0 && h->x + h->w > c->x + 2) continue;
        if (dy > 0 && h->y < c->y + c->h - 2) continue; if (dy < 0 && h->y + h->h > c->y + 2) continue;
        if (p <= 0) continue;
        float sc = p + q * 2.5f;
        if (sc < bs) { bs = sc; best = i; }
    }
    if (best >= 0) gp_take(best);
}
static void room_back(void);
static int gp_back(void) {                    /* B outside a fader: up one level */
    if (g_room_open) { room_back(); return 1; }
    if (g_ctl_open) { if (g_ctl.btn >= 0) g_ctl.btn = -1; else g_ctl_open = 0; return 1; }
    if (g_mac.open) { g_mac.open = 0; return 1; }
    if (g_mono_tab == TAB_VISUAL && g_vis.add) { g_vis.add = 0; return 1; }
    if (g_mono_tab == TAB_808 && g_kitui.open) { if (g_kitui.open == 1) kit_close(); else if (g_kitui.open == 3) imp_up(); else lib_close(); return 1; }
    if (g_mono_tab == TAB_DJ && g_inst.open) { g_inst.open = 0; return 1; }
    mono_vr_pad(0);                             /* VRPAD_V1: nothing left to close: in the headset B puts the decks away */
    return 1;
}
/* a pad button in gamepad mode; 1 = used here (the map does not run) */
static int g_gp_jump = -1;
void mono_gamepad_release(int b) { if (b == B_Y) g_gp_jump = -1; }
int mono_gamepad_press(int b) {
    if (!g_gp.on) return 0;
    g_gp.card_ms = 0; g_gp.ms = SDL_GetTicks() | 1;
    if (((b >= B_UP && b <= B_RIGHT) || b == B_B || b == B_L1 || b == B_R1) && mono_vr_pad(1)) return 1;   /* VRPAD_V1: never move a focus nobody can see */
    if (b == B_X) { automix_toggle(); return 1; }   /* GPAUTOMIX_V1: the Ally's Y = AUTOMIX on / off (Monton 12-25) */
    if (b == B_Y) {                                 /* the Ally's X: skip 4 bars ahead on the deck that is playing, on the bar, faded */
        if (g_gp_jump >= 0) return 1;               /* held: auto-repeat does not skip again */
        const Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
        int k = A->playing && B->playing ? (g_eng.xfade > 0.5f) : B->playing && !A->playing;
        g_gp_jump = k;
        if (!g_eng.deck[k].playing) ui_toast("NO DECK IS PLAYING");
        else if (room_cmd(RC_SKIP, k, 16) || hyper_skip(k, 16)) ui_toast("DECK %c: +4 BARS", k ? 'R' : 'L');
        else ui_toast("DECK %c: CAN'T SKIP HERE", k ? 'R' : 'L');
        return 1; }
    int i = gp_find();
    if (g_gp.edit) {
        if (i < 0) { g_gp.edit = 0; return 1; }
        DjHit *h = &g_djhit[i];
        if (b == B_UP || b == B_RIGHT) { gp_set(h, gp_get(h) + gp_step(h)); return 1; }
        if (b == B_DOWN || b == B_LEFT) { gp_set(h, gp_get(h) - gp_step(h)); return 1; }
        if (b == B_B || b == B_A) {                  /* the Ally's A keeps it, B puts it back */
            if (b == B_A) gp_set(h, g_gp.orig);
            if (h->kind == HT_VDJF) { g_mono.held[h->a] = 0; if (!g_mono.lock[h->a]) g_mono.rel_at[h->a] = now_seconds(); }
            g_gp.edit = 0; return 1;
        }
        return b != B_Y && b != B_L2 && b != B_R2 && b != B_SELECT && b != B_START;
    }
    switch (b) {
    case B_UP: gp_move(0, -1); return 1;
    case B_DOWN: gp_move(0, 1); return 1;
    case B_LEFT: gp_move(-1, 0); return 1;
    case B_RIGHT: gp_move(1, 0); return 1;
    case B_L1: case B_R1: {
        g_gp.tfx[g_mono_tab] = g_gp.fx; g_gp.tfy[g_mono_tab] = g_gp.fy; g_gp.thas[g_mono_tab] = 1;
        mono_tab_step(b == B_L1 ? -1 : 1);
        if (g_gp.thas[g_mono_tab]) { g_gp.fx = g_gp.tfx[g_mono_tab]; g_gp.fy = g_gp.tfy[g_mono_tab]; } else { g_gp.fx = SCREEN_W / 2.f; g_gp.fy = SCREEN_H / 3.f; }
        g_gp.has = 0; return 1; }
    case B_B: {                                       /* the Ally's A: choose */
        if (i < 0) return 1;
        DjHit h = g_djhit[i]; gp_take(i);
        if (gp_drag_kind(h.kind)) { g_gp.orig = gp_get(&h); g_gp.edit = 1; return 1; }
        int cx = h.x + h.w / 2, cy = h.y + h.h / 2;
        mono_dj_touch(cx, cy, 0); mono_dj_touch(cx, cy, 2); g_gp.ms = SDL_GetTicks() | 1;
        return 1; }
    case B_A: return gp_back();                       /* the Ally's B: back */
    }
    return 0;
}
int mono_gamepad_editing(void) { return g_gp.on && g_gp.edit; }
/* GPSTICK_V1 (Monton 12-25): while a value is chosen, either stick moves it too (right / up = more).
 * Returns 1 when it took the sticks, so they do not also drive the deck FX. */
int mono_gamepad_stick(const float *st) {
    static double last; double now = now_seconds(); float dt = last > 0 ? (float)(now - last) : 0; last = now;
    if (!g_gp.on || !g_gp.edit) return 0;
    if (dt > 0.1f) dt = 0.1f;
    float m = st[0] - st[1] + st[2] - st[3];
    if (m > 1) m = 1; if (m < -1) m = -1;
    if (getenv("OD2_TEST")) dt = 1 / 30.f;          /* the test clock runs faster than real time */
    if (m != 0) { int i = gp_find(); if (i >= 0) { DjHit *h = &g_djhit[i]; gp_set(h, gp_get(h) + m * fabsf(m) * 0.8f * dt); } }
    return 1;
}
static void gp_frame(int x, int y, int w, int h, int t, Col c) { col(c); fill(x, y, w, t); fill(x, y + h - t, w, t); fill(x, y, t, h); fill(x + w - t, y, t, h); }
/* the chip between the header and the tabs: what the pad does. On a phone it is there only with a pad connected, and a tap changes it. */
static void gp_chip(void) {
    const Col FOC = { 0xd8, 0xff, 0x3e, 255 }, off = { 200, 200, 200, 255 }, c = g_gp.on ? FOC : off;
    int phone = mono_vr_button(), cx = dj_vr_button() ? 231 : 480;   /* the CARDBOARD button keeps its place on a phone */
    if (phone && !mono_pad_here() && !getenv("OD2_TEST")) return;
    text_flush();
    col(BLACK_); fill(UX(cx), UY(4), UX(82), UY(72)); gp_frame(UX(cx), UY(4), UX(82), UY(72), UX(3), c);
    text_c(F_BOLD, UF(15), UX(cx + 41), UY(18), c, g_gp.on ? "SELECT" : "HOTKEYS"); text_c(F_BOLD, UF(15), UX(cx + 41), UY(42), c, "MODE");
    if (phone && !mono_vr_on()) dj_hit(UX(cx), UY(4), UX(82), UY(72), HT_GPMODE, 0, 0, 0);
}
static void draw_gamepad(void) {
    int phone = mono_vr_button();
    if (phone) gp_chip();
    if (!g_gp.on || (phone && !g_gp.ms)) return;    /* on a phone the frame comes with the first press of a pad, a finger puts it away */
    text_flush();                                   /* the frame and cards lie over the labels under them */
    if (!g_gp.has && g_ndjhit) { g_gp.fx = SCREEN_W / 2.f; g_gp.fy = SCREEN_H / 3.f; int i = gp_find(); if (i >= 0) gp_take(i); }
    int i = gp_find();
    const Col FOC = { 0xd8, 0xff, 0x3e, 255 };
    if (i >= 0) {
        DjHit *h = &g_djhit[i]; gp_take(i);
        int o = UX(3), t = UX(5);
        gp_frame(h->x - o - t - o, h->y - o - t - o, h->w + 2 * (o + t + o), h->h + 2 * (o + t + o), o, BLACK_);
        gp_frame(h->x - o - t, h->y - o - t, h->w + 2 * (o + t), h->h + 2 * (o + t), t, FOC);
        gp_frame(h->x - o, h->y - o, h->w + 2 * o, h->h + 2 * o, o, BLACK_);
        if (g_gp.edit) {
            int bw = UX(196), bh = UY(96), bx = h->x + h->w + UX(14), by = h->y + h->h / 2 - bh / 2;
            if (bx + bw > SCREEN_W) bx = h->x - bw - UX(14); if (bx < 0) bx = UX(8);
            if (by < UY(80)) by = UY(80); if (by + bh > UY(570)) by = UY(570) - bh;
            col(BLACK_); fill(bx, by, bw, bh); gp_frame(bx, by, bw, bh, UX(3), FOC);
            char vb[16]; snprintf(vb, sizeof vb, "%d", (int)lroundf(gp_get(h) * 100));
            if (h->kind == HT_ISYN) rk_text(h->a, vb, sizeof vb);
            text_c(F_BOLD, UF(40), bx + bw / 2.f, by + UY(10), FOC, vb);
            text_c(F_SEMI, UF(13), bx + bw / 2.f, by + bh - UY(24), WHITE_, "D-PAD OR STICKS MOVE  A KEEPS  B UNDO");
        }
    }
    if (!phone) gp_chip();
    if (g_gp.card_ms && SDL_GetTicks() - g_gp.card_ms < 4000) {
        cola(BLACK_, 184); fill(0, 0, SCREEN_W, SCREEN_H);
        int x = UX(380), y = UY(110), w = UX(520), h = UY(480);
        col(BLACK_); fill(x, y, w, h); gp_frame(x, y, w, h, UX(5), FOC);
        text_c(F_BOLD, UF(34), x + w / 2.f, y + UY(30), FOC, "SELECTION MODE");
        static const char *L[] = { "D-PAD  MOVES BETWEEN CONTROLS", "A  CHOOSES / CHANGES A VALUE", "B  GOES BACK", "LB / RB  CHANGE TAB", "Y  AUTOMIX ON / OFF", "X  SKIPS 4 BARS AHEAD, ON THE BEAT", "LT, RT, STICKS  AS ALWAYS", "START + SELECT 3 s  HOTKEYS MODE" };
        for (int k = 0; k < 8; k++) text_c(F_SEMI, UF(19), x + w / 2.f, y + UY(100 + k * 44), WHITE_, L[k]);
    }
}
