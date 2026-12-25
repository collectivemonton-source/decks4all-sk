/* kits.c -- BEATKITS_V1: drum kits by genre for the BEAT tab. GPL-3.0-or-later.
 *
 * A kit is a folder of WAV one-shots: kits/<GENRE>/<KIT>/<anything>.wav, next to the program
 * (the kits that ship with MONOLITH) or in the data folder (the user's own). Each file goes to
 * a track by the words in its name: "Kick 01.wav", "SD_tape.wav", "Open Hat.wav" ...
 * The first file (by name) that fits a track is used; a track with no file keeps the synth voice.
 *
 * All of this runs on the control thread. Decoded sounds are handed to groove.c through an
 * atomic pointer and are never freed (they stay cached), so the audio thread can always finish one. */
#include "od2.h"
#include "plat.h"
#include "../third_party/dr_wav.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define KMAX 1024
#define KSLOTS 8
#define KMAXSEC 6
typedef struct { char *genre, *name, *dir, *file[KSLOTS]; char lab[KSLOTS][32]; GrooveSmp *smp[KSLOTS]; int bad[KSLOTS]; int one; } Kit;      /* one: slot + 1 of a single imported sound (IMPORT_V1), 0 = a kit */
static Kit g_kit[KMAX]; static int g_nkit;
static const char *g_gen[KMAX]; static int g_ngen;
static int g_slot[KSLOTS] = { -1, -1, -1, -1, -1, -1, -1, -1 };      /* the kit each track plays, -1 = synth */
static char g_kpath[1100], g_sdir[1100];

/* ---- which track a file name belongs to -------------------------------- */
static int tok_eq(const char *n, const char *w) {      /* w as a whole word of n (letters only) */
    size_t l = strlen(w);
    for (const char *p = n; (p = strstr(p, w)); p++)
        if ((p == n || !isalpha((unsigned char)p[-1])) && !isalpha((unsigned char)p[l])) return 1;
    return 0;
}
int kits_slot_of(const char *fname) {
    char n[256]; int i = 0;
    for (; fname[i] && i < 255; i++) n[i] = (char)tolower((unsigned char)fname[i]);
    n[i] = 0; char *d = strrchr(n, '.'); if (d) *d = 0;
    #define HAS(w) strstr(n, w)
    static const char *SL[KSLOTS] = { "kick ", "snare ", "clap ", "hat ", "open hat ", "tom ", "cowbell ", "bass " };   /* our own names win outright */
    for (int s = 0; s < KSLOTS; s++) if (!strncmp(n, SL[s], strlen(SL[s]))) return s;
    if (HAS("kick") || tok_eq(n, "bd") || tok_eq(n, "kik")) return 0;
    if (HAS("open") || tok_eq(n, "oh") || tok_eq(n, "ohh")) return 4;
    if (HAS("hat") || tok_eq(n, "hh") || tok_eq(n, "ch") || tok_eq(n, "chh")) return 3;
    if (HAS("snare") || tok_eq(n, "sd") || tok_eq(n, "snr")) return 1;
    if (HAS("clap") || HAS("snap") || tok_eq(n, "cp") || tok_eq(n, "clp")) return 2;
    if (HAS("cowbell") || HAS("perc") || HAS("rim") || HAS("clave") || HAS("conga") || HAS("bongo") || HAS("shaker") || tok_eq(n, "cb") || tok_eq(n, "rs")) return 6;
    if (HAS("tom") || tok_eq(n, "lt") || tok_eq(n, "mt") || tok_eq(n, "ht")) return 5;
    if (HAS("bass") || HAS("808") || tok_eq(n, "sub")) return 7;
    #undef HAS
    return -1;
}
static void label_of(const char *fname, int s, char *b, int n) {
    static const char *SL[KSLOTS] = { "KICK ", "SNARE ", "CLAP ", "HAT ", "OPEN HAT ", "TOM ", "COWBELL ", "BASS " };
    size_t l = strlen(SL[s]);
    if (!strncasecmp(fname, SL[s], l) && fname[l] && fname[l] != '.') fname += l;
    snprintf(b, n, "%s", fname);
    char *d = strrchr(b, '.'); if (d && !strcasecmp(d, ".wav")) *d = 0;
    for (char *p = b; *p; p++) *p = *p == '_' ? ' ' : (char)toupper((unsigned char)*p);
}

/* ---- scan ---------------------------------------------------------------- */
static int cmps(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static int list(const char *dir, char **out, int max, int dirs) {
    DIR *d = opendir(dir); if (!d) return 0;
    int n = 0; struct dirent *e;
    while (n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[3000]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st; if (stat(p, &st) != 0 || (S_ISDIR(st.st_mode) ? 1 : 0) != dirs) continue;
        if (!dirs) { const char *x = strrchr(e->d_name, '.'); if (!x || strcasecmp(x, ".wav")) continue; }
        out[n++] = strdup(e->d_name);
    }
    closedir(d); qsort(out, n, sizeof *out, cmps);
    return n;
}
static void scan_root(const char *root) {
    char *gen[64]; int ng = list(root, gen, 64, 1);
    for (int g = 0; g < ng; g++) {
        char gd[2048]; snprintf(gd, sizeof gd, "%s/%s", root, gen[g]);
        char *kn[KMAX]; int nk = list(gd, kn, KMAX, 1);
        for (int k = 0; k < nk; k++) {
            char kd[2300]; snprintf(kd, sizeof kd, "%s/%s", gd, kn[k]);
            char *fn[512]; int nf = list(kd, fn, 512, 0), any = 0;
            if (g_nkit < KMAX) {
                Kit *q = &g_kit[g_nkit]; memset(q, 0, sizeof *q);
                for (int i = 0; i < nf; i++) {
                    int s = kits_slot_of(fn[i]); if (s < 0 || q->file[s]) continue;
                    q->file[s] = strdup(fn[i]); label_of(fn[i], s, q->lab[s], sizeof q->lab[s]); any = 1;
                }
                if (any) { q->genre = strdup(gen[g]); q->name = strdup(kn[k]); q->dir = strdup(kd); g_nkit++; }
            }
            for (int i = 0; i < nf; i++) free(fn[i]);
            free(kn[k]);
        }
        free(gen[g]);
    }
}

/* ---- sounds ---------------------------------------------------------------- */
static GrooveSmp *load_wav(const char *path) {
    unsigned ch = 0, sr = 0; drwav_uint64 n = 0;
    drwav w; if (!drwav_init_file(&w, path, NULL)) return NULL;
    ch = w.channels; sr = w.sampleRate; n = w.totalPCMFrameCount;
    if (!ch || !sr || !n) { drwav_uninit(&w); return NULL; }
    if (n > (drwav_uint64)sr * KMAXSEC) n = (drwav_uint64)sr * KMAXSEC;      /* one-shots only */
    float *x = malloc((size_t)n * ch * sizeof *x); GrooveSmp *s = malloc(sizeof *s);
    if (!x || !s) { free(x); free(s); drwav_uninit(&w); return NULL; }
    n = drwav_read_pcm_frames_f32(&w, n, x); drwav_uninit(&w);
    float pk = 0;
    for (drwav_uint64 i = 0; i < n; i++) { float v = 0; for (unsigned c = 0; c < ch; c++) v += x[i * ch + c]; x[i] = v / ch; float a = x[i] < 0 ? -x[i] : x[i]; if (a > pk) pk = a; }
    if (n < 16 || pk < 1e-4f) { free(x); free(s); return NULL; }
    if (pk > 1.f || pk < 0.5f) for (drwav_uint64 i = 0; i < n; i++) x[i] *= 0.9f / pk;      /* very quiet or clipped files */
    int fo = (int)(n < 256 ? n / 2 : 128);
    for (int i = 0; i < fo; i++) x[n - 1 - i] *= i / (float)fo;
    s->x = x; s->n = (int)n; s->rate = (float)sr;
    return s;
}
static GrooveSmp *kit_smp(int k, int s) {
    Kit *q = &g_kit[k]; if (!q->file[s] || q->bad[s]) return NULL;
    if (!q->smp[s]) {
        char p[3000]; snprintf(p, sizeof p, "%s/%s", q->dir, q->file[s]);
        q->smp[s] = load_wav(p);
        if (!q->smp[s]) { q->bad[s] = 1; od2_log("kits: can't read %s", p); }
    }
    return q->smp[s];
}

/* ---- IMPORT_V1: the user's own sounds, one per file: data/sounds/<TRACK>/<name>.wav ------ */
static const char *SDIR[KSLOTS] = { "KICK", "SNARE", "CLAP", "HAT", "OPEN HAT", "TOM", "COWBELL", "808 BASS" };
static int add_one(int s, const char *dir, const char *file) {
    if (g_nkit >= KMAX) return -1;
    Kit *q = &g_kit[g_nkit]; memset(q, 0, sizeof *q);
    q->genre = "MY SOUNDS"; q->name = strdup(file); q->dir = strdup(dir); q->file[s] = strdup(file); q->one = s + 1;
    snprintf(q->lab[s], sizeof q->lab[s], "%s", file);
    char *d = strrchr(q->lab[s], '.'); if (d && !strcasecmp(d, ".wav")) *d = 0;
    unsigned char *c = (unsigned char *)q->lab[s], pr = 0;
    for (; *c; pr = *c++) if (*c < 128) *c = (unsigned char)toupper(*c); else if (pr == 0xC3 && *c >= 0xA0 && *c != 0xB7 && *c != 0xBF) *c -= 0x20;   /* a-z and the accented Latin letters */
    return g_nkit++;
}
static void scan_sounds(void) {
    for (int s = 0; s < KSLOTS; s++) {
        char d[1200]; snprintf(d, sizeof d, "%s/%s", g_sdir, SDIR[s]);
        char *fn[512]; int n = list(d, fn, 512, 0);
        for (int i = 0; i < n; i++) { add_one(s, d, fn[i]); free(fn[i]); }
    }
}
/* any audio file MONOLITH plays -> mono 48 kHz, silence at the start cut, at most KMAXSEC, peak 0.9 */
static GrooveSmp *load_any(const char *path, int *cut) {
    Decoder *d = decoder_open(path, 48000); if (!d) return NULL;
    int max = 48000 * KMAXSEC, n = 0, in = 0, r; int16_t b[2 * 4096];
    float *x = malloc(sizeof(float) * max); GrooveSmp *s = malloc(sizeof *s);
    if (cut) *cut = 0;
    while (x && s && in < 48000 * 60 && (r = decoder_read(d, b, 4096)) > 0) {      /* a sound may start late, but not after a minute */
        in += r;
        for (int i = 0; i < r; i++) {
            float v = (b[2 * i] + b[2 * i + 1]) / 65536.f;
            if (!n && v < 0.004f && v > -0.004f) continue;
            if (n < max) x[n++] = v; else { if (cut) *cut = 1; break; }
        }
        if (n >= max && cut && *cut) break;
    }
    decoder_close(d);
    float pk = 0; for (int i = 0; x && i < n; i++) { float a = x[i] < 0 ? -x[i] : x[i]; if (a > pk) pk = a; }
    if (n < 16 || pk < 1e-3f) { free(x); free(s); return NULL; }
    for (int i = 0; i < n; i++) x[i] *= 0.9f / pk;
    int fi = n < 64 ? n / 4 : 16, fo = n < 4096 ? n / 4 : 1024;
    for (int i = 0; i < fi; i++) x[i] *= i / (float)fi;
    for (int i = 0; i < fo; i++) x[n - 1 - i] *= i / (float)fo;
    s->x = x; s->n = n; s->rate = 48000;
    return s;
}
/* listening before importing: the file sits in the track without being saved. An old one is freed
 * only long after it was replaced: by then no voice can still be reading it (6 s, an octave down = 12 s). */
static struct { GrooveSmp *s; time_t at; } g_old[64];
static GrooveSmp *g_pv; static int g_pvs = -1; static char g_pvp[1100]; static int g_pvcut;
static void pv_retire(void) {
    time_t now = time(NULL);
    for (int i = 0; i < 64; i++) if (g_old[i].s && now - g_old[i].at > 30) { free(g_old[i].s->x); free(g_old[i].s); g_old[i].s = NULL; }
    if (g_pv) for (int i = 0; i < 64; i++) if (!g_old[i].s) { g_old[i].s = g_pv; g_old[i].at = now; break; }   /* table full: it is just kept */
    g_pv = NULL;
}
static int wav_write(const char *p, const GrooveSmp *s) {
    FILE *f = fopen(p, "wb"); if (!f) return 0;
    uint32_t dl = (uint32_t)s->n * 2, v; uint16_t w; int ok = 1;
    #define W4(a) (v = (a), ok &= fwrite(&v, 4, 1, f) == 1)
    #define W2(a) (w = (a), ok &= fwrite(&w, 2, 1, f) == 1)
    ok &= fwrite("RIFF", 4, 1, f) == 1; W4(36 + dl); ok &= fwrite("WAVEfmt ", 8, 1, f) == 1;
    W4(16); W2(1); W2(1); W4(48000); W4(96000); W2(2); W2(16); ok &= fwrite("data", 4, 1, f) == 1; W4(dl);
    for (int i = 0; i < s->n && ok; i++) W2((uint16_t)(int16_t)(s->x[i] * 32767.f));
    #undef W4
    #undef W2
    if (fclose(f)) ok = 0;
    if (!ok) remove(p);
    return ok;
}

/* ---- the choice, kept in data/beat_kit.txt --------------------------------- */
static void save(void) {
    if (!g_kpath[0]) return;
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", g_kpath);
    FILE *f = fopen(tmp, "w"); if (!f) return;
    for (int s = 0; s < KSLOTS; s++) if (g_slot[s] >= 0) fprintf(f, "%d\t%s\t%s\n", s, g_kit[g_slot[s]].genre, g_kit[g_slot[s]].name);
    fclose(f); plat_replace_file(tmp, g_kpath);
}
static int find(const char *genre, const char *name, int s) {
    for (int i = 0; i < g_nkit; i++) if ((!g_kit[i].one || g_kit[i].one == s + 1) && !strcasecmp(g_kit[i].genre, genre) && !strcasecmp(g_kit[i].name, name)) return i;
    return -1;
}
static int set_slot(int s, int k) {
    GrooveSmp *w = k >= 0 && k < g_nkit ? kit_smp(k, s) : NULL;
    g_slot[s] = w ? k : -1;
    groove_sample_set(s, w);
    return w != NULL;
}

int kits_try(int s, const char *path) {         /* hear a file in track s; 0 = can't read it, 2 = longer than KMAXSEC, cut */
    if (s < 0 || s >= KSLOTS) return 0;
    int cut; GrooveSmp *n = load_any(path, &cut); if (!n) return 0;
    if (g_pvs >= 0 && g_pvs != s) kits_try_end();
    groove_sample_set(s, n); pv_retire();
    g_pv = n; g_pvs = s; g_pvcut = cut; snprintf(g_pvp, sizeof g_pvp, "%s", path);
    return cut ? 2 : 1;
}
void kits_try_end(void) {                       /* back to the track's own sound */
    if (g_pvs < 0) return;
    int s = g_pvs; g_pvs = -1; groove_sample_set(s, g_slot[s] >= 0 ? kit_smp(g_slot[s], s) : NULL); pv_retire();
}
int kits_import(void) {                         /* keep the file being heard: copy it to data/sounds and load it */
    if (g_pvs < 0 || !g_pv || !g_sdir[0] || g_nkit >= KMAX) return 0;
    int s = g_pvs; char d[1200], b[80], f[100], p[1400];
    plat_mkdir(g_sdir); snprintf(d, sizeof d, "%s/%s", g_sdir, SDIR[s]); plat_mkdir(d);
    const char *q = g_pvp; for (const char *c = g_pvp; *c; c++) if (*c == '/' || *c == '\\') q = c + 1;
    snprintf(b, sizeof b, "%.79s", q); char *e = strrchr(b, '.'); if (e && e != b) *e = 0;
    size_t l = strlen(b); if (l > 26) { l = 26; while (l > 0 && ((unsigned char)b[l] & 0xC0) == 0x80) l--; b[l] = 0; }      /* never half a UTF-8 letter */
    while (l && (b[l - 1] == ' ' || b[l - 1] == '.')) b[--l] = 0;
    if (!l) snprintf(b, sizeof b, "SOUND");
    struct stat st;
    for (int i = 1; ; i++) {
        if (i == 1) snprintf(f, sizeof f, "%s.wav", b); else snprintf(f, sizeof f, "%s %d.wav", b, i);
        snprintf(p, sizeof p, "%s/%s", d, f); if (stat(p, &st) != 0) break;
        if (i > 999) return 0;
    }
    if (!wav_write(p, g_pv)) return 0;
    int k = add_one(s, d, f); if (k < 0) return 0;
    if (!set_slot(s, k)) return 0;
    g_pvs = -1; pv_retire(); save();
    od2_log("kits: imported %s", p);
    return 1;
}

/* the audio device was reopened: groove_init starts from zero, put the sounds back */
void kits_reapply(void) { for (int s = 0; s < KSLOTS; s++) if (g_slot[s] >= 0) groove_sample_set(s, kit_smp(g_slot[s], s)); }

/* ---- API ------------------------------------------------------------------- */
void kits_init(const char *base, const char *data) {
    char p[1100];
    snprintf(p, sizeof p, "%s/kits", base && *base ? base : "."); scan_root(p);
    int shipped = g_nkit;
    if (data && *data) { snprintf(p, sizeof p, "%s/kits", data); scan_root(p); snprintf(g_kpath, sizeof g_kpath, "%s/beat_kit.txt", data); }
    if (data && *data) { snprintf(g_sdir, sizeof g_sdir, "%s/sounds", data); scan_sounds(); }
    for (int i = 0; i < g_nkit; i++) {
        if (g_kit[i].one) continue;
        int seen = 0; for (int g = 0; g < g_ngen; g++) if (!strcasecmp(g_gen[g], g_kit[i].genre)) { seen = 1; g_kit[i].genre = (char *)g_gen[g]; }
        if (!seen) g_gen[g_ngen++] = g_kit[i].genre;
    }
    FILE *f = g_kpath[0] ? fopen(g_kpath, "r") : NULL;
    if (f) {
        char l[600];
        while (fgets(l, sizeof l, f)) {
            l[strcspn(l, "\r\n")] = 0;
            char *a = strchr(l, '\t'), *b = a ? strchr(a + 1, '\t') : NULL; if (!b) continue;
            *a = *b = 0; int s = atoi(l), k = s >= 0 ? find(a + 1, b + 1, s) : -1;
            if (s >= 0 && s < KSLOTS && k >= 0) set_slot(s, k);
        }
        fclose(f);
    }
    od2_log("kits: %d kits (%d shipped) in %d genres", kits_count(), shipped, g_ngen);
}
int  kits_count(void) { int n = 0; for (int i = 0; i < g_nkit; i++) n += !g_kit[i].one; return n; }
int  kits_total(void) { return g_nkit; }
int  kits_mine(int k) { return k >= 0 && k < g_nkit && g_kit[k].one; }
int  kits_genres(void) { return g_ngen; }
const char *kits_genre_name(int g) { return g >= 0 && g < g_ngen ? g_gen[g] : ""; }
int  kits_in_genre(int g) { int n = 0; for (int i = 0; i < g_nkit; i++) n += g_kit[i].genre == g_gen[g]; return n; }
int  kits_at(int g, int i) { for (int k = 0; k < g_nkit; k++) if (g_kit[k].genre == g_gen[g] && i-- == 0) return k; return -1; }
const char *kits_name(int k) { return k >= 0 && k < g_nkit ? g_kit[k].one ? "MY SOUNDS" : g_kit[k].name : ""; }
const char *kits_genre_of(int k) { return k >= 0 && k < g_nkit ? g_kit[k].genre : ""; }
int  kits_sounds(int k) { int n = 0; if (k >= 0 && k < g_nkit) for (int s = 0; s < KSLOTS; s++) n += g_kit[k].file[s] != NULL; return n; }
int  kits_slot(int s) { return s >= 0 && s < KSLOTS ? g_slot[s] : -1; }
const char *kits_slot_label(int s) { int k = kits_slot(s); return k >= 0 ? g_kit[k].lab[s] : "SYNTH"; }
/* the kit all tracks play, -1 = the synth everywhere, -2 = a mix */
int kits_current(void) {
    int k = -1; for (int s = 0; s < KSLOTS; s++) if (g_slot[s] >= 0) { k = g_slot[s]; break; }
    for (int s = 0; s < KSLOTS; s++) if (g_slot[s] != k && (k < 0 || (g_kit[k].file[s] && !g_kit[k].bad[s]))) return -2;
    return k;
}
int  kits_has(int k, int s) { return k >= 0 && k < g_nkit && s >= 0 && s < KSLOTS && g_kit[k].file[s] && !g_kit[k].bad[s]; }
const char *kits_label(int k, int s) { return kits_has(k, s) ? g_kit[k].lab[s] : "SYNTH"; }
int kits_set(int s, int k) {                    /* one track takes its sound from kit k; -1 = the synth voice. An unreadable file changes nothing */
    if (s < 0 || s >= KSLOTS || k >= g_nkit || (k >= 0 && !kit_smp(k, s))) return 0;
    set_slot(s, k); save(); return 1;
}
int kits_load(int k) {                          /* -1 = back to the synth voices */
    if (k >= g_nkit) return 0;
    int n = 0; for (int s = 0; s < KSLOTS; s++) { groove_sample_set(s, NULL); n += set_slot(s, k); }   /* a whole kit starts clean: PITCH 0, DECAY 100 */
    save(); return k < 0 || n > 0;
}
void kits_step(int s, int d) {                  /* the next / previous sound for one track, through every kit and the synth */
    if (s < 0 || s >= KSLOTS) return;
    int k = g_slot[s];
    for (int i = 0; i <= g_nkit; i++) {
        k += d; if (k >= g_nkit) k = -1; if (k < -1) k = g_nkit - 1;
        if (k < 0 || kit_smp(k, s)) break;
    }
    set_slot(s, k); save();
}
int kits_load_name(const char *id) {            /* "GENRE/KIT", for the test script */
    char b[300]; snprintf(b, sizeof b, "%s", id); char *p = strchr(b, '/'); if (!p) return 0;
    *p = 0; int k = find(b, p + 1, -1); return k >= 0 && kits_load(k);
}
