/* TABS_V1: the SEARCH, LIVE, 808 and SAMPLER tabs, included by ui.c after
 * monolith_dj.inc (uses its helpers). 1280 x 720 layout units, English UI,
 * big touch targets (72 units or more), the live visual behind everything.
 * Designs: monolith-dj/ux/v7 (v7_05 LIVE, v7_07 SAMPLER, v7_08 808, v7_12 SEARCH).
 * SAMPLER is drawn only: its sound engine comes in a later version. */

#include <dirent.h>
#include <sys/stat.h>
#include <ctype.h>

static void mono_controls_show(void);
static const Col DJ_OR = { 255, 106, 31, 255 }, DJ_DIM = { 150, 146, 156, 255 };

/* ---- shared: header and the two deck strips at the bottom -------------- */
static void dj_header(const char *label, const char *title, const char *sub) {
    dj_panel(UX(24), UY(4), UX(520), UY(72), 236);
    col(WHITE_); fill(UX(24), UY(4), UX(5), UY(72));
    text(F_SEMI, UF(15), UX(42), UY(7), (Col){ 200, 200, 200, 255 }, label);
    text_fit(F_BOLD, UF(30), UX(42), UY(22), UX(490), WHITE_, title);
    if (sub && sub[0]) text_fit(F_SEMI, UF(16), UX(42), UY(55), UX(490), (Col){ 200, 200, 200, 255 }, sub);
}

static void dj_strip(int k, int y, int h) {
    const Deck *d = &g_eng.deck[k];
    Col dc = k ? DJ_R : DJ_L;
    dj_panel(0, y, SCREEN_W, h, 230);
    col(dc); fill(0, y, UX(6), h);
    text(F_BOLD, UF(24), UX(14), y + h / 2.f - UF(24) * 0.62f, WHITE_, k ? "R" : "L");
    const Track *t = d->track;
    int x = UX(44), w = SCREEN_W - x;
    if (!t || !t->wave) { text(F_SEMI, UF(18), x + UX(10), y + h / 2.f - UF(18) * 0.6f, DJ_DIM, "NO TRACK"); return; }
    int cols = atomic_load(&((Track *)t)->wave_cols);
    if (cols <= 0) return;
    double pos = g_disp[k];
    double span = deck_has_grid(d) ? 32 * 60.0 / t->bpm : 16.0, spp = span / w;
    static SDL_Rect r[2048]; int n = 0, cy = y + h / 2;
    for (int i = 0; i < w && n < 2048; i += 2) {
        int c = (int)((pos + (i - w / 2) * spp) * WAVE_CPS);
        if (c < 0 || c >= cols) continue;
        const uint8_t *m = t->wave + c * NBANDS;
        int v = m[BAND_LOW] > m[BAND_MID] ? m[BAND_LOW] : m[BAND_MID]; if (m[BAND_HIGH] > v) v = m[BAND_HIGH];
        float g = t->wave_gain > 0 ? t->wave_gain : 1.f;
        int a = (int)(v * g * (h / 2 - 3) / 255.f); if (a > h / 2 - 2) a = h / 2 - 2;
        r[n++] = (SDL_Rect){ x + i, cy - a, 1, 2 * a + 1 };
    }
    cola(DJ_PK, d->playing ? 220 : 120); SDL_RenderFillRects(R, r, n);
    if (deck_has_grid(d)) {
        double per = 60.0 / t->bpm;
        long k0 = (long)ceil((pos - span / 2 - t->first_beat) / per), k1 = (long)floor((pos + span / 2 - t->first_beat) / per);
        for (long b = k0; b <= k1; b++) if ((b % 4 + 4) % 4 == 0) { cola(WHITE_, 70); fill(x + w / 2 + (int)((t->first_beat + b * per - pos) / spp), y, 1, h); }
    }
    col(WHITE_); fill(x + w / 2 - 1, y, 2, h);
    char title[200]; mono_upper(title, sizeof title, t->title[0] ? t->title : "UNTITLED");
    float tw = text_w(F_BOLD, UF(17), title); if (tw > UX(420)) tw = UX(420);
    cola(BLACK_, 190); fill(x + UX(6), y + UY(3), (int)tw + UX(12), UF(17) + UY(4));
    text_fit(F_BOLD, UF(17), x + UX(12), y + UY(4), UX(420), WHITE_, title);
}
static void dj_strips(void) { dj_strip(0, UY(640), UY(40)); dj_strip(1, UY(680), UY(40)); }

/* a big button: filled when on */
static void dj_btn(int x, int y, int w, int h, int on, Col oc, const char *label, int px, int kind, int a, int b) {
    if (on) { col(oc); fill(x, y, w, h); } else { cola(BLACK_, 236); fill(x, y, w, h); cola(WHITE_, 40); frame(x, y, w, h); }
    if (label) text_c(F_BOLD, px, x + w / 2.f, y + h / 2.f - px * 0.62f, on ? BLACK_ : WHITE_, label);
    if (kind >= 0) dj_hit(x, y, w, h, kind, a, b, 0);
}

/* a labelled slider (0..1) with its value 0-100 */
static void dj_slider(int x, int y, int w, int h, const char *label, float v, const char *vtxt, int kind, int a) {
    dj_panel(x, y, w, h, 236);
    text(F_BOLD, UF(22), x + UX(16), y + UY(8), WHITE_, label);
    char nb[16]; if (!vtxt) { snprintf(nb, sizeof nb, "%d", (int)lroundf(v * 100)); vtxt = nb; }
    text_r(F_BOLD, UF(22), x + w - UX(16), y + UY(8), DJ_PK, vtxt);
    int rx = x + UX(16), rw = w - UX(32), ry = y + h - UY(22);
    cola(WHITE_, 60); fill(rx, ry, rw, UY(5));
    col(DJ_PK); fill(rx, ry, (int)(v * rw), UY(5));
    col(DJ_PK); fill(rx + (int)(v * (rw - UX(12))), ry - UY(12), UX(12), UY(29));
    dj_hit(x, y, w, h, kind, a, 0, 0);
    if (kind == g_djdrag.kind && g_djdrag.a == a) { g_djdrag.x = rx; g_djdrag.w = rw; }
}

/* ====================================================================
 *  SEARCH
 * ==================================================================== */
enum { HT_SMODE = 40, HT_SROW, HT_SBTN, HT_SBAR, HT_SKEY, HT_LPAD, HT_FXPAD, HT_HDECK, HT_HGEST, HT_HSIZE, HT_HAUTO,
       HT_8TRK, HT_8STEP, HT_8ACC, HT_8GRID, HT_8SL, HT_8PAT, HT_8VAR, HT_8MUTE, HT_8CLR, HT_SMAC, HT_SPART, HT_SMOD };
enum { SM_SONGS, SM_FOLDERS, SM_SETS, SM_SETTRACKS };
enum { SB_L, SB_R, SB_OPEN, SB_ADD, SB_PLAYSET, SB_BACK, SB_KEYS, SB_CLEARQ, SB_SOULSEEK, SB_SETTINGS };

typedef struct { char *path; char *disp; char *sub; char *low; } SIdx;
typedef struct { SIdx *e; int n, cap; _Atomic int done; _Atomic int count; int started; SDL_mutex *mu; } SxList;
static SxList g_sx_own, g_sx_room, *g_sxp = &g_sx_own;     /* ROOM_V1: a guest searches the host's songs */
#define g_sx (*g_sxp)
static char g_sx_extra[1024];                              /* ADD SONGS: the folder they went to */
static struct {
    int mode, set, sel, kb;
    float scroll, scroll0; int dy0, moved;
    char q[64];
    int *f; int nf, capf; unsigned sig;        /* filtered rows */
    Uint32 clear_at;
} g_ss = { SM_SONGS, -1, 0, 0, 0, 0, 0, 0, "", NULL, 0, 0, 0, 0 };

static int sx_audio(const char *n) {
    const char *d = strrchr(n, '.'); if (!d) return 0;
    static const char *E[] = { ".mp3", ".flac", ".wav", ".ogg", ".m4a", ".aif", ".aiff", ".opus", ".aac", NULL };
    for (int i = 0; E[i]; i++) if (!strcasecmp(d, E[i])) return 1;
    return 0;
}
static char *sx_dup(const char *s) { size_t l = strlen(s); char *p = malloc(l + 1); memcpy(p, s, l + 1); return p; }
static void sx_add(SxList *L, const char *path, const char *name, const char *folder) {
    char disp[300]; snprintf(disp, sizeof disp, "%s", name);
    char *dot = strrchr(disp, '.'); if (dot) *dot = 0;
    char low[700]; snprintf(low, sizeof low, "%s %s", disp, folder);
    for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
    SDL_LockMutex(L->mu);
    if (L->n == L->cap) { int c = L->cap ? L->cap * 2 : 1024; SIdx *ne = realloc(L->e, c * sizeof *ne); if (!ne) { SDL_UnlockMutex(L->mu); return; } L->e = ne; L->cap = c; }
    L->e[L->n++] = (SIdx){ sx_dup(path), sx_dup(disp), sx_dup(folder), sx_dup(low) };
    SDL_UnlockMutex(L->mu);
    atomic_store(&L->count, L->n);
}
static void sx_walk(SxList *L, const char *dir, int depth) {
    if (depth > 8 || L->n > 60000) return;
    DIR *d = opendir(dir); if (!d) return;
    const char *fs1 = strrchr(dir, '/'), *fs2 = strrchr(dir, '\\'), *fs = fs1 > fs2 ? fs1 : fs2;
    const char *folder = fs ? fs + 1 : dir;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.' || de->d_name[0] == '$') continue;
        char p[1024]; snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        struct stat st; if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (!strstr(de->d_name, ".stems")) sx_walk(L, p, depth + 1); }
        else if (S_ISREG(st.st_mode) && st.st_size > 1024 && sx_audio(de->d_name)) sx_add(L, p, de->d_name, folder);
    }
    closedir(d);
}
static int sx_cmp(const void *a, const void *b) { return strcasecmp(((const SIdx *)a)->disp, ((const SIdx *)b)->disp); }
static SxList *g_sx_new; static _Atomic int g_sx_ready;    /* a list read again, waiting for the screen to take it */
static int sx_thread(void *u) {
    SxList *L = u;
    const char *root = getenv("OD2_MUSIC");
    if (!root || !root[0]) root = g_lib.root;
    char r[1024]; snprintf(r, sizeof r, "%s", root);
    sx_walk(L, r, 0);
    const char *two = getenv("OD2_MUSIC2");                /* TWOROOTS_V1: a phone has two music folders, its own and the app's */
    if (!two || !two[0]) two = g_sx_extra;
    if (two[0] && strncmp(two, r, strlen(r))) sx_walk(L, two, 0);
    SDL_LockMutex(L->mu); if (L->n) qsort(L->e, L->n, sizeof *L->e, sx_cmp); SDL_UnlockMutex(L->mu);
    atomic_store(&L->done, 1); if (L != &g_sx_own) atomic_store(&g_sx_ready, 1);
    return 0;
}
static void sx_run(SxList *L) {
    L->started = 1; L->mu = SDL_CreateMutex();
    SDL_Thread *t = SDL_CreateThread(sx_thread, "msearch", L);
    if (t) SDL_DetachThread(t); else sx_thread(L);
}
static void sx_start(void) { if (!g_sx.started) sx_run(&g_sx); }
static void sx_empty(SxList *L) {
    for (int i = 0; i < L->n; i++) { free(L->e[i].path); free(L->e[i].disp); free(L->e[i].sub); free(L->e[i].low); }
    free(L->e); L->e = NULL; L->n = L->cap = 0; atomic_store(&L->count, 0);
}
static void sx_take(void) {                                /* UI thread */
    if (!atomic_load(&g_sx_ready) || !atomic_load(&g_sx_own.done)) return;
    SxList *N = g_sx_new; sx_empty(&g_sx_own); g_sx_own.e = N->e; g_sx_own.n = N->n; g_sx_own.cap = N->cap; atomic_store(&g_sx_own.count, N->n);
    SDL_DestroyMutex(N->mu); free(N); g_sx_new = NULL; atomic_store(&g_sx_ready, 0); g_ss.sig = 0; room_lib_changed();
}
void mono_sx_rescan(const char *dir) {                     /* songs were added: look again */
    snprintf(g_sx_extra, sizeof g_sx_extra, "%s", dir ? dir : "");
    if (!g_sx_own.started || g_sx_new) return;
    if ((g_sx_new = calloc(1, sizeof *g_sx_new))) sx_run(g_sx_new);
}
/* ROOM_V1 */
int mono_sx_ready(void) { if (!g_sx_own.started) sx_run(&g_sx_own); sx_take(); return atomic_load(&g_sx_own.done); }
int mono_sx_get(int i, const char **path, const char **disp, const char **sub) {
    if (!atomic_load(&g_sx_own.done) || i < 0 || i >= g_sx_own.n) return 0;
    SIdx *e = &g_sx_own.e[i]; *path = e->path; *disp = e->disp; *sub = e->sub; return 1;
}
void mono_sx_room(int on) {
    if (!g_sx_room.mu) g_sx_room.mu = SDL_CreateMutex();
    sx_empty(&g_sx_room); g_sx_room.started = 1; atomic_store(&g_sx_room.done, 1);
    g_sxp = on ? &g_sx_room : &g_sx_own; if (on) g_ss.mode = SM_SONGS; g_ss.sig = 0; g_ss.nf = 0; g_ss.sel = 0; g_ss.scroll = 0; g_ss.q[0] = 0;
}
void mono_sx_room_add(int i, const char *disp, const char *sub) {
    char p[32], d[204]; snprintf(p, sizeof p, "room:%d", i); snprintf(d, sizeof d, "%s.x", disp); sx_add(&g_sx_room, p, d, sub);     /* sx_add takes a file name */
}

static int sq_match(const char *low, const char *q) {   /* every word of q is in low */
    char w[64]; const char *p = q;
    while (*p) {
        while (*p == ' ') p++;
        int n = 0; while (p[n] && p[n] != ' ' && n < 63) { w[n] = (char)tolower((unsigned char)p[n]); n++; }
        w[n] = 0; p += n;
        if (n && !strstr(low, w)) return 0;
    }
    return 1;
}
static int sq_match_s(const char *a, const char *b, const char *q) {
    char low[700]; snprintf(low, sizeof low, "%s %s", a, b ? b : "");
    for (char *p = low; *p; p++) *p = (char)tolower((unsigned char)*p);
    return sq_match(low, q);
}
static void ss_push(int i) {
    if (g_ss.nf == g_ss.capf) { int c = g_ss.capf ? g_ss.capf * 2 : 1024; int *nf = realloc(g_ss.f, c * sizeof *nf); if (!nf) return; g_ss.f = nf; g_ss.capf = c; }
    g_ss.f[g_ss.nf++] = i;
}
static unsigned ss_sig(void) {
    unsigned h = 2166136261u;
    for (const char *p = g_ss.q; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    h ^= (unsigned)g_ss.mode * 7919u ^ (unsigned)(g_ss.set + 1) * 104729u;
    h ^= g_ss.mode == SM_SONGS ? (unsigned)atomic_load(&g_sx.count) * 31u : g_ss.mode == SM_FOLDERS ? (unsigned)g_lib.n * 37u + (unsigned)(uintptr_t)g_lib.e : g_ss.mode == SM_SETS ? (unsigned)sets_count() * 41u : (unsigned)sets_tracks(g_ss.set) * 43u;
    return h;
}
static void ss_filter(void) {
    sx_take();
    unsigned s = ss_sig();
    if (s == g_ss.sig && g_ss.f) return;
    g_ss.sig = s; g_ss.nf = 0;
    if (g_ss.mode == SM_SONGS) {
        if (g_sx.mu) SDL_LockMutex(g_sx.mu);
        for (int i = 0; i < g_sx.n; i++) if (sq_match(g_sx.e[i].low, g_ss.q)) ss_push(i);
        if (g_sx.mu) SDL_UnlockMutex(g_sx.mu);
    } else if (g_ss.mode == SM_FOLDERS) {
        for (int i = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_UP || sq_match_s(g_lib.e[i].title, g_lib.e[i].artist, g_ss.q)) ss_push(i);
    } else if (g_ss.mode == SM_SETS) {
        for (int i = 0; i < sets_count(); i++) if (sq_match_s(sets_name(i), "", g_ss.q)) ss_push(i);
    } else {
        ss_push(-1);                                    /* BACK row */
        for (int j = 0; j < sets_tracks(g_ss.set); j++) if (sq_match_s(sets_title(g_ss.set, j), "", g_ss.q)) ss_push(j);
    }
    if (g_ss.sel >= g_ss.nf) g_ss.sel = g_ss.nf - 1;
    if (g_ss.sel < 0) g_ss.sel = 0;
}

#define S_LX 256
#define S_LW 1000
#define S_LY 150
#define S_RH 80
#define S_NR 6

/* row text for filtered row r */
static void ss_row(int r, char *t, size_t tn, char *s, size_t sn, const char **path, int *kind) {
    int i = g_ss.f[r]; *path = NULL; *kind = LIB_TRACK; t[0] = s[0] = 0;
    if (g_ss.mode == SM_SONGS) {
        SIdx *e = &g_sx.e[i];
        const char *dash = strstr(e->disp, " - ");
        int num = dash != NULL; for (const char *q = e->disp; dash && q < dash; q++) if (!isdigit((unsigned char)*q) && *q != ' ' && *q != '.') num = 0;
        if (dash && !num) { char a[256]; snprintf(a, sizeof a, "%.*s", (int)(dash - e->disp), e->disp); mono_upper(t, tn, dash + 3); mono_upper(s, sn, a); }
        else if (dash) { mono_upper(t, tn, dash + 3); mono_upper(s, sn, e->sub); }
        else { mono_upper(t, tn, e->disp); mono_upper(s, sn, e->sub); }
        *path = e->path;
    } else if (g_ss.mode == SM_FOLDERS) {
        LibEntry *e = &g_lib.e[i];
        mono_upper(t, tn, e->title[0] ? e->title : e->rel);
        mono_upper(s, sn, e->kind == LIB_TRACK ? (e->artist[0] ? e->artist : "") : e->kind == LIB_UP ? "BACK" : "FOLDER");
        *path = e->path; *kind = e->kind;
    } else if (g_ss.mode == SM_SETS) {
        mono_upper(t, tn, sets_name(i));
        snprintf(s, sn, "%d SONGS%s", sets_tracks(i), sets_active() == i ? "  -  ACTIVE, AUTOMIX PLAYS IT" : "");
        *kind = LIB_DIR;
    } else {
        if (i < 0) { snprintf(t, tn, "BACK TO SETS"); mono_upper(s, sn, sets_name(g_ss.set)); *kind = LIB_UP; return; }
        mono_upper(t, tn, sets_title(g_ss.set, i)); snprintf(s, sn, "%d", i + 1);
        *path = sets_path(g_ss.set, i);
    }
}

static void ss_clamp_scroll(void) {
    float mx = (float)((g_ss.nf - S_NR) * S_RH); if (mx < 0) mx = 0;
    if (g_ss.scroll < 0) g_ss.scroll = 0; if (g_ss.scroll > mx) g_ss.scroll = mx;
}
static void ss_show_sel(void) {
    float top = (float)(g_ss.sel * S_RH);
    if (top < g_ss.scroll) g_ss.scroll = top;
    if (top + S_RH > g_ss.scroll + S_NR * S_RH) g_ss.scroll = top + S_RH - S_NR * S_RH;
    ss_clamp_scroll();
}

static int g_kb_digits;
static const char *KB_ROWS[3] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
static void ss_keyboard(void) {
    int x0 = UX(S_LX), y0 = UY(S_LY);
    dj_panel(x0, y0, UX(S_LW), UY(480), 246);
    for (int r = 0; r < 3; r++) {
        int n = (int)strlen(KB_ROWS[r]), kw = 96, gap = 4, tot = n * (kw + gap) - gap;
        int xs = S_LX + (S_LW - tot) / 2;
        for (int i = 0; i < n; i++) {
            char k[2] = { r == 0 && g_kb_digits ? "1234567890"[i] : KB_ROWS[r][i], 0 };
            dj_btn(UX(xs + i * (kw + gap)), UY(S_LY + 12 + r * 112), UX(kw), UY(104), 0, DJ_PK, k, UF(34), HT_SKEY, (unsigned char)KB_ROWS[r][i], 0);
        }
    }
    int y = S_LY + 12 + 3 * 112;
    dj_btn(UX(S_LX + 20), UY(y), UX(150), UY(104), g_kb_digits, WHITE_, g_kb_digits ? "ABC" : "123", UF(26), HT_SKEY, '#', 0);
    dj_btn(UX(S_LX + 180), UY(y), UX(380), UY(104), 0, DJ_PK, "SPACE", UF(26), HT_SKEY, ' ', 0);
    dj_btn(UX(S_LX + 570), UY(y), UX(130), UY(104), 0, DJ_PK, "DEL", UF(26), HT_SKEY, 8, 0);
    dj_btn(UX(S_LX + 710), UY(y), UX(130), UY(104), 0, DJ_PK, "CLEAR", UF(24), HT_SKEY, 127, 0);
    dj_btn(UX(S_LX + 850), UY(y), UX(130), UY(104), 1, DJ_PK, "DONE", UF(26), HT_SKEY, 13, 0);
}
static void ss_type(int c) {
    size_t n = strlen(g_ss.q);
    if (c == 8) { if (n) g_ss.q[n - 1] = 0; }
    else if (c == 127) g_ss.q[0] = 0;
    else if (c == 13) g_ss.kb = 0;
    else if (c == '#') g_kb_digits = !g_kb_digits;
    else if (n + 1 < sizeof g_ss.q) { g_ss.q[n] = (char)c; g_ss.q[n + 1] = 0; }
    g_ss.sel = 0; g_ss.scroll = 0;
}

static void draw_search(void) {
    sx_start();
    ss_filter();
    /* header */
    char title[160], sub[160];
    static const char *MN[4] = { "ALL SONGS", "FOLDERS", "SETS", "" };
    if (g_ss.mode == SM_SETTRACKS) mono_upper(title, sizeof title, sets_name(g_ss.set));
    else if (g_ss.mode == SM_FOLDERS) { const char *r = g_lib.root, *a = strrchr(r, '/'), *b = strrchr(r, '\\'); const char *s = a > b ? a : b; mono_upper(title, sizeof title, s && s[1] ? s + 1 : r[0] ? r : "DRIVES"); }
    else snprintf(title, sizeof title, "%s", MN[g_ss.mode]);
    if (g_ss.mode == SM_SONGS && !atomic_load(&g_sx.done)) snprintf(sub, sizeof sub, "FINDING SONGS... %d", atomic_load(&g_sx.count));
    else snprintf(sub, sizeof sub, "%d %s%s", g_ss.mode == SM_SETTRACKS ? g_ss.nf - 1 : g_ss.nf, g_ss.mode == SM_SETS ? "SETS" : g_ss.mode == SM_FOLDERS ? "ITEMS" : "SONGS", g_ss.q[0] ? " FOUND" : "");
    dj_header("MONOLITH // SEARCH", title, sub);
    /* search bar */
    int bx = UX(24), by = UY(84), bw = UX(876), bh = UY(58);
    cola(BLACK_, 236); fill(bx, by, bw, bh); col(g_ss.kb ? DJ_PK : WHITE_); frame(bx, by, bw, bh); if (g_ss.kb) frame(bx + 1, by + 1, bw - 2, bh - 2);
    if (g_ss.q[0]) {
        char up[80]; mono_upper(up, sizeof up, g_ss.q);
        float w = text(F_BOLD, UF(26), bx + UX(20), by + UY(14), WHITE_, up);
        if (g_ss.kb && (SDL_GetTicks() / 500) % 2) { col(DJ_PK); fill(bx + UX(22) + (int)w, by + UY(12), UX(3), UY(34)); }
    } else text(F_SEMI, UF(24), bx + UX(20), by + UY(15), (Col){ 170, 170, 170, 255 }, "SEARCH SONG, ARTIST OR SET");
    dj_hit(bx, by, bw, bh, HT_SBAR, 0, 0, 0);
    if (g_ss.q[0]) dj_btn(bx + bw - UX(120), by + UY(6), UX(112), bh - UY(12), 0, DJ_PK, "CLEAR", UF(20), HT_SBTN, SB_CLEARQ, 0);
    dj_btn(UX(908), by, UX(112), bh, 0, WHITE_, mono_vr_button() ? "ADD SONGS" : "SOULSEEK", UF(20), HT_SBTN, SB_SOULSEEK, 0);   /* PADMAP_V1 */
    dj_btn(UX(1026), by, UX(112), bh, 0, WHITE_, "SETTINGS", UF(20), HT_SBTN, SB_SETTINGS, 0);
    dj_btn(UX(1144), by, UX(112), bh, g_ss.kb, WHITE_, "KEYS", UF(22), HT_SBTN, SB_KEYS, 0);
    /* left column */
    static const char *LM[5] = { "SONGS", "FOLDERS", "SETS", "ROOM", "MEMORY" };
    for (int i = 0; i < 5; i++) {
        int y = UY(S_LY + i * 96), on = i < 3 && (g_ss.mode == i || (i == 2 && g_ss.mode == SM_SETTRACKS)), in = i == 3 && (room_role() == ROOM_HOST || room_role() == ROOM_GUEST);
        if (on) { col(WHITE_); fill(UX(24), y, UX(220), UY(88)); } else { cola(BLACK_, 226); fill(UX(24), y, UX(220), UY(88)); }
        text(F_BOLD, UF(30), UX(40), y + UY(i < 3 ? 26 : 16), on ? BLACK_ : i < 4 ? WHITE_ : DJ_DIM, LM[i]);
        if (i >= 3) text(F_SEMI, UF(15), UX(40), y + UY(54), in ? MONO_OR : DJ_DIM, i == 4 ? "NEXT VERSION" : in ? room_role() == ROOM_HOST ? "OPEN" : "CONNECTED" : "PLAY WITH ANOTHER DEVICE");
        if (i < 3) dj_hit(UX(24), y, UX(220), UY(88), HT_SMODE, i, 0, 0); else if (i == 3) dj_hit(UX(24), y, UX(220), UY(88), HT_ROOMGO, 0, 0, 0);   /* ROOM_V1 */
    }
    /* list */
    if (g_ss.kb) { ss_keyboard(); dj_strips(); return; }
    int lx = UX(S_LX), lw = UX(S_LW);
    dj_hit(lx, UY(S_LY), lw, UY(S_NR * S_RH), HT_SROW, -1, 0, 0);     /* the list itself: drag to scroll */
    int first = (int)(g_ss.scroll / S_RH + 0.5f);       /* whole rows only: nothing spills over the strips */
    for (int r = first; r < g_ss.nf && r < first + S_NR; r++) {
        float yu = S_LY + (r - first) * S_RH;
        int y = UY(yu), h = UY(S_RH - 4), sel = r == g_ss.sel;
        char t[300], s[300]; const char *path; int kind;
        ss_row(r, t, sizeof t, s, sizeof s, &path, &kind);
        if (sel) { col(DJ_PK); fill(lx, y, lw, h); } else { cola(BLACK_, 226); fill(lx, y, lw, h); }
        Col tc = sel ? BLACK_ : WHITE_, sc = sel ? (Col){ 40, 10, 30, 255 } : (Col){ 190, 190, 190, 255 };
        int btnw = 0;
        if (sel) btnw = kind == LIB_TRACK ? (g_ss.mode == SM_SETTRACKS ? 184 : 300) : g_ss.mode == SM_SETS ? 300 : 150;
        int played = path && kind == LIB_TRACK ? library_played(path) : 0;
        int tagw = played ? 110 : 0;
        if (kind != LIB_TRACK) { col(sel ? BLACK_ : DJ_TRT[2]); fill(lx + UX(14), y + UY(20), UX(8), UY(36)); }
        text_fit(F_BOLD, UF(27), lx + UX(kind != LIB_TRACK ? 34 : 20), y + UY(9), lw - UX(40 + btnw + tagw), tc, t);
        text_fit(F_SEMI, UF(18), lx + UX(kind != LIB_TRACK ? 34 : 20), y + UY(46), lw - UX(40 + btnw + tagw), sc, s);
        if (played) text_r(F_BOLD, UF(18), lx + lw - UX(16 + btnw), y + UY(28), sel ? BLACK_ : DJ_OR, "PLAYED");
        if (sel) {
            int xr = lx + lw - UX(8), bh2 = h - UY(12), byy = y + UY(6);
            if (kind == LIB_TRACK) {
                dj_btn(xr - UX(84), byy, UX(80), bh2, 1, BLACK_, NULL, 0, HT_SBTN, SB_R, r); text_c(F_BOLD, UF(34), xr - UX(44), byy + bh2 / 2.f - UF(34) * 0.62f, DJ_RT, "R");
                dj_btn(xr - UX(172), byy, UX(80), bh2, 1, BLACK_, NULL, 0, HT_SBTN, SB_L, r); text_c(F_BOLD, UF(34), xr - UX(132), byy + bh2 / 2.f - UF(34) * 0.62f, DJ_LT, "L");
                if (g_ss.mode != SM_SETTRACKS) dj_btn(xr - UX(292), byy, UX(112), bh2, 0, DJ_PK, "+ SET", UF(22), HT_SBTN, SB_ADD, r);
            } else if (g_ss.mode == SM_SETS) {
                dj_btn(xr - UX(142), byy, UX(138), bh2, 0, DJ_PK, "OPEN", UF(24), HT_SBTN, SB_OPEN, r);
                dj_btn(xr - UX(292), byy, UX(142), bh2, sets_active() == g_ss.f[r], WHITE_, "PLAY SET", UF(22), HT_SBTN, SB_PLAYSET, r);
            } else dj_btn(xr - UX(142), byy, UX(138), bh2, 0, DJ_PK, kind == LIB_UP ? "BACK" : "OPEN", UF(24), HT_SBTN, kind == LIB_UP ? SB_BACK : SB_OPEN, r);
        }
    }
    if (!g_ss.nf) text_c(F_SEMI, UF(24), lx + lw / 2.f, UY(S_LY + 200), DJ_DIM,
                         g_ss.mode == SM_SONGS && !atomic_load(&g_sx.done) ? "LOOKING THROUGH YOUR MUSIC..." : g_ss.q[0] ? "NOTHING FOUND" : g_ss.mode == SM_SETS ? "NO SETS YET" : g_ss.mode == SM_SONGS && mono_vr_button() ? "NO SONGS YET: TAP ADD SONGS" : "EMPTY");
    /* scroll bar */
    if (g_ss.nf > S_NR) {
        int th = UY(S_NR * S_RH), bh3 = th * S_NR / g_ss.nf; if (bh3 < UY(30)) bh3 = UY(30);
        int byy = UY(S_LY) + (int)((th - bh3) * (g_ss.scroll / ((g_ss.nf - S_NR) * (float)S_RH)));
        cola(WHITE_, 40); fill(UX(1262), UY(S_LY), UX(6), th); col(WHITE_); fill(UX(1262), byy, UX(6), bh3);
    }
    dj_strips();
}

static void ss_open_row(int r) {
    if (r < 0 || r >= g_ss.nf) return;
    int i = g_ss.f[r];
    if (g_ss.mode == SM_FOLDERS) {
        if (g_lib.e[i].kind != LIB_TRACK) { char p[1024]; snprintf(p, sizeof p, "%s", g_lib.e[i].path); mono_browse(p); g_ss.sel = 0; g_ss.scroll = 0; g_ss.q[0] = 0; g_ss.sig = 0; }
    } else if (g_ss.mode == SM_SETS) { g_ss.set = i; g_ss.mode = SM_SETTRACKS; g_ss.sel = 1; g_ss.scroll = 0; g_ss.q[0] = 0; }
    else if (g_ss.mode == SM_SETTRACKS && i < 0) { g_ss.mode = SM_SETS; g_ss.sel = g_ss.set; g_ss.scroll = 0; g_ss.q[0] = 0; g_ss.sig = 0; ss_filter(); ss_show_sel(); }
}
static void ss_load_row(int r, int k) {
    if (r < 0 || r >= g_ss.nf) return;
    char t[300], s[300]; const char *path; int kind;
    ss_row(r, t, sizeof t, s, sizeof s, &path, &kind);
    if (kind != LIB_TRACK) { ss_open_row(r); return; }
    char p[1024]; snprintf(p, sizeof p, "%s", path ? path : "");
    if (mono_load_path(k, p)) ui_toast("DECK %c: %s", k ? 'R' : 'L', t);
}
static void ss_button(int act, int r) {
    switch (act) {
    case SB_L: ss_load_row(r, 0); break;
    case SB_R: ss_load_row(r, 1); break;
    case SB_OPEN: case SB_BACK: ss_open_row(r); break;
    case SB_ADD: {
        char t[300], s[300]; const char *path; int kind; ss_row(r, t, sizeof t, s, sizeof s, &path, &kind);
        if (path) { char p[1024]; snprintf(p, sizeof p, "%s", path); mono_set_add(p, t); }
        break; }
    case SB_PLAYSET:
        if (r >= 0 && r < g_ss.nf) { sets_set_active(g_ss.f[r]); if (!automix_on()) automix_toggle(); ui_toast("PLAYING SET %s -- AUTOMIX ON", sets_name(g_ss.f[r])); }
        break;
    case SB_KEYS: g_ss.kb = !g_ss.kb; break;
    case SB_SOULSEEK: if (!mono_vr_button()) mono_open_soulseek(); else if (!plat_add_songs()) ui_toast("CAN'T OPEN THE FILE PICKER HERE"); break;   /* ADDSONGS_V1: a phone has no Soulseek bridge */
    case SB_SETTINGS: mono_controls_show(); break;   /* MONOPAD_V1: CONTROLS (MORE there = the old settings) */
    case SB_CLEARQ: g_ss.q[0] = 0; g_ss.sel = 0; g_ss.scroll = 0; break;
    }
}

/* SEARCH from the keyboard of the PC: letters type, arrows move, Enter = L */
int mono_search_typing(void) { return g_mono.on && g_mono_tab == TAB_SEARCH; }
void mono_search_text(const char *t) {
    for (const char *p = t; *p; p++) if ((unsigned char)*p >= 32 && *p != 127) { size_t n = strlen(g_ss.q); if (n + 1 < sizeof g_ss.q) { g_ss.q[n] = *p; g_ss.q[n + 1] = 0; } }
    g_ss.sel = 0; g_ss.scroll = 0;
}
void mono_search_key(int sym) {
    switch (sym) {
    case SDLK_BACKSPACE: ss_type(8); break;
    case SDLK_ESCAPE: if (g_ss.q[0]) ss_type(127); else g_ss.kb = 0; break;
    case SDLK_UP: g_ss.sel--; break;
    case SDLK_DOWN: g_ss.sel++; break;
    case SDLK_PAGEUP: g_ss.sel -= S_NR; break;
    case SDLK_PAGEDOWN: g_ss.sel += S_NR; break;
    case SDLK_RETURN: case SDLK_KP_ENTER: ss_load_row(g_ss.sel, 0); break;
    case SDLK_RIGHT: ss_open_row(g_ss.sel); break;
    case SDLK_LEFT: if (g_ss.mode == SM_SETTRACKS) { g_ss.mode = SM_SETS; g_ss.q[0] = 0; } else if (g_ss.mode == SM_FOLDERS && g_lib.n && g_lib.e[0].kind == LIB_UP) { char p[1024]; snprintf(p, sizeof p, "%s", g_lib.e[0].path); mono_browse(p); } break;
    case SDLK_F2: case SDLK_F3: mono_tab_step(sym == SDLK_F2 ? 1 : -1); return;
    case SDLK_TAB: g_ss.mode = (g_ss.mode + 1) % 3; g_ss.sel = 0; g_ss.scroll = 0; break;
    }
    if (g_ss.sel < 0) g_ss.sel = 0; if (g_ss.sel >= g_ss.nf) g_ss.sel = g_ss.nf - 1;
    ss_show_sel();
}
/* SEARCH with the gamepad: up / down move, L1 / R1 jump a page, left back,
 * right open, Y loads L, B loads R, A opens or loads L, X the keyboard */
int mono_search_press(int b) {
    if (g_mono_tab != TAB_SEARCH) return 0;
    switch (b) {
    case B_UP: g_ss.sel--; break;
    case B_DOWN: g_ss.sel++; break;
    case B_L1: g_ss.sel -= S_NR; break;
    case B_R1: g_ss.sel += S_NR; break;
    case B_LEFT: mono_search_key(SDLK_LEFT); return 1;
    case B_RIGHT: ss_open_row(g_ss.sel); break;
    case B_Y: ss_load_row(g_ss.sel, 0); return 1;
    case B_B: ss_load_row(g_ss.sel, 1); return 1;
    case B_A: ss_load_row(g_ss.sel, 0); return 1;
    case B_X: g_ss.kb = !g_ss.kb; return 1;
    default: return 0;
    }
    ss_filter();
    if (g_ss.sel < 0) g_ss.sel = 0; if (g_ss.sel >= g_ss.nf) g_ss.sel = g_ss.nf - 1;
    ss_show_sel();
    return 1;
}

/* ====================================================================
 *  LIVE: visual layers left, glitch pads right, hyperedits in the middle
 * ==================================================================== */
static int g_live_latch, g_live_unlocked, g_live_deck = -1, g_live_size = 2;   /* size: 1/16 1/8 1/4 1/2 1 2 4 */
static const char *SZ_NAME[7] = { "1/16", "1/8", "1/4", "1/2", "1", "2", "4" };
static const double SZ_BEATS[7] = { 0.0625, 0.125, 0.25, 0.5, 1, 2, 4 };
static const int FXMO[6] = { MO_STUTTER, MO_MOSH, MO_WARP, MO_PIXEL, MO_SPLIT, MO_BLUR };
static const char *FXN[8][2] = { { "STUTTER", "REPEATS" }, { "MOSH", "BLOCKS" }, { "WARP", "BENDS" }, { "PIXEL", "LED GRAIN" },
                                 { "SPLIT", "SPLITS RGB" }, { "BLUR", "SOFTENS" }, { "< IMAGE", "PREVIOUS" }, { "IMAGE >", "NEXT" } };
static const char *LYS[6] = { "MIRRORS", "HALF AND HALF", "HEAT", "TRAILS", "NEGATIVE", "COLOR" };

static void live_pad(int x, int y, int w, int h, int on, Col oc, const char *a, const char *b, int dot, int kind, int ia) {
    if (on) { col(oc); fill(x, y, w, h); } else { cola(BLACK_, 232); fill(x, y, w, h); cola(WHITE_, 40); frame(x, y, w, h); }
    if (dot) { col(on ? BLACK_ : DJ_OR); fill(x + w - UX(26), y + UY(12), UX(12), UY(12)); }
    text_fit(F_BOLD, UF(30), x + UX(14), y + h - UY(70), w - UX(20), on ? BLACK_ : WHITE_, a);
    text_fit(F_SEMI, UF(17), x + UX(14), y + h - UY(32), w - UX(20), on ? BLACK_ : (Col){ 200, 200, 200, 255 }, b);
    dj_hit(x, y, w, h, kind, ia, 0, 0);
}
static int live_k(void) {
    if (g_live_deck >= 0) return g_live_deck;
    int k = 0; float best = -1;
    for (int i = 0; i < 2; i++) { Deck *d = &g_eng.deck[i]; float v = d->playing ? d->volume + 1 : 0; if (v > best) { best = v; k = i; } }
    return k;
}
static void draw_live(void) {
    int k = live_k(); const Deck *d = &g_eng.deck[k];
    char title[200] = "NO TRACK", sub[120];
    if (d->track) mono_upper(title, sizeof title, d->track->title[0] ? d->track->title : "UNTITLED");
    snprintf(sub, sizeof sub, "%.1f BPM  -  AUTOMIX %s  -  IMAGE %d/%d", deck_has_grid(d) ? deck_bpm(d) : 0.0, automix_on() ? "ON" : "OFF", mono_current() + 1, mono_image_count());
    dj_header("MONOLITH // NOW PLAYING", title, sub);
    int pw = UX(152), ph = UY(126);
    /* left: AUDIO, LATCH, then the 6 layers */
    for (int i = 0; i < 8; i++) {
        int x = UX(24 + (i % 2) * 160), y = UY(84 + (i / 2) * 134);
        if (i == 0) live_pad(x, y, pw, ph, mono_auto(), WHITE_, "AUDIO", "FOLLOWS THE CUTS", 1, HT_LPAD, -1);
        else if (i == 1) live_pad(x, y, pw, ph, g_live_latch, WHITE_, "LATCH", "PADS STAY ON", 1, HT_LPAD, -2);
        else { int L = i - 2; live_pad(x, y, pw, ph, mono_layer_on(L), mono_layer_sel() == L ? DJ_OR : WHITE_, mono_layer_name(L), LYS[L], 1, HT_LPAD, L); }
    }
    /* right: glitch pads + image */
    for (int i = 0; i < 8; i++) {
        int x = UX(944 + (i % 2) * 160), y = UY(84 + (i / 2) * 134), on = 0;
        if (i < 6) { int m = FXMO[i]; on = g_mono.held[m] || g_mono.lock[m]; }
        live_pad(x, y, pw, ph, on, DJ_PK, FXN[i][0], FXN[i][1], i < 6, HT_FXPAD, i);
    }
    /* middle bottom: hyperedits */
    int cx = UX(344), cy = UY(452), cw = UX(592), chh = UY(176);
    dj_panel(cx, cy, cw, chh, 236);
    col(DJ_PK); fill(cx, cy, UX(5), chh);
    text(F_BOLD, UF(24), cx + UX(18), cy + UY(10), DJ_PK, "HYPEREDITS");
    for (int b = 0; b < 2; b++) {
        int on = k == b, x = cx + UX(214 + b * 76);
        dj_btn(x, cy + UY(6), UX(70), UY(48), on, b ? DJ_R : DJ_L, b ? "R" : "L", UF(26), HT_HDECK, b, 0);
    }
    dj_btn(cx + UX(380), cy + UY(6), UX(204), UY(48), hyper_auto_on(), DJ_PK, hyper_auto_on() ? "AUTO EDITS ON" : "AUTO EDITS", UF(19), HT_HAUTO, 0, 0);
    static const char *GN[4] = { "ROLL", "JUMP BACK", "HOOK", "FAST CUTS" };
    for (int gi = 0; gi < 4; gi++) dj_btn(cx + UX(8 + gi * 146), cy + UY(60), UX(140), UY(64), 0, DJ_PK, GN[gi], UF(22), HT_HGEST, gi, 0);
    text(F_SEMI, UF(17), cx + UX(12), cy + UY(140), (Col){ 200, 200, 200, 255 }, "SIZE");
    for (int s = 0; s < 7; s++) dj_btn(cx + UX(70 + s * 74), cy + UY(130), UX(70), UY(42), g_live_size == s, WHITE_, SZ_NAME[s], UF(19), HT_HSIZE, s, 0);
    if (hyper_pending(k)) { col(DJ_PK); fill(cx + cw - UX(18), cy + UY(16), UX(10), UY(10)); }
    dj_strips();
}
static void live_gesture(int gi) {
    int k = live_k(); Deck *d = &g_eng.deck[k];
    double sz = SZ_BEATS[g_live_size]; int ok = 0;
    if (!d->track || !d->playing) { ui_toast("DECK %c IS NOT PLAYING", k ? 'R' : 'L'); return; }
    if (!deck_has_grid(d)) { ui_toast("DECK %c HAS NO BEAT GRID YET", k ? 'R' : 'L'); return; }
    if (d->loop_on) { ui_toast("DECK %c IS LOOPING -- HYPEREDITS WAIT", k ? 'R' : 'L'); return; }
    switch (gi) {
    case 0: ok = sz < 1 ? hyper_roll(k, (int)lround(1 / sz), sz < 0.2 ? 1 : 2) : hyper_roll(k, 1, sz); break;
    case 1: ok = hyper_loopjump(k, -8, sz < 1 ? 1 : sz); break;
    case 2: { double h = d->hot[0] >= 0 && d->track ? d->hot[0] / d->track->rate : d->track->first_beat + 64 * 60.0 / d->track->bpm;
              ok = hyper_hook(k, h, sz < 1 ? 1 : sz, 2); break; }
    case 3: ok = hyper_fastjump(k, sz < 1 ? 2 : (int)sz * 2, SDL_GetTicks() * 2654435761u); break;
    }
    if (ok) ui_toast("%s %s ON %c", gi == 0 ? "ROLL" : gi == 1 ? "JUMP BACK" : gi == 2 ? "HOOK" : "FAST CUTS", SZ_NAME[g_live_size], k ? 'R' : 'L');
    else ui_toast("BUSY -- ONE EDIT AT A TIME");
}
static void live_fx(int i, int down) {
    if (i >= 6) { if (down) { int n = mono_image_count(); if (n > 0) mono_pick(((mono_current() + (i == 6 ? -1 : 1)) % n + n) % n); } return; }
    int m = FXMO[i]; MonoState *g = &g_mono;
    if (g_live_latch) {
        if (!down) return;
        if (g->lock[m]) { g->lock[m] = 0; g->held[m] = 0; g->rel_at[m] = now_seconds(); }
        else { g->lock[m] = 1; g->ovr[m] = 1; g->rel_at[m] = 0;
               if (!mono_st_on(-1)) { mono_st_set_on(-1, 1); ui_toast("DJ FX WAS OFF IN VISUAL -- TURNED ON"); } }   /* FXSTUCK_V1 */
        return;
    }
    if (down && g->lock[m]) {                       /* FXSTUCK_V1: a pad locked elsewhere (VISUAL LOCK, a saved look) turns off with one tap */
        g->lock[m] = 0; g->held[m] = 0; g->rel_at[m] = now_seconds(); g_live_unlocked = m + 1; return;
    }
    if (!down && g_live_unlocked == m + 1) { g_live_unlocked = 0; return; }
    if (down) { g->held[m] = 1; g->ovr[m] = 1; g->rel_at[m] = 0; }
    else { g->held[m] = 0; if (!g->lock[m]) g->rel_at[m] = now_seconds(); }
}

/* ====================================================================
 *  808: instrument, 16 steps, accents, the whole pattern, sound sliders
 * ==================================================================== */
static int g_8trk, g_8mute; static float g_8mute_lvl = 0.18f; static Uint32 g_8clear_at;
static const char *TRK8[8] = { "KICK", "SNARE", "CLAP", "HAT", "OPEN HAT", "TOM", "COWBELL", "808 BASS" };
static int t8_clip(int t) { int c = groove_playing_g(2, t); return c >= 0 ? c : groove_queued_g(2, t) >= 0 ? groove_queued_g(2, t) : 0; }
static void t8_touch_you(void) { if (groove_auto_on(2)) { groove_auto_g(2, 0); ui_toast(BEAT_NAME ": YOU PLAY IT NOW (AI OFF)"); } }
static void t8_ensure_playing(int t) { if (groove_playing_g(2, t) < 0 && groove_queued_g(2, t) < 0) groove_launch_g(2, t, t8_clip(t)); }

static float t8_sl_get(int i) {
    char id[24];
    switch (i) {
    case 0: return groove_param_get("808.glitch");
    case 4: return 1 - groove_param_get("808.dry");   /* DRYWET_V1 */
    case 1: return g_8mute ? g_8mute_lvl / 0.5f : groove_param_get("808.level") / 0.5f;
    case 2: snprintf(id, sizeof id, "808.%c.tune", 'A' + g_8trk); return groove_param_get(id);
    default: snprintf(id, sizeof id, "808.%c.decay", 'A' + g_8trk); return groove_param_get(id);
    }
}
static void t8_sl_set(int i, float v) {
    if (v < 0) v = 0; if (v > 1) v = 1;
    char id[24];
    switch (i) {
    case 0: groove_param_set("808.glitch", v); break;
    case 4: groove_param_set("808.dry", 1 - v); break;   /* DRYWET_V1 */
    case 1: if (g_8mute) g_8mute_lvl = v * 0.5f; else groove_param_set("808.level", v * 0.5f); break;
    case 2: if (fabsf(v - 0.5f) < 0.03f) v = 0.5f; snprintf(id, sizeof id, "808.%c.tune", 'A' + g_8trk); groove_param_set(id, v); break;
    default: snprintf(id, sizeof id, "808.%c.decay", 'A' + g_8trk); groove_param_set(id, v); break;
    }
}

#include "monolith_kits.inc"   /* BEATKITS_V1 */
static void draw_808(void) {
    if (g_kitui.open == 1) { draw_kits(); return; }
    char f[64], nx[64], sub[160];
    groove_formula_text_g(2, 0, f, sizeof f); groove_formula_text_g(2, 1, nx, sizeof nx);
    double bpm = 0; for (int i = 0; i < 2; i++) { Deck *d = &g_eng.deck[i]; if (d->playing && deck_has_grid(d)) { bpm = deck_bpm(d); break; } }
    if (bpm > 0) snprintf(sub, sizeof sub, "%.1f BPM  -  FOLLOWS THE DECKS  -  %s", bpm, groove_auto_on(2) ? "AI PLAYS IT" : "YOU PLAY IT");
    else snprintf(sub, sizeof sub, "FOLLOWS THE DECKS  -  %s", groove_auto_on(2) ? "AI PLAYS IT" : "YOU PLAY IT");
    dj_header("MONOLITH // DRUMS", BEAT_NAME, sub);
    if (f[0]) dj_formula(F_BOLD, UF(30), UX(120), UY(22), f, 0, 0);
    int cur = (int)floor(groove_beat() * 4); cur = ((cur % 16) + 16) % 16;
    /* instruments */
    for (int t = 0; t < 8; t++) {
        int x = UX(24 + t * 154), on = g_8trk == t, pl = groove_playing_g(2, t) >= 0;
        dj_btn(x, UY(84), UX(146), UY(72), on, DJ_PK, TRK8[t], UF(t == 7 || t == 4 ? 21 : 23), HT_8TRK, t, 0);
        if (pl) { col(on ? BLACK_ : DJ_PK); fill(x + UX(8), UY(92), UX(10), UY(10)); }
        if (pl) { char cn[4]; snprintf(cn, sizeof cn, "%d", groove_playing_g(2, t) + 1); text_r(F_BOLD, UF(16), x + UX(140), UY(88), on ? BLACK_ : DJ_DIM, cn); }
    }
    /* 16 steps of the selected instrument (its playing pattern) + accents */
    int c = t8_clip(g_8trk);
    for (int s = 0; s < 16; s++) {
        int x = UX(24 + s * 77), v = groove_step(2, g_8trk, c, 0, s), playing = groove_playing_g(2, g_8trk) >= 0;
        if (s == cur && playing) { col(v ? WHITE_ : (Col){ 120, 120, 120, 255 }); fill(x, UY(164), UX(71), UY(92)); }
        else if (v) { col(DJ_PK); fill(x, UY(164), UX(71), UY(92)); }
        else { cola(BLACK_, s % 4 == 0 ? 210 : 236); fill(x, UY(164), UX(71), UY(92)); cola(WHITE_, s % 4 == 0 ? 90 : 40); frame(x, UY(164), UX(71), UY(92)); }
        char nb[4]; snprintf(nb, sizeof nb, "%d", s + 1);
        text(F_BOLD, UF(20), x + UX(8), UY(168), v || (s == cur && playing) ? BLACK_ : WHITE_, nb);
        dj_hit(x, UY(164), UX(71), UY(92), HT_8STEP, s, 0, 0);
        int acc = v >= 120;
        if (acc) { col(DJ_OR); fill(x, UY(262), UX(71), UY(40)); text_c(F_BOLD, UF(15), x + UX(35), UY(273), BLACK_, "ACCENT"); }
        else { cola(BLACK_, 226); fill(x, UY(262), UX(71), UY(40)); if (v) text_c(F_SEMI, UF(14), x + UX(35), UY(274), DJ_DIM, "ACCENT"); }
        dj_hit(x, UY(262), UX(71), UY(40), HT_8ACC, s, 0, 0);
    }
    if (g_kitui.open >= 2) { if (g_kitui.open == 2) draw_library(g_8trk); else draw_import(g_8trk); dj_strips(); return; }   /* BEATSND_V1 */
    /* the whole pattern: 8 instruments x 16 */
    int gx = UX(24), gy = UY(312), lw = UX(118), cw = UX(34), rh = UY(19);
    dj_panel(gx, gy - UY(4), UX(672), rh * 8 + UY(8), 220);
    for (int t = 0; t < 8; t++) {
        text(F_BOLD, UF(15), gx + UX(8), gy + t * rh + UY(1), t == g_8trk ? DJ_PK : WHITE_, TRK8[t]);
        int tc = groove_playing_g(2, t);
        for (int s = 0; s < 16; s++) {
            int on = tc >= 0 && groove_step(2, t, tc, 0, s);
            if (on) col(s == cur ? WHITE_ : DJ_PK); else cola(WHITE_, s == cur ? 70 : s % 4 == 0 ? 46 : 22);
            fill(gx + lw + s * cw + 1, gy + t * rh + 1, cw - 3, rh - 3);
            dj_hit(gx + lw + s * cw, gy + t * rh, cw, rh, HT_8GRID, t, s, 0);
        }
    }
    col(DJ_OR); fill(gx + lw + cur * cw - 1, gy - UY(4), 2, rh * 8 + UY(8));
    /* sliders */
    static const char *SL[4] = { "GLITCH", "VOLUME", "PITCH", "DECAY" };
    for (int i = 0; i < 4; i++) {
        char vt[24]; float v = t8_sl_get(i);
        if (i == 2) snprintf(vt, sizeof vt, "%+d", (int)lroundf((v - 0.5f) * 24)); else snprintf(vt, sizeof vt, "%d", (int)lroundf(v * 100));
        char lb[40]; if (i >= 2) snprintf(lb, sizeof lb, "%s  %s", SL[i], TRK8[g_8trk]); else snprintf(lb, sizeof lb, "%s", SL[i]);
        if (i == 0) dj_slider(UX(708), UY(308), UX(131), UY(76), lb, v, vt, HT_8SL, 0);   /* DRYWET_V1: GLITCH and DRY/WET share the first slot */
        else dj_slider(UX(708 + (i % 2) * 278), UY(308 + (i / 2) * 82), UX(270), UY(76), lb, v, vt, HT_8SL, i);
    }
    { char vt[24]; float v = t8_sl_get(4); snprintf(vt, sizeof vt, "%d", (int)lroundf(v * 100));
      dj_slider(UX(847), UY(308), UX(131), UY(76), "DRY/WET", v, vt, HT_8SL, 4); }
    /* bottom row */
    int by = UY(480), bh = UY(76);
    dj_panel(UX(24), by, UX(304), bh, 236);
    text(F_SEMI, UF(16), UX(36), by + UY(28), (Col){ 200, 200, 200, 255 }, "PLAYED BY");
    dj_btn(UX(132), by, UX(96), bh, groove_auto_on(2), DJ_PK, "AI", UF(28), HT_AI, 0, 0);
    dj_btn(UX(232), by, UX(96), bh, !groove_auto_on(2), DJ_PK, "YOU", UF(28), HT_AI, 1, 0);
    dj_panel(UX(340), by, UX(518), bh, 236);
    text(F_SEMI, UF(16), UX(352), by + UY(28), (Col){ 200, 200, 200, 255 }, "PATTERN");
    for (int p = 0; p < 8; p++) { char nb[4]; snprintf(nb, sizeof nb, "%d", p + 1); dj_btn(UX(440 + p * 52), by, UX(50), bh, groove_playing_g(2, g_8trk) == p, WHITE_, nb, UF(26), HT_8PAT, p, 0); }
    dj_btn(UX(870), by, UX(184), bh, 0, DJ_PK, "AI VARIATION", UF(21), HT_8VAR, 0, 0);
    { int x = UX(870); col(DJ_PK); frame(x, by, UX(184), bh); }
    dj_btn(UX(1062), by, UX(94), bh, g_8mute, DJ_R, "MUTE", UF(22), HT_8MUTE, 0, 0);
    int armed = g_8clear_at && SDL_GetTicks() - g_8clear_at < 2500;
    dj_btn(UX(1162), by, UX(94), bh, armed, DJ_OR, armed ? "AGAIN" : "CLEAR", UF(20), HT_8CLR, 0, 0);
    /* formula line */
    dj_panel(UX(24), UY(566), UX(804), UY(64), 236);
    float w = text(F_SEMI, UF(18), UX(40), UY(586), (Col){ 200, 200, 200, 255 }, "NOW") + UX(14);
    if (f[0]) w += dj_formula(F_BOLD, UF(30), UX(40) + w, UY(578), f, 0, 0) + UX(26); else w += text(F_BOLD, UF(24), UX(40) + w, UY(583), DJ_DIM, "SILENT") + UX(26);
    if (nx[0]) { w += text(F_SEMI, UF(18), UX(40) + w, UY(586), (Col){ 200, 200, 200, 255 }, "NEXT") + UX(12); dj_formula(F_BOLD, UF(26), UX(40) + w, UY(580), nx, 1, 0); }
    snd_button(g_8trk, UX(836), UY(566), UX(420), UY(64));
    dj_strips();
}

/* ====================================================================
 *  SAMPLER (drawn only for now: the granular engine comes next)
 * ==================================================================== */

/* SAMPLER_V1: layout from ux/v8 (v8_21), the sound from sampler.c */
static void smod(int x, int y, const char *name, const char *lab[4], const char *val[4], const float fr[4], const int mac[4], int tap[4]) {
    int w = UX(282), h = UY(150);
    dj_panel(x, y, w, h, 240); cola(WHITE_, 40); frame(x, y, w, h);
    text(F_BOLD, UF(24), x + UX(12), y + UY(8), WHITE_, name);
    for (int p = 0; p < 4; p++) {
        int px = x + UX(12 + (p % 2) * 136), py = y + UY(44 + (p / 2) * 56), pw = UX(124);
        text(F_SEMI, UF(15), px, py, (Col){ 200, 200, 200, 255 }, lab[p]);
        text(F_BOLD, UF(21), px, py + UY(18), WHITE_, val[p]);
        if (fr[p] >= 0) { cola(WHITE_, 40); fill(px, py + UY(46), pw - UX(36), UY(4)); col(DJ_PK); fill(px, py + UY(46), (int)((pw - UX(36)) * fminf(1, fmaxf(0, fr[p]))), UY(4)); }
        if (mac[p]) { char nb[4]; snprintf(nb, sizeof nb, "%d", mac[p]); col(DJ_PK); fill(px + pw - UX(30), py + UY(2), UX(26), UY(28)); text_c(F_BOLD, UF(20), px + pw - UX(17), py + UY(4), BLACK_, nb); }
        if (tap[p] >= 0) { cola(WHITE_, 60); frame(px - UX(4), py - UY(2), pw, UY(52)); dj_hit(px - UX(4), py - UY(2), pw, UY(52), HT_SMOD, tap[p], 0, 0); }
    }
}
static void draw_sampler(void) {
    int k = live_k(), pl = sampler_playing(), pk = sampler_deck();
    const Deck *d = &g_eng.deck[k];
    int cues; int np = sampler_parts(k, &cues);
    char sub[160], title[64], nm[24];
    snprintf(sub, sizeof sub, "DECK %c  -  %.1f BPM  -  %s", k ? 'R' : 'L', deck_has_grid(d) ? deck_bpm(d) : 0.0, cues ? "PARTS FROM YOUR HOT CUES" : "PARTS BY POSITION (SET 2+ HOT CUES TO MARK THEM)");
    if (pl >= 0) snprintf(title, sizeof title, "%s IN THE SAMPLER", sampler_part_name(pk, pl, nm, sizeof nm)); else snprintf(title, sizeof title, "TAP A PART TO PLAY IT");
    dj_header("MONOLITH // GRANULAR SAMPLER", title, sub);
    /* deck L / R + parts */
    int y0 = UY(114), h0 = UY(52);
    dj_btn(UX(24), y0, UX(56), h0, k == 0, DJ_L, "L", UF(26), HT_HDECK, 0, 0);
    dj_btn(UX(84), y0, UX(56), h0, k == 1, DJ_R, "R", UF(26), HT_HDECK, 1, 0);
    int cx = UX(148), cw = (UX(1256) - cx) / np;
    for (int i = 0; i < np; i++) {
        int on = pl == i && pk == k;
        dj_btn(cx + i * cw, y0, cw - UX(6), h0, on, DJ_PK, sampler_part_name(k, i, nm, sizeof nm), UF(22), HT_SPART, i, 0);
    }
    /* modules */
    float v[16]; sampler_values(v);
    char b[16][24];
    snprintf(b[0], 24, "%s", pl >= 0 ? sampler_part_name(pk, pl, nm, sizeof nm) : "-");
    { float L = v[1]; if (L < 1) snprintf(b[1], 24, "1/%d BEAT", (int)lroundf(1 / L)); else snprintf(b[1], 24, "%d BEAT%s", (int)L, L > 1 ? "S" : ""); }
    snprintf(b[2], 24, "%+d", (int)v[2]); snprintf(b[3], 24, "%s", v[3] > 0.5f ? "ON" : "OFF");
    snprintf(b[4], 24, "%d MS", (int)v[4]); snprintf(b[5], 24, "%d / S", (int)v[5]); snprintf(b[6], 24, "%d %%", (int)lroundf(v[6] * 100)); snprintf(b[7], 24, "%d %%", (int)lroundf(v[0] * 100));
    if (v[8] >= 1000) snprintf(b[8], 24, "%.1f KHZ", v[8] / 1000); else snprintf(b[8], 24, "%d HZ", (int)v[8]);
    snprintf(b[9], 24, "%d %%", (int)lroundf(v[9] * 100)); snprintf(b[10], 24, "%s", (int)v[10] == 0 ? "LP" : (int)v[10] == 1 ? "HP" : "BP"); snprintf(b[11], 24, "%d %%", (int)lroundf(v[11] * 100));
    { static const char *ET[6] = { "1/8", "1/4", "3/8", "1/2", "3/4", "1" }; static const float EV[6] = { 0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1 };
      int e = 0; for (int i = 0; i < 6; i++) if (fabsf(EV[i] - v[12]) < 0.01f) e = i; snprintf(b[12], 24, "%s BEAT", ET[e]); }
    snprintf(b[13], 24, "%d %%", (int)lroundf(v[13] * 100)); snprintf(b[14], 24, "%d %%", (int)lroundf(v[14] * 100)); snprintf(b[15], 24, "%d %%", (int)lroundf(v[15] * 100));
    { const char *l[4] = { "PART", "LENGTH", "PITCH", "REVERSE" }, *vv[4] = { b[0], b[1], b[2], b[3] };
      float fr[4] = { -1, log2f(v[1] / 0.25f) / 5, (v[2] + 12) / 24, -1 }; int m[4] = { 0, 8, 4, 0 }, t[4] = { -1, -1, -1, 0 };
      smod(UX(24), UY(176), "SAMPLER", l, vv, fr, m, t); }
    { const char *l[4] = { "GRAIN", "DENSITY", "SPRAY", "POSITION" }, *vv[4] = { b[4], b[5], b[6], b[7] };
      float fr[4] = { (v[4] - 40) / 260, (v[5] - 4) / 36, v[6] / 0.8f, v[0] }; int m[4] = { 1, 1, 3, 3 }, t[4] = { -1, -1, -1, -1 };
      smod(UX(318), UY(176), "GRANULAR", l, vv, fr, m, t); }
    { const char *l[4] = { "CUTOFF", "RESO", "TYPE", "MIX" }, *vv[4] = { b[8], b[9], b[10], b[11] };
      float fr[4] = { logf(v[8] / 200) / logf(80), v[9] / 0.9f, -1, v[11] }; int m[4] = { 2, 5, 0, 5 }, t[4] = { -1, -1, 1, -1 };
      smod(UX(612), UY(176), "FILTER", l, vv, fr, m, t); }
    { const char *l[4] = { "TIME", "FEEDBACK", "WIDTH", "MIX" }, *vv[4] = { b[12], b[13], b[14], b[15] };
      float fr[4] = { v[12], (v[13] - 0.2f) / 0.65f, v[14], v[15] / 0.7f }; int m[4] = { 7, 6, 7, 6 }, t[4] = { -1, -1, -1, -1 };
      smod(UX(906), UY(176), "ECHO", l, vv, fr, m, t); }
    { int x = UX(1194), y = UY(176); dj_btn(x, y, UX(62), UY(44), pl >= 0, WHITE_, pl >= 0 ? "STOP" : "-", UF(18), pl >= 0 ? HT_SPART : -1, -1, 0);
      /* DRYWET_V1: 0 = the grains alone, 100 = all through filter + echo */
      int fy = y + UY(50), fh = UY(100), w = UX(62); float dw = sampler_macro_get(8);
      dj_panel(x, fy, w, fh, 236);
      text_c(F_BOLD, UF(13), x + w / 2.f, fy + UY(4), WHITE_, "DRY/WET");
      char nb[8]; snprintf(nb, sizeof nb, "%d", (int)lroundf(dw * 100)); text_c(F_BOLD, UF(16), x + w / 2.f, fy + fh - UY(22), DJ_PK, nb);
      int ry = fy + UY(24), rh = UY(50), rx = x + w / 2 - UX(3);
      cola(WHITE_, 60); fill(rx, ry, UX(6), rh);
      int ky = ry + (int)((1 - dw) * (rh - UY(10)));
      col(DJ_PK); fill(rx, ky, UX(6), ry + rh - ky); fill(x + UX(10), ky, w - UX(20), UY(10));
      dj_hit(x, fy, w, fh, HT_SMAC, 8, 0, 0);
      if (g_djdrag.kind == HT_SMAC && g_djdrag.a == 8) { g_djdrag.y = ry + UY(5); g_djdrag.h = rh - UY(10); } }
    /* 8 macros */
    static const char *MAC[8] = { "1 THICK", "2 BRIGHT", "3 CLOUD", "4 PITCH", "5 FILTER", "6 ECHO", "7 AIR", "8 DECAY" };
    for (int i = 0; i < 8; i++) {
        int x = UX(24) + (int)(i * UX(154.6f)), y = UY(334), w = UX(149), h = UY(234);
        float m = sampler_macro_get(i);
        dj_panel(x, y, w, h, 236);
        text(F_BOLD, UF(20), x + UX(10), y + UY(8), WHITE_, MAC[i]);
        char nb[8]; snprintf(nb, sizeof nb, "%d", (int)lroundf(m * 100)); text_r(F_BOLD, UF(20), x + w - UX(10), y + UY(8), DJ_PK, nb);
        int ry = y + UY(50), rh = UY(140), rx = x + w / 2 - UX(3);
        cola(WHITE_, 60); fill(rx, ry, UX(6), rh);
        int ky = ry + (int)((1 - m) * (rh - UY(20)));
        col(DJ_PK); fill(rx, ky, UX(6), ry + rh - ky); fill(x + UX(22), ky, w - UX(44), UY(20));
        text_c(F_BOLD, UF(18), x + w / 2.f, y + h - UY(32), WHITE_, "MOVES 2");
        dj_hit(x, y, w, h, HT_SMAC, i, 0, 0);
        if (g_djdrag.kind == HT_SMAC && g_djdrag.a == i) { g_djdrag.y = ry + UY(10); g_djdrag.h = rh - UY(20); }
    }
    dj_strip(0, UY(576), UY(72)); dj_strip(1, UY(648), UY(72));
}

/* ---- touch for the tabs: called by mono_dj_touch -------------------------- */

/* ====================================================================
 *  INST_V1: HYPERSYNTH, the instrument of one track, opened from its icon
 * ==================================================================== */
static const char *ISL[4] = { "LEVEL", "DECAY", "TUNE", "DRIVE" };
static void inst_id(char *id, int n, int i) { snprintf(id, n, "%s.%c.%s", g_inst.g ? "R" : "L", 'A' + g_inst.t, i == 0 ? "level" : i == 1 ? "decay" : i == 2 ? "tune" : "drive"); }
static void inst_sl_set(int i, float v) { char id[24]; inst_id(id, sizeof id, i); groove_param_set(id, v < 0 ? 0 : v > 1 ? 1 : v); }
#include "monolith_rack.inc"   /* RACK_V1, SCALE_V1, LONGCLIP_V1 */
/* layout from ux/v8 (notesV, v8_07 / v8_08), 1280x720 units */
static void dj_inst(void) {
    int g = g_inst.g, t = g_inst.t, c = g_inst.c;
    Col tc = DJ_TR[t], dc = g ? DJ_R : DJ_L;
    /* header row: back, deck 3/4, tracks, playing, sound name, NOTES */
    int hy = UY(84), hh = UY(64);
    cola(BLACK_, 236); fill(UX(24), hy, UX(96), hh);
    tri(UX(50), hy + hh / 2, UX(66), hy + UY(18), UX(66), hy + hh - UY(18), WHITE_);
    text(F_BOLD, UF(22), UX(74), hy + UY(20), WHITE_, "DJ");
    dj_hit(UX(24), hy, UX(96), hh, HT_ICLOSE, 0, 0, 0);
    col(dc); fill(UX(128), hy, UX(58), hh);
    text_c(F_BOLD, UF(34), UX(157), hy + UY(10), BLACK_, g ? "4" : "3");
    dj_hit(UX(128), hy, UX(58), hh, HT_IDECK, 0, 0, 0);
    for (int k = 0; k < 4; k++) {
        int x = UX(194 + 98 * k), w = UX(92);
        char L[2] = { (char)('A' + k), 0 };
        if (k == t) { col(DJ_TR[k]); fill(x, hy, w, hh); col(WHITE_); frame(x, hy, w, hh); frame(x + 1, hy + 1, w - 2, hh - 2); }
        else { cola(BLACK_, 236); fill(x, hy, w, hh); }
        text(F_BOLD, UF(26), x + UX(14), hy + UY(16), k == t ? BLACK_ : DJ_TRT[k], L);
        dj_icon(k, x + UX(40), hy + UY(18), UY(28), k == t ? BLACK_ : DJ_TR[k]);
        dj_hit(x, hy, w, hh, HT_ITRK, k, 0, 0);
    }
    int pl = groove_playing_g(g, t), qd = groove_queued_g(g, t);
    { int x = UX(600), w = UX(124), on = pl == c, blink = (SDL_GetTicks() / 250) & 1;      /* plays / stops the chosen clip */
      int wait = qd == c || (on && qd == -1);
      if (on || (wait && blink)) { col(tc); fill(x, hy, w, hh); } else { cola(BLACK_, 236); fill(x, hy, w, hh); cola(tc, 200); frame(x, hy, w, hh); }
      Col ic = on || (wait && blink) ? BLACK_ : WHITE_;
      if (on) { col(ic); fill(x + UX(16), hy + UY(21), UX(22), UY(22)); } else tri(x + UX(40), hy + hh / 2, x + UX(16), hy + UY(18), x + UX(16), hy + hh - UY(18), ic);
      char nb[8]; snprintf(nb, sizeof nb, "%c%d", 'A' + t, c + 1);
      text_c(F_BOLD, UF(30), x + UX(82), hy + UY(14), ic, nb);
      if (on) { col(WHITE_); fill(x, hy + hh - UY(5), (int)(w * (groove_clip_pos(g, t) + 1) / (16.f * groove_bars(g, t, c))), UY(5)); }
      dj_hit(x, hy, w, hh, HT_IPLAY, 0, 0, 0); }
    { int x = UX(732), w = UX(268), ed, pre = groove_snd_preset(g, t, &ed);      /* < the sound > */
      char nm[32]; snprintf(nm, sizeof nm, "%s%s", groove_snd_name(t, pre), ed ? " *" : "");
      sy_stepper(x, hy, w, hh, nm, UF(26), HT_IPSTEP, 0); }
    dj_btn(UX(1008), hy, UX(122), hh, !g_inst.snd, WHITE_, "NOTES", UF(24), HT_IVIEW, 0, 0);
    dj_btn(UX(1134), hy, UX(122), hh, g_inst.snd, WHITE_, "RACK", UF(24), HT_IVIEW, 1, 0);
    if (g_inst.snd) inst_rack(tc); else inst_notes(tc);
    dj_strips();
}
static int inst_touch_down(DjHit *h, int x, int y) {
    (void)y;
    if (rack_touch_down(h, x)) return 1;              /* RACK_V1, SCALE_V1 */
    switch (h->kind) {
    case HT_INST: g_inst.open = 1; g_inst.g = h->a; g_inst.t = h->b; g_inst.clr_ms = 0;
        g_inst.c = groove_playing_g(h->a, h->b) >= 0 ? groove_playing_g(h->a, h->b) : 0; return 1;
    case HT_ICLOSE: g_inst.open = 0; return 1;
    case HT_IDECK: g_inst.g = !g_inst.g; g_inst.clr_ms = 0; g_inst.c = groove_playing_g(g_inst.g, g_inst.t) >= 0 ? groove_playing_g(g_inst.g, g_inst.t) : 0; return 1;
    case HT_IROW: groove_audition(g_inst.g, g_inst.t, groove_melodic(g_inst.g, g_inst.t) ? groove_degree_semi(g_inst.g, h->a) : h->a); return 1;
    case HT_ITRK: g_inst.t = h->a; g_inst.clr_ms = 0; g_inst.c = groove_playing_g(g_inst.g, h->a) >= 0 ? groove_playing_g(g_inst.g, h->a) : 0; return 1;
    case HT_ICLIP: g_inst.c = h->a; g_inst.clr_ms = 0; return 1;
    case HT_ISTEP:
        if (groove_melodic(g_inst.g, g_inst.t)) groove_note_toggle(g_inst.g, g_inst.t, g_inst.c, h->a, h->b);
        else groove_step_toggle(g_inst.g, g_inst.t, g_inst.c, h->a, h->b);
        if (groove_auto_on(g_inst.g)) { groove_auto_g(g_inst.g, 0); ui_toast("%s CLIPS: YOU PLAY THEM NOW (AI OFF)", g_inst.g ? "R" : "L"); }
        return 1;
    case HT_IPLAY: {
        int g = g_inst.g, t = g_inst.t, c = g_inst.c;
        if (groove_playing_g(g, t) == c) groove_launch_g(g, t, groove_queued_g(g, t) == -1 ? c : -1);
        else groove_launch_g(g, t, c);
        return 1; }
    case HT_ICLR:
        if (g_inst.clr_ms && SDL_GetTicks() - g_inst.clr_ms < 1500) { groove_clip_clear(g_inst.g, g_inst.t, g_inst.c); g_inst.clr_ms = 0; ui_toast("CLIP CLEARED"); }
        else g_inst.clr_ms = SDL_GetTicks();
        return 1;
    case HT_ISL: g_djdrag.kind = HT_ISL; g_djdrag.a = h->a; g_djdrag.x = h->x + UX(16); g_djdrag.w = h->w - UX(32); inst_sl_set(h->a, (float)(x - g_djdrag.x) / g_djdrag.w); return 1;
    }
    return 0;
}
#include "monolith_visual.inc"   /* STACK_V1 */
#include "monolith_macros.inc"   /* MONOPAD_V1 */
#include "monolith_controls.inc"
#include "monolith_transport.inc"
#include "monolith_gamepad.inc"
#include "monolith_room.inc"      /* ROOM_V1 */
#include "monolith_midimap.inc"   /* MIDIMAP_V1 */

/* FXSTUCK_V1: a hold whose finger-up never came (focus lost, a second finger, a new touch)
 * is let go here, so a held video effect, DJ FX fader or SELECT card never stays on. */
void mono_hold_release(void) {
    if (g_djdrag.kind == HT_FXPAD) live_fx(g_djdrag.a, 0);
    else if (g_djdrag.kind == HT_VDJF) { int i = g_djdrag.a; g_mono.held[i] = 0; if (!g_mono.lock[i]) g_mono.rel_at[i] = now_seconds(); }
    else if (g_djdrag.kind == HT_MCARD) mapping_action(g_djdrag.a, 0);
    else return;
    g_djdrag.kind = -1;
}
static int mono_macros_up(void) { return g_mac.open && !g_ctl_open; }
void mono_search_sets(void) { mono_tab_set(TAB_SEARCH); g_ss.mode = SM_SETS; g_ss.sel = sets_active() >= 0 ? sets_active() : 0; g_ss.scroll = 0; g_ss.kb = 0; }   /* NOFINDER_V1 */
/* WHEEL_V1: the mouse wheel scrolls the list under the pointer (Monton 12-24: "problemas al hacer scroll con el mouse") */
int mono_dj_wheel(int x, int y, int dy) {
    if (!dy || g_ctl_open || g_mac.open) return 0;
    int kind = -1;
    for (int i = g_ndjhit - 1; i >= 0; i--) { DjHit *h = &g_djhit[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) { kind = h->kind; break; } }
    if (g_mono_tab == TAB_VISUAL) {
        if (kind == HT_VIMG || kind == HT_VPAGE) { int n = mono_image_count(), pages = n > 0 ? (n + 14) / 15 : 1; g_vis.page = (g_vis.page - (dy > 0 ? 1 : -1) + pages) % pages; return 1; }
        if (!g_vis.add && (kind == HT_VEYE || kind == HT_VROW || kind == HT_VWET || kind == HT_VMOVE || (x >= UX(268) && x < UX(712) && y >= UY(84) && y < UY(500)))) {
            g_vis.scroll -= dy > 0 ? 1 : -1; if (g_vis.scroll < 0) g_vis.scroll = 0;   /* the top is clamped when drawn */
            return 1; }
    }
    if (g_mono_tab == TAB_SEARCH && kind == HT_SROW) { g_ss.scroll -= (dy > 0 ? 1 : -1) * S_RH; ss_clamp_scroll(); return 1; }
    return 0;
}
static int tabs_touch_down(DjHit *h, int x, int y) {
    if (inst_touch_down(h, x, y)) return 1;
    if (vis_touch_down(h, x, y)) return 1;
    if (kits_touch_down(h)) return 1;
    if (macros_touch_down(h, x, y) || controls_touch_down(h, x, y) || audio_touch_down(h, x, y)) return 1;
    switch (h->kind) {
    case HT_SMODE: g_ss.mode = h->a; g_ss.sel = h->a == SM_FOLDERS && g_lib.n > 1 && g_lib.e[0].kind == LIB_UP ? 1 : h->a == SM_SETS && sets_active() >= 0 ? sets_active() : 0; g_ss.scroll = 0; g_ss.kb = 0; g_ss.sig = 0; return 1;
    case HT_SBAR: g_ss.kb = 1; return 1;
    case HT_SBTN: ss_button(h->a, h->b); return 1;
    case HT_SKEY: { int c = h->a; const char *D = "QWERTYUIOP", *p = c >= 'A' && c <= 'Z' ? strchr(D, c) : NULL;
                    if (g_kb_digits && p) c = "1234567890"[p - D];
                    ss_type(c >= 'A' && c <= 'Z' ? tolower(c) : c); return 1; }
    case HT_SROW:
        g_djdrag.kind = HT_SROW; g_djdrag.y = y; g_ss.scroll0 = g_ss.scroll; g_ss.moved = 0; return 1;
    case HT_LPAD:
        if (h->a == -1) mono_auto_toggle();
        else if (h->a == -2) { g_live_latch = !g_live_latch;
            if (!g_live_latch) {                    /* FXSTUCK_V1: LATCH off lets go of every pad it left on */
                int n = 0; for (int i = 0; i < 6; i++) { int m = FXMO[i]; if (g_mono.lock[m]) { g_mono.lock[m] = 0; g_mono.held[m] = 0; g_mono.rel_at[m] = now_seconds(); n++; } }
                if (n) ui_toast("LATCH OFF: %d PAD%s RELEASED", n, n > 1 ? "S" : "");
            } }
        else mono_layer_tap(h->a);
        return 1;
    case HT_FXPAD: live_fx(h->a, 1); g_djdrag.kind = HT_FXPAD; g_djdrag.a = h->a; return 1;
    case HT_HDECK: g_live_deck = h->a; return 1;
    case HT_HAUTO: hyper_auto(!hyper_auto_on()); ui_toast(hyper_auto_on() ? "AUTO EDITS ON: THE AI CUTS ON BARS 4 AND 8" : "AUTO EDITS OFF"); return 1;
    case HT_HGEST: live_gesture(h->a); return 1;
    case HT_HSIZE: g_live_size = h->a; return 1;
    case HT_8TRK: { int again = g_8trk == h->a; g_8trk = h->a; lib_track(h->a, again); return 1; }
    case HT_8STEP: {
        int t = g_8trk, c = t8_clip(t);
        t8_touch_you(); groove_step_toggle(2, t, c, 0, h->a); t8_ensure_playing(t); return 1; }
    case HT_8ACC: {
        int t = g_8trk, c = t8_clip(t), v = groove_step(2, t, c, 0, h->a);
        t8_touch_you(); groove_step_set(2, t, c, 0, h->a, v >= 120 ? 100 : 127); t8_ensure_playing(t); return 1; }
    case HT_8GRID: {
        int t = h->a, c = t8_clip(t);
        g_8trk = t; t8_touch_you(); groove_step_toggle(2, t, c, 0, h->b); t8_ensure_playing(t); return 1; }
    case HT_8PAT: {
        t8_touch_you();
        int any = 0;
        for (int t = 0; t < 8; t++) if (groove_playing_g(2, t) >= 0 || groove_queued_g(2, t) >= 0) { groove_launch_g(2, t, h->a); any = 1; }
        if (!any) { groove_launch_g(2, 0, h->a); groove_launch_g(2, 1, h->a); groove_launch_g(2, 3, h->a); groove_launch_g(2, 7, h->a); }
        return 1; }
    case HT_8VAR: groove_variation(2); ui_toast(BEAT_NAME ": AI VARIATION ON THE NEXT BAR"); return 1;
    case HT_8MUTE:
        if (!g_8mute) { g_8mute_lvl = groove_param_get("808.level"); groove_param_set("808.level", 0); g_8mute = 1; }
        else { groove_param_set("808.level", g_8mute_lvl); g_8mute = 0; }
        return 1;
    case HT_8CLR:
        if (g_8clear_at && SDL_GetTicks() - g_8clear_at < 2500) { groove_clip_clear(2, g_8trk, t8_clip(g_8trk)); g_8clear_at = 0; ui_toast("%s PATTERN CLEARED", TRK8[g_8trk]); }
        else g_8clear_at = SDL_GetTicks();
        return 1;
    case HT_8SL: g_djdrag.kind = HT_8SL; g_djdrag.a = h->a; g_djdrag.x = h->x + UX(16); g_djdrag.w = h->w - UX(32); t8_sl_set(h->a, (float)(x - g_djdrag.x) / g_djdrag.w); return 1;
    case HT_SPART: if (h->a < 0 || (sampler_playing() == h->a && sampler_deck() == live_k())) sampler_stop(); else sampler_play(live_k(), h->a); return 1;
    case HT_SMOD: if (h->a == 0) sampler_toggle_rev(); else sampler_cycle_type(); return 1;
    case HT_SMAC: g_djdrag.kind = HT_SMAC; g_djdrag.a = h->a; if (h->a == 8) { g_djdrag.y = h->y + UY(29); g_djdrag.h = UY(40); } else { g_djdrag.y = h->y + UY(60); g_djdrag.h = UY(120); }
        sampler_macro_set(h->a, 1.f - (float)(y - g_djdrag.y) / g_djdrag.h); return 1;
    }
    return 0;
}
static int tabs_touch_move(int x, int y) {
    if (vis_touch_move(x, y) || macros_touch_move(x, y)) return 1;
    switch (g_djdrag.kind) {
    case HT_SROW: {
        int dy = y - g_djdrag.y;
        if (abs(dy) > UY(12)) g_ss.moved = 1;
        if (g_ss.moved) { g_ss.scroll = g_ss.scroll0 - dy / g_djsy; ss_clamp_scroll(); }
        return 1; }
    case HT_8SL: t8_sl_set(g_djdrag.a, (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;
    case HT_ISYN: rk_set(g_djdrag.a, (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;   /* SYNTH_V1 */
    case HT_ISL: inst_sl_set(g_djdrag.a, (float)(x - g_djdrag.x) / (g_djdrag.w > 1 ? g_djdrag.w : 1)); return 1;
    case HT_SMAC: sampler_macro_set(g_djdrag.a, 1.f - (float)(y - g_djdrag.y) / (g_djdrag.h > 1 ? g_djdrag.h : 1)); return 1;
    case HT_FXPAD: return 1;
    }
    return 0;
}
static void tabs_touch_up(int x, int y) {
    (void)x;
    vis_touch_up(); macros_touch_up();
    if (g_djdrag.kind == HT_FXPAD) live_fx(g_djdrag.a, 0);
    if (g_djdrag.kind == HT_SROW && !g_ss.moved) {
        int r = (int)((y / g_djsy - S_LY) / S_RH) + (int)(g_ss.scroll / S_RH + 0.5f);
        if (r >= 0 && r < g_ss.nf) {
            if (r == g_ss.sel) { char t[300], s[300]; const char *p; int kind; ss_row(r, t, sizeof t, s, sizeof s, &p, &kind); if (kind != LIB_TRACK) ss_open_row(r); }
            else g_ss.sel = r;
        }
    }
}

static void draw_tab_body(void) {
    switch (g_mono_tab) {
    case TAB_SEARCH: draw_search(); break;
    case TAB_LIVE: draw_live(); break;
    case TAB_808: draw_808(); break;
    case TAB_SAMPLER: draw_sampler(); break;
    case TAB_VISUAL: draw_visual(); break;
    }
}
