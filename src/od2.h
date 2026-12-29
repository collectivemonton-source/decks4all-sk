/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decks4all -- a two-deck DJ player for 720x720 handhelds.
 *
 * Threads:
 *   main      UI, input and rendering
 *   network   UDP control and lock-free audio queues
 *   capture   optional DVS decoding
 *   audio     SDL callback: mixes both decks (engine.c)
 *   loader    one per deck load: decode + analyse (track.c)
 *   library   background analysis of the music folder (library.c)
 *
 * Shared-state rules: discrete deck changes (load, cue, play, seek, loop,
 * sync on/off) happen with the audio device locked. Continuous controls
 * (jog, filter, volume, crossfader, tempo) are plain floats/doubles written
 * by the UI and read by the audio thread; aligned loads/stores are atomic
 * on aarch64 and x86_64, and a torn update would only last one block.
 * Decoded PCM is published by the loader through atomic counters.
 */
#ifndef OD2_H
#define OD2_H

#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdatomic.h>

#define OD2_VERSION "1.34"

/* ---- fast math for the audio callback ----------------------------------
 * Inline replacements for libm transcendentals: each library call costs
 * 200–1000 cycles on the A35 with unpredictable timing; these are pure
 * arithmetic (multiply-add + one integer shift) and cost < 20 cycles. */
#include <math.h>
static inline float fast_exp2f(float x) {
    float fl = floorf(x);
    float fr = x - fl;
    float y = 1.f + fr * (0.6931472f + fr * 0.2274112f);
    union { float f; int32_t i; } u = { .i = ((int32_t)fl + 127) << 23 };
    return y * u.f;
}
static inline float fast_db2lin(float db) {
    if (db == 0.f) return 1.f;
    return fast_exp2f(db * 0.16609640474f);
}
static inline float fast_expf(float x) {
    return fast_exp2f(x * 1.4426950409f);
}
static inline float fast_tanpif(float x) {
    float u = 3.14159265f * x, u2 = u * u;
    return u * (15.f - u2) / (15.f - 6.f * u2);
}
static inline float fast_sinf_q(float x) {
    float x2 = x * x;
    return x * (1.f + x2 * (-0.16605f + x2 * 0.00761f));
}
static inline float fast_cosf_q(float x) {
    float x2 = x * x;
    return 1.f + x2 * (-0.49670f + x2 * 0.03679f);
}
static inline float fast_powf(float log2_base, float x) {
    return fast_exp2f(x * log2_base);
}
/* sin(2*pi*phase) for phase in [0,1): full-period LFO */
static inline float fast_sin_full(float phase) {
    float x = phase - floorf(phase);
    float sign = 1.f;
    if (x >= 0.5f) { x -= 0.5f; sign = -1.f; }
    if (x > 0.25f) x = 0.5f - x;
    return sign * fast_sinf_q(x * 6.28318531f);
}

/* ---- layout ------------------------------------------------------------ */
/* The layout is drawn in logical pixels. 720x720 is the reference: there
 * everything is exactly as designed. Other screens get the same rows
 * stretched to their width, and the waveforms take the spare height
 * (screen_pick() in main.c). */
extern int g_sw, g_sh;
#define SCREEN_W g_sw
#define SCREEN_H g_sh
extern int g_desktop;
void screen_pick(int w, int h);

/* ---- PCM storage ------------------------------------------------------- */
/* Decoded audio lives in fixed chunks so the loader can keep appending while
 * the audio thread reads -- no realloc under a reader. Stereo int16 at the
 * output rate: 5.5 min = 58 MB. */
#define CHUNK_SHIFT   16
#define CHUNK_FRAMES  (1 << CHUNK_SHIFT)          /* 65536 frames */
#define CHUNK_MASK    (CHUNK_FRAMES - 1)
#define MAX_CHUNKS    2048                         /* ~50 min @ 44.1 kHz */

/* ---- analysis ---------------------------------------------------------- */
#define WAVE_CPS      150.0   /* waveform columns per second */
#define ENV_RATE      100.0   /* onset envelope rate, Hz */
#define FINE_RATE     1000.0  /* fine low-band envelope, Hz (beat refine) */
#define MAX_WAVE_COLS ((int)(WAVE_CPS * 60 * 50))

enum { BAND_LOW, BAND_MID, BAND_HIGH, NBANDS };

#define COVER_SIDE 48
typedef struct {
    uint16_t pixels[COVER_SIDE*COVER_SIDE];
    int valid;
} CoverArt;
void cover_load(CoverArt *out,const char *path);

typedef struct Track {
    CoverArt cover;
    atomic_int cover_ready;
    char     path[1024];
    char     title[256];
    char     artist[256];
    char     key[16];

    int      rate;                      /* == engine output rate */
    int16_t *chunk[MAX_CHUNKS];
    _Atomic int64_t frames_ready;       /* decoded, readable */
    _Atomic int     decode_state;       /* 0 running, 1 done, -1 failed */
    int64_t  total_frames;              /* valid once decode_state == 1 */

    uint8_t *wave;                      /* NBANDS bytes per column */
    _Atomic int wave_cols;              /* columns published */

    _Atomic int analysed;               /* bpm / grid valid */
    double   bpm;                       /* native tempo */
    double   first_beat;                /* seconds: a beat on the grid */
    double   audio_start;               /* seconds: first audible sound */
    double   default_cue;               /* seconds */
    float    wave_gain;                 /* display normalisation */
    float    lufs, lufs_loud, peak_db;  /* see AnalysisResult; valid once loud_ok */
    float    lufs_top[4];
    _Atomic int loud_ok;
    int      key_det;                   /* detected key, -1 none (key.c) */

    /* Stems (stems.c): when a track has them, the stems REPLACE chunk[] --
     * the deck plays their sum (each stem with its own level), and the full
     * mix is never kept in memory, so a stem track costs 4x a plain one, not
     * 5x. Stem frame f lines up with frame f of the track file (the offset
     * between them is measured once and cached). */
    int      want_stems;
    double   cached_dur;                /* seconds, from the analysis cache (0 unknown) */
    int16_t *(*stem)[MAX_CHUNKS];       /* NULL, or NSTEMS chunk tables (a missing stem: all NULL) */
    int      stem_mask;                 /* bit s: stem s present */
    _Atomic int stem_state;             /* STEMS_* */
    uint8_t *swave;                     /* NSTEMS bytes per waveform column: each stem's level */
    _Atomic int swave_cols;

    _Atomic int cancel;
    SDL_Thread *thread;
    _Atomic int refs;                   /* freed when it drops to 0 */
} Track;

/* ---- stems (stems.c) ------------------------------------------------------ */
enum { STEM_VOC, STEM_DRM, STEM_BAS, STEM_INS, NSTEMS };
enum { STEMS_NONE, STEMS_ON = 1, STEMS_LOADING = 2, STEMS_NO_MEMORY = -1, STEMS_NO_MATCH = -2 };
extern const char *STEM_SHORT[NSTEMS];          /* VOC DRM BAS INS */
extern const char *STEM_LONG[NSTEMS];           /* vocals drums bass other */
/* the stem files of a track (mask of the ones found; stems need at least two) */
int     stems_find(const char *track_path, char out[NSTEMS][1024]);
/* "Track (Vocals).wav" -> STEM_VOC and the length of "Track"; -1 when the
 * name is not a stem name. Folders named "<track>.stems" are always stems. */
int     stems_suffix(const char *name, size_t *base_len);
int     stems_is_folder(const char *name);
long    mem_available_mb(void);                 /* -1 where the system does not say */
extern _Atomic long long g_pcm_bytes;           /* decoded audio held by all tracks */
#define STEM_MEM_MAX_MB 700                     /* every device is treated as a 1 GB one */
#define STEM_MEM_RESERVE_MB 150                 /* never leave the system less than this */
int     stems_offset(const char *track_path, char stem_paths[NSTEMS][1024], int mask, int rate, int *offset);
float   stems_mix_sample(const Track *t, int64_t frame, int ch);   /* unit levels (editor, analysis) */

/* ---- streaming analyser (analysis.c) ----------------------------------- */
typedef struct Analyzer Analyzer;
Analyzer *analyzer_new(int rate, Track *publish_to);   /* publish_to may be NULL */
void      analyzer_feed(Analyzer *a, const int16_t *stereo, int frames);
/* Finish: tempo, grid, cue. Returns 0 on success. Waveform written to out_wave
 * (malloc'd, NBANDS*ncols) when out_wave != NULL. */
typedef struct {
    double bpm, first_beat, audio_start, default_cue, duration;
    float  wave_gain;
    uint8_t *wave; int wave_cols;
    double confidence;
    int    user_grid;             /* bpm / first_beat come from the grid editor */
    float  lufs, lufs_loud;       /* integrated / loud-part (loudest 30 %) loudness, LUFS (LOUD_UNKNOWN: none) */
    float  lufs_top[4];           /* power mean of the loudest 50 / 30 / 20 / 10 % of 3 s windows */
    int    key;                   /* detected key: 0..11 major (root C..B), 12..23 minor, -1 unknown */
    float  key_conf;
    float  peak_db;               /* sample peak, dBFS */
} AnalysisResult;
#define LOUD_UNKNOWN (-200.f)
int       analyzer_finish(Analyzer *a, AnalysisResult *r);
/* key detection (key.c), fed by the analyser */
typedef struct KeyDet KeyDet;
KeyDet *keydet_new(int rate);
void    keydet_feed(KeyDet *k, float mono);
int     keydet_finish(KeyDet *k, float *confidence);
void    keydet_free(KeyDet *k);
int     key_parse(const char *notation);       /* Camelot, Open Key or note names -> key index, -1 */
int     key_camelot(int key);                  /* 1..12 */
void    key_name(int key, char *b, size_t n);  /* "8A  A min" */
void    key_short(int key, char *b, size_t n); /* "8A" */
void    key_music(int key, char *b, size_t n); /* "A minor" */
int     key_resolve(const char *tag, int detected);           /* tag or detected, per Settings */
void    key_label(const char *tag, int detected, char *b, size_t n);   /* "8A \xC2\xB7 A min" */
void      analyzer_free(Analyzer *a);

/* ---- decoding (track.c) ------------------------------------------------ */
typedef struct Decoder Decoder;
Decoder *decoder_open(const char *path, int out_rate);
/* Reads up to max frames of stereo int16 at out_rate. Returns frames read,
 * 0 at end, -1 on error. */
int      decoder_read(Decoder *d, int16_t *out, int max);
void     decoder_close(Decoder *d);
int      is_audio_file(const char *name);
void     read_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);
void     library_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);

Track   *track_load(const char *path, int rate, const char *cache_dir, int want_stems);   /* async */
void     track_retain(Track *t);
void     track_release(Track *t);

static inline float track_sample(const Track *t, int64_t frame, int ch) {
    if (frame < 0) return 0.f;
    int64_t ready = atomic_load_explicit(&((Track *)t)->frames_ready, memory_order_acquire);
    if (frame >= ready) return 0.f;
    if (t->stem) return stems_mix_sample(t, frame, ch);
    const int16_t *c = t->chunk[frame >> CHUNK_SHIFT];
    return c[((frame & CHUNK_MASK) << 1) + ch] * (1.0f / 32768.0f);
}

/* ---- cache (track.c) --------------------------------------------------- */
int  cache_load(const char *cache_dir, const char *path, AnalysisResult *r);   /* applies a grid override */
int  cache_load_raw(const char *cache_dir, const char *path, AnalysisResult *r);
void cache_save(const char *cache_dir, const char *path, const AnalysisResult *r);
int  cache_peek(const char *cache_dir, const char *path, double *bpm, double *dur, int *key, float *lufs_loud);   /* GENIUS_V1 */
/* grid editor overrides: <cache>/<hash>.grid, kept apart from the analysis
 * cache so re-analysis never overwrites a hand-made grid */
int  grid_override_load(const char *cache_dir, const char *path, double *bpm, double *first_beat);
void grid_override_save(const char *cache_dir, const char *path, double bpm, double first_beat);
void grid_override_clear(const char *cache_dir, const char *path);

/* ---- DSP pieces (engine.c) --------------------------------------------- */
typedef struct { float ic1[2], ic2[2]; float cut, cur_cut; int mode; } Svf;

#define WS_N   1024
#define WS_HS  512
#define WS_TOL 384
#define SHIFT_TAPS 16
typedef struct {
    float  tail[WS_HS * 2];       /* overlap from the previous grain */
    float  out[(WS_HS + SHIFT_TAPS) * 2]; /* previous grain tail for key shift */
    double fraction;
    int    out_avail, out_read;
    double in_pos;                /* nominal input position, frames */
    int64_t prev_start;           /* start of the previous grain */
    int    primed;
} Wsola;

/* ---- stick FX (fx.c) ---------------------------------------------------- */
enum { FX_OFF, FX_LPF, FX_HPF, FX_ECHO, FX_REVERB, FX_ROLL, FX_GATE, FX_CRUSH, FX_FLANGER, FX_NOISE, NFX };
extern const char *FX_NAMES[NFX], *FX_SHORT[NFX];
#define FL_MAX 1024
typedef struct FxSlot {
    int    type;                  /* effect the state belongs to */
    float  amt, peak, tail, send;
    int    clear_pos;             /* lazy echo-buffer clear, -1 when done */
    float  f_ic[2][2][2], f_cut, f_fade;                 /* filters */
    float *eb; int ew; float ed, elp[2];                 /* echo */
    float  ed_old, exf, e_div, e_pend, target; int e_cnt;
    float *rb; int rc_len[4], rc_pos[4], ra_len[2][2], ra_pos[2][2]; float rc_lp[4];   /* reverb */
    float *ro; int r_state, r_len, r_pos, r_cap; float r_div, r_xf, r_last[2]; double r_slot;  /* roll */
    double g_ph; float g_env;                            /* gate */
    float  c_hold[2], c_ph;                              /* crush */
    float  fl[2][FL_MAX]; int fw; double lfo;            /* flanger */
    uint32_t rng; float n_ic[2];                         /* noise */
} FxSlot;
void  fx_init(FxSlot *s, int rate);
void  fx_process(FxSlot *s, int type, float amount, float *buf, int n, double bpm, double phase0, int rate);
float fx_filter_hz(int type, float amount);
float fx_division(float amount);

/* ---- decks & mixer (engine.c) ------------------------------------------ */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } Biquad2;   /* float TDF-II biquad */

typedef struct {
    double hot[8], end[8], memory[10], out[10];
    unsigned mask;
    int count;
} CueBank;
void cues_load(const char *,const char *,CueBank *);
void cues_save(const char *,const char *,const CueBank *,int);
typedef struct Deck {
    int     id;                   /* 0 = A, 1 = B */
    Track  *track;

    double  pos;                  /* frames */
    int     playing;
    double  tempo;                /* pitch fraction, e.g. 0.025 = +2.5 % */
    double  range;                /* 0.08, 0.16, 0.50 */
    int     keylock;

    float   jog;                  /* stick, -1..1 */
    _Atomic int spin_req;         /* UI: bump to start a backspin (playing decks only) */
    int     spin_seen, spin;      /* audio thread: last request handled, spin running */
    float   spin_t, spin_v0;      /* seconds into the spin, speed it started from */
    float   filter;               /* net stick FX for display / idle checks: fx_amt[0] - fx_amt[1] */
    float   fx_amt[2];            /* stick FX amounts 0..1: [0] the UP effect, [1] the DOWN effect
                                     (independent, so one can be locked while the other is played) */
    float   volume;               /* channel fader 0..1 */

    double  cue;                  /* frames */
    int     cue_preview;          /* playing only while CUE is held */

    CueBank cues;
    int last_hot, manual_in, slip, slipping, vinyl, reverse;
    int key_shift;
    double slip_pos;
    int     loop_on;
    double  loop_start, loop_end; /* frames */
    float   loop_beats;           /* length chosen for the next loop */

    int     sync;
    int     play_wait;            /* quantized PLAY armed: starts on the lead deck's beat */
    double  pll;                  /* phase-lock rate correction */
    float   phase_err;            /* beats, for the meter */

    /* dsp state, audio thread only */
    Svf     svf;
    Wsola   ws;
    int     ws_active;
    float   vu;                   /* peak since the UI last read it */
    float   declick;              /* short fade after a jump */
    double  cur_speed;            /* source frames per output frame, 0 when still */

    FxSlot  fx[2];                /* 0 stick up, 1 stick down */

    /* 3-band EQ (isolator): knobs 0..1, 0.5 = 0 dB, 0 = kill, 1 = +6 dB */
    float   eq[3];                /* HI, MID, LOW -- written by MIDI / UI */
    int     eq_kill[3];
    float   eq_g[3];              /* smoothed band gains, audio thread */
    float   eq_s[7][2][2];        /* 7 SVF stages x [ch] x [ic1, ic2] */
    float   eq_w;                 /* 0 = untouched input, 1 = EQ path (20 ms fades) */
    int     eq_idle;              /* frames spent flat while active */

    /* HPF lock: a fixed high-pass latched on/off from the pad */
    int     hpf_lock;
    float   hpf_wet;              /* ramps 0..1 so engaging never clicks */
    float   hp_ic1[2], hp_ic2[2];

    /* gain stage (deck input, before the EQ): auto-gain + the GAIN knob */
    float   trim_db;              /* GAIN knob, dB (-12..+12) -- written by pad / MIDI */
    float   ag_cur, trim_cur;     /* audio thread: applied auto dB, smoothed knob dB */
    float   g_lin;                /* audio thread: linear gain at the end of the last block */
    const Track *ag_trk;          /* audio thread: track the auto value belongs to */
    float   ag_ui, gain_ui;       /* published: auto dB, total dB */

    /* stems: level and mute per stem -- written by pad / MIDI; the audio
     * thread glides stem_g towards vol * !mute (Settings > Stems > mute fade) */
    float   stem_vol[NSTEMS];     /* 0..1, 1 = as split */
    int     stem_mute[NSTEMS];
    float   stem_g[NSTEMS];       /* audio thread */

    /* published for the UI after every audio block (seqlock in Engine) */
    double  ui_pos, ui_speed;
    _Atomic int jumps;            /* bumped on every discontinuity */
    /* HOTCUE_V1: hot cues (frames, < 0 = empty) and a loop armed for the next downbeat */
    double  hot[4];
    int     loop_arm;             /* 1: start a loop at loop_arm_at */
    double  loop_arm_at;          /* frames, a downbeat */
    float   loop_arm_beats;
} Deck;

typedef struct Engine {
    SDL_AudioDeviceID dev;
    int     rate;
    int     block;
    int     float_out;
    Deck    deck[2];
    double peer_bpm, peer_time, peer_phase;
    int peer_playing;
    float   xfade;                /* 0 = A only, 1 = B only */
    int     quantize;
    float   master_vu;
    _Atomic int underruns;
    double  cb_load;              /* callback time / block time */
    /* offline rendering */
    int     offline;
    /* settings */
    float   hpf_hz;               /* HPF lock cutoff */
    float   master_gain;          /* linear, the manual master gain (Settings / mapping) */
    float   master_db;            /* the same in dB */
    /* deck auto-gain (Settings > Gain & loudness) */
    int     ag_on, ag_mode, ag_live, ag_trim_mode;    /* mode: AGM_*; live 0 glide, 1 wait; trim: TRIM_* */
    float   ag_target, ag_boost, ag_cut;              /* LUFS, dB, dB (cut > 0) */
    /* master auto-gain: a slow leveler on the summed decks, gated so quiet
     * passages and silence never pull it up */
    int     mg_on, mg_speed;
    float   mg_target, mg_boost, mg_cut;
    float   mg_auto;              /* audio thread: current auto dB (published) */
    float   mg_lufs;              /* audio thread: master short-term loudness before the master gain (published) */
    float   mg_g;                 /* audio thread: linear master gain at the end of the last block */
    float   lim_knee;             /* soft limiter knee, linear (0.8 = -1.9 dBFS) */
    Biquad2 mg_kw[2][2];          /* audio thread: K-weighting [ch][stage] */
    double  mg_acc; int mg_n;     /* audio thread: 100 ms mean-square accumulator */
    float   mg_ring[30]; int mg_ri, mg_rn;
    int     xcurve;               /* crossfader curve, see XCURVE_NAMES */
    float   xf_s;                 /* smoothed crossfader position (audio thread) */
    int     fx_type[2][2];        /* [deck][0 up, 1 down] */
    int     play_quant;           /* PLAY quantized while SYNC is on */
    int     stem_fade;            /* STEM_FADE_*: how fast a stem mutes / comes back */
    /* audio routing (see engine_routing_apply) */
    int     out_mode;             /* OUT_STEREO, OUT_SPLIT, OUT_QUAD, OUT_TWO */
    int     out_channels;         /* channels of the master device as opened */
    int     master_mono;
    int     pfl[2];               /* headphone cue per deck */
    float   pfl_g[2];             /* ramped PFL gains (audio thread) */
    float   cue_mix;              /* 0 cue only .. 1 master only */
    int     hp_auto;              /* 1: no deck cue on -> headphones play the master */
    int     test_tone;            /* AUDIOSET_V1: frames of TEST PHONES tone left (headphones only) */
    float   hp_mix;               /* headphones: smoothed cue/master blend (1 = master), audio thread */
    float   cue_level;
    SDL_AudioDeviceID cue_dev;
    int     cue_float;
    char    dev_name[256], cue_name[256];      /* what is actually open ("" = default) */
    /* grid editor preview: plays one track at its own speed with a click on
     * every grid beat (UI writes ed_*, the audio thread plays it) */
    Track  *ed_track;
    double  ed_pos;               /* frames */
    int     ed_playing, ed_metro;
    long    ed_last_beat;
    float   ed_ck_env, ed_ck_ph, ed_ck_inc;
    double  ed_ui_pos;
    _Atomic int ed_jumps;
    /* UI clock: deck ui_pos/ui_speed valid at ui_time (seconds) */
    _Atomic unsigned ui_seq;
    double  ui_time;
} Engine;

extern Engine g_eng;

enum { OUT_STEREO, OUT_SPLIT, OUT_QUAD, OUT_TWO, NOUTMODES };
extern const char *OUT_MODE_NAMES[NOUTMODES];
int     engine_open(int want_rate, int block, int offline);
/* (re)open the output device(s) for the routing settings; keeps the rate */
void    engine_routing_apply(const char *master_dev, const char *cue_dev);
const float *engine_cue_buffer(void);               /* cue mix of the last render */
void    engine_arrange(float *dst, const float *m, const float *c, int frames, int ch);
void    engine_close(void);
void    engine_render(float *out, int frames);      /* stereo interleaved */
void    engine_lock(void);
#define NXCURVES 5
extern const char *XCURVE_NAMES[NXCURVES];
void    xfade_gains(int curve, float x, float *a, float *b);
void    engine_unlock(void);

/* deck commands -- call from the UI thread */
void    deck_load(Deck *d, Track *t);
void    deck_play(Deck *d);
void    deck_cue_down(Deck *d);
void    deck_cue_up(Deck *d);
void    deck_sync_toggle(Deck *d);
void    deck_sync_align_remote(void); /* CDJ-style snap when WiFi master changes */
void    deck_loop_toggle(Deck *d);
void    deck_loop_scale(Deck *d, float factor);
void    deck_keylock_toggle(Deck *d);
void    deck_tempo_nudge(Deck *d, double delta);    /* user tempo change */
void    deck_tempo_reset(Deck *d);
void    deck_beat_jump(Deck *d, double beats);
void    deck_seek_seconds(Deck *d, double s);
/* HOTCUE_V1 */
void    deck_hot_press(Deck *d, int n);             /* empty: set (on the beat); set: jump, keeping the beat phase */
void    deck_hot_set(Deck *d, int n, double sec);   /* sec < 0 clears */
void    deck_hot_clear_all(Deck *d);
double  deck_hot_seconds(const Deck *d, int n);     /* -1 when empty */
void    deck_loop_bar(Deck *d, float beats);        /* loop from the next downbeat; again = exit */
void    deck_hot_tick(Deck *d);                     /* UI thread, every frame */
void    hot_file_path(const char *dir, const char *path, char *out, size_t n);
void    deck_hpf_toggle(Deck *d);
float   eq_band_gain(float knob);                   /* 0..1 knob -> linear gain */
float   autogain_db(const Track *t);                /* auto-gain for this track, dB (0 when off / unknown) */
void    deck_trim(Deck *d, float db);               /* GAIN knob, clamped to +-12 dB */
void    master_manual(float db);                    /* manual master gain, clamped to -12 .. +6 dB */
const char *track_cache_dir(void);
int     gain_override_load(const char *dir, const char *path, float *db);   /* a track's remembered manual GAIN */
void    gain_override_save(const char *dir, const char *path, float db);
/* smooth display position in frames (UI thread only) */
double  deck_display_pos(int k, double now);
double  editor_display_pos(double now);             /* frames */
int     deck_ready(const Deck *d);                  /* has a track with frames */
int     deck_has_grid(const Deck *d);
double  deck_bpm(const Deck *d);                    /* effective, 0 if unknown */
double  deck_seconds(const Deck *d);
double  deck_length(const Deck *d);
double  deck_beat_phase(const Deck *d);             /* beats since grid origin */
const char *deck_message(void);                     /* last command feedback */
/* automix.c */
extern const char *AUTOMIX_NAMES[4];
void    automix_tick(const char *cache_dir);        /* UI thread, every frame */
/* groove.c: HYPER_V1 deck event queue + GROOVE_V1 track C (clips, 808) */
int     hyper_peek(int k, double *at, double *to);   /* audio thread */
void    hyper_pop(int k);
int     hyper_fade_frames(void);
int     hyper_pending(int k);
void    hyper_clear(int k);
int     hyper_roll(int k, int div, double beats);
int     hyper_loopjump(int k, double away, double len);
int     hyper_skip(int k, double beats);           /* SKIP_V1: jump ahead at the next bar, stay there */
int     hyper_hook(int k, double hook_s, double len, int times);
int     hyper_fastjump(int k, int beats, unsigned seed);
void    hyper_auto(int on);
/* BEATKITS_V1: a one-shot for a BEAT track (kits.c owns it, never freed); NULL = the synth voice */
typedef struct { float *x; int n; float rate; } GrooveSmp;
void    groove_sample_set(int t, GrooveSmp *s);
void    kits_reapply(void);
void    kits_init(const char *base, const char *data);
int     kits_slot_of(const char *fname);
int     kits_count(void);
int     kits_genres(void);
const char *kits_genre_name(int g);
int     kits_in_genre(int g);
int     kits_at(int g, int i);
const char *kits_name(int k);
const char *kits_genre_of(int k);
int     kits_sounds(int k);
int     kits_slot(int s);
const char *kits_slot_label(int s);
int     kits_current(void);
int     kits_load(int k);
void    kits_step(int s, int d);
int     kits_load_name(const char *id);
/* BEATSND_V1: one sound per track, like a sampler slot */
int     kits_total(void);                 /* kits + imported sounds: 0 .. n - 1 are the k of the calls below */
int     kits_mine(int k);                 /* 1 = a sound the user imported */
int     kits_has(int k, int s);
const char *kits_label(int k, int s);
int     kits_set(int s, int k);
int     kits_try(int s, const char *path);
void    kits_try_end(void);
int     kits_import(void);
void    groove_init(int rate);
void    groove_render(float *o, int n, const double *ph, const float *gain);
/* GROOVE_V2: groups 0 = deck L, 1 = deck R (tracks A-D), 2 = 808 (A-H) */
void    groove_block_begin(int n, const double *ph, const float *gain);
void    groove_group_render(int g, float *o, int n);
int     groove_formula_g(int g, const char *f);
void    groove_formula_text_g(int g, int queued, char *b, int n);
void    groove_stop_g(int g);
void    groove_launch_g(int g, int t, int c);
int     groove_playing_g(int g, int t);
int     groove_queued_g(int g, int t);
int     groove_ntracks(int g);
double  groove_beat(void);
float   groove_vu(int g);
int     groove_auto_on(int g);
void    groove_auto_g(int g, int on);
int     groove_kind(int g, int t);
const char *groove_kind_name(int g, int t);
int     groove_step(int g, int t, int c, int row, int step);
void    groove_step_toggle(int g, int t, int c, int row, int step);
int     groove_clip_used(int g, int t, int c);
float   groove_param_get(const char *id);
int     groove_formula(const char *f);
const char *groove_formula_text(void);
void    groove_stop(void);
void    groove_launch(int t, int c);
int     groove_playing(int t);
int     groove_bar(void);
int     groove_param_set(const char *id, float v);
void    groove_auto(int on, unsigned seed);
void    groove_tick(void);
void    groove_variation(int g);                    /* TABS_V1: one AI change now */
int     hyper_auto_on(void);
void    groove_step_set(int g, int t, int c, int row, int step, int vel);
void    groove_clip_clear(int g, int t, int c);
int     groove_cur_step(void);
/* SAMPLER_V1 (sampler.c) */
void  sampler_init(int rate);
void  sampler_render(float *o, int n);
void  sampler_play(int k, int part);
void  sampler_stop(void);
int   sampler_playing(void);
int   sampler_deck(void);
float sampler_vu(void);
int   sampler_parts(int k, int *by_cues);
const char *sampler_part_name(int k, int i, char *b, int n);
float sampler_macro_get(int i);
void  sampler_macro_set(int i, float v);
void  sampler_toggle_rev(void);
void  sampler_cycle_type(void);
void  sampler_values(float *v);
void    groove_audition(int g, int t, int r);
/* tracks A-D of decks 3 / 4 (g 0 / 1): SYNTH_V1 / RACK_V1 sounds. Their values are "L.C.cutoff" ... in groove_param_* */
int     groove_snd_presets(void);
const char *groove_snd_name(int t, int i);
void    groove_snd_load(int g, int t, int i);
int     groove_snd_preset(int g, int t, int *edited);
float   groove_osc_draw(int kind, float ph);
float   groove_lfo_draw(int shape, float turn);
double  groove_lfo_turn(int g, int t);
/* SCALE_V1: notes by scale degree, 0 = the lowest; key 0..11 = C..B, one key and scale per deck */
int     groove_melodic(int g, int t);
int     groove_key(int g);
void    groove_key_set(int g, int key);
int     groove_scale(int g);
void    groove_scale_set(int g, int s);
int     groove_scales(void);
const char *groove_scale_name(int s);
const char *groove_key_name(int k);
int     groove_octave_degrees(int g);
int     groove_degrees(int g);
int     groove_degree_semi(int g, int d);
const char *groove_degree_name(int g, int t, int d, char *b, int n);
int     groove_note(int g, int t, int c, int d, int step);
void    groove_note_toggle(int g, int t, int c, int d, int step);
void    groove_note_range(int g, int t, int c, int *lo, int *hi);
/* LONGCLIP_V1 */
int     groove_bars(int g, int t, int c);
void    groove_bars_set(int g, int t, int c, int bars);
int     groove_clip_pos(int g, int t);              /* the step the playing clip is on, 0 .. 16 * bars - 1; -1 stopped */
int     groove_mini(int g, int t, int c, int lane, int col);
void    groove_inst_init(const char *data);
const char *groove_row_name(int g, int t, int r, char *b, int n);
void    groove_remix_g(int g);                      /* REMIX_V1 */
int     mono_load_path(int k, const char *path);   /* TABS_V1 (main.c): load a file on deck k, toast on refusal */
void    mono_browse(const char *dir);
void    mono_set_add(const char *path, const char *title);
int     mono_search_press(int b);                   /* TABS_V1 (ui.c): gamepad on the SEARCH tab, 1 = used */
int     mono_search_typing(void);
void    mono_search_text(const char *t);
void    mono_search_key(int sym);                           /* control thread, every frame */
int     automix_multiplayer(void);                  /* AUTOMIX is off here */
const char *automix_state(void);
/* ---- SETS (sets.c) ------------------------------------------------------ */
#define SET_MAX    64
#define SET_TRACKS 1000
#define SET_NAME   40
void        sets_init(const char *data_dir);
int         sets_count(void);
const char *sets_name(int i);
int         sets_tracks(int i);
const char *sets_path(int i, int j);
const char *sets_title(int i, int j);
int         sets_active(void);
void        sets_set_active(int i);
int         sets_find(const char *name);
int         sets_create(const char *name);           /* index, or -1 */
int         sets_rename(int i, const char *name);
int         sets_delete(int i);
int         sets_add(int i, const char *path, const char *title);
int         sets_remove(int i, int j);
int         sets_move(int i, int j, int dir);         /* new index of the track */
int         sets_next(const char *after, const char *not2, char *out, size_t n);
void    automix_toggle(void);                       /* mixer button, START+SELECT, F5, MIDI note 96: AUTOMIX on / off */
int     automix_on(void);                           /* the AUTOMIX mode is on (VS COMPUTER is not) */
const char *automix_pick_why(void);                /* GENIUS_V1: why the last GENIUS pick ("" none) */

/* ---- library (library.c) ----------------------------------------------- */
typedef struct {
    char   path[1024];
    char   rel[512];              /* path under the music dir */
    char   title[256], artist[256], key[16];
    int    key_det;               /* detected key, -1 none */
    double bpm, duration;
    int    state;                 /* 0 pending, 2 being analysed, 1 analysed, -1 failed */
    int    user_grid;             /* grid edited by hand */
    int    kind;                  /* LIB_TRACK, LIB_DIR (a sub-folder), LIB_UP (the parent folder) */
    int    stems;                 /* stems found next to it */
} LibEntry;
enum { LIB_TRACK, LIB_DIR, LIB_UP };

typedef struct {
    char      root[1024];         /* the folder on screen ("" = the drive list on Windows) */
    char      cache[1024];
    LibEntry *e;
    int       n, ntracks, ndirs;
    SDL_mutex *mu;
    SDL_Thread *worker;
    _Atomic int stop;
    _Atomic int pause;            /* set while a deck is loading */
    _Atomic int done;
    int       rate;
} Library;

extern Library g_lib;
typedef struct { char title[96], artist[96], rel[256]; int kind; } RemoteLibEntry;
extern Deck remote_decks[3];
extern unsigned remote_revision[3];
extern unsigned library_revision;
double remote_seconds(int side);
int link_remote_total(void);
int  link_remote_library_count(void);
const RemoteLibEntry *link_remote_library_entry(int i);
void link_remote_library_request(int i, int deck);
int  link_remote_library_request_deck(void);
int  link_remote_library_take_request(void);
void link_remote_command(int command, float argument);
enum { LINK_CMD_PLAY=1, LINK_CMD_CUE_DOWN, LINK_CMD_CUE_UP, LINK_CMD_JUMP,
       LINK_CMD_SYNC, LINK_CMD_RESET, LINK_CMD_PFL, LINK_CMD_MT, LINK_CMD_HPF, LINK_CMD_HOT,
       LINK_CMD_SCALE, LINK_CMD_TEMPO, LINK_CMD_QUANTIZE, LINK_CMD_LOOP,
       LINK_CMD_GRID_OPEN, LINK_CMD_GRID_BUTTON, LINK_CMD_GRID_CLOSE,
       LINK_CMD_GRID_SEEK, LINK_CMD_GRID_HOT_SET, LINK_CMD_GRID_HOT_DELETE };
void remote_grid_open(int row);
void remote_grid_button(int encoded);
float mapping_jog(int k);
void link_sticks(int k, float *jog, float fx[2]);
void imported_grid_save(const char *,const char *,double,double);
int rekordbox_open(const char *,LibEntry *(*)(const char *,const char *,int));
void library_open(const char *root, const char *cache, int rate);
void library_close(void);
void library_reopen(const char *root);   /* browse another folder */
void playlist_init(const char *data_dir);
int  playlist_add(const char *path, const char *title);
int  playlist_export_json(void);
int  playlist_export_rekordbox(void);
void library_parent(const char *dir, char *out, size_t n);   /* "" at the top */
void library_note(const char *path, const AnalysisResult *r);
void library_set_grid(const char *path, double bpm, int user_grid);
enum { SORT_NAME, SORT_TITLE, SORT_ARTIST, SORT_BPM, SORT_BPM_DESC, SORT_KEY, SORT_LENGTH, SORT_UNPLAYED, NSORT };
extern const char *SORT_NAMES[NSORT];
void library_sort(int mode);                 /* re-sort the folder on screen (folders stay first) */
void library_data_dir(const char *data);     /* loads per-folder ranges and this set's played tracks */
int  folder_range(const char *dir, char *from, size_t n);   /* BPM range index for a folder; from = folder it comes from */
void folder_range_set(const char *dir, int k);
int  library_played(const char *path);       /* 0, or its place in this set's play order (1 = first) */
int  library_played_count(void);
void library_mark_played(const char *path);
void library_clear_played(void);

/* ---- grid editor (editor.c) -------------------------------------------- */
typedef struct {
    int    open;
    Track *t;
    double orig_bpm, orig_fb;
    int    orig_user, have_orig;
    double anchor;                /* seconds: BPM changes pivot on this beat, <0 none */
    float  zoom;                  /* seconds across the main waveform */
    int    user_grid;             /* current grid is a hand edit */
    int    dirty;                 /* not yet written to disk */
    double dirty_at;
    int    parked;                /* moved to the cue once analysis arrived */
    CueBank cues;
    int    cues_dirty;
    Uint32 hot_clear_until;          /* confirmation window for CLEAR ALL */
} Editor;
extern Editor g_ed;
void   editor_open(const char *path, const char *cache_dir);
void   editor_close(void);
void   editor_poll(void);         /* every frame */
double editor_pos(void);          /* seconds, as displayed */
void   editor_seek(double seconds);
void   editor_seek_beats(int beats);
void   editor_toggle_play(void);
void   editor_shift_ms(double ms);
void   editor_bpm_set(double bpm);
void   editor_set_downbeat(void);
void   editor_snap_to_hit(void);
void   editor_beat_here(void);
void   editor_round_bpm(void);
void   editor_revert(void);
void   editor_auto(void);
void   editor_hotcue(int slot);
void   editor_hotcue_delete(int slot);
void   editor_hotcue_clear_all(void);
int    editor_bar_beat(double s, int *bar, int *beat); /* 0 before the grid */

/* ---- pad buttons (named by the label printed on the R36 Ultra) ---------- */
enum { B_A, B_B, B_X, B_Y, B_L1, B_R1, B_L2, B_R2, B_SELECT, B_START, B_L3, B_R3,
       B_UP, B_DOWN, B_LEFT, B_RIGHT, B_COUNT };
extern const char *BNAME[B_COUNT];

/* ---- button & MIDI mapping (mapping.c) ---------------------------------- */
enum {
    ACT_NONE,
    ACT_A_CUE, ACT_A_PLAY, ACT_A_SYNC, ACT_A_LOOP, ACT_A_LOOP_X2, ACT_A_LOOP_HALF,
    ACT_A_KEYLOCK, ACT_A_HPF, ACT_A_TEMPO0, ACT_A_JUMP_FWD, ACT_A_JUMP_BACK, ACT_A_PFL,
    ACT_A_KILL_HI, ACT_A_KILL_MID, ACT_A_KILL_LOW, ACT_A_EQ_RESET,
    ACT_A_GAIN_UP, ACT_A_GAIN_DOWN, ACT_A_GAIN_RESET,
    ACT_B_CUE, ACT_B_PLAY, ACT_B_SYNC, ACT_B_LOOP, ACT_B_LOOP_X2, ACT_B_LOOP_HALF,
    ACT_B_KEYLOCK, ACT_B_HPF, ACT_B_TEMPO0, ACT_B_JUMP_FWD, ACT_B_JUMP_BACK, ACT_B_PFL,
    ACT_B_KILL_HI, ACT_B_KILL_MID, ACT_B_KILL_LOW, ACT_B_EQ_RESET,
    ACT_B_GAIN_UP, ACT_B_GAIN_DOWN, ACT_B_GAIN_RESET,
    ACT_XF_LEFT, ACT_XF_RIGHT, ACT_XF_A, ACT_XF_B, ACT_XF_CENTRE,
    ACT_ZOOM_IN, ACT_ZOOM_OUT, ACT_QUANTIZE, ACT_BROWSER,
    ACT_MASTER_UP, ACT_MASTER_DOWN, ACT_MASTER_RESET,
    /* continuous: MIDI faders / knobs only */
    ACT_XFADER, ACT_A_VOL, ACT_B_VOL, ACT_A_FX, ACT_B_FX, ACT_A_TEMPO, ACT_B_TEMPO, ACT_CUE_MIX, ACT_CUE_VOL,
    ACT_A_EQ_HI, ACT_A_EQ_MID, ACT_A_EQ_LOW, ACT_B_EQ_HI, ACT_B_EQ_MID, ACT_B_EQ_LOW,
    ACT_A_GAIN, ACT_B_GAIN, ACT_MASTER_GAIN,
    /* stems (added in 1.2; buttons, then MIDI faders) */
    ACT_A_STEM_VOC, ACT_A_STEM_DRM, ACT_A_STEM_BAS, ACT_A_STEM_INS, ACT_A_STEMS_ALL,
    ACT_B_STEM_VOC, ACT_B_STEM_DRM, ACT_B_STEM_BAS, ACT_B_STEM_INS, ACT_B_STEMS_ALL,
    ACT_A_STEM_VOC_VOL, ACT_A_STEM_DRM_VOL, ACT_A_STEM_BAS_VOL, ACT_A_STEM_INS_VOL,
    ACT_B_STEM_VOC_VOL, ACT_B_STEM_DRM_VOL, ACT_B_STEM_BAS_VOL, ACT_B_STEM_INS_VOL,
    /* HOTCUE_V1 */
    ACT_A_HOT1, ACT_A_HOT2, ACT_A_HOT3, ACT_A_HOT4, ACT_B_HOT1, ACT_B_HOT2, ACT_B_HOT3, ACT_B_HOT4,
    ACT_A_HOT_CLEAR, ACT_B_HOT_CLEAR, ACT_A_LOOP_BAR, ACT_B_LOOP_BAR,
    ACT_JUMP_SMALL, ACT_JUMP_BIG, ACT_RELOOP, ACT_MIXER, ACT_BANK,
    ACT_HOT1, ACT_HOT2, ACT_HOT3, ACT_HOT4, ACT_HOT5, ACT_HOT6, ACT_HOT7, ACT_HOT8, ACT_PITCH_DOWN, ACT_PITCH_UP,
    ACT_SYNC_MASTER,
    ACT_SLIP, ACT_VINYL, ACT_ROLL, ACT_REVERSE, ACT_LOOP_IN, ACT_LOOP_OUT, ACT_MEM_SAVE, ACT_MEM_PREV, ACT_MEM_NEXT, ACT_MEM_DELETE, ACT_HOT_CLEAR,
    ACT_SHIFT_DOWN, ACT_SHIFT_UP, ACT_SHIFT_RESET, ACT_REV_TOGGLE, ACT_SLIP_REV,
    ACT_A_JOG, ACT_B_JOG, ACT_A_JOG64, ACT_B_JOG64,
    ACT_AUTOMIX,                                          /* automix.c: AUTOMIX on / off */
    ACT_SETS,                                             /* SETS_V1: open the SETS screen */
    /* MONOPAD_V1: hold = the edit keeps running, release = the song goes on clean */
    ACT_A_HJUMP, ACT_A_HROLL, ACT_A_HHOOK, ACT_A_HFAST, ACT_B_HJUMP, ACT_B_HROLL, ACT_B_HHOOK, ACT_B_HFAST,
    ACT_IMG_PREV, ACT_IMG_NEXT, ACT_IMG_AUTO, ACT_LAYER_PREV, ACT_LAYER_NEXT, ACT_LAYER_EYE, ACT_LAYER_WET_UP, ACT_LAYER_WET_DOWN,
    NACT
};
typedef struct { uint8_t type, ch, num; } MidiBind;      /* type 0 none, 1 note, 2 CC */
/* three pad layers: plain, SELECT held, START held */
enum { LAYER_PLAIN, LAYER_SELECT, LAYER_START, NLAYERS };
extern const char *LAYER_PREFIX[NLAYERS];                 /* "", "SELECT + ", "START + " */
extern int      g_pad_map[NLAYERS][B_COUNT];
int         mapping_layer_used(int layer);                /* any button on that layer */
extern MidiBind g_midi_map[NACT];
extern float    g_midi_fx[2];                             /* MIDI FX knobs, -1..1 */
const char *action_name(int act);
const char *action_key(int act);
/* MONOPAD_V1: per-tab button maps (6 tabs x 3 layers) + 4 SELECT macro pages, data/monolith_pad.conf */
#define MP_TABS 6
#define MP_PAGES 4
int   monopad_action(int tab, int layer, int btn);
int   monopad_macro_action(int page, int btn);
void  monopad_set(int tab, int layer, int btn, int act);   /* tab -1 = macro page 'layer' */
int   monopad_default(int tab, int layer, int btn);
int   monopad_differs(int tab, int layer, int btn);        /* not the same as DJ */
void  monopad_tab_defaults(int tab);
void  monopad_copy_to_all(int tab);
void  monopad_load(const char *data_dir);
void  monopad_save(void);
void  monopad_press(int btn, int act);                     /* run act for this button (held until release) */
void  monopad_tick(float lx, float ly);                    /* every frame: held edits + left stick */
int   monopad_hyper_held(int k);                           /* the edit held on deck k (ACT_A_H*), 0 none */
/* MONOPAD_V1 screens (monolith_macros.inc / monolith_controls.inc) */
int   mono_macros_open(void); void mono_macros_toggle(void); int mono_macros_page(void);
int   mono_controls_open(void); void mono_controls_button(int b); void mono_quit(void);
void  mono_gamepad_finger(void); int mono_pad_here(void); void  mono_gamepad_toggle(void); int mono_gamepad_on(void); int mono_gamepad_press(int b); void mono_gamepad_release(int b); int mono_gamepad_editing(void); int mono_gamepad_stick(const float *st);
void  monopad_hyper_info(int k, char *size, int sn, char *to, int tn, float *s01, float *t01);
int         action_deck(int act);                         /* 0 A, 1 B, -1 neither */
int         action_continuous(int act);
void        mapping_defaults(void);
void        mapping_load(const char *data_dir);
void        mapping_save(void);
void        mapping_pad_press(int btn, int layer);        /* deck screen */
void        mapping_pad_release(int btn);
int         mapping_held_action(int btn);                 /* action a held button triggered */
void        mapping_mode_press(int btn, int mode);        /* SELMODE_V1: plain layer in LOOP / HOT CUES / EFFECTS */
int         mapping_mode_action(int btn, int mode);       /* 0: the button keeps its plain action */
const char *mapping_mode_name(int mode);
int         mapping_action_held(int act);                 /* any mapped pad or MIDI source is held */
int         mapping_pad_of(int act, int *layer, int *btn);/* first pad binding, 0 if none */
int         mapping_hotcue_slot(int layer, int btn);
int         mapping_assign_pad(int act, int layer, int btn, char *msg, size_t n);
void        mapping_clear(int act, char *msg, size_t n);
int         mapping_midi_poll(void);                      /* every frame; bytes handled */
const char *mapping_midi_device(void);
void        mapping_midi_learn(int act);                  /* -1 stops */
int         mapping_midi_learning(void);
void        midi_bind_text(const MidiBind *m, char *b, size_t n);
void        mapping_midi_inject(const uint8_t *b, int n);     /* tests */

/* ---- UI (ui.c) --------------------------------------------------------- */
typedef struct {
    int   browser;                /* browser overlay open */
    int   sel;                    /* selected library row */
    int   scroll;
    int   select_held;
    int   start_held;             /* the START layer is in use (START down and another button pressed) */
    float touch_filter[2];        /* DJTAB_V1: FILTER on the touch console, -1..1 */
    int   kb_hints;               /* hint bar shows keyboard keys (last input was the keyboard) */
    int   reanalyse;              /* the BPM range changed: re-analyse when Settings closes */
    int   fx_lock[2][2];          /* [deck][0 up, 1 down] stick FX locked (stick + SELECT) */
    float fx_lock_val[2][2];      /* the locked amounts, 0..1 */
    float zoom;                   /* seconds visible in the deck waveforms */
    char  toast[160];
    Uint32 toast_until;
    Uint32 quit_ask;              /* QUITASK_V1: SELECT+START asked to quit at this tick (0 = no card) */
    float fps;
    int   show_pad_debug;
    char  pad_debug[96];
    float vu[2], vu_peak[2];
    int   settings;               /* settings page open (from the browser) */
    int   set_sel;
    int   set_scroll;             /* first visible settings row */
    int   mixer_open, hot_open, bank, mix_sel;
    int   sub;                    /* settings submenu: 0 none, 1 mapping, 2 audio */
    int   sub_sel, sub_scroll;
    int   map_wait;               /* waiting for a pad button to assign */
    Uint32 map_wait_until;
    int   map_confirm;
    uint8_t pad_held[20];           /* physical pad state for pressed-button feedback */
    Uint32 splash_until;             /* shared three-second startup splash */
    /* SETS_V1: the SETS screen (named sets; AUTOMIX mixes the active one) */
    int   sets_open, sets_sel, sets_tsel, sets_col, sets_scroll, sets_tscroll;
    int   sets_ren;                  /* renaming the selected set */
    int   sets_preset;               /* rename: which preset name */
    char  sets_rbuf[48];
    int   sets_kr, sets_kc;          /* SETS_V2 rename keyboard: the key under the cursor */
    Uint32 sets_confirm_until;       /* SELECT+B pressed once: press again to delete */
    /* SELMODE_V1: SELECT taps cycle NORMAL -> LOOP -> HOT CUES -> EFFECTS */
    int   sel_mode;                  /* 0 normal, 1 loop, 2 hot cues, 3 effects */
    int   sel_used;                  /* SELECT was used as a modifier this press */
    Uint32 sel_down_at;
} UiState;

/* ---- settings (main.c) -------------------------------------------------- */
typedef struct {
    int skin;                     /* 0 REGULAR, 1 DESKTOP 95, 2 FRUTIGER AERO (palette and wave: at the end) */
    int fps;                      /* 30 / 60 */
    int hpf_hz;
    int headroom_db;              /* manual master gain, dB (-12 .. +6) -- named for the 1.0 setting it replaces */
    int keylock_default;
    int range_pct;                /* 8, 16, 50 */
    int quantize;
    int show_stats;
    int zoom_default;             /* seconds */
    int xcurve;
    int fx[2][2];                 /* [deck][0 stick up, 1 stick down] */
    int play_quant;               /* 0 off, 1 quantized while SYNC is on */
    int out_mode, master_mono, cue_mix, cue_level;      /* percent for mix / level */
    int hp_auto;                  /* headphones play the master while no deck cue is on */
    int bpm_range;                /* tempo analysis range: 0 AUTO, k = (50 + 10k) .. 2x that BPM */
    char out_dev[256], cue_dev[256];                    /* "" = system default */
    int ag_on;                    /* deck auto-gain */
    int ag_target;                /* LUFS, -23 .. -8 */
    int ag_mode;                  /* AGM_* */
    int ag_boost;                 /* dB, 0 .. 6 */
    int ag_cut;                   /* dB, 3 .. 24 */
    int ag_live;                  /* 0 glide while playing, 1 wait until the deck stops */
    int ag_trim_mode;             /* TRIM_*: the manual deck GAIN */
    int mg_on, mg_target, mg_boost, mg_cut, mg_speed;   /* master auto-gain: LUFS, dB, dB, 0 slow 1 medium 2 fast */
    int lim_knee_db;              /* soft limiter knee, dBFS: -1, -2, -3, -6 */
    int sort;                     /* browser sort, SORT_* */
    int key_src;                  /* key shown: 0 tag first, else detected; 1 detected only */
    /* stems */
    int stems_on;                 /* load stems when a track has them */
    int stem_fade;                /* STEM_FADE_* */
    int stem_keep;                /* 0 every stem back on for a new track, 1 mutes stay on the deck */
    /* layout: only what is drawn -- every function keeps working */
    int lay_stem_faders;          /* stem faders in place of the EQ on a stem deck */
    int lay_eq;                   /* HI / MID / LOW bars */
    int lay_hints;                /* the two hint lines (cheat sheet) at the bottom of the deck screen */
    int lay_lanes;                /* a stem deck's waveform split into stem lanes */
    /* look: skin (above), its colour palette, the waveform colour set */
    int palette;                  /* index in the skin's list (ui_palette_name) */
    int wave;                     /* 0 match the palette, else a set (ui_wave_name) */
    int backdrop;                 /* FRUTIGER AERO background: BACKDROP_* */
    int single, hide_mixer;
    float jump_beats;
    int role, session, sharing, wireless, dj_player; /* wireless retained for legacy config; always 0 */
    int wifi_topology; /* 0 two-player, 1 host, 2 Deck A client, 3 Deck B client */
    int dvs_format, dvs_abs, dvs_deck;
    int midi_clock_out;     /* MIDI Clock output: 0 off, 1 on */
    int dual, placement;  /* 0 off, 1 twin, 2 library. Placement bitmask of hidden mixers */
    int quant_div;
    /* dual-screen presentation. */
    int dual_view;         /* reserved for the detailed dual-display submenu */
    int automix;           /* automix.c: 0 off, 1 automix, 2 VS computer on deck A, 3 on deck B (not saved: starts off) */
    int automix_pick;      /* GENIUS_V1: AUTOMIX picks the next track 0 in order (set / folder), 1 GENIUS (tempo, key, energy) */
} Settings;
int settings_row_height(int n);
#define DVS_ROWS 6
void dvs_stop(void);
void dvs_quit(void);
int dvs_render(Deck *,int,double *);
const char *dvs_name(int);
void dvs_value(int,char *,size_t);
void dvs_change(int,int);
#define LINK_ROWS 9
#define GUIDE_BINS 800
typedef struct {
    unsigned char wave[GUIDE_BINS];
    char title[96], artist[96], key[16];
    CoverArt cover;
    double when, bpm, phase;
    int playing, valid, detected_key, key_shift;
} BeatGuide;
extern BeatGuide peer_guide;
void guide_select(const char *path, const char *name);
void guide_clear(void);
int link_master(void);
int link_external(void);
void link_toggle_master(void);
int link_decode_beat(const unsigned char *,int,int,double *);
void link_audio(float *pcm,int frames);
int mixer_count(void);
int mixer_allowed(int i);
float mixer_value(int i);
void mixer_set(int i,float v);
int link_active(void);
int link_connected(void);
void link_stop(void);
void link_tick(double now);
const char *link_name(int i);
void link_value(int i,char *s,size_t n);
void link_change(int i,int dir);

/* ---- MIDI Clock sync (mapping.c) ---------------------------------------- */
double  midi_clock_bpm(void);       /* 0 when no clock running */
int     midi_clock_running(void);   /* clock pulses arriving */
void    midi_clock_reset(void);
void    midi_clock_send_tick(double now);  /* generate outgoing clock */
void    midi_clock_send_open(void);
void    midi_clock_send_close(void);

extern int map_single;
void mapping_action(int a, int down);
void ui_screen(int screen);
void ui_drop_second(void);
void player_click(int x, int y, int down);
void deck_perform(Deck *,int,int);
void deck_hot(Deck *d, int slot);
void deck_reloop(Deck *d);
extern Settings g_set;
/* Layout mode 3 is double-deck on the host and single-deck on its assigned
 * handheld clients. */
static inline void configure_host_layout(void) {
    if (g_set.single!=3) return;
    g_set.sharing=3;
    g_set.dj_player=0;
    /* The desktop host is authoritative even if an older settings file
     * contains a handheld topology value. Handhelds keep their explicit A/B
     * role and infer it only when no topology has been saved. */
    if (g_desktop) g_set.wifi_topology=1;
    else if (g_set.wifi_topology<2) g_set.wifi_topology=2+g_set.role;
}
static inline int library_host(void) {
    return g_set.sharing==3 && ((g_set.single==3 && g_desktop) ||
                                g_set.wifi_topology==1);
}
static inline int remote_library_client(void) {
    return g_set.sharing==3 && !library_host() &&
           (g_set.wifi_topology>=2 || (!g_desktop && g_set.role));
}
static inline int layout_single_deck(void) {
    return g_set.single==1 || g_set.single==2 ||
           (g_set.single==3 && g_set.wifi_topology!=1);
}
static inline int layout_single_multiplayer(void) {
    return g_set.single==2 || (g_set.single==3 && g_set.wifi_topology!=1);
}
static inline int assigned_deck_b(void) {
    return layout_single_multiplayer() && (g_set.sharing==3 && g_set.wifi_topology ?
        g_set.wifi_topology==3 : g_set.role);
}
enum { STEM_FADE_SHORT, STEM_FADE_QUARTER, STEM_FADE_HALF, STEM_FADE_BEAT, STEM_FADE_2BEATS, NSTEMFADE };
extern const char *STEM_FADE_NAMES[NSTEMFADE];
enum { AGM_WHOLE, AGM_TOP50, AGM_TOP30, AGM_TOP20, AGM_TOP10, NAGM };
enum { TRIM_PER_TRACK, TRIM_RESET, TRIM_STAYS, NTRIM };
/* Settings rows, in the order the list shows them (settings.c draws and
 * changes them by these names). To add a setting:
 *   1. put its SET_ name here where it should appear in the list,
 *   2. settings.c: its label in NAMES[], its value text in settings_value(),
 *      what LEFT / RIGHT do in settings_change(), a load / save key, and a
 *      default at the end of g_set (and a field at the end of Settings),
 *   3. anything the engine or UI must pick up goes in apply().
 * Rows that open a page of their own (Gain, Stems, Layout ...) set g_ui.sub
 * in settings_change() and get a draw_*_page() in ui.c. */
enum {
    /* Pages are intentionally first in the settings screen; Sync is the
     * primary submenu users need when bringing two players together. */
    SET_LINK, SET_LAYOUT, SET_MAPPING, SET_AUDIO, SET_GAIN, SET_STEMS, SET_DVS, SET_CREDITS,
    SET_SKIN, SET_PALETTE, SET_WAVE, SET_BACKDROP,          /* look */
    SET_FPS, SET_HPF, SET_MASTER_GAIN, SET_KEYLOCK, SET_RANGE, SET_QUANTIZE, SET_QUANT_DIV, SET_STATS, SET_ZOOM, SET_XCURVE,
    SET_FX_AU, SET_FX_AD, SET_FX_BU, SET_FX_BD,              /* stick FX: deck A / B, stick up / down -- keep these four together */
    SET_PLAY_QUANT,
    SET_PLAYED, SET_KEYSRC,
    SET_BPM_RANGE,                     /* the folder on screen (folder_range) */
    SET_AUTOMIX,                       /* automix.c: OFF, AUTOMIX, VS COMPUTER A / B (not saved) */
    SET_AUTOMIX_PICK,                  /* GENIUS_V1: IN ORDER / GENIUS */
    NSETTINGS
};
/* stems and layout submenu rows (settings.c) */
#define NSTEMROWS 3
#define NLAYOUTROWS 12
const char *stem_row_name(int i);
void        stem_row_value(int i, char *buf, size_t n);
void        stem_row_change(int i, int dir);
const char *layout_row_name(int i);
void        layout_row_value(int i, char *buf, size_t n);
void        layout_row_change(int i, int dir);
int         deck_stem_mode(int k);     /* the deck plays stems (deck has them and they loaded) */
const char *settings_name(int i);
int         settings_visible_count(void);
int         settings_row_at(int row);
void        settings_value(int i, char *buf, size_t n);
void        settings_change(int i, int dir);
void        settings_save(void);
void        settings_load(const char *data_dir);
int         ui_settings_row_at(int y);
void        ui_settings_hover(int y);
/* gain & loudness submenu rows (settings.c) */
#define NGAINROWS 14
const char *gain_row_name(int i);
void        gain_row_value(int i, char *buf, size_t n);
void        gain_row_change(int i, int dir);
void        gain_apply(void);
/* audio routing submenu rows (settings.c) */
#define NAUDIO 9
const char *audio_row_name(int i);
void        audio_row_value(int i, char *buf, size_t n);
void        audio_row_change(int i, int dir);
void        audio_apply_routing(void);

extern UiState g_ui;

/* ---- Soulseek panel (decks4all-1080, SOULSEEK_PANEL_1080) -------------------
 * Local tracks and Soulseek results in one list. The app writes files in the
 * data folder and tools/sk_bridge.py talks to slskd (see main.c). */
#define SK_MAX 300
/* SK_LAUNCHER_V2: launcher layout, sized from the screen height so it scales down */
#define SK_U(px)  ((int)((px) * (SCREEN_H >= 1000 ? 1.0 : SCREEN_H >= 700 ? 0.72 : 0.48)))
#define SK_HDR    SK_U(84)       /* top bar with the search pill */
#define SK_CHIPY  SK_U(150)      /* filter chips */
#define SK_CHIPH  SK_U(44)
#define SK_CHIPW  SK_U(250)
#define SK_TOP    SK_U(214)      /* first result row */
#define SK_ROW    SK_U(80)       /* result row height */
#define SK_BAR    SK_U(104)      /* now-playing bar at the bottom */
#define SK_BTN    SK_U(48)       /* A / B buttons */
enum { SK_CLOUD, SK_QUEUED, SK_GETTING, SK_LOCAL, SK_FAILED };
typedef struct {
    char kind;                    /* 'L' on this machine, 'C' on Soulseek */
    int  state, pct, kbps;
    long long size;
    char user[64], file[512], local[1024], name[256], folder[256];
} SkItem;
typedef struct {
    int  open, n, sel, scroll, seq, sent_seq, typed;
    int  filter, nl, nc, force, got, kb, kr, kc;   /* kb: on-screen keyboard open, kr / kc its key */ /* filter 0 all, 1 on this device, 2 on Soulseek; counts */
    char q[128], status[160];
    /* SK_LOGIN_V1 the Soulseek account screen: lf = focus (0 user, 1 password,
     * 2 Connect, 3 Log out, 4 Close). The password lives here only while it is
     * typed: Connect hands it to the credential store and wipes it. */
    int  login, lf, lseq;
    char luser[64], lpass[128];
    char astate[16], auser[64], amsg[160];        /* from DATA/sk_account.txt (the bridge) */
    SkItem e[SK_MAX];
} SkState;
#define SK_LCARD_W  SK_U(760)
#define SK_LCARD_H  SK_U(350)
#define SK_LX0      ((SCREEN_W - SK_LCARD_W) / 2)
#define SK_LY0      (SK_HDR + SK_U(16))
#define SK_LFY(i)   (SK_LY0 + SK_U(112) + (i) * SK_U(72))   /* user / password fields */
#define SK_LFH      SK_U(56)
#define SK_LBY      (SK_LY0 + SK_U(268))                     /* button row */
#define SK_LBH      SK_U(52)
#define SK_LBW      SK_U(210)
#define SK_LBX(i)   (SK_LX0 + SK_U(32) + (i) * (SK_LBW + SK_U(20)))
#define SK_ACCT_W   SK_U(330)                                /* account button, top right */
#define SK_CRED_TARGET "decks4all-sk/soulseek"
extern SkState g_sk;
/* SK_OSK_V4 on-screen keyboard: 4 rows of 10 keys, then SPACE (cols 0-3), DELETE (4-6), SEARCH (7-9) */
#define SK_KCOLS 10
#define SK_KROWS 5
#define SK_KW  (SK_U(150) < (SCREEN_W * 94 / 100 - 2 * SK_KPAD - 9 * SK_KG) / 10 ? SK_U(150) : (SCREEN_W * 94 / 100 - 2 * SK_KPAD - 9 * SK_KG) / 10)
#define SK_KH  SK_U(72)
#define SK_KG  SK_U(10)
#define SK_KPAD SK_U(22)
#define SK_KTOP SK_U(50)                 /* room for the help line */
#define SK_KPW (SK_KCOLS * SK_KW + (SK_KCOLS - 1) * SK_KG + 2 * SK_KPAD)
#define SK_KPH (SK_KROWS * SK_KH + (SK_KROWS - 1) * SK_KG + 2 * SK_KPAD + SK_KTOP)
#define SK_KX0 ((SCREEN_W - SK_KPW) / 2)
#define SK_KY0 (SCREEN_H - SK_BAR - SK_U(14) - SK_KPH)
extern const char *const SK_KEYS[SK_KROWS - 1][SK_KCOLS];
extern const char *const SK_KEYS_UP[SK_KROWS - 1][SK_KCOLS];   /* SK_LOGIN_V1 shifted, account screen */
extern int g_sk_shift;
extern int g_sets_chip_x0, g_sets_chip_x1, g_chip_x0[3], g_chip_x1[3], g_sk_gear_x0, g_sk_gear_x1;   /* SETS_V2: where the launcher drew the SETS chip */
extern const char *const SET_KEYS[SK_KROWS - 1][SK_KCOLS];   /* SETS_V2 rename keyboard */
int sk_xbox(void);                       /* 1: the pad prints Xbox labels (A bottom, Y top) */
/* tempo analysis range (analysis.c): 0 = AUTO, else the lowest BPM of a one-octave range
 * (results land in lo .. 2*lo); set from Settings, read by the analysis threads */
extern _Atomic int g_bpm_lo;
#define NBPMRANGES 9
int  ui_init(SDL_Renderer *r);
void ui_draw(SDL_Renderer *r);
void ui_toast(const char *fmt, ...);
void ui_apply_look(void);                 /* g_set.skin / palette / wave */
void ui_backdrop_lost(void);              /* SDL_RENDER_TARGETS_RESET: repaint the background */
#define NSKINS 3
#define NWAVESETS 8
extern const char *SKIN_NAMES[NSKINS];
int  ui_palette_count(int skin);
const char *ui_palette_name(int skin, int p);
const char *ui_wave_name(int w);
void ui_legacy_skin(int old, int *skin, int *pal);   /* 1.1 "skin = n" */
int  ui_legacy_index(int skin, int pal);             /* -1: no 1.1 equivalent */
int  ui_palette_follow(int from_skin, int from_pal, int to_skin);
enum { BACKDROP_GRADIENT, BACKDROP_BUBBLES, BACKDROP_PILLS, BACKDROP_BEACH, BACKDROP_UNDERWATER, BACKDROP_SMILEY, NBACKDROPS };
extern const char *BACKDROP_NAMES[NBACKDROPS];

/* misc */
double now_seconds(void);
void   od2_log(const char *fmt, ...);

/* ---- MONOLITH visual engine (monolith.c, MONOLITH_V1) ------------------- */
typedef struct {                  /* what the visual is doing now, 0..1, for the HUD */
    float warp, sat, pixel, blur, poster, trails, stutter, mosh, split, tear, kick, xf;
    int img, nimg, lead;
} MonoMods;
enum { MO_WARP, MO_SAT, MO_PIXEL, MO_BLUR, MO_TRAILS, MO_STUTTER, MO_MOSH, MO_SPLIT, MO_MIX, MO_N };
typedef struct {
    int on;                       /* 1: the main screen is the visual (default), 0: classic deck view */
    MonoMods mods;
    /* TOUCH_V1: faders touched on screen */
    float  ovr[MO_N];             /* value set by the finger, 0..1 */
    int    held[MO_N], lock[MO_N];
    double rel_at[MO_N];          /* when the finger let go (0: not overriding) */
    int    drag;                  /* fader being dragged, -1 none */
} MonoState;
float mono_luma(void);                    /* DJTAB_V1 */
int   mono_dj_touch(int x, int y, int what);
void  mono_transport_cancel(void);   /* TRANSPORT_V1 */
void  mono_hold_release(void);       /* FXSTUCK_V1 */
int   mono_dj_dragging(void);
void  mono_tab_set(int t);
void  mono_open_soulseek(void);
void  mono_open_settings(void);
void  mono_tab_step(int d);
int   mono_tab(void);
int  mono_overridden(int i);
int  mono_touch(int x, int y, int what);   /* what: 0 down, 1 move, 2 up; returns 1 if MONOLITH used it */
extern MonoState g_mono;
void mono_init(const char *data_dir);
void mono_update(float dt, double now);
void mono_draw(SDL_Renderer *r, int x, int y, int w, int h);
void mono_forget(SDL_Renderer *r);
void mono_tick(double now);
void mono_clean_toggle(void);             /* CLEAN_V1: the clean output window (visual only) */
int  mono_clean_open(void);
/* CARDBOARD_V1: the app in a phone headset (monolith_vr.inc) */
const uint32_t *mono_pixels(int *w, int *h);     /* the visual as it is now, ARGB */
int  mono_vr_on(void);
void mono_vr_gaze_at(int x, int y, float sec);
int  mono_vr_pad(int show);                     /* VRPAD_V1 */
int  plat_add_songs(void);                       /* ADDSONGS_V1: plat.c */
void mono_vr_toggle(SDL_Renderer *r);
void mono_vr_frame(SDL_Renderer *r);             /* draws one frame: normal, or split for the headset */
int  mono_vr_touch(int *x, int *y, int what);
int  mono_vr_dragging(int *x, int *y);
void mono_vr_pose(float x, float y, float z, float w);
void mono_vr_ppm(float ppm);
void mono_vr_look(float yaw, float pitch); void mono_vr_log(void);
void mono_vr_lost(void);
int  mono_feed_on(void);                         /* FEED_V1: phone: the clean feed fills the screen */
void mono_feed_toggle(void);
void mono_feed_touch(int down);
void mono_async(int on);                         /* ASYNC_V1: the visual on its own thread, so the head view never waits for it */
void mono_busy(int on);                          /* 1 / 0 around anything that changes the visual's settings */
int  mono_vr_button(void);                       /* 1 = show the CARDBOARD button */
void mono_screens_swap(void);             /* SWAP_V1 */
void mono_pick(int i);                    /* PICK_V1 */
int  mono_auto(void);
void mono_auto_toggle(void);
int  mono_current(void);
int  mono_paste(char *msg, size_t n);      /* PASTE_V1 */
void mono_help_toggle(void);
void mono_look_reset(void);               /* LOOKS_V1 */
int  mono_look_saved(int img);              /* HELP_V1 */
#define MONO_NLAYER 6                     /* LAYERS_V1 */
const char *mono_layer_name(int i);
int   mono_layer_on(int i);
float mono_layer_wet(int i);
int   mono_layer_sel(void);
void  mono_layer_tap(int i);
void  mono_layer_set_wet(float v);
/* STACK_V1: the FX layer stack (monolith_stack.inc). Index -1 = DJ FX */
int   mono_st_count(void); const char *mono_st_name(int i); const char *mono_st_engine(int i); int mono_st_eng(int i);
int   mono_st_on(int i); float mono_st_wet(int i); void mono_st_set_on(int i, int on); void mono_st_set_wet(int i, float v);
int   mono_st_sel(void); void mono_st_select(int i); int mono_st_npar(int i); const char *mono_st_parname(int i, int k);
float mono_st_par01(int i, int k); void mono_st_parset01(int i, int k, float v); void mono_st_partext(int i, int k, char *b, int n);
int   mono_st_nmodes(int i); const char *mono_st_mode(int i); void mono_st_mode_step(int i, int d); void mono_st_trigger(int i);
void  mono_st_capture(int i); int mono_st_freeze(int i); void mono_st_toggle_freeze(int i); void mono_st_move(int from, int to);
int   mono_st_duplicate(int i); void mono_st_remove(int i); int mono_st_add_engine(int eng); int mono_st_npresets(int eng);
const char *mono_st_preset(int eng, int k); int mono_st_preset_in_stack(int eng, int k); int mono_st_add_preset(int eng, int k);
void  mono_search_sets(void); void mono_stack_bench(int n); int mono_dj_wheel(int x, int y, int dy); int mono_nano_cc(int cc, int val); void mono_nano_reset(void); void mono_nano_learn(void); const char *od2_data_dir(void);   /* NANO_V1 */
int   mono_image_remove(int i); int mono_image_undo(void);   /* IMGDEL_V1 */
int   mono_undo(void); void mono_undo_push_image(void);   /* UNDO_V1 */
int   mono_midimap_cc(int cc, int val, const char *dev); void mono_midimap_toggle(void); int mono_midimap_on(void);   /* MIDIMAP_V1 */   /* NOFINDER_V1 */
void  mono_st_defaults(int i); void mono_st_save(void); const char *mono_st_engname(int e);
enum { EN_ORGANIC, EN_DATAMOSH, EN_TIME, EN_KALEIDO, EN_MIRROR, EN_THERMAL, EN_FEEDBACK, EN_INVERT, EN_HUE, EN_N };
/* SHADER_V1: GPU shaders as the background (monolith_shader.inc). i = id, k = position on the page or parameter */
int  mono_sh_have(void); int mono_sh_count(void); int mono_sh_id(int k); int mono_sh_current(void); void mono_sh_pick(int i); int mono_sh_find(const char *name);
int  mono_sh_panel(void); void mono_sh_panel_set(int i); int mono_sh_focus(void); void mono_sh_poll(void);
const char *mono_sh_name(int i); int mono_sh_user(int i); int mono_sh_error(int i, char *b, int n); void mono_sh_info(char *b, int n);
int  mono_sh_npar(int i); const char *mono_sh_parname(int k); float mono_sh_par01(int i, int k); void mono_sh_parset01(int i, int k, float v); void mono_sh_partext(int i, int k, char *b, int n);
const char *mono_sh_ch0(int i); void mono_sh_ch0_step(int i, int d); void mono_sh_default(int i); int mono_sh_remove(int i);
void mono_sh_thumb(SDL_Renderer *r, int i, int x, int y, int w, int h);
void mono_thumb(SDL_Renderer *r, int i, int x, int y, int w, int h);
const char *mono_image_dir(void);
int  mono_image_count(void);

#endif
