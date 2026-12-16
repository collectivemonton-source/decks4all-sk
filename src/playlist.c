/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Lists: playlists, PREPARE and favorites.
 *
 * Every list is an M3U8 file in data/playlists/, so other DJ software can read
 * it. PREPARE is Quick.m3u8 (the Quick playlist of 1.5). The order of the
 * user's playlists is playlists/order.txt (names not in it follow, A-Z).
 * Favorites (folders and tracks) are data/favorites.txt: "D <path>" or
 * "T <path>" per line. A path that is gone (an SD card mounted somewhere else,
 * a list made on the desktop) is looked for under the music folder by its
 * tail, the way the rekordbox XML reader relocates its tracks.
 * Everything runs on the UI thread. */
#include "od2.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

static char root[1024], music_root[1024], data[1024];
#define MAXPL 256
static char names[MAXPL][64];
static int npl;
static char last[64];

static void list_file(const char *list, char *out, size_t n) { snprintf(out, n, "%s/%s.m3u8", root, list); }

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

/* ---- the user's playlists and their order ---- */
static int by_name(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static void order_save(void) {
    char p[1100], t[1120]; snprintf(p, sizeof p, "%s/order.txt", root); snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "w"); if (!f) return;
    for (int i = 0; i < npl; i++) fprintf(f, "%s\n", names[i]);
    if (fclose(f) == 0) plat_replace_file(t, p); else remove(t);
}
static void scan_lists(void) {
    static char found[MAXPL][64]; int nf = 0;
    DIR *d = opendir(root);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) && nf < MAXPL) {
            size_t l = strlen(de->d_name);
            if (de->d_name[0] == '.' || l < 6 || l - 5 >= 64 || strcasecmp(de->d_name + l - 5, ".m3u8")) continue;
            snprintf(found[nf], 64, "%.*s", (int)(l - 5), de->d_name);
            if (!strcmp(found[nf], PREP_LIST)) continue;
            nf++;
        }
        closedir(d);
    }
    qsort(found, (size_t)nf, 64, by_name);
    int used[MAXPL] = { 0 };
    npl = 0;
    char p[1100], line[256]; snprintf(p, sizeof p, "%s/order.txt", root);
    FILE *f = fopen(p, "r");
    if (f) {
        while (fgets(line, sizeof line, f) && npl < MAXPL) {
            line[strcspn(line, "\r\n")] = 0;
            for (int i = 0; i < nf; i++) if (!used[i] && !strcmp(found[i], line)) { used[i] = 1; snprintf(names[npl++], 64, "%s", line); break; }
        }
        fclose(f);
    }
    for (int i = 0; i < nf && npl < MAXPL; i++) if (!used[i]) snprintf(names[npl++], 64, "%s", found[i]);
}
int plist_count(void) { return npl; }
const char *plist_name(int i) { return i >= 0 && i < npl ? names[i] : ""; }
int plist_find(const char *name) { for (int i = 0; i < npl; i++) if (!strcmp(names[i], name)) return i; return -1; }
const char *plist_last(void) { return last; }

/* a name that is safe as a file name on every system */
static void clean_name(const char *in, char *out, size_t n) {
    size_t k = 0;
    while (*in == ' ') in++;
    for (; *in && k + 1 < n; in++) {
        char c = *in;
        if (strchr("/\\:*?\"<>|", c) || (unsigned char)c < 32) c = '-';
        out[k++] = c;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;
    out[k] = 0;
}
int plist_create(const char *want, char *out, size_t n) {
    char base[64], name[64], p[1100];
    clean_name(want, base, 48);
    if (!base[0] || !strcmp(base, PREP_LIST)) snprintf(base, sizeof base, "PLAYLIST");
    snprintf(name, sizeof name, "%s", base);
    for (int k = 2; plist_find(name) >= 0 && k < 1000; k++) snprintf(name, sizeof name, "%.48s %d", base, k);
    if (npl >= MAXPL) return -1;
    list_file(name, p, sizeof p);
    FILE *f = fopen(p, "w"); if (!f) return -1;
    fputs("#EXTM3U\n", f); fclose(f);
    snprintf(names[npl++], 64, "%s", name);
    order_save();
    if (out) snprintf(out, n, "%s", name);
    return npl - 1;
}
int plist_rename(int i, const char *want) {
    if (i < 0 || i >= npl) return 0;
    char name[64], a[1100], b[1100];
    clean_name(want, name, 48);
    if (!name[0] || !strcmp(name, PREP_LIST)) return 0;
    if (!strcmp(name, names[i])) return 1;
    if (plist_find(name) >= 0) return 0;
    list_file(names[i], a, sizeof a); list_file(name, b, sizeof b);
    if (rename(a, b) != 0) return 0;
    if (!strcmp(last, names[i])) snprintf(last, sizeof last, "%s", name);
    snprintf(names[i], 64, "%s", name);
    order_save();
    return 1;
}
int plist_delete(int i) {
    if (i < 0 || i >= npl) return 0;
    char p[1100]; list_file(names[i], p, sizeof p);
    if (remove(p) != 0 && exists(p)) return 0;
    if (!strcmp(last, names[i])) last[0] = 0;
    memmove(names[i], names[i + 1], (size_t)(npl - i - 1) * 64); npl--;
    order_save();
    return 1;
}
int plist_duplicate(int i) {
    if (i < 0 || i >= npl) return -1;
    char src[64], want[64], made[64]; snprintf(src, sizeof src, "%s", names[i]);
    snprintf(want, sizeof want, "%.40s COPY", src);
    if (plist_create(want, made, sizeof made) < 0) return -1;
    char **p; int n = list_read(src, &p);
    list_write(made, p, n); list_free(p, n);
    /* the copy goes right under the original */
    int k = plist_find(made), want_at = plist_find(src) + 1;
    while (k > want_at) { plist_move(k, -1); k--; }
    return k;
}
void plist_move(int i, int dir) {
    int j = i + dir;
    if (i < 0 || i >= npl || j < 0 || j >= npl) return;
    char t[64]; memcpy(t, names[i], 64); memcpy(names[i], names[j], 64); memcpy(names[j], t, 64);
    order_save();
}

/* ---- list files ---- */
/* a missing file: try its tail under the music folder, longest tail first */
static int relocate(const char *path, char *out, size_t n) {
    const char *roots[3] = { music_root, getenv("OD2_MUSIC"), "/roms/music" };
    for (const char *s = path; (s = strpbrk(s, "/\\")); s++) {
        if (!s[1]) break;
        for (int r = 0; r < 3; r++) {
            if (!roots[r] || !roots[r][0]) continue;
            if (snprintf(out, n, "%s/%s", roots[r], s + 1) >= (int)n) continue;
            if (exists(out)) return 1;
        }
    }
    return 0;
}
int list_read(const char *list, char ***paths) {
    *paths = NULL;
    char p[1100], line[1200]; list_file(list, p, sizeof p);
    FILE *f = fopen(p, "r"); if (!f) return 0;
    int n = 0, cap = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *s = line;
        if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) s += 3;
        if (!s[0] || s[0] == '#') continue;
        char moved[1024];
        if (!exists(s) && relocate(s, moved, sizeof moved)) s = moved;
        if (n == cap) { cap = cap ? cap * 2 : 64; char **q = realloc(*paths, sizeof *q * (size_t)cap); if (!q) break; *paths = q; }
        (*paths)[n++] = strdup(s);
    }
    fclose(f);
    return n;
}
void list_free(char **paths, int n) { for (int i = 0; i < n; i++) free(paths[i]); free(paths); }
int list_write(const char *list, char **paths, int n) {
    char p[1100], t[1120]; list_file(list, p, sizeof p); snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "w"); if (!f) return 0;
    fputs("#EXTM3U\n", f);
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(paths[i], '/'), *b2 = strrchr(paths[i], '\\'); if (b2 > b) b = b2;
        b = b ? b + 1 : paths[i];
        const char *dot = strrchr(b, '.');
        fprintf(f, "#EXTINF:-1,%.*s\n%s\n", dot ? (int)(dot - b) : (int)strlen(b), b, paths[i]);
    }
    if (fclose(f) != 0) { remove(t); return 0; }
    return plat_replace_file(t, p) == 0;
}
int list_contains(const char *list, const char *path) {
    char **p; int n = list_read(list, &p), found = 0;
    for (int i = 0; i < n && !found; i++) found = !strcmp(p[i], path);
    list_free(p, n); return found;
}
int list_count(const char *list) { char **p; int n = list_read(list, &p); list_free(p, n); return n; }
int list_add(const char *list, const char *path) {
    if (!path || !*path) return -1;
    char **p; int n = list_read(list, &p);
    for (int i = 0; i < n; i++) if (!strcmp(p[i], path)) { list_free(p, n); if (strcmp(list, PREP_LIST)) snprintf(last, sizeof last, "%s", list); return 0; }
    char **q = realloc(p, sizeof *q * (size_t)(n + 1));
    if (!q) { list_free(p, n); return -1; }
    p = q; p[n++] = strdup(path);
    int ok = list_write(list, p, n);
    list_free(p, n);
    if (ok && strcmp(list, PREP_LIST)) snprintf(last, sizeof last, "%s", list);
    return ok ? 1 : -1;
}
int list_remove(const char *list, const char *path) {
    char **p; int n = list_read(list, &p), w = 0, gone = 0;
    for (int i = 0; i < n; i++) { if (!strcmp(p[i], path)) { free(p[i]); gone++; } else p[w++] = p[i]; }
    int ok = gone ? list_write(list, p, w) : 0;
    list_free(p, w);
    return ok;
}
int playlist_add(const char *path, const char *title) { (void)title; return list_add(PREP_LIST, path) == 1; }

static void xml_escape(FILE *f, const char *s) {
    for (; *s; s++) {
        if (*s == '&') fputs("&amp;", f); else if (*s == '<') fputs("&lt;", f); else if (*s == '>') fputs("&gt;", f);
        else if (*s == '"') fputs("&quot;", f); else fputc(*s, f);
    }
}
static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) { if (*s == '\\' || *s == '"') fputc('\\', f); fputc(*s, f); }
    fputc('"', f);
}
int playlist_export(const char *list) {
    char **t; int n = list_read(list, &t);
    char p[1100]; snprintf(p, sizeof p, "%s/%s.json", root, list);
    FILE *out = fopen(p, "w");
    if (!out) { list_free(t, n); return 0; }
    fputs("{\"name\":", out); json_str(out, list); fputs(",\"tracks\":[", out);
    for (int i = 0; i < n; i++) { if (i) fputc(',', out); json_str(out, t[i]); }
    fputs("]}\n", out); fclose(out);
    snprintf(p, sizeof p, "%s/%s-rekordbox.xml", root, list);
    out = fopen(p, "w");
    if (!out) { list_free(t, n); return 0; }
    fprintf(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<DJ_PLAYLISTS Version=\"1.0.0\"><PRODUCT Name=\"decks4all\" Version=\"%s\"/>\n<COLLECTION Entries=\"%d\">\n", OD2_VERSION, n);
    for (int i = 0; i < n; i++) {
        fprintf(out, "<TRACK TrackID=\"%d\" Location=\"file://localhost", i + 1);
        if (t[i][0] != '/') fputc('/', out);
        for (const unsigned char *c = (const unsigned char *)t[i]; *c; c++) {
            if (*c == '\\') fputc('/', out);
            else if (*c <= 32 || *c >= 127 || strchr("%\"&<>#?'", *c)) fprintf(out, "%%%02X", *c);
            else fputc(*c, out);
        }
        fputs("\"/>\n", out);
    }
    fputs("</COLLECTION>\n<PLAYLISTS><NODE Type=\"0\" Name=\"ROOT\" Count=\"1\"><NODE Type=\"1\" Name=\"", out);
    xml_escape(out, list);
    fprintf(out, "\" KeyType=\"0\" Entries=\"%d\">\n", n);
    for (int i = 0; i < n; i++) fprintf(out, "<TRACK Key=\"%d\"/>\n", i + 1);
    fputs("</NODE></NODE></PLAYLISTS></DJ_PLAYLISTS>\n", out);
    fclose(out);
    list_free(t, n);
    return 1;
}

/* ---- favorites ---- */
typedef struct { char path[1024]; int folder; } Fav;
static Fav *fav;
static int nfav, capfav;
static void fav_save(void) {
    char p[1100], t[1120]; snprintf(p, sizeof p, "%s/favorites.txt", data); snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "w"); if (!f) return;
    for (int i = 0; i < nfav; i++) fprintf(f, "%c %s\n", fav[i].folder ? 'D' : 'T', fav[i].path);
    if (fclose(f) == 0) plat_replace_file(t, p); else remove(t);
}
static int fav_grow(void) {
    if (nfav < capfav) return 1;
    int c = capfav ? capfav * 2 : 64;
    Fav *q = realloc(fav, sizeof *fav * (size_t)c);
    if (!q) return 0;
    fav = q; capfav = c; return 1;
}
static void fav_load(void) {
    nfav = 0;
    char p[1100], line[1200]; snprintf(p, sizeof p, "%s/favorites.txt", data);
    FILE *f = fopen(p, "r"); if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if ((line[0] != 'D' && line[0] != 'T') || line[1] != ' ' || !line[2]) continue;
        if (!fav_grow()) break;
        const char *s = line + 2; char moved[1024];
        if (!exists(s) && relocate(s, moved, sizeof moved)) s = moved;
        snprintf(fav[nfav].path, sizeof fav[nfav].path, "%s", s); fav[nfav].folder = line[0] == 'D'; nfav++;
    }
    fclose(f);
}
int fav_is(const char *path) { for (int i = 0; i < nfav; i++) if (!strcmp(fav[i].path, path)) return 1; return 0; }
int fav_count(void) { return nfav; }
const char *fav_get(int i, int *folder) { if (i < 0 || i >= nfav) return ""; if (folder) *folder = fav[i].folder; return fav[i].path; }
int fav_toggle(const char *path, int folder) {
    for (int i = 0; i < nfav; i++)
        if (!strcmp(fav[i].path, path)) { memmove(&fav[i], &fav[i + 1], sizeof *fav * (size_t)(nfav - i - 1)); nfav--; fav_save(); return 0; }
    if (!fav_grow()) return 0;
    snprintf(fav[nfav].path, sizeof fav[nfav].path, "%s", path); fav[nfav].folder = folder; nfav++;
    fav_save();
    return 1;
}

/* ---- rekordbox XML files opened before (listed under PLAYLISTS) ---- */
#define MAXXML 8
static char xmls[MAXXML][1024];
static int nxml;
void xml_remember(const char *path) {
    int i = 0; while (i < nxml && strcmp(xmls[i], path)) i++;
    if (i == nxml) { if (nxml < MAXXML) nxml++; i = nxml - 1; }
    for (; i > 0; i--) memcpy(xmls[i], xmls[i - 1], sizeof xmls[i]);
    snprintf(xmls[0], sizeof xmls[0], "%s", path);
    char p[1100]; snprintf(p, sizeof p, "%s/rekordbox_xml.txt", data);
    FILE *f = fopen(p, "w"); if (!f) return;
    for (int k = 0; k < nxml; k++) fprintf(f, "%s\n", xmls[k]);
    fclose(f);
}
int xml_count(void) { return nxml; }
const char *xml_get(int i) { return i >= 0 && i < nxml ? xmls[i] : ""; }
static void xml_load(void) {
    nxml = 0;
    char p[1100], line[1100]; snprintf(p, sizeof p, "%s/rekordbox_xml.txt", data);
    FILE *f = fopen(p, "r"); if (!f) return;
    while (nxml < MAXXML && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] && exists(line)) snprintf(xmls[nxml++], sizeof xmls[0], "%s", line);
    }
    fclose(f);
}

void playlist_init(const char *data_dir, const char *music) {
    snprintf(data, sizeof data, "%s", data_dir);
    snprintf(music_root, sizeof music_root, "%s", music ? music : "");
    snprintf(root, sizeof root, "%s/playlists", data_dir);
    plat_mkdir(root);
    char q[1100]; list_file(PREP_LIST, q, sizeof q);
    FILE *f = fopen(q, "a"); if (f) fclose(f);
    scan_lists();
    fav_load();
    xml_load();
}
