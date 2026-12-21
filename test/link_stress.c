/* Two endpoints, independent audio callbacks. The main threads stall for 400 ms.
 * Compile with OD2_FAULT_TEST to drop every 13th original and delay bursts. */
#define main baseline_test
#include "link_test.c"
#undef main
#include <string.h>
static atomic_int stop;
static unsigned good,bad;
static SDL_mutex *audio;
static int SDLCALL render(void *unused) {
    (void)unused;
    Uint32 start=SDL_GetTicks();
    for (int i=0;!atomic_load(&stop);i++) {
        float pcm[960];
        for (int j=0;j<960;j++) pcm[j]=g_set.role?.25f:.125f;
        SDL_LockMutex(audio);
        link_audio(pcm,480);
        SDL_UnlockMutex(audio);
        if (!g_set.role && SDL_GetTicks()-start>1300) {
            int valid=1;
            /* Library sync is control-only. The local signal must stay intact. */
            for (int j=0;j<960;j++) if (fabs(pcm[j]-.125)>.001) valid=0;
            if (valid) good++; else { if (bad<8) fprintf(stderr,"bad at %d ms, first %.5f\n",SDL_GetTicks()-start,pcm[0]); bad++; }
        }
        int ms=(int)(start+(unsigned)(i*(g_set.role?10.001:10.0)+10)-SDL_GetTicks());
        if (ms>0) SDL_Delay(ms);
    }
    return 0;
}
int main(void) {
    unsigned char packet[96]="Qspt1WmJOL";
    packet[10]=40; packet[31]=1; packet[33]=2; packet[35]=60; packet[85]=16;
    packet[90]=50; packet[92]=4;
    double bpm;
    if (!link_decode_beat(packet,96,2,&bpm) || bpm!=128 || link_decode_beat(packet,95,2,&bpm)
        || link_decode_beat(packet,96,1,&bpm)) return 1;
    pid_t child=fork();
    if (child<0) return 1;
    static Track mock; mock.rate=48000;
    g_eng.rate=48000; g_set.single=2; g_set.wireless=1; g_set.role=child==0;
    static Track first;
    static unsigned char peaks[3000];
    first.rate=48000; first.wave=mock.wave=peaks; first.wave_cols=mock.wave_cols=1000;
    first.cover_ready=mock.cover_ready=1;
    first.analysed=1; first.key_det=12+g_set.role;
    first.cover.valid=1;
    for (int j=0;j<COVER_SIDE*COVER_SIDE;j++) first.cover.pixels[j]=(uint16_t)(j+10000*g_set.role);
    strcpy(first.artist,"Cover artist"); strcpy(first.title,"Original"); strcpy(mock.title,"Replacement");
    g_eng.deck[0].key_shift=g_set.role?-3:5;
    g_eng.deck[0].track=&first;
    g_eng.deck[0].playing=1;
    audio=SDL_CreateMutex();
    link_change(3,1);
    if (!link_active()) return 1;
    SDL_Thread *t=SDL_CreateThread(render,"test",NULL);
    int ok=1;
    Uint32 start=SDL_GetTicks();
    for (int i=0;i<460;i++) {
        if (i==95) {
            if (!peer_guide.cover.valid || peer_guide.key_shift!=(g_set.role?5:-3) || peer_guide.detected_key!=12+(!g_set.role) || strcmp(peer_guide.artist,"Cover artist")) ok=0;
            for (int j=0;j<COVER_SIDE*COVER_SIDE;j++)
                if (peer_guide.cover.pixels[j]!=j+10000*(!g_set.role)) ok=0;
        }
        if (child && i==400 && (peer_guide.cover.valid || strcmp(peer_guide.title,"Replacement"))) ok=0;
        if (i==100 && !child) link_toggle_master();
        if (i==140 && !child) g_eng.deck[0].playing=0;
        if (i==185 && !child) g_eng.deck[0].playing=1;
        if (i==200) SDL_Delay(400);
        if (i==240 && child) link_toggle_master();
        if (i==300 && !child) g_eng.deck[0].track=&mock;
        if (i==360 && child) g_eng.deck[0].playing=0;
        link_tick(SDL_GetTicks()*.001);
        if (i==85 || i==130 || i==175 || i==285 || i==345 || i==410) {
            int expected=i==130 || i==285 || i==410;
            if (!link_connected() || link_master()!=(expected==g_set.role)
                || g_eng.deck[0].sync!=(expected!=g_set.role)) {
                fprintf(stderr,"handoff failed at %d on %d master=%d sync=%d\n",i,g_set.role,link_master(),g_eng.deck[0].sync);
                ok=0;
            }
        }
        int ms=(int)(start+10*(i+1)-SDL_GetTicks());
        if (ms>0) SDL_Delay(ms);
    }
    atomic_store(&stop,1); SDL_WaitThread(t,NULL);
    char b[100]; link_value(8,b,sizeof b);
    if (child) {
        fprintf(stderr,"Intact local blocks %u, damaged %u, gaps / queue drops %s\n",good,bad,b);
        ok &= good>300 && !bad;
    }
    link_stop(); SDL_DestroyMutex(audio);
    if (child) { int status=0;waitpid(child,&status,0);ok &= !status; }
    return !ok;
}
