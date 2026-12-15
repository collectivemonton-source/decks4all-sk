/* SPDX-License-Identifier: GPL-3.0-or-later
 * One stereo input, selected explicitly. Capture owns xwax. Playback sees
 * only a bounded snapshot and never calls a capture API or takes a lock. */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../third_party/xwax/timecoder.h"

static const char *formats[]={"serato_2a","serato_2b","serato_cd","traktor_a","traktor_b",
                              "mixvibes_v2","mixvibes_7inch","pioneer_a","pioneer_b"};
#define FORMATS ((int)(sizeof formats/sizeof *formats))
static struct timecoder decoder;
static SDL_AudioDeviceID input;
static int device,channel;
static atomic_int mode,pitch,position;
static atomic_uint stamp;
static unsigned last_stamp;
static int stale,validated;
static double target;

static void SDLCALL capture(void *unused,Uint8 *src,int bytes) {
    (void)unused;
    int frames=bytes/4;
    timecoder_submit(&decoder,(short *)src,frames);
    double since=0,ratio=timecoder_get_pitch(&decoder);
    int code=timecoder_get_position(&decoder,&since);
    int valid=code>=0 && code<(int)timecoder_get_safe(&decoder) && since<.05;
    if (valid) validated=g_eng.rate/6;
    else if (validated>0) validated-=frames;
    if (!isfinite(ratio) || fabs(ratio)>5 || fabs(ratio)<.015 || validated<=0) ratio=0;
    int ms=valid?(int)lround(1000*(code/timecoder_get_resolution(&decoder)+since*ratio)):-1;
    atomic_fetch_add(&stamp,1);
    atomic_store(&pitch,(int)lround(ratio*100000));
    atomic_store(&position,ms);
    atomic_fetch_add(&stamp,1);
}

/* Returns true when the external platter owns this transport. */
int dvs_render(Deck *d,int n,double *speed) {
    int m=atomic_load(&mode);
    if (!m || channel!=d->id) return 0;
    unsigned seq=atomic_load(&stamp);
    int p=atomic_load(&pitch),ms=atomic_load(&position);
    if (seq!=last_stamp && !(seq&1) && seq==atomic_load(&stamp)) {
        stale=0; last_stamp=seq; target=p*.00001;
        if (m==2 && ms>=0 && target!=0) {
            double pos=ms*.001*g_eng.rate;
            double error=pos-d->pos;
            if (fabs(error)>.06*g_eng.rate) {
                d->pos=pos; d->ws_active=0; d->declick=0; d->loop_on=0;
                atomic_fetch_add(&d->jumps,1);
            } else target+=fmin(.03,fmax(-.03,error/(.4*g_eng.rate)));
        }
    }
    if (stale<g_eng.rate) stale+=n;
    if (stale>g_eng.rate/8) target=0;
    d->playing=fabs(target)>.01;
    d->sync=d->spin=d->play_wait=0;
    *speed=target;
    return 1;
}
void dvs_stop(void) {
    if (!input) return;
    engine_lock();
    atomic_store(&mode,0);
    g_eng.deck[channel].playing=0;
    engine_unlock();
    SDL_CloseAudioDevice(input); input=0;
    timecoder_clear(&decoder);
}
void dvs_quit(void) { dvs_stop(); timecoder_free_lookup(); }
static void enable(void) {
    if (g_set.single) g_set.dvs_deck=0;
    channel=g_set.dvs_deck;
    struct timecode_def *def=timecoder_find_definition(formats[g_set.dvs_format]);
    if (!def) { ui_toast("Timecode lookup unavailable"); return; }
    SDL_AudioSpec spec={0};
    spec.freq=g_eng.rate; spec.channels=2; spec.format=AUDIO_S16SYS;
    spec.samples=256; spec.callback=capture;
    const char *name=device?SDL_GetAudioDeviceName(device-1,1):NULL;
    if (device && !name) { ui_toast("Select an available stereo input"); return; }
    input=SDL_OpenAudioDevice(name,1,&spec,NULL,0);
    if (!input) { ui_toast("DVS input unavailable: %s",SDL_GetError()); return; }
    memset(&decoder,0,sizeof decoder);
    timecoder_init(&decoder,def,1,spec.freq,0);
    validated=0; stale=0; target=0;
    last_stamp=atomic_load(&stamp);
    atomic_store(&pitch,0); atomic_store(&position,-1);
    engine_lock();
    g_eng.deck[channel].play_wait=0;
    atomic_store(&mode,1+g_set.dvs_abs);
    engine_unlock();
    SDL_PauseAudioDevice(input,0);
}
const char *dvs_name(int i) {
    static const char *names[]={"Timecode","Control","Stereo input","Deck","Decoder","Signal"};
    return names[i];
}
void dvs_value(int i,char *b,size_t n) {
    const char *name=device?SDL_GetAudioDeviceName(device-1,1):"DEFAULT";
    switch (i) {
    case 0: snprintf(b,n,"%s",formats[g_set.dvs_format]); break;
    case 1: snprintf(b,n,"%s",g_set.dvs_abs?"ABSOLUTE":"RELATIVE"); break;
    case 2: snprintf(b,n,"%s",name?name:"UNAVAILABLE"); break;
    case 3: snprintf(b,n,"%c",'A'+(!g_set.single && g_set.dvs_deck)); break;
    case 4: snprintf(b,n,"%s",input?"STOP":"START"); break;
    case 5:
        if (!input || atomic_load(&position)<0) snprintf(b,n,"%s",input?"NO LOCK":"OFF");
        else snprintf(b,n,"%+.3fx   %.2fs",atomic_load(&pitch)*.00001,atomic_load(&position)*.001);
    }
}
void dvs_change(int i,int dir) {
    if (i==5) return;
    int active=input!=0;
    dvs_stop();
    if (i==0) g_set.dvs_format=(g_set.dvs_format+dir+FORMATS)%FORMATS;
    if (i==1) g_set.dvs_abs^=1;
    if (i==2) { int count=SDL_GetNumAudioDevices(1)+1; device=count>0?(device+dir+count)%count:0; }
    if (i==3) g_set.dvs_deck=g_set.single?0:!g_set.dvs_deck;
    if (i==4 && !active) enable();
}
