/* fxhost: insert effects after the stick FX, per deck (A, B) and on the master (M).
 * Chain per slot: FREEZE (own, beat-quantized) -> one CLAP plugin (optional).
 * CLAP plugins are listed in $DATA/clap.conf ("A = path.clap [index]", B, M);
 * with no file nothing is loaded and the chain is a pass-through.            */
#ifndef FXHOST_H
#define FXHOST_H
enum { FXS_A, FXS_B, FXS_M, FXS_N };

void fxhost_init(int rate);                       /* allocates the freeze buffers */
void fxhost_load_clap(const char *data_dir);      /* reads clap.conf, loads and activates plugins */
void fxhost_shutdown(void);

/* audio thread: interleaved stereo, n <= 64 frames.
 * bpm = effective BPM (0 = no grid), phase0 = beats since the grid origin at buf[0]. */
void fxhost_process(int slot, float *buf, int n, double bpm, double phase0);

/* control (any thread) */
void fxhost_freeze(int slot, int on, int beats);  /* on: arm, fires on the next downbeat; off: release */
void fxhost_freeze_mix(int slot, float mix);      /* 0..1, 1 = only the frozen loop */
int  fxhost_freeze_state(int slot);               /* 0 off, 1 armed, 2 frozen, 3 releasing */
int  fxhost_freeze_beats(int slot);
const char *fxhost_clap_name(int slot);           /* "" when none */
int  fxhost_clap_bypass(int slot, int on);        /* returns the bypass state */
int  fxhost_slot(char c);                         /* 'A' 'B' 'M' -> slot, -1 otherwise */
#endif
