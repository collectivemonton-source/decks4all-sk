/* SPDX-License-Identifier: GPL-3.0-or-later
 * Explicitly opened rekordbox XML exports only. No database access, network
 * requests, external entities or writes to the music volume. */
#include "od2.h"
#include "../third_party/yxml/yxml.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>
#include <sys/stat.h>

typedef struct {
    unsigned id;
    char *path;
    char title[192],artist[128],key[16];
    double bpm,grid;
    CueBank bank;
} Song;
typedef struct { int kind; char name[192]; } Node;
enum { OTHER, ROOT, COLLECTION, TRACK, MARK, TEMPO, NODE, KEY };
static int song_order(const void *a,const void *b) {
    unsigned x=((const Song *)a)->id,y=((const Song *)b)->id;
    return (x>y)-(x<y);
}
static int playable(const char *p) {
    struct stat st;
    return is_audio_file(p) && !stat(p,&st) && S_ISREG(st.st_mode);
}
static char *location(const char *url,const char *dir) {
    if (!strncasecmp(url,"file://localhost/",17)) url+=16;
    else if (!strncasecmp(url,"file:///",8)) url+=7;
    else return NULL;
    char path[1024]; size_t n=0;
    while (*url && n<sizeof path-1) {
        unsigned char c=*url++;
        if (c=='%') {
            if (!isxdigit((unsigned char)url[0]) || !isxdigit((unsigned char)url[1])) return NULL;
            char hex[]={url[0],url[1],0}; c=(unsigned char)strtol(hex,NULL,16); url+=2;
        }
        if (c<32 || c=='\\') return NULL;
        path[n++]=(char)c;
    }
    path[n]=0;
    if (*url || !n || path[1]=='/' || strstr(path,"/../")) return NULL;
    const char *local=path;
#ifdef _WIN32
    if (n>3 && isalpha((unsigned char)path[1]) && path[2]==':') local++;
#endif
    if (playable(local)) return strdup(local);
    /* Relocation for handhelds and mounted shares, first beside the XML,
     * then under the exported Music subtree. */
    const char *tail=strstr(path,"/Music/");
    char candidate[1024];
    if (tail) {
        const char *mounted=getenv("OD2_REKORDBOX_MUSIC");
        if (mounted && *mounted && snprintf(candidate,sizeof candidate,"%s/%s",mounted,tail+7)<sizeof candidate &&
            playable(candidate)) return strdup(candidate);
        if (snprintf(candidate,sizeof candidate,"%s%s",dir,tail)<sizeof candidate &&
            playable(candidate)) return strdup(candidate);
        if (snprintf(candidate,sizeof candidate,"%s/%s",dir,tail+7)<sizeof candidate &&
            playable(candidate)) return strdup(candidate);
    }
    tail=strrchr(path,'/');
    if (tail && snprintf(candidate,sizeof candidate,"%s%s",dir,tail)<sizeof candidate &&
        playable(candidate)) return strdup(candidate);
    return NULL;
}
static void add_song(Song *s,LibEntry *(*add)(const char *,const char *,int)) {
    if (!s->path) return;
    const char *name=strrchr(s->path,'/');
    LibEntry *e=add(s->path,name?name+1:s->path,LIB_TRACK);
    /* Skip the tag read on a mounted library with complete XML metadata. */
    if (!s->title[0] || !s->artist[0] || !s->key[0])
        read_tags(e->path,e->title,sizeof e->title,e->artist,sizeof e->artist,e->key,sizeof e->key);
    if (s->title[0]) snprintf(e->title,sizeof e->title,"%s",s->title);
    if (s->artist[0]) snprintf(e->artist,sizeof e->artist,"%s",s->artist);
    if (s->key[0]) snprintf(e->key,sizeof e->key,"%s",s->key);
    if (s->bank.mask || s->bank.count) cues_save(g_lib.cache,s->path,&s->bank,1);
    if (s->bpm>=30 && s->bpm<=300 && s->grid>=0 && s->grid<3000)
        imported_grid_save(g_lib.cache,s->path,s->bpm,s->grid);
}
int rekordbox_open(const char *dir,LibEntry *(*add)(const char *,const char *,int)) {
    char xml[1024],parent[1024];
    snprintf(xml,sizeof xml,"%s",dir);
    char *list=strrchr(xml,'/');
    unsigned selected=0;
    if (list && !strncmp(list,"/@playlist-",11)) {
        selected=(unsigned)strtoul(list+11,NULL,10); *list=0;
    }
    if (strlen(xml)<4 || strcasecmp(xml+strlen(xml)-4,".xml")) return 0;
    library_parent(xml,parent,sizeof parent);
    FILE *f=fopen(xml,"rb");
    if (!f) return 1;
    yxml_t x; unsigned char stack[4096];
    yxml_init(&x,stack,sizeof stack);
    int depth=0,tags[64]={0},valid=0,failed=0,slot=-1,type=0;
    size_t len=0,used=0,cap=0,nlist=0,nkey=0;
    char value[4096];
    Song song={0},*songs=NULL;
    Node *lists=NULL;
    unsigned *keys=NULL;
    double start=-1,end=0;
    int ch;
    while ((ch=fgetc(f))!=EOF) {
        yxml_ret_t token=yxml_parse(&x,ch);
        if (token<0) { failed=1; break; }
        if (token==YXML_ELEMSTART) {
            if (depth>=63) { failed=1; break; }
            int prev=tags[depth],tag=OTHER;
            if (!depth && !strcmp(x.elem,"DJ_PLAYLISTS")) { valid=1; tag=ROOT; }
            else if (prev==ROOT && !strcmp(x.elem,"COLLECTION")) tag=COLLECTION;
            else if (prev==COLLECTION && !strcmp(x.elem,"TRACK")) { tag=TRACK; song=(Song){.grid=-1}; }
            else if (prev==TRACK && !strcmp(x.elem,"POSITION_MARK")) { tag=MARK;slot=-1;type=0;start=-1;end=0; }
            else if (prev==TRACK && !strcmp(x.elem,"TEMPO") && song.grid<0) tag=TEMPO;
            else if (!strcmp(x.elem,"NODE")) {
                if (nlist>=8192) { failed=1; break; }
                Node *next=realloc(lists,(nlist+1)*sizeof *lists);
                if (!next) { failed=1; break; }
                lists=next; lists[nlist++]=(Node){0}; tag=NODE;
            } else if (prev==NODE && selected==nlist && !strcmp(x.elem,"TRACK")) tag=KEY;
            tags[++depth]=tag;
        } else if (token==YXML_ATTRSTART) len=0;
        else if (token==YXML_ATTRVAL) {
            size_t l=strlen(x.data);
            if (len+l>=sizeof value) { failed=1; break; }
            memcpy(value+len,x.data,l); len+=l;
        } else if (token==YXML_ATTREND) {
            value[len]=0;
            const char *attr=x.attr;
            switch (tags[depth]) {
            case TRACK:
                if (!strcmp(attr,"Name")) snprintf(song.title,sizeof song.title,"%.191s",value);
                if (!strcmp(attr,"Artist")) snprintf(song.artist,sizeof song.artist,"%.127s",value);
                if (!strcmp(attr,"Tonality")) snprintf(song.key,sizeof song.key,"%.15s",value);
                if (!strcmp(attr,"TrackID")) song.id=(unsigned)strtoul(value,NULL,10);
                if (!strcmp(attr,"Location") && !song.path) song.path=location(value,parent);
                if (!strcmp(attr,"AverageBpm")) song.bpm=strtod(value,NULL);
                break;
            case MARK:
                if (!strcmp(attr,"Num")) slot=(int)strtol(value,NULL,10);
                if (!strcmp(attr,"Type")) type=(int)strtol(value,NULL,10);
                if (!strcmp(attr,"Start")) start=strtod(value,NULL);
                if (!strcmp(attr,"End")) end=strtod(value,NULL);
                break;
            case TEMPO:
                if (!strcmp(attr,"Inizio")) song.grid=strtod(value,NULL);
                if (!strcmp(attr,"Bpm")) song.bpm=strtod(value,NULL);
                break;
            case NODE:
                if (!strcmp(attr,"Type")) lists[nlist-1].kind=!strcmp(value,"1");
                if (!strcmp(attr,"Name")) snprintf(lists[nlist-1].name,192,"%.191s",value);
                break;
            case KEY:
                if (!strcmp(attr,"Key")) {
                    if (nkey>=100000) { failed=1; break; }
                    if (nkey%128==0) {
                        unsigned *next=realloc(keys,(nkey+128)*sizeof *keys);
                        if (!next) { failed=1; break; }
                        keys=next;
                    }
                    keys[nkey++]=(unsigned)strtoul(value,NULL,10);
                }
                break;
            }
            if (failed) break;
        } else if (token==YXML_ELEMEND) {
            if (!depth) { failed=1; break; }
            int tag=tags[depth--];
            if (tag==MARK && (type==0 || type==4) && start>=0 && start<3000) {
                CueBank *b=&song.bank;
                if (type!=4 || !(end>start && end<=3000)) end=0;
                if (slot==-1 && b->count<10) { b->memory[b->count]=start; b->out[b->count++]=end; }
                if (slot>=0 && slot<8) { b->mask|=1u<<slot; b->hot[slot]=start; b->end[slot]=end; }
            } else if (tag==TRACK && song.path) {
                if (used>=50000) { failed=1; break; }
                if (used==cap) {
                    cap+=128;
                    Song *next=realloc(songs,cap*sizeof *songs);
                    if (!next) { failed=1; break; }
                    songs=next;
                }
                songs[used++]=song; song.path=NULL;
            }
        }
    }
    failed|=!valid || ferror(f) || yxml_eof(&x)<0;
    fclose(f);
    if (!failed && !selected) {
        for (unsigned i=0;i<nlist;i++) if (lists[i].kind) {
            char path[1024];
            if (snprintf(path,sizeof path,"%s/@playlist-%u",xml,i+1)>=sizeof path) continue;
            LibEntry *e=add(path,lists[i].name,LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",lists[i].name);
            snprintf(e->artist,sizeof e->artist,"rekordbox playlist");
        }
        for (size_t i=0;i<used;i++) add_song(&songs[i],add);
    } else if (!failed && used) {
        qsort(songs,used,sizeof *songs,song_order);
        for (size_t i=0;i<nkey;i++) {
            Song target={.id=keys[i]};
            Song *s=bsearch(&target,songs,used,sizeof *songs,song_order);
            if (s) add_song(s,add);
        }
    }
    od2_log("rekordbox XML %s: %zu available tracks, %zu playlist entries",failed?"invalid":"loaded",used,nkey);
    for (size_t i=0;i<used;i++) free(songs[i].path);
    free(song.path);free(songs);free(lists);free(keys);
    return 1;
}
