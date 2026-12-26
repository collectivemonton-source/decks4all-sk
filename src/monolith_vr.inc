/* CARDBOARD_V1: MONOLITH inside a phone headset. Included by ui.c.
 *
 * The whole app is drawn into a texture that hangs in front of you as a big
 * curved screen; the live visual wraps around it. Each eye gets its own view,
 * bent to cancel the headset's lenses. Head rotation comes from the phone
 * (mono_vr_pose). Everything is SDL_RenderGeometry: no extra library.
 *
 * Input: the gamepad works as always. A tap on the glass is a tap on whatever
 * the dot looks at. Tiles under the screen (RECENTER, SCREEN, EXIT) also fire
 * by looking at them for a second. */

#define VR_UIW 1280
#define VR_UIH 720
#define VR_BAR 84                     /* strip with the look-at tiles */
#define VR_R   2.2f                   /* metres to the screen */
enum { VO_SEP, VO_SIZE, VO_CURVE, VO_ZOOM, VO_SHIFT, VO_LENS, VO_BALL = VO_LENS, VO_N = VO_BALL + 9 };
static const struct { const char *name, *unit; float lo, hi, step, def; } VOPT[VO_N] = {
    { "EYE DISTANCE", "mm", 40, 72, 1, 62 }, { "VIEW SIZE", "mm", 36, 70, 1, 60 }, { "LENS CURVE", "%", 0, 200, 10, 100 },
    { "SCREEN SIZE", "deg", 50, 110, 5, 90 }, { "CENTER", "mm", -12, 12, .5f, 0 }, 
    /* the spheres: SIZE = distance to its pixels, PIXEL = one pixel, OPACITY; far, middle, near */
    { "SIZE", "m", 4, 40, 2, 14 }, { "PIXEL", "deg", 2, 12, .5f, 2.5f }, { "OPACITY", "%", 0, 100, 5, 100 },
    { "SIZE", "m", 2, 12, .5f, 4.5f }, { "PIXEL", "deg", 2, 12, .5f, 4 }, { "OPACITY", "%", 0, 100, 5, 90 },
    { "SIZE", "m", .8f, 5, .2f, 1.8f }, { "PIXEL", "deg", 2, 12, .5f, 6 }, { "OPACITY", "%", 0, 100, 5, 85 } };
static const char *BALL_NAME[3] = { "FAR", "MIDDLE", "NEAR" };
static struct {
    int on, panel, set, tap, tile;    /* panel: 0 = only the visual; tap: finger down on the glass; tile: looked at */
    float v[VO_N], ppm;               /* ppm: screen pixels per mm */
    float fwd[3], right[3], up[3], yaw0, look_y, look_p;   /* look_*: no sensor (tests, computers) */
    int have_pose, w, h, gx, gy, center;
    double t0, tile_t, last;
    SDL_Texture *ui; SDL_Renderer *r;
} g_vr = { .panel = 1, .ppm = 0 };
static _Atomic int g_vr_new; static SDL_SpinLock g_vr_lock; static float g_vr_q[4];

int  mono_vr_on(void) { return g_vr.on; }
void mono_vr_ppm(float ppm) { if (ppm > 6 && ppm < 40) g_vr.ppm = ppm; }
/* Android game rotation vector: phone -> world, z up; Player.java
 * hands it over with the phone's +x as the top edge on screen. Any thread. */
void mono_vr_pose(float x, float y, float z, float w) {
    SDL_AtomicLock(&g_vr_lock); g_vr_q[0] = x; g_vr_q[1] = y; g_vr_q[2] = z; g_vr_q[3] = w; SDL_AtomicUnlock(&g_vr_lock);
    atomic_store(&g_vr_new, 1);
}
void mono_vr_look(float yaw, float pitch) { g_vr.t0 = -9; /* tests: no countdown */ g_vr.look_y = yaw; g_vr.look_p = pitch; }
static float vr_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void vr_rot(const float q[4], const float v[3], float o[3]) {   /* turn v by q, then z-up -> y-up */
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float tx = 2 * (y * v[2] - z * v[1]), ty = 2 * (z * v[0] - x * v[2]), tz = 2 * (x * v[1] - y * v[0]);
    float a = v[0] + w * tx + y * tz - z * ty, b = v[1] + w * ty + z * tx - x * tz, c = v[2] + w * tz + x * ty - y * tx;
    o[0] = a; o[1] = c; o[2] = -b;
}
static void vr_yaw(float *v, float a) { float c = cosf(a), s = sinf(a), x = v[0]; v[0] = c * x + s * v[2]; v[2] = -s * x + c * v[2]; }
static void vr_head(void) {
    if (atomic_load(&g_vr_new)) {
        float q[4]; SDL_AtomicLock(&g_vr_lock); memcpy(q, g_vr_q, sizeof q); SDL_AtomicUnlock(&g_vr_lock);
        vr_rot(q, (float[]){ 0, 0, -1 }, g_vr.fwd); vr_rot(q, (float[]){ 1, 0, 0 }, g_vr.up); vr_rot(q, (float[]){ 0, -1, 0 }, g_vr.right);
        g_vr.have_pose = 1;
    } else {
        float cy = cosf(g_vr.look_y), sy = sinf(g_vr.look_y), cp = cosf(g_vr.look_p), sp = sinf(g_vr.look_p);
        memcpy(g_vr.fwd, (float[]){ sy * cp, sp, -cy * cp }, 12); memcpy(g_vr.up, (float[]){ -sy * sp, cp, cy * sp }, 12); memcpy(g_vr.right, (float[]){ cy, 0, sy }, 12);
    }
    if (g_vr.center) { g_vr.center = 0; g_vr.yaw0 = g_vr.have_pose ? atan2f(g_vr.fwd[0], -g_vr.fwd[2]) : 0; if (!g_vr.have_pose) g_vr.look_y = g_vr.look_p = 0; }
    vr_yaw(g_vr.fwd, g_vr.yaw0); vr_yaw(g_vr.up, g_vr.yaw0); vr_yaw(g_vr.right, g_vr.yaw0);
}

static void vr_path(char *p, size_t n) { snprintf(p, n, "%s/cardboard.txt", od2_data_dir()); }
static void vr_load(void) {
    for (int i = 0; i < VO_N; i++) g_vr.v[i] = VOPT[i].def;
    char p[1100]; vr_path(p, sizeof p); FILE *f = fopen(p, "r"); if (!f) return;
    for (int i = 0; i < VO_N; i++) { float x; if (fscanf(f, "%f", &x) == 1 && x >= VOPT[i].lo && x <= VOPT[i].hi) g_vr.v[i] = x; }
    fclose(f);
}
static void vr_save(void) {
    char p[1100]; vr_path(p, sizeof p); FILE *f = fopen(p, "w"); if (!f) return;
    for (int i = 0; i < VO_N; i++) fprintf(f, "%g\n", g_vr.v[i]);
    fclose(f);
}
static void vr_drop(void) {   /* textures only */
    if (g_vr.ui) SDL_DestroyTexture(g_vr.ui);
    g_vr.ui = NULL;
}
void mono_vr_lost(void) { vr_drop(); }                          /* the GPU context went away */
void mono_vr_toggle(SDL_Renderer *r) {
    g_vr.on = !g_vr.on; g_vr.set = 0; g_vr.tap = 0; g_vr.r = r; g_vr.tile = -1;
    if (g_vr.on) {
        static int loaded; if (!loaded) { vr_load(); loaded = 1; }
        SDL_RenderSetLogicalSize(r, 0, 0); SDL_GetRendererOutputSize(r, &g_vr.w, &g_vr.h);
        screen_pick(VR_UIW, VR_UIH); g_vr.panel = 0;   /* opens on the 360 picture; SHOW DECKS brings the app */
        g_vr.t0 = now_seconds(); g_vr.center = 1;
    } else {
        vr_drop(); screen_pick(g_vr.w, g_vr.h); SDL_RenderSetLogicalSize(r, SCREEN_W, SCREEN_H);
    }
    mono_balls(g_vr.on);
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
/* the curved screen: u, v 0..1 over the texture (UI + strip) */
static float vr_width(void) { return g_vr.v[VO_ZOOM] * (float)M_PI / 180; }
static void vr_panel_pt(float u, float v, float p[3]) {
    float w = vr_width(), a = (u - .5f) * w, full = (float)(VR_UIH + VR_BAR) / VR_UIW * w * VR_R, top = (float)VR_UIH / VR_UIW * w * VR_R * .5f;
    p[0] = sinf(a) * VR_R; p[1] = top - v * full; p[2] = -cosf(a) * VR_R;
}
static int vr_gaze(int *x, int *y) {
    float l = hypotf(g_vr.fwd[0], g_vr.fwd[2]); if (l < .05f) return 0;
    float u = atan2f(g_vr.fwd[0], -g_vr.fwd[2]) / vr_width() + .5f, h = g_vr.fwd[1] / l * VR_R;
    float w = vr_width() * VR_R / VR_UIW, v = (VR_UIH * w * .5f - h) / w;
    *x = (int)(u * VR_UIW); *y = (int)v;
    return u >= 0 && u < 1 && v >= 0 && v < VR_UIH + VR_BAR;
}

static const char *vr_tile_name(int i) { return i == 0 ? "RECENTER" : i == 1 ? g_vr.panel ? "HIDE DECKS" : "SHOW DECKS" : "EXIT VR"; }
static SDL_Rect vr_tile(int i) { return (SDL_Rect){ 250 + 265 * i, VR_UIH + 16, 250, VR_BAR - 20 }; }
static void vr_fire(int i) {
    if (i == 0) g_vr.center = 1; else if (i == 1) g_vr.panel = !g_vr.panel; else if (i == 2) mono_vr_toggle(R);
}
static void vr_strip(double now) {
    int hit = -1;
    for (int i = 0; i < 3; i++) { SDL_Rect q = vr_tile(i); if (g_vr.gx >= q.x && g_vr.gx < q.x + q.w && g_vr.gy >= q.y - 8 && g_vr.gy < q.y + q.h + 8) hit = i; }
    if (now - g_vr.t0 < 5) hit = -1;
    if (hit != g_vr.tile) { g_vr.tile = hit; g_vr.tile_t = now; }
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
    cola(BLACK_, 0); fill(0, VR_UIH, VR_UIW, VR_BAR);
    if (!g_vr.panel) fill(0, 0, VR_UIW, VR_UIH);
    float p = hit >= 0 && g_vr.tile_t > 0 ? (float)(now - g_vr.tile_t) / 1.1f : 0;
    for (int i = 0; i < 3; i++) {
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
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    if (p >= 1) { g_vr.tile_t = -1; vr_fire(hit); }
}

/* BALLS_V1: the 360 picture. You stand inside three spheres, one within the other,
 * like a disco ball seen from inside: every segment (latitude x longitude) is ONE
 * pixel, a flat lit tile that follows the visual. Dark pixels are see-through, so
 * the sphere behind shows; each eye sees the near ones from its own place, which
 * gives the depth. The picture is mirrored left / right, so there is no seam. */
#define VR_LON 180
#define VR_LAT 90
static SDL_Vertex g_bv[VR_LON * VR_LAT * 8]; static int g_bi[VR_LON * VR_LAT * 12];
static void vr_ball(int s, float eye) {
    static SDL_FPoint pt[(VR_LON + 1) * (VR_LAT + 1)]; static uint8_t ok[(VR_LON + 1) * (VR_LAT + 1)];
    static float sa[VR_LON + 1], ca[VR_LON + 1];
    const float *o = g_vr.v + VO_BALL + s * 3; if (o[2] < 1) return;
    float rad = g_vr.panel && o[0] < VR_R + .5f ? VR_R + .5f : o[0];   /* never in front of the decks */
    int ny = 2 * (int)lroundf(90 / o[1]), nx = ny * 2, w, h, n = 0; mono_pixels(&w, &h); const uint32_t *px = mono_ball_pixels(s);
    float kick = g_mono.mods.kick < 0 ? 0 : g_mono.mods.kick > 1 ? 1 : g_mono.mods.kick;
    float lim = cosf(atanf(g_ve.tan * 1.4143f) + 2 * (float)M_PI / nx + .063f / rad) * rad, gap = (s == 0 ? .12f : s == 1 ? .36f : .40f) - .12f * kick;
    float turn = s == 0 ? 0 : (float)fmod(now_seconds() * (s == 1 ? .03 : -.045), 2 * M_PI);   /* the inner ones turn slowly */
    for (int x = 0; x <= nx; x++) { float a = ((float)x / nx - .5f) * 2 * (float)M_PI + turn; sa[x] = sinf(a); ca[x] = cosf(a); }
    for (int y = 0; y <= ny; y++) {
        float b = (.5f - (float)y / ny) * (float)M_PI, sb = sinf(b) * rad, cb = cosf(b) * rad;
        for (int x = 0; x <= nx; x++) {
            int i = y * (nx + 1) + x; float p[3] = { sa[x] * cb, sb, -ca[x] * cb };
            ok[i] = vr_dot(p, g_vr.fwd) > lim && vr_point(p, eye, &pt[i]);
        }
    }
    /* an inner sphere lights only the brightest part of its picture, however full the picture is */
    float lo = 0, span = 1;
    if (s) { int hist[256] = { 0 }, tot = 0, c = 0, i = 255;
        for (int q = 0; q < w * h; q += 7) { uint32_t v = px[q]; int a = v >> 16 & 255, b = v >> 8 & 255, d = v & 255; hist[(a * 2 + b * 4 + d) / 7]++; tot++; }
        while (i > 24 && (c += hist[i]) < tot * (s == 1 ? 40 : 28) / 100) i--;
        static float sm[3]; sm[s] = sm[s] > 0 ? sm[s] + (i - sm[s]) * .15f : i; lo = sm[s]; for (i = 255; i > 0 && !hist[i]; i--) { } span = fmaxf(12, (i - lo) * .5f); }
    int light = (s == 0 ? 165 : s == 1 ? 240 : 300) * (g_vr.panel ? 45 : 100) / 100; float op = o[2] / 100;
    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {
        int a = y * (nx + 1) + x, k[4] = { a, a + 1, a + nx + 2, a + nx + 1 };
        if (!(ok[k[0]] && ok[k[1]] && ok[k[2]] && ok[k[3]])) continue;
        int half = s == 2 ? nx / 4 : nx / 2, m = (x + nx - half / 2) % (2 * half); if (m >= half) m = 2 * half - 1 - m;   /* picture centre ahead, mirrored behind; the near one goes around twice */
        int x0 = m * w / half, x1 = (m + 1) * w / half, y0 = y * h / ny, y1 = (y + 1) * h / ny, r = 0, g = 0, bl = 0, c = 0;
        for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx += 2) { uint32_t q = px[yy * w + xx]; r += q >> 16 & 255; g += q >> 8 & 255; bl += q & 255; c++; }
        if (!c) continue;
        r /= c; g /= c; bl /= c;
        float t = s == 0 ? 1 : ((r * 2 + g * 4 + bl) / 7.f - lo) / span; if (t <= .02f) continue;   /* off: see through */
        SDL_Color col4 = { (Uint8)(r * light >> 8 > 255 ? 255 : r * light >> 8), (Uint8)(g * light >> 8 > 255 ? 255 : g * light >> 8), (Uint8)(bl * light >> 8 > 255 ? 255 : bl * light >> 8), (Uint8)(255 * op * (t > 1 ? 1 : t)) };
        SDL_FPoint mid = { 0, 0 }; for (int q = 0; q < 4; q++) { mid.x += pt[k[q]].x * .25f; mid.y += pt[k[q]].y * .25f; }
        for (int e = s ? 0 : 1; e < 2; e++) {                    /* a dark rim behind the inner pixels lifts them off the sphere behind */
            SDL_Vertex *v = g_bv + n * 4; float in = e ? gap : gap * .45f; int b = n * 4, z[6] = { b, b + 1, b + 2, b, b + 2, b + 3 };
            SDL_Color c4 = e ? col4 : (SDL_Color){ 0, 0, 0, (Uint8)(col4.a * 3 / 4) };
            for (int q = 0; q < 4; q++) { v[q].position = (SDL_FPoint){ pt[k[q]].x + (mid.x - pt[k[q]].x) * in, pt[k[q]].y + (mid.y - pt[k[q]].y) * in }; v[q].color = c4; v[q].tex_coord = (SDL_FPoint){ 0, 0 }; }
            memcpy(g_bi + n * 6, z, sizeof z); n++;
        }
    }
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    if (n) SDL_RenderGeometry(R, NULL, g_bv, n * 4, g_bi, n * 6);
}

static void vr_eye(int e, SDL_Rect clip) {
    float off = (e ? .5f : -.5f) * .063f;
    SDL_RenderSetClipRect(R, &clip);
    g_ve.cx = g_vr.w / 2.f + (g_vr.v[VO_SHIFT] + (e ? .5f : -.5f) * g_vr.v[VO_SEP]) * g_ve.ppm; g_ve.cy = g_vr.h / 2.f;
    for (int k = 0; k < 3; k++) vr_ball(k, off);                 /* back to front */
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
        int x = g_vr.w / 2 - u * 12, y = u * 3, w = u * 24, h = u * 3; char s[40];
        col(BLACK_); fill(x, y, w, h * (VO_LENS + 1)); col(WHITE_); frame(x, y, w, h * (VO_LENS + 1));
        int by = y + h * VO_LENS; text_c(F_BOLD, u, x + w / 6.f, by + u, WHITE_, "DEFAULTS"); text_c(F_BOLD, u, x + w / 2.f, by + u, WHITE_, g_vr.set == 1 ? "SPHERES" : "LENSES"); text_c(F_BOLD, u, x + w * 5 / 6.f, by + u, MONO_OR, "DONE");
        if (g_vr.set == 1) for (int i = 0; i < VO_LENS; i++, y += h) {
            snprintf(s, sizeof s, "%g %s", g_vr.v[i], VOPT[i].unit);
            text(F_SEMI, u, x + u, y + u, WHITE_, VOPT[i].name);
            text_c(F_BOLD, u * 3 / 2, x + u * 12, y + u * 3 / 4, WHITE_, "-"); text_c(F_BOLD, u, x + u * 17, y + u, WHITE_, s); text_c(F_BOLD, u * 3 / 2, x + u * 22, y + u * 3 / 4, WHITE_, "+");
        } else {
            for (int i = 0; i < 3; i++) {                        /* one row per sphere; - value + three times */
                int yy = y + i * h; text(F_BOLD, u, x + u, yy + u, MONO_OR, BALL_NAME[i]);
                for (int k = 0; k < 3; k++) { int o = VO_BALL + i * 3 + k; float cx = x + u * (8.5f + 6 * k);
                    snprintf(s, sizeof s, "%g %s", roundf(g_vr.v[o] * 10) / 10, VOPT[o].unit); text_c(F_SEMI, u * 3 / 5, cx, yy + u / 3, WHITE_, VOPT[o].name); text_c(F_BOLD, u * 4 / 5, cx, yy + u * 6 / 5, WHITE_, s);
                    text_c(F_BOLD, u * 3 / 2, cx - u * 2.3f, yy + u * 3 / 4, WHITE_, "-"); text_c(F_BOLD, u * 3 / 2, cx + u * 2.3f, yy + u * 3 / 4, WHITE_, "+"); }
            }
            int n = 0, yy = y + 3 * h;                           /* the VISUAL layers that are on: tap = next sphere */
            for (int i = 0; i < mono_st_count() && n < 6; i++) if (mono_st_on(i)) {
                int cx = x + u + (n % 3) * u * 22 / 3, cy = yy + n / 3 * h; n++;
                text(F_SEMI, u * 7 / 10, cx, cy + u / 2, WHITE_, mono_st_name(i)); text(F_BOLD, u * 7 / 10, cx, cy + u * 3 / 2, MONO_OR, BALL_NAME[mono_st_ball(i)]);
            }
            if (!n) text(F_SEMI, u * 7 / 10, x + u, yy + u, WHITE_, "Layers turned on in VISUAL show here. Tap one to change its sphere.");
        }
    }
    text_flush();
}
/* a touch on the glass, in screen pixels. 1 = used here; 0 = x, y now hold the place in the app being looked at */
int mono_vr_touch(int *px, int *py, int what) {
    int u = vr_u(), x = *px, y = *py;
    if (what == 0) {
        if (g_vr.set) {
            int x0 = g_vr.w / 2 - u * 12, i = y < u * 3 ? -1 : (y - u * 3) / (u * 3), rx = x - x0, o = -1; float d = 0;
            if (rx < 0 || rx >= u * 24 || i < 0 || i > VO_LENS) { g_vr.set = 0; return 1; }
            if (i == VO_LENS) {
                int a = g_vr.set == 1 ? 0 : VO_BALL, b = g_vr.set == 1 ? VO_LENS : VO_N;
                if (rx < u * 8) { for (int k = a; k < b; k++) g_vr.v[k] = VOPT[k].def; vr_save(); } else g_vr.set = rx < u * 16 ? 3 - g_vr.set : 0;
                return 1;
            }
            if (g_vr.set == 1) { o = i; d = rx < u * 10 ? 0 : rx < u * 17 ? -1 : 1; }
            else if (i < 3) { int k = (int)((rx - u * 5.5f) / (u * 6)); if (rx >= u * 5.5f && k < 3) { o = VO_BALL + i * 3 + k; d = rx < u * (8.5f + 6 * k) ? -1 : 1; } }
            else { int want = (i - 3) * 3 + (rx - u) * 3 / (u * 22), n = 0; for (int q = 0; q < mono_st_count() && n < 6; q++) if (mono_st_on(q) && n++ == want) { mono_st_ball_set(q, mono_st_ball(q) + 1); break; } }
            if (o >= 0) { float v = g_vr.v[o] + d * VOPT[o].step; g_vr.v[o] = v < VOPT[o].lo ? VOPT[o].lo : v > VOPT[o].hi ? VOPT[o].hi : v; vr_save(); }
            return 1;
        }
        if (y < u * 4 && x < u * 6) { mono_vr_toggle(R); return 1; }
        if (y < u * 4 && x > g_vr.w - u * 6) { g_vr.set = 1; return 1; }
        int gx, gy, in = vr_gaze(&gx, &gy);
        if (in && gy >= VR_UIH) { for (int i = 0; i < 3; i++) { SDL_Rect q = vr_tile(i); if (gx >= q.x && gx < q.x + q.w) { vr_fire(i); return 1; } } return 1; }
        if (!in || !g_vr.panel || now_seconds() - g_vr.t0 < 5) return 1;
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
    SDL_SetRenderTarget(r, g_vr.ui); ui_draw(r); vr_strip(now); SDL_SetRenderTarget(r, NULL);
    if (!g_vr.on) return;                                        /* EXIT was looked at */
    if (!g_mono.on || !g_vr.panel || g_ui.settings || g_ui.browser) mono_tick(now);
    float size = g_vr.v[VO_SIZE], sep = g_vr.v[VO_SEP];
    g_ve.ppm = g_vr.ppm > 0 ? g_vr.ppm : fminf(g_vr.h / (size + 6), g_vr.w / (sep + size + 8));   /* a computer: fit the window */
    g_ve.half = fminf(size, g_vr.h / g_ve.ppm - 1) / 80; g_ve.k = g_vr.v[VO_CURVE] / 100; g_ve.tan = vr_bend(g_ve.half);
    SDL_RenderSetClipRect(r, NULL); SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND); col(BLACK_); SDL_RenderClear(r);
    int mid = g_vr.w / 2 + (int)(g_vr.v[VO_SHIFT] * g_ve.ppm);
    vr_eye(0, (SDL_Rect){ 0, 0, mid - 2, g_vr.h }); vr_eye(1, (SDL_Rect){ mid + 2, 0, g_vr.w - mid - 2, g_vr.h });
    vr_glass_ui();
}
void mono_vr_frame(SDL_Renderer *r) { if (g_vr.on) vr_draw(r); else ui_draw(r); }
