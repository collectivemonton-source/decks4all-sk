/* STACK_V1: video FX as a stack of layers, like Monton's OBS filter chain.
 * Included by monolith.c (uses its frame buffers). A layer is a preset: a
 * name, an eye (on/off), an engine, its settings and a dry / wet. Layers run
 * top to bottom on the 384x216 frame, after the DJ FX (the mix's own glitch,
 * which is the fixed first row).
 *
 * Engines are CPU ports of Monton's OBS shaders (mnlth_organic_matter_004,
 * mnlth_datamosh_extreme_003, mnlth_time_field_004, .effect files in
 * C:\ProgramData\obs-studio\plugins\mnlth-*\data) plus the six MONOLITH FX.
 * Organic Matter computes its warp on a 1/4 grid and interpolates, to fit the
 * frame time on the Ally's CPU. */

static const char *EN_NAME[EN_N] = { "ORGANIC MATTER", "DATAMOSH", "TIME FIELD", "KALEIDO", "MIRROR", "THERMAL", "FEEDBACK", "INVERT", "HUE" };
/* settings per engine: name, low, high, default, step label kind (0 number 0-100, 1 raw, 2 px) */
typedef struct { const char *name; float lo, hi, def; int kind; } EnPar;
static const EnPar EN_P[EN_N][6] = {
    { { "DEFORM", 0, 1, .7f, 0 }, { "TURBULENCE", 0, 1, .4f, 0 }, { "SPEED", 0, 3, 1.f, 1 }, { "AUDIO", 0, 2, 1.f, 1 } },
    { { "MEMORY", 0, 1, .3f, 0 }, { "VECTOR GAIN", 0, 12, 5.f, 1 }, { "SEARCH", 1, 20, 13, 2 }, { "MACROBLOCK", 4, 64, 16, 2 }, { "ACTIVITY", 0, 1, .7f, 0 }, { "CORRUPTION", 0, 1, .5f, 0 } },
    { { "DEPTH", 0, 1, .5f, 0 }, { "SHAPE", .25f, 4, 1.5f, 1 }, { "REVERSE", 0, 1, 1, 0 } },
};
static const int EN_NP[EN_N] = { 4, 6, 3, 0, 0, 0, 0, 0, 0 };
static const char *EN_MODES[EN_N][4] = { { 0 }, { "I-KILL", "P-BLOOM", "BUFFER CORRUPTION" }, { "VERTICAL", "HORIZONTAL", "RADIAL", "BRIGHTNESS" } };
static const int EN_NM[EN_N] = { 0, 3, 4 };

#define ST_MAX 24   /* FXSTUCK_V1: was 16; a full stack left no room for the LIVE layer pads (FEEDBACK did nothing) */
#define TF_N 8
typedef struct {
    char name[24]; int eng, on, mode, freeze; float wet, p[6];
    /* run state */
    uint32_t *hist, *prev, *tf;      /* datamosh history / previous input; time field ring */
    int tf_head, tf_count; double phase, trig_until, cyc;
} SLayer;
static SLayer g_st[ST_MAX];
static int g_nst, g_ssel = -1;       /* -1: DJ FX selected */
static int g_djfx_on = 1; static float g_djfx_wet = 1;
/* LIVESEP_V1 (Monton 12-25 "aparta las capas de live por debajo"): the LIVE tab's six layers live apart
 * from the VISUAL list and run under it (after DJ FX, before the first VISUAL layer). */
static struct { int on; float wet; } g_livel[6] = { { 0, 1 }, { 0, 1 }, { 0, .8f }, { 0, .6f }, { 0, 1 }, { 0, 1 } };
static uint32_t g_base[MW * MH];     /* the mix before the DJ FX (for the DJ FX eye / wet) */
static char g_stack_path[1100];

static void layer_free(SLayer *L) { free(L->hist); free(L->prev); free(L->tf); L->hist = L->prev = L->tf = NULL; L->tf_count = 0; }
static void layer_defaults(SLayer *L) { for (int i = 0; i < 6; i++) L->p[i] = i < EN_NP[L->eng] ? EN_P[L->eng][i].def : 0; L->mode = 0; L->freeze = 0; }
static SLayer *stack_add(int eng, const char *name, float wet, int on) {
    if (g_nst >= ST_MAX) return NULL;
    SLayer *L = &g_st[g_nst++]; memset(L, 0, sizeof *L);
    L->eng = eng; L->on = on; L->wet = wet; layer_defaults(L);
    snprintf(L->name, sizeof L->name, "%s", name ? name : EN_NAME[eng]);
    return L;
}
/* Monton's OBS presets ("Captura de ventana 2", read 2026-12-24); OBS px are on a 1920 canvas */
typedef struct { const char *name; int eng, on; float wet; int mode; float p[6]; int freeze; } ObsPre;
static const ObsPre OBS_PRE[] = {
    { "WUBBLE",          EN_ORGANIC, 0, 1.00f, 0, { .98f, .24f, 2.68f, .95f } },
    { "PIXEALATE",       EN_DATAMOSH, 0, .64f, 0, { .158f, 3.1f, 13, 8, 1.0f, 1.0f } },
    { "BLOBS",           EN_ORGANIC, 0, .94f, 0, { 1.0f, 1.0f, .11f, 2.0f } },
    { "ORGANIC MATTER",  EN_ORGANIC, 1, 1.00f, 0, { .89f, .10f, 2.89f, 1.0f } },
    { "EYES",            EN_TIME, 1, .87f, 2, { .93f, 2.3f, 1 } },
    { "PIXEL FREEZE",    EN_DATAMOSH, 1, .90f, 1, { .032f, 1.7f, 16, 8, .79f, 1.0f } },
    { "ORGANIC MATTER 2",EN_ORGANIC, 0, 1.00f, 0, { 1.0f, .40f, .22f, 1.0f } },
    { "SMOKE",           EN_ORGANIC, 1, .44f, 0, { .68f, 1.0f, 2.84f, 2.0f } },
    { "STABILIZER",      EN_DATAMOSH, 1, .93f, 0, { 1.0f, 11.3f, 7, 50, .7f, .5f } },
    { "DESINTEGRATE",    EN_DATAMOSH, 0, 1.00f, 2, { .782f, 5.6f, 20, 8, 1.0f, .38f } },
    { "BIG PIXELS",      EN_DATAMOSH, 1, .28f, 0, { .3f, 12.0f, 10, 64, .49f, .5f } },
};
#define N_OBS_PRE ((int)(sizeof OBS_PRE / sizeof OBS_PRE[0]))
static SLayer *stack_add_pre(int i, int on) {
    const ObsPre *q = &OBS_PRE[i];
    SLayer *L = stack_add(q->eng, q->name, q->wet, on);
    if (L) { L->mode = q->mode; L->freeze = q->freeze; for (int k = 0; k < EN_NP[q->eng]; k++) L->p[k] = q->p[k]; }
    return L;
}
static void stack_default(void) {
    for (int i = 0; i < g_nst; i++) layer_free(&g_st[i]);
    g_nst = 0;
    for (int i = 0; i < N_OBS_PRE; i++) stack_add_pre(i, 0);    /* his chain, all off: he turns on what he wants */
}
static void stack_save(void) {
    if (!g_stack_path[0]) return;
    FILE *f = fopen(g_stack_path, "w"); if (!f) return;
    fprintf(f, "djfx\t%d\t%.3f\n", g_djfx_on, g_djfx_wet);
    for (int i = 0; i < 6; i++) fprintf(f, "live\t%d\t%d\t%.3f\n", i, g_livel[i].on, g_livel[i].wet);   /* LIVESEP_V1 */
    for (int i = 0; i < g_nst; i++) { SLayer *L = &g_st[i];
        fprintf(f, "layer\t%s\t%d\t%d\t%.3f\t%d\t%d", L->name, L->eng, L->on, L->wet, L->mode, L->freeze);
        for (int k = 0; k < 6; k++) fprintf(f, "\t%.4f", L->p[k]);
        fputc('\n', f); }
    for (int i = 0; i < MO_N; i++) if (g_mono.lock[i]) fprintf(f, "djlock\t%d\t%.4f\n", i, g_mono.ovr[i]);   /* AUTOSAVE_V1: locked DJ FX faders */
    sh_save(f);                                        /* SHADER_V1 */
    fclose(f);
}
/* AUTOSAVE_V1: how he left it is how it opens. Any change to the stack (eyes, mix, faders, modes,
 * order, add/remove) or to a locked DJ FX fader is written 1.5 s after the last touch. */
static unsigned stack_sig(void) {
    unsigned h = 2166136261u; const unsigned char *b;
#define SIG(x) do { b = (const unsigned char *)&(x); for (size_t z = 0; z < sizeof(x); z++) h = (h ^ b[z]) * 16777619u; } while (0)
    SIG(g_nst); SIG(g_djfx_on); SIG(g_djfx_wet); SIG(g_livel);
    for (int i = 0; i < g_nst; i++) { SLayer *L = &g_st[i]; SIG(L->name); SIG(L->eng); SIG(L->on); SIG(L->mode); SIG(L->freeze); SIG(L->wet); SIG(L->p); }
    for (int i = 0; i < MO_N; i++) { int l = g_mono.lock[i]; SIG(l); if (l) SIG(g_mono.ovr[i]); }
    { int c = sh_saved_cur(); SIG(c); } for (int i = 0; i < g_nsh; i++) if (g_shd[i].touched && !g_shd[i].gone) { SIG(g_shd[i].name); SIG(g_shd[i].ch0); SIG(g_shd[i].p); }   /* SHADER_V1 */
#undef SIG
    return h;
}
static unsigned g_sig_saved; static double g_sig_at; static unsigned g_sig_last;
static int stack_read(const char *path);
/* UNDO_V1 (Ctrl+Z / UNDO): every saved change of the stack keeps the file it replaced
 * (monolith_fx_stack.txt.undoN, last 30), and a removed image is an undo step too. */
#define UNDO_N 30
static char g_undo_kind[UNDO_N]; static int g_undo_n, g_undo_top;
static void undo_slot(int k, char *b, size_t n) { snprintf(b, n, "%s.undo%d", g_stack_path, k); }
static void undo_push(int kind) { g_undo_kind[g_undo_top] = (char)kind; g_undo_top = (g_undo_top + 1) % UNDO_N; if (g_undo_n < UNDO_N) g_undo_n++; }
static void undo_push_stack(void) {
    FILE *a = fopen(g_stack_path, "rb"); if (!a) return;
    char p[1200]; undo_slot(g_undo_top, p, sizeof p); FILE *b = fopen(p, "wb");
    if (b) { char buf[4096]; size_t r; while ((r = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, r, b); fclose(b); undo_push(0); }
    fclose(a);
}
void mono_undo_push_image(void) { undo_push(1); }
int mono_undo(void) {
    if (room_guest()) { ui_toast("ONLY THE HOST CAN UNDO"); return 0; }
    if (stack_sig() != g_sig_saved && stack_read(g_stack_path)) { g_sig_saved = g_sig_last = stack_sig(); ui_toast("UNDO: LAYERS AS BEFORE"); return 1; }   /* the change not saved yet */
    if (!g_undo_n) { ui_toast("NOTHING TO UNDO"); return 0; }
    g_undo_top = (g_undo_top + UNDO_N - 1) % UNDO_N; g_undo_n--;
    if (g_undo_kind[g_undo_top] == 1) { int ok = mono_image_undo(); ui_toast(ok ? "UNDO: IMAGE BACK" : "UNDO: IMAGE NOT FOUND"); return ok; }
    char p[1200]; undo_slot(g_undo_top, p, sizeof p);
    if (!stack_read(p)) { ui_toast("UNDO: NOTHING SAVED"); return 0; }
    stack_save(); g_sig_saved = g_sig_last = stack_sig();
    ui_toast("UNDO: LAYERS AS BEFORE"); return 1;
}
static void stack_autosave(double now) {
    if (room_guest()) return;                          /* ROOM_V1: those are the host's layers */
    unsigned s = stack_sig();
    if (s != g_sig_last) { g_sig_last = s; g_sig_at = now; return; }
    if (s != g_sig_saved && now - g_sig_at >= (getenv("OD2_TEST") ? 0 : 1.5)) { undo_push_stack(); stack_save(); g_sig_saved = s; }
}
static void stack_load(const char *dir) {
    snprintf(g_stack_path, sizeof g_stack_path, "%s/monolith_fx_stack.txt", dir ? dir : ".");
    int had = stack_read(g_stack_path);
    g_sig_saved = g_sig_last = stack_sig();   /* AUTOSAVE_V1: what was loaded is already on disk */
    if (!had) g_sig_saved = 0;                 /* no file yet: write the default one, so UNDO has a start */
}
static int stack_read(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { stack_default(); return 0; }
    for (int i = 0; i < g_nst; i++) layer_free(&g_st[i]);
    g_nst = 0; char ln[512]; sh_read_reset();
    while (fgets(ln, sizeof ln, f)) {
        char nm[64]; int e, on, mo, fr; float w, p[6] = { 0 };
        if (sh_read_line(ln)) continue;
        if (sscanf(ln, "djfx\t%d\t%f", &g_djfx_on, &g_djfx_wet) == 2) continue;
        { int k, o; float v; if (sscanf(ln, "live\t%d\t%d\t%f", &k, &o, &v) == 3) { if (k >= 0 && k < 6) { g_livel[k].on = o; g_livel[k].wet = v; } continue; } }
        { int k; float v; if (sscanf(ln, "djlock\t%d\t%f", &k, &v) == 2) { if (k >= 0 && k < MO_N) { g_mono.lock[k] = 1; g_mono.ovr[k] = v; } continue; } }
        if (sscanf(ln, "layer\t%63[^\t]\t%d\t%d\t%f\t%d\t%d\t%f\t%f\t%f\t%f\t%f\t%f", nm, &e, &on, &w, &mo, &fr, &p[0], &p[1], &p[2], &p[3], &p[4], &p[5]) >= 6 && e >= 0 && e < EN_N) {
            SLayer *L = stack_add(e, nm, w, on); if (!L) break;
            L->mode = mo; L->freeze = fr; memcpy(L->p, p, sizeof p);
        }
    }
    fclose(f);
    if (!g_nst) stack_default();
    if (g_ssel >= g_nst) g_ssel = -1;
    return 1;
}

/* ---- the engines --------------------------------------------------------- */
static float om_hash(float x, float y) {
    float a = x * .1031f, b = y * .1031f, c = x * .1031f; a -= floorf(a); b -= floorf(b); c -= floorf(c);
    float d = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f); a += d; b += d; c += d;
    float r = (a + b) * c; return r - floorf(r);
}
static float om_noise(float x, float y) {
    float ix = floorf(x), iy = floorf(y), fx = x - ix, fy = y - iy, ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
    float a = om_hash(ix, iy), b = om_hash(ix + 1, iy), c = om_hash(ix, iy + 1), d = om_hash(ix + 1, iy + 1);
    return ((a + (b - a) * ux) * (1 - uy) + (c + (d - c) * ux) * uy) * 2 - 1;
}
static float om_fbm(float x, float y) {
    float v = 0, a = .5f;
    for (int k = 0; k < 4; k++) { v += a * om_noise(x, y); float nx = (.8f * x - .6f * y) * 2.03f + 1.7f, ny = (.6f * x + .8f * y) * 2.03f + 9.2f; x = nx; y = ny; a *= .5f; }
    return v;
}
static inline int mirror_i(int v, int n) { if (v < 0) v = -v - 1; v %= 2 * n; return v < n ? v : 2 * n - 1 - v; }
#define OGX (MW / 4 + 1)
#define OGY (MH / 4 + 1)
typedef struct { SLayer *L; uint32_t *t; float tt, audio, def, def0, turb, breath, freq, ca; double now; float kick; const uint8_t *age; } FxJob;
static float g_owx[OGY][OGX], g_owy[OGY][OGX];
static void org_grid(int y0, int y1, void *v) {
    const FxJob *J = v; float tt = J->tt, audio = J->audio, def = J->def, def0 = J->def0, turb = J->turb, breath = J->breath, freq = J->freq, aspect = (float)MW / MH;
    for (int gy = y0; gy < y1; gy++) for (int gx = 0; gx < OGX; gx++) {
        float u = gx * 4.f / MW, v = gy * 4.f / MH, px = (u - .5f) * aspect, py = v - .5f;
        float local = om_noise(px * 1.5f + tt * .2f, py * 1.5f - tt * .15f);
        float sc = 1 + def * (.035f * breath + .02f * local) + audio * .04f * def0; px /= sc; py /= sc;
        float fx = px * freq, fy = py * freq;
        float qx = om_fbm(fx, fy + tt * .35f), qy = om_fbm(fx + 5.2f - tt * .3f, fy + 1.3f);
        float rx = om_fbm(fx + 3 * turb * qx + 1.7f + tt * .15f, fy + 3 * turb * qy + 9.2f + tt * .15f);
        float ry = om_fbm(fx + 3 * turb * qx + 8.3f - tt * .12f, fy + 3 * turb * qy + 2.8f - tt * .12f);
        float wxx = qx + (rx - qx) * turb, wyy = qy + (ry - qy) * turb;
        px += wxx * def * .08f; py += wyy * def * .08f;
        g_owx[gy][gx] = (px / aspect + .5f) * MW; g_owy[gy][gx] = (py + .5f) * MH;   /* where this point reads from */
    }
}
static void org_px(int y0, int y1, void *v) {
    const FxJob *J = v; float def = J->def, ca = J->ca; uint32_t *t = J->t;
    for (int y = y0; y < y1; y++) { int gy = y >> 2; float fy = (y & 3) / 4.f;
        for (int x = 0; x < MW; x++) { int gx = x >> 2; float fx = (x & 3) / 4.f;
            float sx = (g_owx[gy][gx] * (1 - fx) + g_owx[gy][gx + 1] * fx) * (1 - fy) + (g_owx[gy + 1][gx] * (1 - fx) + g_owx[gy + 1][gx + 1] * fx) * fy;
            float sy = (g_owy[gy][gx] * (1 - fx) + g_owy[gy][gx + 1] * fx) * (1 - fy) + (g_owy[gy + 1][gx] * (1 - fx) + g_owy[gy + 1][gx + 1] * fx) * fy;
            float dxw = sx - (x + .5f), dyw = sy - (y + .5f);
            int ix = mirror_i((int)sx, MW), iy = mirror_i((int)sy, MH);
            int cx = (int)(dxw * ca * 0.05f);
            uint32_t m = g_out[iy * MW + ix], r = g_out[iy * MW + mirror_i(ix + cx, MW)], b = g_out[iy * MW + mirror_i(ix - cx, MW)];
            int sh = (int)((dxw + dyw) * .7071f * .06f * def * 40);
            t[y * MW + x] = RGB_(clampi(R_(r) + sh, 0, 255), clampi(G_(m) + sh, 0, 255), clampi(B_(b) + sh, 0, 255));
        }
    }
}
static void en_organic(SLayer *L, uint32_t *t, float dt, float kick) {
    float def0 = L->p[0], turb = L->p[1], speed = L->p[2], are = L->p[3];
    L->phase += dt * speed;
    float tt = (float)L->phase, audio = kick * are, def = def0 * (1 + audio * 1.5f);
    FxJob J = { .L = L, .t = t, .tt = tt, .audio = audio, .def = def, .def0 = def0, .turb = turb, .breath = sinf(tt * 1.1f) * .6f + sinf(tt * .37f + 1.7f) * .4f,
                .freq = 1.2f + (4.5f - 1.2f) * turb, .ca = def * .004f * (1 + audio) * MW };
    par_rows(org_grid, OGY, 1, &J); par_rows(org_px, MH, 1, &J);
}
static inline int lum8(uint32_t c) { return (R_(c) * 54 + G_(c) * 183 + B_(c) * 19) >> 8; }
static float hash2(float x, float y) { float r = sinf(x * 127.1f + y * 311.7f) * 43758.5453f; return r - floorf(r); }
static void dm_rows(int y0, int y1, void *v) {
    const FxJob *J = v; SLayer *L = J->L; uint32_t *t = J->t; double now = J->now; float kick = J->kick;
    float keep0 = L->p[0], drift = L->p[1], act = L->p[4], corr = L->p[5];
    int search = (int)fmaxf(1, L->p[2] * MW / 1920.f * 2), blk = (int)fmaxf(2, L->p[3] * MW / 1920.f);
    float trig = now < L->trig_until ? 1.f : kick > .6f ? .5f : 0.f;
    double cycle = floor(L->cyc / 4);
    for (int by = y0; by < y1; by += blk) for (int bx = 0; bx < MW; bx += blk) {
        int cx = clampi(bx + blk / 2, 0, MW - 1), cy = clampi(by + blk / 2, 0, MH - 1);
        /* motion: compare 3 points of this block against 9 offsets in the previous input */
        int a0 = lum8(g_out[cy * MW + cx]), a1 = lum8(g_out[cy * MW + clampi(cx + search, 0, MW - 1)]), a2 = lum8(g_out[clampi(cy + search, 0, MH - 1) * MW + cx]);
        int best = 1 << 30, mvx = 0, mvy = 0, zero = 0;
        for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) {
            int px = clampi(cx + ox * search, 0, MW - 1), py = clampi(cy + oy * search, 0, MH - 1);
            int e = abs(a0 - lum8(L->prev[py * MW + px])) + abs(a1 - lum8(L->prev[py * MW + clampi(px + search, 0, MW - 1)])) + abs(a2 - lum8(L->prev[clampi(py + search, 0, MH - 1) * MW + px]));
            if (!ox && !oy) zero = e;
            if (e < best) { best = e; mvx = ox; mvy = oy; }
        }
        int conf = zero - best > 6;
        float rnd = hash2(bx / (float)blk + (float)cycle * 13, by / (float)blk + (float)cycle * 7);
        int gate = rnd >= 1 - fminf(1, act + trig * .45f);
        float jx = hash2(bx + 19.f + (float)cycle, by * 1.f) * 2 - 1, jy = hash2(bx * 1.f, by + 67.f + (float)cycle) * 2 - 1;
        float offx = conf && gate ? mvx * search * drift * .5f : 0, offy = conf && gate ? mvy * search * drift * .5f : 0;
        float keep = keep0, damage = gate * corr;
        if (L->mode == 0) { if (!conf) { offx += roundf(jx * 3) * gate * trig; offy += roundf(jy * 3) * gate * trig; } keep = keep0 + (1 - keep0) * trig; }
        else if (L->mode == 1) { if (!conf) { offx += roundf(jx * 3) * gate * .35f; offy += roundf(jy * 3) * gate * .35f; } offx *= 1 + trig * 1.5f; offy *= 1 + trig * 1.5f; keep = fmaxf(keep0, .5f + trig * .5f); }
        else { offx += roundf(jx * 6) * blk * damage * (.65f + trig); offy += roundf(jy * 6) * blk * damage * (.65f + trig); keep = keep0 + (1 - keep0) * damage; }
        int ka = (int)(fminf(1, fmaxf(0, keep)) * 256), kb = 256 - ka, ox = (int)offx, oy = (int)offy;
        int levels = (int)(64 - 57 * damage);
        for (int y = by; y < by + blk && y < MH; y++) for (int x = bx; x < bx + blk && x < MW; x++) {
            uint32_t c = g_out[y * MW + x], o = L->hist[clampi(y + oy, 0, MH - 1) * MW + clampi(x + ox, 0, MW - 1)];
            if (L->mode == 2 && damage > 0) { int q = 256 / (levels > 1 ? levels : 2); o = RGB_(R_(o) / q * q, G_(o) / q * q, B_(o) / q * q); }
            t[y * MW + x] = RGB_((R_(c) * kb + R_(o) * ka) >> 8, (G_(c) * kb + G_(o) * ka) >> 8, (B_(c) * kb + B_(o) * ka) >> 8);
        }
    }
}
static void en_datamosh(SLayer *L, uint32_t *t, double now, float kick) {
    if (!L->hist) { L->hist = malloc(sizeof(uint32_t) * MW * MH); L->prev = malloc(sizeof(uint32_t) * MW * MH);
        memcpy(L->hist, g_out, sizeof(uint32_t) * MW * MH); memcpy(L->prev, g_out, sizeof(uint32_t) * MW * MH); }
    L->cyc += 1;
    FxJob J = { .L = L, .t = t, .now = now, .kick = kick }; par_rows(dm_rows, MH, (int)fmaxf(2, L->p[3] * MW / 1920.f), &J);
    memcpy(L->prev, g_out, sizeof(uint32_t) * MW * MH);
    memcpy(L->hist, t, sizeof(uint32_t) * MW * MH);
}
static void tf_rows(int y0, int y1, void *v) {
    const FxJob *J = v; SLayer *L = J->L; uint32_t *t = J->t; const uint8_t *age_of = J->age;
    for (int y = y0; y < y1; y++) for (int x = 0; x < MW; x++) {
        uint32_t cur = g_out[y * MW + x];
        float f = L->mode == 1 ? x / (float)MW : L->mode == 2 ? fminf(1, sqrtf((x / (float)MW - .5f) * (x / (float)MW - .5f) + (y / (float)MH - .5f) * (y / (float)MH - .5f)) * 1.41421f) : L->mode == 3 ? lum8(cur) / 255.f : y / (float)MH;
        int age = age_of[(int)(f * 1023 + .5f)];
        t[y * MW + x] = !age ? cur : L->tf[(size_t)((L->tf_head - age + TF_N * 2) % TF_N) * MW * MH + y * MW + x];
    }
}
static void en_time(SLayer *L, uint32_t *t) {
    if (!L->tf) { L->tf = malloc(sizeof(uint32_t) * MW * MH * TF_N); L->tf_count = 0; L->tf_head = 0; }
    float depth = L->p[0], curve = L->p[1], rev = L->p[2]; int n = L->tf_count; uint8_t age[1024];
    for (int i = 0; i < 1024; i++) { float f = i / 1023.f; f = f + ((1 - f) - f) * rev; f = powf(fmaxf(0, fminf(1, f)), curve); int a = (int)(f * depth * n + .5f); age[i] = (uint8_t)(a < 0 ? 0 : a > n ? n : a); }
    FxJob J = { .L = L, .t = t, .age = age }; par_rows(tf_rows, MH, 1, &J);
    if (!L->freeze || L->tf_count < TF_N) {
        memcpy(L->tf + (size_t)L->tf_head * MW * MH, g_out, sizeof(uint32_t) * MW * MH);
        L->tf_head = (L->tf_head + 1) % TF_N; if (L->tf_count < TF_N) L->tf_count++;
    }
}
static void en_classic(int which, uint32_t *t, double now, float kick);   /* the six MONOLITH FX, below */

static void stack_run_(double now, float kick);
static void stack_run(double now, float kick) {   /* OD2_STACK_MS=1 prints the stack's cost */
    static int dbg = -1; if (dbg < 0) dbg = getenv("OD2_STACK_MS") != NULL;
    stack_autosave(now);                                  /* AUTOSAVE_V1 */
    if (!dbg) { stack_run_(now, kick); return; }
    static double acc, t0; static int n; double a = now_seconds(); stack_run_(now, kick); acc += now_seconds() - a; n++;
    if (now - t0 > 1) { fprintf(stderr, "STACK %d layers on: %.2f ms/frame\n", ({ int c = 0; for (int i = 0; i < g_nst; i++) c += g_st[i].on; c; }), acc * 1000 / n); acc = 0; n = 0; t0 = now; }
}
static void stack_run_(double now, float kick) {
    static double last; float dt = last > 0 ? (float)(now - last) : 1 / 30.f; if (dt > .1f) dt = .1f; last = now;
    /* DJ FX: its eye and dry / wet against the mix before it */
    float dw = g_djfx_on ? g_djfx_wet : 0;
    for (int m = 0; m < MO_N; m++) if (g_mono.held[m]) { dw = 1; break; }   /* FXSTUCK_V1: a pad or fader held by hand always shows, even with DJ FX off */
    if (dw < .999f) { int a = (int)(dw * 256), b = 256 - a;
        for (int i = 0; i < MW * MH; i++) { uint32_t c = g_out[i], f = g_base[i];
            g_out[i] = RGB_((R_(c) * a + R_(f) * b) >> 8, (G_(c) * a + G_(f) * b) >> 8, (B_(c) * a + B_(f) * b) >> 8); } }
    for (int i = 0; i < 6; i++) if (g_livel[i].on && g_livel[i].wet >= .01f) { en_classic(i, g_ltmp, now, kick); blend_into(g_ltmp, g_livel[i].wet); }   /* LIVESEP_V1 */
    for (int i = 0; i < g_nst; i++) {
        SLayer *L = &g_st[i];
        if (!L->on || L->wet < .01f) { if (L->tf || L->hist) layer_free(L); continue; }
        uint32_t *t = g_ltmp;
        switch (L->eng) {
        case EN_ORGANIC: en_organic(L, t, dt, kick); break;
        case EN_DATAMOSH: en_datamosh(L, t, now, kick); break;
        case EN_TIME: en_time(L, t); break;
        default: en_classic(L->eng - EN_KALEIDO, t, now, kick);
        }
        blend_into(t, L->wet);
    }
}

/* ---- API for the screen (ui) ------------------------------------------------ */
int   mono_st_count(void) { return g_nst; }
const char *mono_st_name(int i) { return i >= 0 && i < g_nst ? g_st[i].name : ""; }
const char *mono_st_engine(int i) { return i >= 0 && i < g_nst ? EN_NAME[g_st[i].eng] : "FOLLOWS THE MIX"; }
int   mono_st_eng(int i) { return i >= 0 && i < g_nst ? g_st[i].eng : -1; }
int   mono_st_on(int i) { return i < 0 ? g_djfx_on : i < g_nst ? g_st[i].on : 0; }
float mono_st_wet(int i) { return i < 0 ? g_djfx_wet : i < g_nst ? g_st[i].wet : 0; }
void  mono_st_set_on(int i, int on) { if (i < 0) g_djfx_on = on; else if (i < g_nst) g_st[i].on = on; }   /* its memory goes in stack_run, on the thread that uses it */
void  mono_st_set_wet(int i, float v) { v = v < 0 ? 0 : v > 1 ? 1 : v; if (i < 0) g_djfx_wet = v; else if (i < g_nst) g_st[i].wet = v; }
int   mono_st_sel(void) { return g_ssel; }
void  mono_st_select(int i) { g_ssel = i >= -1 && i < g_nst ? i : -1; }
int   mono_st_npar(int i) { return i >= 0 && i < g_nst ? EN_NP[g_st[i].eng] : 0; }
const char *mono_st_parname(int i, int k) { return i >= 0 && i < g_nst && k < EN_NP[g_st[i].eng] ? EN_P[g_st[i].eng][k].name : ""; }
float mono_st_par01(int i, int k) { if (i < 0 || i >= g_nst) return 0; const EnPar *p = &EN_P[g_st[i].eng][k]; return (g_st[i].p[k] - p->lo) / (p->hi - p->lo); }
void  mono_st_parset01(int i, int k, float v) { if (i < 0 || i >= g_nst) return; const EnPar *p = &EN_P[g_st[i].eng][k]; v = v < 0 ? 0 : v > 1 ? 1 : v; g_st[i].p[k] = p->lo + v * (p->hi - p->lo); }
void  mono_st_partext(int i, int k, char *b, int n) {
    if (i < 0 || i >= g_nst) { snprintf(b, n, "-"); return; }
    const EnPar *p = &EN_P[g_st[i].eng][k]; float v = g_st[i].p[k];
    if (p->kind == 0) snprintf(b, n, "%d", (int)lroundf((v - p->lo) / (p->hi - p->lo) * 100));
    else if (p->kind == 2) snprintf(b, n, "%d PX", (int)lroundf(v)); else snprintf(b, n, "%.2f", v);
}
int   mono_st_nmodes(int i) { return i >= 0 && i < g_nst ? EN_NM[g_st[i].eng] : 0; }
const char *mono_st_mode(int i) { return mono_st_nmodes(i) ? EN_MODES[g_st[i].eng][g_st[i].mode % EN_NM[g_st[i].eng]] : ""; }
void  mono_st_mode_step(int i, int d) { int n = mono_st_nmodes(i); if (n) g_st[i].mode = (g_st[i].mode + d + n) % n; }
void  mono_st_trigger(int i) { if (i >= 0 && i < g_nst) g_st[i].trig_until = now_seconds() + 1.3; }
void  mono_st_capture(int i) { if (i >= 0 && i < g_nst) layer_free(&g_st[i]); }
int   mono_st_freeze(int i) { return i >= 0 && i < g_nst ? g_st[i].freeze : 0; }
void  mono_st_toggle_freeze(int i) { if (i >= 0 && i < g_nst) g_st[i].freeze = !g_st[i].freeze; }
void  mono_st_move(int from, int to) {
    if (from < 0 || from >= g_nst || to < 0 || to >= g_nst || from == to) return;
    SLayer L = g_st[from];
    if (from < to) memmove(&g_st[from], &g_st[from + 1], sizeof(SLayer) * (to - from));
    else memmove(&g_st[to + 1], &g_st[to], sizeof(SLayer) * (from - to));
    g_st[to] = L;
    if (g_ssel == from) g_ssel = to;
}
int   mono_st_duplicate(int i) {
    if (i < 0 || i >= g_nst || g_nst >= ST_MAX) return -1;
    SLayer c = g_st[i]; c.hist = c.prev = c.tf = NULL; c.tf_count = 0;
    char nm[24]; snprintf(nm, sizeof nm, "%.20s 2", g_st[i].name); snprintf(c.name, sizeof c.name, "%s", nm);
    memmove(&g_st[i + 2], &g_st[i + 1], sizeof(SLayer) * (g_nst - i - 1)); g_st[i + 1] = c; g_nst++;
    g_ssel = i + 1; return i + 1;
}
void  mono_st_remove(int i) {
    if (i < 0 || i >= g_nst) return;
    layer_free(&g_st[i]); memmove(&g_st[i], &g_st[i + 1], sizeof(SLayer) * (g_nst - i - 1)); g_nst--;
    if (g_ssel >= g_nst) g_ssel = g_nst - 1;
}
int   mono_st_add_engine(int eng) { SLayer *L = stack_add(eng, NULL, 1, 1); if (!L) return -1; g_ssel = g_nst - 1; return g_ssel; }
int   mono_st_npresets(int eng) { int n = 0; for (int i = 0; i < N_OBS_PRE; i++) n += OBS_PRE[i].eng == eng; return n; }
const char *mono_st_preset(int eng, int k) { for (int i = 0; i < N_OBS_PRE; i++) if (OBS_PRE[i].eng == eng && !k--) return OBS_PRE[i].name; return ""; }
int   mono_st_preset_in_stack(int eng, int k) { const char *n = mono_st_preset(eng, k); for (int i = 0; i < g_nst; i++) if (!strcmp(g_st[i].name, n)) return 1; return 0; }
int   mono_st_add_preset(int eng, int k) { for (int i = 0; i < N_OBS_PRE; i++) if (OBS_PRE[i].eng == eng && !k--) { if (!stack_add_pre(i, 1)) return -1; g_ssel = g_nst - 1; return g_ssel; } return -1; }
void  mono_st_defaults(int i) {
    if (i < 0 || i >= g_nst) return;
    for (int k = 0; k < N_OBS_PRE; k++) if (!strcmp(OBS_PRE[k].name, g_st[i].name)) { g_st[i].mode = OBS_PRE[k].mode; for (int j = 0; j < 6; j++) g_st[i].p[j] = OBS_PRE[k].p[j]; g_st[i].wet = OBS_PRE[k].wet; return; }
    layer_defaults(&g_st[i]);
}
void  mono_st_save(void) { stack_save(); }
const char *mono_st_engname(int e) { return e >= 0 && e < EN_N ? EN_NAME[e] : ""; }
void mono_stack_bench(int n) {   /* test: cost of the stack as it is now, n frames */
    int on = 0; for (int i = 0; i < g_nst; i++) on += g_st[i].on;
    double t = now_seconds(); for (int k = 0; k < n; k++) stack_run_(t + k / 30.0, (k % 15) == 0); double d = now_seconds() - t;
    fprintf(stderr, "STACKBENCH %d layers on: %.2f ms/frame\n", on, d * 1000 / n);
    for (int i = 0; i < g_nst; i++) if (g_st[i].on) { int o[ST_MAX]; for (int j = 0; j < g_nst; j++) { o[j] = g_st[j].on; g_st[j].on = j == i; }
        double t1 = now_seconds(); for (int k = 0; k < n; k++) stack_run_(t1 + k / 30.0, 0); fprintf(stderr, "  %-18s %.2f ms\n", g_st[i].name, (now_seconds() - t1) * 1000 / n);
        for (int j = 0; j < g_nst; j++) g_st[j].on = o[j]; }
}

/* ROOM_V1: the layer list as bytes, for the other MONOLITHs in the room. The locks travel as controls. */
typedef struct { int32_t n, djfx_on; float djfx_wet; struct { int32_t on; float wet; } live[6]; } StHead;
typedef struct { char name[24]; int32_t eng, on, mode, freeze; float wet, p[6]; } StRow;
int mono_st_pack(uint8_t *b, int cap) {
    StHead h; memset(&h, 0, sizeof h); h.n = g_nst; h.djfx_on = g_djfx_on; h.djfx_wet = g_djfx_wet;
    for (int i = 0; i < 6; i++) { h.live[i].on = g_livel[i].on; h.live[i].wet = g_livel[i].wet; }
    int n = (int)(sizeof h + g_nst * sizeof(StRow)); if (n > cap) return 0;
    memcpy(b, &h, sizeof h);
    for (int i = 0; i < g_nst; i++) { SLayer *L = &g_st[i]; StRow r; memset(&r, 0, sizeof r); snprintf(r.name, sizeof r.name, "%s", L->name); r.eng = L->eng; r.on = L->on; r.mode = L->mode; r.freeze = L->freeze; r.wet = L->wet; memcpy(r.p, L->p, sizeof r.p); memcpy(b + sizeof h + i * sizeof r, &r, sizeof r); }
    return n;
}
unsigned mono_st_sig(void) {
    static uint8_t b[4096]; int n = mono_st_pack(b, sizeof b); unsigned h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
void mono_st_unpack(const uint8_t *b, int n) {
    StHead h; if (n < (int)sizeof h) return; memcpy(&h, b, sizeof h);
    if (h.n < 0 || h.n > ST_MAX || n != (int)(sizeof h + h.n * sizeof(StRow))) return;
    StRow r[ST_MAX]; memcpy(r, b + sizeof h, h.n * sizeof(StRow));
    for (int i = 0; i < h.n; i++) { if (r[i].eng < 0 || r[i].eng >= EN_N || !isfinite(r[i].wet)) return; for (int k = 0; k < 6; k++) if (!isfinite(r[i].p[k])) return; r[i].name[23] = 0; }
    g_djfx_on = h.djfx_on != 0; if (isfinite(h.djfx_wet)) g_djfx_wet = clampf(h.djfx_wet, 0, 1);
    for (int i = 0; i < 6; i++) { g_livel[i].on = h.live[i].on != 0; if (isfinite(h.live[i].wet)) g_livel[i].wet = clampf(h.live[i].wet, 0, 1); }
    for (int i = h.n; i < g_nst; i++) layer_free(&g_st[i]);
    for (int i = 0; i < h.n; i++) {
        SLayer *L = &g_st[i];
        if (i >= g_nst) memset(L, 0, sizeof *L); else if (L->eng != r[i].eng) { layer_free(L); memset(L, 0, sizeof *L); }
        snprintf(L->name, sizeof L->name, "%s", r[i].name); L->eng = r[i].eng; L->on = r[i].on != 0; L->freeze = r[i].freeze != 0;
        L->mode = EN_NM[L->eng] ? clampi(r[i].mode, 0, EN_NM[L->eng] - 1) : 0; L->wet = clampf(r[i].wet, 0, 1);
        for (int k = 0; k < 6; k++) L->p[k] = k < EN_NP[L->eng] ? clampf(r[i].p[k], EN_P[L->eng][k].lo, EN_P[L->eng][k].hi) : 0;
    }
    g_nst = h.n; if (g_ssel >= g_nst) g_ssel = g_nst - 1;
}
