/* SPDX-License-Identifier: GPL-3.0-or-later
 * Deterministic, sample-timed kick tracks. No music files or cache required. */
#include "../src/od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
Settings g_set;

static int track(int rate, double bpm, int pickup, double start, int seconds, int lo, int hats, double bass) {
    atomic_store(&g_bpm_lo, lo);
    Analyzer *a = analyzer_new(rate, NULL);
    int16_t pcm[2048];
    double period = bpm ? 60/bpm : 1;
    for (int base = 0; base < seconds*rate; base += 1024) {
        int n = seconds*rate - base;
        if (n > 1024) n = 1024;
        for (int i = 0; i < n; ++i) {
            double t = (base+i)/(double)rate - start, x = 0;
            if (t >= 0 && bpm) {
                int k = (int)floor(t/period);
                double dt = t - k*period;
                double gain = k%4 == pickup ? 0.85 : 0.42;
                if (dt < .17) x = gain*sin(2*M_PI*65*dt)*exp(-22*dt);
                dt -= .5*period;
                if (hats && dt >= 0 && dt < .028) x += .55*sin(2*M_PI*6700*dt)*exp(-150*dt);
                /* a short sub-bass note on the off-beat: no kick there */
                if (bass && dt >= 0 && dt < .12) x += bass*sin(2*M_PI*50*dt)*fmin(1, dt/.004)*exp(-14*dt);
            }
            pcm[2*i] = pcm[2*i+1] = (int16_t)(x*32767);
        }
        analyzer_feed(a, pcm, n);
    }
    AnalysisResult r;
    int ok = analyzer_finish(a, &r);
    analyzer_free(a);
    free(r.wave);
    if (!bpm) return ok == 0 || r.bpm != 0;
    double err = r.first_beat-start;
    double end = r.bpm > 0 ? err + (seconds-start)*(bpm/r.bpm-1) : seconds;
    int fail = ok || fabs(err) > .008 || fabs(end) > .012 ||
               grid_beat_in_bar(pickup,r.bar_phase) != 0;
    printf("%s %d Hz %.3f -> %.4f, pickup %d phase %d, start/end %+.1f/%+.1f ms\n",
           fail ? "FAIL":"ok",rate,bpm,r.bpm,pickup,r.bar_phase,1000*err,1000*end);
    return fail;
}

int main(void) {
    int errors = 0;
    for (int p=0; p<4; ++p) {
        for (int k=-16; k<16; ++k)
            errors += grid_beat_in_bar(k,p) != (k+p+16)%4;
        errors += track(44100,128,p,.037+p*.73,48,0,1,0);
    }
    errors += track(48000,127.5,1,.23,120,0,0,0);
    errors += track(44100,127.99,2,.29,240,90,1,0);
    errors += track(48000,123.456,3,8.21,300,0,1,0);
    errors += track(44100,180,0,.3,60,0,0,0);
    errors += track(48000,218,2,.3,60,0,0,0);
    errors += track(44100,246,1,.3,60,0,0,0);       /* fast: the off-beat is the same kick */
    errors += track(44100,125,1,.3,90,0,1,.25);     /* off-beat bass, not a kick: stays 125 */
    errors += track(44100,0,0,0,15,0,0,0);
    return errors != 0;
}
