/* ROOM_V1: the ROOM panel, opened from the MONOLITH name in the corner. Included by monolith_tabs.inc.
 * HOST A ROOM (a 4-digit password) or JOIN A ROOM (the list, then the password). Digits only and big
 * targets: it has to work by touch, with the pad and by looking. */
enum { RA_CLOSE, RA_HOST, RA_JOIN, RA_PICK, RA_KEY, RA_DEL, RA_GO, RA_LEAVE, RA_BACK, RA_SOUND, RA_PHONES };
enum { RS_MENU, RS_HOSTPW, RS_LIST, RS_JOINPW };
static struct { int step, pick, seen; char pw[5]; } g_rm;
static void room_at(int x, int y) { g_gp.has = 1; g_gp.kind = -1; g_gp.fx = UX(x); g_gp.fy = UY(y); }   /* the pad's frame goes to what comes next, never to the X */
static void room_open(void) { g_room_open = 1; g_rm.step = RS_MENU; room_at(440, 300); }
static void room_shut(void) { g_room_open = 0; if (room_role() == ROOM_LOOK) room_look(0); }
static void room_back(void) {
    int in = room_role() == ROOM_HOST || room_role() == ROOM_GUEST;
    if (in || g_rm.step == RS_MENU) { room_shut(); return; }
    if (g_rm.step == RS_JOINPW) { room_look(1); g_rm.step = RS_LIST; g_rm.seen = 0; return; }
    room_look(0); g_rm.step = RS_MENU;
}
static void room_tap(int act, int n) {
    size_t l = strlen(g_rm.pw);
    switch (act) {
    case RA_CLOSE: room_shut(); return;
    case RA_BACK: room_back(); return;
    case RA_HOST: snprintf(g_rm.pw, sizeof g_rm.pw, "%04d", (int)((SDL_GetPerformanceCounter() / 7) % 10000)); g_rm.step = RS_HOSTPW; room_at(320, 440); return;
    case RA_JOIN: g_rm.pw[0] = 0; g_rm.step = RS_LIST; room_look(1); g_rm.seen = 0; room_at(320, 654); return;
    case RA_PICK: g_rm.pick = n; g_rm.pw[0] = 0; g_rm.step = RS_JOINPW; room_at(720, 240); return;
    case RA_KEY: if (l == 4) l = 0; g_rm.pw[l] = (char)('0' + n); g_rm.pw[l + 1] = 0; if (l == 3) room_at(320, 440); return;
    case RA_DEL: if (l) g_rm.pw[l - 1] = 0; return;
    case RA_GO:
        if (l < 4) { ui_toast("THE PASSWORD HAS 4 DIGITS"); return; }
        if (g_rm.step == RS_HOSTPW) room_host(g_rm.pw); else room_join(g_rm.pick, g_rm.pw);
        return;
    case RA_SOUND: room_sound_set(!room_sound()); return;
    case RA_PHONES: g_eng.pfl[n] = !g_eng.pfl[n]; return;
    case RA_LEAVE: room_leave(); g_rm.step = RS_MENU; return;
    }
}
static void room_keypad(const char *head, const char *go) {
    text(F_BOLD, UF(26), UX(120), UY(200), WHITE_, head);
    for (int i = 0; i < 4; i++) {
        int x = UX(120 + 104 * i), on = i < (int)strlen(g_rm.pw); char d[2] = { on ? g_rm.pw[i] : 0, 0 };
        cola(BLACK_, 255); fill(x, UY(244), UX(92), UY(116)); cola(on ? WHITE_ : DJ_DIM, 255); frame(x, UY(244), UX(92), UY(116)); frame(x + 1, UY(244) + 1, UX(92) - 2, UY(116) - 2);
        if (on) text_c(F_BOLD, UF(64), x + UX(46), UY(262), WHITE_, d);
    }
    dj_btn(UX(120), UY(392), UX(404), UY(96), 1, MONO_OR, go, UF(30), HT_ROOM, RA_GO, 0);
    dj_btn(UX(120), UY(504), UX(404), UY(72), 0, WHITE_, "BACK", UF(24), HT_ROOM, RA_BACK, 0);
    for (int i = 0; i < 12; i++) {
        static const char *K[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "0", "" }; if (!K[i][0]) continue;
        dj_btn(UX(640 + 172 * (i % 3)), UY(196 + 98 * (i / 3)), UX(160), UY(86), 0, WHITE_, K[i], UF(i == 9 ? 26 : 38), HT_ROOM, i == 9 ? RA_DEL : RA_KEY, i == 9 ? 0 : i == 10 ? 0 : i + 1);
    }
}
static void draw_room(void) {
    char s[120]; int role = room_role();
    static int was; if (role != was) { was = role; if (role == ROOM_HOST || role == ROOM_GUEST) room_at(758, 562); }   /* PLAY, not LEAVE */
    dj_panel(UX(24), UY(84), UX(1232), UY(612), 246);
    col(MONO_OR); fill(UX(24), UY(84), UX(1232), UY(4));
    text(F_BOLD, UF(40), UX(56), UY(108), WHITE_, "ROOM");
    dj_btn(UX(1172), UY(100), UX(68), UY(68), 0, WHITE_, "X", UF(30), HT_ROOM, RA_CLOSE, 0);
    const char *err = room_error();
    if (role == ROOM_HOST) {
        snprintf(s, sizeof s, "YOU HOST THIS ROOM: %s", room_name()); text(F_BOLD, UF(28), UX(120), UY(196), WHITE_, s);
        text(F_SEMI, UF(22), UX(120), UY(250), DJ_DIM, "PASSWORD"); text(F_BOLD, UF(96), UX(120), UY(272), MONO_OR, room_pass());
        text(F_SEMI, UF(20), UX(120), UY(410), WHITE_, "ON THE OTHER DEVICE, SAME WI-FI:"); text(F_SEMI, UF(20), UX(120), UY(438), WHITE_, "SEARCH, ROOM, JOIN A ROOM");
        text(F_SEMI, UF(22), UX(700), UY(250), DJ_DIM, "PLAYERS");
        int n = room_people(); if (!n) text(F_SEMI, UF(24), UX(700), UY(290), DJ_DIM, "WAITING...");
        for (int i = 0; i < n; i++) text(F_BOLD, UF(28), UX(700), UY(286 + 44 * i), WHITE_, room_person(i));
        dj_btn(UX(120), UY(520), UX(404), UY(84), 0, WHITE_, "CLOSE ROOM", UF(26), HT_ROOM, RA_LEAVE, 0);
        dj_btn(UX(556), UY(520), UX(404), UY(84), 1, MONO_OR, "PLAY", UF(28), HT_ROOM, RA_CLOSE, 0);
        return;
    }
    if (role == ROOM_GUEST) {
        snprintf(s, sizeof s, "YOU ARE IN THE ROOM OF %s", room_person(0)); text(F_BOLD, UF(28), UX(120), UY(196), WHITE_, s);
        int ms = room_ping(); if (ms >= 0) { snprintf(s, sizeof s, "PING %d MS", ms); text_r(F_BOLD, UF(28), UX(1136), UY(196), MONO_OR, s); }
        text(F_SEMI, UF(22), UX(120), UY(236), DJ_DIM, "THE CROWD HEARS THE HOST. THIS DEVICE IS YOUR HEADPHONES.");
        dj_btn(UX(120), UY(280), UX(404), UY(84), room_sound(), MONO_OR, room_sound() ? "SOUND HERE: ON" : "SOUND HERE: OFF", UF(26), HT_ROOM, RA_SOUND, 0);
        int sm = room_sound_ms(); if (sm >= 0) snprintf(s, sizeof s, "%d MS BEHIND THE HOST", sm); else snprintf(s, sizeof s, "NO SOUND FROM THE HOST YET. IT NEEDS THIS VERSION TOO.");
        if (room_sound()) {
            text(F_SEMI, UF(20), UX(556), UY(310), DJ_DIM, s);
            for (int k = 0; k < 2; k++) dj_btn(UX(120 + 208 * k), UY(388), UX(196), UY(112), g_eng.pfl[k], WHITE_, k ? "PHONES R" : "PHONES L", UF(26), HT_ROOM, RA_PHONES, k);
            dj_slider(UX(556), UY(388), UX(404), UY(112), "CUE / MAIN MIX", g_set.cue_mix / 100.f, NULL, HT_AMIX, 0);
        }
        dj_btn(UX(120), UY(520), UX(404), UY(84), 0, WHITE_, "LEAVE", UF(26), HT_ROOM, RA_LEAVE, 0);
        dj_btn(UX(556), UY(520), UX(404), UY(84), 1, MONO_OR, "PLAY", UF(28), HT_ROOM, RA_CLOSE, 0);
        return;
    }
    if (err[0]) text(F_BOLD, UF(22), UX(220), UY(122), DJ_PK, err);
    if (role == ROOM_JOINING) { text_c(F_BOLD, UF(34), UX(640), UY(330), WHITE_, "CONNECTING..."); dj_btn(UX(438), UY(520), UX(404), UY(84), 0, WHITE_, "CANCEL", UF(26), HT_ROOM, RA_LEAVE, 0); return; }
    if (g_rm.step == RS_HOSTPW) { room_keypad("PASSWORD FOR YOUR ROOM", "OPEN ROOM"); return; }
    if (g_rm.step == RS_JOINPW) { snprintf(s, sizeof s, "PASSWORD OF %s", room_found_name(g_rm.pick)); room_keypad(s, "JOIN"); return; }
    if (g_rm.step == RS_LIST) {
        int n = room_found(); if (n > 5) n = 5; if (n && !g_rm.seen) { g_rm.seen = 1; room_at(640, 270); }
        text(F_SEMI, UF(22), UX(120), UY(196), DJ_DIM, n ? "ROOMS ON THIS WI-FI" : "LOOKING FOR ROOMS ON THIS WI-FI...");
        for (int i = 0; i < n; i++) {
            dj_btn(UX(120), UY(236 + 76 * i), UX(1040), UY(66), 0, WHITE_, NULL, 0, HT_ROOM, RA_PICK, i);
            text(F_BOLD, UF(28), UX(144), UY(252 + 76 * i), WHITE_, room_found_name(i));
            snprintf(s, sizeof s, "%d PLAYING", room_found_people(i) + 1); text_r(F_SEMI, UF(20), UX(1136), UY(258 + 76 * i), DJ_DIM, s);
        }
        dj_btn(UX(120), UY(624), UX(404), UY(60), 0, WHITE_, "BACK", UF(24), HT_ROOM, RA_BACK, 0); return;
    }
    text(F_SEMI, UF(24), UX(120), UY(196), WHITE_, "MIX THE SAME SET FROM TWO DEVICES ON THE SAME WI-FI.");
    dj_btn(UX(120), UY(260), UX(500), UY(220), 1, MONO_OR, "HOST A ROOM", UF(38), HT_ROOM, RA_HOST, 0);
    dj_btn(UX(660), UY(260), UX(500), UY(220), 1, WHITE_, "JOIN A ROOM", UF(38), HT_ROOM, RA_JOIN, 0);
    text(F_SEMI, UF(20), UX(120), UY(500), DJ_DIM, "THIS DEVICE PLAYS THE MUSIC"); text(F_SEMI, UF(20), UX(660), UY(500), DJ_DIM, "YOU PLAY ON ANOTHER DEVICE'S DECKS");
}
/* what each one is touching: here it is told to the others, and theirs is drawn as a frame with the name */
static DjHit g_rm_hit; static Uint32 g_rm_ms;
static void room_touched(const DjHit *h) { g_rm_hit = *h; g_rm_ms = SDL_GetTicks() | 1; }
static void room_marks(void) {
    if (room_role() != ROOM_HOST && room_role() != ROOM_GUEST) return;
    RoomFocus f; memset(&f, 0, sizeof f); f.kind = -1; f.tab = g_mono_tab;
    int gi = g_gp.on && g_gp.has && g_gp.ms && SDL_GetTicks() - g_gp.ms < 6000 ? gp_find() : -1;
    const DjHit *h = g_rm_ms && (g_djdrag.kind >= 0 || SDL_GetTicks() - g_rm_ms < 900) ? &g_rm_hit : gi >= 0 ? &g_djhit[gi] : NULL;
    if (h && h->kind != HT_ROOM) { f.kind = h->kind; f.a = h->a; f.b = h->b; f.c = h->c; f.edit = g_gp.edit; }
    room_focus_set(&f);
    const RoomFocus *o;
    for (int i = 0; (o = room_focus(i)); i++) {
        if (o->kind < 0 || o->tab != g_mono_tab) continue;
        for (int k = 0; k < g_ndjhit; k++) {
            DjHit *q = &g_djhit[k]; if (q->kind != o->kind || q->a != o->a || q->b != o->b || q->c != o->c) continue;
            Col c = { 0, 224, 255, 255 }; col(c); for (int z = 0; z < UX(3) + 1; z++) frame(q->x - z, q->y - z, q->w + 2 * z, q->h + 2 * z);
            char n[12]; snprintf(n, sizeof n, "%s", room_person(i)); int w = (int)text_w(F_BOLD, UF(15), n) + UX(10), y = q->y > UY(90) ? q->y - UY(22) : q->y + q->h;
            fill(q->x, y, w, UY(22)); text(F_BOLD, UF(15), q->x + UX(5), y + UY(3), BLACK_, n); break;
        }
    }
}
