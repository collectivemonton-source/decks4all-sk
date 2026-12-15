/* Short synthetic performance check on separate ports. No output device. */
#define main baseline_test
#include "link_test.c"
#undef main
#include <stdlib.h>
#include <string.h>
static atomic_int quit_test,armed;
static int good,bad,longest;
static int SDLCALL render(void *unused) {
    (void)unused;
    unsigned start=SDL_GetTicks(),i=0;
    int streak=0;
    while (!atomic_load(&quit_test)) {
        float pcm[1024];
        for (int j=0;j<1024;j++) pcm[j]=g_set.role?.25f:.125f;
        link_audio(pcm,512);
        if (atomic_load(&armed) && !g_set.role) {
            int ok=1;
            for (int k=0;k<1024;k++) if (fabs(pcm[k]-.375)>.001) ok=0;
            if (ok) { good++; streak=0; } else { bad++; if (++streak>longest) longest=streak; }
        }
        int wait=(int)(start+(unsigned)(++i*512000./44100)-SDL_GetTicks());
        if (wait>0) SDL_Delay(wait);
    }
    return 0;
}
int main(int argc,char **argv) {
    if (argc!=2) return 2;
    static Track track;
    static unsigned char wave[9000];
    memset(wave,180,sizeof wave);
    track.wave=wave; track.wave_cols=3000; track.rate=44100;
    strcpy(track.title,"LAN synthetic");
    g_eng.deck[0].key_shift=g_set.role?-3:5;
    g_eng.deck[0].track=&track; g_eng.deck[0].pos=441000; g_eng.deck[0].playing=1;
    g_set.single=2; g_set.role=atoi(argv[1]); g_set.wireless=1; g_set.session=30;
    track.analysed=1; track.key_det=12+g_set.role;
    track.cover_ready=1; track.cover.valid=1;
    strcpy(track.artist,"LAN artist");
    for (int i=0;i<COVER_SIDE*COVER_SIDE;i++) track.cover.pixels[i]=(uint16_t)(10000*g_set.role+i);
    g_eng.rate=44100;
    link_change(3,1);
    if (!link_active()) return 1;
    SDL_Thread *thread=SDL_CreateThread(render,"callback",NULL);
    unsigned start=SDL_GetTicks(),connected=0,flags=0,seen=0;
    while (SDL_GetTicks()-start<45000) {
        unsigned now=SDL_GetTicks();
        link_tick(now*.001);
        if (!connected && link_connected()) connected=now;
        if (connected) {
            unsigned age=now-connected;
            if (age>1200 && age<25000) atomic_store(&armed,1);
            if (age>25000) atomic_store(&armed,0);
            if (age>4000 && !(flags&1)) { flags|=1; if (g_set.role) link_toggle_master(); }
            if (age>9000 && !(flags&2)) { flags|=2; if (!g_set.role) link_toggle_master(); }
            if (age>14000 && !(flags&4)) { flags|=4; if (!g_set.role) g_eng.deck[0].playing=0; }
            if (age>18000 && !(flags&8)) { flags|=8; SDL_Delay(400); }
            if (age>2000 && age<3500 && link_master()==!g_set.role) seen|=1;
            if (age>5500 && age<8500 && link_master()==g_set.role) seen|=2;
            if (age>10500 && age<13500 && link_master()==!g_set.role) seen|=4;
            if (age>15500 && age<17500 && link_master()==g_set.role) seen|=8;
            if (peer_guide.valid && peer_guide.wave[400]==180 && !strcmp(peer_guide.title,"LAN synthetic")) seen|=16;
            if (!(seen&32) && peer_guide.cover.valid && peer_guide.key_shift==(g_set.role?5:-3) && peer_guide.detected_key==12+(!g_set.role) && !strcmp(peer_guide.artist,"LAN artist")) {
                int exact=1;
                for (int i=0;i<COVER_SIDE*COVER_SIDE;i++)
                    if (peer_guide.cover.pixels[i]!=(10000*(!g_set.role)+i)) exact=0;
                if (exact) seen|=32;
            }
            if (age>26000) break;
        }
        SDL_Delay(16);
    }
    char status[80],stats[80];link_value(4,status,sizeof status);link_value(8,stats,sizeof stats);
    atomic_store(&quit_test,1); SDL_WaitThread(thread,NULL);
    printf("Role %d %s flags %u/63 good %d bad %d longest run %d gaps/drops %s\n",
        g_set.role,status,seen,good,bad,longest,stats);
    link_stop();return seen!=63 || bad || (!g_set.role && good<1900);
}
