/* SYNTH_V1 / RACK_V1: the sound of tracks A-D on decks 3 / 4, included by groove.c.
 *
 *   B, C, D: OSC -> FILTER -> AMP per voice; A: the drum voices, then one FILTER for the track.
 *   All four: DRIVE -> CRUSH -> DELAY -> REVERB on the track, and an LFO in time with the beat that
 *   moves the filter, the pitch or the volume (on the drums the pitch is taken at each hit).
 *
 * All values are 0..1 floats written by the control thread and read by the audio thread, like the
 * other track parameters. Choices (wave, LFO shape, target, rate ...) are 0..1 too, in equal steps, so
 * MIDI and gamepad move them like any fader. Every 16 samples snd_ctl works out the modulated
 * cutoff, pitch and volume, eases towards them (about 3 ms) and ramps in between: no zipper noise. */
#define SND_TICK 16
enum { PW_SAW, PW_SQUARE, PW_TRI, PW_SINE, PW_N };
enum { PS_SINE, PS_TRI, PS_SAW, PS_SQUARE, PS_RANDOM, PS_N };
enum { PT_FILTER, PT_PITCH, PT_VOLUME, PT_N };
#define PR_N 8
static const float LFO_BEATS[PR_N] = { 16, 8, 4, 2, 1, 0.5f, 1.f / 3, 0.25f };   /* one LFO turn: 4 bars .. 1/16 */
#define PD_N 6
static const float DLY_BEATS[PD_N] = { 0.25f, 1.f / 3, 0.5f, 0.75f, 1, 2 };       /* 1/16 1/8T 1/8 3/16 1/4 1/2 */

enum { P_WAVE, P_DETUNE, P_SUB, P_FON, P_CUTOFF, P_RESO, P_ENV, P_ATTACK, P_LON, P_SHAPE, P_TARGET, P_RATE, P_DEPTH,
       P_DON, P_TONE, P_CON, P_BITS, P_HOLD, P_EON, P_ETIME, P_EFB, P_EMIX, P_RON, P_RSIZE, P_RMIX, P_N };
static const char *SND_ID[P_N] = { "wave", "detune", "sub", "filter", "cutoff", "reso", "env", "attack", "lfo", "shape", "target", "rate", "depth",
       "drv", "tone", "crush", "bits", "hold", "delay", "time", "feedback", "mix", "reverb", "size", "wet" };

/* a preset: only what differs from SND_ZERO, as "id=value" with choices written as step numbers */
typedef struct { const char *name; float decay, drive, trim, third; const char *set; } SndPreset;
#define SND_NPRE 8
static const SndPreset SND_PRE[4][SND_NPRE] = {
    {   /* A DRUMS */
        { "CLEAN",  .50f, .10f, 1.f, 0, "" },
        { "ROOM",   .50f, .10f, 1.f, 0, "reverb=1 size=.35 wet=.35" },
        { "DUB",    .50f, .15f, 0.87f, 0, "delay=1 time=3 feedback=.55 mix=.4 reverb=1 size=.6 wet=.2" },
        { "LO-FI",  .45f, .30f, 1.f, 0, "drv=1 tone=.8 crush=1 bits=.45 hold=.3" },
        { "SMASH",  .65f, .85f, 0.70f, 0, "drv=1 tone=.9" },
        { "SWEEP",  .50f, .10f, 1.20f, 0, "filter=1 cutoff=.65 reso=.4 lfo=1 shape=1 target=0 rate=0 depth=.8" },
        { "GATE",   .80f, .30f, 0.80f, 0, "lfo=1 shape=3 target=2 rate=7 depth=.9 reverb=1 size=.5 wet=.3" },
        { "BROKEN", .50f, .40f, 0.75f, 0, "crush=1 bits=.6 hold=.5 lfo=1 shape=4 target=1 rate=7 depth=.55 delay=1 time=0 feedback=.4 mix=.25" },
    }, {   /* B SYNTH */
        { "PLUCK",  .35f, .10f, 1.48f, 0, "wave=0 detune=.35 cutoff=.131 env=.674" },
        { "ACID",   .45f, .45f, 0.61f, 0, "wave=0 cutoff=.25 reso=.85 env=.45 lfo=1 shape=0 target=0 rate=0 depth=.35 delay=1 time=3 feedback=.35 mix=.2" },
        { "STAB",   .30f, .20f, 1.36f, .5f, "wave=0 detune=.6 cutoff=.35 reso=.15 env=.55 reverb=1 size=.5 wet=.3" },
        { "LEAD",   .90f, .25f, 0.48f, 0, "wave=1 detune=.4 sub=.3 cutoff=.7 reso=.1 attack=.15 lfo=1 shape=0 target=1 rate=6 depth=.14 delay=1 time=2 feedback=.3 mix=.2" },
        { "BELL",   .85f, .00f, 0.90f, .5f, "wave=3 detune=.2 cutoff=1 delay=1 time=3 feedback=.45 mix=.3 reverb=1 size=.7 wet=.3" },
        { "CHIP",   .40f, .00f, 1.12f, 0, "wave=1 cutoff=.9 lfo=1 shape=3 target=1 rate=7 depth=1 crush=1 bits=.5 hold=.15" },
        { "SIREN",  .95f, .20f, 0.62f, 0, "wave=0 detune=.8 cutoff=.6 reso=.2 attack=.3 lfo=1 shape=1 target=1 rate=3 depth=.6 reverb=1 size=.7 wet=.35" },
        { "GLITCH", .40f, .30f, 0.78f, 0, "wave=1 detune=.2 cutoff=.45 reso=.6 env=.3 lfo=1 shape=4 target=0 rate=7 depth=.9 crush=1 bits=.5 hold=.35 delay=1 time=0 feedback=.5 mix=.25" },
    }, {   /* C PAD */
        { "WARM",   .50f, .10f, 1.f, .5f, "wave=0 detune=.2 cutoff=.355 attack=.602" },
        { "SWEEP",  .80f, .10f, .79f, .5f, "wave=0 detune=.35 sub=.2 cutoff=.45 reso=.35 attack=.5 lfo=1 shape=0 target=0 rate=1 depth=.7 reverb=1 size=.6 wet=.25" },
        { "WOBBLE", .90f, .10f, .67f, .5f, "wave=0 detune=.3 sub=.6 cutoff=.35 reso=.5 attack=.2 lfo=1 shape=0 target=0 rate=5 depth=.8" },
        { "GATE",   .90f, .10f, .82f, .5f, "wave=0 detune=.4 sub=.2 cutoff=.62 reso=.15 attack=.1 lfo=1 shape=3 target=2 rate=5 depth=1 delay=1 time=3 feedback=.35 mix=.2" },
        { "PUMP",   .95f, .10f, 1.f, .5f, "wave=0 detune=.35 sub=.3 cutoff=.55 reso=.1 attack=.2 lfo=1 shape=2 target=2 rate=4 depth=.9" },
        { "GLASS",  .60f, .00f, .49f, .5f, "wave=3 detune=.3 cutoff=.9 attack=.15 lfo=1 shape=0 target=1 rate=6 depth=.12 reverb=1 size=.75 wet=.4" },
        { "ORGAN",  .90f, .10f, .51f, .5f, "wave=1 detune=.1 sub=.5 cutoff=.5 reso=.1 attack=.05 lfo=1 shape=0 target=2 rate=6 depth=.4" },
        { "ROBOT",  .80f, .10f, .56f, .5f, "wave=1 detune=.15 sub=.2 cutoff=.5 reso=.65 attack=.05 lfo=1 shape=4 target=0 rate=7 depth=.8" },
    }, {   /* D BASS */
        { "ROUND",  .40f, .25f, 1.27f, .25f, "wave=3 filter=0" },
        { "SUB",    .60f, .05f, 1.20f, 0, "wave=3 sub=.5 filter=0" },
        { "WOBBLE", .90f, .35f, 1.20f, 0, "wave=0 detune=.2 sub=.6 cutoff=.35 reso=.45 lfo=1 shape=0 target=0 rate=5 depth=.8" },
        { "REESE",  .90f, .30f, 1.25f, 0, "wave=0 detune=1 sub=.5 cutoff=.42 reso=.1 attack=.1 lfo=1 shape=0 target=0 rate=1 depth=.3" },
        { "ACID",   .40f, .55f, 1.f, 0, "wave=0 cutoff=.15 reso=.85 env=.45 delay=1 time=3 feedback=.25 mix=.12" },
        { "GROWL",  .90f, .80f, 0.75f, 0, "wave=1 detune=.4 sub=.4 cutoff=.4 reso=.6 lfo=1 shape=1 target=0 rate=6 depth=.7 crush=1 bits=.35 hold=.1" },
        { "PICK",   .25f, .15f, 1.35f, 0, "wave=2 sub=.2 cutoff=.3 env=.4" },
        { "PUMP",   .95f, .30f, 1.30f, 0, "wave=0 detune=.3 sub=.6 cutoff=.4 lfo=1 shape=2 target=2 rate=4 depth=.95" },
    },
};
/* where a card's faders sit while it is off or a preset does not mention it */
static const float SND_ZERO[P_N] = { [P_FON] = 1, [P_CUTOFF] = .8f, [P_RATE] = 2 / 7.f, [P_TONE] = 1, [P_DEPTH] = .5f, [P_DON] = 1, [P_BITS] = .4f, [P_HOLD] = .2f,
                                     [P_ETIME] = 3 / 5.f, [P_EFB] = .4f, [P_EMIX] = .3f, [P_RSIZE] = .5f, [P_RMIX] = .3f };
static int snd_steps(int i) { return i == P_WAVE ? PW_N : i == P_SHAPE ? PS_N : i == P_TARGET ? PT_N : i == P_RATE ? PR_N : i == P_ETIME ? PD_N : 0; }

#define RV_N 4
typedef struct {
    float p[P_N];
    int   type;                                 /* 0..3 = A..D */
    int   pre;                                  /* the preset it started from */
    /* audio thread from here on */
    int   cnt, primed;
    float cut, st, amp;                         /* eased: cutoff 0..1, pitch in semitones, volume */
    float g, dg, k, pit, dpit, a, da;           /* per sample: filter g, damping, pitch ratio, volume */
    float ge, inscale;                          /* filter opening by the envelope */
    float ic1, ic2, tz1, tz2, ta;               /* A: the track's filter; TONE */
    int   hc; float hv, cq; int hn;             /* CRUSH */
    float *dl; int dn, dw, dfill; float dt, dtw, dz;     /* DELAY: line, size, write, how much is written, time now / wanted */
    float *rl[RV_N]; int rn[RV_N], ri[RV_N]; float rz[RV_N], rfb;   /* REVERB: a 4-line feedback network */
    float em, rm;                               /* eased wet levels: a card switched off fades out */
} Snd;
static Snd g_snd[2][4];

static inline int snd_opt(float v, int n) { int i = (int)(v * (n - 1) + 0.5f); return i < 0 ? 0 : i >= n ? n - 1 : i; }
static void snd_preset(Snd *s, int i) {
    const SndPreset *q = &SND_PRE[s->type][i];
    float p[P_N]; memcpy(p, SND_ZERO, sizeof p);
    if (s->type == 0) p[P_FON] = 0;              /* the drums start without a filter */
    char b[300]; snprintf(b, sizeof b, "%s", q->set);
    for (char *c = b; *c; ) {
        char *e = strchr(c, '='), *n; if (!e) break;
        *e++ = 0; float v = strtof(e, &n);
        for (int k = 0; k < P_N; k++) if (!strcmp(c, SND_ID[k])) p[k] = snd_steps(k) ? v / (snd_steps(k) - 1) : v;
        c = n; while (*c == ' ') c++;
    }
    memcpy(s->p, p, sizeof p); s->pre = i;
}
static void snd_alloc(Snd *s, int rate) {
    static const float MS[RV_N] = { 31.1f, 37.9f, 43.3f, 53.9f };
    free(s->dl); s->dn = (int)(rate * 2.1f); s->dl = calloc((size_t)s->dn, sizeof(float));
    for (int i = 0; i < RV_N; i++) { free(s->rl[i]); s->rn[i] = (int)(rate * MS[i] / 1000); s->rl[i] = calloc((size_t)s->rn[i], sizeof(float)); s->ri[i] = 0; s->rz[i] = 0; }
    s->dw = s->dfill = 0; s->dt = 0; s->cnt = s->primed = 0; s->ic1 = s->ic2 = s->tz1 = s->tz2 = s->dz = s->em = s->rm = 0;
}
/* everything stopped: forget the echoes (audio thread) */
static void snd_silence(Snd *s) {
    s->dfill = 0; s->dz = 0;
    for (int i = 0; i < RV_N; i++) { if (s->rl[i]) memset(s->rl[i], 0, (size_t)s->rn[i] * sizeof(float)); s->rz[i] = 0; }
}
/* one LFO turn, -1..1; n = which turn (for RANDOM) */
static float lfo_shape(int s, float ph, int n) {
    switch (s) {
    case PS_SINE:   return sinf(6.2831853f * ph);
    case PS_TRI:    return ph < 0.25f ? 4 * ph : ph < 0.75f ? 2 - 4 * ph : 4 * ph - 4;
    case PS_SAW:    return 2 * ph - 1;
    case PS_SQUARE: return ph < 0.5f ? 1.f : -1.f;
    default: { uint32_t h = (uint32_t)n * 2654435761u; h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; return (h & 0xffff) / 32767.5f - 1; }
    }
}
static float snd_lfo(const Snd *s, double beat) {
    double turn = beat / LFO_BEATS[snd_opt(s->p[P_RATE], PR_N)], fl = floor(turn);
    return lfo_shape(snd_opt(s->p[P_SHAPE], PS_N), (float)(turn - fl), (int)fl);
}
static inline float snd_depth(const Snd *s, int target) { return s->p[P_LON] >= 0.5f && snd_opt(s->p[P_TARGET], PT_N) == target ? s->p[P_DEPTH] : 0; }
static void snd_ctl(Snd *s, double beat, double binc, float rate) {
    const float *p = s->p;
    float l = snd_lfo(s, beat), df = snd_depth(s, PT_FILTER), dp = snd_depth(s, PT_PITCH), dv = snd_depth(s, PT_VOLUME);
    float cut = p[P_CUTOFF] + 0.5f * df * l; cut = cut < 0 ? 0 : cut > 1 ? 1 : cut;
    float st = 12.f * dp * dp * l;                                              /* fine vibrato low down, an octave at 100 */
    float amp = (1 - dv * (0.5f - 0.5f * l)) * SND_PRE[s->type][s->pre].trim;
    if (!s->primed) { s->cut = cut; s->st = st; s->amp = amp; }
    else { s->cut += 0.1f * (cut - s->cut); s->st += 0.1f * (st - s->st); s->amp += 0.1f * (amp - s->amp); }
    float hz = 80.f * powf(150.f, s->cut); if (hz > 0.45f * rate) hz = 0.45f * rate;
    float g = tanf(3.14159265f * hz / rate), pit = powf(2.f, s->st / 12.f);
    if (!s->primed) { s->g = g; s->pit = pit; s->a = s->amp; s->primed = 1; }
    s->dg = (g - s->g) / SND_TICK; s->dpit = (pit - s->pit) / SND_TICK; s->da = (s->amp - s->a) / SND_TICK;
    s->k = 2.f - 1.75f * p[P_RESO]; s->inscale = 1.f / (1.f + 0.6f * p[P_RESO]);
    s->ge = tanf(3.14159265f * fminf(12000.f * p[P_ENV] * p[P_ENV], 0.4f * rate) / rate);
    s->ta = p[P_DON] >= 0.5f && p[P_TONE] < 0.99f ? 1 - expf(-6.2831853f * 300.f * powf(50.f, p[P_TONE]) / rate) : 0;
    int cr = p[P_CON] >= 0.5f;
    s->cq = cr ? powf(2.f, 11.f - 9.f * p[P_BITS]) : 0; s->hn = cr ? 1 + (int)(p[P_HOLD] * p[P_HOLD] * 40.f * rate / 48000.f) : 1;
    double dt = DLY_BEATS[snd_opt(p[P_ETIME], PD_N)] / (binc > 1e-9 ? binc : 1e-9);
    s->dtw = (float)(dt > s->dn - 4 ? s->dn - 4 : dt); if (s->dt < 1) s->dt = s->dtw;
    s->em += 0.05f * ((p[P_EON] >= 0.5f ? p[P_EMIX] : 0) - s->em); if (s->em < 1e-5f) s->em = 0;
    s->rm += 0.05f * ((p[P_RON] >= 0.5f ? p[P_RMIX] : 0) - s->rm); if (s->rm < 1e-5f) s->rm = 0;
    s->rfb = powf(10.f, -3.f * 0.042f / (0.3f * powf(20.f, p[P_RSIZE])));        /* 0.3 .. 6 s */
}
static inline void snd_advance(Snd *s, double beat, double binc, float rate) {  /* once per sample, before the voices */
    if (s->cnt-- <= 0) { snd_ctl(s, beat, binc, rate); s->cnt = SND_TICK - 1; }
    s->g += s->dg; s->pit += s->dpit; s->a += s->da;
}
/* the track's effects, after its voices */
static inline float snd_fx(Snd *s, float y) {
    if (s->type == 0) {
        if (s->p[P_FON] >= 0.5f) {
            float a1 = 1.f / (1.f + s->g * (s->g + s->k)), v3 = y * s->inscale - s->ic2, v1 = a1 * (s->ic1 + s->g * v3), v2 = s->ic2 + s->g * v1;
            s->ic1 = 2 * v1 - s->ic1; s->ic2 = 2 * v2 - s->ic2; y = v2;
        }
        y *= s->a;
    }
    if (s->ta > 0) { s->tz1 += s->ta * (y - s->tz1); s->tz2 += s->ta * (s->tz1 - s->tz2); y = s->tz2; }
    if (s->cq > 0) { if (s->hc-- <= 0) { s->hv = floorf(y * s->cq + 0.5f) / s->cq; s->hc = s->hn - 1; } y = s->hv; }
    if (s->em > 0 && s->dl) {
        s->dt += 0.0004f * (s->dtw - s->dt);                                    /* a new time glides in like tape */
        float r = (float)s->dw - s->dt, w = 0; if (r < 0) r += s->dn;
        if (s->dt + 2 < s->dfill) { int i = (int)r, j = i + 1 >= s->dn ? 0 : i + 1; if (i >= s->dn) i = 0; w = s->dl[i] + (s->dl[j] - s->dl[i]) * (r - (int)r); }
        s->dz += 0.45f * (w - s->dz);                                           /* each echo a little darker */
        s->dl[s->dw] = y + s->dz * s->p[P_EFB] * 0.9f;
        if (++s->dw >= s->dn) s->dw = 0;
        if (s->dfill < s->dn) s->dfill++;
        y += w * s->em * 1.2f;
    } else s->dfill = 0;
    if (s->rm > 0 && s->rl[0]) {
        float o[RV_N], sum = 0;
        for (int i = 0; i < RV_N; i++) { o[i] = s->rl[i][s->ri[i]]; s->rz[i] += 0.35f * (o[i] - s->rz[i]); o[i] = s->rz[i]; sum += o[i]; }
        for (int i = 0; i < RV_N; i++) { s->rl[i][s->ri[i]] = y * 0.5f + s->rfb * (o[i] - 0.5f * sum); if (++s->ri[i] >= s->rn[i]) s->ri[i] = 0; }   /* Householder: keeps the energy */
        y += (o[0] - o[1] + o[2] - o[3]) * s->rm * 1.4f;
    }
    return y;
}
static inline float osc_blep(float t, float dt) {                             /* rounds off the jumps of saw and square: no aliasing */
    if (t < dt) { t /= dt; return t + t - t * t - 1; }
    if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
    return 0;
}
static inline float osc_wave(int w, float ph, float dt) {
    switch (w) {
    case PW_SAW:    return 2 * ph - 1 - osc_blep(ph, dt);
    case PW_SQUARE: { float q = ph + 0.5f; if (q >= 1) q -= 1; return 0.8f * ((ph < 0.5f ? 1.f : -1.f) + osc_blep(ph, dt) - osc_blep(q, dt)); }
    case PW_TRI:    return 1.4f * (ph < 0.5f ? 4 * ph - 1 : 3 - 4 * ph);
    default:        return sinf(6.2831853f * ph);
    }
}
static inline float snd_attack_s(const Snd *s) { return 0.003f * powf(667.f, s->p[P_ATTACK]); }   /* 3 ms .. 2 s */
