/* MONOLITH visual engine (MONOLITH_V1)
 *
 * The "visual synthesizer" behind MONOLITH DJ: an image slideshow per deck,
 * glitched by the music and by the DJ controls themselves. Nothing here needs
 * a new control: every input is deck state the player already has.
 *
 *   EQ LOW  -> warp (rows bend)          EQ MID  -> saturation
 *   EQ HIGH -> LED pixel size            kick    -> zoom pulse + RGB split
 *   LPF     -> blur                      HPF     -> posterize / contrast
 *   ECHO / REVERB -> trails              ROLL / loop -> stutter (frame hold)
 *   GATE    -> datamosh blocks           CRUSH   -> big pixels
 *   FLANGER -> swinging RGB split        NOISE   -> tear lines
 *   crossfader + channel faders -> mix of deck A / deck B images
 *   hot cue N -> jumps to image N        every 4 bars -> next image
 *   stem mutes switch their modifier off (DRM kick, BAS warp, VOC split, INS colour)
 *
 * Software rendering at 384x216, scaled up with nearest filtering (the LED
 * look) so it runs on the cheapest handheld as well as on the Ally.
 * Images: <exe>/monolith/images, <data>/monolith/images, ./monolith/images
 * (.jpg / .png). With none, a generated plasma stands in.
 */
#include "od2.h"
#include "room.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
#include "../third_party/stb_image_write.h"   /* PASTE_V2: the real prototype (stride is ptrdiff_t: an int here broke it on Windows x64) */

#define MW 384
#define MH 216
#define MAXIMG 128
#define PDBG(...) do { if (getenv("OD2_PASTE_DEBUG")) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fflush(stderr); } } while (0)

extern unsigned char *stbi_load_from_memory(const unsigned char *buf, int len, int *x, int *y, int *comp, int req);
extern void stbi_image_free(void *p);

typedef struct { uint32_t px[MW * MH]; } Img;

static Img   *g_img[MAXIMG];
static int    g_nimg;
static uint32_t g_out[MW * MH], g_prev[MW * MH], g_hold[MW * MH], g_lay[2][MW * MH];
static int    g_ready;
static float  g_t;
static int    g_idx[2] = { 0, 0 };
static long   g_seg[2] = { -1, -1 };
static int    g_auto = 1;           /* PICK_V1: images rotate every 4 bars; off = stay on the picked one */
static int    g_jumps[2] = { -1, -1 };
static double g_hold_beat = -1;
static int    g_mv[(MW / 8) * (MH / 8)][2];
static uint32_t g_rng = 0x12345678u;
static char   g_dir[1024];
static char  *g_names[MAXIMG];      /* RELOAD_V1: file name of each loaded image (NULL = plasma) */
static int    g_plasma;             /* the images are the generated plasma */
static char   g_cand[3][1200];      /* folders looked at for images */
static int    g_atl_dirty;
MonoState g_mono;

/* TOUCH_V1: a touched fader overrides its modifier. Held while the finger is
 * down; after release it stays 2 bars, then glides back to its source over
 * 1 bar. A locked fader stays until unlocked. */
static float g_bpm_now = 120;
static float ov(int i, float natural) {
    MonoState *g = &g_mono;
    if (g->held[i] || g->lock[i]) return g->ovr[i];
    if (g->rel_at[i] <= 0) return natural;
    double bar = 4 * 60.0 / (g_bpm_now > 40 ? g_bpm_now : 120);
    double el = now_seconds() - g->rel_at[i];
    if (el < 2 * bar) return g->ovr[i];
    if (el < 3 * bar) { float a = (float)((el - 2 * bar) / bar); return g->ovr[i] * (1 - a) + natural * a; }
    g->rel_at[i] = 0; return natural;
}
int mono_overridden(int i) { return g_mono.held[i] || g_mono.lock[i] || g_mono.rel_at[i] > 0; }

static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static float frand(void) { return (rnd() & 0xffffff) / 16777216.0f; }
static inline int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
#define R_(c) ((int)((c) >> 16 & 255))
#define G_(c) ((int)((c) >> 8 & 255))
#define B_(c) ((int)((c) & 255))
#define RGB_(r, g, b) (0xff000000u | (uint32_t)(r) << 16 | (uint32_t)(g) << 8 | (uint32_t)(b))

/* ---- images ---------------------------------------------------------------- */
static unsigned char *slurp(const char *p, int *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(f); return NULL; }
    unsigned char *b = malloc(sz);
    if (b && fread(b, 1, sz, f) != (size_t)sz) { free(b); b = NULL; }
    fclose(f); *n = (int)sz; return b;
}
static void load_one(const char *path) {
    if (g_nimg >= MAXIMG) return;
    int n = 0; unsigned char *f = slurp(path, &n); if (!f) return;
    int w, h, c; unsigned char *p = stbi_load_from_memory(f, n, &w, &h, &c, 3); free(f);
    if (!p) return;
    Img *im = malloc(sizeof *im); if (!im) { stbi_image_free(p); return; }
    /* cover fit, box-averaged */
    float s = fmaxf((float)MW / w, (float)MH / h);
    float ox = (w - MW / s) / 2, oy = (h - MH / s) / 2;
    int step = (int)(1 / s); if (step < 1) step = 1;
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
        int sx = (int)(ox + x / s), sy = (int)(oy + y / s), r = 0, g = 0, b = 0, k = 0;
        for (int j = 0; j < step; j += (step > 4 ? step / 4 : 1)) for (int i = 0; i < step; i += (step > 4 ? step / 4 : 1)) {
            int xx = clampi(sx + i, 0, w - 1), yy = clampi(sy + j, 0, h - 1);
            const unsigned char *q = p + (yy * w + xx) * 3; r += q[0]; g += q[1]; b += q[2]; k++;
        }
        im->px[y * MW + x] = RGB_(r / k, g / k, b / k);
    }
    stbi_image_free(p);
    g_img[g_nimg++] = im;
}
static int cmpstr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int load_dir(const char *dir) {
    DIR *d = opendir(dir); if (!d) return 0;
    char *names[256]; int n = 0; struct dirent *e;
    while ((e = readdir(d)) && n < 256) {
        const char *x = strrchr(e->d_name, '.'); if (!x) continue;
        if (!SDL_strcasecmp(x, ".jpg") || !SDL_strcasecmp(x, ".jpeg") || !SDL_strcasecmp(x, ".png")) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof *names, cmpstr);
    for (int i = 0; i < n; i++) {
        char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        int before = g_nimg; load_one(p);
        if (g_nimg > before) g_names[g_nimg - 1] = names[i]; else free(names[i]);
    }
    if (g_nimg) snprintf(g_dir, sizeof g_dir, "%s", dir);
    return g_nimg;
}
static void plasma(void) {           /* fallback: a few generated plasma frames in the MONOLITH palette */
    for (int k = 0; k < 4 && g_nimg < MAXIMG; k++) {
        Img *im = malloc(sizeof *im); if (!im) return;
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
            float v = sinf(x * 0.031f + k) + sinf(y * 0.043f - k * 1.7f) + sinf((x + y) * 0.021f + k * 0.6f)
                    + sinf(sqrtf((float)((x - 190) * (x - 190) + (y - 100) * (y - 100))) * 0.05f);
            float a = (v + 4) / 8;
            int r = (int)(255 * clampf(1.6f * a, 0, 1)), g = (int)(255 * clampf(1.4f * a - 0.6f, 0, 1) * 0.6f),
                b = (int)(255 * clampf(1.2f - 1.8f * fabsf(a - 0.45f), 0, 1) * 0.8f);
            im->px[y * MW + x] = RGB_(r, g, b);
        }
        g_img[g_nimg++] = im;
    }
    snprintf(g_dir, sizeof g_dir, "(plasma)"); g_plasma = 1;
}
/* RELOAD_V1: new pictures dropped in the folder while MONOLITH runs come in on
 * their own: the folder is looked at every 3 s, one new picture is read per frame. */
static double g_rescan_next;
static void mono_rescan(double now) {
    if (room_guest()) return;                          /* ROOM_V1 */
    static char *pend[256]; static int np, pi; static char pdir[1200];
    if (pi < np) {                                   /* read one pending picture */
        char p[2048]; snprintf(p, sizeof p, "%s/%s", pdir, pend[pi]);
        if (g_plasma) { for (int i = 0; i < g_nimg; i++) free(g_img[i]); g_nimg = 0; g_plasma = 0; g_idx[0] = g_idx[1] = 0; snprintf(g_dir, sizeof g_dir, "%s", pdir); }
        int before = g_nimg; PDBG("rescan: loading %s", p); load_one(p); PDBG("rescan: loaded %d", g_nimg);
        if (g_nimg > before) { g_names[g_nimg - 1] = pend[pi]; g_atl_dirty = 1; od2_log("monolith: new image %s", pend[pi]); }
        else free(pend[pi]);
        pend[pi++] = NULL;
        return;
    }
    if (now < g_rescan_next) return;
    g_rescan_next = now + 3;
    np = pi = 0;
    for (int c = 0; c < 3 && !np; c++) {
        const char *dir = g_plasma ? g_cand[c] : g_dir;
        if (!dir[0]) continue;
        DIR *d = opendir(dir); if (!d) { if (!g_plasma) break; continue; }
        struct dirent *e;
        while ((e = readdir(d)) && np < 256 && g_nimg + np < MAXIMG) {
            const char *x = strrchr(e->d_name, '.'); if (!x) continue;
            if (SDL_strcasecmp(x, ".jpg") && SDL_strcasecmp(x, ".jpeg") && SDL_strcasecmp(x, ".png")) continue;
            int have = 0;
            for (int i = 0; i < g_nimg && !have; i++) if (g_names[i] && !strcmp(g_names[i], e->d_name)) have = 1;
            if (!have) pend[np++] = strdup(e->d_name);
        }
        closedir(d);
        if (np) { snprintf(pdir, sizeof pdir, "%s", dir); qsort(pend, np, sizeof *pend, cmpstr); }
        if (!g_plasma) break;
    }
}
/* PASTE_V1: Ctrl+V / the PASTE tile: the picture on the clipboard (copied image,
 * or image files copied in Explorer, or a path as text) goes into the images
 * folder and comes in with the next rescan. */
static int img_ext(const char *s) {
    const char *x = strrchr(s, '.');
    return x && (!SDL_strcasecmp(x, ".png") || !SDL_strcasecmp(x, ".jpg") || !SDL_strcasecmp(x, ".jpeg"));
}
static int sh_paste(char *msg, size_t n);   /* SHADER_V1 */
int mono_paste(char *msg, size_t n) {
    if (sh_paste(msg, n)) return 1;
    const char *dir = !g_plasma && g_dir[0] ? g_dir : g_cand[0][0] ? g_cand[0] : g_cand[1];
    char stamp[64]; time_t t = time(NULL); struct tm *tm = localtime(&t);
    strftime(stamp, sizeof stamp, "PASTE_%Y%m%d_%H%M%S", tm);
    int added = 0;
#ifdef _WIN32
    CreateDirectoryA(dir, NULL);   /* parent may be missing; best effort */
    PDBG("paste: dir %s", dir);
    if (!OpenClipboard(NULL)) { snprintf(msg, n, "CLIPBOARD BUSY, TRY AGAIN"); return 0; }
    if (IsClipboardFormatAvailable(CF_HDROP)) {
        HDROP h = (HDROP)GetClipboardData(CF_HDROP);
        UINT cnt = h ? DragQueryFileA(h, 0xFFFFFFFF, NULL, 0) : 0;
        for (UINT i = 0; i < cnt; i++) {
            char src[MAX_PATH], dst[1400];
            if (!DragQueryFileA(h, i, src, MAX_PATH) || !img_ext(src)) continue;
            snprintf(dst, sizeof dst, "%s/%s_%u%s", dir, stamp, i, strrchr(src, '.'));
            if (CopyFileA(src, dst, TRUE)) added++;
        }
    } else if (IsClipboardFormatAvailable(CF_DIB)) {
        HGLOBAL g = GetClipboardData(CF_DIB);
        const BITMAPINFOHEADER *bi = g ? (const BITMAPINFOHEADER *)GlobalLock(g) : NULL;
        PDBG("paste: dib %p size %u w %d h %d bpp %d comp %d", (void *)bi, bi ? (unsigned)GlobalSize(g) : 0, bi ? (int)bi->biWidth : 0, bi ? (int)bi->biHeight : 0, bi ? bi->biBitCount : 0, bi ? (int)bi->biCompression : 0);
        if (bi && (bi->biBitCount == 24 || bi->biBitCount == 32) && (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS)) {
            int w = bi->biWidth, h = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight, bpp = bi->biBitCount / 8;
            const unsigned char *px = (const unsigned char *)bi + bi->biSize + (bi->biCompression == BI_BITFIELDS && bi->biSize == 40 ? 12 : 0) + bi->biClrUsed * 4;
            int stride = ((w * bi->biBitCount + 31) / 32) * 4;
            unsigned char *rgb = (w > 0 && h > 0 && w < 20000 && h < 20000) ? malloc((size_t)w * h * 3) : NULL;
            if (rgb) {
                for (int y = 0; y < h; y++) {
                    const unsigned char *row = px + (size_t)(bi->biHeight > 0 ? h - 1 - y : y) * stride;
                    for (int x = 0; x < w; x++) { rgb[(y * w + x) * 3] = row[x * bpp + 2]; rgb[(y * w + x) * 3 + 1] = row[x * bpp + 1]; rgb[(y * w + x) * 3 + 2] = row[x * bpp]; }
                }
                char dst[1400]; snprintf(dst, sizeof dst, "%s/%s.png", dir, stamp);
                PDBG("paste: converted, writing %s", dst);
                if (stbi_write_png(dst, w, h, 3, rgb, (ptrdiff_t)w * 3)) added++;
                PDBG("paste: written %d", added);
                free(rgb);
                PDBG("paste: freed");
            }
        }
        if (bi) GlobalUnlock(g);
    } else if (IsClipboardFormatAvailable(CF_TEXT)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        const char *s = g ? (const char *)GlobalLock(g) : NULL;
        if (s) {
            char src[1024]; snprintf(src, sizeof src, "%s", s); GlobalUnlock(g);
            char *e = src + strlen(src); while (e > src && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '"')) *--e = 0;
            char *b = src; if (*b == '"') b++;
            char dst[1400];
            if (img_ext(b)) { snprintf(dst, sizeof dst, "%s/%s%s", dir, stamp, strrchr(b, '.')); if (CopyFileA(b, dst, TRUE)) added++; }
        }
    }
    PDBG("paste: closing clipboard");
    CloseClipboard();
    PDBG("paste: closed");
#else
    (void)dir;
#endif
    if (added) { g_rescan_next = 0; snprintf(msg, n, "PASTED %d IMAGE%s", added, added > 1 ? "S" : ""); }
    else snprintf(msg, n, "NO IMAGE ON THE CLIPBOARD (copy a picture or a .png / .jpg file)");
    return added;
}
static void sh_init(const char *data_dir);   /* SHADER_V1, in monolith_shader.inc */
static void stack_load(const char *dir);   /* STACK_V1, in monolith_stack.inc */
void mono_init(const char *data_dir) {
    if (g_ready) return;
    g_ready = 1;
    g_mono.on = getenv("OD2_MONO") ? atoi(getenv("OD2_MONO")) : 1;
    g_mono.drag = -1;
    sh_init(data_dir);
    stack_load(data_dir && *data_dir ? data_dir : ".");   /* STACK_V1 */
    const char *base = SDL_GetBasePath();
    if (base) { snprintf(g_cand[0], sizeof g_cand[0], "%smonolith/images", base); SDL_free((void *)base); }
    if (data_dir && *data_dir) snprintf(g_cand[1], sizeof g_cand[1], "%s/monolith/images", data_dir);
    snprintf(g_cand[2], sizeof g_cand[2], "monolith/images");
    if (g_cand[0][0] && load_dir(g_cand[0])) goto done;
    if (g_cand[1][0] && load_dir(g_cand[1])) goto done;
    if (load_dir(g_cand[2])) goto done;
    plasma();
done:
    g_idx[1] = g_nimg > 1 ? g_nimg / 2 : 0;
    for (int i = 0; i < (MW / 8) * (MH / 8); i++) { g_mv[i][0] = (int)(rnd() % 9) - 4; g_mv[i][1] = (int)(rnd() % 5) - 2; }
}
const char *mono_image_dir(void) { return g_dir; }
/* PICK_V1: trigger an image by touch (both decks show it), auto rotation on / off */
static void looks_track(int img);
/* IMGDEL_V1: the X on a VISUAL thumbnail. The file goes to images/_removed (never deleted),
 * so UNDO (or moving it back by hand) brings it in again with the next rescan. */
static char g_img_removed[1200];
static int g_look_cur;   /* defined with LOOKS_V1 below */
int mono_image_remove(int i) {
    if (g_plasma || i < 0 || i >= g_nimg || g_nimg <= 1 || !g_names[i]) return 0;
    char src[2400], dd[1300], dst[2600];
    snprintf(src, sizeof src, "%s/%s", g_dir, g_names[i]); snprintf(dd, sizeof dd, "%s/_removed", g_dir);
    snprintf(dst, sizeof dst, "%s/%s", dd, g_names[i]);
#ifdef _WIN32
    CreateDirectoryA(dd, NULL);
    if (!MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING)) return 0;
#else
    mkdir(dd, 0755); if (rename(src, dst)) return 0;
#endif
    snprintf(g_img_removed, sizeof g_img_removed, "%s", g_names[i]);
    od2_log("monolith: image %s moved to _removed", g_names[i]);
    free(g_img[i]); free(g_names[i]);
    for (int k = i; k < g_nimg - 1; k++) { g_img[k] = g_img[k + 1]; g_names[k] = g_names[k + 1]; }
    g_nimg--; g_img[g_nimg] = NULL; g_names[g_nimg] = NULL;
    for (int k = 0; k < 2; k++) { if (g_idx[k] > i) g_idx[k]--; if (g_idx[k] >= g_nimg) g_idx[k] = 0; }
    g_look_cur = -1; g_atl_dirty = 1;
    return 1;
}
int mono_image_undo(void) {
    if (!g_img_removed[0]) return 0;
    char src[2600], dst[2400];
    snprintf(src, sizeof src, "%s/_removed/%s", g_dir, g_img_removed); snprintf(dst, sizeof dst, "%s/%s", g_dir, g_img_removed);
#ifdef _WIN32
    if (!MoveFileExA(src, dst, 0)) return 0;
#else
    if (rename(src, dst)) return 0;
#endif
    g_img_removed[0] = 0; g_rescan_next = 0; return 1;    /* comes back with the next rescan */
}
void mono_pick(int i) { if (i < 0 || i >= g_nimg) return; mono_sh_pick(-1); g_idx[0] = g_idx[1] = i; if (!g_plasma) looks_track(i); }
int  mono_auto(void) { return g_auto; }
void mono_auto_toggle(void) { g_auto = !g_auto; }
/* ROOM_V1: a guest looks at the host's images; its own wait here */
static struct { Img *img[MAXIMG]; char *names[MAXIMG], dir[1024]; int n, plasma, idx[2], on; } g_mine;
int mono_room_nimg(void) { return g_nimg; }
unsigned mono_room_imgsig(void) { unsigned h = (unsigned)g_nimg; for (int i = 0; i < g_nimg; i++) h = h * 16777619u ^ (unsigned)((uintptr_t)g_img[i] >> 4); return h; }
const uint32_t *mono_room_px(int i) { return g_img[i]->px; }
int  mono_room_idx(int k) { return g_idx[k]; }
void mono_room_idx_set(int k, int i) { g_idx[k] = i < 0 ? 0 : room_guest() ? i : i % (g_nimg ? g_nimg : 1); }
void mono_room_auto_set(int on) { g_auto = on; }
void mono_room_images(uint32_t **px, int n) {
    if (px && !g_mine.on) {
        memcpy(g_mine.img, g_img, sizeof g_img); memcpy(g_mine.names, g_names, sizeof g_names); memcpy(g_mine.dir, g_dir, sizeof g_dir);
        g_mine.n = g_nimg; g_mine.plasma = g_plasma; g_mine.on = 1;
    }
    if (px) { memset(g_names, 0, sizeof g_names); for (int i = 0; i < n; i++) g_img[i] = (Img *)px[i]; g_nimg = n; g_plasma = 1; g_atl_dirty = 1; return; }
    if (!g_mine.on) return;
    memcpy(g_img, g_mine.img, sizeof g_img); memcpy(g_names, g_mine.names, sizeof g_names); memcpy(g_dir, g_mine.dir, sizeof g_dir);
    g_nimg = g_mine.n; g_plasma = g_mine.plasma; g_mine.on = 0; g_atl_dirty = 1;
}
int  mono_current(void) { return g_mono.mods.img - 1; }
/* thumbnails of all images in one texture (THW x THH each, 8 per row), per renderer */
#define THW 96
#define THH 54
static SDL_Renderer *g_atl_r; static SDL_Texture *g_atl;
void mono_thumb(SDL_Renderer *r, int i, int x, int y, int w, int h) {
    if (i < 0 || i >= g_nimg) return;
    if (g_atl_dirty && g_atl) { SDL_DestroyTexture(g_atl); g_atl = NULL; }
    g_atl_dirty = 0;
    if (g_atl_r != r) { if (g_atl) SDL_DestroyTexture(g_atl); g_atl = NULL; g_atl_r = r; }
    if (!g_atl) {
        int rows = (g_nimg + 7) / 8;
        uint32_t *a = calloc((size_t)8 * THW * rows * THH, 4); if (!a) return;
        for (int k = 0; k < g_nimg; k++) {
            int ox = (k % 8) * THW, oy = (k / 8) * THH;
            for (int yy = 0; yy < THH; yy++) for (int xx = 0; xx < THW; xx++)
                a[(oy + yy) * 8 * THW + ox + xx] = g_img[k]->px[(yy * MH / THH) * MW + xx * MW / THW] | 0xFF000000u;
        }
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        g_atl = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 8 * THW, rows * THH);
        if (g_atl) SDL_UpdateTexture(g_atl, NULL, a, 8 * THW * 4);
        free(a);
        if (!g_atl) return;
    }
    SDL_Rect s = { (i % 8) * THW, (i / 8) * THH, THW, THH }, d = { x, y, w, h };
    SDL_RenderCopy(r, g_atl, &s, &d);
}
int mono_image_count(void) { return g_nimg; }

/* ---- per-deck inputs -------------------------------------------------------- */
typedef struct {
    int live, playing;
    double beat;                     /* beats since the grid's first beat */
    float low, mid, high, kick;      /* band levels now, 0..1 */
    float w;                         /* weight in the mix */
} DeckIn;

static float band_at(const Track *t, double sec, int band) {
    if (!t || !t->wave) return 0;
    int cols = atomic_load(&((Track *)t)->wave_cols);
    int c = (int)(sec * WAVE_CPS);
    if (c < 0 || c >= cols) return 0;
    float g = t->wave_gain > 0 ? t->wave_gain : 1;
    return clampf(t->wave[c * NBANDS + band] * g / 255.0f, 0, 1);
}

static void read_deck(int k, double now, DeckIn *o) {
    const Deck *d = &g_eng.deck[k];
    memset(o, 0, sizeof *o);
    const Track *t = d->track;
    if (!t) return;
    o->live = 1; o->playing = d->playing;
    double sec = deck_display_pos(k, now) / t->rate;
    double bpm = t->bpm > 40 ? t->bpm : 120;
    o->beat = (sec - t->first_beat) * bpm / 60.0;
    o->low = band_at(t, sec, BAND_LOW); o->mid = band_at(t, sec, BAND_MID); o->high = band_at(t, sec, BAND_HIGH);
    /* kick: low band against its recent average */
    float avg = 0; for (int i = 1; i <= 30; i++) avg += band_at(t, sec - i / WAVE_CPS, BAND_LOW); avg /= 30;
    o->kick = clampf((o->low - avg * 0.92f) * 4.0f, 0, 1);
    if (!d->playing) o->kick = 0;
    if (t->stem && d->stem_mute[STEM_DRM]) o->kick = 0;
}

#include "monolith_shader.inc"
/* ---- LAYERS_V1 -> STACK_V1: the six MONOLITH FX are now engines of the layer stack ---- */
static const char *LNAME[MONO_NLAYER] = { "KALEIDO", "MIRROR", "THERMAL", "FEEDBACK", "INVERT", "HUE" };
static uint32_t g_fb[MW * MH], g_ltmp[MW * MH];
/* PAR_V1: rows of a frame shared between a few threads (phones have many slow cores). fn(from, to, ctx); step: rows that go together */
#define PAR_MAX 4
typedef void (*ParFn)(int, int, void *);
static struct { SDL_sem *go[PAR_MAX], *done; ParFn fn; void *ctx; int rows, step, n; _Atomic int next; } g_par;
static void par_work(void) {
    int chunk = g_par.rows / (g_par.n * 4); chunk = (chunk / g_par.step + 1) * g_par.step;
    for (;;) { int a = atomic_fetch_add(&g_par.next, chunk); if (a >= g_par.rows) return; g_par.fn(a, a + chunk < g_par.rows ? a + chunk : g_par.rows, g_par.ctx); }
}
static int SDLCALL par_thread(void *v) { int i = (int)(intptr_t)v; for (;;) { SDL_SemWait(g_par.go[i]); par_work(); SDL_SemPost(g_par.done); } return 0; }
static void par_rows(ParFn fn, int rows, int step, void *ctx) {   /* only ever called by the one thread that is updating the visual */
    if (!g_par.n) {
        int c = SDL_GetCPUCount(), n = c >= 6 ? 4 : c >= 4 ? 3 : c >= 2 ? 2 : 1; const char *e = getenv("OD2_MONO_THREADS"); if (e) n = atoi(e);
        g_par.n = 1; if (n > PAR_MAX) n = PAR_MAX;
        if (n > 1 && (g_par.done = SDL_CreateSemaphore(0)))
            for (int i = 1; i < n; i++) { if (!(g_par.go[i] = SDL_CreateSemaphore(0))) break; SDL_Thread *t = SDL_CreateThread(par_thread, "visual rows", (void *)(intptr_t)i); if (!t) break; SDL_DetachThread(t); g_par.n = i + 1; }
    }
    g_par.fn = fn; g_par.ctx = ctx; g_par.rows = rows; g_par.step = step < 1 ? 1 : step; atomic_store(&g_par.next, 0);
    for (int i = 1; i < g_par.n; i++) SDL_SemPost(g_par.go[i]);
    par_work();
    for (int i = 1; i < g_par.n; i++) SDL_SemWait(g_par.done);
}
static void blend_into(const uint32_t *fx, float w) {
    if (w >= 0.999f) { memcpy(g_out, fx, sizeof g_out); return; }
    int a = (int)(w * 256), b = 256 - a;
    for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i], f = fx[i];
        g_out[i] = RGB_((R_(c) * b + R_(f) * a) >> 8, (G_(c) * b + G_(f) * a) >> 8, (B_(c) * b + B_(f) * a) >> 8); }
}
#include "monolith_stack.inc"
static void en_classic(int which, uint32_t *t, double now, float kick) {
        if (which == 0) {                                    /* KALEIDO: 6 mirrored wedges, slowly turning */
            float rot = (float)fmod(now * 0.25, 6.2831853), seg = 6.2831853f / 6, cx = MW / 2.f, cy = MH / 2.f;
            for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
                float dx = (x - cx) / cy, dy = (y - cy) / cy, r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx) + rot;
                a = fmodf(a, seg); if (a < 0) a += seg; if (a > seg / 2) a = seg - a;
                int sx = clampi((int)(cx + cosf(a) * r * cy * 1.0f), 0, MW - 1), sy = clampi((int)(cy + sinf(a) * r * cy), 0, MH - 1);
                t[y * MW + x] = g_out[sy * MW + sx];
            }
        } else if (which == 1) {                             /* MIRROR: left half folded onto the right */
            for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) t[y * MW + x] = g_out[y * MW + (x < MW / 2 ? x : MW - 1 - x)];
        } else if (which == 2) {                             /* THERMAL: brightness to a heat palette */
            static uint32_t pal[256]; static int built;
            if (!built) { static const int K[6][3] = { { 0, 0, 0 }, { 60, 0, 120 }, { 200, 0, 160 }, { 255, 61, 90 }, { 255, 160, 30 }, { 255, 250, 210 } };
                for (int i = 0; i < 256; i++) { float f = i / 255.f * 5; int k = (int)f; if (k > 4) k = 4; f -= k;
                    pal[i] = RGB_((int)(K[k][0] + (K[k + 1][0] - K[k][0]) * f), (int)(K[k][1] + (K[k + 1][1] - K[k][1]) * f), (int)(K[k][2] + (K[k + 1][2] - K[k][2]) * f)); }
                built = 1; }
            for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i]; t[i] = pal[(R_(c) * 77 + G_(c) * 150 + B_(c) * 29) >> 8]; }
        } else if (which == 3) {                             /* FEEDBACK: the last frame zoomed in under this one: a tunnel */
            float z = 1.04f + kick * 0.06f, cx = MW / 2.f, cy = MH / 2.f;
            for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
                int sx = clampi((int)(cx + (x - cx) / z), 0, MW - 1), sy = clampi((int)(cy + (y - cy) / z), 0, MH - 1);
                uint32_t f = g_fb[sy * MW + sx], c = g_out[y * MW + x];
                t[y * MW + x] = RGB_(clampi((R_(f) * 220 >> 8) + (R_(c) >> 2), 0, 255), clampi((G_(f) * 220 >> 8) + (G_(c) >> 2), 0, 255), clampi((B_(f) * 220 >> 8) + (B_(c) >> 2), 0, 255));
            }
            memcpy(g_fb, t, sizeof g_fb);
        } else if (which == 4) {                             /* INVERT */
            for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i]; t[i] = RGB_(255 - R_(c), 255 - G_(c), 255 - B_(c)); }
        } else {                                         /* HUE: colours turning around the wheel */
            float a = (float)fmod(now * 0.6, 6.2831853), ca = cosf(a), sa = sinf(a);
            float m00 = .299f + .701f * ca + .168f * sa, m01 = .587f - .587f * ca + .330f * sa, m02 = .114f - .114f * ca - .497f * sa;
            float m10 = .299f - .299f * ca - .328f * sa, m11 = .587f + .413f * ca + .035f * sa, m12 = .114f - .114f * ca + .292f * sa;
            float m20 = .299f - .3f * ca + 1.25f * sa, m21 = .587f - .588f * ca - 1.05f * sa, m22 = .114f + .886f * ca - .203f * sa;
            for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i]; float r = R_(c), g = G_(c), b = B_(c);
                t[i] = RGB_(clampi((int)(m00 * r + m01 * g + m02 * b), 0, 255), clampi((int)(m10 * r + m11 * g + m12 * b), 0, 255), clampi((int)(m20 * r + m21 * g + m22 * b), 0, 255)); }
        }
}
/* the LIVE tab's six layer buttons */
static int g_lsel = -1;   /* LIVESEP_V1: the LIVE layers are g_livel[], apart from the VISUAL list */
const char *mono_layer_name(int i) { return i >= 0 && i < MONO_NLAYER ? LNAME[i] : ""; }
int   mono_layer_on(int i) { return i >= 0 && i < MONO_NLAYER && g_livel[i].on; }
float mono_layer_wet(int i) { return i >= 0 && i < MONO_NLAYER ? g_livel[i].wet : 0; }
int   mono_layer_sel(void) { return g_lsel; }
void  mono_layer_tap(int i) {                            /* off -> on + selected; on + selected -> off; on -> selected */
    if (i < 0 || i >= MONO_NLAYER) return;
    if (!g_livel[i].on) { g_livel[i].on = 1; g_lsel = i; if (i == 3) memcpy(g_fb, g_out, sizeof g_fb); }
    else if (g_lsel == i) { g_livel[i].on = 0; g_lsel = -1; for (int j = 0; j < MONO_NLAYER; j++) if (mono_layer_on(j)) g_lsel = j; }
    else g_lsel = i;
}
static void classic_set(int i, int on, float wet) {   /* looks: on / off (and wet if > 0) of a LIVE layer */
    if (i < 0 || i >= MONO_NLAYER) return;
    if (on && !g_livel[i].on && i == 3) memcpy(g_fb, g_out, sizeof g_fb);
    g_livel[i].on = on; if (wet > 0) g_livel[i].wet = wet;
}
void  mono_layer_set_wet(float v) { if (g_lsel >= 0) g_livel[g_lsel].wet = v < 0 ? 0 : v > 1 ? 1 : v; }

/* ---- one deck's layer ------------------------------------------------------- */
static void deck_layer(int k, const DeckIn *in, float dt, MonoMods *m) {
    const Deck *d = &g_eng.deck[k];
    uint32_t *dst = g_lay[k];
    if (!g_nimg) return;
    /* image choice: hot cue jumps, otherwise every 4 bars */
    int j = atomic_load(&((Deck *)d)->jumps);
    if (g_jumps[k] < 0) g_jumps[k] = j;
    if (j != g_jumps[k]) { g_jumps[k] = j; if (!room_guest() && d->last_hot >= 0 && d->last_hot < 8) g_idx[k] = (d->last_hot * 3 + k * (g_nimg / 2)) % g_nimg; }
    long seg = in->playing ? (long)floor(in->beat / 16.0) : g_seg[k];
    if (seg != g_seg[k]) { if (g_seg[k] >= 0 && g_auto && !room_guest()) g_idx[k] = (g_idx[k] + 1) % g_nimg; g_seg[k] = seg; }
    const uint32_t *src = sh_src() ? sh_src() : g_img[g_idx[k] % g_nimg]->px;   /* SHADER_V1 */

    int bass_on = !(d->track && d->track->stem && d->stem_mute[STEM_BAS]);
    float eqlow = d->eq_kill[2] ? 0 : d->eq[2], eqmid = d->eq_kill[1] ? 0 : d->eq[1], eqhi = d->eq_kill[0] ? 0 : d->eq[0];
    float warp = ov(MO_WARP, bass_on ? (fabsf(eqlow - 0.5f) * 2 * 18 + in->low * 5 * in->playing) / 20 : 0) * 20;
    float zoom = 1.0f - in->kick * 0.05f;
    int px = 1 + (int)lroundf(ov(MO_PIXEL, eqhi > 0.55f ? (eqhi - 0.5f) * 2 * 7 / 15 : 0) * 15);
    float sat = eqmid * 2;
    if (mono_overridden(MO_SAT)) sat = 1 + ov(MO_SAT, 0) * 1.5f;
    if (d->track && d->track->stem && d->stem_mute[STEM_INS]) sat *= 0.2f;
    float drift = g_t * 0.6f + k * 1.3f;
    if (warp > m->warp) m->warp = warp;
    if (px > m->pixel) m->pixel = (float)px;
    if (fabsf(sat - 1) > fabsf(m->sat - 1) || m->sat == 0) m->sat = sat;
    for (int y = 0; y < MH; y++) {
        int yy = (y / px) * px;
        float off = warp * sinf(yy * 0.045f + drift * 3.1f) + warp * 0.4f * sinf(yy * 0.13f - drift * 5.0f);
        for (int x = 0; x < MW; x++) {
            int xx = (x / px) * px;
            float sx = (xx - MW / 2) * zoom + MW / 2 + off, sy = (yy - MH / 2) * zoom + MH / 2;
            int ix = ((int)sx % MW + MW) % MW, iy = clampi((int)sy, 0, MH - 1);
            uint32_t c = src[iy * MW + ix];
            if (sat != 1.0f) {
                int r = R_(c), g = G_(c), b = B_(c), l = (r * 77 + g * 150 + b * 29) >> 8;
                r = clampi((int)(l + (r - l) * sat), 0, 255); g = clampi((int)(l + (g - l) * sat), 0, 255); b = clampi((int)(l + (b - l) * sat), 0, 255);
                c = RGB_(r, g, b);
            }
            dst[y * MW + x] = c;
        }
    }
}

/* ---- the frame -------------------------------------------------------------- */
static void blur(uint32_t *p, int rad) {
    static uint32_t tmp[MW * MH];
    for (int y = 0; y < MH; y++) {
        int sr = 0, sg = 0, sb = 0, n = 0;
        for (int x = -rad; x < MW + rad; x++) {
            if (x + rad < MW) { uint32_t c = p[y * MW + x + rad]; sr += R_(c); sg += G_(c); sb += B_(c); n++; }
            if (x - rad - 1 >= 0) { uint32_t c = p[y * MW + x - rad - 1]; sr -= R_(c); sg -= G_(c); sb -= B_(c); n--; }
            if (x >= 0 && x < MW && n) tmp[y * MW + x] = RGB_(sr / n, sg / n, sb / n);
        }
    }
    for (int x = 0; x < MW; x++) {
        int sr = 0, sg = 0, sb = 0, n = 0;
        for (int y = -rad; y < MH + rad; y++) {
            if (y + rad < MH) { uint32_t c = tmp[(y + rad) * MW + x]; sr += R_(c); sg += G_(c); sb += B_(c); n++; }
            if (y - rad - 1 >= 0) { uint32_t c = tmp[(y - rad - 1) * MW + x]; sr -= R_(c); sg -= G_(c); sb -= B_(c); n--; }
            if (y >= 0 && y < MH && n) p[y * MW + x] = RGB_(sr / n, sg / n, sb / n);
        }
    }
}

static double g_upd_at;
/* ASYNC_V1: in the headset the visual runs on its own thread at up to 30 frames a second;
 * the head view shows the newest finished one and never waits. mono_busy(1) .. (0) goes
 * around whatever can change the settings (buttons, MIDI): it waits for the frame being made. */
static struct { SDL_Thread *th; SDL_mutex *m; _Atomic int run, want, shown, fresh; uint32_t pub[3][MW * MH]; int locked; } g_as;
static int SDLCALL as_thread(void *u) {
    (void)u; int w = 0;
    while (atomic_load(&g_as.run)) {
        double a = now_seconds();
        if (atomic_load(&g_as.want)) { SDL_Delay(1); continue; }
        SDL_LockMutex(g_as.m);
        float dt = g_upd_at > 0 ? (float)(a - g_upd_at) : 1 / 30.f; mono_update(dt > .1f ? .1f : dt, a);
        w = (w + 1) % 3; if (w == atomic_load(&g_as.shown)) w = (w + 1) % 3;
        memcpy(g_as.pub[w], g_out, sizeof g_out);
        SDL_UnlockMutex(g_as.m);
        atomic_store(&g_as.fresh, w);
        double left = 1 / 30. - (now_seconds() - a); SDL_Delay(left > .001 ? (Uint32)(left * 1000) : 1);
    }
    return 0;
}
void mono_busy(int on) {
    if (on) { if (!g_as.th || g_as.locked) return; atomic_store(&g_as.want, 1); SDL_LockMutex(g_as.m); g_as.locked = 1; }
    else if (g_as.locked) { g_as.locked = 0; atomic_store(&g_as.want, 0); SDL_UnlockMutex(g_as.m); }
}
void mono_async(int on) {
    if (on && !g_as.th) {
        if (!g_as.m) g_as.m = SDL_CreateMutex();
        memcpy(g_as.pub[0], g_out, sizeof g_out); g_as.shown = g_as.fresh = 0; g_as.want = 0; g_as.run = 1;
        if (g_as.m) g_as.th = SDL_CreateThread(as_thread, "visual", NULL);
    } else if (!on && g_as.th) { mono_busy(0); atomic_store(&g_as.run, 0); SDL_WaitThread(g_as.th, NULL); g_as.th = NULL; }
}
void mono_tick(double now) {          /* update unless the main screen already did this frame */
    if (g_as.th) return;
    if (now - g_upd_at < 0.008) return;
    float dt = g_upd_at > 0 ? (float)(now - g_upd_at) : 1 / 60.f; if (dt > 0.1f) dt = 0.1f;
    mono_update(dt, now);
}
/* LOOKS_V1: each image remembers its own look (locked faders + FX layers).
 * Leaving an image saves it, coming back restores it. Kept in <images>/_looks.txt. */
typedef struct { char name[128]; int lock; float v[MO_N]; int lon; float lwet[MONO_NLAYER]; } MonoLook;
static MonoLook g_looks[MAXIMG];
static int g_nlooks, g_looks_loaded, g_look_cur = -1;
static void looks_path(char *p, size_t n) { snprintf(p, n, "%s/_looks.txt", g_dir); }
static void looks_load(void) {
    g_looks_loaded = 1; g_nlooks = 0;
    char p[1100]; looks_path(p, sizeof p);
    FILE *f = fopen(p, "r"); if (!f) return;
    char ln[1024];
    while (g_nlooks < MAXIMG && fgets(ln, sizeof ln, f)) {
        MonoLook *L = &g_looks[g_nlooks]; memset(L, 0, sizeof *L);
        char *t = strchr(ln, '\t'); if (!t) continue; *t++ = 0;
        snprintf(L->name, sizeof L->name, "%s", ln);
        int off = 0, k = 0;
        if (sscanf(t, "%d %d%n", &L->lock, &L->lon, &off) != 2) continue;
        t += off;
        for (int i = 0; i < MO_N; i++) { L->v[i] = (float)strtod(t, &t); k++; }
        for (int i = 0; i < MONO_NLAYER; i++) L->lwet[i] = (float)strtod(t, &t);
        g_nlooks++;
    }
    fclose(f);
}
static void looks_save(void) {
    char p[1100]; looks_path(p, sizeof p);
    FILE *f = fopen(p, "w"); if (!f) return;
    for (int i = 0; i < g_nlooks; i++) {
        MonoLook *L = &g_looks[i];
        fprintf(f, "%s\t%d %d", L->name, L->lock, L->lon);
        for (int j = 0; j < MO_N; j++) fprintf(f, " %.3f", L->v[j]);
        for (int j = 0; j < MONO_NLAYER; j++) fprintf(f, " %.3f", L->lwet[j]);
        fputc('\n', f);
    }
    fclose(f);
}
static MonoLook *look_find(const char *nm, int make) {
    for (int i = 0; i < g_nlooks; i++) if (!strcmp(g_looks[i].name, nm)) return &g_looks[i];
    if (!make || g_nlooks >= MAXIMG) return NULL;
    MonoLook *L = &g_looks[g_nlooks++]; memset(L, 0, sizeof *L); snprintf(L->name, sizeof L->name, "%s", nm);
    return L;
}
static void look_store(int img) {
    if (img < 0 || img >= g_nimg || !g_names[img]) return;
    int lock = 0, lon = 0;
    for (int i = 0; i < MO_N; i++) if (g_mono.lock[i]) lock |= 1 << i;
    for (int i = 0; i < MONO_NLAYER; i++) if (mono_layer_on(i)) lon |= 1 << i;
    MonoLook *L = look_find(g_names[img], lock || lon);
    if (!L) return;
    L->lock = lock; L->lon = lon;
    for (int i = 0; i < MO_N; i++) L->v[i] = g_mono.ovr[i];
    for (int i = 0; i < MONO_NLAYER; i++) L->lwet[i] = mono_layer_wet(i);
    looks_save();
}
static void look_apply(int img) {          /* LOOKS_V2: no saved look = keep what is on now */
    MonoLook *L = img >= 0 && img < g_nimg && g_names[img] ? look_find(g_names[img], 0) : NULL;
    if (!L || !(L->lock || L->lon)) return;
    for (int i = 0; i < MO_N; i++) { g_mono.lock[i] = 0; }
    for (int i = 0; i < MONO_NLAYER; i++) classic_set(i, 0, 0);
    for (int i = 0; i < MO_N; i++) if (L->lock >> i & 1) { g_mono.lock[i] = 1; g_mono.ovr[i] = L->v[i]; }
    for (int i = 0; i < MONO_NLAYER; i++) classic_set(i, L->lon >> i & 1, L->lwet[i]);
}
static void looks_track(int img) {
    if (room_guest()) return;
    if (!g_looks_loaded) looks_load();
    if (img == g_look_cur) return;
    if (g_look_cur >= 0) look_store(g_look_cur);
    look_apply(img);
    g_look_cur = img;
}
/* tap the current image again: its look goes back to the music (no locks, no layers) */
void mono_look_reset(void) {
    for (int i = 0; i < MO_N; i++) { g_mono.lock[i] = 0; g_mono.held[i] = 0; g_mono.rel_at[i] = 0; }
    for (int i = 0; i < MONO_NLAYER; i++) classic_set(i, 0, 0);
    if (g_look_cur >= 0) look_store(g_look_cur);
}
int mono_look_saved(int img) {
    if (img < 0 || img >= g_nimg || !g_names[img]) return 0;
    if (img == g_look_cur) { for (int i = 0; i < MO_N; i++) if (g_mono.lock[i]) return 1; for (int i = 0; i < MONO_NLAYER; i++) if (mono_layer_on(i)) return 1; return 0; }
    MonoLook *L = look_find(g_names[img], 0); return L && (L->lock || L->lon);
}

void mono_update(float dt, double now) {
    if (!g_ready) mono_init(NULL);
    mono_rescan(now);
    g_upd_at = now;
    g_t += dt;
    MonoMods m; memset(&m, 0, sizeof m);
    DeckIn in[2];
    for (int k = 0; k < 2; k++) read_deck(k, now, &in[k]);
    /* mix weights: crossfader x channel fader, only decks with a track */
    float xf = ov(MO_MIX, g_eng.xfade);
    in[0].w = in[0].live ? g_eng.deck[0].volume * fminf(1, 2 * (1 - xf)) : 0;
    in[1].w = in[1].live ? g_eng.deck[1].volume * fminf(1, 2 * xf) : 0;
    if (!in[0].live && !in[1].live) in[0].w = 1;            /* idle: deck A's slideshow */
    if (in[0].w + in[1].w < 0.05f) in[0].w = 0.05f;
    m.xf = xf;
    sh_frame(in, now, dt, xf);                         /* SHADER_V1 */
    for (int k = 0; k < 2; k++) if (in[k].w > 0.001f) deck_layer(k, &in[k], dt, &m);
    float ws = in[0].w + in[1].w, wa = in[0].w / ws, wb = in[1].w / ws;
    for (int i = 0; i < MW * MH; i++) {
        uint32_t a = in[0].w > 0.001f ? g_lay[0][i] : 0, b = in[1].w > 0.001f ? g_lay[1][i] : 0;
        g_out[i] = RGB_((int)(R_(a) * wa + R_(b) * wb), (int)(G_(a) * wa + G_(b) * wb), (int)(B_(a) * wa + B_(b) * wb));
    }
    memcpy(g_base, g_out, sizeof g_base);              /* STACK_V1: the mix before the DJ FX */
    { static int primed; if (!primed) { memcpy(g_prev, g_out, sizeof g_prev); primed = 1; } }
    /* stick FX of both decks, weighted by how much each deck is heard */
    float fx[NFX] = { 0 };
    float kick = 0, voc = 0, beat_ph = 0; double beat = 0; int lead = in[1].w > in[0].w;
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        float w = fminf(1, in[k].w * 1.5f);
        for (int s = 0; s < 2; s++) { int ty = g_eng.fx_type[k][s]; if (ty > 0 && ty < NFX) fx[ty] = fmaxf(fx[ty], d->fx_amt[s] * w); }
        if (d->hpf_lock) fx[FX_HPF] = fmaxf(fx[FX_HPF], 0.5f * w);
        kick = fmaxf(kick, in[k].kick * w);
        int voc_on = !(d->track && d->track->stem && d->stem_mute[STEM_VOC]);
        if (voc_on) voc = fmaxf(voc, in[k].mid * w * in[k].playing);
    }
    beat = in[lead].beat;
    if (g_eng.deck[lead].track && g_eng.deck[lead].track->bpm > 40) g_bpm_now = (float)(g_eng.deck[lead].track->bpm * (1 + g_eng.deck[lead].tempo)); beat_ph = (float)(beat - floor(beat));
    m.kick = kick;
    /* loop / roll -> stutter: hold a frame, re-grab it on each loop pass */
    const Deck *ld = &g_eng.deck[lead];
    float stut = fx[FX_ROLL];
    if (ld->loop_on && ld->track) stut = fmaxf(stut, 0.8f);
    stut = ov(MO_STUTTER, stut);
    if (stut > 0.05f) {
        double len = ld->loop_on && ld->track && ld->track->bpm > 0 ? (ld->loop_end - ld->loop_start) / ld->track->rate * ld->track->bpm / 60.0 : 0.5;
        if (len <= 0) len = 1;
        double slot = floor(beat / len);
        if (slot != g_hold_beat) { g_hold_beat = slot; memcpy(g_hold, g_out, sizeof g_hold); }
        double ph = beat / len - slot;
        if (ph < 0.75) memcpy(g_out, g_hold, sizeof g_out);
        m.stutter = stut;
    } else g_hold_beat = -1;
    /* LPF -> blur */
    fx[FX_LPF] = ov(MO_BLUR, fx[FX_LPF]);
    if (fx[FX_LPF] > 0.05f) { blur(g_out, 1 + (int)(fx[FX_LPF] * 7)); m.blur = fx[FX_LPF]; }
    /* REVERB -> soft glow */
    if (fx[FX_REVERB] > 0.05f) {
        static uint32_t gl[MW * MH]; memcpy(gl, g_out, sizeof gl); blur(gl, 6);
        float a = fx[FX_REVERB] * 0.8f;
        for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i], g = gl[i];
            g_out[i] = RGB_(clampi((int)(R_(c) + R_(g) * a), 0, 255), clampi((int)(G_(c) + G_(g) * a), 0, 255), clampi((int)(B_(c) + B_(g) * a), 0, 255)); }
        m.trails = fmaxf(m.trails, fx[FX_REVERB] * 0.5f);
    }
    /* HPF -> posterize + contrast */
    if (fx[FX_HPF] > 0.05f) {
        int lv = 2 + (int)((1 - fx[FX_HPF]) * 6), q = 255 / lv;
        for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i];
            g_out[i] = RGB_(R_(c) / q * q, G_(c) / q * q, B_(c) / q * q); }
        m.poster = fx[FX_HPF];
    }
    /* CRUSH -> big pixels */
    if (fx[FX_CRUSH] > 0.05f) {
        int b = 2 + (int)(fx[FX_CRUSH] * 14);
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) g_out[y * MW + x] = g_out[(y / b * b) * MW + x / b * b];
        m.pixel = fmaxf(m.pixel, (float)b);
    }
    /* GATE -> datamosh: blocks keep sliding from the previous frame */
    float mosh = ov(MO_MOSH, fx[FX_GATE]);
    if (mosh > 0.05f) {
        int bw = MW / 8, bh = MH / 8;
        for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
            int i = by * bw + bx;
            if (frand() < 0.02f) { g_mv[i][0] = (int)(rnd() % 9) - 4; g_mv[i][1] = (int)(rnd() % 5) - 2; }
            float p = mosh * (0.55f + 0.45f * (beat_ph < 0.5f)) * (0.6f + kick);
            if (frand() > p) continue;
            for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
                int X = bx * 8 + x, Y = by * 8 + y;
                int sx = clampi(X - g_mv[i][0], 0, MW - 1), sy = clampi(Y - g_mv[i][1], 0, MH - 1);
                g_out[Y * MW + X] = g_prev[sy * MW + sx];
            }
        }
        m.mosh = mosh;
    }
    /* ECHO -> trails (feedback) */
    fx[FX_ECHO] = ov(MO_TRAILS, fx[FX_ECHO]);
    float tr = fx[FX_ECHO] * 0.85f;
    if (tr > 0.04f) {
        for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i], p = g_prev[i];
            g_out[i] = RGB_(fmaxf(R_(c), R_(p) * tr), fmaxf(G_(c), G_(p) * tr), fmaxf(B_(c), B_(p) * tr)); }
        m.trails = fmaxf(m.trails, fx[FX_ECHO]);
    }
    /* kick + voice + FLANGER -> RGB split */
    float split = ov(MO_SPLIT, fminf(1, (kick * 6 + voc * 2 + fx[FX_FLANGER] * 10 * (0.5f + 0.5f * sinf(g_t * 4))) / 12)) * 12;
    if (split > 0.6f) {
        static uint32_t tmp[MW * MH]; memcpy(tmp, g_out, sizeof tmp); int s = (int)split;
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
            uint32_t c = tmp[y * MW + x], l = tmp[y * MW + clampi(x - s, 0, MW - 1)], r = tmp[y * MW + clampi(x + s, 0, MW - 1)];
            g_out[y * MW + x] = RGB_(R_(l), G_(c), B_(r));
        }
        m.split = split;
    }
    /* NOISE -> tear lines */
    if (fx[FX_NOISE] > 0.05f) {
        int n = (int)(fx[FX_NOISE] * 18);
        for (int k = 0; k < n; k++) {
            int y0 = rnd() % MH, h = 1 + rnd() % 6, off = (int)(rnd() % 60) - 30;
            for (int y = y0; y < y0 + h && y < MH; y++) {
                static uint32_t row[MW]; memcpy(row, g_out + y * MW, sizeof row);
                for (int x = 0; x < MW; x++) g_out[y * MW + x] = row[((x + off) % MW + MW) % MW];
            }
        }
        m.tear = fx[FX_NOISE];
    }
    /* kick flash */
    if (kick > 0.3f) {
        int a = (int)((kick - 0.3f) * 60);
        for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i];
            g_out[i] = RGB_(clampi(R_(c) + a, 0, 255), clampi(G_(c) + a / 2, 0, 255), clampi(B_(c) + a / 3, 0, 255)); }
    }
    memcpy(g_prev, g_out, sizeof g_prev);
    stack_run(now, kick);                              /* STACK_V1: the layer stack on top, top to bottom */
    m.warp = fminf(1, m.warp / 20); m.pixel = fminf(1, (m.pixel - 1) / 15); m.sat = fminf(1, fabsf(m.sat - 1));
    m.split = fminf(1, m.split / 12);
    if (mono_overridden(MO_SAT)) m.sat = g_mono.ovr[MO_SAT];
    m.img = g_idx[lead] + 1; m.nimg = g_nimg; m.lead = lead;
    /* LOOKS_V2: looks change only when an image is tapped (mono_pick), never on the
     * AUTO 4-bar rotation or a hot-cue jump, so FX layers and locks stay on */
    g_mono.mods = m;
}

/* Draw the frame to the renderer at (x, y, w, h); LED mask on top.
 * Two renderers can draw it (the main screen and the clean output). */
typedef struct { SDL_Renderer *r; SDL_Texture *tex, *scan; } MonoTarget;
static MonoTarget g_tg[2];
void mono_draw(SDL_Renderer *r, int x, int y, int w, int h) {
    mono_sh_poll();                                    /* SHADER_V1 */
    MonoTarget *t = NULL;
    for (int i = 0; i < 2 && !t; i++) if (g_tg[i].r == r) t = &g_tg[i];
    for (int i = 0; i < 2 && !t; i++) if (!g_tg[i].r) { t = &g_tg[i]; t->r = r; }
    if (!t) { t = &g_tg[0]; if (t->tex) SDL_DestroyTexture(t->tex); if (t->scan) SDL_DestroyTexture(t->scan); memset(t, 0, sizeof *t); t->r = r; }
    if (!t->tex) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        t->tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, MW, MH);
        if (t->tex) SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_NONE);
        /* LED mask: every image pixel gets a dark bottom row and right column (4x4 cells) */
        t->scan = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, MW * 4, MH * 4);
        if (t->scan) {
            uint32_t *s = malloc(MW * 4 * MH * 4 * 4);
            if (s) {
                for (int yy = 0; yy < MH * 4; yy++) for (int xx = 0; xx < MW * 4; xx++)
                    s[yy * MW * 4 + xx] = (yy % 4 == 3 || xx % 4 == 3) ? 0x50000000u : 0x00000000u;
                SDL_UpdateTexture(t->scan, NULL, s, MW * 4 * 4); free(s);
            }
            SDL_SetTextureBlendMode(t->scan, SDL_BLENDMODE_BLEND);
        }
    }
    if (!t->tex) return;
    SDL_UpdateTexture(t->tex, NULL, g_out, MW * 4);
    float s = fmaxf((float)w / MW, (float)h / MH);
    SDL_Rect dst = { x + (int)((w - MW * s) / 2), y + (int)((h - MH * s) / 2), (int)(MW * s), (int)(MH * s) };
    SDL_Rect clip = { x, y, w, h }; SDL_RenderSetClipRect(r, &clip);
    SDL_RenderCopy(r, t->tex, NULL, &dst);
    if (t->scan && s >= 2.5f) SDL_RenderCopy(r, t->scan, NULL, &dst);
    SDL_RenderSetClipRect(r, NULL);
}
const uint32_t *mono_pixels(int *w, int *h) { *w = MW; *h = MH; if (!g_as.th) return g_out; g_as.shown = atomic_load(&g_as.fresh); return g_as.pub[g_as.shown]; }   /* CARDBOARD_V1 */
/* DJTAB_V1: mean brightness of the visual, 0..255 (sampled) */
float mono_luma(void) {
    unsigned long sum = 0; int n = 0;
    for (int i = 0; i < MW * MH; i += 37) { uint32_t c = g_out[i]; sum += (((c >> 16) & 255) * 3 + ((c >> 8) & 255) * 6 + (c & 255)) / 10; n++; }
    return n ? (float)sum / n : 0;
}
void mono_forget(SDL_Renderer *r) {
    for (int i = 0; i < 2; i++) if (g_tg[i].r == r) {
        if (g_tg[i].tex) SDL_DestroyTexture(g_tg[i].tex);
        if (g_tg[i].scan) SDL_DestroyTexture(g_tg[i].scan);
        memset(&g_tg[i], 0, sizeof g_tg[i]);
    }
}
