/* Diagnostic companion for two-device tests. Pass player (0 or 1) and audio (0 or 1). */
#define main original_test_main
#include "link_test.c"
#undef main
#include <stdlib.h>
int main(int argc,char **argv) {
    if (argc!=3) return 2;
    g_set.single=2; g_set.role=atoi(argv[1]); g_set.wireless=atoi(argv[2]);
    g_set.session=27;
    g_eng.rate=48000;
    g_eng.deck[0].playing=1;
    g_eng.deck[0].volume=.8f;
    g_eng.xfade=.5f;
    link_change(3,1);
    unsigned start=SDL_GetTicks(),last=start, connected=0,blocks=0,merged=0;
    while (SDL_GetTicks()-start<13000) {
        unsigned now=SDL_GetTicks();
        if (now-last<10) { SDL_Delay(1); continue; }
        last+=10;
        link_tick(now*.001);
        if (link_connected()) {
            if (!connected) connected=now;
            if (g_set.role) g_eng.xfade=.75f;
            else g_eng.deck[1].trim_db=3;
        }
        float buf[960];
        for (int i=0;i<960;i++) buf[i]=g_set.role?.25f:.125f;
        link_audio(buf,480);
        if (connected && now-connected>900) {
            blocks++;
            if (fabs(buf[100]-.375)<.001) merged++;
        }
        if (connected && now-connected>4000) break;
    }
    char b[100]; link_value(4,b,sizeof b);
    printf("Role %d status %s bpm=%.2f phase=%.3f xf=%.2f trim=%.1f merged=%u/%u\n",g_set.role,b,g_eng.peer_bpm,g_eng.peer_phase,g_eng.xfade,g_eng.deck[!g_set.role].trim_db,merged,blocks);
    int ok=link_connected() && g_eng.peer_bpm==(g_set.role?128:125) && g_eng.peer_phase==.375 &&
        fabs(g_eng.xfade-.75)<.001 && fabs(g_eng.deck[!g_set.role].trim_db-3)<.001 &&
        (!g_set.wireless || g_set.role || merged>blocks/2);
    link_stop();return !ok;
}
