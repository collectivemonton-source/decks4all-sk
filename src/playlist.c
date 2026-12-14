#include "od2.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(p,m) _mkdir(p)
#endif

/* Small, portable playlist store baked into Decks4All.  The canonical file is
 * M3U8 so it is useful outside the app; JSON and rekordbox XML are exports. */
static char root[1024], quick[1100];
static void mkdirs(void) { mkdir(root,0755); }
void playlist_init(const char *data_dir) {
    snprintf(root,sizeof root,"%s/playlists",data_dir); mkdirs();
    snprintf(quick,sizeof quick,"%s/Quick.m3u8",root);
    FILE *f=fopen(quick,"a"); if(f) fclose(f);
}
int playlist_add(const char *path, const char *title) {
    if (!path || !*path) return 0; mkdirs();
    FILE *f=fopen(quick,"r"); char line[1200];
    if(f){ while(fgets(line,sizeof line,f)){ line[strcspn(line,"\r\n")]=0; if(!strcmp(line,path)){fclose(f);return 0;} } fclose(f); }
    f=fopen(quick,"a"); if(!f) return 0; fprintf(f,"#EXTINF:-1,%s\n%s\n",title&&*title?title:path,path); fclose(f); return 1;
}
int playlist_export_json(void) {
    char p[1100]; snprintf(p,sizeof p,"%s/Quick.json",root); FILE *in=fopen(quick,"r"),*out=fopen(p,"w"); if(!in||!out){if(in)fclose(in);if(out)fclose(out);return 0;}
    char line[1200]; int first=1; fputs("{\"name\":\"Quick\",\"tracks\":[",out);
    while(fgets(line,sizeof line,in)){ line[strcspn(line,"\r\n")]=0; if(!line[0]||line[0]=='#') continue; if(!first)fputc(',',out); first=0; fputs("\"",out); for(char *c=line;*c;c++){if(*c=='\\'||*c=='\"')fputc('\\',out);fputc(*c,out);} fputs("\"",out); }
    fputs("]}\n",out); fclose(in); fclose(out); return 1;
}
int playlist_export_rekordbox(void) {
    char p[1100]; snprintf(p,sizeof p,"%s/Quick-rekordbox.xml",root); FILE *in=fopen(quick,"r"),*out=fopen(p,"w"); if(!in||!out){if(in)fclose(in);if(out)fclose(out);return 0;}
    char line[1200]; fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?><DJ_PLAYLISTS Version=\"1.0.0\"><PRODUCT Name=\"Decks4All\"/><PLAYLISTS><NODE Type=\"1\" Name=\"Quick\" Count=\"0\">",out);
    while(fgets(line,sizeof line,in)){line[strcspn(line,"\r\n")]=0;if(!line[0]||line[0]=='#')continue;fprintf(out,"<TRACK Location=\"file://localhost/%s\"/>",line);} fputs("</NODE></PLAYLISTS></DJ_PLAYLISTS>\n",out); fclose(in); fclose(out); return 1;
}
