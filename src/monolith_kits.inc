/* BEATKITS_V1: the kit browser of the BEAT tab (Monton 12-25: drum kits, by genre).
 * Genres on top, the genre's kits on the left (pages of 8), the sound of each track on the right.
 * A tap loads at once: while the beat plays the change is heard in it, stopped it plays a short preview.
 * Everything is a plain target, so the pad's frame reaches it all in gamepad mode. 1280 x 720 units. */
enum { HT_KOPEN = 300, HT_KCLOSE, HT_KGEN, HT_KKIT, HT_KPAGE, HT_KSYN, HT_KAUD, HT_KSTEP };
static struct { int open, gen, page, pv; Uint32 pv_ms; } g_kitui;

static void kit_preview(void) {                 /* only when no BEAT pattern is running */
    for (int t = 0; t < 8; t++) if (groove_playing_g(2, t) >= 0) return;
    g_kitui.pv = 1; g_kitui.pv_ms = SDL_GetTicks();
}
static void kit_preview_tick(void) {
    static const int SEQ[8] = { 0, 3, 1, 3, 0, 2, 4, 7 };
    if (!g_kitui.pv || SDL_GetTicks() < g_kitui.pv_ms) return;
    groove_audition(2, SEQ[g_kitui.pv - 1], 0);
    g_kitui.pv_ms += 140; if (++g_kitui.pv > 8) g_kitui.pv = 0;
}
static void kit_title(char *b, int n) {
    int k = kits_current();
    if (k == -1) snprintf(b, n, "SYNTH"); else if (k == -2) snprintf(b, n, "YOUR MIX"); else snprintf(b, n, "%s", kits_name(k));
}
static void kit_fit(int font, int px, float x, float y, float w, Col c, const char *s) {   /* cut to the width */
    char b[64]; snprintf(b, sizeof b, "%s", s);
    for (int l = (int)strlen(b); l > 1 && text_w(font, px, b) > w; l--) b[l - 1] = 0;
    text(font, px, x, y, c, b);
}
/* the button in the BEAT tab */
static void kit_button(int x, int y, int w, int h) {
    char b[64]; kit_title(b, sizeof b);
    dj_panel(x, y, w, h, 240); col(DJ_PK); frame(x, y, w, h); frame(x + 1, y + 1, w - 2, h - 2);
    float tx = x + UX(16); tx += text(F_SEMI, UF(18), tx, y + h / 2.f - UF(18) * .62f, (Col){ 200, 200, 200, 255 }, "DRUM KIT") + UX(14);
    kit_fit(F_BOLD, UF(28), tx, y + h / 2.f - UF(28) * .62f, x + w - UX(44) - tx, WHITE_, b);
    text_r(F_BOLD, UF(28), x + w - UX(16), y + h / 2.f - UF(28) * .62f, DJ_PK, ">");
    dj_hit(x, y, w, h, HT_KOPEN, 0, 0, 0);
}
static void gp_focus(int kind, int a, float x, float y);   /* monolith_gamepad.inc */
static void kit_open(void) {
    g_kitui.open = 1; int k = kits_current();
    if (k >= 0) for (int g = 0; g < kits_genres(); g++) for (int i = 0; i < kits_in_genre(g); i++) if (kits_at(g, i) == k) { g_kitui.gen = g; g_kitui.page = i / 8; }
    int at = 0; if (k < 0) k = kits_at(g_kitui.gen, g_kitui.page * 8); else for (int i = 0; i < 8; i++) if (kits_at(g_kitui.gen, g_kitui.page * 8 + i) == k) at = i;
    gp_focus(HT_KKIT, k, UX(24 + (at % 2) * 318 + 155), UY(160 + (at / 2) * 102 + 47));   /* the pad starts on the kit in use */
}
static void draw_kits(void) {
    char cur[64], sub[120]; kit_title(cur, sizeof cur);
    int ng = kits_genres(), now = kits_current(), any = 0;
    for (int t = 0; t < 8; t++) any |= groove_playing_g(2, t) >= 0;
    snprintf(sub, sizeof sub, "%d KITS  -  %s", kits_count(), g_8mute ? BEAT_NAME " IS MUTED" : any ? "YOU HEAR IT IN THE BEAT" : "TAP A KIT TO HEAR IT");
    dj_header("MONOLITH // DRUM KITS", cur, sub);
    dj_btn(UX(24), UY(84), UX(104), UY(64), 0, WHITE_, "< " BEAT_NAME, UF(24), HT_KCLOSE, 0, 0);
    if (g_kitui.gen >= ng) g_kitui.gen = 0;
    if (ng > 0) {
        float w = 1120.f / ng; if (w > 200) w = 200;
        for (int g = 0; g < ng; g++) dj_btn(UX(136 + g * w), UY(84), UX(w - 6), UY(64), g == g_kitui.gen, WHITE_, kits_genre_name(g), UF(ng > 8 ? 20 : 22), HT_KGEN, g, 0);
    }
    /* kits of the genre */
    int n = ng ? kits_in_genre(g_kitui.gen) : 0, pages = n > 0 ? (n + 7) / 8 : 1;
    if (g_kitui.page >= pages) g_kitui.page = pages - 1; if (g_kitui.page < 0) g_kitui.page = 0;
    for (int i = 0; i < 8; i++) {
        int x = UX(24 + (i % 2) * 318), y = UY(160 + (i / 2) * 102), w = UX(310), h = UY(94);
        int k = g_kitui.page * 8 + i < n ? kits_at(g_kitui.gen, g_kitui.page * 8 + i) : -1;
        if (k < 0) break;
        int on = k == now, part = 0; for (int s = 0; s < 8; s++) part += kits_slot(s) == k;
        if (on) { col(DJ_PK); fill(x, y, w, h); } else { dj_panel(x, y, w, h, 240); cola(WHITE_, 60); frame(x, y, w, h); }
        kit_fit(F_BOLD, UF(32), x + UX(16), y + UY(14), w - UX(32), on ? BLACK_ : WHITE_, kits_name(k));
        char s[40]; if (!on && part) snprintf(s, sizeof s, "%d IN YOUR MIX", part); else snprintf(s, sizeof s, "%d SOUNDS", kits_sounds(k));
        text(F_SEMI, UF(18), x + UX(16), y + UY(58), on ? BLACK_ : part ? DJ_PK : DJ_DIM, s);
        dj_hit(x, y, w, h, HT_KKIT, k, 0, 0);
    }
    if (!n) text(F_BOLD, UF(24), UX(40), UY(190), WHITE_, "NO KITS FOUND IN THE KITS FOLDER");
    dj_btn(UX(24), UY(570), UX(310), UY(60), now == -1, DJ_PK, "SYNTH (NO SAMPLES)", UF(22), HT_KSYN, 0, 0);
    if (pages > 1) {
        char pg[24]; snprintf(pg, sizeof pg, "%d / %d", g_kitui.page + 1, pages);
        dj_btn(UX(342), UY(570), UX(96), UY(60), 0, WHITE_, "<", UF(28), HT_KPAGE, -1, 0);
        dj_panel(UX(442), UY(570), UX(110), UY(60), 236); text_c(F_BOLD, UF(24), UX(497), UY(586), WHITE_, pg);
        dj_btn(UX(556), UY(570), UX(96), UY(60), 0, WHITE_, ">", UF(28), HT_KPAGE, 1, 0);
    }
    /* one sound per track */
    for (int t = 0; t < 8; t++) {
        int y = UY(160 + t * 58.75f), h = UY(54), k = kits_slot(t);
        int fire = groove_playing_g(2, t) >= 0 && groove_step(2, t, groove_playing_g(2, t), 0, groove_cur_step());
        dj_panel(UX(668), y, UX(588), h, 240);
        if (fire) { col(DJ_PK); fill(UX(668), y, UX(6), h); }
        text(F_BOLD, UF(22), UX(686), y + UY(14), DJ_PK, TRK8[t]);
        kit_fit(F_BOLD, UF(22), UX(800), y + UY(5), UX(300), k >= 0 ? WHITE_ : DJ_DIM, kits_slot_label(t));
        kit_fit(F_SEMI, UF(15), UX(800), y + UY(32), UX(300), DJ_DIM, k >= 0 ? kits_name(k) : "MACHINE VOICE");
        dj_hit(UX(668), y, UX(440), h, HT_KAUD, t, 0, 0);
        dj_btn(UX(1116), y, UX(68), h, 0, WHITE_, "<", UF(26), HT_KSTEP, t, -1);
        dj_btn(UX(1188), y, UX(68), h, 0, WHITE_, ">", UF(26), HT_KSTEP, t, 1);
    }
    dj_strips();
    kit_preview_tick();
}
static void kit_close(void) { g_kitui.open = 0; g_kitui.pv = 0; gp_focus(HT_KOPEN, 0, UX(1046), UY(598)); }
static int kits_touch_down(DjHit *h) {
    switch (h->kind) {
    case HT_KOPEN: kit_open(); return 1;
    case HT_KCLOSE: kit_close(); return 1;
    case HT_KGEN: g_kitui.gen = h->a; g_kitui.page = 0; return 1;
    case HT_KPAGE: g_kitui.page += h->a; return 1;
    case HT_KKIT: if (kits_load(h->a)) kit_preview(); else ui_toast("CAN'T READ THIS KIT"); return 1;
    case HT_KSYN: kits_load(-1); kit_preview(); return 1;
    case HT_KAUD: groove_audition(2, h->a, 0); return 1;
    case HT_KSTEP: kits_step(h->a, h->b); if (groove_playing_g(2, h->a) < 0) groove_audition(2, h->a, 0); return 1;
    }
    return 0;
}
