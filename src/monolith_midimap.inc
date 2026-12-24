/* MIDIMAP_V1: Ctrl+M = MIDI map mode, like Ableton (Monton 12-24: "Cntrl m es midimap",
 * "o si le conectan otro controlador"). In the mode every fader / knob of the open page is
 * outlined and shows its CC; tap one (nothing fires live), move a control on any MIDI
 * controller and it is tied; tap it again = untie. Ctrl+M again leaves. One map per
 * controller model (data/midimap/<device>.conf), one set of ties per page (DJ, LIVE, VISUAL,
 * SAMPLER, BEAT, SEARCH, MACROS). Ties win over the nano factory map; soft takeover. */
typedef struct { int page, kind, a, b, cc, armed; float sent, phys; } MmBind;
static MmBind g_mm[256]; static int g_mm_n, g_mm_on, g_mm_has, g_mm_kind, g_mm_a, g_mm_b;
static char g_mm_dev[160], g_mm_path[1300];
int  mono_midimap_on(void) { return g_mm_on; }
static int mm_page(void) { return mono_macros_open() ? 9 : g_mono_tab; }
static void mm_file(const char *dev) {
    char nm[160]; int j = 0;
    for (const char *p = dev; *p && j < 150; p++) nm[j++] = (isalnum((unsigned char)*p) || *p == '-') ? *p : '_';
    nm[j] = 0;
    char dir[1200]; snprintf(dir, sizeof dir, "%s/midimap", od2_data_dir());
#ifdef _WIN32
    CreateDirectoryA(dir, NULL);
#else
    mkdir(dir, 0755);
#endif
    snprintf(g_mm_path, sizeof g_mm_path, "%s/%s.conf", dir, nm[0] ? nm : "midi");
}
static void mm_save(void) {
    if (!g_mm_path[0]) return;
    FILE *f = fopen(g_mm_path, "w"); if (!f) return;
    fprintf(f, "# MONOLITH MIDI map for %s: page kind a b cc\n", g_mm_dev);
    for (int i = 0; i < g_mm_n; i++) fprintf(f, "%d %d %d %d %d\n", g_mm[i].page, g_mm[i].kind, g_mm[i].a, g_mm[i].b, g_mm[i].cc);
    fclose(f);
}
static void mm_device(const char *dev) {                  /* a new controller: its own map */
    if (!dev) dev = "";
    if (!strcmp(dev, g_mm_dev) && g_mm_path[0]) return;
    snprintf(g_mm_dev, sizeof g_mm_dev, "%s", dev); mm_file(dev); g_mm_n = 0;
    FILE *f = fopen(g_mm_path, "r"); if (!f) return;
    char ln[160];
    while (fgets(ln, sizeof ln, f) && g_mm_n < 256) {
        MmBind m = { 0 }; m.phys = -1;
        if (sscanf(ln, "%d %d %d %d %d", &m.page, &m.kind, &m.a, &m.b, &m.cc) == 5) g_mm[g_mm_n++] = m;
    }
    fclose(f);
    if (g_mm_n) od2_log("midimap: %d ties for %s", g_mm_n, dev);
}
static int mm_find_target(int page, int kind, int a, int b) {
    for (int i = 0; i < g_mm_n; i++) if (g_mm[i].page == page && g_mm[i].kind == kind && g_mm[i].a == a && g_mm[i].b == b) return i;
    return -1;
}
static void mm_del(int i) { g_mm[i] = g_mm[--g_mm_n]; }
void mono_midimap_toggle(void) {
    g_mm_on = !g_mm_on; g_mm_has = 0;
    const char *d = mapping_midi_device(); mm_device(d ? d : "");
    ui_toast(g_mm_on ? (d ? "MIDI MAP ON: tap a control, move a knob or fader" : "MIDI MAP ON (no MIDI controller connected)") : "MIDI MAP OFF");
}
/* in the mode, a tap picks (or unties) a control and never fires it; tabs still change the page */
static int mm_tap(const DjHit *h) {
    if (!g_mm_on) return 0;
    if (h->kind == HT_TAB) return 0;
    if (!gp_drag_kind(h->kind)) return 1;
    int pg = mm_page(), i = mm_find_target(pg, h->kind, h->a, h->b);
    if (g_mm_has && g_mm_kind == h->kind && g_mm_a == h->a && g_mm_b == h->b && i >= 0) { mm_del(i); mm_save(); g_mm_has = 0; ui_toast("MIDI MAP: untied"); return 1; }
    g_mm_has = 1; g_mm_kind = h->kind; g_mm_a = h->a; g_mm_b = h->b;
    ui_toast(i >= 0 ? "MIDI MAP: CC %d now. Move another control to change it, tap again to untie" : "MIDI MAP: move a knob or fader", i >= 0 ? g_mm[i].cc : 0);
    return 1;
}
static void mm_set(const DjHit *h, float v) {
    if (h->kind == HT_VDJF) { v = v < 0 ? 0 : v > 1 ? 1 : v; g_mono.ovr[h->a] = v; g_mono.held[h->a] = 0; g_mono.rel_at[h->a] = now_seconds(); return; }
    gp_set(h, v);
}
int mono_midimap_cc(int cc, int val, const char *dev) {
    mm_device(dev);
    int pg = mm_page();
    if (g_mm_on && g_mm_has) {                            /* tie it */
        for (int i = g_mm_n - 1; i >= 0; i--) if (g_mm[i].page == pg && (g_mm[i].cc == cc || (g_mm[i].kind == g_mm_kind && g_mm[i].a == g_mm_a && g_mm[i].b == g_mm_b))) mm_del(i);
        if (g_mm_n < 256) { MmBind m = { pg, g_mm_kind, g_mm_a, g_mm_b, cc, 0, 0, -1 }; g_mm[g_mm_n++] = m; mm_save(); }
        ui_toast("MIDI MAP: CC %d tied", cc); g_mm_has = 0;
        return 1;
    }
    for (int i = 0; i < g_mm_n; i++) {
        MmBind *m = &g_mm[i]; if (m->page != pg || m->cc != cc) continue;
        DjHit h = { 0, 0, 0, 0, m->kind, m->a, m->b, 0 };
        float cur = gp_get(&h), v = val / 127.f, last = m->phys; m->phys = v;
        if (m->armed && fabsf(cur - m->sent) > 0.02f) m->armed = 0;
        if (!m->armed) {
            int crossed = last >= 0 && ((last <= cur && v >= cur) || (last >= cur && v <= cur));
            if (fabsf(v - cur) <= 0.04f || crossed) m->armed = 1; else return 1;
        }
        mm_set(&h, v); m->sent = gp_get(&h);
        return 1;
    }
    return 0;
}
/* drawn last: an outline on every control that can be tied, its CC, and the picked one filled */
static void draw_midimap(void) {
    if (!g_mm_on) return;
    int pg = mm_page();
    for (int i = 0; i < g_ndjhit; i++) {
        DjHit *h = &g_djhit[i]; if (!gp_drag_kind(h->kind)) continue;
        int b = mm_find_target(pg, h->kind, h->a, h->b), picked = g_mm_has && g_mm_kind == h->kind && g_mm_a == h->a && g_mm_b == h->b;
        if (picked) { cola(DJ_PK, 90); fill(h->x, h->y, h->w, h->h); }
        col(b >= 0 ? DJ_PK : WHITE_); frame(h->x, h->y, h->w, h->h);
        if (b >= 0) { char t[12]; snprintf(t, sizeof t, "CC %d", g_mm[b].cc);
            col(DJ_PK); fill(h->x, h->y, UX(46), UY(18)); text(F_BOLD, UF(13), h->x + UX(3), h->y + UY(2), WHITE_, t); }
    }
    col(DJ_PK); fill(UX(480), UY(52), UX(320), UY(24));
    text_c(F_BOLD, UF(15), UX(640), UY(55), WHITE_, g_mm_dev[0] ? "MIDI MAP  /  TAP, THEN MOVE A CONTROL  /  CTRL+M EXIT" : "MIDI MAP  /  NO CONTROLLER  /  CTRL+M EXIT");
}
