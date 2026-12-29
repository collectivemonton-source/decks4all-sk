/* STACK_V1: the VISUAL tab as a stack of FX layers (designs monolith-dj/ux/v8:
 * v8_25 stack + selected layer, v8_26 add a filter, v8_28 DJ FX selected).
 * Included by monolith_tabs.inc. 1280 x 720 layout units.
 * Left: images (3 x 5, pages), AUTO, PASTE, CLEAN, SWAP SCREENS.
 * Middle: the stack, applied top to bottom. Row = eye, name + engine, dry / wet, drag handle.
 * Right: the selected layer's settings, or the add panel. */

enum { HT_VIMG = 90, HT_VPAGE, HT_VAUTO, HT_VPASTE, HT_VCLEAN, HT_VSWAP, HT_VEYE, HT_VROW, HT_VWET, HT_VMOVE,
       HT_VADD, HT_VDUP, HT_VREM, HT_VMODE, HT_VTRIG, HT_VCAPT, HT_VFRZ, HT_VPAR, HT_VDJF, HT_VDJLOCK, HT_VLOCKALL,
       HT_VSAVE, HT_VSAVENEW, HT_VDEF, HT_VPCLOSE, HT_VPENG, HT_VPCLS, HT_VPPRE, HT_VPNEW, HT_VIMGX, HT_VIMGUNDO };
enum { HT_VSHTILE = 500, HT_VSHX, HT_VSHPAGE, HT_VSHPAR, HT_VSHCH0, HT_VSHON, HT_VSHREM };   /* SHADER_V1 */
#define V_ROWY 84
#define V_STEP 52
#define V_ROWH 49
#define V_NVIS 8
static struct { int page, scroll, add, add_eng, moved, y0, scroll0, row, rem_at; Uint32 rem_ms, undo_ms; } g_vis = { 0, 0, 0, 1 };

static void vis_eye(int x, int y, int s, int on, Col c) {   /* an eye; closed = dim with a slash */
    cola(c, on ? 255 : 110);
    int w = s, h = s * 5 / 9, cx = x + w / 2, cy = y + s / 2, px = x, py = cy;
    for (int i = 1; i <= 16; i++) {                     /* top lid, bottom lid */
        float t = i / 16.f; int nx = x + (int)(t * w), ny = cy - (int)(sinf(t * 3.14159f) * h / 2);
        SDL_RenderDrawLine(R, px, py, nx, ny); SDL_RenderDrawLine(R, px, py + 1, nx, ny + 1); px = nx; py = ny;
    }
    px = x; py = cy;
    for (int i = 1; i <= 16; i++) {
        float t = i / 16.f; int nx = x + (int)(t * w), ny = cy + (int)(sinf(t * 3.14159f) * h / 2);
        SDL_RenderDrawLine(R, px, py, nx, ny); SDL_RenderDrawLine(R, px, py - 1, nx, ny - 1); px = nx; py = ny;
    }
    int r = h / 3; for (int dy = -r; dy <= r; dy++) { int dx = (int)sqrtf((float)(r * r - dy * dy)); fill(cx - dx, cy + dy, 2 * dx + 1, 1); }
    if (!on) { for (int k = -1; k <= 1; k++) SDL_RenderDrawLine(R, x + 2, y + s - 3 + k, x + w - 2, y + 3 + k); }
}
static void vis_handle(int x, int y, int w, Col c, int a) { cola(c, a); for (int i = 0; i < 3; i++) fill(x, y + i * UY(8), w, UY(4)); }

/* SHADER_V1: the shader pages come after the image pages */
static int vis_ipages(void) { int n = mono_image_count(); return n > 0 ? (n + 14) / 15 : 1; }
static int vis_pages(void) { return vis_ipages() + (mono_sh_have() ? mono_sh_count() / 15 + 1 : 0); }   /* always room for the PASTE tile */
static void vis_show_shader(int i) { for (int k = 0; k < mono_sh_count(); k++) if (mono_sh_id(k) == i) g_vis.page = vis_ipages() + k / 15; }
static void vis_shader_tile(int k, int x, int y, int w, int h) {
    int i = mono_sh_id(k); char e[8];
    if (i < 0) {
        dj_panel(x, y, w, h, 160); if (k != mono_sh_count()) return;
        col(DJ_OR); frame(x, y, w, h); text_c(F_BOLD, UF(22), x + w / 2.f, y + UY(6), DJ_OR, "+"); text_c(F_BOLD, UF(13), x + w / 2.f, y + UY(36), WHITE_, "PASTE CODE");
        dj_hit(x, y, w, h, HT_VPASTE, 0, 0, 0); return;
    }
    dj_panel(x, y, w, h, 220); mono_sh_thumb(R, i, x, y, w, h);
    int bad = mono_sh_error(i, e, sizeof e);
    if (bad) text_c(F_BOLD, UF(18), x + w / 2.f, y + UY(12), DJ_PK, "ERROR");
    cola(BLACK_, 185); fill(x, y + h - UY(19), w, UY(19));
    text_fit(F_BOLD, UF(13), x + UX(3), y + h - UY(18), w - UX(5), WHITE_, mono_sh_name(i));
    if (i == mono_sh_current()) { col(DJ_OR); for (int b = 0; b < 3; b++) frame(x - b, y - b, w + 2 * b, h + 2 * b); }
    dj_hit(x, y, w, h, HT_VSHTILE, i, 0, 0);
}

static void vis_images(void) {
    { int f = mono_sh_focus(); if (f >= 0) { vis_show_shader(f); g_vis.add = 0; } }   /* just pasted */
    int n = mono_image_count(), pages = vis_pages(), shp = g_vis.page - vis_ipages(), cur = mono_sh_current() >= 0 ? -1 : mono_current();
    if (g_vis.page >= pages) g_vis.page = pages - 1; if (g_vis.page < 0) g_vis.page = 0;
    float tw = (233 - 12) / 3.f, th = 58;
    for (int k = 0; k < 15; k++) {
        int i = g_vis.page * 15 + k, x = UX(24 + (k % 3) * (tw + 6)), y = UY(84 + (k / 3) * 61.5f), w = UX(tw), h = UY(th);
        if (shp >= 0) { vis_shader_tile(shp * 15 + k, x, y, w, h); continue; }
        if (i >= n) { dj_panel(x, y, w, h, 160); continue; }
        mono_thumb(R, i, x, y, w, h);
        if (i == cur) { col(DJ_OR); for (int b = 0; b < 3; b++) frame(x - b, y - b, w + 2 * b, h + 2 * b); }
        else { cola(BLACK_, 70); fill(x, y, w, h); }
        char nb[8]; snprintf(nb, sizeof nb, "%02d", i + 1);
        cola(BLACK_, 170); fill(x, y, UX(26), UY(20)); text(F_BOLD, UF(15), x + UX(4), y + UY(2), WHITE_, nb);
        if (mono_look_saved(i)) { col(DJ_PK); fill(x + w - UX(12), y + UY(4), UX(8), UY(8)); }
        dj_hit(x, y, w, h, HT_VIMG, i, 0, 0);
        if (n > 1) { int xs = UX(22), xx = x + w - xs, xy = y;            /* IMGDEL_V1: the X ("tachesito") */
            cola(BLACK_, 200); fill(xx, xy, xs, xs); text_c(F_BOLD, UF(16), xx + xs / 2.f, xy + UY(1), WHITE_, "X");
            dj_hit(xx - UX(4), xy, xs + UX(4), xs + UY(4), HT_VIMGX, i, 0, 0); }
    }
    int y = UY(392), h = UY(54);
    dj_btn(UX(24), y, UX(74), h, 0, WHITE_, "<", UF(26), HT_VPAGE, -1, 0);
    if (mono_sh_have()) {                                        /* the middle one jumps between images and shaders */
        dj_btn(UX(102), y, UX(76), h, 0, WHITE_, "", UF(10), HT_VSHPAGE, 0, 0);
        text_c(F_BOLD, UF(15), UX(140), y + UY(29), DJ_OR, shp >= 0 ? "IMAGES" : "SHADERS");
    } else dj_panel(UX(102), y, UX(76), h, 236);
    char pg[16]; snprintf(pg, sizeof pg, "%d / %d", g_vis.page + 1, pages); text_c(F_BOLD, UF(mono_sh_have() ? 18 : 22), UX(140), mono_sh_have() ? y + UY(6) : y + h / 2.f - UF(22) * .62f, WHITE_, pg);
    dj_btn(UX(183), y, UX(74), h, 0, WHITE_, ">", UF(26), HT_VPAGE, 1, 0);
    y = UY(450);
    dj_btn(UX(24), y, UX(114), h, mono_auto(), WHITE_, mono_auto() ? "AUTO 4 BARS" : "AUTO OFF", UF(18), HT_VAUTO, 0, 0);
    if (g_vis.undo_ms && SDL_GetTicks() - g_vis.undo_ms < 8000) dj_btn(UX(143), y, UX(114), h, 1, DJ_PK, "UNDO REMOVE", UF(16), HT_VIMGUNDO, 0, 0);
    else { g_vis.undo_ms = 0; dj_btn(UX(143), y, UX(114), h, 0, WHITE_, "PASTE", UF(18), HT_VPASTE, 0, 0); }
    y = UY(510); h = UY(58);
    if (mono_vr_button()) {                                      /* FEED_V1: a phone has one screen */
        dj_btn(UX(24), y, UX(114), h, 0, WHITE_, "CLEAN FEED", UF(18), HT_VCLEAN, 0, 0);
        dj_btn(UX(143), y, UX(114), h, 0, WHITE_, "VR", UF(22), HT_VSWAP, 0, 0);
        return;
    }
    int on = mono_clean_open();
    dj_btn(UX(24), y, UX(114), h, 0, WHITE_, on ? "CLEAN ON" : "CLEAN OFF", UF(17), HT_VCLEAN, 0, 0);
    if (on) { col(DJ_PK); for (int b = 0; b < 2; b++) frame(UX(24) + b, y + b, UX(114) - 2 * b, h - 2 * b); }
    dj_btn(UX(143), y, UX(114), h, 0, WHITE_, "SWAP SCREENS", UF(16), HT_VSWAP, 0, 0);
}

static void vis_row(int li, int y) {          /* li = -1: DJ FX */
    int x = UX(268), w = UX(436), h = UY(V_ROWH), sel = mono_st_sel() == li && mono_sh_panel() < 0, on = mono_st_on(li);
    if (sel) { col(DJ_OR); fill(x, y, w, h); } else dj_panel(x, y, w, h, 232);
    Col tc = sel ? BLACK_ : on ? WHITE_ : DJ_DIM;
    if (!sel) { cola(WHITE_, 14); fill(x, y, UX(62), h); }
    vis_eye(x + UX(14), y + UY(9), UX(34), on, sel ? BLACK_ : WHITE_);
    dj_hit(x, y, UX(62), h, HT_VEYE, li, 0, 0);
    char nm[32]; snprintf(nm, sizeof nm, "%s", li < 0 ? "DJ FX" : mono_st_name(li));
    text_fit(F_BOLD, UF(22), x + UX(72), y + UY(3), UX(190), tc, nm);
    text_fit(F_SEMI, UF(15), x + UX(72), y + UY(29), UX(190), sel ? BLACK_ : (Col){ 170, 166, 176, 255 }, mono_st_engine(li));
    dj_hit(x + UX(62), y, UX(208), h, HT_VROW, li, 0, 0);
    /* dry / wet */
    float v = mono_st_wet(li); int sx = x + UX(272), sw = UX(78), sy = y + h / 2;
    Col bc = sel ? BLACK_ : on ? DJ_OR : (Col){ 150, 146, 156, 255 };
    cola(sel ? BLACK_ : WHITE_, sel ? 90 : 50); fill(sx, sy - UY(2), sw, UY(5));
    col(bc); fill(sx, sy - UY(2), (int)(v * sw), UY(5)); fill(sx + (int)(v * (sw - UX(8))), sy - UY(11), UX(8), UY(22));
    char vb[8]; snprintf(vb, sizeof vb, "%d", (int)lroundf(v * 100));
    text_r(F_BOLD, UF(20), x + UX(398), sy - UF(20) * .62f, tc, vb);
    dj_hit(sx - UX(8), y, sw + UX(16), h, HT_VWET, li, sx, sw);
    if (li >= 0) { vis_handle(x + UX(406), y + UY(15), UX(22), sel ? BLACK_ : WHITE_, on || sel ? 230 : 110); dj_hit(x + UX(400), y, UX(36), h, HT_VMOVE, li, 0, 0); }
}
static void vis_stack(void) {
    int n = mono_st_count(), maxs = n - (V_NVIS - 1); if (maxs < 0) maxs = 0;
    if (g_vis.scroll > maxs) g_vis.scroll = maxs; if (g_vis.scroll < 0) g_vis.scroll = 0;
    vis_row(-1, UY(V_ROWY));
    for (int r = 1; r < V_NVIS; r++) { int li = g_vis.scroll + r - 1; if (li >= n) break; vis_row(li, UY(V_ROWY + r * V_STEP)); }
    if (n > V_NVIS - 1) {                                /* scroll bar */
        int ty = UY(V_ROWY + V_STEP), th = UY((V_NVIS - 1) * V_STEP - 3), bh = th * (V_NVIS - 1) / n;
        cola(WHITE_, 40); fill(UX(708), ty, UX(3), th);
        col(WHITE_); fill(UX(708), ty + (th - bh) * g_vis.scroll / (maxs ? maxs : 1), UX(3), bh);
    }
    int y = UY(510), h = UY(58);
    dj_btn(UX(268), y, UX(212), h, 1, g_vis.add ? WHITE_ : DJ_OR, "+ ADD FILTER", UF(24), HT_VADD, 0, 0);
    dj_btn(UX(485), y, UX(108), h, 0, WHITE_, "DUPLICATE", UF(18), HT_VDUP, 0, 0);
    int armed = g_vis.rem_ms && SDL_GetTicks() - g_vis.rem_ms < 2500;
    dj_btn(UX(598), y, UX(106), h, armed, DJ_PK, armed ? "TAP AGAIN" : "REMOVE", UF(18), HT_VREM, 0, 0);
}

static const char *DJF_N[MO_N] = { "WARP", "SAT", "PIXEL", "BLUR", "TRAILS", "STUTTER", "MOSH", "SPLIT", "MIX" };
static const char *DJF_S[MO_N] = { "EQ LOW", "EQ MID", "EQ HIGH", "FILTER", "ECHO", "LOOP", "GATE", "KICK", "XFADER" };
static float djf_val(int i) { const MonoMods *m = &g_mono.mods; float v[MO_N] = { m->warp, m->sat, m->pixel, m->blur, m->trails, m->stutter, m->mosh, m->split, m->xf }; return v[i] < 0 ? 0 : v[i] > 1 ? 1 : v[i]; }

/* one vertical fader column: name, track, value + source at the bottom */
static void vis_fader(int x, int y, int w, int h, const char *name, float v, const char *val, const char *src, Col c, int active, int kind, int a) {
    dj_panel(x, y, w - UX(3), h, 232);
    text_c(F_BOLD, UF(w > UX(70) ? 19 : 16), x + w / 2.f, y + UY(10), WHITE_, name);
    int t0 = y + UY(44), t1 = y + h - UY(62), cx = x + w / 2, hy = t1 - (int)((t1 - t0) * v);
    cola(WHITE_, 45); fill(cx - UX(3), t0, UX(5), t1 - t0);
    if (active) { col(c); fill(cx - UX(3), hy, UX(5), t1 - hy); fill(x + UX(8), hy - UY(11), w - UX(19), UY(22)); }
    else { cola(WHITE_, 150); fill(x + UX(8), hy - UY(11), w - UX(19), UY(22)); }
    if (w > UX(80)) {
        text(F_BOLD, UF(20), x + UX(8), y + h - UY(30), WHITE_, val);
        text_r(F_BOLD, UF(15), x + w - UX(10), y + h - UY(27), src[0] == 'H' ? (Col){ 200, 200, 200, 255 } : DJ_PK, src);
    } else {
        text_c(F_BOLD, UF(20), x + w / 2.f, y + h - UY(54), WHITE_, val);
        text_c(F_BOLD, UF(14), x + w / 2.f, y + h - UY(26), c, src);
    }
    dj_hit(x, y + UY(36), w, h - UY(36), kind, a, t0, t1 - t0);
    if (kind == HT_VDJF) dj_hit(x, y, w, UY(36), HT_VDJLOCK, a, 0, 0);   /* the name: lock / unlock */
}

static void vis_panel(void) {
    int s = mono_st_sel(), X = UX(718), W = UX(538);
    /* header */
    dj_panel(X, UY(84), W, UY(62), 236);
    text(F_SEMI, UF(15), X + UX(16), UY(88), (Col){ 200, 200, 200, 255 }, mono_st_engine(s));
    char nm[32]; snprintf(nm, sizeof nm, "%s", s < 0 ? "DJ FX" : mono_st_name(s));
    text_fit(F_BOLD, UF(32), X + UX(16), UY(106), UX(380), WHITE_, nm);
    if (s < 0) {
        int any = 0; for (int i = 0; i < MO_N; i++) any |= g_mono.lock[i];
        dj_btn(X + W - UX(118), UY(88), UX(110), UY(54), any, DJ_PK, any ? "UNLOCK ALL" : "LOCK ALL", UF(17), HT_VLOCKALL, 0, 0);
        int cw = W / MO_N;
        for (int i = 0; i < MO_N; i++) {
            int ovr = mono_overridden(i), act = djf_val(i) > .03f || i == MO_MIX;
            char vb[8]; snprintf(vb, sizeof vb, "%d", (int)lroundf(djf_val(i) * 100));
            const char *src = g_mono.lock[i] ? "LOCK" : g_mono.held[i] || g_mono.rel_at[i] > 0 ? "TOUCH" : DJF_S[i];
            vis_fader(X + i * cw, UY(150), cw, UY(350), DJF_N[i], djf_val(i), vb, src, ovr ? DJ_PK : DJ_OR, act || ovr, HT_VDJF, i);
        }
    } else {
        int eng = mono_st_eng(s), nm2 = mono_st_nmodes(s), y = UY(150);
        if (nm2 || eng == EN_TIME) {
            dj_panel(X, y, UX(250), UY(56), 236);
            text_c(F_BOLD, UF(19), X + UX(125), y + UY(28) - UF(19) * .62f, WHITE_, mono_st_mode(s));
            text(F_BOLD, UF(24), X + UX(14), y + UY(14), WHITE_, "<"); text_r(F_BOLD, UF(24), X + UX(236), y + UY(14), WHITE_, ">");
            dj_hit(X, y, UX(80), UY(56), HT_VMODE, s, -1, 0); dj_hit(X + UX(80), y, UX(170), UY(56), HT_VMODE, s, 1, 0);
            if (eng == EN_DATAMOSH) dj_btn(X + UX(254), y, UX(140), UY(56), 1, WHITE_, "MOSH TRIGGER", UF(17), HT_VTRIG, s, 0);
            else dj_btn(X + UX(254), y, UX(140), UY(56), mono_st_freeze(s), WHITE_, "FREEZE", UF(18), HT_VFRZ, s, 0);
            dj_btn(X + UX(398), y, W - UX(398), UY(56), 0, WHITE_, "CAPTURE / RESET", UF(16), HT_VCAPT, s, 0);
            y += UY(60);
        }
        int np = mono_st_npar(s), nc = np + 1, cw = W / (nc < 3 ? 3 : nc), h = UY(500) - y;
        char vb[16]; snprintf(vb, sizeof vb, "%d", (int)lroundf(mono_st_wet(s) * 100));
        vis_fader(X, y, cw, h, "MIX", mono_st_wet(s), vb, "HAND", DJ_OR, mono_st_on(s), HT_VPAR, -1);
        for (int k = 0; k < np; k++) {
            mono_st_partext(s, k, vb, sizeof vb);
            const char *pn = mono_st_parname(s, k);
            vis_fader(X + (k + 1) * cw, y, cw, h, pn, mono_st_par01(s, k), vb, !strcmp(pn, "AUDIO") ? "KICK" : "HAND", DJ_OR, mono_st_on(s), HT_VPAR, k);
        }
        if (!np) text_c(F_SEMI, UF(17), X + cw + (W - cw) / 2.f, y + h / 2.f, DJ_DIM, "ONLY DRY / WET ON THIS ONE");
    }
    int y = UY(510), h = UY(58);
    dj_btn(X, y, UX(176), h, 1, WHITE_, "SAVE", UF(22), HT_VSAVE, 0, 0);
    dj_btn(X + UX(181), y, UX(176), h, 0, WHITE_, "SAVE AS NEW", UF(20), HT_VSAVENEW, 0, 0);
    dj_btn(X + UX(362), y, W - UX(362), h, 0, WHITE_, "DEFAULTS", UF(20), HT_VDEF, 0, 0);
}

/* SHADER_V1: the shader's own faders, or what is wrong with its code */
static void vis_shader(int s) {
    int X = UX(718), W = UX(538), y = UY(150), on = mono_sh_current() == s; char b[256];
    if (on) mono_sh_info(b, sizeof b); else snprintf(b, sizeof b, "SHADER");
    dj_panel(X, UY(84), W, UY(62), 236);
    text(F_SEMI, UF(15), X + UX(16), UY(88), (Col){ 200, 200, 200, 255 }, b);
    text_fit(F_BOLD, UF(32), X + UX(16), UY(106), W - UX(32), WHITE_, mono_sh_name(s));
    dj_panel(X, y, UX(250), UY(56), 236);
    text_c(F_BOLD, UF(19), X + UX(125), y + UY(28) - UF(19) * .62f, WHITE_, mono_sh_ch0(s));
    text(F_BOLD, UF(24), X + UX(14), y + UY(14), WHITE_, "<"); text_r(F_BOLD, UF(24), X + UX(236), y + UY(14), WHITE_, ">");
    dj_hit(X, y, UX(80), UY(56), HT_VSHCH0, s, -1, 0); dj_hit(X + UX(80), y, UX(170), UY(56), HT_VSHCH0, s, 1, 0);
    dj_btn(X + UX(254), y, UX(140), UY(56), on, DJ_OR, on ? "TURN OFF" : "TURN ON", UF(18), HT_VSHON, s, 0);
    int armed = g_vis.rem_ms && SDL_GetTicks() - g_vis.rem_ms < 2500;
    if (mono_sh_user(s)) dj_btn(X + UX(398), y, W - UX(398), UY(56), armed, DJ_PK, armed ? "TAP AGAIN" : "REMOVE", UF(18), HT_VSHREM, s, 0);
    y += UY(60);
    if (mono_sh_error(s, b, sizeof b)) {
        dj_panel(X, y, W, UY(500) - y, 240); text(F_BOLD, UF(24), X + UX(16), y + UY(16), DJ_PK, "THIS CODE DOES NOT RUN");
        char *q = b; for (int ln = 0; *q && ln < 5; ln++) {   /* wrapped by words */
            int l = (int)strlen(q); if (l > 56) { l = 56; while (l > 20 && q[l] != ' ') l--; }
            char t[64]; snprintf(t, sizeof t, "%.*s", l, q); text_fit(F_SEMI, UF(19), X + UX(16), y + UY(60 + ln * 28), W - UX(32), WHITE_, t); q += l; while (*q == ' ') q++; }
        text(F_SEMI, UF(16), X + UX(16), UY(462), DJ_DIM, "WORKS BEST WITH ONE-TAB SHADERS (NO BUFFER A TO D)");
    } else {
        int np = mono_sh_npar(s), cw = W / np; char vb[16];
        for (int k = 0; k < np; k++) { mono_sh_partext(s, k, vb, sizeof vb); vis_fader(X + k * cw, y, cw, UY(500) - y, mono_sh_parname(k), mono_sh_par01(s, k), vb, k == 1 ? "MUSIC" : "HAND", DJ_OR, on, HT_VSHPAR, k); }
    }
    y = UY(510); int h = UY(58);
    dj_btn(X, y, UX(266), h, 1, WHITE_, "SAVE", UF(22), HT_VSAVE, 0, 0);
    dj_btn(X + UX(271), y, W - UX(271), h, 0, WHITE_, "DEFAULTS", UF(20), HT_VDEF, 0, 0);
}

static void vis_add(void) {
    int X = UX(718), W = UX(538), Y = UY(84), H = UY(484);
    dj_panel(X, Y, W, H, 246); col(DJ_OR); for (int b = 0; b < 2; b++) frame(X + b, Y + b, W - 2 * b, H - 2 * b);
    text(F_BOLD, UF(28), X + UX(16), Y + UY(14), WHITE_, "ADD A FILTER");
    text_c(F_BOLD, UF(28), X + W - UX(30), Y + UY(12), WHITE_, "X"); dj_hit(X + W - UX(64), Y, UX(64), UY(56), HT_VPCLOSE, 0, 0, 0);
    int tw = (W - UX(32)) / 3, x0 = X + UX(12);
    for (int e = 0; e < 3; e++) {
        int x = x0 + e * (tw + UX(4)), y = Y + UY(56), on = g_vis.add_eng == e;
        if (on) { col(DJ_OR); fill(x, y, tw, UY(80)); col(WHITE_); frame(x - 1, y - 1, tw + 2, UY(80) + 2); }
        else { cola(WHITE_, 22); fill(x, y, tw, UY(80)); }
        text_fit(F_BOLD, UF(18), x + UX(10), y + UY(48), tw - UX(40), on ? BLACK_ : WHITE_, mono_st_engname(e));
        char c[8]; snprintf(c, sizeof c, "%d", mono_st_npresets(e)); text_r(F_BOLD, UF(18), x + tw - UX(10), y + UY(48), on ? BLACK_ : WHITE_, c);
        dj_hit(x, y, tw, UY(80), HT_VPENG, e, 0, 0);
    }
    for (int k = 0; k < 6; k++) {
        int x = x0 + (k % 3) * (tw + UX(4)), y = Y + UY(142 + (k / 3) * 50);
        dj_btn(x, y, tw, UY(46), 0, WHITE_, mono_st_engname(EN_KALEIDO + k), UF(18), HT_VPCLS, EN_KALEIDO + k, 0);
    }
    char t[48]; snprintf(t, sizeof t, "%s PRESETS", mono_st_engname(g_vis.add_eng));
    text(F_BOLD, UF(18), x0, Y + UY(246), WHITE_, t);
    int np = mono_st_npresets(g_vis.add_eng);
    for (int k = 0; k <= np && k < 6; k++) {
        int x = x0 + (k % 3) * (tw + UX(4)), y = Y + UY(272 + (k / 3) * 102), h = UY(98);
        if (!k) {
            dj_panel(x, y, tw, h, 240); col(DJ_OR); frame(x, y, tw, h);
            text_c(F_BOLD, UF(30), x + tw / 2.f, y + UY(14), DJ_OR, "+"); text_c(F_BOLD, UF(20), x + tw / 2.f, y + UY(56), WHITE_, "NEW");
            dj_hit(x, y, tw, h, HT_VPNEW, g_vis.add_eng, 0, 0); continue;
        }
        cola(WHITE_, 22); fill(x, y, tw, h);
        int ins = mono_st_preset_in_stack(g_vis.add_eng, k - 1);
        if (ins) { col(WHITE_); fill(x + tw - UX(86), y, UX(86), UY(22)); text_c(F_BOLD, UF(13), x + tw - UX(43), y + UY(3), BLACK_, "IN STACK"); }
        text_fit(F_BOLD, UF(19), x + UX(10), y + h - UY(30), tw - UX(16), WHITE_, mono_st_preset(g_vis.add_eng, k - 1));
        dj_hit(x, y, tw, h, HT_VPPRE, g_vis.add_eng, k - 1, 0);
    }
}

static void draw_visual(void) {
    vis_images();
    vis_stack();
    if (g_vis.add) vis_add(); else if (mono_sh_panel() >= 0) vis_shader(mono_sh_panel()); else vis_panel();
    dj_strip(0, UY(576), UY(72)); dj_strip(1, UY(648), UY(72));
}

static void vis_show_row(int li) { if (li < 0) return; if (li < g_vis.scroll) g_vis.scroll = li; if (li > g_vis.scroll + V_NVIS - 2) g_vis.scroll = li - (V_NVIS - 2); }
static void djf_set(int i, int y) {
    float v = 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1);
    g_mono.ovr[i] = v < 0 ? 0 : v > 1 ? 1 : v;
}
static float vis_drag01(int y) { return 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1); }
static void vpar_set(int k, int y) {
    float v = 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1);
    int s = mono_st_sel(); if (k < 0) mono_st_set_wet(s, v); else mono_st_parset01(s, k, v);
}
static int vis_touch_down(DjHit *h, int x, int y) {
    (void)x;
    switch (h->kind) {
    case HT_VIMGX: if (mono_image_remove(h->a)) { mono_undo_push_image(); g_vis.undo_ms = SDL_GetTicks() | 1; ui_toast("IMAGE %02d REMOVED  (UNDO 8 s)", h->a + 1); } else ui_toast("CAN'T REMOVE THAT IMAGE"); return 1;
    case HT_VIMGUNDO: mono_undo(); g_vis.undo_ms = 0; return 1;
    case HT_VSHTILE: g_vis.add = 0; g_vis.rem_ms = 0; if (mono_sh_current() != h->a) mono_sh_pick(h->a); mono_sh_panel_set(h->a); return 1;
    case HT_VSHPAGE: g_vis.page = g_vis.page >= vis_ipages() ? 0 : vis_ipages(); return 1;
    case HT_VSHPAR: g_djdrag.kind = HT_VSHPAR; g_djdrag.a = h->a; g_djdrag.y = h->b; g_djdrag.h = h->c; mono_sh_parset01(mono_sh_panel(), h->a, vis_drag01(y)); return 1;
    case HT_VSHCH0: mono_sh_ch0_step(h->a, h->b); return 1;
    case HT_VSHON: if (mono_sh_current() == h->a) mono_sh_pick(-1); else mono_sh_pick(h->a); return 1;
    case HT_VSHREM:
        if (g_vis.rem_ms && SDL_GetTicks() - g_vis.rem_ms < 2500) { g_vis.rem_ms = 0; ui_toast(mono_sh_remove(h->a) ? "SHADER REMOVED (KEPT IN shaders/_removed)" : "CAN'T REMOVE THAT SHADER"); }
        else g_vis.rem_ms = SDL_GetTicks();
        return 1;
    case HT_VIMG: mono_sh_panel_set(-1); if (mono_sh_current() < 0 && h->a == mono_current()) { mono_look_reset(); ui_toast("IMAGE %02d  LOOK RESET", h->a + 1); } else mono_pick(h->a); return 1;
    case HT_VPAGE: { int pages = vis_pages(); g_vis.page = (g_vis.page + h->a + pages) % pages; return 1; }
    case HT_VAUTO: mono_auto_toggle(); ui_toast(mono_auto() ? "IMAGES: AUTO (every 4 bars)" : "IMAGES: MANUAL (tap to trigger)"); return 1;
    case HT_VPASTE: { char pm[160]; mono_paste(pm, sizeof pm); ui_toast("%s", pm); return 1; }
    case HT_VCLEAN: if (mono_vr_button()) mono_feed_toggle(); else mono_clean_toggle(); return 1;
    case HT_VSWAP: if (mono_vr_button()) mono_vr_toggle(R); else mono_screens_swap(); return 1;
    case HT_VEYE: mono_st_set_on(h->a, !mono_st_on(h->a)); return 1;
    case HT_VROW: g_djdrag.kind = HT_VROW; g_djdrag.a = h->a; g_vis.y0 = y; g_vis.scroll0 = g_vis.scroll; g_vis.moved = 0; return 1;
    case HT_VWET: g_djdrag.kind = HT_VWET; g_djdrag.a = h->a; g_djdrag.x = h->b; g_djdrag.w = h->c;
        mono_st_set_wet(h->a, (float)(x - h->b) / (h->c > 1 ? h->c : 1)); return 1;
    case HT_VMOVE: mono_sh_panel_set(-1); g_djdrag.kind = HT_VMOVE; g_djdrag.a = h->a; mono_st_select(h->a); g_vis.add = 0; return 1;
    case HT_VADD: mono_sh_panel_set(-1); g_vis.add = !g_vis.add; { int e = mono_st_eng(mono_st_sel()); if (e >= 0 && e < 3) g_vis.add_eng = e; } return 1;
    case HT_VDUP: { int s = mono_st_sel(); if (mono_sh_panel() >= 0) { ui_toast("TAP A LAYER FIRST"); return 1; } if (s < 0) { ui_toast("DJ FX STAYS ONE LAYER"); return 1; }
        if (mono_st_duplicate(s) < 0) ui_toast("THE STACK IS FULL (16)"); else vis_show_row(mono_st_sel()); return 1; }
    case HT_VREM: { int s = mono_st_sel(); if (mono_sh_panel() >= 0) { ui_toast("TAP A LAYER FIRST"); return 1; } if (s < 0) { ui_toast("DJ FX CANNOT BE REMOVED: TURN ITS EYE OFF"); return 1; }
        if (g_vis.rem_ms && SDL_GetTicks() - g_vis.rem_ms < 2500) { ui_toast("%s REMOVED", mono_st_name(s)); mono_st_remove(s); g_vis.rem_ms = 0; }
        else g_vis.rem_ms = SDL_GetTicks();
        return 1; }
    case HT_VMODE: mono_st_mode_step(h->a, h->b); return 1;
    case HT_VTRIG: mono_st_trigger(h->a); return 1;
    case HT_VFRZ: mono_st_toggle_freeze(h->a); return 1;
    case HT_VCAPT: mono_st_capture(h->a); return 1;
    case HT_VPAR: g_djdrag.kind = HT_VPAR; g_djdrag.a = h->a; g_djdrag.y = h->b; g_djdrag.h = h->c; vpar_set(h->a, y); return 1;
    case HT_VDJF: { int i = h->a; g_djdrag.kind = HT_VDJF; g_djdrag.a = i; g_djdrag.y = h->b; g_djdrag.h = h->c;
        g_mono.held[i] = 1; g_mono.rel_at[i] = 0; djf_set(i, y); return 1; }
    case HT_VDJLOCK: { int i = h->a; g_mono.lock[i] = !g_mono.lock[i];
        if (g_mono.lock[i]) { if (!g_mono.held[i] && g_mono.rel_at[i] <= 0) g_mono.ovr[i] = djf_val(i); } else g_mono.rel_at[i] = now_seconds();
        return 1; }
    case HT_VLOCKALL: { int any = 0; for (int i = 0; i < MO_N; i++) any |= g_mono.lock[i];
        for (int i = 0; i < MO_N; i++) {
            if (any) { if (g_mono.lock[i]) { g_mono.lock[i] = 0; g_mono.rel_at[i] = now_seconds(); } }
            else { if (!g_mono.held[i] && g_mono.rel_at[i] <= 0) g_mono.ovr[i] = djf_val(i); g_mono.lock[i] = 1; }
        }
        return 1; }
    case HT_VSAVE: mono_st_save(); ui_toast("FX STACK SAVED"); return 1;
    case HT_VSAVENEW: { int s = mono_st_sel(); if (s < 0) { mono_st_save(); ui_toast("FX STACK SAVED"); return 1; }
        if (mono_st_duplicate(s) < 0) ui_toast("THE STACK IS FULL (16)"); else { vis_show_row(mono_st_sel()); mono_st_save(); ui_toast("SAVED AS %s", mono_st_name(mono_st_sel())); } return 1; }
    case HT_VDEF: { int s = mono_st_sel(); if (mono_sh_panel() >= 0) { mono_sh_default(mono_sh_panel()); return 1; }
        if (s < 0) { for (int i = 0; i < MO_N; i++) { g_mono.lock[i] = 0; g_mono.held[i] = 0; g_mono.rel_at[i] = 0; } mono_st_set_wet(-1, 1); mono_st_set_on(-1, 1); }
        else mono_st_defaults(s);
        return 1; }
    case HT_VPCLOSE: g_vis.add = 0; return 1;
    case HT_VPENG: g_vis.add_eng = h->a; return 1;
    case HT_VPCLS: case HT_VPNEW: { int r = mono_st_add_engine(h->a); if (r < 0) ui_toast("THE STACK IS FULL (16)"); else { g_vis.add = 0; vis_show_row(r); } return 1; }
    case HT_VPPRE: { int r = mono_st_add_preset(h->a, h->b); if (r < 0) ui_toast("THE STACK IS FULL (16)"); else { g_vis.add = 0; vis_show_row(r); } return 1; }
    }
    return 0;
}
static int vis_touch_move(int x, int y) {
    switch (g_djdrag.kind) {
    case HT_VROW: {
        int dy = y - g_vis.y0;
        if (abs(dy) > UY(14)) g_vis.moved = 1;
        if (g_vis.moved) g_vis.scroll = g_vis.scroll0 - (int)lroundf(dy / g_djsy / V_STEP);
        return 1; }
    case HT_VWET: mono_st_set_wet(g_djdrag.a, (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;
    case HT_VMOVE: {                                   /* drag the handle: the layer follows the finger */
        int r = (int)floorf((y / g_djsy - V_ROWY) / V_STEP);
        if (r < 1) r = 1; if (r > V_NVIS - 1) r = V_NVIS - 1;
        int to = g_vis.scroll + r - 1; if (to >= mono_st_count()) to = mono_st_count() - 1;
        if (to != g_djdrag.a && to >= 0) { mono_st_move(g_djdrag.a, to); g_djdrag.a = to; }
        return 1; }
    case HT_VPAR: vpar_set(g_djdrag.a, y); return 1;
    case HT_VSHPAR: mono_sh_parset01(mono_sh_panel(), g_djdrag.a, vis_drag01(y)); return 1;
    case HT_VDJF: djf_set(g_djdrag.a, y); return 1;
    }
    return 0;
}
static void vis_touch_up(void) {
    if (g_djdrag.kind == HT_VROW && !g_vis.moved) { mono_st_select(g_djdrag.a); mono_sh_panel_set(-1); g_vis.add = 0; g_vis.rem_ms = 0; }
    if (g_djdrag.kind == HT_VDJF) { int i = g_djdrag.a; g_mono.held[i] = 0; if (!g_mono.lock[i]) g_mono.rel_at[i] = now_seconds(); }
}
