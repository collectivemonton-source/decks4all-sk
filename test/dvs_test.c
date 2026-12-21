/* Synthetic quadrature test of the stereo capture path, no audio hardware. */
#include "../src/dvs.c"
#include <assert.h>
Engine g_eng;
Settings g_set;
void engine_lock(void) {}
void engine_unlock(void) {}
void ui_toast(const char *s,...) {}
static int16_t pcm[48000*2];
int main(void) {
    g_eng.rate=48000;
    struct timecode_def *def=timecoder_find_definition("serato_2a");
    assert(def);
    timecoder_init(&decoder,def,1,48000,0);
    unsigned code=def->seed;
    for (int i=0;i<48000;i++) {
        double angle=2*M_PI*(i%48)/48.;
        double amp=(code&1)?15500:15500*(.75+.25*cos(angle));
        pcm[2*i]=-cos(angle)*amp;
        pcm[2*i+1]=sin(angle)*amp;
        if (i%48==47) code=(code>>1)|(__builtin_parity(code&(def->taps|1u))<<(def->bits-1));
    }
    atomic_store(&mode,2);
    double speed=0;
    Deck *d=g_eng.deck;
    for (int i=0;i<48000;i+=240) {
        capture(NULL,(Uint8 *)(pcm+2*i),960);
        assert(dvs_render(d,240,&speed));
        d->pos+=speed*240;
    }
    printf("timecode %d ms, speed %.4f, absolute %.4fs\n",atomic_load(&position),speed,d->pos/48000);
    assert(abs(atomic_load(&position)-1000)<40 && fabs(speed-1)<.04 && fabs(d->pos/48000-1)<.07);
    atomic_store(&mode,1);
    for (int i=0;i<24000;i++) for (int c=0;c<2;c++) {
        int16_t v=pcm[i*2+c];pcm[i*2+c]=pcm[(47999-i)*2+c];pcm[(47999-i)*2+c]=v;
    }
    for (int i=0;i<24000;i+=240) {
        capture(NULL,(Uint8 *)(pcm+2*i),960);
        dvs_render(d,240,&speed);
    }
    printf("reverse speed %.4f\n",speed);
    assert(fabs(speed+1)<.04);
    for (int i=0;i<40;i++) dvs_render(d,240,&speed);
    assert(speed==0 && !d->playing);
    timecoder_clear(&decoder);
    timecoder_free_lookup();
}
