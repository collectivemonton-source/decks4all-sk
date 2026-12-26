/* SCALE_V1, LONGCLIP_V1, INSTSAVE_V1: notes, loop length and saving for tracks A-D of decks 3 / 4.
 * Included by groove.c (control thread, except row_midi).
 *
 * A melodic clip stores semitones over the key's root, not scale steps: changing the key moves the
 * whole clip, changing the scale plays each note as the nearest one of that scale, and going back to
 * the first scale brings the first notes back. */
#define NSCALE 8
static const struct { const char *name; int n; int8_t s[12]; } SCALES[NSCALE] = {
    { "MINOR", 7, { 0, 2, 3, 5, 7, 8, 10 } },     { "MAJOR", 7, { 0, 2, 4, 5, 7, 9, 11 } },
    { "PENTATONIC", 5, { 0, 3, 5, 7, 10 } },      { "BLUES", 6, { 0, 3, 5, 6, 7, 10 } },
    { "DORIAN", 7, { 0, 2, 3, 5, 7, 9, 10 } },    { "PHRYGIAN", 7, { 0, 1, 3, 5, 7, 8, 10 } },
    { "HARM MINOR", 7, { 0, 2, 3, 5, 7, 8, 11 } }, { "ALL NOTES", 12, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } },
};
static const char *NOTE_NAME[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
static _Atomic int g_key[2] = { 9, 9 }, g_scale[2];          /* A minor */

static int scale_snap(int sc, int semi) {                    /* the nearest note of the scale; halfway goes down */
    int o = semi / 12, s = semi % 12, best = 0, bd = 99;
    for (int i = 0; i < SCALES[sc].n; i++) { int d = abs(SCALES[sc].s[i] - s); if (d < bd) { bd = d; best = SCALES[sc].s[i]; } }
    return o * 12 + best;
}
static int row_midi(int g, int t, int semi) {
    if (g < 0 || g > 1) return semi;
    int k = atomic_load_explicit(&g_key[g], memory_order_relaxed) - 9; if (k < -5) k += 12;      /* A = 0; D# .. G# below or above, whichever is near */
    return G.g[g].t[t].base + k + scale_snap(atomic_load_explicit(&g_scale[g], memory_order_relaxed), semi);
}
static int trk_ok(int g, int t, int c) { return g >= 0 && g < 2 && t >= 0 && t < 4 && c >= 0 && c < NC; }
int  groove_melodic(int g, int t) { return trk_ok(g, t, 0) && G.g[g].t[t].base > 0; }
int  groove_key(int g) { return g == 0 || g == 1 ? atomic_load(&g_key[g]) : 9; }
void groove_key_set(int g, int k) { if (g == 0 || g == 1) { atomic_store(&g_key[g], ((k % 12) + 12) % 12); g_inst_dirty = SDL_GetTicks() | 1; } }
int  groove_scale(int g) { return g == 0 || g == 1 ? atomic_load(&g_scale[g]) : 0; }
void groove_scale_set(int g, int s) { if (g == 0 || g == 1) { atomic_store(&g_scale[g], ((s % NSCALE) + NSCALE) % NSCALE); g_inst_dirty = SDL_GetTicks() | 1; } }
int  groove_scales(void) { return NSCALE; }
const char *groove_scale_name(int s) { return s >= 0 && s < NSCALE ? SCALES[s].name : ""; }
const char *groove_key_name(int k) { return NOTE_NAME[((k % 12) + 12) % 12]; }
int  groove_octave_degrees(int g) { return SCALES[groove_scale(g)].n; }
int  groove_degrees(int g) { return NS / 12 * groove_octave_degrees(g); }
int  groove_degree_semi(int g, int d) { int n = groove_octave_degrees(g); return d < 0 || d >= groove_degrees(g) ? -1 : d / n * 12 + SCALES[groove_scale(g)].s[d % n]; }
const char *groove_degree_name(int g, int t, int d, char *b, int n) {
    int s = groove_degree_semi(g, d); if (s < 0 || !groove_melodic(g, t)) { snprintf(b, n, "-"); return b; }
    int m = row_midi(g, t, s); snprintf(b, n, "%s%d", NOTE_NAME[m % 12], m / 12 - 1); return b;
}
/* a cell of the grid stands for every stored note the scale moves there */
int groove_note(int g, int t, int c, int d, int step) {
    int s = groove_degree_semi(g, d), v = 0; if (s < 0 || !trk_ok(g, t, c) || step < 0 || step >= NST) return 0;
    for (int r = s / 12 * 12; r < s / 12 * 12 + 12; r++) { int x = G.g[g].t[t].clip[c].vel[r][step]; if (x > v && scale_snap(groove_scale(g), r) == s) v = x; }
    return v;
}
void groove_note_toggle(int g, int t, int c, int d, int step) {
    int s = groove_degree_semi(g, d); if (s < 0 || !groove_melodic(g, t) || !trk_ok(g, t, c) || step < 0 || step >= NST) return;
    Clip *k = &G.g[g].t[t].clip[c];
    if (groove_note(g, t, c, d, step)) { for (int r = s / 12 * 12; r < s / 12 * 12 + 12; r++) if (scale_snap(groove_scale(g), r) == s) k->vel[r][step] = 0; }
    else k->vel[s][step] = 110;
    clip_edited(g, t, c);
}
void groove_note_range(int g, int t, int c, int *lo, int *hi) {           /* lowest and highest degree in use, -1 = empty */
    *lo = *hi = -1; if (!trk_ok(g, t, c)) return;
    const Clip *k = &G.g[g].t[t].clip[c]; int n = groove_degrees(g);
    for (int r = 0; r < NS; r++) for (int s = 0; s < 16 * k->bars; s++) if (k->vel[r][s]) {
        int q = scale_snap(groove_scale(g), r); for (int d = 0; d < n; d++) if (groove_degree_semi(g, d) == q) { if (*lo < 0) *lo = d; if (d > *hi) *hi = d; }
        break;
    }
}
int  groove_bars(int g, int t, int c) { return g >= 0 && g < NG && t >= 0 && t < NT && c >= 0 && c < NC ? G.g[g].t[t].clip[c].bars : 1; }
/* a longer loop starts as copies of what is there, so it sounds the same until it is edited;
 * bars that were written before (and hidden by a shorter length) come back as they were */
void groove_bars_set(int g, int t, int c, int bars) {
    if (!trk_ok(g, t, c) || (bars != 1 && bars != 2 && bars != 4 && bars != 8)) return;
    Clip *k = &G.g[g].t[t].clip[c]; int b0 = k->bars;
    for (int b = b0; b < bars; b++) {
        int any = 0; for (int r = 0; r < NS; r++) for (int s = 0; s < 16; s++) any |= k->vel[r][b * 16 + s];
        if (!any) for (int r = 0; r < NS; r++) memcpy(&k->vel[r][b * 16], &k->vel[r][(b % b0) * 16], 16);
    }
    k->bars = bars; clip_edited(g, t, c);
}
int  groove_clip_pos(int g, int t) {
    int c = groove_playing_g(g, t); if (c < 0) return -1;
    int len = 16 * G.g[g].t[t].clip[c].bars, s = (G.last_step - atomic_load(&G.g[g].t[t].start)) % len;
    return s < 0 ? s + len : s;
}
int  groove_mini(int g, int t, int c, int lane, int col) { return g >= 0 && g < NG && t >= 0 && t < NT && c >= 0 && c < NC && lane >= 0 && lane < 4 ? G.g[g].t[t].clip[c].mini[lane] >> col & 1 : 0; }

/* ---- sounds --------------------------------------------------------------- */
int  groove_snd_presets(void) { return SND_NPRE; }
const char *groove_snd_name(int t, int i) { return t >= 0 && t < 4 && i >= 0 && i < SND_NPRE ? SND_PRE[t][i].name : ""; }
void groove_snd_load(int g, int t, int i) {                 /* LEVEL and TUNE stay where the user left them */
    if (!trk_ok(g, t, 0) || i < 0 || i >= SND_NPRE) return;
    snd_preset(&g_snd[g][t], i);
    Trk *k = &G.g[g].t[t]; k->decay = SND_PRE[t][i].decay; k->drive = SND_PRE[t][i].drive; voices_sync(k, g * 8 + t);
    g_inst_dirty = SDL_GetTicks() | 1;
}
int groove_snd_preset(int g, int t, int *edited) {
    if (!trk_ok(g, t, 0)) return 0;
    const Snd *s = &g_snd[g][t]; const Trk *k = &G.g[g].t[t];
    if (edited) {
        Snd q; q.type = t; snd_preset(&q, s->pre);
        *edited = fabsf(k->decay - SND_PRE[t][s->pre].decay) > 0.004f || fabsf(k->drive - SND_PRE[t][s->pre].drive) > 0.004f;
        for (int i = 0; i < P_N; i++) if (fabsf(s->p[i] - q.p[i]) > 0.004f) *edited = 1;
    }
    return s->pre;
}
float groove_osc_draw(int kind, float ph) { return kind == PW_SAW ? 2 * ph - 1 : lfo_shape(kind == PW_SQUARE ? PS_SQUARE : kind == PW_TRI ? PS_TRI : PS_SINE, ph, 0); }
float groove_lfo_draw(int shape, float turn) { float f = floorf(turn); return lfo_shape(shape, turn - f, (int)f); }
double groove_lfo_turn(int g, int t) { return trk_ok(g, t, 0) ? G.beat / LFO_BEATS[snd_opt(g_snd[g][t].p[P_RATE], PR_N)] : 0; }

/* ---- data/instruments.txt --------------------------------------------------
 * key L 9 0                       deck, key, scale number
 * snd L C SWEEP level=.. decay=.. ...
 * clip L C 2 4 16:12:110 ...      deck, track, clip, bars, then step:row:velocity (only clips the user changed) */
static char g_inst_path[1100];
static void inst_save_now(void) {
    if (room_guest()) return;                          /* ROOM_V1: those are the host's */
    if (!g_inst_dirty || !g_inst_path[0]) return;
    g_inst_dirty = 0;
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.new", g_inst_path);
    FILE *f = fopen(tmp, "w"); if (!f) return;
    for (int g = 0; g < 2; g++) {
        char L = g ? 'R' : 'L';
        fprintf(f, "key %c %d %d\n", L, groove_key(g), groove_scale(g));
        for (int t = 0; t < 4; t++) {
            const Trk *k = &G.g[g].t[t];
            fprintf(f, "snd %c %c %s level=%.3f decay=%.3f tune=%.3f drive=%.3f", L, 'A' + t, SND_PRE[t][g_snd[g][t].pre].name, k->level, k->decay, k->tune, k->drive);
            for (int i = 0; i < P_N; i++) fprintf(f, " %s=%.3f", SND_ID[i], g_snd[g][t].p[i]);
            fprintf(f, "\n");
            for (int c = 0; c < NC; c++) if (k->clip[c].own) {
                fprintf(f, "clip %c %c %d %d", L, 'A' + t, c + 1, k->clip[c].bars);
                const uint8_t (*v)[NST] = k->clip[c].remixed ? g_keep[g][t][c] : k->clip[c].vel;
                for (int s = 0; s < NST; s++) for (int r = 0; r < NS; r++) if (v[r][s]) fprintf(f, " %d:%d:%d", s, r, v[r][s]);
                fprintf(f, "\n");
            }
        }
    }
    int ok = !ferror(f); if (fclose(f) != 0) ok = 0;
    if (!ok) { remove(tmp); return; }
#ifdef _WIN32
    remove(g_inst_path);                                    /* rename does not replace a file on Windows */
#endif
    rename(tmp, g_inst_path);
}
static void inst_load(void) {
    FILE *f = g_inst_path[0] ? fopen(g_inst_path, "r") : NULL; if (!f) return;
    size_t cap = 1 << 18; char *l = malloc(cap); int nc = 0;       /* a full clip is long: 48 x 128 cells */
    while (l && fgets(l, (int)cap, f)) {
        char *sv = l, *w = strtok(sv, " \r\n"), *a = strtok(NULL, " \r\n"); if (!w || !a) continue;
        int g = *a == 'L' ? 0 : *a == 'R' ? 1 : -1; if (g < 0) continue;
        if (!strcmp(w, "key")) {
            char *k = strtok(NULL, " \r\n"), *s = strtok(NULL, " \r\n"); if (!k || !s) continue;
            groove_key_set(g, atoi(k)); groove_scale_set(g, atoi(s));
            continue;
        }
        char *tt = strtok(NULL, " \r\n"); int t = tt ? *tt - 'A' : -1; if (t < 0 || t > 3) continue;
        Trk *k = &G.g[g].t[t];
        if (!strcmp(w, "snd")) {
            char *nm = strtok(NULL, " \r\n"); if (!nm) continue;
            for (int i = 0; i < SND_NPRE; i++) if (!strcmp(nm, SND_PRE[t][i].name)) snd_preset(&g_snd[g][t], i);
            for (char *s; (s = strtok(NULL, " \r\n")); ) {
                char *e = strchr(s, '='), id[24]; if (!e) continue;
                *e++ = 0; float v = (float)atof(e); if (!(v >= 0 && v <= 1)) continue;
                snprintf(id, sizeof id, "%c.%c.%s", g ? 'R' : 'L', 'A' + t, s); groove_param_set(id, v);
            }
        } else if (!strcmp(w, "clip")) {
            char *cs = strtok(NULL, " \r\n"), *bs = strtok(NULL, " \r\n"); int c = cs ? atoi(cs) - 1 : -1, b = bs ? atoi(bs) : 0;
            if (c < 0 || c >= NC || (b != 1 && b != 2 && b != 4 && b != 8)) continue;
            Clip *q = &k->clip[c]; memset(q->vel, 0, sizeof q->vel); q->bars = b; q->own = 1; nc++;
            for (char *s; (s = strtok(NULL, " \r\n")); ) { int st, r, v; if (sscanf(s, "%d:%d:%d", &st, &r, &v) == 3 && st >= 0 && st < NST && r >= 0 && r < (k->base ? NS : NR) && v > 0 && v < 128) q->vel[r][st] = (uint8_t)v; }
            clip_mini(q, k->base);
        }
    }
    free(l); fclose(f); g_inst_dirty = 0;
    od2_log("instruments: sounds, scales and %d clips loaded", nc);
}
void groove_inst_init(const char *data) {
    if (!data || !*data) return;
    snprintf(g_inst_path, sizeof g_inst_path, "%s/instruments.txt", data); g_inst_dirty = 0; inst_load();
}
