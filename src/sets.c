/* SETS_V1 (decks4all versión Montón): named sets -- playlists like "TECNO" or
 * "CUMBIA" -- kept by the app in $DATA/sets/.  One M3U8 file a set (usable in
 * other players) and $DATA/sets/sets.txt with their order and the active set.
 * Paths stay on this machine: nothing here goes in the repo.
 * AUTOMIX mixes the active set in order (automix.c, sets_next). */
#include "od2.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(p,m) _mkdir(p)
#endif

typedef struct { char *path, *title; } SetTrack;
typedef struct { char name[SET_NAME]; SetTrack *t; int n, cap; } Set;

static char g_dir[1024];
static Set g_s[SET_MAX];
static int g_n, g_active = -1;

static void safe_file(const char *name, char *out, size_t n) {
    char b[SET_NAME]; size_t j = 0;
    for (const char *c = name; *c && j + 1 < sizeof b; c++) {
        unsigned char u = (unsigned char)*c;
        b[j++] = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == ' ' || u == '-' || u == '_' ? (char)u : '_';
    }
    b[j] = 0;
    snprintf(out, n, "%s/%s.m3u8", g_dir, j ? b : "set");
}
static void set_free(Set *s) {
    for (int j = 0; j < s->n; j++) { free(s->t[j].path); free(s->t[j].title); }
    free(s->t); s->t = NULL; s->n = s->cap = 0;
}
static int push(Set *s, const char *path, const char *title) {
    if (s->n >= SET_TRACKS) return 0;
    if (s->n == s->cap) {
        int c = s->cap ? s->cap * 2 : 16;
        SetTrack *t = realloc(s->t, sizeof *t * c); if (!t) return 0;
        s->t = t; s->cap = c;
    }
    s->t[s->n].path = strdup(path); s->t[s->n].title = strdup(title && *title ? title : path);
    if (!s->t[s->n].path || !s->t[s->n].title) return 0;
    s->n++;
    return 1;
}
static void save_index(void) {
    char f[1100], tmp[1110]; snprintf(f, sizeof f, "%s/sets.txt", g_dir); snprintf(tmp, sizeof tmp, "%s.tmp", f);
    FILE *fp = fopen(tmp, "w"); if (!fp) return;
    fprintf(fp, "# decks4all SETS: one set a line, in order. active = the set AUTOMIX mixes\nactive\t%s\n",
            g_active >= 0 ? g_s[g_active].name : "");
    for (int i = 0; i < g_n; i++) fprintf(fp, "set\t%s\n", g_s[i].name);
    if (fclose(fp) == 0) plat_replace_file(tmp, f); else remove(tmp);
}
static void save_set(int i) {
    char f[1100], tmp[1110]; safe_file(g_s[i].name, f, sizeof f); snprintf(tmp, sizeof tmp, "%s.tmp", f);
    FILE *fp = fopen(tmp, "w"); if (!fp) return;
    fprintf(fp, "#EXTM3U\n#PLAYLIST:%s\n", g_s[i].name);
    for (int j = 0; j < g_s[i].n; j++) fprintf(fp, "#EXTINF:-1,%s\n%s\n", g_s[i].t[j].title, g_s[i].t[j].path);
    if (fclose(fp) == 0) plat_replace_file(tmp, f); else remove(tmp);
}
static void load_set(Set *s) {
    char f[1100], line[1200], title[1200] = ""; safe_file(s->name, f, sizeof f);
    FILE *fp = fopen(f, "r"); if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "#EXTINF:", 8)) { char *c = strchr(line, ','); snprintf(title, sizeof title, "%s", c ? c + 1 : ""); continue; }
        if (!line[0] || line[0] == '#') continue;
        push(s, line, title); title[0] = 0;
    }
    fclose(fp);
}
static void clean_name(const char *in, char *out) {
    size_t j = 0;
    for (const char *c = in; *c && j + 1 < SET_NAME; c++) if ((unsigned char)*c >= 32 && *c != '\t') out[j++] = *c;
    while (j && out[j - 1] == ' ') j--;
    out[j] = 0;
}

void sets_init(const char *data_dir) {
    snprintf(g_dir, sizeof g_dir, "%s/sets", data_dir); mkdir(g_dir, 0755);
    for (int i = 0; i < g_n; i++) set_free(&g_s[i]);
    g_n = 0; g_active = -1;
    char f[1100], line[256], act[SET_NAME] = ""; snprintf(f, sizeof f, "%s/sets.txt", g_dir);
    FILE *fp = fopen(f, "r");
    if (fp) {
        while (fgets(line, sizeof line, fp)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "active\t", 7)) clean_name(line + 7, act);
            else if (!strncmp(line, "set\t", 4) && g_n < SET_MAX) {
                clean_name(line + 4, g_s[g_n].name);
                if (g_s[g_n].name[0] && sets_find(g_s[g_n].name) < 0) { load_set(&g_s[g_n]); g_n++; }
            }
        }
        fclose(fp);
    }
    g_active = act[0] ? sets_find(act) : -1;
}
int sets_count(void) { return g_n; }
const char *sets_name(int i) { return i >= 0 && i < g_n ? g_s[i].name : ""; }
int sets_tracks(int i) { return i >= 0 && i < g_n ? g_s[i].n : 0; }
const char *sets_path(int i, int j) { return i >= 0 && i < g_n && j >= 0 && j < g_s[i].n ? g_s[i].t[j].path : ""; }
const char *sets_title(int i, int j) { return i >= 0 && i < g_n && j >= 0 && j < g_s[i].n ? g_s[i].t[j].title : ""; }
int sets_active(void) { return g_active; }
void sets_set_active(int i) { g_active = i >= 0 && i < g_n ? i : -1; save_index(); }
int sets_find(const char *name) {
    for (int i = 0; i < g_n; i++) if (!strcasecmp(g_s[i].name, name)) return i;
    return -1;
}
/* a name no other set has: "TECNO", "TECNO 2", ... */
static void unique(const char *want, char *out, int self) {
    char b[SET_NAME]; clean_name(want, b); if (!b[0]) snprintf(b, sizeof b, "SET");
    snprintf(out, SET_NAME, "%s", b);
    for (int k = 2; ; k++) {
        int i = sets_find(out);
        if (i < 0 || i == self) return;
        snprintf(out, SET_NAME, "%.*s %d", SET_NAME - 6, b, k);
    }
}
int sets_create(const char *name) {
    if (g_n >= SET_MAX) return -1;
    Set *s = &g_s[g_n]; memset(s, 0, sizeof *s);
    char nm[SET_NAME]; unique(name, nm, -1); snprintf(s->name, sizeof s->name, "%s", nm);
    g_n++;
    if (g_active < 0) g_active = g_n - 1;
    save_set(g_n - 1); save_index();
    return g_n - 1;
}
int sets_rename(int i, const char *name) {
    if (i < 0 || i >= g_n) return 0;
    char nm[SET_NAME], old[1100]; unique(name, nm, i);
    if (!strcmp(nm, g_s[i].name)) return 1;
    safe_file(g_s[i].name, old, sizeof old);
    snprintf(g_s[i].name, sizeof g_s[i].name, "%s", nm);
    save_set(i);
    char nw[1100]; safe_file(nm, nw, sizeof nw);
    if (strcmp(old, nw)) remove(old);
    save_index();
    return 1;
}
int sets_delete(int i) {
    if (i < 0 || i >= g_n) return 0;
    char f[1100]; safe_file(g_s[i].name, f, sizeof f); remove(f);
    set_free(&g_s[i]);
    memmove(&g_s[i], &g_s[i + 1], sizeof g_s[0] * (g_n - i - 1));
    g_n--; memset(&g_s[g_n], 0, sizeof g_s[0]);
    if (g_active == i) g_active = -1; else if (g_active > i) g_active--;
    save_index();
    return 1;
}
int sets_add(int i, const char *path, const char *title) {
    if (i < 0 || i >= g_n || !path || !*path) return 0;
    for (int j = 0; j < g_s[i].n; j++) if (!strcmp(g_s[i].t[j].path, path)) return 0;
    if (!push(&g_s[i], path, title)) return 0;
    save_set(i);
    return 1;
}
int sets_remove(int i, int j) {
    if (i < 0 || i >= g_n || j < 0 || j >= g_s[i].n) return 0;
    free(g_s[i].t[j].path); free(g_s[i].t[j].title);
    memmove(&g_s[i].t[j], &g_s[i].t[j + 1], sizeof g_s[i].t[0] * (g_s[i].n - j - 1));
    g_s[i].n--;
    save_set(i);
    return 1;
}
int sets_move(int i, int j, int dir) {
    int k = j + dir;
    if (i < 0 || i >= g_n || j < 0 || j >= g_s[i].n || k < 0 || k >= g_s[i].n) return j;
    SetTrack t = g_s[i].t[j]; g_s[i].t[j] = g_s[i].t[k]; g_s[i].t[k] = t;
    save_set(i);
    return k;
}
/* the next track of the active set after `after`, in order (not `not2`):
 * 1 found, 0 the set is over, -1 no active set or it is empty */
int sets_next(const char *after, const char *not2, char *out, size_t n) {
    if (g_active < 0 || !g_s[g_active].n) return -1;
    Set *s = &g_s[g_active];
    int from = -1;
    if (after) for (int j = 0; j < s->n; j++) if (!strcmp(s->t[j].path, after)) { from = j + 1; break; }
    int fresh = from < 0 && after;    /* playing something outside the set: the first set track not played yet */
    if (from < 0) from = 0;
    for (int j = from; j < s->n; j++) {
        if ((after && !strcmp(s->t[j].path, after)) || (not2 && !strcmp(s->t[j].path, not2))) continue;
        if (fresh && library_played(s->t[j].path)) continue;
        FILE *f = fopen(s->t[j].path, "rb"); if (!f) continue; fclose(f);
        snprintf(out, n, "%s", s->t[j].path);
        return 1;
    }
    return 0;
}
