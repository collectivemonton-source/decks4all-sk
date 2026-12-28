/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decks4all: entry point, pad input, frame loop, offline test mode.
 *
 * Input: press() / release() get every pad button (and the keyboard, mapped
 * onto the same buttons); on the deck screen they go through the mapping
 * (mapping.c: three layers, plain / SELECT held / START held), on the other
 * screens each screen handles its buttons here (browser, settings pages,
 * editor). continuous() reads the sticks every frame.
 *
 * Frame loop: draw only when something changed or plays; idle for 2 s drops
 * to ~15 fps, 3 s more to ~4 fps (battery and heat on the handheld).
 *
 * Test mode (OD2_TEST=1, run_test): no audio device, no window; the engine is
 * rendered block by block as fast as it goes and a script drives it:
 * OD2_SCRIPT="0:A.play,5:shot=a.png". run_cmd() is the command list -- a new
 * command is one more IS("name") line there. See docs/ARCHITECTURE.md. */
#define _GNU_SOURCE
#include "od2.h"
#include "room.h"
#include "fxhost.h"   /* FXHOST_V1 */
#ifdef OD2_DRAWCOUNT
#include "../test/drawcount.h"
DrawCount g_drawcount;                          /* make drawcount: see test/drawcount.h */
#endif
#include "plat.h"
#include "../third_party/stb_image_write.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

double now_seconds(void) {
#if defined(_WIN32)
    static double inv; if (!inv) inv = 1.0 / (double)SDL_GetPerformanceFrequency();
    return (double)SDL_GetPerformanceCounter() * inv;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
#endif
}

/* SDL_Delay is intentionally coarse on handheld Linux: asking it for one
 * millisecond can sleep for 2--4 ms and makes the jog/waveform frame cadence
 * visibly uneven. Sleep while there is useful work left, then finish the last
 * couple of milliseconds with a short monotonic spin. Audio remains in SDL's
 * callback thread; this only stabilizes the UI pacing deadline. */
static void pace_until(double deadline) {
    for (;;) {
        double left = deadline - now_seconds();
        if (left <= 0) return;
        if (left > 0.002) {
            Uint32 ms = (Uint32)((left - 0.001) * 1000.0);
            if (ms > 0) { SDL_Delay(ms); continue; }
        }
        /* A bounded sub-millisecond spin avoids SDL timer quantization. */
        while (now_seconds() < deadline) { }
        return;
    }
}
void od2_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[%8.2f] ", now_seconds());
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static int envi(const char *k, int d) { const char *v = getenv(k); return v && *v ? atoi(v) : d; }
static float envf(const char *k, float d) { const char *v = getenv(k); return v && *v ? (float)atof(v) : d; }
static const char *envs(const char *k, const char *d) { const char *v = getenv(k); return v && *v ? v : d; }

static char g_music[1024], g_data[1024], g_cache[1024];
const char *od2_data_dir(void) { return g_data; }   /* NANO_V1 */
static Uint32 g_quit_hold;   /* MONOLITH: when SELECT+START went down, 0 none */
static int  g_pending_cue[2];
static int  g_quit;                 /* SK_ESC_FIX_V3 */
static double g_esc_t = -10;
#define QUIT(why) do { od2_log("quit: %s", why); g_quit = 1; } while (0)
static int  g_editor_hot_pending[B_COUNT], g_editor_hot_deleted[B_COUNT], g_editor_hot_slot[B_COUNT];

/* ---- pad ----------------------------------------------------------------- */
/* Logical buttons are named by the LABEL printed on the R36 Ultra, which is
 * Nintendo-style: A right, B bottom, X top, Y left. Physical positions come
 * from ROCKNIX's own map (DEVICE_BTN_EAST etc.), passed in by the launcher. */
const char *BNAME[B_COUNT] = { "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START",
                               "L3", "R3", "UP", "DOWN", "LEFT", "RIGHT" };
static int    g_map[64];
static int    g_held[B_COUNT];
static Uint32 g_down_at[B_COUNT], g_repeat_at[B_COUNT];
static int    g_swallow[B_COUNT];                     /* QUITASK_V1: a press the quit card ate; its release does nothing */
static int    g_axis[4];
static double g_last_input;              /* idle throttling: last button / stick activity */
static double g_start;
static float  g_inv[4];
static SDL_Joystick *g_joy;
static SDL_GameController *g_gc;          /* desktop: any standard gamepad, by position */
int g_desktop;                             /* not started by the PortMaster launcher */
static int g_pad_native;                   /* raw joystick indices (ROCKNIX map / pad.conf) */
static int pad_native(void) {
    const char *p = getenv("OD2_PAD");
    if (p && !strcmp(p, "native")) return 1;
    if (p && !strcmp(p, "gc")) return 0;
    static const char *K[] = { "OD2_BTN_EAST", "OD2_BTN_SOUTH", "OD2_BTN_NORTH", "OD2_BTN_WEST", "OD2_BTN_START", "OD2_BTN_SELECT" };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) if (getenv(K[i]) && *getenv(K[i])) return 1;
    return 0;
}

static void pad_config(void) {
    for (int i = 0; i < 64; i++) g_map[i] = -1;
    struct { const char *env; int def; int btn; } m[] = {
        { "OD2_BTN_EAST", 1, B_A }, { "OD2_BTN_SOUTH", 0, B_B }, { "OD2_BTN_NORTH", 2, B_X }, { "OD2_BTN_WEST", 3, B_Y },
        { "OD2_BTN_L1", 4, B_L1 }, { "OD2_BTN_R1", 5, B_R1 }, { "OD2_BTN_L2", 6, B_L2 }, { "OD2_BTN_R2", 7, B_R2 },
        { "OD2_BTN_SELECT", 8, B_SELECT }, { "OD2_BTN_START", 9, B_START },
        { "OD2_BTN_L3", 11, B_L3 }, { "OD2_BTN_R3", 12, B_R3 },
        { "OD2_BTN_UP", 13, B_UP }, { "OD2_BTN_DOWN", 14, B_DOWN }, { "OD2_BTN_LEFT", 15, B_LEFT }, { "OD2_BTN_RIGHT", 16, B_RIGHT },
    };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        int idx = envi(m[i].env, m[i].def);
        if (idx >= 0 && idx < 64) g_map[idx] = m[i].btn;
    }
    g_axis[0] = envi("OD2_AXIS_LX", 0); g_axis[1] = envi("OD2_AXIS_LY", 1);
    g_axis[2] = envi("OD2_AXIS_RX", 2); g_axis[3] = envi("OD2_AXIS_RY", 3);
    g_inv[0] = envi("OD2_INVERT_LX", 0) ? -1 : 1; g_inv[1] = envi("OD2_INVERT_LY", 0) ? -1 : 1;
    g_inv[2] = envi("OD2_INVERT_RX", 0) ? -1 : 1; g_inv[3] = envi("OD2_INVERT_RY", 0) ? -1 : 1;
}

/* APAD_V1: on Android the pad comes straight from the activity (Player.java), not through SDL: on
 * Monton's phone SDL never opened his Xbox pad and passed its buttons on as keys (SELECT = Escape = quit). */
static _Atomic int g_ap_here, g_ap_ax[4]; static Uint32 g_ap_ev;
void plat_pad_button(int b, int down) { if (!g_ap_ev || b < 0 || b >= B_COUNT) return; SDL_Event e; SDL_zero(e); e.type = g_ap_ev; e.user.code = b; e.user.data1 = down ? (void *)1 : NULL; SDL_PushEvent(&e); }
void plat_pad_axis(int a, float v) { if (a >= 0 && a < 4) atomic_store(&g_ap_ax[a], (int)(v * 32767)); }
void plat_pad_here(int on) { atomic_store(&g_ap_here, on); if (!on) { for (int a = 0; a < 4; a++) atomic_store(&g_ap_ax[a], 0); plat_pad_button(0, -1); } }

static float g_fake_axis[4]; static int g_fake_on;   /* test mode: stickAx= etc. */
static float axis(int a) {
    float v;
    if (g_fake_on) return g_fake_axis[a];
    if (atomic_load(&g_ap_here)) v = atomic_load(&g_ap_ax[a]) / 32767.f;
    else if (g_gc) {
        static const SDL_GameControllerAxis ax[4] = { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY,
                                                      SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY };
        v = SDL_GameControllerGetAxis(g_gc, ax[a]) / 32767.f;
    } else if (g_joy) v = SDL_JoystickGetAxis(g_joy, g_axis[a]) / 32767.f * g_inv[a];
    else return 0;
    float dz = envf("OD2_DEADZONE", 0.14f), av = fabsf(v);
    if (av < dz) return 0;
    v = (v < 0 ? -1 : 1) * (av - dz) / (1 - dz);
    return v > 1 ? 1 : v < -1 ? -1 : v;
}

/* ---- actions ------------------------------------------------------------- */

static void browse_to(const char *dir, const char *select_path);
static void load_to(int k) {
    int reference=g_set.single==1 && k==1;
    if (layout_single_deck()) k = 0;
    if (g_lib.n == 0) return;
    if (g_lib.e[g_ui.sel].kind != LIB_TRACK) {         /* a folder: open it */
        char p[1024]; snprintf(p, sizeof p, "%s", g_lib.e[g_ui.sel].path);
        browse_to(p, NULL); return;
    }
    if (reference) {
        guide_select(g_lib.e[g_ui.sel].path,g_lib.e[g_ui.sel].title);
        g_ui.browser=0; return;
    }
    Deck *d = &g_eng.deck[k];
    if (d->playing) { ui_toast("DECK %c is playing -- pause it to load", 'A' + k); return; }
    LibEntry *e = &g_lib.e[g_ui.sel];
    Track *t = track_load(e->path, g_eng.rate, g_cache, 1);
    deck_load(d, t);
    g_pending_cue[k] = 1;
    g_ui.browser = 0;
    ui_toast("DECK %c: %s", 'A' + k, e->title);
}
static void service_remote_library_request(void) {
    if (g_set.sharing != 3 || remote_library_client()) return;
    int ix=link_remote_library_take_request(); if (ix<0) return;
    if(ix>=g_lib.n) return;
    if(g_lib.e[ix].kind!=LIB_TRACK) {
        char dir[1024];
        snprintf(dir,sizeof dir,"%s",g_lib.e[ix].path);
        browse_to(dir,NULL);
        return;
    }
    int saved=g_ui.sel, browser=g_ui.browser;
    g_ui.sel=ix; load_to(link_remote_library_request_deck());
    g_ui.sel=saved; g_ui.browser=browser;
}
void remote_grid_open(int row) {
    if (!library_host() || row<0 || row>=g_lib.n || g_lib.e[row].kind!=LIB_TRACK) return;
    editor_open(g_lib.e[row].path,g_cache);
}

/* ---- remote control (MCP DJ) ---------------------------------------------------
 * Every 0.5 s: if $DATA/remote_load_A.txt or _B.txt exists, its first line is a
 * file path to load on that deck (only while the deck is paused); the file is
 * removed. Every 1 s the deck state is written to $DATA/remote_state.json so
 * a controller can read what is loaded, playing and its BPM. */
static void remote_load_one(int k) {
    char f[1100]; snprintf(f, sizeof f, "%s/remote_load_%c.txt", g_data, 'A' + k);
    FILE *fp = fopen(f, "r");
    if (!fp) return;
    char path[1024] = ""; if (!fgets(path, sizeof path, fp)) path[0] = 0;
    fclose(fp); remove(f);
    size_t n = strlen(path); while (n && (path[n-1] == '\n' || path[n-1] == '\r' || path[n-1] == ' ')) path[--n] = 0;
    if (!path[0]) return;
    Deck *d = &g_eng.deck[k];
    if (d->playing) { ui_toast("DECK %c is playing -- pause it to load", 'A' + k); return; }
    FILE *chk = fopen(path, "rb");
    if (!chk) { ui_toast("remote: file not found"); return; }
    fclose(chk);
    deck_load(d, track_load(path, g_eng.rate, g_cache, 1));
    g_pending_cue[k] = 1;
    ui_toast("DECK %c: remote load", 'A' + k);
}
/* SK_REMOTE_SEARCH_V5: $DATA/remote_search.txt = a search text from the MCP */
static void sk_send_query(void);
static int g_br_allow;                                /* PADMAP_V1: the old finder was opened on purpose */
static void remote_search(void) {
    char f[1100]; snprintf(f, sizeof f, "%s/remote_search.txt", g_data);
    FILE *fp = fopen(f, "r");
    if (!fp) return;
    char q[sizeof g_sk.q]; if (!fgets(q, sizeof q, fp)) q[0] = 0;
    fclose(fp); remove(f);
    size_t n = strlen(q); while (n && (q[n-1] == '\n' || q[n-1] == '\r')) q[--n] = 0;
    for (char *c = q; *c; c++) if (*c == '\t') *c = ' ';
    snprintf(g_sk.q, sizeof g_sk.q, "%s", q);
    g_sk.open = 1; g_sk.kb = 0; g_ui.browser = 1; g_br_allow = 1;
    sk_send_query();
    ui_toast("Claude: %s", q[0] ? q : "your music");
    od2_log("sk: remote search seq %d: %s", g_sk.sent_seq, q);
}
/* HOTCUE_V1: $DATA/remote_hot_A.txt / _B.txt, one command a line:
 *   set N SECONDS | clear N | press N | clearall | loopbar BEATS | loopoff */
static void remote_hot_one(int k) {
    char f[1100]; snprintf(f, sizeof f, "%s/remote_hot_%c.txt", g_data, 'A' + k);
    FILE *fp = fopen(f, "r");
    if (!fp) return;
    Deck *d = &g_eng.deck[k];
    char line[160];
    while (fgets(line, sizeof line, fp)) {
        int n; double s; float b;
        if (sscanf(line, " set %d %lf", &n, &s) == 2) deck_hot_set(d, n, s);
        else if (sscanf(line, " clear %d", &n) == 1) deck_hot_set(d, n, -1);
        else if (sscanf(line, " press %d", &n) == 1) deck_hot_press(d, n);
        else if (!strncmp(line, "clearall", 8)) deck_hot_clear_all(d);
        else if (sscanf(line, " loopbar %f", &b) == 1) { if (d->loop_on || d->loop_arm) deck_loop_bar(d, b); deck_loop_bar(d, b); }
        else if (!strncmp(line, "loopoff", 7)) { if (d->loop_on || d->loop_arm) deck_loop_bar(d, 0); }
    }
    fclose(fp); remove(f);
}
/* FXHOST_V1: $DATA/remote_fx.txt, one command a line, slot A, B or M (master):
 *   freeze A 4      arm the freeze: fires on the next downbeat, loops the last 4 beats (1 2 4 8)
 *   unfreeze A      release (6 ms glide)
 *   mix A 0.7       freeze wet level 0..1
 *   bypass M 1      bypass the slot's CLAP plugin (0 = on)                          */
static void remote_fx(void) {
    char f[1100]; snprintf(f, sizeof f, "%s/remote_fx.txt", g_data);
    FILE *fp = fopen(f, "r");
    if (!fp) return;
    char line[160], c; int b; float m;
    while (fgets(line, sizeof line, fp)) {
        if (sscanf(line, " freeze %c %d", &c, &b) == 2) fxhost_freeze(fxhost_slot(c), 1, b);
        else if (sscanf(line, " freeze %c", &c) == 1) fxhost_freeze(fxhost_slot(c), 1, 4);
        else if (sscanf(line, " unfreeze %c", &c) == 1) fxhost_freeze(fxhost_slot(c), 0, 4);
        else if (sscanf(line, " mix %c %f", &c, &m) == 2) fxhost_freeze_mix(fxhost_slot(c), m);
        else if (sscanf(line, " bypass %c %d", &c, &b) == 2) fxhost_clap_bypass(fxhost_slot(c), b);
    }
    fclose(fp); remove(f);
}
static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; s && *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); if ((unsigned char)*s >= 0x20) fputc(*s, f); }
    fputc('"', f);
}
/* SETS_V1: $DATA/remote_set.txt from the MCP, one command a line:
 *   add<TAB>set name<TAB>path[<TAB>title]   (makes the set when it is new)
 *   active<TAB>set name    rename<TAB>old<TAB>new    new<TAB>set name
 *   genius<TAB>on|off   (GENIUS_V1: how AUTOMIX picks the next track) */
static void remote_set(void) {
    char f[1100]; snprintf(f, sizeof f, "%s/remote_set.txt", g_data);
    FILE *fp = fopen(f, "r");
    if (!fp) return;
    char line[2400]; int n = 0;
    while (fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\r\n")] = 0;
        char *a = line, *b = strchr(a, '\t'); if (!b) continue; *b++ = 0;
        char *c = strchr(b, '\t'); if (c) *c++ = 0;
        char *d = c ? strchr(c, '\t') : NULL; if (d) *d++ = 0;
        int i = sets_find(b);
        if (!strcmp(a, "add") && c && *c) {
            FILE *chk = fopen(c, "rb"); if (!chk) continue; fclose(chk);
            if (i < 0) i = sets_create(b);
            if (i >= 0 && sets_add(i, c, d && *d ? d : (strrchr(c, '/') ? strrchr(c, '/') + 1 : strrchr(c, '\\') ? strrchr(c, '\\') + 1 : c))) n++;
        } else if (!strcmp(a, "active")) { if (i < 0) i = sets_create(b); if (i >= 0) { sets_set_active(i); ui_toast("SET ACTIVE: %s", sets_name(i)); } }
        else if (!strcmp(a, "new")) { if (i < 0 && sets_create(b) >= 0) ui_toast("NEW SET: %s", b); }
        else if (!strcmp(a, "rename") && c && i >= 0) sets_rename(i, c);
        else if (!strcmp(a, "automix")) {                     /* REMOTE_AUTOMIX_V1: automix<TAB>on|off */
            int want = !strcmp(b, "on") || !strcmp(b, "1");
            if ((g_set.automix != 0) != want) automix_toggle();
        }
        else if (!strcmp(a, "play") && (b[0] == 'A' || b[0] == 'B')) {   /* REMOTE_AUTOMIX_V1: play<TAB>A|B */
            Deck *dk = &g_eng.deck[b[0] - 'A'];
            if (dk->track && !dk->playing) deck_play(dk);
        }
        else if (!strcmp(a, "formula")) {                     /* GROOVE_V1: formula<TAB>A1+B3 [<TAB>L|R|808] */
            int g = !c ? 2 : !strcmp(c, "L") ? 0 : !strcmp(c, "R") ? 1 : 2;
            if (groove_formula_g(g, b)) ui_toast("MONOLITH // %s", b);
        }
        else if (!strcmp(a, "groove")) {
            if (!strcmp(b, "off")) { groove_stop(); groove_auto(0, 0); }
            else if (!strcmp(b, "auto")) groove_auto(1, 0);
            else if (!strcmp(b, "hold")) groove_auto(0, 0);
        }
        else if (!strcmp(a, "nanolearn")) mono_nano_learn();   /* NANO_V1 */
        else if (!strcmp(a, "fxsave")) { mono_st_save(); ui_toast("FX STACK SAVED"); }   /* REMOTE_FX_V1: VISUAL stack from outside */
        else if (!strcmp(a, "fxeye") || !strcmp(a, "fxwet")) {   /* fxeye<TAB>layer<TAB>on|off   fxwet<TAB>layer<TAB>0..100 */
            int li = -2; for (int k = 0; k < mono_st_count(); k++) if (!strcasecmp(mono_st_name(k), b)) { li = k; break; }
            if (!strcasecmp(b, "DJ FX")) li = -1;
            if (li > -2 && c) {
                if (a[2] == 'e') mono_st_set_on(li, !strcmp(c, "on") || !strcmp(c, "1"));
                else mono_st_set_wet(li, (float)atof(c) / 100.f);
                ui_toast("%s: %s %s", b, a[2] == 'e' ? "EYE" : "MIX", c);
            }
        }
        else if (!strcmp(a, "hyper")) hyper_auto(!strcmp(b, "on") || !strcmp(b, "1"));   /* HYPER_V1 */
        else if (!strcmp(a, "genius")) { g_set.automix_pick = !strcmp(b, "on") || !strcmp(b, "1"); settings_save(); ui_toast("AUTOMIX next track: %s", g_set.automix_pick ? "GENIUS" : "IN ORDER"); }   /* GENIUS_V1 */
    }
    fclose(fp); remove(f);
    if (n) ui_toast("SET: %d track%s added", n, n == 1 ? "" : "s");
}
static void remote_poll(void) {
    static double last_load, last_state;
    double now = now_seconds();
    if (now - last_load >= 0.5) { last_load = now; remote_load_one(0); remote_load_one(1); remote_search(); remote_hot_one(0); remote_hot_one(1); remote_fx(); remote_set(); }
    if (now - last_state < 1.0) return;
    last_state = now;
    char f[1100], tmp[1110]; snprintf(f, sizeof f, "%s/remote_state.json", g_data); snprintf(tmp, sizeof tmp, "%s.tmp", f);
    FILE *fp = fopen(tmp, "w"); if (!fp) return;
    fprintf(fp, "{\"xfade\":%.3f,\"automix\":%d,\"automix_state\":\"%s\",\"genius\":%d,\"genius_why\":", g_eng.xfade, g_set.automix, automix_state(), g_set.automix_pick);
    json_str(fp, automix_pick_why()); fputs(",\"decks\":[", fp);   /* GENIUS_V1 */
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k]; Track *t = d->track;
        double rate = t && t->rate ? t->rate : (g_eng.rate ? g_eng.rate : 48000);
        int an = t ? atomic_load(&t->analysed) : 0;
        fprintf(fp, "%s{\"deck\":\"%c\",\"loaded\":%d,\"playing\":%d,\"title\":", k ? "," : "", 'A' + k, t != NULL, d->playing);
        json_str(fp, t ? t->title : ""); fputs(",\"path\":", fp); json_str(fp, t ? t->path : "");
        fprintf(fp, ",\"pos_s\":%.2f,\"len_s\":%.2f,\"bpm\":%.2f,\"tempo\":%.4f,\"volume\":%.3f",
                d->pos / rate, t && t->total_frames ? t->total_frames / rate : 0.0,
                an && t ? t->bpm * (1.0 + d->tempo) : 0.0, d->tempo, d->volume);
        fprintf(fp, ",\"hot\":[%.3f,%.3f,%.3f,%.3f],\"loop\":%d,\"loop_start_s\":%.3f,\"loop_end_s\":%.3f,\"first_beat\":%.4f,\"bpm0\":%.3f}",   /* HOTCUE_V1 */
                deck_hot_seconds(d, 1), deck_hot_seconds(d, 2), deck_hot_seconds(d, 3), deck_hot_seconds(d, 4),
                d->loop_on, d->loop_on ? d->loop_start / rate : -1.0, d->loop_on ? d->loop_end / rate : -1.0,
                an && t ? t->first_beat : 0.0, an && t ? t->bpm : 0.0);
    }
    fprintf(fp, "],\"fx\":{\"freeze\":[%d,%d,%d],\"freeze_beats\":[%d,%d,%d],\"clap\":[",     /* FXHOST_V1 */
            fxhost_freeze_state(FXS_A), fxhost_freeze_state(FXS_B), fxhost_freeze_state(FXS_M),
            fxhost_freeze_beats(FXS_A), fxhost_freeze_beats(FXS_B), fxhost_freeze_beats(FXS_M));
    for (int sl = 0; sl < FXS_N; sl++) { if (sl) fputc(',', fp); json_str(fp, fxhost_clap_name(sl)); }
    fputs("]},\"set\":", fp);                                 /* SETS_V1 */
    json_str(fp, sets_active() >= 0 ? sets_name(sets_active()) : "");
    fprintf(fp, ",\"set_tracks\":%d,\"sets\":[", sets_active() >= 0 ? sets_tracks(sets_active()) : 0);
    for (int i = 0; i < sets_count(); i++) { if (i) fputc(',', fp); json_str(fp, sets_name(i)); }
    fprintf(fp, "],\"select_mode\":\"%s\"}\n", mapping_mode_name(g_ui.sel_mode));
    if (fclose(fp) == 0) plat_replace_file(tmp, f); else remove(tmp);
}


/* ---- Soulseek panel (decks4all-1080, SOULSEEK_PANEL_1080) -------------------
 * The app never talks to the network. It writes $DATA/sk_query.txt
 * ("seq<TAB>text"; empty text = your music) and appends "user<TAB>file<TAB>size"
 * lines to $DATA/sk_get.txt. tools/sk_bridge.py runs the slskd search and
 * downloads and keeps $DATA/sk_results.tsv up to date:
 *   #<TAB>seq<TAB>status text
 *   kind<TAB>state<TAB>pct<TAB>size<TAB>kbps<TAB>user<TAB>file<TAB>local<TAB>name<TAB>folder */
SkState g_sk = { .open = 1 };
static void sk_send_query(void) {
    char f[1100], tmp[1110]; snprintf(f, sizeof f, "%s/sk_query.txt", g_data); snprintf(tmp, sizeof tmp, "%s.tmp", f);
    FILE *fp = fopen(tmp, "w"); if (!fp) return;
    if (!g_sk.seq) g_sk.seq = (int)(time(NULL) % 1000000) * 100;   /* new run, new numbers */
    g_sk.sent_seq = ++g_sk.seq; fprintf(fp, "%d\t%s\n", g_sk.seq, g_sk.q);
    if (fclose(fp) == 0) plat_replace_file(tmp, f); else remove(tmp);
    g_sk.typed = 0; g_sk.sel = 0; g_sk.scroll = 0; g_sk.n = 0; g_sk.got = 0; g_sk.force = 1;
    snprintf(g_sk.status, sizeof g_sk.status, "%s", g_sk.q[0] ? "Searching..." : "Your music");
}
static char *sk_field(char **p) {
    char *s = *p, *t = strchr(s, '\t');
    if (t) { *t = 0; *p = t + 1; } else { size_t n = strcspn(s, "\r\n"); s[n] = 0; *p = s + n; }
    return s;
}
static Uint32 g_sk_lreq_at;                         /* SK_SELFSTART_V1: when the last login request went out */
static void sk_read(void) {
    static double last; double now = now_seconds();
    if (now - last < 0.4 && !g_sk.force) return;   /* SK_LAUNCHER_V2 */
    last = now; g_sk.force = 0;
    char f[1100];
    snprintf(f, sizeof f, "%s/sk_account.txt", g_data);      /* SK_LOGIN_V1 state<TAB>user<TAB>message */
    { FILE *fa = fopen(f, "r"); char ln[512];
      if (fa && fgets(ln, sizeof ln, fa)) { char *p = ln, st[16], us[64], ms[160];
          snprintf(st, sizeof st, "%s", sk_field(&p)); snprintf(us, sizeof us, "%s", sk_field(&p));
          snprintf(ms, sizeof ms, "%s", sk_field(&p));
          if (!g_sk.lseq || atoi(sk_field(&p)) == g_sk.lseq) {   /* not the answer to an older request */
              snprintf(g_sk.astate, sizeof g_sk.astate, "%s", st); snprintf(g_sk.auser, sizeof g_sk.auser, "%s", us);
              snprintf(g_sk.amsg, sizeof g_sk.amsg, "%s", ms); } }
      else if (!fa) { g_sk.astate[0] = 0; g_sk.auser[0] = 0; snprintf(g_sk.amsg, sizeof g_sk.amsg, "The Soulseek helper is not running"); }
      if (fa) fclose(fa); }
    if (g_sk_lreq_at && SDL_GetTicks() - g_sk_lreq_at > 15000
        && (!strcmp(g_sk.astate, "starting") || !strcmp(g_sk.astate, "connecting"))) {   /* SK_SELFSTART_V1: no answer */
        struct stat sa; snprintf(f, sizeof f, "%s/sk_bridge.alive", g_data);
        if (stat(f, &sa) != 0 || difftime(time(NULL), sa.st_mtime) > 10) {
            snprintf(g_sk.astate, sizeof g_sk.astate, "error");
            snprintf(g_sk.amsg, sizeof g_sk.amsg, "The Soulseek helper did not answer: press Connect to start it again");
            g_sk_lreq_at = 0;
        }
    }
    snprintf(f, sizeof f, "%s/sk_results.tsv", g_data);
    FILE *fp = fopen(f, "r"); if (!fp) return;
    static char line[4096]; int n = 0, ok = 0, nl = 0, nc = 0;
    while (fgets(line, sizeof line, fp)) {
        char *p = line;
        if (line[0] == '#') {
            sk_field(&p); int seq = atoi(sk_field(&p));
            if (seq != g_sk.sent_seq) break;           /* results of an older search */
            ok = 1; snprintf(g_sk.status, sizeof g_sk.status, "%s", sk_field(&p)); continue;
        }
        if (!ok) break;
        if (n >= SK_MAX) continue;
        SkItem *e = &g_sk.e[n], o = *e;
        e->kind = *sk_field(&p); e->state = atoi(sk_field(&p)); e->pct = atoi(sk_field(&p));
        e->size = atoll(sk_field(&p)); e->kbps = atoi(sk_field(&p));
        snprintf(e->user, sizeof e->user, "%s", sk_field(&p)); snprintf(e->file, sizeof e->file, "%s", sk_field(&p));
        snprintf(e->local, sizeof e->local, "%s", sk_field(&p)); snprintf(e->name, sizeof e->name, "%s", sk_field(&p));
        snprintf(e->folder, sizeof e->folder, "%s", sk_field(&p));
        /* a get pressed since the bridge last wrote: keep showing it as queued */
        if (o.state == SK_QUEUED && e->state == SK_CLOUD && !strcmp(o.user, e->user) && !strcmp(o.file, e->file)) e->state = SK_QUEUED;
        int here = e->state == SK_LOCAL; here ? nl++ : nc++;
        if ((g_sk.filter == 1 && !here) || (g_sk.filter == 2 && here)) continue;
        n++;
    }
    fclose(fp);
    if (!ok) return;
    g_sk.n = n; g_sk.nl = nl; g_sk.nc = nc; g_sk.got = 1;
    if (g_sk.sel >= n) g_sk.sel = n - 1;
    if (g_sk.sel < 0) g_sk.sel = 0;
}
static void sk_act(int k) {
    if (g_sk.n == 0) return;
    SkItem *e = &g_sk.e[g_sk.sel];
    if (e->state == SK_LOCAL && e->local[0]) {
        Deck *d = &g_eng.deck[k];
        if (d->playing) { ui_toast("DECK %c is playing -- pause it to load", 'A' + k); return; }
        FILE *chk = fopen(e->local, "rb");
        if (!chk) { ui_toast("File not found"); return; }
        fclose(chk);
        deck_load(d, track_load(e->local, g_eng.rate, g_cache, 1));
        g_pending_cue[k] = 1;
        g_ui.browser = 0;
        ui_toast("DECK %c: %s", 'A' + k, e->name);
        return;
    }
    if (e->kind != 'C') return;
    if (e->state == SK_QUEUED || e->state == SK_GETTING) { ui_toast("Downloading: %d %%", e->pct); return; }
    char f[1100]; snprintf(f, sizeof f, "%s/sk_get.txt", g_data);
    FILE *fp = fopen(f, "a"); if (!fp) { ui_toast("Cannot write %s", f); return; }
    fprintf(fp, "%s\t%s\t%lld\n", e->user, e->file, e->size); fclose(fp);
    e->state = SK_QUEUED; e->pct = 0;
    ui_toast("Downloading: %s", e->name);
}
static void sk_filter(int f) { g_sk.filter = f % 3; g_sk.sel = 0; g_sk.scroll = 0; g_sk.force = 1; sk_read(); }
/* SK_OSK_V4 on-screen keyboard */
const char *const SK_KEYS[SK_KROWS - 1][SK_KCOLS] = {
    { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
    { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p" },
    { "a", "s", "d", "f", "g", "h", "j", "k", "l", "\xC3\xB1" },
    { "z", "x", "c", "v", "b", "n", "m", "-", "'", "." } };
int sk_xbox(void) { return g_ap_here || g_gc != NULL; }
/* SK_LOGIN_V1 shifted keys for the account screen (names and passwords need capitals and symbols) */
const char *const SK_KEYS_UP[SK_KROWS - 1][SK_KCOLS] = {
    { "!", "@", "#", "$", "%", "&", "*", "(", ")", "_" },
    { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
    { "A", "S", "D", "F", "G", "H", "J", "K", "L", "\xC3\x91" },
    { "Z", "X", "C", "V", "B", "N", "M", "+", "?", "," } };
int g_sk_shift;
static char *sk_kb_buf(size_t *cap) {                /* the text the keys type into */
    if (g_sk.login && g_sk.lf == 0) { *cap = sizeof g_sk.luser; return g_sk.luser; }
    if (g_sk.login && g_sk.lf == 1) { *cap = sizeof g_sk.lpass; return g_sk.lpass; }
    *cap = sizeof g_sk.q; return g_sk.q;
}
static void sk_kb_add(const char *t) {
    size_t cap; char *q = sk_kb_buf(&cap);
    if (g_sk.login && g_sk.lf > 1) return;
    size_t n = strlen(q), a = strlen(t);
    if (n + a < cap) { memcpy(q + n, t, a + 1); if (!g_sk.login) g_sk.typed = 1; }
}
static void sk_kb_del(void) {
    size_t cap; char *q = sk_kb_buf(&cap); size_t n = strlen(q);
    if (g_sk.login && g_sk.lf > 1) return;
    if (n) { n--; while (n && ((unsigned char)q[n] & 0xC0) == 0x80) n--; q[n] = 0; if (!g_sk.login) g_sk.typed = 1; }
}
static void sk_kb_open(void) { g_sk.kb = 1; if (g_sk.kr < 0 || g_sk.kr >= SK_KROWS) g_sk.kr = 1; }

/* ---- SK_LOGIN_V1 Soulseek account -----------------------------------------
 * Connect saves the user name and password with plat_cred_save (Windows:
 * Credential Manager, target SK_CRED_TARGET; elsewhere DATA/sk_login.cred,
 * mode 0600), wipes the typed password and writes "seq<TAB>connect" to
 * DATA/sk_login.txt. Log out deletes the saved login and writes "seq<TAB>logout".
 * tools/sk_bridge.py reads the saved login itself, starts slskd with it and
 * reports back in DATA/sk_account.txt: state<TAB>user<TAB>message<TAB>request seq, state one of
 * none, starting, connecting, online, error, external. No password ever goes
 * into a file the app writes, a log or the command line. */
static void sk_cred_file(char *f, size_t n) { snprintf(f, n, "%s/sk_login.cred", g_data); }
static void sk_wipe(char *p, size_t n) { volatile char *v = p; while (n--) *v++ = 0; }
static void sk_login_req(const char *what) {
    char f[1100], tmp[1110]; snprintf(f, sizeof f, "%s/sk_login.txt", g_data); snprintf(tmp, sizeof tmp, "%s.tmp", f);
    FILE *fp = fopen(tmp, "w"); if (!fp) return;
    if (!g_sk.lseq) g_sk.lseq = (int)(time(NULL) % 1000000) * 100;
    fprintf(fp, "%d\t%s\n", ++g_sk.lseq, what);
    g_sk_lreq_at = SDL_GetTicks();                    /* SK_SELFSTART_V1 */
    if (fclose(fp) == 0) plat_replace_file(tmp, f); else remove(tmp);
    g_sk.force = 1;
}
static void sk_login_open(void) {
    g_sk.login = 1; g_sk.kb = 0; g_sk_shift = 0;
    if (!g_sk.luser[0]) {
        char cf[1100]; sk_cred_file(cf, sizeof cf);
        if (!plat_cred_load(SK_CRED_TARGET, cf, g_sk.luser, sizeof g_sk.luser, NULL, 0))
            snprintf(g_sk.luser, sizeof g_sk.luser, "%s", g_sk.auser);
    }
    g_sk.lf = g_sk.luser[0] ? 1 : 0;
}
static void sk_login_close(void) { g_sk.login = 0; g_sk.kb = 0; sk_wipe(g_sk.lpass, sizeof g_sk.lpass); }
/* ---- SK_SELFSTART_V1 the app starts its Soulseek helper itself --------------------
 * So decks4all works on anyone's computer with nothing to start by hand. The helper is
 * tools/sk_bridge.py with its own slskd, shipped in a "soulseek" folder next to the app:
 *   soulseek/sk_bridge.py, soulseek/slskd/slskd(.exe), soulseek/python/pythonw.exe (Windows)
 * (from a source tree, tools/sk_bridge.py two folders up is used too). With no bundled
 * Python it uses pythonw / python3 from PATH. Two optional one-line files in DATA:
 *   sk_slskd_exe.txt  another slskd program to run with the app's login
 *   sk_keyfile.txt    the API key file of an slskd the user already runs: the helper then
 *                     uses that slskd and the app's account screen shows "external".
 * Nothing is started while a helper wrote DATA/sk_bridge.alive in the last 5 s. */
static int sk_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static int sk_line(const char *name, char *out, size_t n) {
    char f[1100]; snprintf(f, sizeof f, "%s/%s", g_data, name); out[0] = 0;
    FILE *fp = fopen(f, "r"); if (!fp) return 0;
    if (!fgets(out, (int)n, fp)) out[0] = 0;
    fclose(fp); out[strcspn(out, "\r\n")] = 0;
    return out[0] && sk_exists(out);
}
static void sk_helper_err(const char *msg) {
    snprintf(g_sk.astate, sizeof g_sk.astate, "error"); snprintf(g_sk.amsg, sizeof g_sk.amsg, "%s", msg);
    od2_log("sk: %s", msg);
}
static void sk_bridge_ensure(void) {
    static Uint32 last; Uint32 now = SDL_GetTicks();
    if (getenv("OD2_TEST") && !getenv("OD2_SK_SPAWN")) return;
    if (last && now - last < 20000) return;
    char f[1100]; struct stat st; snprintf(f, sizeof f, "%s/sk_bridge.alive", g_data);
    if (stat(f, &st) == 0 && difftime(time(NULL), st.st_mtime) < 5) return;   /* one is running */
    last = now;
    char *b = SDL_GetBasePath(); char base[1024]; snprintf(base, sizeof base, "%s", b ? b : "./"); if (b) SDL_free(b);
#if defined(_WIN32)
    const char *EXE = ".exe";
    static const char *PYS[] = { "pythonw", "pyw", "python" };
#else
    const char *EXE = "";
    static const char *PYS[] = { "python3", "python", "python3" };
#endif
    static const char *DIRS[] = { "soulseek", "../../soulseek", "../soulseek" };
    static const char *TOOLS[] = { "tools/sk_bridge.py", "../../tools/sk_bridge.py", "../tools/sk_bridge.py" };
    char hd[1100] = "", script[1200] = "", py[1200] = "", sl[1200] = "", key[1100] = "", t[1200];
    for (int i = 0; i < 3 && !script[0]; i++) {
        snprintf(t, sizeof t, "%s%s/sk_bridge.py", base, DIRS[i]);
        if (sk_exists(t)) { snprintf(script, sizeof script, "%s", t); snprintf(hd, sizeof hd, "%s%s", base, DIRS[i]); }
    }
    for (int i = 0; i < 3 && !script[0]; i++) { snprintf(t, sizeof t, "%s%s", base, TOOLS[i]); if (sk_exists(t)) snprintf(script, sizeof script, "%s", t); }
    for (int i = 0; i < 3 && !hd[0]; i++) { snprintf(t, sizeof t, "%s%s/slskd/slskd%s", base, DIRS[i], EXE); if (sk_exists(t)) snprintf(hd, sizeof hd, "%s%s", base, DIRS[i]); }
    if (!script[0]) { sk_helper_err("Soulseek helper missing: put the soulseek folder next to decks4all"); return; }
    if (!sk_line("sk_keyfile.txt", key, sizeof key)) {
        key[0] = 0;
        if (!sk_line("sk_slskd_exe.txt", sl, sizeof sl)) {
            sl[0] = 0;
            if (hd[0]) { snprintf(t, sizeof t, "%s/slskd/slskd%s", hd, EXE); if (sk_exists(t)) snprintf(sl, sizeof sl, "%s", t); }
        }
        if (!sl[0]) { sk_helper_err("Soulseek helper missing: soulseek/slskd was not found"); return; }
    }
    char dl[1100]; snprintf(dl, sizeof dl, "%s/Soulseek", g_music); plat_mkdir(dl);
#if defined(_WIN32)
    if (hd[0]) { snprintf(t, sizeof t, "%s/python/pythonw.exe", hd); if (sk_exists(t)) snprintf(py, sizeof py, "%s", t); }
#else
    if (hd[0]) { snprintf(t, sizeof t, "%s/python/bin/python3", hd); if (sk_exists(t)) snprintf(py, sizeof py, "%s", t); }
#endif
    const char *argv[16];
    for (int k = py[0] ? -1 : 0; k < 3; k++) {
        int a = 0; argv[a++] = k < 0 ? py : PYS[k];
        argv[a++] = script; argv[a++] = "--data"; argv[a++] = g_data; argv[a++] = "--music"; argv[a++] = g_music;
        argv[a++] = "--downloads"; argv[a++] = dl;
        if (key[0]) { argv[a++] = "--keyfile"; argv[a++] = key; } else { argv[a++] = "--slskd"; argv[a++] = sl; }
        argv[a] = NULL;
        if (plat_spawn(argv)) { od2_log("sk: started the Soulseek helper with %s (%s)", argv[0], key[0] ? "the user's own slskd" : "its own slskd"); return; }
    }
    sk_helper_err("Could not start the Soulseek helper (Python not found)");
}
static void sk_login_connect(void) {
    char cf[1100]; sk_cred_file(cf, sizeof cf);
    if (!g_sk.luser[0]) { snprintf(g_sk.amsg, sizeof g_sk.amsg, "Type your Soulseek user name"); g_sk.lf = 0; return; }
    if (!g_sk.lpass[0]) {                              /* nothing typed: reconnect with the saved login, if it is this user */
        char su[64] = "";
        if (!plat_cred_load(SK_CRED_TARGET, cf, su, sizeof su, NULL, 0) || strcmp(su, g_sk.luser)) {
            snprintf(g_sk.amsg, sizeof g_sk.amsg, "Type your password"); g_sk.lf = 1; return; }
    } else {
        int ok = plat_cred_save(SK_CRED_TARGET, cf, g_sk.luser, g_sk.lpass);
        sk_wipe(g_sk.lpass, sizeof g_sk.lpass);
        if (!ok) { snprintf(g_sk.amsg, sizeof g_sk.amsg, "Could not save the login on this computer"); return; }
    }
    sk_login_req("connect");
    sk_bridge_ensure();                                /* SK_SELFSTART_V1 */
    if (!strcmp(g_sk.astate, "error")) return;         /* the helper could not start: say why */
    snprintf(g_sk.astate, sizeof g_sk.astate, "starting"); snprintf(g_sk.amsg, sizeof g_sk.amsg, "Connecting to Soulseek...");
    od2_log("sk: login requested for the saved account");
}
static void sk_login_logout(void) {
    char cf[1100]; sk_cred_file(cf, sizeof cf);
    sk_wipe(g_sk.lpass, sizeof g_sk.lpass);
    int ok = plat_cred_del(SK_CRED_TARGET, cf);
    sk_login_req("logout");
    snprintf(g_sk.astate, sizeof g_sk.astate, "none");
    snprintf(g_sk.amsg, sizeof g_sk.amsg, ok ? "Logged out. The saved login was removed." : "Logged out, but the saved login could not be removed");
    od2_log("sk: logout");
}
static void sk_login_do(int f) {                       /* act on focus f */
    if (f <= 1) { g_sk.lf = f; sk_kb_open(); }
    else if (f == 2) sk_login_connect();
    else if (f == 3) sk_login_logout();
    else sk_login_close();
}
static void sk_kb_key(int r, int c) {                /* what the key at r, c does */
    if (r < SK_KROWS - 1) sk_kb_add(g_sk.login && g_sk_shift ? SK_KEYS_UP[r][c] : SK_KEYS[r][c]);
    else if (c <= 3) { if (g_sk.login) g_sk_shift = !g_sk_shift; else sk_kb_add(" "); }   /* account screen: SHIFT */
    else if (c <= 6) sk_kb_del();
    else if (g_sk.login) { g_sk.kb = 0; g_sk.lf = g_sk.lf == 0 ? 1 : 2; }                  /* NEXT */
    else { sk_send_query(); g_sk.kb = 0; }
}
static void sk_kb_press(int b) {
    int last = g_sk.kr == SK_KROWS - 1;
    switch (b) {
    case B_UP:    g_sk.kr = (g_sk.kr + SK_KROWS - 1) % SK_KROWS; break;
    case B_DOWN:  g_sk.kr = (g_sk.kr + 1) % SK_KROWS; break;
    case B_LEFT: case B_RIGHT: {
        int d = b == B_RIGHT ? 1 : -1;
        if (last) { static const int G[3] = { 1, 5, 8 }; int g = g_sk.kc <= 3 ? 0 : g_sk.kc <= 6 ? 1 : 2; g_sk.kc = G[(g + d + 3) % 3]; }
        else g_sk.kc = (g_sk.kc + d + SK_KCOLS) % SK_KCOLS;
        break; }
    case B_B:     sk_kb_key(g_sk.kr, g_sk.kc); break;      /* bottom button: type */
    case B_A:     sk_kb_del(); break;                      /* right: delete */
    case B_Y:     sk_kb_add(" "); break;                   /* left: space */
    case B_X:     g_sk.kb = 0; break;                      /* top: close, keep the text */
    case B_START: if (g_sk.login) { g_sk.kb = 0; sk_login_connect(); } else { sk_send_query(); g_sk.kb = 0; } break;     /* search */
    case B_L1:    sk_kb_del(); break;
    case B_R1:    sk_kb_add(" "); break;
    }
}
static void sk_login_press(int b) {
    switch (b) {
    case B_UP:    g_sk.lf = g_sk.lf >= 2 ? 1 : 0; break;
    case B_DOWN:  g_sk.lf = g_sk.lf < 2 ? g_sk.lf + 1 : g_sk.lf; break;
    case B_LEFT:  if (g_sk.lf > 2) g_sk.lf--; break;
    case B_RIGHT: if (g_sk.lf >= 2 && g_sk.lf < 4) g_sk.lf++; break;
    case B_B:     sk_login_do(g_sk.lf); break;         /* bottom button: type / press */
    case B_START: sk_login_connect(); break;
    case B_X: case B_L3: sk_login_close(); break;
    }
}
static void sets_open_screen(void);                 /* SETS_V1 */
static void sets_add_path(const char *path, const char *title);
static void sets_cycle(int dir);
static void sk_press(int b) {
    if (g_sk.kb) { sk_kb_press(b); return; }
    if (g_sk.login) { sk_login_press(b); return; }
    if (g_held[B_SELECT]) {                            /* SETS_V1: SELECT combos in the launcher */
        if (b == B_Y) {
            if (g_sk.n && g_sk.e[g_sk.sel].state == SK_LOCAL && g_sk.e[g_sk.sel].local[0]) {
                char nm[256]; const char *sn = g_sk.e[g_sk.sel].name; snprintf(nm, sizeof nm, "%s", sn); char *dot = strrchr(nm, '.'); if (dot && dot > nm) *dot = 0;
                sets_add_path(g_sk.e[g_sk.sel].local, nm);
            } else ui_toast("Only songs on this device go in a set -- download it first (Y)");
        } else if (b == B_A || b == B_B) automix_toggle();   /* GENIUS_V1: B too -- the bottom button is "A" on Xbox-style pads (ROG Ally) */
        else if (b == B_LEFT || b == B_RIGHT) sets_cycle(b == B_RIGHT ? 1 : -1);
        return;
    }
    if (b == B_R3) { sets_open_screen(); return; }
    switch (b) {
    case B_LEFT:  sk_filter(g_sk.filter + 2); break;
    case B_RIGHT: sk_filter(g_sk.filter + 1); break;
    case B_UP:    g_sk.sel--; break;
    case B_DOWN:  g_sk.sel++; break;
    case B_L1:    g_sk.sel -= 8; break;
    case B_R1:    g_sk.sel += 8; break;
    case B_Y:     sk_act(0); break;
    case B_B:     sk_act(1); break;
    case B_X:     sk_kb_open(); break;                     /* top button: search keyboard */
    case B_L2:    deck_play(&g_eng.deck[0]); break;
    case B_A:     deck_play(&g_eng.deck[1]); break;
    case B_L3:    g_sk.open = 0; break;
    case B_START: g_ui.browser = 0; break;
    case B_R2:    g_ui.settings = 1; break;
    }
    if (g_sk.sel >= g_sk.n) g_sk.sel = g_sk.n - 1;
    if (g_sk.sel < 0) g_sk.sel = 0;
}
/* a tap or click: a row selects it; the selected row, or its A / B / cloud button, acts */
static void sk_click(int x, int y) {
    if (g_sk.kb) {                                   /* keyboard open: a key types, anywhere else closes it */
        int kx = x - SK_KX0 - SK_KPAD, ky = y - SK_KY0 - SK_KPAD - SK_KTOP;
        if (y >= SK_KY0 && y < SK_KY0 + SK_KPH && x >= SK_KX0 && x < SK_KX0 + SK_KPW) {
            int c = kx / (SK_KW + SK_KG), r = ky / (SK_KH + SK_KG);
            if (kx >= 0 && ky >= 0 && c < SK_KCOLS && r < SK_KROWS) { g_sk.kr = r; g_sk.kc = c; sk_kb_key(r, c); }
            return;
        }
        if (y >= SK_HDR) { g_sk.kb = 0; return; }
    }
    if (g_sk.login) {                                /* SK_LOGIN_V1 account card */
        int in = x >= SK_LX0 && x < SK_LX0 + SK_LCARD_W && y >= SK_LY0 && y < SK_LY0 + SK_LCARD_H;
        if (!in) { sk_login_close(); return; }
        for (int i = 0; i < 2; i++)
            if (y >= SK_LFY(i) && y < SK_LFY(i) + SK_LFH) { sk_login_do(i); return; }
        for (int i = 0; i < 3; i++)
            if (y >= SK_LBY && y < SK_LBY + SK_LBH && x >= SK_LBX(i) && x < SK_LBX(i) + SK_LBW) { g_sk.lf = 2 + i; sk_login_do(2 + i); return; }
        return;
    }
    if (y < SK_HDR && x >= SCREEN_W - SK_U(32) - SK_ACCT_W) { sk_login_open(); return; }
    if (y < SK_HDR && x >= g_sk_gear_x0 && x < g_sk_gear_x1) { g_ui.settings = 1; return; }   /* MONO_FINDER_V1 gear */
    if (y < SK_HDR) { if (x > SCREEN_W * 0.27f && x < SCREEN_W - SK_U(32) - SK_ACCT_W) sk_kb_open(); else if (g_sk.typed) sk_send_query(); return; }
    if (y >= SK_CHIPY && y < SK_CHIPY + SK_CHIPH) {
        for (int c = 0; c < 3; c++) if (x >= g_chip_x0[c] && x < g_chip_x1[c]) { sk_filter(c); return; }
        if (x >= g_sets_chip_x0 && x < g_sets_chip_x1) sets_open_screen();   /* SETS_V2 chip (its width follows its text) */
        return;
    }
    if (y >= SCREEN_H - SK_BAR) return;
    if (y < SK_TOP) return;
    int i = g_sk.scroll + (y - SK_TOP) / SK_ROW;
    if (i < 0 || i >= g_sk.n) return;
    int rx = SCREEN_W - SK_U(28), was = g_sk.sel == i, bw = SK_BTN;
    g_sk.sel = i;
    SkItem *e = &g_sk.e[i];
    if (e->state == SK_LOCAL) {
        if (x >= rx - 2 * bw - SK_U(10) && x < rx - bw - SK_U(4)) sk_act(0);
        else if (x >= rx - bw - SK_U(4)) sk_act(1);
        else if (was) sk_act(0);
    } else if (was || x >= rx - SK_U(80)) sk_act(0);
}

/* re-sort the folder, keeping the highlighted entry under the cursor */
static void browser_sort(int mode) {
    char keep[1024] = "";
    if (g_lib.n > 0 && g_ui.sel >= 0 && g_ui.sel < g_lib.n) snprintf(keep, sizeof keep, "%s", g_lib.e[g_ui.sel].path);
    g_set.sort = mode;
    library_sort(mode);
    for (int i = 0; i < g_lib.n; i++) if (!strcmp(g_lib.e[i].path, keep)) { g_ui.sel = i; break; }
}

/* sorts by analysis results (BPM, length) settle once the folder is analysed */
static void browser_resort_when_analysed(void) {
    static int was_done = 1;
    int done = atomic_load(&g_lib.done);
    if (done && !was_done && (g_set.sort == SORT_BPM || g_set.sort == SORT_BPM_DESC || g_set.sort == SORT_LENGTH)) browser_sort(g_set.sort);
    was_done = done;
}

/* ---- SETS screen (SETS_V1) -----------------------------------------------
 * Left: the sets.  Right: the selected set's tracks, in AUTOMIX order.
 * Anyone can add tracks while the music plays (library SELECT+Y, or the MCP). */
static const char *SET_PRESETS[] = { "TECNO", "HOUSE", "CUMBIA", "AFTER", "WARM UP", "PEAK TIME", "CIERRE",
                                     "REGGAETON", "DISCO", "AFTERLIFE", "MELODIC", "SET" };
#define NPRESETS ((int)(sizeof SET_PRESETS / sizeof SET_PRESETS[0]))
static void sets_clamp(void) {
    int n = sets_count();
    if (g_ui.sets_sel >= n) g_ui.sets_sel = n - 1;
    if (g_ui.sets_sel < 0) g_ui.sets_sel = 0;
    int t = sets_tracks(g_ui.sets_sel);
    if (g_ui.sets_tsel >= t) g_ui.sets_tsel = t - 1;
    if (g_ui.sets_tsel < 0) g_ui.sets_tsel = 0;
    if (!t && g_ui.sets_col == 1) g_ui.sets_col = 0;
}
/* SETS_V2: the rename card has its own on-screen keyboard, so any name can be typed with the pad */
const char *const SET_KEYS[SK_KROWS - 1][SK_KCOLS] = {
    { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
    { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
    { "A", "S", "D", "F", "G", "H", "J", "K", "L", "\xC3\x91" },
    { "Z", "X", "C", "V", "B", "N", "M", "-", "&", "." } };
static void sets_rename_start(void) {
    g_ui.sets_ren = 1; g_ui.sets_preset = -1; g_ui.sets_kr = 1; g_ui.sets_kc = 0;
    snprintf(g_ui.sets_rbuf, sizeof g_ui.sets_rbuf, "%s", sets_name(g_ui.sets_sel));
}
static void sets_ren_add(const char *t) {
    size_t n = strlen(g_ui.sets_rbuf), a = strlen(t);
    if (n + a < SET_NAME && n + a < sizeof g_ui.sets_rbuf) memcpy(g_ui.sets_rbuf + n, t, a + 1);
    g_ui.sets_preset = -1;
}
static void sets_ren_del(void) {
    size_t n = strlen(g_ui.sets_rbuf);
    if (n) { n--; while (n && ((unsigned char)g_ui.sets_rbuf[n] & 0xC0) == 0x80) n--; g_ui.sets_rbuf[n] = 0; }
}
static void sets_ren_ok(void) {
    int i = g_ui.sets_sel; char t[48]; const char *p = g_ui.sets_rbuf;
    while (*p == ' ') p++;
    snprintf(t, sizeof t, "%s", p); size_t n = strlen(t); while (n && t[n - 1] == ' ') t[--n] = 0;
    if (!t[0]) { ui_toast("Type a name first"); return; }
    sets_rename(i, t); g_ui.sets_ren = 0;
    ui_toast("SET: %s", sets_name(i));
}
static void sets_ren_key(void) {                     /* the key under the cursor */
    int r = g_ui.sets_kr, c = g_ui.sets_kc;
    if (r < SK_KROWS - 1) sets_ren_add(SET_KEYS[r][c]);
    else if (c <= 3) sets_ren_add(" ");
    else if (c <= 6) sets_ren_del();
    else sets_ren_ok();
}
static void sets_open_screen(void) {
    g_ui.sets_open = 1; g_ui.browser = 0; g_ui.sets_ren = 0; g_ui.sets_confirm_until = 0;
    if (sets_active() >= 0) g_ui.sets_sel = sets_active();
    sets_clamp();
}
static void sets_load(int k) {
    if (layout_single_deck()) k = 0;
    const char *path = sets_path(g_ui.sets_sel, g_ui.sets_tsel);
    if (!path[0]) return;
    Deck *d = &g_eng.deck[k];
    if (d->playing) { ui_toast("DECK %c is playing -- pause it to load", 'A' + k); return; }
    FILE *chk = fopen(path, "rb"); if (!chk) { ui_toast("File not found -- moved or deleted?"); return; } fclose(chk);
    deck_load(d, track_load(path, g_eng.rate, g_cache, 1));
    g_pending_cue[k] = 1;
    ui_toast("DECK %c: %s", 'A' + k, sets_title(g_ui.sets_sel, g_ui.sets_tsel));
}
static void sets_press(int b) {
    int i = g_ui.sets_sel, n = sets_count();
    if (g_ui.sets_ren) {                               /* SETS_V2 renaming: same keys as the search keyboard */
        int last = g_ui.sets_kr == SK_KROWS - 1;
        switch (b) {
        case B_UP:   g_ui.sets_kr = (g_ui.sets_kr + SK_KROWS - 1) % SK_KROWS; break;
        case B_DOWN: g_ui.sets_kr = (g_ui.sets_kr + 1) % SK_KROWS; break;
        case B_LEFT: case B_RIGHT: {
            int d = b == B_RIGHT ? 1 : -1;
            if (last) { static const int G[3] = { 1, 5, 8 }; int g = g_ui.sets_kc <= 3 ? 0 : g_ui.sets_kc <= 6 ? 1 : 2; g_ui.sets_kc = G[(g + d + 3) % 3]; }
            else g_ui.sets_kc = (g_ui.sets_kc + d + SK_KCOLS) % SK_KCOLS;
            break; }
        case B_B:     sets_ren_key(); break;           /* bottom button: type */
        case B_A: case B_L1: sets_ren_del(); break;    /* right: delete */
        case B_Y: case B_R1: sets_ren_add(" "); break; /* left: space */
        case B_X:     g_ui.sets_ren = 0; break;        /* top: cancel */
        case B_START: sets_ren_ok(); break;
        case B_L2: case B_R2: {                        /* ready-made names */
            int d = b == B_R2 ? 1 : -1;
            g_ui.sets_preset = ((g_ui.sets_preset < 0 ? (d > 0 ? -1 : 0) : g_ui.sets_preset) + d + NPRESETS) % NPRESETS;
            snprintf(g_ui.sets_rbuf, sizeof g_ui.sets_rbuf, "%s", SET_PRESETS[g_ui.sets_preset]);
            break; }
        }
        return;
    }
    if (b == B_START || b == B_R3 || b == B_L3) { g_ui.sets_open = 0; return; }
    if (g_held[B_SELECT] && b == B_A) { automix_toggle(); return; }
    if (g_held[B_SELECT] && b == B_B) {                /* delete: press twice */
        Uint32 now = SDL_GetTicks();
        int confirm = g_ui.sets_confirm_until && now < g_ui.sets_confirm_until;
        if (g_ui.sets_col == 1 && sets_tracks(i)) {
            if (!confirm) { g_ui.sets_confirm_until = now + 2500; ui_toast("SELECT+B again to take this track out of %s", sets_name(i)); return; }
            sets_remove(i, g_ui.sets_tsel); ui_toast("TRACK TAKEN OUT OF %s", sets_name(i));
        } else if (n) {
            if (!confirm) { g_ui.sets_confirm_until = now + 2500; ui_toast("SELECT+B again to delete the set %s (the songs stay)", sets_name(i)); return; }
            char nm[SET_NAME]; snprintf(nm, sizeof nm, "%s", sets_name(i));
            sets_delete(i); ui_toast("SET %s DELETED -- the songs are still in your folders", nm);
        }
        g_ui.sets_confirm_until = 0; sets_clamp(); return;
    }
    g_ui.sets_confirm_until = 0;
    switch (b) {
    case B_UP:   if (g_ui.sets_col) g_ui.sets_tsel--; else g_ui.sets_sel--, g_ui.sets_tsel = 0; break;
    case B_DOWN: if (g_ui.sets_col) g_ui.sets_tsel++; else g_ui.sets_sel++, g_ui.sets_tsel = 0; break;
    case B_LEFT: g_ui.sets_col = 0; break;
    case B_RIGHT: if (sets_tracks(i)) g_ui.sets_col = 1; break;
    case B_X:                                          /* a new set, named at once */
        if (n >= SET_MAX) { ui_toast("%d sets is the most", SET_MAX); break; }
        { char nm[SET_NAME]; snprintf(nm, sizeof nm, "SET %d", n + 1);
          int k = sets_create(nm); if (k >= 0) { g_ui.sets_sel = k; g_ui.sets_col = 0; sets_rename_start(); } }
        break;
    case B_Y:
        if (g_ui.sets_col) sets_load(0);
        else if (n) sets_rename_start();
        break;
    case B_A:
        if (g_ui.sets_col) { sets_load(1); break; }
        if (n) { sets_set_active(i); ui_toast("ACTIVE SET: %s -- AUTOMIX plays it in order", sets_name(i)); }
        break;
    case B_B: if (g_ui.sets_col) sets_load(1); else g_ui.sets_open = 0; break;
    case B_L1: if (g_ui.sets_col) g_ui.sets_tsel = sets_move(i, g_ui.sets_tsel, -1); else g_ui.sets_sel -= 5; break;
    case B_R1: if (g_ui.sets_col) g_ui.sets_tsel = sets_move(i, g_ui.sets_tsel, +1); else g_ui.sets_sel += 5; break;
    case B_L2: g_ui.sets_tsel -= 10; break;
    case B_R2: g_ui.sets_tsel += 10; break;
    }
    sets_clamp();
}
/* the library: SELECT+Y adds the selected track to the active set */
static void sets_add_path(const char *path, const char *title) {
    int i = sets_active();
    if (i < 0) { i = sets_count() ? 0 : sets_create("SET 1"); if (i >= 0) sets_set_active(i); }
    if (i < 0) return;
    if (sets_add(i, path, title)) ui_toast("ADDED TO %s  (%d)", sets_name(i), sets_tracks(i));
    else ui_toast("ALREADY IN %s", sets_name(i));
}
static void sets_cycle(int dir) {
    int n = sets_count(), a = sets_active();
    if (!n) { ui_toast("No sets yet -- R3 opens SETS"); return; }
    a = a < 0 ? 0 : (a + (dir > 0 ? 1 : n - 1)) % n;
    sets_set_active(a); ui_toast("ACTIVE SET: %s  (%d tracks)", sets_name(a), sets_tracks(a));
}
static void sets_add_selected(void) {
    if (g_lib.n <= 0 || g_lib.e[g_ui.sel].kind != LIB_TRACK) { ui_toast("Pick a track to add it to a set"); return; }
    sets_add_path(g_lib.e[g_ui.sel].path, g_lib.e[g_ui.sel].title);
}

static void browser_press(int b) {
    if (g_sk.open) { sk_press(b); return; }
    if (b == B_R3) { sets_open_screen(); return; }   /* SETS_V1: library R3 -> SETS */
    if (g_held[B_SELECT] && !remote_library_client()) {
        if (b == B_Y) { sets_add_selected(); return; }
        if (b == B_A || b == B_B) { automix_toggle(); return; }   /* GENIUS_V1: bottom button too (Xbox-style "A") */
        if (b == B_LEFT || b == B_RIGHT) { sets_cycle(b == B_RIGHT ? 1 : -1); return; }
    }
    if (b == B_L3) { g_sk.open = 1; return; }     /* folders -> Soulseek panel */
    if (remote_library_client()) {
        int n=link_remote_library_count();
        if (b == B_START) g_ui.browser = 0;
        else if (b == B_R2 && !g_held[B_SELECT]) g_ui.settings = 1;
        else if (b == B_R2 && g_held[B_SELECT]) { playlist_export_json(); playlist_export_rekordbox(); ui_toast("PLAYLIST EXPORTED (JSON + REKORDBOX)"); }
        else if (b == B_UP) g_ui.sel--;
        else if (b == B_DOWN) g_ui.sel++;
        else if (b == B_L1) g_ui.sel-=10;
        else if (b == B_R1) g_ui.sel+=10;
        else if (b == B_L2 && g_ui.sel>=0 && g_ui.sel<n &&
                 link_remote_library_entry(g_ui.sel)->kind==LIB_TRACK) {
            link_remote_command(LINK_CMD_GRID_OPEN,(float)g_ui.sel);
            ui_toast("OPENING HOST GRID EDITOR");
        }
        else if (b==B_LEFT && n && link_remote_library_entry(0)->kind==LIB_UP)
            link_remote_library_request(0,assigned_deck_b());
        else if ((b==B_Y || b==B_B || b==B_RIGHT || b==B_A) && g_ui.sel>=0 && g_ui.sel<n) {
            link_remote_library_request(g_ui.sel,assigned_deck_b());
            ui_toast(link_remote_library_entry(g_ui.sel)->kind==LIB_TRACK?"LOADING ON HOST":"OPENING FOLDER");
        }
        if (g_ui.sel<0) g_ui.sel=0; if (g_ui.sel>=n && n) g_ui.sel=n-1;
        return;
    }
    if (g_held[B_SELECT] && (b == B_UP || b == B_DOWN)) {
        browser_sort((g_set.sort + (b == B_DOWN ? 1 : NSORT - 1)) % NSORT);
        ui_toast("SORT: %s", SORT_NAMES[g_set.sort]);
        settings_save();
        return;
    }
    switch (b) {
    case B_RIGHT: if (g_lib.n > 0 && g_lib.e[g_ui.sel].kind != LIB_TRACK) load_to(0); break;
    case B_LEFT:
        if (g_lib.n > 0 && g_lib.e[0].kind == LIB_UP) {   /* up a folder, keeping the one we came from selected */
            char up[1024], from[1024];
            snprintf(up, sizeof up, "%s", g_lib.e[0].path); snprintf(from, sizeof from, "%s", g_lib.root);
            browse_to(up, from);
        }
        break;
    case B_UP:    g_ui.sel--; break;
    case B_DOWN:  g_ui.sel++; break;
    case B_L1:    g_ui.sel -= 10; break;
    case B_R1:    g_ui.sel += 10; break;
    case B_Y:     load_to(0); break;
    case B_B:     load_to(1); break;
    case B_X:     deck_play(&g_eng.deck[0]); break;
    case B_A:     deck_play(&g_eng.deck[!layout_single_deck()]); break;
    case B_START: g_ui.browser = 0; break;
    case B_R2:
        if (g_held[B_SELECT]) { playlist_export_json(); playlist_export_rekordbox(); ui_toast("PLAYLIST EXPORTED (JSON + REKORDBOX)"); }
        else g_ui.settings = 1;
        break;
    case B_L2:
        if (g_lib.n > 0 && g_lib.e[g_ui.sel].kind == LIB_TRACK) {
            if (g_held[B_SELECT]) { if (playlist_add(g_lib.e[g_ui.sel].path,g_lib.e[g_ui.sel].title)) ui_toast("ADDED TO QUICK PLAYLIST"); else ui_toast("ALREADY IN QUICK PLAYLIST"); }
            else editor_open(g_lib.e[g_ui.sel].path, g_cache);
        }
        break;
    }
    if (g_ui.sel < 0) g_ui.sel = 0;
    if (g_ui.sel >= g_lib.n) g_ui.sel = g_lib.n - 1;
}

/* ---- settings submenus ------------------------------------------------------- */
static void mapping_menu_press(int b) {
    char m[200];
    if (!g_ui.map_wait && (b == B_LEFT || b == B_RIGHT)) {
        mapping_midi_learn(-1);
        mapping_save();
        map_single ^= 1;
        mapping_load(g_data);
        g_ui.map_confirm = 0;
        return;
    }
    int act = g_ui.sub_sel;                          /* row 0 = reset, row k = action k */
    if (g_ui.map_wait) {
        if (b == B_SELECT || b == B_START) return;    /* layer keys: START alone is assigned when let go */
        g_ui.map_wait = 0;
        mapping_assign_pad(act, g_held[B_SELECT] ? LAYER_SELECT : g_held[B_START] ? LAYER_START : LAYER_PLAIN, b, m, sizeof m);
        if (m[0]) ui_toast("%s", m);
        return;
    }
    if (mapping_midi_learning() > 0) { mapping_midi_learn(-1); ui_toast("MIDI learn cancelled"); return; }
    switch (b) {
    case B_UP:   g_ui.sub_sel = (g_ui.sub_sel + NACT - 1) % NACT; g_ui.map_confirm = 0; break;
    case B_DOWN: g_ui.sub_sel = (g_ui.sub_sel + 1) % NACT; g_ui.map_confirm = 0; break;
    case B_L1:   g_ui.sub_sel = g_ui.sub_sel - 8 < 0 ? 0 : g_ui.sub_sel - 8; g_ui.map_confirm = 0; break;
    case B_R1:   g_ui.sub_sel = g_ui.sub_sel + 8 >= NACT ? NACT - 1 : g_ui.sub_sel + 8; g_ui.map_confirm = 0; break;
    case B_A:
        if (act == 0) {
            if (!g_ui.map_confirm) { g_ui.map_confirm = 1; ui_toast("Press A again to restore the default mapping"); break; }
            mapping_defaults(); g_ui.map_confirm = 0; ui_toast("DEFAULT MAPPING RESTORED");
        } else if (action_continuous(act)) ui_toast("For a MIDI fader / knob: press X, then move it");
        else { g_ui.map_wait = 1; g_ui.map_wait_until = SDL_GetTicks() + 6000; }
        break;
    case B_X:
        if (act == 0) break;
        if (!mapping_midi_device()) { ui_toast("No MIDI device -- plug one in over USB (OTG)"); break; }
        mapping_midi_learn(act);
        break;
    case B_Y:
        if (act == 0) break;
        mapping_clear(act, m, sizeof m); ui_toast("%s", m[0] ? m : "CLEARED");
        break;
    case B_B: case B_START:
        g_ui.sub = 0; g_ui.map_wait = 0; mapping_midi_learn(-1); mapping_save();
        map_single = !!layout_single_deck();
        mapping_load(g_data);
        break;
    }
}

static void audio_menu_press(int b) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + NAUDIO - 1) % NAUDIO; break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % NAUDIO; break;
    case B_LEFT:  audio_row_change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: audio_row_change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

/* leaving Settings: save, and if the BPM range changed, re-analyse the folder
 * on screen (other folders follow when they are opened: their cached results
 * carry the old range and count as not analysed) */
static void settings_close(void) {
    g_ui.settings = 0;
    settings_save();
    if (g_ui.reanalyse) {
        g_ui.reanalyse = 0;
        char d[1024]; snprintf(d, sizeof d, "%s", g_lib.root);
        int keep = g_ui.sel;
        library_reopen(d);
        g_ui.sel = keep < g_lib.n ? keep : 0;
        int lo = atomic_load(&g_bpm_lo);
        if (lo) ui_toast("Re-analysing this folder for %d - %d BPM", lo, 2 * lo);
        else ui_toast("Re-analysing this folder (BPM range AUTO)");
    }
}

static void gain_menu_press(int b) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + NGAINROWS - 1) % NGAINROWS; break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % NGAINROWS; break;
    case B_LEFT:  gain_row_change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: gain_row_change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

/* Stems and Layout: plain row pages */
static void rows_menu_press(int b, int n, void (*change)(int, int)) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + n - 1) % n; break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % n; break;
    case B_LEFT:  change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

static void settings_press(int b) {
    if (g_ui.sub == 1) { mapping_menu_press(b); return; }
    if (g_ui.sub == 5) { rows_menu_press(b, NSTEMROWS, stem_row_change); return; }
    if (g_ui.sub == 8) { rows_menu_press(b, DVS_ROWS, dvs_change); return; }
    if (g_ui.sub == 7) { rows_menu_press(b, LINK_ROWS, link_change); return; }
    if (g_ui.sub == 6) {
        rows_menu_press(b, NLAYOUTROWS, layout_row_change);
        if (map_single != !!layout_single_deck()) {
            map_single = !!layout_single_deck();
            mapping_load(g_data);
            g_pending_cue[1] = 0;
        }
        return;
    }
    if (g_ui.sub == 2) { audio_menu_press(b); return; }
    if (g_ui.sub == 4) { gain_menu_press(b); return; }
    if (g_ui.sub == 3) {                               /* credits: scroll, back */
        if (b == B_UP && g_ui.sub_scroll > 0) g_ui.sub_scroll--;
        else if (b == B_DOWN) g_ui.sub_scroll++;       /* clamped when drawn */
        else if (b == B_B || b == B_START || b == B_A) g_ui.sub = 0;
        return;
    }
    switch (b) {
    case B_UP:    g_ui.set_sel = (g_ui.set_sel + settings_visible_count() - 1) % settings_visible_count(); break;
    case B_DOWN:  g_ui.set_sel = (g_ui.set_sel + 1) % settings_visible_count(); break;
    case B_LEFT:  settings_change(settings_row_at(g_ui.set_sel), -1); break;
    case B_RIGHT: case B_A: settings_change(settings_row_at(g_ui.set_sel), +1); break;
    case B_B: case B_R2: case B_START: settings_close(); break;
    }
}

/* ---- grid editor input ---------------------------------------------------- */
static const float ED_ZOOMS[] = { 1, 2, 4, 8, 16 };

static void editor_bpm_step(double d) {
    Track *t = g_ed.t; if (!t) return;
    double b = t->bpm > 0 && atomic_load(&t->analysed) == 1 ? t->bpm : 120;
    editor_bpm_set(round((b + d) * 1000) / 1000);
}

static void editor_press(int b) {
    if (remote_library_client()) {
        if (g_held[B_START] && b != B_START) {
            int slot=mapping_hotcue_slot(LAYER_START,b);
            if (slot>=0) {
                g_editor_hot_pending[b]=1; g_editor_hot_deleted[b]=0;
                g_editor_hot_slot[b]=slot; return;
            }
        }
        if (b==B_B && !g_held[B_SELECT] && !g_held[B_START]) {
            link_remote_command(LINK_CMD_GRID_CLOSE,0); g_ed.open=0;
            g_ed.t=NULL; g_ui.browser=1; return;
        }
        link_remote_command(LINK_CMD_GRID_BUTTON,(float)(b | (!!g_held[B_SELECT]<<8) |
                            (!!g_held[B_START]<<9)));
        return;
    }
    if (g_held[B_START] && b != B_START) {
        if (b == B_L3) {
            if (g_ed.hot_clear_until && SDL_GetTicks() < g_ed.hot_clear_until) {
                g_ed.hot_clear_until = 0; editor_hotcue_clear_all();
            } else {
                g_ed.hot_clear_until = SDL_GetTicks() + 2200;
                ui_toast("PRESS START + L3 AGAIN TO CLEAR ALL");
            }
            return;
        }
        int slot=mapping_hotcue_slot(LAYER_START,b);
        if (slot >= 0) {
            g_editor_hot_pending[b] = 1;
            g_editor_hot_deleted[b] = 0;
            g_editor_hot_slot[b] = slot;
            return;
        }
    }
    if (g_held[B_SELECT]) {
        Track *t = g_ed.t;
        int grid = t && atomic_load(&t->analysed) == 1 && t->bpm > 0;
        switch (b) {
        case B_L2: if (grid) { editor_bpm_set(t->bpm * 0.5); ui_toast("BPM HALVED"); } break;
        case B_R2: if (grid) { editor_bpm_set(t->bpm * 2.0); ui_toast("BPM DOUBLED"); } break;
        case B_A:  if (grid) { editor_round_bpm(); ui_toast("BPM ROUNDED"); } break;
        case B_B:  editor_revert(); ui_toast("GRID: back to how it was"); break;
        case B_X:  editor_auto(); break;
        case B_Y:  editor_snap_to_hit(); break;
        case B_UP: case B_DOWN: {
            int z = 2;
            for (int i = 0; i < 5; i++) if (fabsf(ED_ZOOMS[i] - g_ed.zoom) < 0.01f) z = i;
            z += b == B_UP ? -1 : 1; if (z < 0) z = 0; if (z > 4) z = 4;
            g_ed.zoom = ED_ZOOMS[z];
            break;
        }
        }
        return;
    }
    switch (b) {
    case B_START: editor_toggle_play(); break;
    case B_B:     editor_close(); break;
    case B_A:     editor_set_downbeat(); ui_toast("BEAT 1 HERE"); break;
    case B_Y:     editor_beat_here(); ui_toast("BEAT ON THE PLAYHEAD"); break;
    case B_X:     g_eng.ed_metro = !g_eng.ed_metro; ui_toast("METRONOME %s", g_eng.ed_metro ? "ON" : "OFF"); break;
    case B_LEFT:  editor_shift_ms(-1); break;
    case B_RIGHT: editor_shift_ms(+1); break;
    case B_UP:    editor_bpm_step(+0.01); break;
    case B_DOWN:  editor_bpm_step(-0.01); break;
    case B_L1:    editor_seek_beats(-4); break;
    case B_R1:    editor_seek_beats(+4); break;
    case B_L2:    editor_seek_beats(-64); break;
    case B_R2:    editor_seek_beats(+64); break;
    }
}
void remote_grid_button(int encoded) {
    if (!library_host() || !g_ed.open) return;
    int b=encoded&255;
    if (b<0 || b>=B_COUNT) return;
    int sel=g_held[B_SELECT], start=g_held[B_START];
    g_held[B_SELECT]=!!(encoded&256); g_held[B_START]=!!(encoded&512);
    editor_press(b);
    g_held[B_SELECT]=sel; g_held[B_START]=start;
}

/* held buttons repeat, getting faster; sticks scrub */
static void editor_continuous(float dt, const float *st) {
    if (remote_library_client()) {
        Uint32 now=SDL_GetTicks();
        for(int b=B_UP;b<=B_RIGHT;b++)
            if(g_held[b] && now-g_down_at[b]>300 && now-g_repeat_at[b]>90) {
                g_repeat_at[b]=now;
                link_remote_command(LINK_CMD_GRID_BUTTON,
                    (float)(b | (!!g_held[B_SELECT]<<8)));
            }
        float x=st[0], fine=st[2];
        if(x!=0 || fine!=0) link_remote_command(LINK_CMD_GRID_SEEK,
            (float)(editor_pos()+(x*fabsf(x)*6+fine*fabsf(fine)*.25f)*dt));
        return;
    }
    Uint32 now = SDL_GetTicks();
    if (!g_held[B_SELECT]) {
        for (int b = B_LEFT; b <= B_RIGHT; b++)
            if (g_held[b] && now - g_down_at[b] > 300 && now - g_repeat_at[b] > 40) {
                g_repeat_at[b] = now;
                double ms = now - g_down_at[b] > 1500 ? 4 : 1;
                editor_shift_ms(b == B_LEFT ? -ms : ms);
            }
        /* BPM: a tap is 0.01. Held, it fine-tunes in 0.01 steps every 40 ms
         * (~0.25 BPM a second) for the first 3 s; after that it runs through
         * whole BPM numbers every 100 ms (~10 a second, landing on round
         * values). Steps follow the clock, not the frame rate. */
        for (int b = B_UP; b <= B_DOWN; b++) {
            if (!g_held[b]) continue;
            Uint32 held = now - g_down_at[b];
            if (held > 3000) {
                Uint32 due0 = g_down_at[b] + 3000;
                if ((int32_t)(g_repeat_at[b] - due0) < 0) g_repeat_at[b] = due0;
                for (int k = 0; k < 3 && (int32_t)(now - g_repeat_at[b]) >= 0; k++) {
                    g_repeat_at[b] += 100;
                    Track *t = g_ed.t;
                    double cur = t && t->bpm > 0 && atomic_load(&t->analysed) == 1 ? t->bpm : 120;
                    editor_bpm_set(b == B_UP ? floor(cur + 1e-6) + 1 : ceil(cur - 1e-6) - 1);
                }
            } else if (held > 300) {
                Uint32 due0 = g_down_at[b] + 300;
                if ((int32_t)(g_repeat_at[b] - due0) < 0) g_repeat_at[b] = due0;
                for (int k = 0; k < 4 && (int32_t)(now - g_repeat_at[b]) >= 0; k++) {
                    g_repeat_at[b] += 40;
                    editor_bpm_step(b == B_UP ? 0.01 : -0.01);
                }
            }
        }
        int jb[4] = { B_L1, B_R1, B_L2, B_R2 }, jn[4] = { -4, 4, -64, 64 };
        for (int i = 0; i < 4; i++)
            if (g_held[jb[i]] && now - g_down_at[jb[i]] > 400 && now - g_repeat_at[jb[i]] > 160) {
                g_repeat_at[jb[i]] = now; editor_seek_beats(jn[i]);
            }
    }
    float x = st[0], fx = st[2];
    if (x != 0 || fx != 0) editor_seek(editor_pos() + (x * fabsf(x) * 6.0 + fx * fabsf(fx) * 0.25) * dt);
}


/* Stick gestures on the deck screen, made by pressing SELECT while a stick is
 * pushed:  up / down (an FX playing) -> lock the FX at that amount, or unlock
 * it;  left / right at least 75 % -> backspin (a playing deck).  That deck's
 * stick then does nothing until it is back in the centre, so the SELECT
 * layer's tempo / volume and the jog do not jump in. */
static int g_stick_used[2];
static float reach_scale(int a, float v);
static void select_gestures(void) {
    for (int k = 0; k < (layout_single_deck()?1:2); k++) {
        float x = axis(k * 2), y = axis(k * 2 + 1);
        Deck *d = &g_eng.deck[k];
        if (fabsf(y) > fabsf(x) && fabsf(y) >= 0.25f) {     /* each direction locks on its own */
            float s = -reach_scale(k * 2 + 1, y);
            int dir = s > 0 ? 0 : 1;
            const char *nm = dir ? "DOWN" : "UP";
            if (g_ui.fx_lock[k][dir]) { g_ui.fx_lock[k][dir] = 0; ui_toast("DECK %c  %s FX UNLOCKED", 'A' + k, nm); }
            else {
                g_ui.fx_lock[k][dir] = 1; g_ui.fx_lock_val[k][dir] = fabsf(s);
                ui_toast("DECK %c  %s FX LOCKED  (stick %s + SELECT to unlock)", 'A' + k, nm, dir ? "down" : "up");
            }
            g_stick_used[k] = 1;
        } else if (fabsf(reach_scale(k * 2, x)) >= 0.75f) {
            if (d->playing && d->track) { atomic_fetch_add(&d->spin_req, 1); ui_toast("DECK %c  BACKSPIN", 'A' + k); }
            g_stick_used[k] = 1;
        }
    }
}

/* START is a layer key on the deck screen: buttons pressed while it is held
 * use the START layer (stems by default); START's own action (BROWSE) runs
 * when it is let go without another button. In the mapping menu, START let
 * go alone (while waiting for a button) assigns START itself. */
static int g_start_armed, g_start_used, g_start_map;
static Uint32 g_combo_at; static int g_combo_done, g_combo_shown;   /* MONOPAD_V1: START + SELECT held */

static void press(int b) {
    Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
    g_last_input = now_seconds();
    g_held[b] = 1; g_ui.pad_held[b] = 1; g_down_at[b] = g_repeat_at[b] = SDL_GetTicks();
    if (g_ui.quit_ask && SDL_GetTicks() - g_ui.quit_ask > 6000) g_ui.quit_ask = 0;   /* QUITASK_V1: the card times out */
    if (g_ui.quit_ask) {
        /* the quit card is up: the bottom button (B_B, printed A on the Ally) or
         * SELECT+START again quits; anything else closes the card and does nothing else */
        if (b == B_SELECT) { g_ui.sel_used = 1; return; }
        if (b == B_B || (b == B_START && g_held[B_SELECT])) {
            g_ui.quit_ask = 0;
            if (g_ui.settings) settings_save();
            QUIT("SELECT+START, confirmed");
            return;
        }
        g_ui.quit_ask = 0;
        if (g_held[B_SELECT]) g_ui.sel_used = 1;
        g_swallow[b] = 1; g_held[b] = 0; g_ui.pad_held[b] = 0;
        ui_toast("Still here: decks4all keeps running");
        return;
    }
    if (mono_feed_on()) {                          /* FEED_V1: any button brings the decks back and does nothing else */
        mono_feed_toggle(); g_swallow[b] = 1; g_held[b] = 0; g_ui.pad_held[b] = 0; return;
    }
    if (b == B_START && !g_held[B_SELECT] && g_ui.settings && g_ui.sub == 1 && g_ui.map_wait) { g_start_map = 1; return; }
    if (b != B_START && b != B_SELECT) g_start_map = 0;
    /* Any companion button makes this a START-layer gesture, never a tap.
     * Set this before routing to editor, browser, mixer or deck handlers so
     * releasing START cannot accidentally dispatch its plain BROWSE action. */
    if (b != B_START && b != B_SELECT && g_held[B_START] && g_start_armed) g_start_used = 1;
    if (b == B_SELECT && g_held[B_START] && g_start_armed && !g_ui.settings && !g_ed.open && !g_ui.browser) {
        /* MONOPAD_V1: START + SELECT. Let go before 1 s = AUTOMIX; 5 s = gamepad mode on / off */
        g_start_used = 1; g_combo_at = SDL_GetTicks(); if (!g_combo_at) g_combo_at = 1; g_combo_done = 0;
        g_ui.sel_used = 1; g_ui.sel_down_at = SDL_GetTicks();   /* MONOLITH: this SELECT is not a tap / long hold */
        return;
    }
    if (b != B_SELECT && g_held[B_SELECT]) g_ui.sel_used = 1;   /* SELMODE_V1: SELECT was a modifier, not a tap */
    if (b == B_SELECT) {
        g_ui.sel_used = 0; g_ui.sel_down_at = SDL_GetTicks();
        if (!g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) {
            int u0 = g_stick_used[0], u1 = g_stick_used[1];
            select_gestures();
            if (g_stick_used[0] != u0 || g_stick_used[1] != u1) g_ui.sel_used = 1;
        }
        return;
    }
    if (g_held[B_SELECT] && b == B_START) {          /* MONOPAD_V1: SELECT then START = the same combo (quit is in CONTROLS now) */
        if (g_mono.on && !g_ui.settings && !g_ed.open && !g_ui.browser) {
            g_combo_at = SDL_GetTicks(); if (!g_combo_at) g_combo_at = 1; g_combo_done = 0;
            g_ui.sel_used = 1; g_start_armed = 1; g_start_used = 1; return;
        }
        g_quit_hold = SDL_GetTicks(); if (!g_quit_hold) g_quit_hold = 1;
        ui_toast("HOLD SELECT+START 2 s TO QUIT");
        return;
    }
    if (g_ui.settings) { settings_press(b); return; }
    if (g_ed.open) {
        /* Grid Editor uses the same tap/hold START gesture as the deck. Do not
         * toggle preview on START-down: wait until release so a held START can
         * expose and edit the hotcue layer. */
        if (b == B_START && !g_held[B_SELECT]) {
            g_start_armed = 1; g_start_used = 0; g_ui.start_held = 1; return;
        }
        editor_press(b); return;
    }
    if (g_ui.sets_open) { sets_press(b); return; }
    if (g_ui.browser) { browser_press(b); return; }
    if (g_mono.on && mono_gamepad_press(b)) { g_swallow[b] = 1; return; }   /* MONOPAD_V1: gamepad mode moves the focus */
    if (g_mono.on && mono_controls_open() == 1) { mono_controls_button(b); g_swallow[b] = 1; return; }   /* MONOPAD_V1: CONTROLS picks the button, nothing runs */
    if (g_mono.on && !g_held[B_SELECT] && !g_held[B_START] && !mono_macros_open() && mono_search_press(b)) return;   /* TABS_V1 */
    if (g_ui.mixer_open && layout_single_deck() && !g_set.hide_mixer && b>=B_UP && !g_held[B_SELECT] && !g_held[B_START]) {
        int count=mixer_count();
        if (b==B_LEFT || b==B_RIGHT)
            g_ui.mix_sel=(g_ui.mix_sel+count+(b==B_LEFT?-1:1))%count;
        else {
            int i=g_ui.mix_sel;
            mixer_set(i,mixer_value(i)+(b==B_UP?.025f:-.025f));
        }
        return;
    }
    /* the deck screen: whatever the mapping says (the default is the original layout) */
    if (b == B_START && !g_held[B_SELECT]) { g_start_armed = 1; g_start_used = 0; return; }
    int layer = g_held[B_SELECT] ? LAYER_SELECT : g_held[B_START] && g_start_armed ? LAYER_START : LAYER_PLAIN;
    if (g_mono.on) {                                   /* MONOPAD_V1: the open macro page, else this tab's own map */
        int a = mono_macros_open() && layer == LAYER_PLAIN ? monopad_macro_action(mono_macros_page(), b) : 0;
        if (!a) a = monopad_action(mono_tab(), layer, b);
        monopad_press(b, a);
        return;
    }
    if (layer == LAYER_PLAIN && g_ui.sel_mode) mapping_mode_press(b, g_ui.sel_mode);   /* SELMODE_V1 */
    else mapping_pad_press(b, layer);
    (void)A; (void)B;
}

static void release(int b) {
    g_last_input = now_seconds();
    g_held[b] = 0; g_ui.pad_held[b] = 0;
    mono_gamepad_release(b);                       /* GPAUTOMIX_V1: X loopjumps end on release */
    if (g_swallow[b]) { g_swallow[b] = 0; return; }   /* QUITASK_V1 */
    if (g_ed.open && b != B_START && g_editor_hot_pending[b]) {
        if (remote_library_client()) link_remote_command(
            SDL_GetTicks()-g_down_at[b]>=650 ? LINK_CMD_GRID_HOT_DELETE:LINK_CMD_GRID_HOT_SET,
            (float)g_editor_hot_slot[b]);
        else if (!g_editor_hot_deleted[b]) editor_hotcue(g_editor_hot_slot[b]);
        g_editor_hot_pending[b] = g_editor_hot_deleted[b] = 0;
        g_editor_hot_slot[b] = -1;
        return;
    }
    if (b == B_START && g_start_map) {                 /* mapping menu: START alone */
        g_start_map = 0;
        if (g_ui.settings && g_ui.sub == 1 && g_ui.map_wait) {
            char m[200]; g_ui.map_wait = 0;
            mapping_assign_pad(g_ui.sub_sel, LAYER_PLAIN, B_START, m, sizeof m);
            if (m[0]) ui_toast("%s", m);
        }
        return;
    }
    if (b == B_START && g_start_armed) {               /* START tapped alone: its own action */
        g_start_armed = 0;
        g_ui.start_held = 0;
        if (!g_start_used && !g_ui.settings && !g_ui.browser) {
            if (g_ed.open) {
                if(remote_library_client()) link_remote_command(LINK_CMD_GRID_BUTTON,B_START);
                else editor_toggle_play();
            }
            else if (g_mono.on) mono_tab_step(1);       /* PADMAP_V1: in MONOLITH, START only changes tab (next) */
            else mapping_pad_press(B_START, LAYER_PLAIN), mapping_pad_release(B_START);
        }
        return;
    }
    if (b == B_SELECT && !g_ui.sel_used && g_ui.browser && g_sk.open && !g_sk.kb && !g_sk.login && !g_ui.settings && !g_ed.open
        && SDL_GetTicks() - g_ui.sel_down_at < 500) sk_login_open();   /* SK_LOGIN_V1: a SELECT tap in the launcher */
    if (b == B_SELECT && !g_ui.sel_used && !g_held[B_START] && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) {
        /* SELMODE_V1: SELECT alone, with no other button or stick: a tap steps the
         * mode, half a second or more goes back to NORMAL */
        if (g_mono.on) {                               /* MONOPAD_V1: a SELECT tap opens / closes the MACROS screen */
            if (SDL_GetTicks() - g_ui.sel_down_at < 500) mono_macros_toggle();
            g_ui.sel_mode = 0;
        } else if (SDL_GetTicks() - g_ui.sel_down_at < 500) {
            g_ui.sel_mode = (g_ui.sel_mode + 1) % 4;
            ui_toast("MODE: %s%s", mapping_mode_name(g_ui.sel_mode), g_ui.sel_mode ? "   (hold SELECT: back to NORMAL)" : "");
        } else {   /* classic view: a long SELECT goes back to MONOLITH (never away from it) */
            g_ui.sel_mode = 0; g_mono.on = 1;
            ui_toast(g_mono.on ? "MONOLITH VIEW" : "DECKS VIEW   (hold SELECT: back to MONOLITH)");
        }
    }
    mapping_pad_release(b);
}

/* Handheld sticks rarely reach full scale (the R36 Ultra tops out near 80 %).
 * The FX amount is scaled by the furthest the stick has been seen to go, so
 * a full push always means full effect -- a full filter cut, for example. */
static float g_reach[4] = { 0.72f, 0.72f, 0.72f, 0.72f };
static float reach_scale(int a, float v) {
    float av = fabsf(v);
    if (av > g_reach[a]) g_reach[a] = av > 1 ? 1 : av;
    float r = v / g_reach[a];
    return r > 1 ? 1 : r < -1 ? -1 : r;
}

/* continuous controls, every frame */
static void continuous(float dt) {
    Uint32 now = SDL_GetTicks();
    /* PADMAP_V1: in MONOLITH every way into the old finder lands on SEARCH, except
     * the explicit SOULSEEK button (and Claude's remote search), which keep the launcher */
    /* NOFINDER_V1: in MONOLITH the old track finder never shows. Only its Soulseek panel and SETTINGS
     * are still allowed; closing them goes back to SEARCH, not to the old list. */
    if (g_mono.on && g_ui.browser && !g_ui.settings && !(g_sk.open && g_br_allow)) { g_ui.browser = 0; g_sk.open = 0; g_br_allow = 0; mono_tab_set(5); }
    if (!g_ui.browser) g_br_allow = 0;
    if (g_mono.on && g_ui.sets_open && !g_ui.sets_ren) { g_ui.sets_open = 0; mono_search_sets(); }   /* the old SETS screen -> SEARCH > SETS */
    if (!g_mono.on && !getenv("OD2_MONO")) g_mono.on = 1;   /* NOFINDER_V1: no way back to the classic decks view */
    if (g_combo_at) {                                  /* MONOPAD_V1: START + SELECT */
        Uint32 el = now - g_combo_at;
        if (!g_held[B_SELECT] || !g_held[B_START]) {
            if (!g_combo_done) { if (el < 1000) automix_toggle();
                else if (el >= 2000 && envi("OD2_CONSOLE", 0)) { g_ui.quit_ask = now ? now : 1; od2_log("quit: asked (START+SELECT let go after 2 s)"); }   /* CONSOLE_V1: no touch screen or keyboard: the way out */
                else ui_toast("CANCELLED"); }
            g_combo_at = 0; g_combo_shown = 0;
        } else if (!g_combo_done && el >= 3000) {   /* SELMODE_V1: was 5 s */
            g_combo_done = 1; mono_gamepad_toggle();
        } else if (!g_combo_done && el >= 1000 && (int)(el / 1000) != g_combo_shown) {
            g_combo_shown = el / 1000;
            if (envi("OD2_CONSOLE", 0) && el >= 2000) ui_toast("LET GO: QUIT   KEEP HOLDING: %s MODE", mono_gamepad_on() ? "HOTKEYS" : "SELECTION");
            else ui_toast("KEEP HOLDING: %s MODE IN %d", mono_gamepad_on() ? "HOTKEYS" : "SELECTION", 3 - g_combo_shown);
        }
    }
    monopad_tick(axis(0), axis(1));
    if (g_mono.on && mono_gamepad_on() && !g_ui.settings && !g_ui.browser)   /* MONOPAD_V1: the d-pad repeats while held */
        for (int b = B_UP; b <= B_RIGHT; b++)
            if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > (mono_gamepad_editing() ? 50 : 140)) { g_repeat_at[b] = now; mono_gamepad_press(b); }
    if (g_quit_hold) {                                 /* MONOLITH: quitting needs SELECT+START held 2 s */
        if (!g_held[B_SELECT] || !g_held[B_START]) g_quit_hold = 0;
        else if (now - g_quit_hold >= 2000) {
            g_quit_hold = 0;
            g_ui.quit_ask = now ? now : 1;
            od2_log("quit: asked (SELECT+START held 2 s)");
        }
    }
    float st[4] = { axis(0), axis(1), axis(2), axis(3) };
    if (g_mono.on && mono_gamepad_stick(st)) st[0] = st[1] = st[2] = st[3] = 0;   /* GPSTICK_V1 */
    if (g_held[B_SELECT]) {                            /* SELMODE_V1 */
        for (int a = 0; a < 4; a++) if (fabsf(st[a]) > 0.3f) g_ui.sel_used = 1;   /* SELECT + stick: tempo / volume */
    }
    if (st[0] != 0 || st[1] != 0 || st[2] != 0 || st[3] != 0) g_last_input = now_seconds();
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (k && layout_single_deck()) continue;
        float x = st[k * 2], y = st[k * 2 + 1];
        float ftarget = 0;                             /* stick FX: + up effect, - down effect */
        if (g_stick_used[k]) {                         /* a gesture was made: wait for the centre */
            if (fabsf(x) < 0.15f && fabsf(y) < 0.15f) g_stick_used[k] = 0;
            else x = y = 0;
        }
        if (k == 0 && (monopad_hyper_held(0) || monopad_hyper_held(1))) x = y = 0;   /* MONOPAD_V1: the stick sets the held edit */
        if (g_ui.settings || g_ed.open) { d->jog = 0; }
        else if (g_ui.browser) {
            d->jog = 0;
            if (k == 0 && fabsf(y) > 0.2f) {
                static float acc; acc += y * dt * 14;
                while (acc >= 1) { g_ui.sel++; acc -= 1; }
                while (acc <= -1) { g_ui.sel--; acc += 1; }
            }
        } else if (g_held[B_SELECT] && !layout_single_deck()) {
            d->jog = 0;
            if (x != 0) deck_tempo_nudge(d, 0.04 * (d->range / 0.16) * x * x * x * dt);
            if (y != 0) { d->volume -= y * 0.9f * dt; if (d->volume < 0) d->volume = 0; if (d->volume > 1) d->volume = 1; }
        } else {
            if (layout_single_deck()) {
                float rx=st[2], ry=st[3];
                if (fabsf(rx)>fabsf(ry)) {
                    float delta=.04f*(d->range/.16f)*rx*rx*rx*dt;
                    if(remote_library_client()) link_remote_command(LINK_CMD_TEMPO,delta);
                    else deck_tempo_nudge(d,delta);
                } else if (ry) {
                    int ch=assigned_deck_b()?9:4;
                    mixer_set(ch,mixer_value(ch)-ry*.9f*dt);
                }
            }
            if (fabsf(x) >= fabsf(y)) { d->jog = x; }
            else { d->jog = 0; ftarget = -reach_scale(k * 2 + 1, y); }
            if (!d->jog) d->jog=mapping_jog(k);
            if (ftarget == 0) ftarget = g_midi_fx[k];          /* a MIDI FX knob, when the stick rests */
        }
        /* the two effects are independent: a locked one holds (everywhere), the
         * other still follows the stick */
        float tg[2] = { ftarget > 0 ? ftarget : 0, ftarget < 0 ? -ftarget : 0 };
        for (int i = 0; i < 2; i++) if (g_ui.fx_lock[k][i]) tg[i] = g_ui.fx_lock_val[k][i];
        float jog=d->jog;
        link_sticks(k,&jog,tg);
        room_sticks(k,&jog,tg);                          /* ROOM_V1 */
        d->jog=jog;
        { float tf = g_ui.touch_filter[k];               /* DJTAB_V1: FILTER on the touch console */
          if (tf > 0.02f && tg[0] < tf) tg[0] = tf;
          if (tf < -0.02f && tg[1] < -tf) tg[1] = -tf; }
        float a = dt * 18; if (a > 1) a = 1;
        for (int i = 0; i < 2; i++) {
            d->fx_amt[i] += (tg[i] - d->fx_amt[i]) * a;
            if (d->fx_amt[i] < 0.002f) d->fx_amt[i] = 0;
        }
        d->filter = d->fx_amt[0] - d->fx_amt[1];
        /* VU decay */
        float v = d->vu; d->vu = 0;
        if (room_guest() && d->playing && d->track && d->track->wave) {   /* ROOM_V1: no sound here, the meter reads the waveform */
            int c = (int)(d->pos / d->track->rate * WAVE_CPS), n = atomic_load(&d->track->wave_cols); const uint8_t *w = d->track->wave + (c > 0 && c < n ? c : 0) * NBANDS;
            v = 0; for (int b = 0; b < NBANDS; b++) v = fmaxf(v, w[b] / 255.f); v *= .7f * d->volume;
        }
        g_ui.vu[k] = fmaxf(v, g_ui.vu[k] * powf(0.05f, dt));
    }
    if (g_ed.open && !g_ui.settings) {
        for (int b = 0; b < B_COUNT && !remote_library_client(); b++) {
            if (g_editor_hot_pending[b] && g_held[b] && !g_editor_hot_deleted[b] && now - g_down_at[b] >= 650) {
                if (g_ed.cues.mask & (1u << g_editor_hot_slot[b])) {
                    editor_hotcue_delete(g_editor_hot_slot[b]);
                    g_editor_hot_deleted[b] = 1;
                }
            }
        }
        editor_continuous(dt, st);
    }
    else if (g_ui.settings && g_ui.sub) {
        if (g_ui.map_wait && SDL_GetTicks() > g_ui.map_wait_until) { g_ui.map_wait = 0; ui_toast("No button pressed -- nothing changed"); }
        if (!g_ui.map_wait && mapping_midi_learning() <= 0)
            for (int b = B_UP; b <= B_RIGHT; b++)
                if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > 90) {
                    g_repeat_at[b] = now;
                    int n = g_ui.sub == 1 ? NACT : g_ui.sub == 4 ? NGAINROWS : g_ui.sub == 5 ? NSTEMROWS : g_ui.sub == 6 ? NLAYOUTROWS : g_ui.sub == 7 ? LINK_ROWS : g_ui.sub == 8 ? DVS_ROWS : NAUDIO;
                    if (g_ui.sub == 3) { if (b <= B_DOWN) settings_press(b); continue; }
                    if (b <= B_DOWN) g_ui.sub_sel = (g_ui.sub_sel + (b == B_UP ? n - 1 : 1)) % n;
                    else if (g_ui.sub == 2 && (g_ui.sub_sel == 5 || g_ui.sub_sel == 6)) audio_row_change(g_ui.sub_sel, b == B_LEFT ? -1 : 1);
                    else if (g_ui.sub == 4) gain_row_change(g_ui.sub_sel, b == B_LEFT ? -1 : 1);
                }
    } else if (g_ui.settings) {
        for (int b = B_UP; b <= B_RIGHT; b++)
            if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > 120) {
                g_repeat_at[b] = now;
                /* set_sel is a display-row index.  The visible list is a
                 * filtered/reordered projection of the setting enum, so it
                 * must never be wrapped using NSETTINGS (the enum count). */
                int n = settings_visible_count();
                if (b <= B_DOWN) g_ui.set_sel = (g_ui.set_sel + (b == B_UP ? n - 1 : 1)) % n;
                else settings_change(settings_row_at(g_ui.set_sel), b == B_LEFT ? -1 : 1);
            }
    } else if (g_ui.browser) {
        for (int b = B_UP; b <= B_DOWN; b++)
            if (g_held[b] && !g_held[B_SELECT] && now - g_down_at[b] > 300 && now - g_repeat_at[b] > 55) {
                g_repeat_at[b] = now; g_ui.sel += b == B_UP ? -1 : 1;
            }
        if (g_ui.sel < 0) g_ui.sel = 0;
        int bn = (remote_library_client()) ? link_remote_library_count() : g_lib.n;
        if (g_ui.sel >= bn) g_ui.sel = bn - 1;
    } else {
        if (g_ui.mixer_open && layout_single_deck() && !g_set.hide_mixer && !g_held[B_SELECT])
            for (int b=B_UP;b<=B_DOWN;b++) if (g_held[b] && now-g_down_at[b]>250) {
                int i=g_ui.mix_sel;
                mixer_set(i,mixer_value(i)+(b==B_UP?dt:-dt)*.75f);
            }
        for (int b = 0; b < B_COUNT; b++) {           /* crossfader buttons slide while held */
            if (!g_held[b] || now - g_down_at[b] <= 180) continue;
            int a = mapping_held_action(b);
            if (a == ACT_XF_LEFT)  { g_eng.xfade -= 1.2f * dt; if (g_eng.xfade < 0) g_eng.xfade = 0; }
            if (a == ACT_XF_RIGHT) { g_eng.xfade += 1.2f * dt; if (g_eng.xfade > 1) g_eng.xfade = 1; }
        }
    }
    /* Holding START by itself is also an intentional layer gesture: once the
     * panel has been held open past the tap window, releasing it must not run
     * START's plain BROWSE action. A quick press/release remains a tap. */
    if (g_start_armed && g_held[B_START] && now - g_down_at[B_START] >= 300) g_start_used = 1;
    g_ui.select_held = g_held[B_SELECT];
    g_ui.start_held = g_held[B_START] && g_start_armed && !g_held[B_SELECT];
}

/* once analysis is known, park a freshly loaded deck on its auto cue */
static void apply_pending_cues(void) {
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (!g_pending_cue[k] || !d->track) continue;
        int an = atomic_load(&d->track->analysed);
        if (an == 0) continue;
        double cs = an == 1 ? d->track->default_cue : d->track->audio_start;
        engine_lock();
        if (!d->playing && d->pos < 1 && d->cue < 1) { d->cue = cs * d->track->rate; d->pos = d->cue; }
        engine_unlock();
        g_pending_cue[k] = 0;
    }
}


/* Soulseek panel keys (desktop): letters type the search, Enter searches (or
 * loads / downloads the selected row when nothing new was typed), F1 / F2 deck
 * A / B, Esc clears the search, Tab goes to the folders. 1 = handled. */
static int sk_key(const SDL_Event *e) {
    SDL_Keycode k = e->key.keysym.sym; int down = e->type == SDL_KEYDOWN;
    int b = k == SDLK_UP ? B_UP : k == SDLK_DOWN ? B_DOWN : k == SDLK_PAGEUP ? B_L1 : k == SDLK_PAGEDOWN ? B_R1 : -1;
    if (b >= 0) { if (down) press(b); else release(b); return 1; }
    if (k == SDLK_F11 || k == SDLK_LSHIFT) return 0;
    if (!down) return 1;
    if (g_sk.login) {                                 /* SK_LOGIN_V1 account screen */
        switch (k) {
        case SDLK_BACKSPACE: sk_kb_del(); break;
        case SDLK_TAB: g_sk.lf = (g_sk.lf + ((e->key.keysym.mod & KMOD_SHIFT) ? 4 : 1)) % 5; break;
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (g_sk.lf == 0) g_sk.lf = 1; else if (g_sk.lf == 1) sk_login_connect(); else sk_login_do(g_sk.lf);
            g_sk.kb = 0; break;
        case SDLK_ESCAPE: if (g_sk.kb) g_sk.kb = 0; else sk_login_close(); break;
        case SDLK_LEFT: if (g_sk.lf > 2) g_sk.lf--; break;
        case SDLK_RIGHT: if (g_sk.lf >= 2 && g_sk.lf < 4) g_sk.lf++; break;
        case SDLK_F3: sk_login_close(); break;
        }
        return 1;
    }
    switch (k) {
    case SDLK_F3: sk_login_open(); return 1;
    case SDLK_BACKSPACE: {
        size_t n = strlen(g_sk.q);
        if (n) { n--; while (n && ((unsigned char)g_sk.q[n] & 0xC0) == 0x80) n--; g_sk.q[n] = 0; g_sk.typed = 1; }
        return 1; }
    case SDLK_RETURN: case SDLK_KP_ENTER:
        if (g_sk.typed || g_sk.n == 0) sk_send_query(); else sk_act(0);
        return 1;
    case SDLK_ESCAPE:
        if (g_sk.q[0]) { g_sk.q[0] = 0; sk_send_query(); } else g_ui.browser = 0;
        return 1;
    case SDLK_TAB: g_sk.open = 0; return 1;
    case SDLK_LEFT:  if (!g_sk.q[0] || !g_sk.typed) sk_filter(g_sk.filter + 2); return 1;
    case SDLK_RIGHT: if (!g_sk.q[0] || !g_sk.typed) sk_filter(g_sk.filter + 1); return 1;
    case SDLK_F1:  sk_act(0); return 1;
    case SDLK_F2:  sk_act(1); return 1;
    }
    return 1;                                       /* the text itself comes as SDL_TEXTINPUT */
}

/* Handheld (PortMaster): the launcher sets OD2_MUSIC and OD2_DATA.
 * Desktop: settings in the per-user app folder; music from the command line,
 * else OD2_MUSIC, else the last folder dropped on the window, else ~/Music. */
static void save_music_dir(void) {
    char p[1100]; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
    FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%s\n", g_music); fclose(f); }
}
static void setup_paths(const char *arg_music) {
    if (!g_desktop) {
        snprintf(g_music, sizeof g_music, "%s", envs("OD2_MUSIC", "/roms/music"));
        snprintf(g_data, sizeof g_data, "%s", envs("OD2_DATA", "./data"));
        if (!getenv("OD2_TEST")) {                     /* the folder browsed last time, if it is still there */
            char p[1100], d[1024] = ""; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
            FILE *f = fopen(p, "r");
            if (f) { if (fgets(d, sizeof d, f)) d[strcspn(d, "\r\n")] = 0; fclose(f); }
            struct stat st;
            if (d[0] && stat(d, &st) == 0 && S_ISDIR(st.st_mode)) snprintf(g_music, sizeof g_music, "%s", d);
        }
    } else {
        const char *d = getenv("OD2_DATA");
        if (d && *d) snprintf(g_data, sizeof g_data, "%s", d); else plat_data_dir(g_data, sizeof g_data);
        g_music[0] = 0;
        if (arg_music) snprintf(g_music, sizeof g_music, "%s", arg_music);
        else if (getenv("OD2_MUSIC") && *getenv("OD2_MUSIC")) snprintf(g_music, sizeof g_music, "%s", getenv("OD2_MUSIC"));
        else {
            char p[1100]; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
            FILE *f = fopen(p, "r");
            if (f) { if (fgets(g_music, sizeof g_music, f)) g_music[strcspn(g_music, "\r\n")] = 0; fclose(f); }
        }
        if (!g_music[0]) plat_music_dir(g_music, sizeof g_music);
    }
    snprintf(g_cache, sizeof g_cache, "%s/cache", g_data);
    if (getenv("OD2_CACHE") && *getenv("OD2_CACHE")) snprintf(g_cache, sizeof g_cache, "%s", getenv("OD2_CACHE"));   /* SHARED_CACHE_V1: one analysis cache for every MONOLITH version */
    plat_mkdir(g_data); plat_mkdir(g_cache);
}

/* the browser moves to another folder (remembered for next time) */
static void browse_to(const char *dir, const char *select_path) {
    library_reopen(dir);
    snprintf(g_music, sizeof g_music, "%s", dir);
    if (!getenv("OD2_TEST")) save_music_dir();
    g_ui.sel = 0; g_ui.scroll = 0;
    if (select_path) {
        for (int i = 0; i < g_lib.n; i++) if (!strcmp(g_lib.e[i].path, select_path)) { g_ui.sel = i; break; }
    } else if (g_lib.n > 1 && g_lib.e[0].kind == LIB_UP) g_ui.sel = 1;  /* the first thing inside */
}

/* TABS_V1: the SEARCH tab loads and browses through these */
void mono_open_soulseek(void) { if (envi("OD2_CONSOLE", 0)) sk_bridge_ensure(); g_sk.open = 1; g_sk.kb = 0; g_ui.browser = 1; g_br_allow = 1; }   /* PADMAP_V1 */
void mono_open_settings(void) { g_ui.settings = 1; }
void mono_quit(void) { if (g_ui.settings) settings_save(); QUIT("CONTROLS > QUIT, confirmed"); }   /* MONOPAD_V1 */
int mono_load_path(int k, const char *path) {
    if (layout_single_deck()) k = 0;
    if (k < 0 || k > 1 || !path || !path[0]) return 0;
    if (room_load(k, path)) return 0;                  /* ROOM_V1: the host loads it */
    Deck *d = &g_eng.deck[k];
    if (d->playing) { ui_toast("DECK %c IS PLAYING -- PAUSE IT TO LOAD", k ? 'R' : 'L'); return 0; }
    FILE *chk = fopen(path, "rb"); if (!chk) { ui_toast("FILE NOT FOUND -- MOVED OR DELETED?"); return 0; } fclose(chk);
    deck_load(d, track_load(path, g_eng.rate, g_cache, 1));
    g_pending_cue[k] = 1;
    return 1;
}
void mono_browse(const char *dir) { char p[1024]; snprintf(p, sizeof p, "%s", dir); browse_to(p, NULL); }
void mono_set_add(const char *path, const char *title) { sets_add_path(path, title); }

/* desktop: a folder (or a track in it) dropped on the window becomes the music folder */
static void drop_path(const char *p) {
    char dir[1024]; snprintf(dir, sizeof dir, "%s", p);
    struct stat st;
    if (stat(dir, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {                       /* a file: use its folder */
        char *s1 = strrchr(dir, '/'), *s2 = strrchr(dir, '\\');
        char *s = s1 > s2 ? s1 : s2; if (!s) return; *s = 0;
    }
    browse_to(dir, NULL);
    if (mono_vr_button()) mono_sx_rescan(dir);         /* ADD SONGS */
    g_ui.browser = 1;
    ui_toast("Music folder: %d tracks", g_lib.ntracks);
}
static void load_settings(void) { settings_load(g_data); map_single = !!layout_single_deck(); }

/* ---- offline test mode ----------------------------------------------------
 * OD2_TEST=1 OD2_LOAD_A=file OD2_LOAD_B=file OD2_SECONDS=20
 * OD2_SCRIPT="0:A.play,0:B.play,2:B.sync,19:shot=/tmp/a.png" OD2_WAV=/tmp/o.wav
 */
static SDL_Renderer *g_shot_r; static SDL_Surface *g_shot_s;

/* ---- screen size ------------------------------------------------------------
 * Logical size from the physical one. 720x720 stays 720x720 (1:1). Very
 * short screens (under 400 lines, e.g. 480x320) are drawn at 480 lines with
 * the compact layout; short ones at 600 logical lines and scaled down (640x480 -> 800x600),
 * very tall ones at 720 and scaled up (1920x1080 -> 1280x720), so text keeps a
 * sensible size; the width always follows the screen's shape. */
int g_sw = 720, g_sh = 720;
void screen_pick(int w, int h) {
    if (w < 64 || h < 64) { w = 720; h = 720; }
    /* Keep the shared layout bounded on desktop and handheld alike. */
    double lh = h < 400 ? 480 : h < 600 ? 600 : (h > 900 ? 720 : h), lw = w * lh / h;   /* 480x320 -> 720x480 (compact) */
    { const char *e = getenv("OD2_LAYOUT_H");        /* decks4all-1080: OD2_LAYOUT_H=1080 draws 1920x1080 1:1 (0 = automatic) */
      int fh = e ? atoi(e) : 0;
      if (fh >= 320 && fh <= 1200) { lh = fh; lw = w * lh / h; } }
    if (lw < 640) { lh = lh * 640 / lw; lw = 640; }
    if (lw > 1920) { lh = lh * 1920 / lw; lw = 1920; }
    if (lh > 1200) lh = 1200;
    g_sw = (int)(lw + 0.5); g_sh = (int)(lh + 0.5);
}
static int env_res(int *w, int *h) {
    const char *e = getenv("OD2_RES");
    return e && sscanf(e, "%dx%d", w, h) == 2;
}

static void desktop_resize(SDL_Window *win, SDL_Renderer *r, int w, int h) {
    if (!g_desktop || w < 64 || h < 64) return;
    screen_pick(w, h);
    SDL_RenderSetLogicalSize(r, SCREEN_W, SCREEN_H);
    ui_init(r);                         /* rebuild size-dependent wave caches */
    od2_log("window resize: %dx%d -> logical %dx%d", w, h, SCREEN_W, SCREEN_H);
    (void)win;
}

static void screenshot(const char *path) {
    if (!g_shot_s) {
        g_shot_s = SDL_CreateRGBSurfaceWithFormat(0, SCREEN_W, SCREEN_H, 32, SDL_PIXELFORMAT_ABGR8888);
        g_shot_r = SDL_CreateSoftwareRenderer(g_shot_s);
        if (ui_init(g_shot_r) != 0) { od2_log("test: ui_init failed"); return; }
    }
    mono_vr_frame(g_shot_r);
    SDL_RenderPresent(g_shot_r);
    stbi_write_png(path, g_shot_s->w, g_shot_s->h, 4, g_shot_s->pixels, g_shot_s->pitch);
    od2_log("test: screenshot %s", path);
}

static void run_cmd(const char *c) {
    Deck *d = NULL;
    if (c[0] == 'A' && c[1] == '.') { d = &g_eng.deck[0]; c += 2; }
    else if (c[0] == 'B' && c[1] == '.') { d = &g_eng.deck[1]; c += 2; }
    const char *eq = strchr(c, '='); double v = eq ? atof(eq + 1) : 0;
    #define IS(s) (!strncmp(c, s, strlen(s)) && (c[strlen(s)] == 0 || c[strlen(s)] == '='))
    if (d) {
        if (IS("play")) deck_play(d);
        else if (IS("cue")) deck_cue_down(d);
        else if (IS("cueup")) deck_cue_up(d);
        else if (IS("sync")) deck_sync_toggle(d);
        else if (IS("loop")) deck_loop_toggle(d);
        else if (IS("hot")) deck_hot(d,(int)v);
        else if (IS("mem")) deck_perform(d,ACT_MEM_SAVE,1);
        else if (IS("prev")) deck_perform(d,ACT_MEM_PREV,1);
        else if (IS("shift")) {
            int steps=(int)fmax(-12,fmin(12,v));
            deck_perform(d,ACT_SHIFT_RESET,1);
            for (int i=0;i<abs(steps);i++) deck_perform(d,steps>0?ACT_SHIFT_UP:ACT_SHIFT_DOWN,1);
        }
        else if (IS("rev")) deck_perform(d,ACT_REV_TOGGLE,1);
        else if (IS("sliprev")) deck_perform(d,ACT_SLIP_REV,v!=0);
        else if (IS("slip")) deck_perform(d,ACT_SLIP,1);
        else if (IS("roll")) deck_perform(d,ACT_ROLL,1);
        else if (IS("rollup")) deck_perform(d,ACT_ROLL,0);
        else if (IS("in")) deck_perform(d,ACT_LOOP_IN,1);
        else if (IS("out")) deck_perform(d,ACT_LOOP_OUT,1);
        else if (IS("keylock")) deck_keylock_toggle(d);
        else if (IS("hroll")) od2_log("hyper: roll 1/%d %s", (int)v, hyper_roll(d->id, (int)v, 2) ? "queued" : "refused");   /* HYPER_V1 */
        else if (IS("hjump")) od2_log("hyper: loopjump %+g %s", v, hyper_loopjump(d->id, v, 2) ? "queued" : "refused");
        else if (IS("hhook")) od2_log("hyper: hook %gs %s", v, hyper_hook(d->id, v, 2, 2) ? "queued" : "refused");
        else if (IS("hfast")) od2_log("hyper: fastjump %s", hyper_fastjump(d->id, (int)(v ? v : 2), 7) ? "queued" : "refused");
        else if (IS("tempo")) deck_tempo_nudge(d, v - d->tempo);
        else if (IS("jog")) d->jog = (float)v;
        else if (IS("filter")) { d->filter = (float)v; d->fx_amt[0] = v > 0 ? (float)v : 0; d->fx_amt[1] = v < 0 ? (float)-v : 0; }
        else if (IS("vol")) d->volume = (float)v;
        else if (IS("seek")) deck_seek_seconds(d, v);
        else if (IS("hotv1")) deck_hot_press(d, (int)v);                  /* HOTCUE_V1 test */
        else if (IS("hot1set")) deck_hot_set(d, 1, v);
        else if (IS("hot2set")) deck_hot_set(d, 2, v);
        else if (IS("hotclear")) deck_hot_clear_all(d);
        else if (IS("loopbar")) deck_loop_bar(d, (float)v);
        else if (IS("hotlog")) od2_log("hot %c: %.3f %.3f %.3f %.3f pos %.3f loop %d %.3f-%.3f", 'A' + d->id,
                                       deck_hot_seconds(d, 1), deck_hot_seconds(d, 2), deck_hot_seconds(d, 3), deck_hot_seconds(d, 4),
                                       d->track ? d->pos / d->track->rate : 0, d->loop_on,
                                       d->track ? d->loop_start / d->track->rate : 0, d->track ? d->loop_end / d->track->rate : 0);
        else if (IS("jump")) deck_beat_jump(d, (int)v);
        else if (IS("loopx")) deck_loop_scale(d, (float)v);
        else if (IS("eqhi")) d->eq[0] = (float)v;
        else if (IS("eqmid")) d->eq[1] = (float)v;
        else if (IS("eqlow")) d->eq[2] = (float)v;
        else if (IS("killhi")) d->eq_kill[0] = (int)v;
        else if (IS("killmid")) d->eq_kill[1] = (int)v;
        else if (IS("killlow")) d->eq_kill[2] = (int)v;
        else if (IS("gain")) deck_trim(d, (float)v);
        else if (IS("mute")) { int q = (int)v; if (q >= 0 && q < NSTEMS) d->stem_mute[q] = !d->stem_mute[q]; }
        else if (IS("stemvol")) { int q = (int)v; if (q >= 0 && q < NSTEMS) d->stem_vol[q] = (float)(v - q); }   /* "2.5" = stem 2 at 0.5 */
    } else if (IS("xfade")) g_eng.xfade = (float)v;
    else if (IS("click")) { int x=(int)v/10000, y=(int)v%10000; player_click(x,y,1); player_click(x,y,0); }
    else if (IS("tags") && g_eng.deck[0].track) {
        const Track *t=g_eng.deck[0].track;
        od2_log("Deck tags %s / %s / %s",t->title,t->artist,t->key);
    }
    else if (IS("bankstate")) {
        Deck *a=g_eng.deck;
        od2_log("mask=%u memory=%d bpm=%.2f grid=%.3f loop=%d slip=%d pos=%.3f",a->cues.mask,a->cues.count,
            deck_bpm(a),a->track?a->track->first_beat:0,a->loop_on,!!a->slipping,deck_seconds(a));
    }
    else if (IS("browser")) g_ui.browser = (int)v;
    else if (IS("skq")) { snprintf(g_sk.q, sizeof g_sk.q, "%s", eq ? eq + 1 : ""); g_sk.open = 1; g_ui.browser = 1; g_br_allow = 1; sk_send_query(); }
    else if (IS("skwait")) {                       /* wait up to v s for the bridge */
        for (int i = 0; i < (int)(v * 4); i++) { SDL_Delay(250); g_sk.force = 1; sk_read(); if (g_sk.got && strncmp(g_sk.status, "Search", 6)) break; }
        od2_log("sk: %d shown, %d here, %d on soulseek | %s", g_sk.n, g_sk.nl, g_sk.nc, g_sk.status);
        for (int i = 0; i < g_sk.n && i < 8; i++) od2_log("sk %d: %c state %d %s | %s", i, g_sk.e[i].kind, g_sk.e[i].state, g_sk.e[i].name, g_sk.e[i].user);
    }
    else if (IS("sksel")) g_sk.sel = (int)v;
    else if (IS("skact")) { sk_act((int)v); od2_log("sk: act %d on %s -> state %d", (int)v, g_sk.n ? g_sk.e[g_sk.sel].name : "-", g_sk.n ? g_sk.e[g_sk.sel].state : -1); }
    else if (IS("skfilter")) sk_filter((int)v);
    else if (IS("rsearch")) remote_search();   /* SK_REMOTE_SEARCH_V5 test */
    else if (IS("rhot")) { remote_hot_one(0); remote_hot_one(1); }   /* HOTCUE_V1 test */
    else if (IS("rfx")) remote_fx();                                   /* FXHOST_V1 test */
    else if (IS("fzlog")) od2_log("fx: freeze %d %d %d beats %d %d %d clap [%s] [%s] [%s]",
        fxhost_freeze_state(FXS_A), fxhost_freeze_state(FXS_B), fxhost_freeze_state(FXS_M),
        fxhost_freeze_beats(FXS_A), fxhost_freeze_beats(FXS_B), fxhost_freeze_beats(FXS_M),
        fxhost_clap_name(FXS_A), fxhost_clap_name(FXS_B), fxhost_clap_name(FXS_M));
    else if (IS("skkb")) { g_sk.kb = v >= 0; g_sk.kr = (int)v / 10; g_sk.kc = (int)v % 10; }   /* SK_OSK_V4 test: open on key r*10+c */
    else if (IS("skpad")) { press((int)v); release((int)v); }
    else if (IS("padd")) press((int)v);                                /* SETS_V1 / SELMODE_V1 tests */
    else if (IS("padu")) release((int)v);
    else if (IS("rset")) remote_set();
    else if (IS("setslog")) {
        od2_log("sets: n %d active %d [%s] open %d sel %d tsel %d col %d ren %d [%s] mode %s automix %d",
                sets_count(), sets_active(), sets_name(sets_active()), g_ui.sets_open, g_ui.sets_sel, g_ui.sets_tsel,
                g_ui.sets_col, g_ui.sets_ren, g_ui.sets_rbuf, mapping_mode_name(g_ui.sel_mode), g_set.automix);
        for (int i = 0; i < sets_count(); i++) for (int j = 0; j < sets_tracks(i); j++) od2_log("sets:   %s #%d %s", sets_name(i), j + 1, sets_title(i, j));
        for (int k = 0; k < 2; k++) od2_log("sets: deck %c %s playing %d loop %d hot1 %.2f eq %.2f/%.2f/%.2f kill %d%d%d", 'A' + k,
                g_eng.deck[k].track ? g_eng.deck[k].track->title : "-", g_eng.deck[k].playing, g_eng.deck[k].loop_on,
                deck_hot_seconds(&g_eng.deck[k], 1), g_eng.deck[k].eq[0], g_eng.deck[k].eq[1], g_eng.deck[k].eq[2],
                g_eng.deck[k].eq_kill[0], g_eng.deck[k].eq_kill[1], g_eng.deck[k].eq_kill[2]);
    }
    else if (IS("sklogin")) { if (v) sk_login_open(); else sk_login_close(); }        /* SK_LOGIN_V1 tests */
    else if (IS("sklf")) g_sk.lf = (int)v;
    else if (IS("sksleep")) { SDL_Delay((Uint32)(v * 1000)); g_sk.force = 1; sk_read(); }
    else if (IS("skacct")) {                      /* wait up to v s (real time) for a settled account state */
        for (int i = 0; i < (int)(v * 4); i++) { SDL_Delay(250); g_sk.force = 1; sk_read();
            if (g_sk.astate[0] && strcmp(g_sk.astate, "starting") && strcmp(g_sk.astate, "connecting")) break; }
    }
    else if (IS("sktype")) sk_kb_add(eq ? eq + 1 : "");
    else if (IS("skclick")) sk_click((int)v / 10000, (int)v % 10000);
    else if (IS("sklog")) od2_log("sk login: open %d focus %d kb %d user \"%s\" typed password chars %d | account %s \"%s\" %s",
        g_sk.login, g_sk.lf, g_sk.kb, g_sk.luser, (int)strlen(g_sk.lpass), g_sk.astate, g_sk.auser, g_sk.amsg);
    else if (IS("select")) g_ui.select_held = (int)v;
    else if (IS("start")) g_ui.start_held = (int)v;
    else if (IS("zoom")) g_ui.zoom = (float)v;
    else if (IS("sel")) g_ui.sel = (int)v;
    else if (IS("settings")) { if (!v && g_ui.settings) settings_close(); else g_ui.settings = (int)v; }
    else if (IS("waitlib")) { for (int i = 0; i < 1500 && !atomic_load(&g_lib.done); i++) SDL_Delay(20); }
    else if (IS("bpmrange")) { folder_range_set(g_lib.root, (int)v); g_ui.reanalyse = 1; }
    else if (IS("sort")) browser_sort((int)v);
    else if (IS("played")) { for (int i = 0, c = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && c++ == (int)v) library_mark_played(g_lib.e[i].path); }
    else if (IS("setsel")) g_ui.set_sel = (int)v;
    else if (IS("xcurve")) { g_set.xcurve = (int)v; g_eng.xcurve = (int)v; }
    else if (IS("pq")) { g_set.play_quant = (int)v; g_eng.play_quant = (int)v; }
    else if (IS("automix")) g_set.automix = (int)v & 3;
    else if (IS("formula") && eq) od2_log("groove: formula %s -> %d tracks", eq + 1, groove_formula(eq + 1));   /* GROOVE_V1 */
    else if (IS("fl") && eq) od2_log("groove: L formula %s -> %d", eq + 1, groove_formula_g(0, eq + 1));   /* GROOVE_V2 */
    else if (IS("fr") && eq) od2_log("groove: R formula %s -> %d", eq + 1, groove_formula_g(1, eq + 1));
    else if (IS("gautol")) groove_auto_g(0, (int)v);
    else if (IS("gautor")) groove_auto_g(1, (int)v);
    else if (IS("gauto")) groove_auto((int)v, 0);
    else if (IS("hauto")) hyper_auto((int)v);
    else if (IS("gstop")) groove_stop();
    else if (IS("kit") && eq) od2_log("kits: load %s -> %d", eq + 1, *(eq + 1) == '-' ? kits_load(-1) : kits_load_name(eq + 1));   /* BEATKITS_V1 test */
    else if (IS("gpat") && eq) { int pt = 0, pc = 0; char ps[32] = ""; if (sscanf(eq + 1, "%d/%d/%31s", &pt, &pc, ps) == 3) for (int i = 0; ps[i] && i < 16; i++) groove_step_set(2, pt, pc, 0, i, ps[i] == 'X' ? 127 : ps[i] == 'x' ? 80 : 0); }
    else if (IS("gp") && eq) { char id[24]; float gv = 0; if (sscanf(eq + 1, "%23[^:]:%f", id, &gv) == 2) groove_param_set(id, gv); }   /* DECK34_V1 test */
    else if (IS("synth") && eq) { int sg = 0, st = 0, si = 0; sscanf(eq + 1, "%d/%d/%d", &sg, &st, &si); groove_snd_load(sg, st, si); }   /* SYNTH_V1 tests: deck/track/preset */
    else if (IS("bars") && eq) { int sg = 0, st = 0, sc = 0, sb = 1; sscanf(eq + 1, "%d/%d/%d/%d", &sg, &st, &sc, &sb); groove_bars_set(sg, st, sc, sb); }
    else if (IS("scale") && eq) { int sg = 0, sk = 0, ss = 0; sscanf(eq + 1, "%d/%d/%d", &sg, &sk, &ss); groove_key_set(sg, sk); groove_scale_set(sg, ss); }
    else if (IS("note") && eq) { int sg = 0, st = 0, sc = 0, sd = 0, sp = 0; sscanf(eq + 1, "%d/%d/%d/%d/%d", &sg, &st, &sc, &sd, &sp); groove_note_toggle(sg, st, sc, sd, sp); }
    else if (IS("pdown")) press((int)v);              /* PADMAP_V1 test: button down / up by index */
    else if (IS("pup")) release((int)v);
    else if (IS("mtab")) { g_mono.on = 1; mono_tab_set((int)v); }   /* DJTAB_V1 */
    else if (IS("nanocc") && eq) { int c = 0, v = 0; sscanf(eq + 1, "%d/%d", &c, &v); mono_nano_cc(c, v);   /* NANO_V1 test */
        od2_log("nano test cc %d val %d -> volL %.3f volR %.3f xf %.3f mac0 %.3f", c, v, g_eng.deck[0].volume, g_eng.deck[1].volume, g_eng.xfade, sampler_macro_get(0)); }
    else if (IS("mmap")) mono_midimap_toggle();   /* MIDIMAP_V1 tests */
    else if (IS("mmcc") && eq) { int c = 0, v = 0; sscanf(eq + 1, "%d/%d", &c, &v); mono_midimap_cc(c, v, "Test Controller"); od2_log("mmcc %d %d -> wet1 %.3f", c, v, mono_st_wet(1)); }
    else if (IS("undo")) { mono_undo(); od2_log("undo -> wet1 %.3f", mono_st_wet(1)); }
    else if (IS("wheel") && eq) { int tx = 0, ty = 0, w = 0; sscanf(eq + 1, "%d/%d/%d", &tx, &ty, &w); mono_dj_wheel(tx, ty, w); }   /* WHEEL_V1 test */
    else if (IS("mtouch") && eq) { int tx = 0, ty = 0, w = 0; sscanf(eq + 1, "%d/%d/%d", &tx, &ty, &w); mono_touch(tx, ty, w); }
    else if (IS("amtoggle")) automix_toggle();                             /* the AUTOMIX button */                    /* automix.c test */
    else if (IS("amlog")) od2_log("automix: %s | A %s %.2fs vol %.2f low %.2f sync %d | B %s %.2fs vol %.2f low %.2f sync %d | xfade %.2f",
        automix_state(), g_eng.deck[0].playing ? "PLAY" : "    ", deck_seconds(&g_eng.deck[0]), g_eng.deck[0].volume, g_eng.deck[0].eq[2], g_eng.deck[0].sync,
        g_eng.deck[1].playing ? "PLAY" : "    ", deck_seconds(&g_eng.deck[1]), g_eng.deck[1].volume, g_eng.deck[1].eq[2], g_eng.deck[1].sync, g_eng.xfade);
    else if (IS("outmode")) { g_set.out_mode = (int)v; audio_apply_routing(); }
    else if (IS("pflA")) g_eng.pfl[0] = (int)v;
    else if (IS("pflB")) g_eng.pfl[1] = (int)v;
    else if (IS("kbhints")) g_ui.kb_hints = (int)v;
    else if (IS("stickAx") || IS("stickAy") || IS("stickBx") || IS("stickBy")) {
        g_fake_on = 1; g_fake_axis[(c[5] == 'B') * 2 + (c[6] == 'y')] = (float)v;
    }
    else if (IS("map")) {                              /* map=LAYER*100+BUTTON*... test helper: see docs */
        int layer = (int)v / 10000, b = ((int)v / 100) % 100, a = (int)v % 100;
        if (layer >= 0 && layer < 2 && b >= 0 && b < B_COUNT && a >= 0 && a < NACT) g_pad_map[layer][b] = a;
    }
    else if (IS("hpauto")) { g_set.hp_auto = (int)v; g_eng.hp_auto = (int)v; }
    else if (IS("cuemix")) { g_set.cue_mix = (int)v; g_eng.cue_mix = v / 100.f; }
    else if (IS("cuelvl")) { g_set.cue_level = (int)v; g_eng.cue_level = v / 100.f; }
    else if (IS("mono")) { g_set.master_mono = (int)v; g_eng.master_mono = (int)v; }
    else if (IS("subsel")) g_ui.sub_sel = (int)v;
    else if (IS("sub")) { g_ui.sub = (int)v; g_ui.sub_sel = 0; }
    else if (!strncmp(c, "midi=", 5)) {               /* midi=90 24 64: raw bytes in hex */
        uint8_t mb[64]; int mn = 0; const char *p = c + 5;
        while (*p && mn < 64) { char *e2; long x = strtol(p, &e2, 16); if (e2 == p) break; mb[mn++] = (uint8_t)x; p = e2; while (*p == ' ' || *p == '_') p++; }
        mapping_midi_inject(mb, mn);
    }
    else if (IS("autogain")) { g_set.ag_on = (int)v; g_eng.ag_on = (int)v; }
    else if (IS("mautogain")) { g_set.mg_on = (int)v; g_eng.mg_on = (int)v; }
    else if (IS("mgain")) master_manual((float)v);
    else if (IS("master")) od2_log("master: short-term %.2f LUFS (before gain), auto %+.2f dB, manual %+.2f dB", g_eng.mg_lufs, g_eng.mg_auto, g_eng.master_db);
    else if (IS("gains")) od2_log("gains: A auto %+.2f total %+.2f (lufs %.2f loud %.2f ok %d) | B auto %+.2f total %+.2f (lufs %.2f loud %.2f ok %d)",
        g_eng.deck[0].ag_ui, g_eng.deck[0].gain_ui, g_eng.deck[0].track ? g_eng.deck[0].track->lufs : 0, g_eng.deck[0].track ? g_eng.deck[0].track->lufs_loud : 0, g_eng.deck[0].track ? atomic_load(&g_eng.deck[0].track->loud_ok) : 0,
        g_eng.deck[1].ag_ui, g_eng.deck[1].gain_ui, g_eng.deck[1].track ? g_eng.deck[1].track->lufs : 0, g_eng.deck[1].track ? g_eng.deck[1].track->lufs_loud : 0, g_eng.deck[1].track ? atomic_load(&g_eng.deck[1].track->loud_ok) : 0);
    else if (IS("controlstate")) od2_log("controls: jog %.2f midi %.2f tempo %.3f level %.2f mixer %d",
        g_eng.deck[0].jog,mapping_jog(0),g_eng.deck[0].tempo,g_eng.deck[0].volume,g_ui.mixer_open);
    else if (IS("vols")) od2_log("vols: A %.3f B %.3f xfade %.3f midi_fx %.2f %.2f", g_eng.deck[0].volume, g_eng.deck[1].volume, g_eng.xfade, g_midi_fx[0], g_midi_fx[1]);
    else if (IS("fxstate")) od2_log("fxstate: A up %.2f dn %.2f lock %d/%d | B up %.2f dn %.2f lock %d/%d",
        g_eng.deck[0].fx_amt[0], g_eng.deck[0].fx_amt[1], g_ui.fx_lock[0][0], g_ui.fx_lock[0][1],
        g_eng.deck[1].fx_amt[0], g_eng.deck[1].fx_amt[1], g_ui.fx_lock[1][0], g_ui.fx_lock[1][1]);
    else if (IS("state")) od2_log("state: A play %d keylock %d hpf %d sync %d loop %d | B play %d keylock %d sync %d | xfade %.2f zoom %g quant %d | browser %d pfl %d",
                                  g_eng.deck[0].playing, g_eng.deck[0].keylock, g_eng.deck[0].hpf_lock, g_eng.deck[0].sync, g_eng.deck[0].loop_on,
                                  g_eng.deck[1].playing, g_eng.deck[1].keylock, g_eng.deck[1].sync, g_eng.xfade, g_ui.zoom, g_eng.quantize, g_ui.browser, g_eng.pfl[0]);
    else if (IS("range")) { g_set.range_pct = (int)v; for (int k = 0; k < 2; k++) g_eng.deck[k].range = v / 100.0; }
    else if (IS("skin")) { ui_legacy_skin((int)v, &g_set.skin, &g_set.palette); ui_apply_look(); }   /* 1.1 numbers */
    else if (IS("monolith")) g_mono.on = (int)v;   /* MONOLITH_V1 */
    else if (IS("vr")) { if (!g_shot_s) screenshot("/dev/null"); if (!mono_vr_on() == !!(int)v) mono_vr_toggle(g_shot_r); }   /* CARDBOARD_V1 tests */
    else if (IS("vrstate")) mono_vr_log();
    else if (IS("vrlook") && eq) { float a = 0, b = 0; sscanf(eq + 1, "%f/%f", &a, &b); mono_vr_look(a, b); }
    else if (IS("gaze") && eq) { int x = 0, y = 0; float s = 0; sscanf(eq + 1, "%d/%d/%f", &x, &y, &s); mono_vr_gaze_at(x, y, s); }   /* GAZE_V1 tests */
    else if (IS("room") && eq) {                          /* ROOM_V1 tests: room=host/1234, room=join/ip/port/1234, room=look, room=leave */
        char ip[64], pw[16]; int port;
        if (sscanf(eq + 1, "host/%15s", pw) == 1) room_host(pw);
        else if (sscanf(eq + 1, "join/%63[^/]/%d/%15s", ip, &port, pw) == 3) room_join_ip(ip, port, pw);
        else if (!strcmp(eq + 1, "look")) room_look(1);
        else if (!strcmp(eq + 1, "leave")) room_leave();
        else if (!strcmp(eq + 1, "dump")) room_dump();
        else if (!strcmp(eq + 1, "sound")) room_sound_set(!room_sound());
        else if (!strcmp(eq + 1, "state")) { char b[256]; room_state(b, sizeof b); od2_log("room: %s", b); }
        else if (sscanf(eq + 1, "load/%d/%d", &port, (int *)ip) == 2) { snprintf(pw, sizeof pw, "room:%d", *(int *)ip); mono_load_path(port, pw); }
    }
    else if (IS("feedtap")) mono_feed_touch((int)v);
    else if (IS("feed")) { if (mono_feed_on() != (int)v) mono_feed_toggle(); }   /* FEED_V1 tests */
    else if (IS("vrtap") && eq) { int x = 0, y = 0; sscanf(eq + 1, "%d/%d", &x, &y); int u = mono_vr_touch(&x, &y, 0); od2_log("vrtap: used %d, app %d,%d", u, x, y); if (!u) { mono_touch(x, y, 0); mono_vr_touch(&x, &y, 2); mono_touch(x, y, 2); } }
    else if (IS("mpick")) mono_pick((int)v);
    else if (IS("mhelp")) mono_help_toggle();
    else if (IS("stackbench")) mono_stack_bench((int)v);
    else if (IS("gpmode")) mono_gamepad_toggle();
    else if (IS("mpaste")) { char pm[160]; mono_paste(pm, sizeof pm); od2_log("mpaste: %s", pm); fprintf(stderr, "mpaste: %s\n", pm); fflush(stderr); }
    else if (IS("mlayer")) mono_layer_tap((int)v);                        /* LAYERS_V1 test */
    else if (IS("mwet")) mono_layer_set_wet((float)v);                              /* PICK_V1 test */
    else if (IS("mtouch")) { int i = (int)v; if (i >= 0 && i < MO_N) { g_mono.ovr[i] = (float)(v - i) * 10; g_mono.held[i] = 1; g_mono.drag = i; } }   /* TOUCH_V1 test: i + value/10 */
    else if (IS("look")) { g_set.skin = (int)v; ui_apply_look(); }
    else if (IS("pal")) { g_set.palette = (int)v; ui_apply_look(); }
    else if (IS("wave")) { g_set.wave = (int)v; ui_apply_look(); }
    else if (IS("bg")) g_set.backdrop = (int)v;                    /* FRUTIGER AERO background, BACKDROP_* */
    else if (IS("fxAu")) g_eng.fx_type[0][0] = g_set.fx[0][0] = (int)v;
    else if (IS("fxAd")) g_eng.fx_type[0][1] = g_set.fx[0][1] = (int)v;
    else if (IS("fxBu")) g_eng.fx_type[1][0] = g_set.fx[1][0] = (int)v;
    else if (IS("fxBd")) g_eng.fx_type[1][1] = g_set.fx[1][1] = (int)v;
    else if (IS("hpfA")) deck_hpf_toggle(&g_eng.deck[0]);
    else if (IS("hpfB")) deck_hpf_toggle(&g_eng.deck[1]);
    else if (IS("bench")) {
        /* draw N frames as fast as possible; report ms per frame. Needs a
         * shot= earlier in the script (it creates the offscreen renderer). */
        if (!g_shot_r) { od2_log("bench: put a shot= before bench= (no renderer yet)"); return; }
        int nf = (int)v; double t0 = now_seconds();
        static float bb[1470 * 2];
#ifdef OD2_DRAWCOUNT
        memset(&g_drawcount, 0, sizeof g_drawcount);
#endif
        for (int i = 0; i < nf; i++) { engine_render(bb, 1470); ui_draw(g_shot_r); SDL_RenderPresent(g_shot_r); }
        od2_log("bench: %d frames, %.3f ms/frame", nf, (now_seconds() - t0) * 1000 / nf);
#ifdef OD2_DRAWCOUNT
        double scr = (double)SCREEN_W * SCREEN_H * nf;
        od2_log("drawcount: per frame %.0f calls (%.0f fills, %.0f blended fills, %.0f textures, %.0f geometry) -- "
                "%.2f screens of pixels (fills %.2f, blended %.2f, textures %.2f, geometry %.2f)",
                g_drawcount.calls / (double)nf, g_drawcount.fills / (double)nf, g_drawcount.blends / (double)nf, g_drawcount.copies / (double)nf, g_drawcount.geoms / (double)nf,
                (g_drawcount.px_fill + g_drawcount.px_blend + g_drawcount.px_copy + g_drawcount.px_geom) / scr, g_drawcount.px_fill / scr, g_drawcount.px_blend / scr, g_drawcount.px_copy / scr, g_drawcount.px_geom / scr);
#endif
    }
    else if (IS("resize") && eq && g_shot_r) {
        /* Reuse the output surface for smaller logical windows. */
        int w,h;
        if (sscanf(eq+1,"%dx%d",&w,&h)==2 && w>=640 && h>=600 &&
            w<=g_shot_s->w && h<=g_shot_s->h)
            desktop_resize(NULL,g_shot_r,w,h);
    }
    else if (IS("shot")) screenshot(eq + 1);
    else if (IS("shotB")) {
        static SDL_Renderer *r2;
        static SDL_Surface *s2;
        SDL_Renderer *r1=g_shot_r; SDL_Surface *s1=g_shot_s;
        g_shot_r=r2; g_shot_s=s2; ui_screen(1);
        screenshot(eq+1);
        r2=g_shot_r; s2=g_shot_s;
        g_shot_r=r1; g_shot_s=s1; ui_screen(0);
    }
    else if (IS("editor")) { int ti = -1; for (int i = 0, c = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && c++ == (int)v) { ti = i; break; }
        if (ti >= 0) { editor_open(g_lib.e[ti].path, g_cache); for (int i = 0; i < 400 && atomic_load(&g_ed.t->decode_state) == 0; i++) SDL_Delay(20); editor_poll(); } }
    else if (IS("edclose")) editor_close();
    else if (IS("edshift")) editor_shift_ms(v);
    else if (IS("edbpm")) editor_bpm_set(v);
    else if (IS("edbeat")) editor_seek_beats((int)v);
    else if (IS("edlog")) { if (g_ed.t) od2_log("edlog: bpm %.4f first_beat %.4f pos %.4f", g_ed.t->bpm, g_ed.t->first_beat, editor_pos()); }
    else if (IS("edseek")) editor_seek(v);
    else if (IS("edzoom")) g_ed.zoom = (float)v;
    else if (!strncmp(c, "press=", 6) || !strncmp(c, "release=", 8)) {
        const char *nm = strchr(c, '=') + 1;
        for (int i = 0; i < B_COUNT; i++) if (!strcmp(BNAME[i], nm)) { if (c[0] == 'p') press(i); else release(i); }
    }
    const char *m = deck_message(); if (m) { od2_log("msg: %s", m); ui_toast("%s", m); }
}

/* per-folder data (BPM ranges, played marks); a 1.0 global BPM range becomes the music folder's */
static void library_setup(void) {
    library_data_dir(g_data);
    playlist_init(g_data);
    if (g_set.bpm_range && !folder_range(g_music, NULL, 0)) folder_range_set(g_music, g_set.bpm_range);
    g_set.bpm_range = 0;
}

/* the manual deck GAIN, remembered per track: written 1 s after the last change */
static void gain_persist(void) {
    static const Track *t0[2]; static float saved[2], last[2]; static double changed_at[2];
    if (g_eng.ag_trim_mode != TRIM_PER_TRACK || room_guest()) return;
    double now = now_seconds();
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (d->track != t0[k]) { t0[k] = d->track; saved[k] = last[k] = d->trim_db; continue; }
        if (!d->track) continue;
        if (d->trim_db != last[k]) { last[k] = d->trim_db; changed_at[k] = now; }
        if (last[k] != saved[k] && now - changed_at[k] > 1.0) { gain_override_save(g_cache, d->track->path, last[k]); saved[k] = last[k]; }
    }
}

/* played this set: 30 s on the master (deck playing, fader and crossfader open) */
static void played_update(float dt) {
    static const Track *seen[2]; static float aired[2]; static int marked[2];
    if (room_guest()) return;
    float pa, pb; xfade_gains(g_eng.xcurve, g_eng.xfade, &pa, &pb);
    if (layout_single_deck()) { pa = 1; pb = 0; }
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (d->track != seen[k]) { seen[k] = d->track; aired[k] = 0; marked[k] = 0; }
        if (!d->track || marked[k] || !d->playing) continue;
        if (d->volume * d->volume * (k ? pb : pa) < 0.1f) continue;
        aired[k] += dt;
        if (aired[k] >= 30) { marked[k] = 1; library_mark_played(d->track->path); }
    }
}

static int run_test(void) {
    SDL_Init(0);
    { int w = 720, h = 720; env_res(&w, &h); screen_pick(w, h); }
    setup_paths(NULL);
    engine_open(envi("OD2_RATE", 44100), 512, 1);
    load_settings(); mono_init(g_data);   /* MONOLITH_V1 */
    { char *kb = SDL_GetBasePath(); const char *ke = getenv("OD2_KITS"); kits_init(ke && *ke ? ke : kb, g_data); if (kb) SDL_free(kb); }   /* BEATKITS_V1 */
    groove_inst_init(g_data);                       /* INSTSAVE_V1 */
    if (envi("OD2_TEST_DESKTOP", 0)) {
        int w = 1280, h = 800;
        env_res(&w, &h);
        g_desktop = g_ui.kb_hints = 1;
        screen_pick(w, h);
    }
    if (getenv("OD2_SKIN")) ui_legacy_skin(envi("OD2_SKIN", 0), &g_set.skin, &g_set.palette);   /* 1.1 numbers */
    if (getenv("OD2_LOOK")) g_set.skin = envi("OD2_LOOK", 0);
    if (getenv("OD2_PAL")) g_set.palette = envi("OD2_PAL", 0);
    if (getenv("OD2_WAVE")) g_set.wave = envi("OD2_WAVE", 0);
    if (getenv("OD2_BACKDROP")) g_set.backdrop = envi("OD2_BACKDROP", 0);
    ui_apply_look();
    mapping_load(g_data); monopad_load(g_data);   /* MONOPAD_V1 */
    if (envi("OD2_CONSOLE", 0) && !mono_gamepad_on()) mono_gamepad_toggle();   /* CONSOLE_V1: a handheld with buttons only starts in gamepad mode */
    sets_init(g_data);                              /* SETS_V1 */
    library_setup();
    library_open(g_music, g_cache, g_eng.rate);
    if (envi("OD2_WAIT_LIBRARY", 0)) while (!atomic_load(&g_lib.done)) SDL_Delay(50);
    const char *la = getenv("OD2_LOAD_A"), *lb = getenv("OD2_LOAD_B");
    if (la) { deck_load(&g_eng.deck[0], track_load(la, g_eng.rate, g_cache, 1)); g_pending_cue[0] = 1; }
    if (lb && g_set.single==1) guide_select(lb,strrchr(lb,'/')?strrchr(lb,'/')+1:lb);
    if (lb && g_set.single==2 && getenv("OD2_TEST_GUIDE")) {
        AnalysisResult r={0};
        if (!cache_load(g_cache,lb,&r) && r.wave_cols>0) {
            peer_guide.valid=1; peer_guide.detected_key=r.key; peer_guide.bpm=r.bpm; peer_guide.phase=(16-r.first_beat)*r.bpm/60;
            library_tags(lb,peer_guide.title,sizeof peer_guide.title,peer_guide.artist,sizeof peer_guide.artist,peer_guide.key,sizeof peer_guide.key);
            cover_load(&peer_guide.cover,lb);
            for (int k=0;k<GUIDE_BINS;k++) {
                int j=(int)((k/50.+8)*WAVE_CPS);
                for (int band=0;band<NBANDS && j<r.wave_cols;band++)
                    if (r.wave[j*NBANDS+band]>peer_guide.wave[k]) peer_guide.wave[k]=r.wave[j*NBANDS+band];
            }
            free(r.wave);
        }
    }
    if (lb && !layout_single_deck()) { deck_load(&g_eng.deck[1], track_load(lb, g_eng.rate, g_cache, 1)); g_pending_cue[1] = 1; }
    for (int i = 0; i < 2000; i++) {
        int busy = 0;
        for (int k = 0; k < 2; k++) if (g_eng.deck[k].track && atomic_load(&g_eng.deck[k].track->decode_state) == 0) busy = 1;
        if (!busy) break;
        SDL_Delay(20);
    }
    if (envi("OD2_WAIT_ANALYSIS", 0))                  /* screenshots of finished decks: wait for BPM / grid / waveform (2 min at most) */
        for (int i = 0; i < 6000; i++) {
            int busy = 0;
            for (int k = 0; k < 2; k++) { Track *t = g_eng.deck[k].track; if (t && atomic_load(&t->decode_state) >= 0 && !atomic_load(&t->analysed)) busy = 1; }
            if (!busy) break;
            SDL_Delay(20);
        }
    apply_pending_cues();

    char script[4096]; snprintf(script, sizeof script, "%s", envs("OD2_SCRIPT", ""));
    struct { double t; char c[256]; } cmds[128]; int nc = 0;
    for (char *tok = strtok(script, ","); tok && nc < 128; tok = strtok(NULL, ",")) {
        char *col = strchr(tok, ':'); if (!col) continue;
        *col = 0; cmds[nc].t = atof(tok); snprintf(cmds[nc].c, sizeof cmds[nc].c, "%s", col + 1); nc++;
    }
    double dur = envf("OD2_SECONDS", 10);
    FILE *wav = getenv("OD2_WAV") ? fopen(getenv("OD2_WAV"), "wb") : NULL;
    if (wav) { char h[44] = {0}; fwrite(h, 1, 44, wav); }
    int arr_ch = envi("OD2_ARR_CH", 2);
    FILE *arr = getenv("OD2_WAV_ARR") ? fopen(getenv("OD2_WAV_ARR"), "wb") : NULL;
    if (arr) { char h[44] = {0}; fwrite(h, 1, 44, arr); }
    float buf[512 * 2]; int16_t s16[512 * 2];
    double t = 0, next_log = 0; int ci = 0; long frames_out = 0; int silent_blocks = 0, playing_blocks = 0;
    while (t < dur) {
        while (ci < nc && cmds[ci].t <= t) run_cmd(cmds[ci++].c);
        if (!remote_library_client()) editor_poll();
        automix_tick(g_cache);
        groove_tick();                                  /* GROOVE_V1 */
        mapping_midi_poll();
        static int was_playing[2];
        engine_render(buf, 512);
        for (int k = 0; k < 2; k++) {              /* phase at the moment a deck starts */
            Deck *d = &g_eng.deck[k], *o = &g_eng.deck[!k];
            if (d->playing && !was_playing[k] && o->playing && deck_bpm(d) > 0 && deck_bpm(o) > 0) {
                double e = deck_beat_phase(o) - deck_beat_phase(d); e -= floor(e + 0.5);
                od2_log("start: deck %c starts %+.1f ms off deck %c's beat", 'A' + k, e * 60000 / deck_bpm(o), 'A' + !k);
            }
            was_playing[k] = d->playing;
        }
        float pk = 0;
        for (int i = 0; i < 1024; i++) { float v = buf[i]; if (fabsf(v) > pk) pk = fabsf(v); s16[i] = (int16_t)lrintf(v * 32767); }
        if (g_eng.deck[0].playing || g_eng.deck[1].playing) { playing_blocks++; if (pk < 1e-4f) silent_blocks++; }
        if (wav) fwrite(s16, 2, 1024, wav);
        if (arr) {                                    /* the device-arranged output, OD2_WAV_ARR channels */
            static float ab[512 * 8]; static int16_t a16[512 * 8];
            engine_arrange(ab, buf, engine_cue_buffer(), 512, arr_ch);
            for (int i = 0; i < 512 * arr_ch; i++) a16[i] = (int16_t)lrintf(fmaxf(-1.f, fminf(1.f, ab[i])) * 32767);
            fwrite(a16, 2, (size_t)512 * arr_ch, arr);
        }
        frames_out += 512;
        t += 512.0 / g_eng.rate;
        if (g_fake_on) continuous((float)(512.0 / g_eng.rate));   /* stick tests: run the stick handling */
        played_update((float)(512.0 / g_eng.rate));
        if (t >= next_log) {
            next_log += 1;
            Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
            double e = deck_beat_phase(B) - deck_beat_phase(A); e -= floor(e + 0.5);
            od2_log("t=%5.1f  A %6.2fs %6.2f BPM %s%s | B %6.2fs %6.2f BPM %s%s | B-A %+6.1f ms  pll %.4f",
                    t, deck_seconds(A), deck_bpm(A), A->playing ? "PLAY" : "    ", A->keylock ? " MT" : "",
                    deck_seconds(B), deck_bpm(B), B->playing ? "PLAY" : "    ", B->sync ? " SYNC" : "",
                    deck_bpm(A) > 0 ? e * 60000 / deck_bpm(A) : 0, B->pll);
        }
        for (int k = 0; k < 2; k++) { g_ui.vu[k] = fmaxf(g_eng.deck[k].vu, g_ui.vu[k] * 0.9f); g_eng.deck[k].vu = 0; }
    }
    while (ci < nc) run_cmd(cmds[ci++].c);
    od2_log("test: %d playing blocks, %d silent (dropouts)", playing_blocks, silent_blocks);
    if (wav) {
        uint32_t data = frames_out * 4, riff = 36 + data, sr = g_eng.rate, br = sr * 4, fmtlen = 16;
        uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
        fseek(wav, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav);
        fwrite(&fmtlen, 4, 1, wav); fwrite(&pcm, 2, 1, wav); fwrite(&ch, 2, 1, wav); fwrite(&sr, 4, 1, wav);
        fwrite(&br, 4, 1, wav); fwrite(&ba, 2, 1, wav); fwrite(&bits, 2, 1, wav); fwrite("data", 1, 4, wav); fwrite(&data, 4, 1, wav);
        fclose(wav);
    }
    if (arr) {
        uint32_t data = frames_out * 2 * arr_ch, riff = 36 + data, sr = g_eng.rate, br = sr * 2 * arr_ch, fmtlen = 16;
        uint16_t pcm = 1, ch = (uint16_t)arr_ch, ba = (uint16_t)(2 * arr_ch), bits = 16;
        fseek(arr, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, arr); fwrite(&riff, 4, 1, arr); fwrite("WAVEfmt ", 1, 8, arr);
        fwrite(&fmtlen, 4, 1, arr); fwrite(&pcm, 2, 1, arr); fwrite(&ch, 2, 1, arr); fwrite(&sr, 4, 1, arr);
        fwrite(&br, 4, 1, arr); fwrite(&ba, 2, 1, arr); fwrite(&bits, 2, 1, arr); fwrite("data", 1, 4, arr); fwrite(&data, 4, 1, arr);
        fclose(arr);
    }
    library_close();
    guide_clear();
    engine_close();
    return 0;
}

/* CARDBOARD_V1: the button is there on Android; OD2_VR=1 / 0 forces it */
/* PADS_V1: a phone can list other "controllers" (a fingerprint reader) before the real one */
static void pad_let_go(void) { for (int b = 0; b < (int)(sizeof g_held / sizeof *g_held); b++) if (g_held[b]) release(b); }
static void pad_use(SDL_JoystickID id) {
    if (g_gc && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc)) == id) return;
    SDL_GameController *c = SDL_GameControllerFromInstanceID(id); if (!c) return;
    if (g_gc) pad_let_go();
    g_gc = c; od2_log("pad: now %s", SDL_GameControllerName(c));
}
int mono_pad_here(void) { return atomic_load(&g_ap_here) || g_gc != NULL || g_joy != NULL; }
/* OD2_LIVE_SCRIPT="2:room=host/1234,3:A.play": the test commands in the real app, by its clock (two of them can play together) */
static void live_script(double now) {
    static char *s; static double t0; static int on = -1;
    if (on < 0) { const char *e = getenv("OD2_LIVE_SCRIPT"); on = e && *e; if (on) { s = SDL_strdup(e); t0 = now; } }
    while (on && s && *s && now - t0 >= atof(s)) {
        char *c = strchr(s, ':'), *n = strchr(s, ','); if (n) *n = 0;
        if (c && (!n || c < n)) run_cmd(c + 1);
        s = n ? n + 1 : NULL;
    }
}
int mono_vr_button(void) {
    static int on = -1;
    if (on < 0) {
#ifdef __ANDROID__
        on = envi("OD2_VR", 1);
#else
        on = envi("OD2_VR", 0);
#endif
    }
    return on;
}

/* ---- device -------------------------------------------------------------- */

#ifdef __ANDROID__
#include "../platform/android/screen.inc"
#endif
static SDL_Window *secondary;
static SDL_Renderer *second_renderer;

/* CLEAN_V1: the clean output -- only the MONOLITH visual, no HUD, faders or
 * waveforms. On a second monitor it fills it (borderless); with one monitor
 * it is a 1280x720 window that OBS can capture. */
static SDL_Window *g_clean_win, *g_main_win;
static SDL_Renderer *g_clean_r;
static int g_clean_swap;      /* SWAP_V1: 1 = clean output on monitor 1, controls on monitor 2 (data/monolith_screens.txt) */
static void mono_screens_load(void) {
    char p[1100]; snprintf(p, sizeof p, "%s/monolith_screens.txt", g_data);
    FILE *f = fopen(p, "r"); if (f) { g_clean_swap = fgetc(f) == '1'; fclose(f); }
}
static void mono_screens_save(void) {
    char p[1100]; snprintf(p, sizeof p, "%s/monolith_screens.txt", g_data);
    FILE *f = fopen(p, "w"); if (f) { fputs(g_clean_swap ? "1\n" : "0\n", f); fclose(f); }
}
/* put a window on a display, filling it */
static void place_on_display(SDL_Window *w, int disp, int fullscreen) {
    SDL_Rect b; if (!w || SDL_GetDisplayBounds(disp, &b) != 0) return;
    Uint32 fl = SDL_GetWindowFlags(w);
    if (fl & SDL_WINDOW_FULLSCREEN) SDL_SetWindowFullscreen(w, 0);
    SDL_SetWindowPosition(w, b.x, b.y); SDL_SetWindowSize(w, b.w, b.h);
    if (fullscreen) SDL_SetWindowFullscreen(w, SDL_WINDOW_FULLSCREEN_DESKTOP);
}
static void mono_screens_apply(void) {
    if (!g_clean_win || SDL_GetNumVideoDisplays() < 2) return;
    int cd = g_clean_swap ? 0 : 1;
    place_on_display(g_clean_win, cd, 0);
    if (g_main_win && g_desktop) place_on_display(g_main_win, 1 - cd, (SDL_GetWindowFlags(g_main_win) & SDL_WINDOW_FULLSCREEN) != 0);
}
void mono_screens_swap(void) {
    g_clean_swap = !g_clean_swap; mono_screens_save(); mono_screens_apply();
    ui_toast(g_clean_swap ? "SWAP: CLEAN ON MONITOR 1, CONTROLS ON MONITOR 2" : "SWAP: CONTROLS ON MONITOR 1, CLEAN ON MONITOR 2");
}
int mono_clean_open(void) { return g_clean_win != NULL; }
/* FEED_V1: a console has one screen; a second window there takes turns with the first (flicker). The clean output is then
 * the visual alone on that screen, and any button or a tap returns. */
int mono_one_screen(void) { static int c = -1; if (c < 0) c = envi("OD2_CONSOLE", 0) != 0; return c && SDL_GetNumVideoDisplays() < 2; }
void mono_clean_toggle(void) {
    if (!g_clean_win && mono_one_screen()) { mono_feed_toggle(); return; }
    if (g_clean_win) {
        if (g_clean_r) { mono_forget(g_clean_r); SDL_DestroyRenderer(g_clean_r); }
        SDL_DestroyWindow(g_clean_win); g_clean_win = NULL; g_clean_r = NULL;
        ui_toast("CLEAN OUTPUT OFF"); return;
    }
    int n = SDL_GetNumVideoDisplays();
    SDL_Rect b = { 0, 0, 1280, 720 };
    Uint32 fl = SDL_WINDOW_SHOWN;
    if (n > 1 && SDL_GetDisplayBounds(g_clean_swap ? 0 : 1, &b) == 0) fl |= SDL_WINDOW_BORDERLESS;
    else { b.x = SDL_WINDOWPOS_CENTERED; b.y = SDL_WINDOWPOS_CENTERED; b.w = 1280; b.h = 720; fl |= SDL_WINDOW_RESIZABLE; }
    g_clean_win = SDL_CreateWindow("MONOLITH CLEAN", b.x, b.y, b.w, b.h, fl);
    if (!g_clean_win) { ui_toast("CLEAN OUTPUT: %s", SDL_GetError()); return; }
    g_clean_r = SDL_CreateRenderer(g_clean_win, -1, SDL_RENDERER_ACCELERATED);
    if (!g_clean_r) g_clean_r = SDL_CreateRenderer(g_clean_win, -1, SDL_RENDERER_SOFTWARE);
    od2_log("clean output: %s, %dx%d", n > 1 ? (g_clean_swap ? "monitor 1 (swapped)" : "monitor 2") : "window", b.w, b.h);
    if (n > 1 && g_clean_swap) mono_screens_apply();
    ui_toast(n > 1 ? "CLEAN OUTPUT ON A 2ND MONITOR   (F10 / TAP SWAP: swap screens)" : "CLEAN OUTPUT WINDOW (capture it in OBS)");
}
static void mono_clean_draw(void) {
    if (!g_clean_r) return;
    mono_tick(now_seconds());
    int w, h; SDL_GetRendererOutputSize(g_clean_r, &w, &h);
    SDL_SetRenderDrawColor(g_clean_r, 0, 0, 0, 255); SDL_RenderClear(g_clean_r);
    mono_draw(g_clean_r, 0, 0, w, h);
    SDL_RenderPresent(g_clean_r);
}

static void close_second(void) {
    if (second_renderer) {
        SDL_DestroyRenderer(second_renderer);
        second_renderer=NULL;
        ui_drop_second();
    }
#ifdef __ANDROID__
    if (frame_b) { presentation_show(0); SDL_FreeSurface(frame_b); frame_b=NULL; }
#endif
    if (secondary) { SDL_DestroyWindow(secondary); secondary=NULL; }
}

static void update_second(int pw,int ph) {
    if (!g_set.dual) { close_second(); return; }
    if (second_renderer) return;
#ifdef __ANDROID__
    if (!presentation_show(1)) { g_set.dual=0; ui_toast("No secondary display detected"); return; }
    frame_b=SDL_CreateRGBSurfaceWithFormat(0,SCREEN_W,SCREEN_H,32,SDL_PIXELFORMAT_RGBA32);
    if (frame_b) second_renderer=SDL_CreateSoftwareRenderer(frame_b);
#else
    int displays=SDL_GetNumVideoDisplays();
    if (!g_desktop && displays<2) {
        g_set.dual=0; ui_toast("No secondary display detected"); return;
    }
    int pos=SDL_WINDOWPOS_CENTERED_DISPLAY(displays>1?1:0);
    Uint32 flags=g_desktop ? SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI : SDL_WINDOW_FULLSCREEN_DESKTOP;
    secondary=SDL_CreateWindow("decks4all - Screen B",pos,pos,pw,ph,flags);
    if (secondary) second_renderer=SDL_CreateRenderer(secondary,-1,0);
#endif
    if (second_renderer) {
        SDL_RenderSetLogicalSize(second_renderer,SCREEN_W,SCREEN_H);
        ui_screen(1);
        int ok=ui_init(second_renderer)==0;
        ui_screen(0);
        if (ok) { od2_log("Screen B initialized, layout %d",g_set.dual); return; }
    }
    od2_log("Screen B: %s",SDL_GetError());
    close_second(); g_set.dual=0; ui_toast("Cannot open screen B");
}

#if defined(__linux__) && !defined(__ANDROID__)
#include "console_probe.inc"
#else
static void console_probe(void) {}
#endif
int main(int argc, char **argv) {
    if (getenv("OD2_TEST")) return run_test();
    /* command line (desktop): [--size WxH] [--fullscreen] [music folder] */
    const char *arg_music = NULL, *arg_size = NULL; int arg_full = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--size") && i + 1 < argc) arg_size = argv[++i];
        else if (!strcmp(argv[i], "--fullscreen")) arg_full = 1;
        else if (!strcmp(argv[i], "--window")) arg_full = 0;
        else if (!strncmp(argv[i], "-psn", 4)) continue;   /* macOS Finder adds this */
        else if (argv[i][0] != '-') arg_music = argv[i];
    }
    g_desktop = plat_desktop();
    if (g_desktop) {                               /* log next to the settings, not the terminal */
        char d[1024], p[1100];
        const char *e = getenv("OD2_DATA");
        if (e && *e) snprintf(d, sizeof d, "%s", e); else plat_data_dir(d, sizeof d);
        plat_mkdir(d); snprintf(p, sizeof p, "%s/log.txt", d);
        if (!getenv("OD2_LOG_STDERR")) freopen(p, "w", stderr);
        setvbuf(stderr, NULL, _IOLBF, 0);
    }
    od2_log("decks4all %s (%s)", OD2_VERSION, g_desktop ? "desktop" : "handheld");
    g_start = now_seconds();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");   /* PADS_V1: on a phone the tilt was read as the sticks of a pad */
    SDL_SetHint(SDL_HINT_VIDEO_DOUBLE_BUFFER, "1");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");   /* CARDBOARD_V1: Back is a key for us */
    /* Pad: on ROCKNIX the launcher passes the firmware's own button map
     * (OD2_BTN_*), read natively. Everywhere else (Knulli, muOS, ArkOS,
     * AmberELEC, CrossMix, ... and desktops) the pad is opened as an SDL game
     * controller with PortMaster's mapping for the device
     * (SDL_GAMECONTROLLERCONFIG), which names buttons by POSITION -- so the
     * layout is right on the first try on any handheld PortMaster knows.
     * OD2_PAD=native / gc in pad.conf forces one or the other. */
    g_pad_native = pad_native();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS
                 | (g_pad_native ? 0 : SDL_INIT_GAMECONTROLLER)) != 0) {
        od2_log("SDL_Init: %s", SDL_GetError());
        od2_log("SDL video drivers:"); for (int i = 0; i < SDL_GetNumVideoDrivers(); i++) od2_log("  %s", SDL_GetVideoDriver(i));
        if (envi("OD2_CONSOLE", 0)) { console_probe(); return 3; }   /* CONSOLE_V1: 3 = no screen, the launcher tries another way */
        return 1;
    }
    setup_paths(arg_music);
    od2_log("paths: music %s, data %s", g_music, g_data);
    pad_config();
    int audio_ok = engine_open(envi("OD2_RATE", 44100), envi("OD2_BLOCK", 512), 0) == 0;
    if (!audio_ok) g_eng.rate = 44100;
    load_settings(); mono_init(g_data);   /* MONOLITH_V1 */
    { char *kb = SDL_GetBasePath(); const char *ke = getenv("OD2_KITS"); kits_init(ke && *ke ? ke : kb, g_data); if (kb) SDL_free(kb); }   /* BEATKITS_V1 */
    groove_inst_init(g_data);                       /* INSTSAVE_V1 */
    mapping_load(g_data); monopad_load(g_data);   /* MONOPAD_V1 */
    if (envi("OD2_CONSOLE", 0) && !mono_gamepad_on()) mono_gamepad_toggle();   /* CONSOLE_V1: a handheld with buttons only starts in gamepad mode */
    sets_init(g_data);                              /* SETS_V1 */
    if (audio_ok && (g_set.out_mode != OUT_STEREO || g_set.out_dev[0] || g_set.cue_dev[0])) audio_apply_routing();
    library_setup();
    fxhost_load_clap(g_data);                      /* FXHOST_V1: $DATA/clap.conf, none = no plugins */
    library_open(g_music, g_cache, g_eng.rate);
    if (!envi("OD2_CONSOLE", 0)) sk_bridge_ensure();  /* SK_SELFSTART_V1: Soulseek with nothing started by hand. CONSOLE_V1: 512 MB of memory, so there only once its panel is opened */

    int pw = 720, ph = 720;                         /* physical screen (handheld) / window (desktop) */
    SDL_DisplayMode dm;
    int have_dm = SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0
                  && strcmp(SDL_GetCurrentVideoDriver(), "dummy");
    int full = g_desktop ? (arg_full >= 0 ? arg_full : envi("OD2_FULLSCREEN", 0)) : envi("OD2_FULLSCREEN", 1);
    if (arg_size && sscanf(arg_size, "%dx%d", &pw, &ph) == 2) {}
    else if (env_res(&pw, &ph)) {}
    else if (g_desktop && !full) {                  /* a 720x720 window, smaller on short desktops */
        if (have_dm && dm.h < 820) pw = ph = dm.h * 85 / 100;
    } else if (have_dm) { pw = dm.w; ph = dm.h; }
    screen_pick(pw, ph);
    od2_log("screen: %dx%d, layout %dx%d", pw, ph, SCREEN_W, SCREEN_H);
    if (SCREEN_W != pw || SCREEN_H != ph || g_desktop) SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    Uint32 wf = SDL_WINDOW_SHOWN | (full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)
              | (g_desktop ? SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI : 0);
    SDL_Window *win = SDL_CreateWindow("MONOLITH",   /* TITLE_V1: Monton 12-26 "también el nombre"; Ally scripts match it exactly */ SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, pw, ph, wf);
    if (!win) { od2_log("window: %s", SDL_GetError()); return envi("OD2_CONSOLE", 0) ? 3 : 1; }
    SDL_Renderer *r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!r) r = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!r) { od2_log("renderer: %s", SDL_GetError()); return envi("OD2_CONSOLE", 0) ? 3 : 1; }
    SDL_RendererInfo ri; SDL_GetRendererInfo(r, &ri);
    int ow, oh; SDL_GetRendererOutputSize(r, &ow, &oh);
    od2_log("video: driver %s, renderer %s, output %dx%d", SDL_GetCurrentVideoDriver(), ri.name, ow, oh);
    SDL_RenderSetLogicalSize(r, SCREEN_W, SCREEN_H);
    SDL_ShowCursor(g_desktop ? SDL_ENABLE : SDL_DISABLE);
    if (g_desktop) SDL_SetWindowMinimumSize(win, 360, 300);
    if (ui_init(r) != 0) { od2_log("ui init failed"); return 1; }

    g_ap_ev = SDL_RegisterEvents(1); if (g_ap_ev == (Uint32)-1) g_ap_ev = 0;
    if (!g_pad_native) {
        for (int i = 0; i < SDL_NumJoysticks(); i++)
            if (SDL_IsGameController(i)) { SDL_GameController *c = SDL_GameControllerOpen(i); if (!g_gc) g_gc = c; }   /* PADS_V1: all of them; the one being pressed is the pad */
        if (g_gc) {
            char *m = SDL_GameControllerMapping(g_gc);
            od2_log("pad: %s (game controller, by position)  mapping: %s", SDL_GameControllerName(g_gc), m ? m : "?");
            SDL_free(m);
        }
    }
    if (!g_gc && SDL_NumJoysticks() > 0) {
        g_joy = SDL_JoystickOpen(0);
        if (g_joy) od2_log("pad: %s, %d buttons, %d axes, %d hats (native%s)", SDL_JoystickName(g_joy),
                           SDL_JoystickNumButtons(g_joy), SDL_JoystickNumAxes(g_joy), SDL_JoystickNumHats(g_joy),
                           g_pad_native ? ", firmware map" : ", no SDL mapping: default indices -- see pad.conf");
    } else if (!g_gc) od2_log("pad: none found");
    g_ui.show_pad_debug = envi("OD2_PAD_DEBUG", 0);
    g_ui.kb_hints = g_desktop && !g_gc && !g_joy;  /* a computer with no gamepad: key names */
    if (!audio_ok) ui_toast("NO AUDIO DEVICE -- check log.txt");
    g_main_win = win; mono_screens_load();   /* SWAP_V1 */
    {   /* CLEAN_V1: OD2_MONO_CLEAN=1 always, =auto only with a second monitor */
        const char *c = getenv("OD2_MONO_CLEAN");
        if (c && (!strcmp(c, "1") || (!strcmp(c, "auto") && SDL_GetNumVideoDisplays() > 1))) mono_clean_toggle();
    }
    g_ui.browser = !g_mono.on;                         /* PADMAP_V1: MONOLITH starts on its tabs, not the old finder */
    if (g_lib.n > 1 && g_lib.e[0].kind == LIB_UP) g_ui.sel = 1;   /* start on the first thing in the folder */

    int vsync = (ri.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
    int refresh = 60;
    { SDL_DisplayMode dm; if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.refresh_rate > 20) refresh = dm.refresh_rate; }
    od2_log("video: vsync %s, refresh %d Hz, target %d fps", vsync ? "on" : "off", refresh, g_set.fps);
    double last = now_seconds(), fps_t = last, next_frame = last; int frames = 0;
    double work_acc = 0; int work_n = 0;
    double next_mem = last + 15;
    while (!g_quit) {
        SDL_Event e;
        mono_busy(SDL_HasEvents(SDL_FIRSTEVENT, SDL_LASTEVENT));   /* ASYNC_V1 */
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: QUIT("window closed"); break;
            case SDL_WINDOWEVENT:
                if (e.window.event==SDL_WINDOWEVENT_FOCUS_LOST || e.window.event==SDL_WINDOWEVENT_LEAVE) { mono_transport_cancel(); mono_hold_release(); }   /* TRANSPORT_V1: never leave CUE held */
                if (e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED && g_desktop && e.window.windowID==SDL_GetWindowID(win)) {
                    desktop_resize(win, r, e.window.data1, e.window.data2);
                } else if (e.window.event==SDL_WINDOWEVENT_CLOSE) {
                    if (secondary && e.window.windowID==SDL_GetWindowID(secondary)) {
                        g_set.dual=0; close_second(); settings_save();
                    } else if (g_clean_win && e.window.windowID==SDL_GetWindowID(g_clean_win)) {
                        mono_clean_toggle();                /* CLEAN_V1 */
                    } else if (e.window.windowID==SDL_GetWindowID(win)) QUIT("window closed");
                }
                break;
            default:
                if (g_ap_ev && e.type == g_ap_ev) {        /* APAD_V1 */
                    if (!atomic_load(&g_ap_here)) { pad_let_go(); break; }
                    g_ui.kb_hints = 0; if (e.user.data1) press(e.user.code); else if (g_held[e.user.code]) release(e.user.code);
                }
                break;
            case SDL_RENDER_TARGETS_RESET: case SDL_RENDER_DEVICE_RESET: ui_backdrop_lost(); mono_vr_lost(); break;
            case SDL_JOYBUTTONDOWN:
            case SDL_JOYBUTTONUP: {
                if (g_gc) break;                       /* the same pad, read as a game controller */
                g_ui.kb_hints = 0;                     /* hint bar: show pad buttons */
                int idx = e.jbutton.button;
                int b = idx < 64 ? g_map[idx] : -1;
                snprintf(g_ui.pad_debug, sizeof g_ui.pad_debug, "button %d %s -> %s", idx,
                         e.type == SDL_JOYBUTTONDOWN ? "down" : "up", b >= 0 ? BNAME[b] : "unmapped");
                if (b < 0) break;
                if (e.type == SDL_JOYBUTTONDOWN) press(b); else release(b);
                break;
            }
            case SDL_AUDIODEVICEADDED:
            case SDL_AUDIODEVICEREMOVED: {
                if (e.adevice.iscapture || now_seconds() - g_start < 3.0) break;   /* startup enumeration */
                if (e.type == SDL_AUDIODEVICEADDED) {
                    const char *nm = SDL_GetAudioDeviceName((int)e.adevice.which, 0);
                    od2_log("audio: device added: %s", nm ? nm : "?");
                    int want_m = g_set.out_dev[0] && nm && !strcmp(nm, g_set.out_dev) && strcmp(g_eng.dev_name, g_set.out_dev);
                    int want_c = g_set.out_mode == OUT_TWO && g_set.cue_dev[0] && nm && !strcmp(nm, g_set.cue_dev) && strcmp(g_eng.cue_name, g_set.cue_dev);
                    if (want_m || want_c) { audio_apply_routing(); ui_toast("AUDIO: %s connected", nm); }
                    else if (nm) ui_toast("New audio output: %s -- pick it in SETTINGS > Audio routing", nm);
                } else if (e.adevice.which == g_eng.dev || (g_eng.cue_dev && e.adevice.which == g_eng.cue_dev)) {
                    od2_log("audio: our output device went away -- reopening");
                    audio_apply_routing();
                    ui_toast("AUDIO: output unplugged -- using what is available");
                }
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP: {
                /* by position, like the handheld: right = A, bottom = B, top = X, left = Y */
                static const int8_t cb[SDL_CONTROLLER_BUTTON_MAX] = {
                    [SDL_CONTROLLER_BUTTON_A] = B_B + 1, [SDL_CONTROLLER_BUTTON_B] = B_A + 1,
                    [SDL_CONTROLLER_BUTTON_X] = B_Y + 1, [SDL_CONTROLLER_BUTTON_Y] = B_X + 1,
                    [SDL_CONTROLLER_BUTTON_BACK] = B_SELECT + 1, [SDL_CONTROLLER_BUTTON_START] = B_START + 1,
                    [SDL_CONTROLLER_BUTTON_LEFTSTICK] = B_L3 + 1, [SDL_CONTROLLER_BUTTON_RIGHTSTICK] = B_R3 + 1,
                    [SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = B_L1 + 1, [SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = B_R1 + 1,
                    [SDL_CONTROLLER_BUTTON_DPAD_UP] = B_UP + 1, [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = B_DOWN + 1,
                    [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = B_LEFT + 1, [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = B_RIGHT + 1 };
                if (e.type == SDL_CONTROLLERBUTTONDOWN) pad_use(e.cbutton.which);
                if (!g_gc || e.cbutton.which != SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc))) break;
                g_ui.kb_hints = 0;
                int b = e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX ? cb[e.cbutton.button] - 1 : -1;
                if (b < 0) break;
                if (e.type == SDL_CONTROLLERBUTTONDOWN) press(b); else release(b);
                break;
            }
            case SDL_CONTROLLERAXISMOTION: {           /* analog triggers act as L2 / R2 */
                static int tr[2];
                if (abs(e.caxis.value) > 20000) pad_use(e.caxis.which);
                if (!g_gc || e.caxis.which != SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc))) break;
                int k = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 0 : e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT ? 1 : -1;
                if (k < 0) break;
                int on = tr[k] ? e.caxis.value > 8000 : e.caxis.value > 16000;
                if (on != tr[k]) { tr[k] = on; if (on) press(k ? B_R2 : B_L2); else release(k ? B_R2 : B_L2); }
                break;
            }
            case SDL_CONTROLLERDEVICEADDED:
                if (!g_pad_native) {
                    SDL_GameController *c = SDL_GameControllerOpen(e.cdevice.which);
                    if (c && !g_gc) { g_gc = c; if (g_joy) { SDL_JoystickClose(g_joy); g_joy = NULL; } ui_toast("Gamepad: %s", SDL_GameControllerName(g_gc)); }
                }
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (g_gc && e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc))) {
                    pad_let_go();                          /* a button down when it went away must not stay down */
                    SDL_GameControllerClose(g_gc); g_gc = NULL; ui_toast("Gamepad disconnected");
                    for (int i = 0; i < SDL_NumJoysticks() && !g_gc; i++) g_gc = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
                } else { SDL_GameController *c = SDL_GameControllerFromInstanceID(e.cdevice.which); if (c) SDL_GameControllerClose(c); }
                break;
            case SDL_DROPFILE:
                if (e.drop.file) { drop_path(e.drop.file); SDL_free(e.drop.file); }
                break;
            case SDL_JOYHATMOTION: {
                if (g_gc) break;
                g_ui.kb_hints = 0;
                static Uint8 prev;
                Uint8 v = e.jhat.value;
                int bits[4] = { SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT };
                for (int i = 0; i < 4; i++) {
                    if ((v & bits[i]) && !(prev & bits[i])) press(B_UP + i);
                    if (!(v & bits[i]) && (prev & bits[i])) release(B_UP + i);
                }
                prev = v;
                break;
            }
            case SDL_TEXTINPUT:
                if (mono_search_typing() && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) { mono_search_text(e.text.text); break; }   /* TABS_V1 */
                if (g_ui.sets_open && g_ui.sets_ren && !g_ui.settings && !g_ed.open) { sets_ren_add(e.text.text); break; }   /* SETS_V2 */
                if (g_ui.browser && g_sk.open && !g_ui.settings && !g_ed.open) {
                    if (g_sk.login) sk_kb_add(e.text.text);          /* SK_LOGIN_V1 into the focused field */
                    else {
                    size_t n = strlen(g_sk.q), a = strlen(e.text.text);
                    if (n + a < sizeof g_sk.q) { memcpy(g_sk.q + n, e.text.text, a + 1); g_sk.typed = 1; }
                    }
                }
                break;
                        case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
                if (g_clean_win && e.button.windowID == SDL_GetWindowID(g_clean_win)) break;   /* CLEAN_V1: no input there */
                if (mono_feed_on()) { mono_feed_touch(e.type == SDL_MOUSEBUTTONDOWN); g_last_input = now_seconds(); break; }
                if (mono_vr_on() && mono_vr_touch(&e.button.x, &e.button.y, e.type == SDL_MOUSEBUTTONDOWN ? 0 : 2)) { g_last_input = now_seconds(); break; }   /* CARDBOARD_V1 */
                if (g_ui.browser && g_sk.open && !g_ui.settings && !g_ed.open && e.button.button == SDL_BUTTON_LEFT) {   /* Soulseek panel */
                    if (e.type == SDL_MOUSEBUTTONDOWN) sk_click(e.button.x, e.button.y);
                    break;
                }
                if (e.button.button == SDL_BUTTON_LEFT) {
                    int second=e.button.windowID==0xf0de || (secondary && e.button.windowID==SDL_GetWindowID(secondary));
                    if (e.type==SDL_MOUSEBUTTONDOWN) mono_gamepad_finger();
                    ui_screen(second);
                    int x=e.button.x,y=e.button.y,down=e.type==SDL_MOUSEBUTTONDOWN;
                    if (!second && g_ui.settings && down) {
                        int sub=g_ui.sub;
                        if (y<54) settings_press(B_B);
                        else if (y>SCREEN_H-48) settings_press(x<SCREEN_W/2?B_UP:B_DOWN);
                        else if (!sub) {
                            int i=ui_settings_row_at(y);
                            if (i>=0) { g_ui.set_sel=i; settings_press(x<SCREEN_W/4?B_LEFT:B_A); }
                        } else if (sub>=5 && sub<=8) {
                            int count=sub==5?NSTEMROWS:sub==6?NLAYOUTROWS:sub==7?LINK_ROWS:DVS_ROWS;
                            int i=(y-56)/settings_row_height(count);
                            if (i>=0 && i<count) { g_ui.sub_sel=i; settings_press(x<SCREEN_W/2?B_LEFT:B_A); }
                        } else settings_press(x<SCREEN_W/2?B_LEFT:B_A);
                    } else if (!second && g_ed.open && down && y >= SCREEN_H - 60) {
                        /* Desktop mouse/touch equivalent of the editor's
                         * START-held hotcue row. Android delivers touches as
                         * mouse events through platform/android/screen.inc. */
                        int slot = x * 9 / SCREEN_W;
                        if (slot >= 8) {
                            if (g_ed.hot_clear_until && SDL_GetTicks() < g_ed.hot_clear_until) {
                                g_ed.hot_clear_until = 0; editor_hotcue_clear_all();
                            } else {
                                g_ed.hot_clear_until = SDL_GetTicks() + 2200;
                                ui_toast("CLICK CLEAR ALL AGAIN TO CONFIRM");
                            }
                        } else {
                            editor_hotcue(slot);
                        }
                    } else if (((!second && g_ui.browser) || (second && g_set.dual==2)) && !g_ed.open && down) {
                        if (!second && remote_library_client()) {
                            int n=link_remote_library_count();
                            if (y>=54 && y<SCREEN_H-46 && n) {
                                g_ui.sel=g_ui.scroll+(y-54)/50;
                                if(g_ui.sel<n) {
                                    int deck = x>=SCREEN_W*3/4 ? 1 : 0;
                                    if (g_set.wifi_topology == 2) deck = 0;
                                    if (g_set.wifi_topology == 3) deck = 1;
                                    link_remote_library_request(g_ui.sel, deck);
                                }
                            }
                        } else
                        if (y<52) browser_press(x>SCREEN_W/2?B_R2:B_START);
                        else if (y>=SCREEN_H-46) browser_press(x<SCREEN_W/2?B_L1:B_R1);
                        else {
                            int i=g_ui.scroll+(y-54)/50;
                            if (i>=0 && i<g_lib.n) { g_ui.sel=i; load_to(x>=SCREEN_W*3/4); }
                        }
                    } else if (!second && g_mono.on && !g_ui.sets_open && mono_touch(x, y, down ? 0 : 2)) {   /* TOUCH_V1 */
                    } else player_click(x,y,down);
                    ui_screen(0);
                    g_last_input = now_seconds();
                }
                break;
            case SDL_MOUSEMOTION:
                if (mono_vr_on()) break;                /* CARDBOARD_V1: the head drags, see below */
                if (g_mono.drag >= 0 || mono_dj_dragging()) { mono_touch(e.motion.x, e.motion.y, 1); g_last_input = now_seconds(); }   /* TOUCH_V1 + DJTAB_V1 */
                if (e.motion.windowID == SDL_GetWindowID(win) && g_ui.settings && !g_ui.sub)
                    ui_settings_hover(e.motion.y);
                break;
            case SDL_MOUSEWHEEL:
                if (g_mono.on && !g_ui.settings && e.wheel.y) {   /* WHEEL_V1 */
                    int mx, my; SDL_GetMouseState(&mx, &my);
                    if (mono_dj_wheel(mx, my, e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y)) { g_last_input = now_seconds(); break; }
                }
                if (g_ui.settings && !g_ui.sub && e.wheel.y) {
                    int n = settings_visible_count();
                    g_ui.set_sel = (g_ui.set_sel - (e.wheel.y > 0 ? 1 : -1) + n) % n;
                    g_last_input = now_seconds();
                }
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP: {
                if (e.key.keysym.sym == SDLK_AC_BACK) {      /* CARDBOARD_V1: Android's Back leaves the headset, then a panel; it never quits */
                    if (e.type == SDL_KEYDOWN) { if (mono_vr_on()) mono_vr_toggle(r); else if (mono_feed_on()) mono_feed_toggle(); else if (g_ui.settings || g_ui.browser || g_ui.sets_open) { press(B_B); release(B_B); } }
                    break;
                }
                if (mono_search_typing() && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) {   /* TABS_V1: typing in SEARCH */
                    if (e.type == SDL_KEYDOWN) mono_search_key(e.key.keysym.sym);
                    break;
                }
                if (g_ui.sets_open && g_ui.sets_ren && !g_ui.settings && !g_ed.open) {   /* SETS_V2: typing a set name */
                    if (e.type != SDL_KEYDOWN) break;
                    SDL_Keycode k = e.key.keysym.sym;
                    if (k == SDLK_BACKSPACE) sets_ren_del();
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) sets_ren_ok();
                    else if (k == SDLK_ESCAPE) g_ui.sets_ren = 0;
                    else if (!e.key.repeat && (k == SDLK_UP || k == SDLK_DOWN || k == SDLK_LEFT || k == SDLK_RIGHT))
                        sets_press(k == SDLK_UP ? B_UP : k == SDLK_DOWN ? B_DOWN : k == SDLK_LEFT ? B_LEFT : B_RIGHT);
                    break;                             /* letters come as SDL_TEXTINPUT */
                }
                if (g_ui.browser && g_sk.open && !g_ui.settings && !g_ed.open) {
                    if (e.key.repeat && e.key.keysym.sym != SDLK_BACKSPACE) break;
                    if (sk_key(&e)) break;
                }
                if (e.key.repeat) break;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_TAB && g_ui.browser && !g_ui.settings) { g_sk.open = 1; break; }
                if (e.type == SDL_KEYDOWN) g_ui.kb_hints = 1;  /* hint bar: show keys */
                int b = -1;
                switch (e.key.keysym.sym) {
                case SDLK_a: b = B_Y; break; case SDLK_s: b = B_X; break;
                case SDLK_k: b = B_B; break; case SDLK_l: b = B_A; break;
                case SDLK_q: b = B_L1; break; case SDLK_w: b = B_L2; break;
                case SDLK_o: b = B_R1; break; case SDLK_p: b = B_R2; break;
                case SDLK_UP: b = B_UP; break; case SDLK_DOWN: b = B_DOWN; break;
                case SDLK_LEFT: b = B_LEFT; break; case SDLK_RIGHT: b = B_RIGHT; break;
                case SDLK_RETURN: b = B_START; break; case SDLK_LSHIFT: b = B_SELECT; break;
                case SDLK_z: case SDLK_m:              /* UNDO_V1 Ctrl+Z, MIDIMAP_V1 Ctrl+M; alone they stay L3 / R3 */
                    if ((e.key.keysym.mod & KMOD_CTRL) && g_mono.on && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) {
                        if (e.type == SDL_KEYDOWN && !e.key.repeat) { if (e.key.keysym.sym == SDLK_z) mono_undo(); else mono_midimap_toggle(); }
                        break;
                    }
                    b = e.key.keysym.sym == SDLK_z ? B_L3 : B_R3; break;
                case SDLK_ESCAPE:                      /* key-down only; twice within 2 s */
                    if (e.type != SDL_KEYDOWN) break;
                    if (mono_vr_button()) break;           /* a phone app is left with Home, never by a key */
                    if (now_seconds() - g_esc_t < 2.0) QUIT("ESC twice");
                    else { g_esc_t = now_seconds(); ui_toast("Press ESC again to quit"); }
                    break;
                case SDLK_F6:                          /* SETS_V1: the SETS screen */
                    if (e.type == SDL_KEYDOWN && !g_ui.settings && !g_ed.open) { if (g_ui.sets_open) g_ui.sets_open = 0; else sets_open_screen(); }
                    break;
                case SDLK_v:                           /* PASTE_V1: Ctrl+V pastes a picture into MONOLITH */
                    if (e.type == SDL_KEYDOWN && (e.key.keysym.mod & KMOD_CTRL) && g_mono.on && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) {
                        char m[160]; mono_paste(m, sizeof m); ui_toast("%s", m);
                    }
                    break;
                case SDLK_F1: case SDLK_SLASH:         /* HELP_V1: the controls screen ("?" = shift + /) */
                    if (e.type == SDL_KEYDOWN && g_mono.on && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) mono_help_toggle();
                    break;
                case SDLK_F2: case SDLK_F3:            /* DJTAB_V1: next / previous tab (START / SELECT come with the mapping) */
                    if (e.type == SDL_KEYDOWN && g_mono.on && !g_ui.settings && !g_ed.open && !g_ui.browser && !g_ui.sets_open) mono_tab_step(e.key.keysym.sym == SDLK_F2 ? 1 : -1);
                    break;
                case SDLK_F8:                          /* MONOLITH_V1: MONOLITH / decks view */
                    if (e.type == SDL_KEYDOWN && getenv("OD2_MONO")) { g_mono.on = !g_mono.on; ui_toast(g_mono.on ? "MONOLITH VIEW" : "DECKS VIEW"); }
                    break;
                case SDLK_F10:                         /* SWAP_V1: swap the two monitors */
                    if (e.type == SDL_KEYDOWN) mono_screens_swap();
                    break;
                case SDLK_F9:                          /* CLEAN_V1: clean output on / off */
                    if (e.type == SDL_KEYDOWN) mono_clean_toggle();
                    break;
                case SDLK_F5:                          /* AUTOMIX on / off */
                    if (e.type == SDL_KEYDOWN && !g_ui.settings && !g_ed.open) automix_toggle();
                    break;
                case SDLK_F11:                         /* desktop: fullscreen on / off */
                    if (g_desktop && e.type == SDL_KEYDOWN)
                        SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                    break;
                }
                if (b >= 0) { if (e.type == SDL_KEYDOWN) press(b); else release(b); }
                break;
            }
            }
        }
        mono_busy(0);
        double now = now_seconds();
        float dt = (float)(now - last); last = now;
        if (dt > 0.1f) dt = 0.1f;
        continuous(dt);
        link_tick(now);
        room_tick(now);                                 /* ROOM_V1 */
        live_script(now);
        service_remote_library_request();
        played_update(dt);
        gain_persist();
        browser_resort_when_analysed();
        if (mapping_midi_poll() > 0) g_last_input = now_seconds();
        remote_poll();
        if (g_ui.browser && g_sk.open) { if (!g_sk.sent_seq) sk_send_query(); sk_read(); }
        apply_pending_cues();
        editor_poll();
        automix_tick(g_cache);
        groove_tick();                                  /* GROOVE_V1 */
        const char *m = deck_message(); if (m) ui_toast("%s", m);

        update_second(pw,ph);
        if (second_renderer) {
            ui_screen(1);
            ui_draw(second_renderer);
            SDL_RenderPresent(second_renderer);
#ifdef __ANDROID__
            presentation_draw();
#endif
            ui_screen(0);
        }
        mono_async(mono_vr_on() == 2 || envi("OD2_ASYNC", 0));   /* ASYNC_V1; the console asks for it: slow cores, the decks must not wait for the visual */
        { int vx, vy; if (mono_vr_dragging(&vx, &vy) && (g_mono.drag >= 0 || mono_dj_dragging())) mono_touch(vx, vy, 1); }   /* CARDBOARD_V1 */
        mono_vr_frame(r);
        double drawn = now_seconds();
        work_acc += drawn - now; work_n++;
        SDL_RenderPresent(r);
        mono_clean_draw();                             /* CLEAN_V1 */
        frames++;
        if (now - fps_t >= 1) { g_ui.fps = frames / (float)(now - fps_t); frames = 0; fps_t = now; }
        if (now >= next_mem) {
            next_mem = now + 15;
            od2_log("status: A %s %.1fs | B %s %.1fs | dsp %.0f%% | %.0f fps | cpu %.2f ms/frame",
                    g_eng.deck[0].playing ? "play" : "stop", deck_seconds(&g_eng.deck[0]),
                    g_eng.deck[1].playing ? "play" : "stop", deck_seconds(&g_eng.deck[1]),
                    g_eng.cb_load * 100, g_ui.fps, work_n ? work_acc * 1000 / work_n : 0);
            work_acc = 0; work_n = 0;
        }
        /* Idle: nothing playing, loading or being touched for 2 s -> draw at
         * ~15 fps and sleep in the event queue, which wakes at once on input.
         * Keeps the handheld cool, so it never throttles when it matters. */
        {
            int busy = mono_vr_on() || mono_feed_on() || link_active() || room_role() || g_eng.ed_playing || now - g_last_input < 2.0 || SDL_GetTicks() < g_ui.toast_until + 300;
            for (int k = 0; k < 2 && !busy; k++) {
                Deck *d = &g_eng.deck[k];
                if (d->playing || d->cue_preview || g_ui.vu[k] > 0.002f || d->fx_amt[0] > 0.002f || d->fx_amt[1] > 0.002f) busy = 1;
                if (d->track && atomic_load(&d->track->decode_state) == 0) busy = 1;
            }
            if (!busy && g_ed.t && atomic_load(&g_ed.t->decode_state) == 0) busy = 1;
            if (!busy && g_ui.browser && !atomic_load(&g_lib.done)) busy = 1;
            /* Deep idle after 3 more quiet seconds: ~4 redraws a second. Any SDL
             * event (button, stick, key, USB) still wakes at once. MIDI is polled,
             * not an event, so with a controller connected we stay at ~15 fps. */
            static double idle_since;
            if (!busy) {
                if (idle_since == 0) idle_since = now;
                int deep = now - idle_since > 3.0 && !mapping_midi_device();
                SDL_WaitEventTimeout(NULL, deep ? 250 : 60);
                continue;
            }
            idle_since = 0;
        }
        /* Pacing. With vsync the present already lands on a display refresh;
         * for a rate below the refresh we sleep until a bit before the target
         * refresh so the next present catches it exactly (no 33/50 ms wobble). */
        double t = now_seconds(), period = 1.0 / g_set.fps;
        if (vsync) {
            if (g_set.fps < refresh - 2 && !mono_vr_on()) {   /* a headset wants every refresh */
                double wake = t + period - 0.6 / refresh;
                pace_until(wake);
            }
        } else {
            next_frame += period;
            if (next_frame < t - period) next_frame = t;
            pace_until(next_frame);
        }
    }
    dvs_quit();
    link_stop();
    od2_log("quit");
    if (g_ui.sub == 1) mapping_save();
    editor_close();
    library_close();
    guide_clear();
    engine_close();
    if (g_joy) SDL_JoystickClose(g_joy);
    if (g_gc) SDL_GameControllerClose(g_gc);
    plat_midi_close();
    close_second();
    SDL_DestroyRenderer(r); SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
