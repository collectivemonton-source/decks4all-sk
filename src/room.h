/* room.h -- ROOM_V1: two or more MONOLITHs mixing the same set (room.c) */
#ifndef ROOM_H
#define ROOM_H
#include <stdint.h>
struct Deck;
enum { ROOM_OFF, ROOM_HOST, ROOM_GUEST, ROOM_LOOK, ROOM_JOINING };
enum { RC_AUTOMIX = 1, RC_SKIP, RC_REMIX };
int   room_role(void);
int   room_guest(void);                         /* 1: inside somebody else's room: this one only mirrors, its sound is the host's */
int   room_host(const char *pass);
void  room_look(int on);                        /* search for rooms */
int   room_found(void); const char *room_found_name(int i); int room_found_people(int i);
void  room_join(int i, const char *pass);
void  room_join_ip(const char *ip, int port, const char *pass);
void  room_leave(void);
int   room_people(void); const char *room_person(int i);
const char *room_pass(void); const char *room_name(void); const char *room_error(void);
int   room_automix(void);
void  room_state(char *b, int n);                /* for the tests */
void  room_dump(void);                          /* every control's value, for the tests */
void  room_lib_changed(void);
int   room_ping(void);                          /* ms, guest */
void  room_tick(double now);                    /* UI thread, every frame */
int   room_sound(void); void room_sound_set(int on);   /* guest: play the host's sound here too */
int   room_sound_ms(void);                     /* how far behind it is, -1: none coming */
int   room_phones(void);                      /* guest with sound: this device is a pair of headphones of the host, PHONES works here */
void  room_audio_push(const float *m, const float *a, const float *b, int n); void room_audio_pull(float *m, int n, int rate);   /* audio thread */
int   room_cmd(int what, float a, float b);     /* 1: sent to the host, do nothing here */
int   room_load(int k, const char *path);       /* 1: "room:N", the host loads it */
void  room_sticks(int k, float *jog, float fx[2]);
/* what the others are touching, drawn on this screen too */
typedef struct { int tab, kind, a, b, c, edit; double at; } RoomFocus;
void  room_focus_set(const RoomFocus *f);
const RoomFocus *room_focus(int i);             /* NULL past the last */
/* pieces the room needs from the other files */
void  deck_room_apply(struct Deck *d, int flags, double pos, double loop_s, double loop_e, double cue, const double *hot, int force);
void  deck_room_nudge(struct Deck *d, double pos);
int   groove_room_pack(int g, int t, int c, uint8_t *b, int cap); void groove_room_unpack(const uint8_t *b, int n);
unsigned groove_room_hash(int g, int t, int c); void groove_room_stash(int on); void groove_room_auto(int g, int on);
int   mono_room_nimg(void); unsigned mono_room_imgsig(void); const uint32_t *mono_room_px(int i);
void  mono_room_images(uint32_t **px, int n);   /* NULL: back to this device's own */
int   mono_room_idx(int k); void mono_room_idx_set(int k, int i); void mono_room_auto_set(int on);
unsigned mono_st_sig(void); int mono_st_pack(uint8_t *b, int cap); void mono_st_unpack(const uint8_t *b, int n);
int   mono_sx_get(int i, const char **path, const char **disp, const char **sub); int mono_sx_ready(void);
void  mono_sx_room(int on); void mono_sx_room_add(int i, const char *disp, const char *sub);
void  mono_sx_rescan(const char *root);
#endif
