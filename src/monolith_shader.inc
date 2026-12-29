/* SHADER_V1: a GPU shader as the background instead of an image.
 * Included by monolith.c. A shader is a text file with Shadertoy's mainImage():
 *   <exe>/monolith/shaders, ./monolith/shaders   the ones that come with MONOLITH
 *   <data>/shaders                                pasted ones (Ctrl+V with code on the clipboard)
 * One thread owns a hidden OpenGL 3.3 context, draws at up to 768x432 and hands back a
 * 384x216 frame. deck_layer() reads that frame where it would read the image, so the mix's
 * own FX, the LIVE layers and the VISUAL stack all run on top of it as always. The main
 * thread never waits for the GPU: a slow shader only repeats its last frame.
 * Nothing here starts (no window, no context, no thread) until a shader is first used.
 *
 * Extra uniforms for shaders written for MONOLITH, all scaled by REACT:
 *   iBass iMid iHigh  0..1 levels, smoothed     iKick  1 on the kick, falls in ~1/4 s
 *   iBeat  beats since the grid's start         iXfade crossfader 0..1
 *   iShape the SHAPE fader 0..1
 * iChannel0 = AUDIO (512x2, spectrum and wave, as on Shadertoy), NOISE or IMAGE, chosen per
 * shader; iChannel1 = the deck's image, iChannel2 = colour noise, iChannel3 = the audio. */

#if defined(__ANDROID__) || defined(__arm__) || defined(__aarch64__)
#define MN_GPU 0
#else
#define MN_GPU 1
#endif

#define SH_MAX 96
#define SH_NP 5
typedef struct {
    char name[32], path[1300]; int user, gone, uses_img, own_react, uses_shape;
    char *src;
    _Atomic int st;                      /* 0 not compiled yet, 1 works, -1 does not */
    char err[200]; int err_line;
    float p[SH_NP]; int ch0, touched;
    _Atomic int thumb_st;                /* 0 none, 1 wanted, 2 there */
    uint32_t *thumb; int thumb_up;
    unsigned prog;                       /* only the GPU thread */
} Shader;
static Shader g_shd[SH_MAX]; static int g_nsh;
static int g_shcur = -1, g_shlast = -1, g_shpanel = -1, g_shfocus = -1;   /* wanted, last one that worked, the one in the panel */
static char g_shdir[1200];               /* pasted shaders */
static const struct { const char *name; float lo, hi, def; } SH_P[SH_NP] = {
    { "SPEED", 0, 3, 1 }, { "REACT", 0, 1, .6f }, { "ZOOM", .4f, 2.5f, 1 }, { "COLOR", 0, 1, 0 }, { "SHAPE", 0, 1, .5f } };
static const char *SH_CH0[3] = { "CHANNEL 0: AUDIO", "CHANNEL 0: NOISE", "CHANNEL 0: IMAGE" };

static void sh_defaults(Shader *s) {
    for (int k = 0; k < SH_NP; k++) s->p[k] = SH_P[k].def;
    s->touched = 0; s->ch0 = 0;
    /* a terrain or cloud shader reads channel 0 as noise */
    if (strstr(s->src, "iChannelResolution[0]") || strstr(s->src, "textureLod(iChannel0") || strstr(s->src, "textureLod( iChannel0") || strstr(s->src, "/256.") || strstr(s->src, "/ 256.")) s->ch0 = 1;
}
static int sh_ext(const char *n) { const char *x = strrchr(n, '.'); return x && (!SDL_strcasecmp(x, ".glsl") || !SDL_strcasecmp(x, ".frag")); }
static int sh_find(const char *name) { for (int i = 0; i < g_nsh; i++) if (!g_shd[i].gone && !SDL_strcasecmp(g_shd[i].name, name)) return i; return -1; }
static int sh_add(const char *dir, const char *file, int user) {
    if (g_nsh >= SH_MAX) return -1;
    char nm[32]; snprintf(nm, sizeof nm, "%.31s", file); char *x = strrchr(nm, '.'); if (x) *x = 0;
    for (char *c = nm; *c; c++) if (*c == '_' || *c == '\t') *c = ' ';
    if (sh_find(nm) >= 0) return -1;
    Shader *s = &g_shd[g_nsh]; memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s/%s", dir, file); snprintf(s->name, sizeof s->name, "%s", nm); s->user = user;
    int n = 0; unsigned char *b = slurp(s->path, &n); if (!b) return -1;
    if (n > 512 * 1024 || !(s->src = malloc((size_t)n + 1))) { free(b); return -1; }
    int o = 0; for (int i = n >= 3 && b[0] == 0xEF && b[1] == 0xBB ? 3 : 0; i < n; i++) if (b[i] && b[i] != '\r') s->src[o++] = (char)b[i];
    s->src[o] = 0; free(b);
    s->uses_img = strstr(s->src, "iChannel1") != NULL;
    s->uses_shape = strstr(s->src, "iShape") != NULL;
    s->own_react = strstr(s->src, "iBass") || strstr(s->src, "iKick");
    sh_defaults(s);
    return g_nsh++;
}
static void sh_scan(const char *dir, int user) {
    DIR *d = dir[0] ? opendir(dir) : NULL; if (!d) return;
    char *nm[SH_MAX]; int n = 0; struct dirent *e;
    while ((e = readdir(d)) && n < SH_MAX) if (sh_ext(e->d_name)) {
        char p[1300]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name); int have = 0;
        for (int i = 0; i < g_nsh && !have; i++) have = !g_shd[i].gone && !strcmp(g_shd[i].path, p);
        if (!have) nm[n++] = strdup(e->d_name); }
    closedir(d);
    qsort(nm, n, sizeof *nm, cmpstr);
    for (int i = 0; i < n; i++) { sh_add(dir, nm[i], user); free(nm[i]); }
}
static void sh_init(const char *data_dir) {
    if (!MN_GPU) return;
    char d[1200]; char *base = SDL_GetBasePath();
    if (base) { snprintf(d, sizeof d, "%smonolith/shaders", base); SDL_free(base); sh_scan(d, 0); }
    if (!g_nsh) sh_scan("monolith/shaders", 0);
    snprintf(g_shdir, sizeof g_shdir, "%s/shaders", data_dir && *data_dir ? data_dir : ".");
    sh_scan(g_shdir, 1);
}
static void sh_rescan(double now) {      /* a file dropped in the folder comes in on its own, like the images */
    static double next; if (!MN_GPU || now < next) return; next = now + 3; sh_scan(g_shdir, 1);
}

/* ---- the GPU thread ---------------------------------------------------------- */
typedef struct {
    int id; float time, dt, bass, mid, high, kick, beat, xf, date[4], p[SH_NP]; int frame, ch0, own; float rs;
    uint8_t audio[1024]; int img_new;
} ShJob;
static ShJob g_shjob;                    /* under g_sg.m */
static uint32_t g_shimg[MW * MH];        /* the frame deck_layer() reads: main thread only */
static struct {
    int tried, ok; char why[120];
    SDL_mutex *m; SDL_sem *go; _Atomic int busy, done;
    uint32_t out[MW * MH], img[MW * MH]; int out_id, out_new, w, h; float ms;
} g_sg = { .out_id = -1 };
#if MN_GPU
#include <SDL2/SDL_opengl.h>
#define GL1(X) X(glGetString) X(glClear) X(glClearColor) X(glViewport) X(glReadPixels) X(glFinish) X(glDisable) X(glGenTextures) X(glBindTexture) X(glTexImage2D) X(glTexSubImage2D) X(glTexParameteri) X(glPixelStorei) X(glDrawArrays) X(glGetError)
#define GL2(X) X(glActiveTexture, ACTIVETEXTURE) X(glCreateShader, CREATESHADER) X(glShaderSource, SHADERSOURCE) X(glCompileShader, COMPILESHADER) \
    X(glGetShaderiv, GETSHADERIV) X(glGetShaderInfoLog, GETSHADERINFOLOG) X(glDeleteShader, DELETESHADER) X(glCreateProgram, CREATEPROGRAM) X(glAttachShader, ATTACHSHADER) \
    X(glLinkProgram, LINKPROGRAM) X(glGetProgramiv, GETPROGRAMIV) X(glGetProgramInfoLog, GETPROGRAMINFOLOG) X(glDeleteProgram, DELETEPROGRAM) X(glUseProgram, USEPROGRAM) \
    X(glGetUniformLocation, GETUNIFORMLOCATION) X(glUniform1f, UNIFORM1F) X(glUniform1i, UNIFORM1I) X(glUniform3f, UNIFORM3F) X(glUniform4f, UNIFORM4F) X(glUniform3fv, UNIFORM3FV) \
    X(glGenVertexArrays, GENVERTEXARRAYS) X(glBindVertexArray, BINDVERTEXARRAY) X(glGenFramebuffers, GENFRAMEBUFFERS) X(glBindFramebuffer, BINDFRAMEBUFFER) \
    X(glFramebufferTexture2D, FRAMEBUFFERTEXTURE2D) X(glCheckFramebufferStatus, CHECKFRAMEBUFFERSTATUS) X(glBlitFramebuffer, BLITFRAMEBUFFER) X(glGenerateMipmap, GENERATEMIPMAP)
static struct {
#define X(f) __typeof__(f) *f;
    GL1(X)
#undef X
#define X(f, T) PFNGL##T##PROC f;
    GL2(X)
#undef X
} G;
static SDL_Window *g_shwin; static SDL_GLContext g_shctx;
static const int SH_LV[3][2] = { { 768, 432 }, { 384, 216 }, { 192, 108 } };
enum { SHT_W = 96, SHT_H = 54 };
static struct { GLuint fbo[3], tex[3], ofbo, otex, tfbo, ttex, vs, audio, image, noise; int lv, slow, id; } g_gx;

static const char SH_VS[] = "#version 330\nvoid main() { gl_Position = vec4(gl_VertexID == 1 ? 3. : -1., gl_VertexID == 2 ? 3. : -1., 0., 1.); }\n";
static const char SH_HEAD[] =
    "uniform vec3 iResolution; uniform float iTime, iTimeDelta, iFrameRate, iSampleRate, iChannelTime[4]; uniform int iFrame;\n"
    "uniform vec3 iChannelResolution[4]; uniform vec4 iMouse, iDate; uniform sampler2D iChannel0, iChannel1, iChannel2, iChannel3;\n"
    "uniform float iBass, iMid, iHigh, iKick, iBeat, iXfade, iShape; uniform vec4 mnlth_u; uniform float mnlth_own;\n"
    "out vec4 mnlth_out;\n#line 1\n";
/* what makes any pasted shader move with the music, also one that never looks at the sound:
 * the kick pushes the picture in, bass lights it; its clock runs faster with bass (sh_frame) */
static const char SH_TAIL[] =
    "\nvoid main() {\n"
    "  vec2 mnlth_c = iResolution.xy * .5, mnlth_f = (gl_FragCoord.xy - mnlth_c) / (mnlth_u.x * (1. + iKick * mix(.14, .03, mnlth_own))) + mnlth_c;\n"
    "  vec4 mnlth_k = vec4(0., 0., 0., 1.); mainImage(mnlth_k, mnlth_f); vec3 mnlth_v = mnlth_k.rgb;\n"
    "  if (any(isnan(mnlth_v)) || any(isinf(mnlth_v))) mnlth_v = vec3(0.);\n"
    "  mnlth_v = clamp(mnlth_v, 0., 1.);\n"
    "  float mnlth_a = mnlth_u.y * 6.2831853, mnlth_s = sin(mnlth_a), mnlth_q = cos(mnlth_a); vec3 mnlth_x = vec3(.57735);\n"
    "  mnlth_v = mnlth_v * mnlth_q + cross(mnlth_x, mnlth_v) * mnlth_s + mnlth_x * dot(mnlth_x, mnlth_v) * (1. - mnlth_q);\n"
    "  mnlth_v *= 1. + (1. - mnlth_own) * (iBass * .35 + iKick * .25);\n"
    "  mnlth_out = vec4(clamp(mnlth_v, 0., 1.), 1.);\n}\n";

static GLuint sh_tex(int w, int h, GLint ifmt, GLenum fmt, const void *px, GLint filt, GLint wrap) {
    GLuint t; G.glGenTextures(1, &t); G.glBindTexture(GL_TEXTURE_2D, t);
    G.glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, px);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt); G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap); G.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    return t;
}
static int sh_fbo(GLuint *f, GLuint *t, int w, int h) {
    *t = sh_tex(w, h, GL_RGBA8, GL_BGRA, NULL, GL_LINEAR, GL_CLAMP_TO_EDGE);
    G.glGenFramebuffers(1, f); G.glBindFramebuffer(GL_FRAMEBUFFER, *f);
    G.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *t, 0);
    return G.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}
static int sh_gl_setup(void) {
    G.glDisable(GL_DEPTH_TEST); G.glDisable(GL_BLEND); G.glDisable(GL_DITHER);
    G.glPixelStorei(GL_UNPACK_ALIGNMENT, 1); G.glPixelStorei(GL_PACK_ALIGNMENT, 4);
    GLuint vao; G.glGenVertexArrays(1, &vao); G.glBindVertexArray(vao);
    for (int i = 0; i < 3; i++) if (!sh_fbo(&g_gx.fbo[i], &g_gx.tex[i], SH_LV[i][0], SH_LV[i][1])) return 0;
    if (!sh_fbo(&g_gx.ofbo, &g_gx.otex, MW, MH) || !sh_fbo(&g_gx.tfbo, &g_gx.ttex, SHT_W, SHT_H)) return 0;
    uint8_t *n = malloc(256 * 256 * 4); if (!n) return 0;
    uint32_t r = 2463534242u; for (int i = 0; i < 256 * 256 * 4; i++) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; n[i] = (uint8_t)(r >> 11); }
    g_gx.noise = sh_tex(256, 256, GL_RGBA8, GL_RGBA, n, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT); G.glGenerateMipmap(GL_TEXTURE_2D); free(n);
    g_gx.audio = sh_tex(512, 2, GL_R8, GL_RED, NULL, GL_LINEAR, GL_CLAMP_TO_EDGE);
    g_gx.image = sh_tex(MW, MH, GL_RGBA8, GL_BGRA, NULL, GL_LINEAR, GL_REPEAT);
    const char *v = SH_VS; g_gx.vs = G.glCreateShader(GL_VERTEX_SHADER); G.glShaderSource(g_gx.vs, 1, &v, NULL); G.glCompileShader(g_gx.vs);
    GLint ok = 0; G.glGetShaderiv(g_gx.vs, GL_COMPILE_STATUS, &ok);
    g_gx.id = -1;
    return ok;
}
static void sh_error(Shader *s, const char *log) {   /* "0:12(5): error: x" (Mesa), "ERROR: 0:12: x" (AMD, Intel), "0(12) : error x" (NVIDIA) */
    const char *q = strstr(log, "rror"), *l = log; if (q) { while (q > log && q[-1] != '\n') q--; l = q; }
    s->err_line = 0; const char *t = l;
    for (const char *p = l; *p && *p != '\n'; p++) if (p[0] == '0' && (p[1] == ':' || p[1] == '(') && p[2] >= '0' && p[2] <= '9' && (p == l || p[-1] == ' ')) {
        s->err_line = atoi(p + 2); t = p + 2; while (*t >= '0' && *t <= '9') t++;
        if (*t == '(') while (*t && *t != ')' && *t != '\n') t++;
        while (*t == ')' || *t == ':' || *t == ' ') t++;
        if (!SDL_strncasecmp(t, "error", 5)) { t += 5; while (*t == ':' || *t == ' ') t++; }
        break; }
    int o = 0; while (*t && *t != '\n' && o < (int)sizeof s->err - 1) s->err[o++] = *t++;
    s->err[o] = 0; if (!o) snprintf(s->err, sizeof s->err, "DOES NOT COMPILE");
}
static GLuint sh_build(Shader *s, const char *ver) {
    const char *src[4] = { ver, SH_HEAD, s->src, SH_TAIL }; GLint ok = 0; static char log[4096]; log[0] = 0;
    GLuint f = G.glCreateShader(GL_FRAGMENT_SHADER); G.glShaderSource(f, 4, src, NULL); G.glCompileShader(f); G.glGetShaderiv(f, GL_COMPILE_STATUS, &ok);
    if (!ok) { G.glGetShaderInfoLog(f, sizeof log, NULL, log); sh_error(s, log); G.glDeleteShader(f); return 0; }
    GLuint p = G.glCreateProgram(); G.glAttachShader(p, g_gx.vs); G.glAttachShader(p, f); G.glLinkProgram(p); G.glDeleteShader(f); G.glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { G.glGetProgramInfoLog(p, sizeof log, NULL, log); sh_error(s, log); G.glDeleteProgram(p); return 0; }
    return p;
}
static void sh_draw(Shader *s, const ShJob *j, GLuint fbo, int w, int h) {
    GLuint p = s->prog; G.glUseProgram(p);
#define U(n) G.glGetUniformLocation(p, n)
    float react = j->rs;
    G.glUniform3f(U("iResolution"), (float)w, (float)h, 1); G.glUniform1f(U("iTime"), j->time); G.glUniform1f(U("iTimeDelta"), j->dt);
    G.glUniform1f(U("iFrameRate"), j->dt > 0 ? 1 / j->dt : 60); G.glUniform1i(U("iFrame"), j->frame); G.glUniform1f(U("iSampleRate"), 44100);
    G.glUniform4f(U("iMouse"), 0, 0, 0, 0); G.glUniform4f(U("iDate"), j->date[0], j->date[1], j->date[2], j->date[3]);
    G.glUniform1f(U("iBass"), j->bass * react); G.glUniform1f(U("iMid"), j->mid * react); G.glUniform1f(U("iHigh"), j->high * react); G.glUniform1f(U("iKick"), j->kick * react);
    G.glUniform1f(U("iBeat"), j->beat); G.glUniform1f(U("iXfade"), j->xf); G.glUniform1f(U("iShape"), j->p[4]);
    G.glUniform4f(U("mnlth_u"), j->p[2], j->p[3], 0, 0); G.glUniform1f(U("mnlth_own"), (float)j->own);
    static const float R0[3][3] = { { 512, 2, 1 }, { 256, 256, 1 }, { MW, MH, 1 } }; float res[12] = { 0 };
    int c0 = j->ch0 < 0 || j->ch0 > 2 ? 0 : j->ch0;
    memcpy(res, R0[c0], 12); memcpy(res + 3, R0[2], 12); memcpy(res + 6, R0[1], 12); memcpy(res + 9, R0[0], 12);
    G.glUniform3fv(U("iChannelResolution"), 4, res); G.glUniform3fv(U("iChannelResolution[0]"), 4, res);
    for (int k = 0; k < 4; k++) { char n[20]; snprintf(n, sizeof n, "iChannelTime[%d]", k); G.glUniform1f(U(n), j->time); snprintf(n, sizeof n, "iChannel%d", k); G.glUniform1i(U(n), k); }
#undef U
    GLuint t[4] = { c0 == 0 ? g_gx.audio : c0 == 1 ? g_gx.noise : g_gx.image, g_gx.image, g_gx.noise, g_gx.audio };
    for (int k = 0; k < 4; k++) { G.glActiveTexture(GL_TEXTURE0 + k); G.glBindTexture(GL_TEXTURE_2D, t[k]); }
    G.glActiveTexture(GL_TEXTURE0);
    G.glBindFramebuffer(GL_FRAMEBUFFER, fbo); G.glViewport(0, 0, w, h); G.glDrawArrays(GL_TRIANGLES, 0, 3);
}
static void sh_read(GLuint fbo, int w, int h, uint32_t *dst) {   /* bottom-up from GL, opaque ARGB for us */
    static uint32_t tmp[MW * MH]; G.glBindFramebuffer(GL_FRAMEBUFFER, fbo); G.glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, tmp);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) dst[y * w + x] = tmp[(h - 1 - y) * w + x] | 0xFF000000u;
}
/* compile + a first drawing in small, which says how much the GPU can take of it */
static int sh_ready(Shader *s, const ShJob *j, int *lv) {
    int st = atomic_load(&s->st); if (st < 0) return 0;
    if (!s->prog) {
        if (!strstr(s->src, "mainImage")) { snprintf(s->err, sizeof s->err, "NO mainImage() IN THE CODE"); atomic_store(&s->st, -1); return 0; }
        double a = now_seconds();
        s->prog = sh_build(s, "#version 330\n");
        if (!s->prog) { char e[200]; int l = s->err_line; snprintf(e, sizeof e, "%s", s->err);        /* some code is only right as GLSL ES, which is what Shadertoy uses */
            s->prog = sh_build(s, "#version 300 es\nprecision highp float; precision highp int; precision highp sampler2D;\n");
            if (!s->prog) { snprintf(s->err, sizeof s->err, "%s", e); s->err_line = l; } }
        if (!s->prog) { od2_log("shader: %s: line %d: %s", s->name, s->err_line, s->err); atomic_store(&s->st, -1); return 0; }
        od2_log("shader: %s compiled in %.0f ms", s->name, (now_seconds() - a) * 1000);
    }
    if (st == 1 && !lv) return 1;
    sh_draw(s, j, g_gx.tfbo, SHT_W, SHT_H); G.glFinish();
    double t0 = now_seconds(); sh_draw(s, j, g_gx.tfbo, SHT_W, SHT_H); G.glFinish(); double t = now_seconds() - t0;
    if (t > .25) { s->err_line = 0; snprintf(s->err, sizeof s->err, "TOO HEAVY FOR THIS GPU"); od2_log("shader: %s too heavy, %.0f ms at 96x54", s->name, t * 1000); atomic_store(&s->st, -1); return 0; }
    if (lv) { *lv = t * 64 < .025 ? 0 : t * 16 < .025 ? 1 : 2; if (getenv("OD2_SHADER_FULL")) *lv = 0; }
    atomic_store(&s->st, 1);
    return 1;
}
static int SDLCALL sh_thread(void *u) {
    (void)u; static ShJob j; static uint32_t img[MW * MH], px[MW * MH];
    if (SDL_GL_MakeCurrent(g_shwin, g_shctx) || !sh_gl_setup()) { snprintf(g_sg.why, sizeof g_sg.why, "OPENGL 3.3 NOT AVAILABLE"); atomic_store(&g_sg.done, -1); return 0; }
    od2_log("shader: GPU %s, OpenGL %s", (const char *)G.glGetString(GL_RENDERER), (const char *)G.glGetString(GL_VERSION));
    for (;;) {
        SDL_SemWait(g_sg.go);
        SDL_LockMutex(g_sg.m); j = g_shjob; int newimg = j.img_new; g_shjob.img_new = 0; if (newimg) memcpy(img, g_sg.img, sizeof img); SDL_UnlockMutex(g_sg.m);
        G.glActiveTexture(GL_TEXTURE0);
        G.glBindTexture(GL_TEXTURE_2D, g_gx.audio); G.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_RED, GL_UNSIGNED_BYTE, j.audio);
        if (newimg) { G.glBindTexture(GL_TEXTURE_2D, g_gx.image); for (int y = 0; y < MH; y++) G.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, MH - 1 - y, MW, 1, GL_BGRA, GL_UNSIGNED_BYTE, img + y * MW); }
        if (j.id >= 0) {
            Shader *s = &g_shd[j.id]; int ok = 1;
            if (g_gx.id != j.id) { g_gx.id = -1; g_gx.slow = 0; ok = sh_ready(s, &j, &g_gx.lv); if (ok) g_gx.id = j.id; }
            if (ok) {
                double t0 = now_seconds(); int l = g_gx.lv, w = SH_LV[l][0], h = SH_LV[l][1];
                sh_draw(s, &j, g_gx.fbo[l], w, h);
                G.glBindFramebuffer(GL_READ_FRAMEBUFFER, g_gx.fbo[l]); G.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gx.ofbo);
                G.glBlitFramebuffer(0, 0, w, h, 0, 0, MW, MH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
                sh_read(g_gx.ofbo, MW, MH, px);
                float ms = (float)((now_seconds() - t0) * 1000);
                g_gx.slow = ms > 20 ? g_gx.slow + 1 : 0;      /* too slow for 1 s: fewer pixels, same picture */
                if (g_gx.slow > 20 && g_gx.lv < 2 && !getenv("OD2_SHADER_FULL")) { g_gx.lv++; g_gx.slow = 0; od2_log("shader: %s down to %dx%d (%.1f ms)", s->name, SH_LV[g_gx.lv][0], SH_LV[g_gx.lv][1], ms); }
                SDL_LockMutex(g_sg.m); memcpy(g_sg.out, px, sizeof px); g_sg.out_id = j.id; g_sg.out_new = 1; g_sg.w = w; g_sg.h = h; g_sg.ms = g_sg.ms * .9f + ms * .1f; SDL_UnlockMutex(g_sg.m);
            }
        }
        for (int i = 0; i < g_nsh; i++) if (atomic_load(&g_shd[i].thumb_st) == 1) {   /* one tile picture per turn */
            Shader *s = &g_shd[i]; ShJob t = j; t.id = i; t.time = 7.3f; t.bass = .5f; t.mid = .4f; t.high = .3f; t.kick = .3f; t.rs = 1; t.ch0 = s->ch0; t.own = s->own_react; for (int k = 0; k < SH_NP; k++) t.p[k] = SH_P[k].def;
            uint32_t *b = calloc(SHT_W * SHT_H, 4);
            for (int x = 0; x < 512; x++) { t.audio[x] = (uint8_t)(235 - x / 4 - (x * 37 % 41)); t.audio[512 + x] = (uint8_t)(128 + 50 * sinf(x * .09f)); }   /* a sound for the picture, also with the decks stopped */
            G.glActiveTexture(GL_TEXTURE0); G.glBindTexture(GL_TEXTURE_2D, g_gx.audio); G.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 2, GL_RED, GL_UNSIGNED_BYTE, t.audio);
            if (b && sh_ready(s, &t, NULL)) { sh_draw(s, &t, g_gx.tfbo, SHT_W, SHT_H); sh_read(g_gx.tfbo, SHT_W, SHT_H, b); }
            s->thumb = b; atomic_store(&s->thumb_st, 2);
            if (!SDL_SemValue(g_sg.go)) SDL_SemPost(g_sg.go);
            break;
        }
        atomic_fetch_add(&g_sg.done, 1);
    }
    return 0;
}
static int sh_start(void) {              /* main thread: the window and the context are made here, used only by the thread */
    if (g_sg.tried) return g_sg.ok && atomic_load(&g_sg.done) >= 0;
    g_sg.tried = 1; const char *why = "OPENGL 3.3 NOT AVAILABLE";
    g_shwin = SDL_CreateWindow("mnlth-gl", 0, 0, 16, 16, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (g_shwin) g_shctx = SDL_GL_CreateContext(g_shwin);
    if (g_shctx) {
        int ok = 1;
#define X(f) if (!(*(void **)&G.f = SDL_GL_GetProcAddress(#f))) ok = 0;
        GL1(X)
#undef X
#define X(f, T) if (!(*(void **)&G.f = SDL_GL_GetProcAddress(#f))) ok = 0;
        GL2(X)
#undef X
        SDL_GL_MakeCurrent(g_shwin, NULL);
        g_sg.m = SDL_CreateMutex(); g_sg.go = SDL_CreateSemaphore(0);
        if (ok && g_sg.m && g_sg.go) { SDL_Thread *t = SDL_CreateThread(sh_thread, "visual gpu", NULL); if (t) { SDL_DetachThread(t); g_sg.ok = 1; } }
    }
    if (!g_sg.ok) { snprintf(g_sg.why, sizeof g_sg.why, "%s", why); od2_log("shader: %s (%s)", why, SDL_GetError()); }
    return g_sg.ok;
}
#else
static int sh_start(void) { return 0; }
#endif

/* ---- the sound for iChannel0 --------------------------------------------------- */
static void sh_audio(const DeckIn *in, double now, uint8_t *out) {   /* 512 spectrum bins (0-11 kHz), 512 wave samples */
    enum { N = 2048 }; static float re[N], im[N], sm[512]; static float win[N]; static int once;
    if (!once) { once = 1; for (int i = 0; i < N; i++) { float a = 6.2831853f * i / N; win[i] = .42f - .5f * cosf(a) + .08f * cosf(2 * a); } }
    memset(re, 0, sizeof re); memset(im, 0, sizeof im);
    for (int k = 0; k < 2; k++) {
        const Track *t = g_eng.deck[k].track; if (!t || !in[k].playing || in[k].w < .01f) continue;
        int64_t f = (int64_t)deck_display_pos(k, now) - N, n = atomic_load(&((Track *)t)->frames_ready); float g = in[k].w * .5f;
        for (int i = 0; i < N; i++) if (f + i >= 0 && f + i < n) re[i] += g * (track_sample(t, f + i, 0) + track_sample(t, f + i, 1));
    }
    for (int i = 0; i < 512; i++) out[512 + i] = (uint8_t)clampi((int)(128 + 127 * re[N - 512 + i]), 0, 255);
    for (int i = 0; i < N; i++) re[i] *= win[i];
    for (int i = 1, j = 0; i < N; i++) { int b = N >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; } }
    for (int len = 2; len <= N; len <<= 1) {
        float a = -6.2831853f / len, wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < N; i += len) { float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) { int p = i + k, q = p + len / 2; float xr = re[q] * cr - im[q] * ci, xi = re[q] * ci + im[q] * cr;
                re[q] = re[p] - xr; im[q] = im[p] - xi; re[p] += xr; im[p] += xi; float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t; } }
    }
    for (int i = 0; i < 512; i++) { float m = sqrtf(re[i] * re[i] + im[i] * im[i]) / N; sm[i] = sm[i] * .7f + m * .3f;
        float db = 20 * log10f(sm[i] + 1e-9f); out[i] = (uint8_t)clampi((int)((db + 100) / 70 * 255), 0, 255); }   /* -100..-30 dB, Shadertoy's range */
}

/* called once per visual frame, before deck_layer(): sends the sound and the faders, takes the newest picture */
static void sh_frame(const DeckIn *in, double now, float dt, float xf) {
    static float bass, mid, high, kick, clock_; static int frame, last_id = -1; static const uint32_t *last_img;
    sh_rescan(now);
    if (g_shcur < 0) return;
    Shader *s = &g_shd[g_shcur];
    if (g_sg.tried && (!g_sg.ok || atomic_load(&g_sg.done) < 0)) { ui_toast("SHADERS: %s", g_sg.why); g_shcur = g_shlast = -1; return; }
    if (atomic_load(&s->st) < 0) {       /* it does not work: what was on before stays on */
        if (s->err_line) ui_toast("%s: LINE %d: %s", s->name, s->err_line, s->err); else ui_toast("%s: %s", s->name, s->err);
        g_shcur = g_shlast; if (g_shcur >= 0 && (g_shd[g_shcur].gone || atomic_load(&g_shd[g_shcur].st) < 0)) g_shcur = -1;
        return;
    }
    if (!g_sg.ok) return;                /* the main thread opens the GPU: mono_sh_poll() */
    float b = 0, m = 0, h = 0, k = 0, rs = s->p[1] / SH_P[1].def; int lead = in[1].w > in[0].w;
    for (int d = 0; d < 2; d++) { float w = fminf(1, in[d].w * 1.5f) * in[d].playing; b = fmaxf(b, in[d].low * w); m = fmaxf(m, in[d].mid * w); h = fmaxf(h, in[d].high * w); k = fmaxf(k, in[d].kick * w); }
#define ENV(v, x, up, dn) v += (x - v) * (1 - expf(-dt / (x > v ? up : dn)))
    ENV(bass, b, .02f, .18f); ENV(mid, m, .03f, .2f); ENV(high, h, .02f, .12f); ENV(kick, k, .008f, .13f);
#undef ENV
    if (last_id != g_shcur) { last_id = g_shcur; clock_ = 0; frame = 0; }
    float step = dt * s->p[0] * (1 + rs * bass * 1.2f); clock_ += step;
    static uint8_t au[1024]; sh_audio(in, now, au);
    time_t t = time(NULL); struct tm *tm = localtime(&t);
    int before = atomic_load(&g_sg.done);
    SDL_LockMutex(g_sg.m);
    ShJob *j = &g_shjob; j->id = g_shcur; j->time = clock_; j->dt = step; j->frame = frame++; j->bass = bass; j->mid = mid; j->high = high; j->kick = kick; j->rs = rs;
    j->beat = (float)fmod(in[lead].beat, 4096); j->xf = xf; j->ch0 = s->ch0; j->own = s->own_react; memcpy(j->p, s->p, sizeof j->p); memcpy(j->audio, au, sizeof au);
    j->date[0] = tm->tm_year + 1900; j->date[1] = tm->tm_mon; j->date[2] = tm->tm_mday; j->date[3] = tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
    if ((s->uses_img || s->ch0 == 2) && g_nimg) { const uint32_t *px = g_img[g_idx[lead] % g_nimg]->px; if (px != last_img) { last_img = px; memcpy(g_sg.img, px, sizeof g_sg.img); j->img_new = 1; } }
    SDL_UnlockMutex(g_sg.m);
    if (!SDL_SemValue(g_sg.go)) SDL_SemPost(g_sg.go);
    static int test = -1; if (test < 0) test = getenv("OD2_TEST") != NULL;
    if (test) for (int i = 0; i < 4000 && atomic_load(&g_sg.done) == before; i++) SDL_Delay(1);   /* tests: every frame is a drawn one */
    SDL_LockMutex(g_sg.m);
    if (g_sg.out_new && g_sg.out_id == g_shcur) { memcpy(g_shimg, g_sg.out, sizeof g_shimg); g_shlast = g_shcur; }
    g_sg.out_new = 0;
    SDL_UnlockMutex(g_sg.m);
}
static const uint32_t *sh_src(void) { return g_shcur >= 0 && g_shlast >= 0 && !room_guest() ? g_shimg : NULL; }   /* while a new one compiles, the old one's last frame */

/* ---- for the screen, MIDI and the pad ------------------------------------------ */
int  mono_sh_have(void) { return MN_GPU; }
static int sh_at(int k) { for (int i = 0; i < g_nsh; i++) if (!g_shd[i].gone && !k--) return i; return -1; }
int  mono_sh_count(void) { int n = 0; for (int i = 0; i < g_nsh; i++) n += !g_shd[i].gone; return n; }
int  mono_sh_id(int k) { return sh_at(k); }
int  mono_sh_current(void) { return g_shcur; }
int  mono_sh_panel(void) { return g_shpanel; }
void mono_sh_panel_set(int i) { g_shpanel = i; }
void mono_sh_poll(void) { if (g_shcur >= 0 && !g_sg.tried) sh_start(); }   /* main thread only */
void mono_sh_pick(int i) { if (i < 0 || i >= g_nsh || g_shd[i].gone) { g_shcur = g_shlast = -1; return; } g_shcur = i; }
int  mono_sh_find(const char *name) { return sh_find(name); }
int  mono_sh_focus(void) { int f = g_shfocus; g_shfocus = -1; return f; }
const char *mono_sh_name(int i) { return g_shd[i].name; }
int  mono_sh_user(int i) { return g_shd[i].user; }
int  mono_sh_error(int i, char *b, int n) { Shader *s = &g_shd[i]; if (atomic_load(&s->st) >= 0) return 0; if (s->err_line) snprintf(b, n, "LINE %d: %s", s->err_line, s->err); else snprintf(b, n, "%s", s->err); return 1; }
void mono_sh_info(char *b, int n) {
    if (g_shcur < 0 || g_shlast != g_shcur) { snprintf(b, n, "SHADER"); return; }
    SDL_LockMutex(g_sg.m); snprintf(b, n, "SHADER  -  GPU %dx%d  %.1f ms", g_sg.w, g_sg.h, g_sg.ms); SDL_UnlockMutex(g_sg.m);
}
int   mono_sh_npar(int i) { return i >= 0 ? SH_NP - !g_shd[i].uses_shape : 0; }
const char *mono_sh_parname(int k) { return SH_P[k].name; }
float mono_sh_par01(int i, int k) { return i < 0 ? 0 : (g_shd[i].p[k] - SH_P[k].lo) / (SH_P[k].hi - SH_P[k].lo); }
void  mono_sh_parset01(int i, int k, float v) { if (i < 0 || k < 0 || k >= SH_NP) return; g_shd[i].p[k] = SH_P[k].lo + clampf(v, 0, 1) * (SH_P[k].hi - SH_P[k].lo); g_shd[i].touched = 1; }
void  mono_sh_partext(int i, int k, char *b, int n) { if (SH_P[k].lo == 0 && SH_P[k].hi == 1) snprintf(b, n, "%d", (int)lroundf(g_shd[i].p[k] * 100)); else snprintf(b, n, "%.2f", g_shd[i].p[k]); }
const char *mono_sh_ch0(int i) { return SH_CH0[g_shd[i].ch0 % 3]; }
void  mono_sh_ch0_step(int i, int d) { g_shd[i].ch0 = (g_shd[i].ch0 + d + 3) % 3; g_shd[i].touched = 1; }
void  mono_sh_default(int i) { sh_defaults(&g_shd[i]); }
int   mono_sh_remove(int i) {            /* only pasted ones; the file goes to shaders/_removed */
    if (i < 0 || !g_shd[i].user || g_shd[i].gone) return 0;
    char d[1300], to[1400]; const char *f = strrchr(g_shd[i].path, '/'); snprintf(d, sizeof d, "%s/_removed", g_shdir); snprintf(to, sizeof to, "%s%s", d, f ? f : "/x.glsl");
#ifdef _WIN32
    CreateDirectoryA(d, NULL); if (!MoveFileExA(g_shd[i].path, to, MOVEFILE_REPLACE_EXISTING)) return 0;
#else
    mkdir(d, 0755); if (rename(g_shd[i].path, to)) return 0;
#endif
    g_shd[i].gone = 1; if (g_shcur == i) g_shcur = g_shlast = -1; if (g_shlast == i) g_shlast = -1; if (g_shpanel == i) g_shpanel = -1;
    return 1;
}
/* the tile: asks the GPU thread for its picture the first time it is on screen */
void mono_sh_thumb(SDL_Renderer *r, int i, int x, int y, int w, int h) {
    static SDL_Texture *tex[SH_MAX]; static SDL_Renderer *tr; Shader *s = &g_shd[i];
    if (tr != r) { memset(tex, 0, sizeof tex); tr = r; for (int k = 0; k < g_nsh; k++) g_shd[k].thumb_up = 0; }
    if (!sh_start()) return;
    int st = atomic_load(&s->thumb_st);
    if (!st) { atomic_store(&s->thumb_st, 1); if (!SDL_SemValue(g_sg.go)) SDL_SemPost(g_sg.go); return; }
    if (st != 2 || !s->thumb) return;
    if (!s->thumb_up) { s->thumb_up = 1; if (!tex[i]) { SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1"); tex[i] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 96, 54); } if (tex[i]) SDL_UpdateTexture(tex[i], NULL, s->thumb, 96 * 4); }
    SDL_Rect d = { x, y, w, h }; if (tex[i]) SDL_RenderCopy(r, tex[i], NULL, &d);
}
/* code on the clipboard: kept as data/shaders/PASTED_n.glsl and put on. 0 = it is not a shader */
static int sh_paste(char *msg, size_t n) {
    if (!MN_GPU) return 0;
    char *t = SDL_GetClipboardText(); if (!t) return 0;
    if (!strstr(t, "mainImage")) {
        int glsl = strstr(t, "fragColor") || strstr(t, "gl_FragColor") || strstr(t, "iResolution"); SDL_free(t);
        if (glsl) { snprintf(msg, n, "THAT CODE HAS NO mainImage(): COPY THE WHOLE \"IMAGE\" TAB"); return 1; }
        return 0;
    }
#ifdef _WIN32
    CreateDirectoryA(g_shdir, NULL);
#else
    mkdir(g_shdir, 0755);
#endif
    char f[40], p[1300]; int k = 1; FILE *q;
    for (; k < 1000; k++) { char r[1400]; snprintf(f, sizeof f, "PASTED_%02d.glsl", k); snprintf(p, sizeof p, "%s/%s", g_shdir, f); snprintf(r, sizeof r, "%s/_removed/%s", g_shdir, f);
        if ((q = fopen(p, "rb")) || (q = fopen(r, "rb"))) { fclose(q); continue; } break; }
    q = fopen(p, "wb"); int ok = q && fwrite(t, 1, strlen(t), q) == strlen(t); if (q) fclose(q);
    SDL_free(t);
    int i = ok ? sh_add(g_shdir, f, 1) : -1;
    if (i < 0) { snprintf(msg, n, g_nsh >= SH_MAX ? "TOO MANY SHADERS" : "COULD NOT SAVE THE SHADER"); return 1; }
    mono_sh_pick(i); g_shfocus = g_shpanel = i;
    snprintf(msg, n, "SHADER PASTED AS %s", g_shd[i].name); return 1;
}
/* kept with the layer stack, so AUTOSAVE and Ctrl+Z cover it */
static int sh_saved_cur(void) { return g_shcur >= 0 && g_shcur == g_shlast ? g_shcur : g_shlast; }
static void sh_save(FILE *f) {
    for (int i = 0; i < g_nsh; i++) if (!g_shd[i].gone && g_shd[i].touched) { fprintf(f, "shader\t%s\t%d", g_shd[i].name, g_shd[i].ch0); for (int k = 0; k < SH_NP; k++) fprintf(f, "\t%.4f", g_shd[i].p[k]); fputc('\n', f); }
    if (sh_saved_cur() >= 0) fprintf(f, "shcur\t%s\n", g_shd[sh_saved_cur()].name);
}
static void sh_read_reset(void) { g_shcur = -1; for (int i = 0; i < g_nsh; i++) if (g_shd[i].touched) sh_defaults(&g_shd[i]); }
static int sh_read_line(const char *ln) {
    char nm[64]; int c; float p[SH_NP];
    if (sscanf(ln, "shcur\t%63[^\t\r\n]", nm) == 1) { int i = sh_find(nm); if (i >= 0) g_shcur = i; return 1; }
    if (sscanf(ln, "shader\t%63[^\t]\t%d\t%f\t%f\t%f\t%f\t%f", nm, &c, &p[0], &p[1], &p[2], &p[3], &p[4]) != 7) return 0;
    int i = sh_find(nm); if (i < 0) return 1;
    g_shd[i].ch0 = c < 0 || c > 2 ? 0 : c; for (int k = 0; k < SH_NP; k++) g_shd[i].p[k] = isfinite(p[k]) ? clampf(p[k], SH_P[k].lo, SH_P[k].hi) : SH_P[k].def;
    g_shd[i].touched = 1; return 1;
}
