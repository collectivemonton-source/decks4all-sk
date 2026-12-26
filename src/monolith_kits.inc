/* BEATKITS_V1: the kit browser of the BEAT tab (Monton 12-25: drum kits, by genre).
 * Genres on top, the genre's kits on the left (pages of 8), the sound of each track on the right.
 * A tap loads at once: while the beat plays the change is heard in it, stopped it plays a short preview.
 * Everything is a plain target, so the pad's frame reaches it all in gamepad mode. 1280 x 720 units. */
enum { HT_KOPEN = 300, HT_KCLOSE, HT_KGEN, HT_KKIT, HT_KPAGE, HT_KSYN, HT_KAUD, HT_KSTEP, HT_LOPEN, HT_LSND, HT_LPAGE, HT_LIMP, HT_FROW, HT_FPAGE, HT_FUP, HT_FLOAD };
static struct { int open, gen, page, lpage, pv;      /* open: 1 = whole kits, 2 = the sounds of the selected track, 3 = import a file */ Uint32 pv_ms; } g_kitui;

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
    for (int l = (int)strlen(b); l > 1 && text_w(font, px, b) > w; l--) { while (l > 1 && ((unsigned char)b[l - 1] & 0xC0) == 0x80) b[--l] = 0; b[l - 1] = 0; }
    text(font, px, x, y, c, b);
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
    dj_btn(UX(24), UY(84), UX(104), UY(64), 0, WHITE_, "< BACK", UF(24), HT_KCLOSE, 0, 0);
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
/* BEATSND_V1 (Monton 12-25: "este screen es el bueno, nomás es poder cambiar el kick por la librería de kicks"):
 * the BEAT screen stays; the selected track's sound sits at the bottom right with < >, and a tap on it (or on
 * the selected track again) lays that track's library over the lower half. Tracks and steps stay in use above. */
#define LIB_N 24
static int lib_list(int t, int *out, int max) { int n = 0; for (int mine = 1; mine >= 0; mine--) for (int k = 0; k < kits_total() && n < max; k++) if (kits_mine(k) == mine && kits_has(k, t)) out[n++] = k; return n; }   /* the user's own first */
static void imp_leave(void);
static void lib_show(int t) {                   /* open on the page and the cell of the sound in use */
    int l[1024], n = lib_list(t, l, 1024), at = 0;
    for (int i = 0; i < n; i++) if (l[i] == kits_slot(t)) at = i;
    g_kitui.open = 2; g_kitui.pv = 0; g_kitui.lpage = at / LIB_N; int c = at % LIB_N;
    gp_focus(HT_LSND, n ? l[at] : -1, UX(24 + (c % 6) * 206 + 100), UY(366 + (c / 6) * 66 + 31));
}
static void lib_close(void) { g_kitui.open = 0; gp_focus(HT_LOPEN, 0, UX(1046), UY(598)); }
static void lib_track(int t, int again) {       /* a tap on a track name */
    if (g_kitui.open == 3) { imp_leave(); if (again) lib_show(t); return; }
    if (g_kitui.open == 2) { if (again) lib_close(); else { lib_show(t); gp_focus(HT_8TRK, t, UX(24 + t * 154 + 73), UY(120)); } }
    else if (again) lib_show(t);
}
static void draw_library(int t) {
    static const char *PL[8] = { "KICKS", "SNARES", "CLAPS", "HATS", "OPEN HATS", "TOMS", "COWBELLS & PERC", "808 BASSES" };
    int l[1024], n = lib_list(t, l, 1024), pages = n > 0 ? (n + LIB_N - 1) / LIB_N : 1, now = kits_slot(t);
    if (g_kitui.lpage >= pages) g_kitui.lpage = pages - 1; if (g_kitui.lpage < 0) g_kitui.lpage = 0;
    dj_panel(UX(24), UY(308), UX(pages > 1 ? 496 : 700), UY(52), 240);
    float x = UX(40) + text(F_BOLD, UF(28), UX(40), UY(316), DJ_PK, PL[t]) + UX(16);
    char b[60]; snprintf(b, sizeof b, "%d SOUNDS", n); text(F_SEMI, UF(18), x, UY(323), (Col){ 200, 200, 200, 255 }, b);
    if (pages > 1) {
        dj_btn(UX(526), UY(308), UX(60), UY(52), 0, WHITE_, "<", UF(26), HT_LPAGE, -1, 0);
        snprintf(b, sizeof b, "%d / %d", g_kitui.lpage + 1, pages); dj_panel(UX(590), UY(308), UX(70), UY(52), 236); text_c(F_BOLD, UF(20), UX(625), UY(322), WHITE_, b);
        dj_btn(UX(664), UY(308), UX(60), UY(52), 0, WHITE_, ">", UF(26), HT_LPAGE, 1, 0);
    }
    dj_btn(UX(730), UY(308), UX(170), UY(52), 0, WHITE_, "IMPORT AUDIO", UF(22), HT_LIMP, 0, 0); col(DJ_PK); frame(UX(730), UY(308), UX(170), UY(52));
    dj_btn(UX(906), UY(308), UX(110), UY(52), now < 0, DJ_PK, "SYNTH", UF(20), HT_LSND, -1, 0);
    dj_btn(UX(1022), UY(308), UX(118), UY(52), 0, WHITE_, "FULL KITS", UF(20), HT_KOPEN, 0, 0);
    dj_btn(UX(1146), UY(308), UX(110), UY(52), 0, WHITE_, "CLOSE", UF(20), HT_LOPEN, 0, 0);
    for (int i = 0; i < LIB_N && g_kitui.lpage * LIB_N + i < n; i++) {
        int k = l[g_kitui.lpage * LIB_N + i], on = k == now, cx = UX(24 + (i % 6) * 206), cy = UY(366 + (i / 6) * 66), w = UX(202), h = UY(62);
        if (on) { col(DJ_PK); fill(cx, cy, w, h); } else { dj_panel(cx, cy, w, h, 240); cola(WHITE_, 60); frame(cx, cy, w, h); }
        kit_fit(F_BOLD, UF(22), cx + UX(12), cy + UY(6), w - UX(20), on ? BLACK_ : WHITE_, kits_label(k, t));
        if (kits_mine(k)) snprintf(b, sizeof b, "MY SOUNDS"); else snprintf(b, sizeof b, "%s - %s", kits_genre_of(k), kits_name(k));
        kit_fit(F_SEMI, UF(15), cx + UX(12), cy + UY(36), w - UX(20), on ? BLACK_ : (Col){ 170, 170, 170, 255 }, b);
        dj_hit(cx, cy, w, h, HT_LSND, k, 0, 0);
    }
    if (!n) text(F_BOLD, UF(24), UX(40), UY(390), WHITE_, "NO SOUNDS FOR THIS TRACK IN THE KITS FOLDER");
}
#include "plat.h"
/* IMPORT_V1 (Monton 12-25: "le picas abrir y abres o importas un audio, en ese slot"): the computer's files,
 * in the same lower half. A tap plays the file in the track (in the running beat too) without keeping it;
 * a tap on it again, or LOAD, copies it to data/sounds and leaves it in the track. */
static struct { char dir[1024], name[1024][200], sel[1100]; uint8_t isdir[1024]; int n, page, read, cut; } g_imp;   /* dir "" = the places */
static int imp_isdir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int imp_cmp(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static void imp_place(const char *p) { if (g_imp.n < 64 && p && *p && strlen(p) < 200 && imp_isdir(p)) { snprintf(g_imp.name[g_imp.n], 200, "%s", p); g_imp.isdir[g_imp.n++] = 1; } }
static int imp_audio(const char *f) { const char *x = strrchr(f, '.'); return x && (!strcasecmp(x, ".wav") || !strcasecmp(x, ".mp3") || !strcasecmp(x, ".flac")); }
static void imp_go(const char *dir) {
    char d[1024]; snprintf(d, sizeof d, "%s", dir); for (char *p = d; *p; p++) if (*p == '\\') *p = '/';
    snprintf(g_imp.dir, sizeof g_imp.dir, "%s", d); g_imp.n = g_imp.page = 0; g_imp.sel[0] = 0; g_imp.read = 1;
    if (!d[0]) {
        const char *h = getenv("USERPROFILE"); if (!h || !*h) h = getenv("HOME");
        char p[1100], dr[26][8]; plat_music_dir(p, sizeof p); imp_place(p);
        static const char *SUB[] = { "Downloads", "Desktop", "Documents", "OneDrive" };
        if (h) for (int i = 0; i < 4; i++) { snprintf(p, sizeof p, "%s/%s", h, SUB[i]); imp_place(p); }
        if (h) imp_place(h);
        int m = plat_drives(dr, 26); for (int i = 0; i < m; i++) imp_place(dr[i]);
        if (!m) imp_place("/");
        return;
    }
    static char fo[1024][200], fi[1024][200]; int a = 0, b = 0;
    DIR *o = opendir(d); struct dirent *e;
    while (o && (e = readdir(o))) {
        if (e->d_name[0] == '.' || e->d_name[0] == '$' || strlen(e->d_name) >= 200) continue;
        if (imp_audio(e->d_name)) { if (b < 1024) strcpy(fi[b++], e->d_name); continue; }
        char p[1300]; snprintf(p, sizeof p, "%s/%s", d, e->d_name); if (a < 1024 && imp_isdir(p)) strcpy(fo[a++], e->d_name);
    }
    if (o) closedir(o);
    qsort(fo, a, 200, imp_cmp); qsort(fi, b, 200, imp_cmp);
    if (b > 512) { if (a > 512) a = 512; } else if (a > 1024 - b) a = 1024 - b;
    for (int i = 0; i < a; i++) { strcpy(g_imp.name[g_imp.n], fo[i]); g_imp.isdir[g_imp.n++] = 1; }
    for (int i = 0; i < b && g_imp.n < 1024; i++) { strcpy(g_imp.name[g_imp.n], fi[i]); g_imp.isdir[g_imp.n++] = 0; }
}
static void imp_path(int i, char *p, int n) {
    int l = (int)strlen(g_imp.dir);
    if (!l) snprintf(p, n, "%s", g_imp.name[i]); else snprintf(p, n, "%s%s%s", g_imp.dir, g_imp.dir[l - 1] == '/' ? "" : "/", g_imp.name[i]);
}
static void imp_focus(void) { gp_focus(g_imp.n ? HT_FROW : HT_FUP, 0, UX(g_imp.n ? 124 : 69), UY(g_imp.n ? 397 : 334)); }
static void imp_show(void) { g_kitui.open = 3; if (!g_imp.read) imp_go(""); else { char d[1024]; int p = g_imp.page; snprintf(d, sizeof d, "%s", g_imp.dir); imp_go(d); g_imp.page = p; } imp_focus(); }
static void imp_leave(void) { kits_try_end(); g_imp.sel[0] = 0; }
static void imp_up(void) {                      /* a folder up; above a drive or home: the places; from there back to the library */
    imp_leave();
    if (!g_imp.dir[0]) { lib_show(g_8trk); return; }
    char d[1024]; snprintf(d, sizeof d, "%s", g_imp.dir); size_t l = strlen(d); if (l > 1 && d[l - 1] == '/') d[--l] = 0;
    char *s = strrchr(d, '/');
    if (!s || l <= 1) d[0] = 0; else if (s == d) s[1] = 0; else { *s = 0; if (s[-1] == ':') strcpy(s, "/"); }
    imp_go(d); imp_focus();
}
static void imp_keep(void) {
    int cut = g_imp.cut;
    if (kits_import()) { g_imp.sel[0] = 0; ui_toast(cut ? "LOADED INTO %s  (FIRST 6 SECONDS)" : "LOADED INTO %s", TRK8[g_8trk]); lib_show(g_8trk); }
    else ui_toast("CAN'T SAVE THIS SOUND");
}
static void imp_tap(int i) {
    if (i < 0 || i >= g_imp.n) return;
    char p[1100]; imp_path(i, p, sizeof p);
    if (g_imp.isdir[i]) { imp_leave(); imp_go(p); imp_focus(); return; }
    if (!strcmp(p, g_imp.sel)) { imp_keep(); return; }
    int r = kits_try(g_8trk, p);
    if (!r) { ui_toast("CAN'T READ THIS FILE"); return; }
    snprintf(g_imp.sel, sizeof g_imp.sel, "%s", p); g_imp.cut = r == 2;
    if (groove_playing_g(2, g_8trk) < 0) groove_audition(2, g_8trk, 0);
}
static void draw_import(int t) {
    int pages = g_imp.n > 0 ? (g_imp.n + LIB_N - 1) / LIB_N : 1; char b[80];
    if (g_imp.page >= pages) g_imp.page = pages - 1; if (g_imp.page < 0) g_imp.page = 0;
    dj_btn(UX(24), UY(308), UX(90), UY(52), 0, WHITE_, "< UP", UF(22), HT_FUP, 0, 0);
    dj_panel(UX(118), UY(308), UX(pages > 1 ? 562 : 760), UY(52), 240);
    snprintf(b, sizeof b, "IMPORT INTO %s  -  TAP: HEAR IT   AGAIN: LOAD IT", TRK8[t]); text(F_SEMI, UF(15), UX(130), UY(313), DJ_PK, b);
    const char *d = g_imp.dir[0] ? g_imp.dir : "CHOOSE A PLACE"; float mw = UX(pages > 1 ? 540 : 736);
    while (text_w(F_BOLD, UF(20), d) > mw && *d) { d++; while (((unsigned char)*d & 0xC0) == 0x80) d++; }      /* the end of a long path matters most */
    text(F_BOLD, UF(20), UX(130), UY(332), WHITE_, d);
    if (pages > 1) {
        dj_btn(UX(686), UY(308), UX(60), UY(52), 0, WHITE_, "<", UF(26), HT_FPAGE, -1, 0);
        snprintf(b, sizeof b, "%d / %d", g_imp.page + 1, pages); dj_panel(UX(750), UY(308), UX(64), UY(52), 236); text_c(F_BOLD, UF(19), UX(782), UY(322), WHITE_, b);
        dj_btn(UX(818), UY(308), UX(60), UY(52), 0, WHITE_, ">", UF(26), HT_FPAGE, 1, 0);
    }
    snprintf(b, sizeof b, "LOAD INTO %s", TRK8[t]);
    if (g_imp.sel[0]) dj_btn(UX(884), UY(308), UX(236), UY(52), 1, DJ_PK, b, UF(21), HT_FLOAD, 0, 0);
    else { dj_panel(UX(884), UY(308), UX(236), UY(52), 236); text_c(F_BOLD, UF(21), UX(1002), UY(321), DJ_DIM, b); }
    dj_btn(UX(1126), UY(308), UX(130), UY(52), 0, WHITE_, "LIBRARY", UF(21), HT_LOPEN, 0, 0);
    for (int i = 0; i < LIB_N && g_imp.page * LIB_N + i < g_imp.n; i++) {
        int k = g_imp.page * LIB_N + i, cx = UX(24 + (i % 6) * 206), cy = UY(366 + (i / 6) * 66), w = UX(202), h = UY(62);
        char p[1300]; imp_path(k, p, sizeof p); int on = g_imp.sel[0] && !strcmp(p, g_imp.sel);
        if (on) { col(DJ_PK); fill(cx, cy, w, h); } else { dj_panel(cx, cy, w, h, 240); cola(WHITE_, g_imp.isdir[k] ? 120 : 60); frame(cx, cy, w, h); }
        const char *nm = g_imp.name[k], *s = strrchr(nm, '/'); if (!g_imp.dir[0] && s && s[1]) nm = s + 1;
        kit_fit(F_BOLD, UF(20), cx + UX(12), cy + UY(8), w - UX(20), on ? BLACK_ : WHITE_, nm);
        const char *x = strrchr(nm, '.');
        kit_fit(F_SEMI, UF(15), cx + UX(12), cy + UY(36), w - UX(20), on ? BLACK_ : g_imp.isdir[k] ? DJ_OR : (Col){ 170, 170, 170, 255 }, g_imp.isdir[k] ? "FOLDER" : on ? "TAP AGAIN TO LOAD" : x ? x + 1 : "");
        dj_hit(cx, cy, w, h, HT_FROW, k, 0, 0);
    }
    if (!g_imp.n) text(F_BOLD, UF(24), UX(40), UY(390), WHITE_, "NO WAV, MP3 OR FLAC FILES HERE");
}
/* the selected track's sound, bottom right of the BEAT screen */
static void snd_button(int t, int x, int y, int w, int h) {
    int bw = UX(62); char b[48];
    dj_btn(x, y, bw, h, 0, WHITE_, "<", UF(28), HT_KSTEP, t, -1);
    dj_btn(x + w - bw, y, bw, h, 0, WHITE_, ">", UF(28), HT_KSTEP, t, 1);
    int mx = x + bw + UX(4), mw = w - 2 * (bw + UX(4));
    dj_panel(mx, y, mw, h, 240); col(DJ_PK); frame(mx, y, mw, h); frame(mx + 1, y + 1, mw - 2, h - 2);
    snprintf(b, sizeof b, "%s SOUND", TRK8[t]); text(F_SEMI, UF(15), mx + UX(14), y + UY(7), DJ_PK, b);
    text_r(F_BOLD, UF(22), mx + mw - UX(14), y + h / 2.f - UF(22) * .62f, DJ_PK, "OPEN");
    kit_fit(F_BOLD, UF(25), mx + UX(14), y + UY(27), mw - UX(90), WHITE_, kits_slot_label(t));
    dj_hit(mx, y, mw, h, HT_LOPEN, 0, 0, 0);
}
static void kit_close(void) { lib_show(g_8trk); }      /* back to the library it was opened from */
static int kits_touch_down(DjHit *h) {
    switch (h->kind) {
    case HT_KOPEN: kit_open(); return 1;
    case HT_KCLOSE: kit_close(); return 1;
    case HT_LIMP: imp_show(); return 1;
    case HT_FROW: imp_tap(h->a); return 1;
    case HT_FPAGE: g_imp.page += h->a; return 1;
    case HT_FUP: imp_up(); return 1;
    case HT_FLOAD: imp_keep(); return 1;
    case HT_LOPEN: if (g_kitui.open == 3) { imp_leave(); lib_show(g_8trk); } else if (g_kitui.open == 2) lib_close(); else lib_show(g_8trk); return 1;
    case HT_LPAGE: g_kitui.lpage += h->a; return 1;
    case HT_LSND: if (!kits_set(g_8trk, h->a)) ui_toast("CAN'T READ THIS SOUND"); else if (groove_playing_g(2, g_8trk) < 0) groove_audition(2, g_8trk, 0); return 1;
    case HT_KGEN: g_kitui.gen = h->a; g_kitui.page = 0; return 1;
    case HT_KPAGE: g_kitui.page += h->a; return 1;
    case HT_KKIT: if (kits_load(h->a)) kit_preview(); else ui_toast("CAN'T READ THIS KIT"); return 1;
    case HT_KSYN: kits_load(-1); kit_preview(); return 1;
    case HT_KAUD: groove_audition(2, h->a, 0); return 1;
    case HT_KSTEP: kits_step(h->a, h->b); if (groove_playing_g(2, h->a) < 0) groove_audition(2, h->a, 0); return 1;
    }
    return 0;
}
