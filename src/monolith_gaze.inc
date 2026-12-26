/* GAZE_V1 (Monton 12-26: mix in VR with only the phone, "como todos lo van a descargar").
 * Included by monolith_vr.inc. The dot works the decks that hang in front of you:
 *   button: look at it for a moment and it is pressed; look away before it fires again.
 *   fader:  look at it for a moment and it is held; it follows the head; hold still one
 *           second, or look off to the side, and it lets go where it is.
 * A pad press pauses this for a while, so resting eyes never fight the hands. */
#define GZ_STILL 1.0                    /* seconds without moving that let a fader go */
#define GZ_CALM 9.f                     /* pixels of the 1280 wide panel a steady head wanders */
static struct {
    int on, grab, fired, hz; DjHit h;   /* on: something is looked at */
    float x, y, x0, y0, v0, cx, cy;     /* smoothed dot, where the fader was taken, centre of the stillness */
    double t0, still, last, roll;
} g_gz;
static int gz_same(const DjHit *a, const DjHit *b) { return a->kind == b->kind && a->a == b->a && a->b == b->b && a->c == b->c; }
static int gz_fader(int k) { return gp_drag_kind(k) || k == HT_TEMPO; }
static float gz_get(const DjHit *h) {
    if (h->kind != HT_TEMPO) return gp_get(h);
    const Deck *d = &g_eng.deck[h->a]; return .5f - (float)(d->range > 0 ? d->tempo / (2 * d->range) : 0);
}
static void gz_set(const DjHit *h, float v) {
    if (h->kind != HT_TEMPO) { gp_set(h, v); return; }
    Deck *d = &g_eng.deck[h->a]; double t = (.5 - (v < 0 ? 0 : v > 1 ? 1 : v)) * 2 * d->range;
    if (fabs(t) < .002) t = 0;
    if (t != d->tempo) deck_tempo_nudge(d, t - d->tempo);
}
static void gz_drop(void) {
    if (g_gz.grab && g_gz.h.kind == HT_VDJF) { int a = g_gz.h.a; g_mono.held[a] = 0; if (!g_mono.lock[a]) g_mono.rel_at[a] = now_seconds(); }
    g_gz.grab = 0; g_gz.fired = 1;
}
static float gz_progress(void) { return !g_gz.on || g_gz.fired || g_gz.grab ? 0 : (float)((g_gz.last - g_gz.t0) / g_vr.v[VO_GAZE]); }
static void gz_tick(int gx, int gy, int active, double now) {
    float dt = (float)(now - g_gz.last); int fresh = dt < 0 || dt > .5f; g_gz.last = now;
    if (!active || g_vr.v[VO_GAZE] <= 0) { if (g_gz.grab) gz_drop(); g_gz.on = 0; return; }
    float k = fresh || !g_gz.on ? 1 : 1 - expf(-dt / .06f);
    g_gz.x += (gx - g_gz.x) * k; g_gz.y += (gy - g_gz.y) * k;
    float x = g_gz.x, y = g_gz.y;
    if (g_gz.grab) {
        DjHit *h = NULL; for (int i = 0; i < g_ndjhit && !h; i++) if (gz_same(&g_djhit[i], &g_gz.h)) h = &g_djhit[i];
        if (!h) { gz_drop(); return; }
        g_gz.h = *h; room_touched(h); int hz = g_gz.hz;
        float side = hz ? fabsf(y - h->y - h->h / 2.f) - h->h / 2.f : fabsf(x - h->x - h->w / 2.f) - h->w / 2.f;
        if (side > 70) { gz_drop(); return; }
        if (side < 25) {                                  /* leaving sideways does not move it */
            float len = fmaxf(hz ? h->w : h->h, 170), v = g_gz.v0 + (hz ? x - g_gz.x0 : g_gz.y0 - y) / len;
            if (v < 0 || v > 1) { v = v < 0 ? 0 : 1; g_gz.v0 = v; g_gz.x0 = x; g_gz.y0 = y; }   /* past the end: turning back answers at once */
            if (fabsf(v - gz_get(h)) > .004f) gz_set(h, v);
        }
        if (hypotf(x - g_gz.cx, y - g_gz.cy) > GZ_CALM) { g_gz.cx = x; g_gz.cy = y; g_gz.still = now; }
        else if (now - g_gz.still > GZ_STILL) gz_drop();
        return;
    }
    int hit = -1;
    for (int i = g_ndjhit - 1; i >= 0 && hit < 0; i--) { DjHit *h = &g_djhit[i]; if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) hit = i; }
    if (hit < 0 && g_gz.on && x > g_gz.h.x - 8 && x < g_gz.h.x + g_gz.h.w + 8 && y > g_gz.h.y - 8 && y < g_gz.h.y + g_gz.h.h + 8) return;   /* trembling over the edge */
    if (hit < 0) { g_gz.on = 0; return; }
    DjHit h = g_djhit[hit];
    if (!g_gz.on || !gz_same(&h, &g_gz.h)) { g_gz.on = 1; g_gz.fired = 0; g_gz.t0 = now; g_gz.h = h; if (g_gp.on && !g_gp.edit) gp_take(hit); return; }
    g_gz.h = h;
    if (h.kind == HT_SROW && now - g_gz.t0 > .6 && now - g_gz.roll > .4) {   /* the ends of the song list roll it */
        int dy = y > UY(S_LY + (S_NR - 1) * S_RH) ? -1 : y < UY(S_LY + S_RH / 2) ? 1 : 0; float was = g_ss.scroll;
        if (dy && mono_dj_wheel((int)x, (int)y, dy) && g_ss.scroll != was) { g_gz.roll = now; g_gz.t0 = now - .6; return; }
    }
    if (g_gz.fired || now - g_gz.t0 < g_vr.v[VO_GAZE]) return;
    if (gz_fader(h.kind)) {
        g_gz.grab = 1; g_gz.hz = h.w >= h.h; g_gz.v0 = gz_get(&h); g_gz.x0 = g_gz.cx = x; g_gz.y0 = g_gz.cy = y; g_gz.still = now + 1;   /* a second more to start moving */
        return;
    }
    g_gz.fired = 1; mono_dj_touch((int)x, (int)y, 0); mono_dj_touch((int)x, (int)y, 2);
}
static void gz_draw(void) {                               /* over the app, in the panel's own pixels */
    if (!g_gz.on) return;
    const DjHit *h = &g_gz.h; text_flush();
    if (!g_gz.grab) { if (!g_gp.on) gp_frame(h->x - 4, h->y - 4, h->w + 8, h->h + 8, 4, WHITE_); return; }
    gp_frame(h->x - 6, h->y - 6, h->w + 12, h->h + 12, 6, MONO_OR);
    int w = 210, x = h->x + h->w + 16, y = h->y + h->h / 2 - 48; if (x + w > SCREEN_W) x = h->x - w - 16;
    if (x < 0) x = 8; if (g_gz.hz) y = h->y - 116; if (y < 8) y = h->y + h->h + 16;
    char s[16]; snprintf(s, sizeof s, "%d", (int)lroundf(gz_get(h) * 100));
    if (h->kind == HT_TEMPO) snprintf(s, sizeof s, "%+.1f", g_eng.deck[h->a].tempo * 100);
    if (h->kind == HT_ISYN) rk_text(h->a, s, sizeof s);
    col(BLACK_); fill(x, y, w, 96); gp_frame(x, y, w, 96, 3, MONO_OR);
    text_c(F_BOLD, 44, x + w / 2.f, y + 8, MONO_OR, s); text_c(F_SEMI, 18, x + w / 2.f, y + 66, WHITE_, "HOLD STILL TO LET GO"); text_flush();
}
/* tests: the dot rests on x, y for some seconds */
void mono_vr_gaze_at(int x, int y, float sec) {
    static double t = 1e6; for (int i = 0; i < sec * 30; i++) gz_tick(x, y, 1, t += 1 / 30.);
    od2_log("gaze: %d,%d on %d kind %d grab %d fired %d value %.3f", x, y, g_gz.on, g_gz.h.kind, g_gz.grab, g_gz.fired, g_gz.on && gz_fader(g_gz.h.kind) ? gz_get(&g_gz.h) : -1);
}
