/* Headless LAN probe for a running three-instance host. */
#define main original_link_test_main
#include "link_test.c"
#undef main
#include <stdlib.h>
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    g_set.single=2; g_set.sharing=3; g_set.wifi_topology=atoi(argv[1]);
    g_set.session=0; g_eng.rate=44100; g_desktop=0;
    g_lib.mu=SDL_CreateMutex();
    link_change(3,1);
    if(!link_active()) return 3;
    for(int i=0;i<600;i++) { link_tick(SDL_GetTicks()*.001); SDL_Delay(10); }
    char status[80]; link_value(4,status,sizeof status);
    fprintf(stderr,"probe role %d connected %d, %s, rows %d\n",
            g_set.wifi_topology,link_connected(),status,link_remote_library_count());
    int ok=link_connected() && link_remote_library_count()>0;
    link_stop(); SDL_DestroyMutex(g_lib.mu);
    return ok?0:1;
}
