/* CARDBOARD_V1: MONOLITH inside a phone headset. Included by ui.c.
 *
 * The whole app is drawn into a texture that hangs in front of you as a big
 * curved screen; the live visual wraps around it. Each eye gets its own view,
 * bent to cancel the headset's lenses. Head rotation comes from the phone
 * (mono_vr_pose). Everything is SDL_RenderGeometry: no extra library.
 *
 * Input: the gamepad works as always. A tap on the glass is a tap on whatever
 * the dot looks at. Without either, looking is enough: see monolith_gaze.inc.
 * The tiles under the screen (RECENTER, SHOW DECKS, EXIT) fire the same way. */

#define VR_UIW 1280
#define VR_UIH 720
#define VR_BAR 84                     /* strip with the look-at tiles */
#define VR_R0  2.2f                   /* metres at which SCREEN SIZE is true: farther away it looks smaller */
enum { VO_SEP, VO_SIZE, VO_CURVE, VO_ZOOM, VO_SHIFT, VO_PITCH, VO_LED, VO_GAZE, VO_DIST, VO_PIC, VO_MIRROR, VO_LOW, VO_N };
static const struct { const char *name, *unit; float lo, hi, step, def; } VOPT[VO_N] = {
    { "EYE DISTANCE", "mm", 40, 72, 1, 62 }, { "VIEW SIZE", "mm", 36, 70, 1, 60 }, { "LENS CURVE", "%", 0, 200, 10, 100 },
    { "SCREEN SIZE", "deg", 50, 110, 5, 90 }, { "CENTER", "mm", -12, 12, .5f, 0 },
    { "PIXEL SIZE", "deg", .25f, 6, .25f, .5f }, { "PIXEL LIGHT", "%", 30, 100, 5, 100 },
    { "LOOK TO PRESS", "s", 0, 3, .2f, 1.2f }, { "SCREEN DISTANCE", "m", 1.6f, 6, .2f, 3 }, { "PICTURE SIZE", "deg", 40, 180, 10, 90 }, { "KALEIDOSCOPE", "", 0, 1, 1, 1 }, { "LOOK DOWN", "deg", 0, 40, 2, 18 } };   /* the 360 picture; light = how much of each pixel is lit */
static struct {
    int on, panel, set, tap, tile;    /* panel: 0 = only the visual; tap: finger down on the glass; tile: looked at */
    float v[VO_N], ppm;               /* ppm: screen pixels per mm */
    float fwd[3], right[3], up[3], yaw0, pit0, look_y, look_p;   /* look_*: no sensor (tests, computers) */
    int have_pose, w, h, gx, gy, center;
    int grab; float still[3]; double grab_t, still_t;   /* RECENTER: the window hangs from the head until it holds still */
    double t0, tile_t, last, pad_t;   /* pad_t: last pad press on the app */
    SDL_Texture *ui; SDL_Renderer *r;
} g_vr = { .panel = 1, .ppm = 0 };
static _Atomic int g_vr_new; static SDL_SpinLock g_vr_lock; static float g_vr_q[4];

int  mono_vr_on(void) { return !g_vr.on ? 0 : g_vr.panel || g_vr.set ? 1 : 2; }   /* 2: only the visual, no decks */
void mono_vr_ppm(float ppm) { if (ppm > 6 && ppm < 40) g_vr.ppm = ppm; }
/* Android game rotation vector: phone -> world, z up; Player.java
 * hands it over with the phone's +x as the top edge on screen. Any thread. */
void mono_vr_pose(float x, float y, float z, float w) {
    SDL_AtomicLock(&g_vr_lock); g_vr_q[0] = x; g_vr_q[1] = y; g_vr_q[2] = z; g_vr_q[3] = w; SDL_AtomicUnlock(&g_vr_lock);
    atomic_store(&g_vr_new, 1);
}
void mono_vr_look(float yaw, float pitch) { g_vr.t0 = -9; /* tests: no countdown */ g_vr.look_y = yaw; g_vr.look_p = pitch; }
void mono_vr_log(void) { od2_log("vr: window %.1f %.1f, dot %d %d, carried %d", g_vr.yaw0 * 57.29578f, g_vr.pit0 * 57.29578f, g_vr.gx, g_vr.gy, g_vr.grab); }
static float vr_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void vr_rot(const float q[4], const float v[3], float o[3]) {   /* turn v by q, then z-up -> y-up */
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    float a = v[0] + w * tx + y * tz - z * ty, b = v[1] + w * ty + z * tx - x * tz, c = v[2] + w * tz + x * ty - y * tx;
    o[0] = a; o[1] = c; o[2] = -b;
}
static void vr_yaw(float *v, float a) { float c = cosf(a), s = sinf(a), x = v[0]; v[0] = c * x + s * v[2]; v[2] = -s * x + c * v[2]; }
static void vr_pitch(float *v, float a) { float c = cosf(a), s = sinf(a), y = v[1]; v[1] = c * y + s * v[2]; v[2] = -s * y + c * v[2]; }
#define VR_HOLD 1.3
/* Monton 12-26: "arrastrar la ventana y si te quedas quieto, se recentra". Pressing RECENTER takes the window,
 * it comes to the dot and goes where you look, up and down too; head still for VR_HOLD seconds = it stays there. */
static float vr_low(void);
static void vr_carry(double now) {
    static double last; float dt = (float)(now - last); last = now; if (dt > .1f) dt = .1f;
    if (vr_dot(g_vr.fwd, g_vr.still) < .99905f) { memcpy(g_vr.still, g_vr.fwd, 12); g_vr.still_t = now; }     /* 2.5 degrees */
    float k = 1 - expf(-dt * 9), y = atan2f(g_vr.fwd[0], -g_vr.fwd[2]) - g_vr.yaw0, p = asinf(fmaxf(-1, fminf(1, g_vr.fwd[1])));
    y -= 2 * (float)M_PI * roundf(y / (2 * (float)M_PI)); p = fmaxf(-1.05f, fminf(1.05f, p));                 /* 60 degrees up or down */
    if (hypotf(g_vr.fwd[0], g_vr.fwd[2]) > .2f) g_vr.yaw0 += y * k;
    g_vr.pit0 += (p + vr_low() - g_vr.pit0) * k;
    if (now - g_vr.still_t >= VR_HOLD) { g_vr.grab = 0; g_vr.tile = -1; g_vr.tile_t = now; }
}
static void vr_head(void) {
    if (atomic_load(&g_vr_new)) {
        float q[4]; SDL_AtomicLock(&g_vr_lock); memcpy(q, g_vr_q, sizeof q); SDL_AtomicUnlock(&g_vr_lock);
        vr_rot(q, (float[]){ 0, 0, -1 }, g_vr.fwd); vr_rot(q, (float[]){ 1, 0, 0 }, g_vr.up); vr_rot(q, (float[]){ 0, -1, 0 }, g_vr.right);
        g_vr.have_pose = 1;
    } else {
        float cy = cosf(g_vr.look_y), sy = sinf(g_vr.look_y), cp = cosf(g_vr.look_p), sp = sinf(g_vr.look_p);
        memcpy(g_vr.fwd, (float[]){ sy * cp, sp, -cy * cp }, 12); memcpy(g_vr.up, (float[]){ -sy * sp, cp, cy * sp }, 12); memcpy(g_vr.right, (float[]){ cy, 0, sy }, 12);
    }
    if (g_vr.grab) vr_carry(now_seconds());
    if (g_vr.center) { g_vr.center = 0; g_vr.pit0 = 0; g_vr.yaw0 = g_vr.have_pose ? atan2f(g_vr.fwd[0], -g_vr.fwd[2]) : 0; if (!g_vr.have_pose) g_vr.look_y = g_vr.look_p = 0; }
    vr_yaw(g_vr.fwd, g_vr.yaw0); vr_yaw(g_vr.up, g_vr.yaw0); vr_yaw(g_vr.right, g_vr.yaw0);
    vr_pitch(g_vr.fwd, g_vr.pit0); vr_pitch(g_vr.up, g_vr.pit0); vr_pitch(g_vr.right, g_vr.pit0);
}

static void vr_path(char *p, size_t n) { snprintf(p, n, "%s/cardboard3.txt", od2_data_dir()); }
static void vr_load(void) {
    for (int i = 0; i < VO_N; i++) g_vr.v[i] = VOPT[i].def;
    char p[1100]; vr_path(p, sizeof p); FILE *f = fopen(p, "r"); int old = !f;
    if (old) { snprintf(p, sizeof p, "%s/cardboard2.txt", od2_data_dir()); f = fopen(p, "r"); }     /* 0.5.2: all but the LEDs, which are finer now */
    if (!f) return;
    for (int i = 0; i < VO_N; i++) { float x; if (fscanf(f, "%f", &x) == 1 && x >= VOPT[i].lo && x <= VOPT[i].hi) g_vr.v[i] = x; }
    fclose(f); if (old) g_vr.v[VO_PITCH] = VOPT[VO_PITCH].def;
}
static void vr_save(void) {
    char p[1100]; vr_path(p, sizeof p); FILE *f = fopen(p, "w"); if (!f) return;
    for (int i = 0; i < VO_N; i++) fprintf(f, "%g\n", g_vr.v[i]);
    fclose(f);
}
static void vr_led_drop(void);
static void vr_drop(void) {   /* textures only */
    if (g_vr.ui) SDL_DestroyTexture(g_vr.ui);
    g_vr.ui = NULL; vr_led_drop();
}
void mono_vr_lost(void) { vr_drop(); }                          /* the GPU context went away */
void mono_vr_toggle(SDL_Renderer *r) {
    g_vr.on = !g_vr.on; g_vr.set = 0; g_vr.tap = 0; g_vr.r = r; g_vr.tile = -1; g_vr.grab = 0;
    if (g_vr.on) {
        static int loaded; if (!loaded) { vr_load(); loaded = 1; }
        SDL_RenderSetLogicalSize(r, 0, 0); SDL_GetRendererOutputSize(r, &g_vr.w, &g_vr.h);
        screen_pick(VR_UIW, VR_UIH); g_vr.panel = 0;   /* opens on the 360 picture; SHOW DECKS brings the app */
        g_vr.t0 = now_seconds(); g_vr.center = 1;
    } else {
        vr_drop(); screen_pick(g_vr.w, g_vr.h); SDL_RenderSetLogicalSize(r, SCREEN_W, SCREEN_H);
    }
    ui_init(r);
}

/* ---- projection ---- */
static struct { float ppm, k, tan, cx, cy, half; } g_ve;       /* the eye being drawn */
static float vr_bend(float r) { float q = r * r; return r * (1 + g_ve.k * (.34f * q + .55f * q * q)); }
static float vr_unbend(float t) {                                /* tangent seen through the lens -> place on the glass */
    float r = t < 1 ? t : 1;
    for (int i = 0; i < 6; i++) { float q = r * r; r -= (vr_bend(r) - t) / (1 + g_ve.k * (1.02f * q + 2.75f * q * q)); }
    return r;
}
static SDL_FPoint vr_glass(float tx, float ty) {
    float t = sqrtf(tx * tx + ty * ty);
    if (t > 4) { tx *= 4 / t; ty *= 4 / t; t = 4; }
    float s = t > 1e-4f ? vr_unbend(t) / t : 1; s *= 40 * g_ve.ppm;
    return (SDL_FPoint){ g_ve.cx + tx * s, g_ve.cy - ty * s };
}
static int vr_point(const float p[3], float eye, SDL_FPoint *o) {
    float d[3] = { p[0] - g_vr.right[0] * eye, p[1] - g_vr.right[1] * eye, p[2] - g_vr.right[2] * eye };
    float z = vr_dot(d, g_vr.fwd); if (z < .08f) return 0;
    *o = vr_glass(vr_dot(d, g_vr.right) / z, vr_dot(d, g_vr.up) / z); return 1;
}
#define VR_NX 56
#define VR_NY 28
static SDL_Vertex g_vv[(VR_NX + 1) * (VR_NY + 1)]; static uint8_t g_vk[(VR_NX + 1) * (VR_NY + 1)]; static int g_vi[VR_NX * VR_NY * 6];
static void vr_mesh(SDL_Texture *t, int nx, int ny) {
    int n = 0;
    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {
        int a = y * (nx + 1) + x, b = a + 1, c = a + nx + 1, d = c + 1;
        if (!(g_vk[a] && g_vk[b] && g_vk[c] && g_vk[d])) continue;
        int q[6] = { a, b, c, b, d, c }; memcpy(g_vi + n, q, sizeof q); n += 6;
    }
    if (n) SDL_RenderGeometry(R, t, g_vv, (nx + 1) * (ny + 1), g_vi, n);
}
#define VR_R (g_vr.panel ? g_vr.v[VO_DIST] : VR_R0)   /* metres to the screen; with the decks away its tiles stay under the picture */
/* the curved screen: u, v 0..1 over the texture (UI + strip) */
/* Monton 12-26: "es más fácil mirar hacia abajo... como si estuviera viendo el deck". The decks hang LOOK DOWN
 * degrees under the middle of the picture, leaning so they still face the eyes. */
static float vr_low(void) { return g_vr.panel ? g_vr.v[VO_LOW] * (float)M_PI / 180 : 0; }
static float vr_width(void) { return fminf(g_vr.v[VO_ZOOM] * VR_R0 / VR_R, 120) * (float)M_PI / 180; }
static void vr_panel_pt(float u, float v, float p[3]) {
    float w = vr_width(), a = (u - .5f) * w, full = (float)(VR_UIH + VR_BAR) / VR_UIW * w * VR_R, top = (float)VR_UIH / VR_UIW * w * VR_R * .5f;
    p[0] = sinf(a) * VR_R; p[1] = top - v * full; p[2] = -cosf(a) * VR_R; vr_pitch(p, vr_low());
}
static int vr_gaze(int *x, int *y) {
    float f[3]; memcpy(f, g_vr.fwd, 12); vr_pitch(f, -vr_low());
    float l = hypotf(f[0], f[2]); if (l < .05f) return 0;
    float u = atan2f(f[0], -f[2]) / vr_width() + .5f, h = f[1] / l * VR_R;
    float w = vr_width() * VR_R / VR_UIW, v = (VR_UIH * w * .5f - h) / w;
    *x = (int)(u * VR_UIW); *y = (int)v;
    return u >= 0 && u < 1 && v >= 0 && v < VR_UIH + VR_BAR;
}

/* FARTHER and CLOSER move the decks, or with the decks away the picture around you: keep looking and it keeps going */
enum { VT_CENTER, VT_FAR, VT_NEAR, VT_DECKS, VT_EXIT, VT_N };
static const char *vr_tile_name(int i) { static const char *N[VT_N] = { "RECENTER", "FARTHER", "CLOSER", "SHOW DECKS", "EXIT VR" }; return i == VT_DECKS && g_vr.panel ? "HIDE DECKS" : N[i]; }
static SDL_Rect vr_tile(int i) { return (SDL_Rect){ 120 + 210 * i, VR_UIH + 16, 200, VR_BAR - 20 }; }
static void vr_step(int o, int up) { float v = g_vr.v[o] + (up ? 1 : -1) * VOPT[o].step; g_vr.v[o] = fminf(fmaxf(v, VOPT[o].lo), VOPT[o].hi); vr_save(); }
static void vr_fire(int i) {
    if (i == VT_CENTER) { g_vr.grab = 1; g_vr.still_t = now_seconds(); memset(g_vr.still, 0, sizeof g_vr.still); } else if (i == VT_DECKS) g_vr.panel = !g_vr.panel; else if (i == VT_EXIT) mono_vr_toggle(R);
    else if (g_vr.panel) vr_step(VO_DIST, i == VT_FAR); else vr_step(VO_PIC, i == VT_NEAR);
}
static void vr_strip(double now) {
    int hit = -1;
    for (int i = 0; i < VT_N; i++) { SDL_Rect q = vr_tile(i); if (g_vr.gx >= q.x && g_vr.gx < q.x + q.w && g_vr.gy >= q.y - 8 && g_vr.gy < q.y + q.h + 8) hit = i; }
    if (now - g_vr.t0 < 5 || g_vr.grab) hit = -1;
    if (hit != g_vr.tile) { g_vr.tile = hit; g_vr.tile_t = now; }
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    cola(BLACK_, 0); fill(0, VR_UIH, VR_UIW, VR_BAR);
    if (!g_vr.panel) fill(0, 0, VR_UIW, VR_UIH);
    float p = hit >= 0 && g_vr.tile_t > 0 ? (float)(now - g_vr.tile_t) / 1.1f : 0;
    for (int i = 0; i < VT_N; i++) {
        SDL_Rect q = vr_tile(i); col(BLACK_); fill(q.x, q.y, q.w, q.h);
        if (i == hit) { col(MONO_OR); fill(q.x, q.y, (int)(q.w * (p > 1 ? 1 : p)), q.h); }
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
        text_c(F_BOLD, 26, q.x + q.w / 2.f, q.y + 16, WHITE_, vr_tile_name(i)); text_flush();
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    }
    if (now - g_vr.t0 < 5) {
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND); char s[64]; snprintf(s, sizeof s, "PUT THE PHONE IN THE HEADSET  %d", 5 - (int)(now - g_vr.t0));
        col(BLACK_); fill(240, 300, 800, 120); text_c(F_BOLD, 48, 640, 330, WHITE_, s); text_flush();
    }
    if (g_vr.grab) {                                         /* the bar fills while the head is still */
        float q = (float)((now - g_vr.still_t) / VR_HOLD); q = q < 0 ? 0 : q > 1 ? 1 : q;
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE); col(BLACK_); fill(290, 430, 700, 110); col(MONO_OR); fill(290, 532, (int)(700 * q), 8); SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
        text_c(F_BOLD, 40, 640, 456, WHITE_, "MOVE IT, THEN HOLD STILL"); text_flush();
    }
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    if (p >= 1) { g_vr.tile_t = hit == VT_FAR || hit == VT_NEAR ? now - .75 : -1; vr_fire(hit); }
}

#include "monolith_gaze.inc"

/* DOME_V1: the 360 picture. The live 16:9 visual hangs around you on the inside of a sphere
 * as an LED screen, its mirror image behind you. PICTURE SIZE is how wide it looks; its LEDs
 * grow and shrink with it (PIXEL SIZE is theirs at 90 degrees), so moving it away is like a
 * smaller sphere. KALEIDOSCOPE fills the rest with mirror images of it.
 * The LED screen is drawn once a frame into a texture of about the size it has on the glass
 * (one cell = one LED and its thin black line), and a mesh wraps that around. */
enum { LED_MAX = 384, DOME_N = 72 };
static struct { SDL_Texture *px, *led; int nx, ny, cell; } g_led;
static void vr_led_drop(void) { if (g_led.px) SDL_DestroyTexture(g_led.px); if (g_led.led) SDL_DestroyTexture(g_led.led); memset(&g_led, 0, sizeof g_led); }
static void vr_led(void) {                                       /* before the eyes: the screen, flat */
    /* a grid too fine for the glass turns into moire: no LED gets smaller than 3 points of it, the line between
     * them fades as they get small (as on the flat screen), and the texture is a little coarser than the glass,
     * so that it is enlarged and stays soft. An LED covers whole pixels of the visual, all the same number. */
    float glass = g_vr.v[VO_PIC] * 40 * g_ve.ppm * (float)M_PI / 180;
    int w, h; const uint32_t *px = mono_pixels(&w, &h);
    int k = (int)lroundf((float)w * g_vr.v[VO_PITCH] / 90); while (k < 24 && (k < 1 || w % k || h % k || w / k > LED_MAX || (float)k * glass / (float)w < 3)) k++;
    int nx = w / k, ny = h / k;
    int cell = (int)(glass / (float)nx * .8f); if (cell < 3) cell = 3; if (cell > 16) cell = 16;
    if (!g_led.led || g_led.nx != nx || g_led.cell != cell) {
        vr_led_drop(); g_led.nx = nx; g_led.ny = ny; g_led.cell = cell;
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); g_led.px = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, nx, ny);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1"); g_led.led = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, nx * cell, ny * cell);
        if (!g_led.px || !g_led.led) { od2_log("cardboard picture: %s", SDL_GetError()); vr_led_drop(); return; }
        SDL_SetTextureBlendMode(g_led.px, SDL_BLENDMODE_NONE); SDL_SetTextureBlendMode(g_led.led, SDL_BLENDMODE_NONE);
    }
    static uint32_t out[LED_MAX * LED_MAX];
    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {  /* each LED: the mean of what it covers */
        int x0 = x * w / nx, x1 = (x + 1) * w / nx, y0 = y * h / ny, y1 = (y + 1) * h / ny; unsigned r = 0, g = 0, b = 0, c = 0;
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) { uint32_t q = px[yy * w + xx]; r += q >> 16 & 255; g += q >> 8 & 255; b += q & 255; c++; }
        out[y * nx + x] = c ? 0xff000000u | r / c << 16 | g / c << 8 | b / c : 0xff000000u;
    }
    SDL_UpdateTexture(g_led.px, NULL, out, nx * 4);
    SDL_SetRenderTarget(R, g_led.led); SDL_RenderSetClipRect(R, NULL); SDL_RenderCopy(R, g_led.px, NULL, NULL);
    int ln = (int)lroundf((float)cell * (1 - g_vr.v[VO_LED] / 100)), n = 0; if (ln < 1) ln = 1;
    static SDL_Rect q[LED_MAX * 2];
    for (int x = 0; x < nx; x++) q[n++] = (SDL_Rect){ x * cell, 0, ln, ny * cell };
    for (int y = 0; y < ny; y++) q[n++] = (SDL_Rect){ 0, y * cell, nx * cell, ln };
    float dark = (glass / (float)nx - 1) / 7; dark = dark < .25f ? .25f : dark > 1 ? 1 : dark;
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND); SDL_SetRenderDrawColor(R, 0, 0, 0, (Uint8)(255 * dark)); SDL_RenderFillRects(R, q, n);
    SDL_SetRenderTarget(R, NULL);
}
/* the mesh's lines along one side, in pictures (-1..1 is the one ahead): every picture edge is one of them, so each cell lies in one mirror image */
static int vr_lines(float k, float deg, float *o) {
    if (g_vr.v[VO_MIRROR] < .5f && k > 1) k = 1;
    int m = (int)ceilf(deg / 2 / 4), n = 0; o[n++] = -k;
    for (int i = (int)floorf(-k * (float)m) + 1; (float)i < k * (float)m && n < DOME_N; i++) { float t = (float)i / (float)m; if (t > -k + 1e-4f && t < k - 1e-4f) o[n++] = t; }
    o[n++] = k; return n;
}
static float vr_fold(float t) { t = (t + 1) * .5f; t -= 2 * floorf(t * .5f); return t > 1 ? 2 - t : t; }   /* 0..1 in the picture; every other one is mirrored */
static void vr_dome(int back, float eye) {
    static SDL_Vertex v[(DOME_N + 1) * (DOME_N + 1)]; static uint8_t ok[(DOME_N + 1) * (DOME_N + 1)]; static int ix[DOME_N * DOME_N * 6];
    float lx[DOME_N + 1], ly[DOME_N + 1], pic = g_vr.v[VO_PIC], kx = 180 / pic, ky = kx * 16 / 9; const float rad = 14;
    int nx = vr_lines(kx, pic, lx), ny = vr_lines(ky, pic * 9 / 16, ly), n = 0; Uint8 l = g_vr.panel ? 115 : 255;
    if (!g_led.led) return;
    float lim = cosf(fminf(atanf(g_ve.tan * 1.4143f) + .14f, 1.55f)) * rad;
    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {  /* square -> disc -> half sphere */
        float a0 = lx[x] / kx, b0 = -ly[y] / ky, a = a0 * sqrtf(1 - b0 * b0 / 2), b = b0 * sqrtf(1 - a0 * a0 / 2), r = hypotf(a, b), t = r * (float)M_PI / 2, k = r > 1e-5f ? sinf(t) / r : 0;
        float p[3] = { a * k * rad, b * k * rad, (back ? 1 : -1) * cosf(t) * rad }; int i = y * nx + x;
        ok[i] = vr_dot(p, g_vr.fwd) > lim && vr_point(p, eye, &v[i].position); v[i].color = (SDL_Color){ l, l, l, 255 }; v[i].tex_coord = (SDL_FPoint){ vr_fold(lx[x]), vr_fold(ly[y]) };
    }
    for (int y = 0; y + 1 < ny; y++) for (int x = 0; x + 1 < nx; x++) {
        int a = y * nx + x, q[6] = { a, a + 1, a + nx, a + 1, a + nx + 1, a + nx };
        if (ok[a] && ok[a + 1] && ok[a + nx] && ok[a + nx + 1]) { memcpy(ix + n, q, sizeof q); n += 6; }
    }
    if (n) SDL_RenderGeometry(R, g_led.led, v, nx * ny, ix, n);
}

static void vr_eye(int e, SDL_Rect clip) {
    float off = (e ? .5f : -.5f) * .063f;
    SDL_RenderSetClipRect(R, &clip);
    g_ve.cx = g_vr.w / 2.f + (g_vr.v[VO_SHIFT] + (e ? .5f : -.5f) * g_vr.v[VO_SEP]) * g_ve.ppm; g_ve.cy = g_vr.h / 2.f;
    vr_dome(0, off); vr_dome(1, off);
    for (int y = 0; y <= VR_NY; y++) for (int x = 0; x <= VR_NX; x++) {
        int i = y * (VR_NX + 1) + x; float u = (float)x / VR_NX, v = (float)y / VR_NY, p[3]; vr_panel_pt(u, v, p);
        g_vk[i] = (uint8_t)vr_point(p, off, &g_vv[i].position); g_vv[i].tex_coord = (SDL_FPoint){ u, v }; g_vv[i].color = (SDL_Color){ 255, 255, 255, 255 };
    }
    vr_mesh(g_vr.ui, VR_NX, VR_NY);
    float d = VR_R, p[3] = { g_vr.fwd[0] * d, g_vr.fwd[1] * d, g_vr.fwd[2] * d }; SDL_FPoint c;   /* the dot */
    if (vr_point(p, off, &c)) {
        SDL_Vertex q[26]; int ix[72]; float rr = g_ve.ppm * (g_vr.tap ? .75f : .5f);
        q[0].position = c; q[0].color = (SDL_Color){ 190, 190, 190, 235 };
        for (int k = 0; k <= 24; k++) { float a = k * (float)M_PI / 12; q[k + 1] = q[0]; q[k + 1].position = (SDL_FPoint){ c.x + cosf(a) * rr, c.y + sinf(a) * rr }; }
        for (int k = 0; k < 24; k++) { ix[k * 3] = 0; ix[k * 3 + 1] = k + 1; ix[k * 3 + 2] = k + 2; }
        SDL_RenderGeometry(R, NULL, q, 26, ix, 72);
        float p = g_gz.grab ? 1 : gz_progress(); int m = (int)(24 * (p > 1 ? 1 : p));   /* GAZE_V1: the ring closes, then it is pressed or held */
        if (m > 0) {
            SDL_Vertex o[50]; int oi[144]; float r0 = rr * 1.5f, r1 = rr * 2.1f;
            for (int k = 0; k <= m; k++) { float a = k * (float)M_PI / 12 - (float)M_PI / 2, cc = cosf(a), ss = sinf(a);
                o[k * 2].position = (SDL_FPoint){ c.x + cc * r0, c.y + ss * r0 }; o[k * 2 + 1].position = (SDL_FPoint){ c.x + cc * r1, c.y + ss * r1 };
                o[k * 2].color = o[k * 2 + 1].color = g_gz.grab ? (SDL_Color){ MONO_OR.r, MONO_OR.g, MONO_OR.b, 255 } : (SDL_Color){ 255, 255, 255, 255 };
                if (k < m) { int b = k * 2, z[6] = { b, b + 1, b + 2, b + 1, b + 3, b + 2 }; memcpy(oi + k * 6, z, sizeof z); } }
            SDL_RenderGeometry(R, NULL, o, (m + 1) * 2, oi, m * 6);
        }
    }
    /* black out everything past the curved edge of the view */
    enum { N = 96 }; SDL_Vertex q[(N + 1) * 2]; int ix[N * 6];
    for (int k = 0; k <= N; k++) {
        int side = (k % N) * 4 / N; float s = ((k % N) * 4.f / N - side) * 2 - 1, x = side == 0 ? s : side == 1 ? 1 : side == 2 ? -s : -1, y = side == 0 ? 1 : side == 1 ? -s : side == 2 ? -1 : s;
        SDL_FPoint a = vr_glass(x * g_ve.tan, y * g_ve.tan);
        q[k * 2].position = a; q[k * 2 + 1].position = (SDL_FPoint){ g_ve.cx + (a.x - g_ve.cx) * 5, g_ve.cy + (a.y - g_ve.cy) * 5 };
        q[k * 2].color = q[k * 2 + 1].color = (SDL_Color){ 0, 0, 0, 255 };
        if (k < N) { int b = k * 2, z[6] = { b, b + 1, b + 2, b + 1, b + 3, b + 2 }; memcpy(ix + k * 6, z, sizeof z); }
    }
    SDL_RenderGeometry(R, NULL, q, (N + 1) * 2, ix, N * 6);
}

/* X top left, gear top right, thin line in the middle: on the glass, outside the views */
static int vr_u(void) { return g_vr.h / 24; }
static void vr_glass_ui(void) {
    int u = vr_u(); SDL_RenderSetClipRect(R, NULL);
    col(WHITE_); fill(g_vr.w / 2 + (int)(g_vr.v[VO_SHIFT] * g_ve.ppm) - 1, g_vr.h * 7 / 10, 3, g_vr.h * 3 / 10);
    text_c(F_BOLD, u * 3 / 2, u * 3, u, WHITE_, "X");
    int gx = g_vr.w - u * 3, gy = u + u * 3 / 4; SDL_Vertex q[4]; int ix[6] = { 0, 1, 2, 0, 2, 3 };
    for (int k = 0; k < 4; k++) {                                /* gear: four bars and a hole */
        float a = k * (float)M_PI / 4, c = cosf(a), s = sinf(a), l = u * .62f, t = u * .15f;
        float cr[4][2] = { { -l, -t }, { l, -t }, { l, t }, { -l, t } };
        for (int j = 0; j < 4; j++) { q[j].position = (SDL_FPoint){ gx + cr[j][0] * c - cr[j][1] * s, gy + cr[j][0] * s + cr[j][1] * c }; q[j].color = (SDL_Color){ 255, 255, 255, 255 }; }
        SDL_RenderGeometry(R, NULL, q, 4, ix, 6);
    }
    col(BLACK_); fill(gx - u / 5, gy - u / 5, u * 2 / 5, u * 2 / 5);
    if (g_vr.set) {
        int w = u * 24, x = (g_vr.w - w) / 2, y = u * 3, h = u * 3 / 2; char s[40];
        col(BLACK_); fill(x, y, w, h * (VO_N + 1)); col(WHITE_); frame(x, y, w, h * (VO_N + 1));
        for (int i = 0; i < VO_N; i++, y += h) {
            snprintf(s, sizeof s, "%g %s", g_vr.v[i], VOPT[i].unit); if (i == VO_MIRROR) snprintf(s, sizeof s, "%s", g_vr.v[i] > .5f ? "ON" : "OFF");
            text(F_SEMI, u, x + u, y + u / 2, WHITE_, VOPT[i].name);
            text_c(F_BOLD, u * 3 / 2, x + u * 12, y + u / 4, WHITE_, "-"); text_c(F_BOLD, u, x + u * 17, y + u / 2, WHITE_, s); text_c(F_BOLD, u * 3 / 2, x + u * 22, y + u / 4, WHITE_, "+");
        }
        text_c(F_BOLD, u, x + w / 4.f, y + u / 2, WHITE_, "DEFAULTS"); text_c(F_BOLD, u, x + w * 3 / 4.f, y + u / 2, MONO_OR, "DONE");
    }
    text_flush();
}
/* a touch on the glass, in screen pixels. 1 = used here; 0 = x, y now hold the place in the app being looked at */
int mono_vr_touch(int *px, int *py, int what) {
    int u = vr_u(), x = *px, y = *py;
    if (what == 0) {
        if (g_vr.set) {
            int h = u * 3 / 2, x0 = (g_vr.w - u * 24) / 2, i = y < u * 3 ? -1 : (y - u * 3) / h, rx = x - x0;
            if (rx < 0 || rx >= u * 24 || i < 0 || i > VO_N) { g_vr.set = 0; return 1; }
            if (i == VO_N) { if (rx < u * 12) { for (int k = 0; k < VO_N; k++) g_vr.v[k] = VOPT[k].def; vr_save(); } else g_vr.set = 0; return 1; }
            if (rx < u * 10) return 1;
            float v = g_vr.v[i] + (rx < u * 17 ? -1 : 1) * VOPT[i].step; g_vr.v[i] = v < VOPT[i].lo ? VOPT[i].lo : v > VOPT[i].hi ? VOPT[i].hi : v; vr_save();
            return 1;
        }
        if (y < u * 4 && x < u * 6) { mono_vr_toggle(R); return 1; }
        if (y < u * 4 && x > g_vr.w - u * 6) { g_vr.set = 1; return 1; }
        if (g_vr.grab) { g_vr.grab = 0; return 1; }              /* a tap leaves it here at once */
        int gx, gy, in = vr_gaze(&gx, &gy);
        if (in && gy >= VR_UIH) { for (int i = 0; i < VT_N; i++) { SDL_Rect q = vr_tile(i); if (gx >= q.x && gx < q.x + q.w) { vr_fire(i); return 1; } } return 1; }
        if (!in || !g_vr.panel || g_vr.grab || now_seconds() - g_vr.t0 < 5) return 1;
        g_vr.tap = 1; *px = gx; *py = gy; return 0;
    }
    if (!g_vr.tap) return 1;
    if (what == 2) g_vr.tap = 0;
    *px = g_vr.gx; *py = g_vr.gy; return 0;
}
/* while the finger stays down the head drags: faders follow the dot */
int mono_vr_dragging(int *x, int *y) { *x = g_vr.gx; *y = g_vr.gy; return g_vr.on && g_vr.tap; }

static void vr_draw(SDL_Renderer *r) {
    double now = now_seconds(); R = r; g_vr.r = r;
    if (!g_vr.ui) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        g_vr.ui = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, VR_UIW, VR_UIH + VR_BAR);
        if (!g_vr.ui) { od2_log("cardboard: %s", SDL_GetError()); mono_vr_toggle(r); ui_toast("CARDBOARD: this screen cannot do it"); return; }
        SDL_SetTextureBlendMode(g_vr.ui, SDL_BLENDMODE_BLEND);
    }
    if (g_vr.t0 > 0 && now - g_vr.t0 > 4.8 && g_vr.last - g_vr.t0 <= 4.8) g_vr.center = 1;   /* the phone is in the headset now */
    g_vr.last = now;
    vr_head(); vr_gaze(&g_vr.gx, &g_vr.gy);
    gz_tick(g_vr.gx, g_vr.gy, g_vr.panel && !g_vr.set && !g_vr.tap && !g_vr.grab && g_mono.on && !g_ui.settings && !g_ui.browser && now - g_vr.t0 >= 5 && now - g_vr.pad_t > 8, now);
    if (!g_vr.on) return;                                        /* the button looked at was EXIT VR */
    SDL_SetRenderTarget(r, g_vr.ui); if (g_vr.panel) { ui_draw(r); gz_draw(); } vr_strip(now); SDL_SetRenderTarget(r, NULL);
    if (!g_vr.on) return;                                        /* EXIT was looked at */
    if (!g_mono.on || !g_vr.panel || g_ui.settings || g_ui.browser) mono_tick(now);
    float size = g_vr.v[VO_SIZE], sep = g_vr.v[VO_SEP];
    g_ve.ppm = g_vr.ppm > 0 ? g_vr.ppm : fminf(g_vr.h / (size + 6), g_vr.w / (sep + size + 8));   /* a computer: fit the window */
    g_ve.half = fminf(size, g_vr.h / g_ve.ppm - 1) / 80; g_ve.k = g_vr.v[VO_CURVE] / 100; g_ve.tan = vr_bend(g_ve.half);
    SDL_RenderSetClipRect(r, NULL); SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND); col(BLACK_); SDL_RenderClear(r);
    int mid = g_vr.w / 2 + (int)(g_vr.v[VO_SHIFT] * g_ve.ppm);
    vr_led();
    vr_eye(0, (SDL_Rect){ 0, 0, mid - 2, g_vr.h }); vr_eye(1, (SDL_Rect){ mid + 2, 0, g_vr.w - mid - 2, g_vr.h });
    vr_glass_ui();
}

/* FEED_V1: the clean feed on a phone, which has no second screen: only the visual, all of it. A tap or Back returns. */
static double g_feed_t; static int g_feed;
int  mono_feed_on(void) { return g_feed; }
static int g_feed_dn;
void mono_feed_toggle(void) { g_feed = !g_feed; g_feed_t = now_seconds(); g_feed_dn = 0; }
void mono_feed_touch(int down) { if (down) g_feed_dn = 1; else if (g_feed_dn) mono_feed_toggle(); }   /* the finger that opened it lets go: that is not a tap */
static void feed_draw(SDL_Renderer *r) {
    double now = now_seconds(); R = r; mono_tick(now);
    SDL_RenderSetClipRect(r, NULL); SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r);
    mono_draw(r, 0, 0, SCREEN_W, SCREEN_H);
    if (now - g_feed_t < 2) { SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND); int w = UX(300), h = UY(44);
        col(BLACK_); fill((SCREEN_W - w) / 2, SCREEN_H - h * 2, w, h); text_c(F_BOLD, UF(20), SCREEN_W / 2.f, SCREEN_H - h * 2 + h / 4.f, WHITE_, mono_one_screen() ? "ANY BUTTON TO GO BACK" : "TAP TO GO BACK"); text_flush(); }
}
/* VRPAD_V1: the pad while the decks are out of sight (headset or clean feed).
 * show 1: bring them back, 1 = they were hidden and this press only did that. show 0: put them away. */
int mono_vr_pad(int show) {
    g_vr.pad_t = now_seconds();
    if (g_feed && !g_vr.on) { if (show) mono_feed_toggle(); return show; }
    if (!g_vr.on || g_vr.set) { int s = g_vr.on && g_vr.set; g_vr.set = 0; return s; }
    if (show && g_vr.panel) return 0;
    g_vr.panel = show; return 1;
}
void mono_vr_frame(SDL_Renderer *r) { if (g_vr.on) vr_draw(r); else if (g_feed) feed_draw(r); else ui_draw(r); }
