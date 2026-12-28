/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* plat.h -- the small set of things that differ per operating system.
 * See plat.c for what each backend does. */
#pragma once
#include <stddef.h>
#include <stdint.h>

int  plat_desktop(void);                          /* 1 = desktop app, 0 = PortMaster handheld */
int  plat_mkdir(const char *path);
int  plat_add_songs(void);                       /* phones: pick songs from the device; 0 = not here */
int  plat_replace_file(const char *tmp, const char *dst);   /* atomic save: tmp -> dst */
void plat_data_dir(char *out, size_t n);          /* per-user settings folder (desktop) */
void plat_music_dir(char *out, size_t n);         /* the user's Music folder (desktop) */
void plat_lower_thread(int niceness);             /* background worker threads */
int  plat_drives(char (*out)[8], int max);          /* Windows: "C:/", "D:/" ...; elsewhere 0 */

/* MIDI input. open: 1 if a device was opened (its name in name).
 * read: bytes copied (0 = nothing new), -1 = device gone: close and reopen later. */
int  plat_midi_open(char *name, size_t n);
int  plat_midi_read(uint8_t *buf, int max);
void plat_midi_close(void);

/* MIDI output for clock send. out_open returns 1 on success (name filled).
 * out_write sends raw bytes (returns bytes written or -1). Thread-safe on
 * callback-based backends; on Linux it is a plain write(). */
int  plat_midi_out_open(char *name, size_t n);
int  plat_midi_out_write(const uint8_t *buf, int len);
void plat_midi_out_close(void);

/* SK_LOGIN_V1 saved Soulseek login (decks4all-sk). Windows: Credential Manager,
 * generic credential `target` (user name + password, nothing on disk in the app's
 * folders). Elsewhere: `file` (in the data folder), readable only by this user.
 * save / del return 1 on success; load returns 1 and fills user (pass may be NULL). */
int  plat_cred_save(const char *target, const char *file, const char *user, const char *pass);
int  plat_cred_load(const char *target, const char *file, char *user, size_t un, char *pass, size_t pn);
int  plat_cred_del(const char *target, const char *file);

/* SK_SELFSTART_V1: start a helper program in the background, no window, not waited for.
 * argv[0] is the program (a path, or a name looked up on PATH), argv ends with NULL.
 * Returns 1 when it started. */
int  plat_spawn(const char *const *argv);
