/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Platform layer: everything that differs between Linux handhelds, Linux
 * desktops, Windows and macOS lives here, so the rest of the code is plain C
 * plus SDL2.
 *
 *   folders        plat_mkdir, plat_replace_file, plat_data_dir, plat_music_dir
 *   threads        plat_lower_thread (background analysis / library scan)
 *   mode           plat_desktop: 0 when started by the PortMaster launcher
 *   MIDI input     plat_midi_open / plat_midi_read / plat_midi_close
 *                    Linux   ALSA raw-MIDI device files (/dev/snd/midiC*D*)
 *                    Windows WinMM (midiIn*), bytes queued from its callback
 *                    macOS   CoreMIDI, every source connected to one port
 *
 * MIDI backends only deliver raw MIDI bytes; parsing, learning and actions
 * are in mapping.c. To add a platform, implement the four plat_midi_*
 * functions (or leave the stubs at the bottom: the app then simply has no
 * MIDI) and the folder helpers.
 */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <mmsystem.h>
#  include <direct.h>
#elif defined(__APPLE__)
#  if !defined(OD2_NO_MIDI)
#    include <CoreMIDI/CoreMIDI.h>
#  endif
#  include <unistd.h>
#else
#  include <fcntl.h>
#  include <glob.h>
#  include <unistd.h>
#  include <sys/resource.h>
#  include <sys/syscall.h>
#endif

/* ---- mode ----------------------------------------------------------------------- */
int plat_desktop(void) {
    /* The PortMaster launcher always exports OD2_DATA (and the pad layout);
     * started any other way we behave like a desktop app. OD2_DESKTOP=0/1 forces it. */
    const char *f = getenv("OD2_DESKTOP");
    if (f && *f) return atoi(f) != 0;
    return getenv("OD2_DATA") == NULL;
}

/* ---- folders -------------------------------------------------------------------- */
int plat_mkdir(const char *path) {
#if defined(_WIN32)
    return _mkdir(path);
#else
    return mkdir(path, 0755);
#endif
}

int plat_replace_file(const char *tmp, const char *dst) {
#if defined(_WIN32)
    /* rename() refuses to overwrite on Windows */
    if (MoveFileExA(tmp, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
    remove(tmp); return -1;
#else
    if (rename(tmp, dst) == 0) return 0;
    unlink(tmp); return -1;
#endif
}

void plat_data_dir(char *out, size_t n) {
    /* desktop: the per-user app folder
     *   Windows  %APPDATA%\decks4all
     *   macOS    ~/Library/Application Support/decks4all
     *   Linux    ~/.local/share/decks4all  */
    char *p = SDL_GetPrefPath("", "decks4all");
    if (!p) { snprintf(out, n, "./data"); return; }
    size_t l = strlen(p);
    while (l && (p[l - 1] == '/' || p[l - 1] == '\\')) p[--l] = 0;
    snprintf(out, n, "%s", p); SDL_free(p);

    /* builds before the rename kept their files in decks4all/OpenDeck 2 Tracks:
     * move settings, mapping, music folder and analysis cache up one level */
    char old[1100], a[1200], b[1200]; struct stat st;
    snprintf(old, sizeof old, "%s/OpenDeck 2 Tracks", out);
    snprintf(a, sizeof a, "%s/settings.conf", out);
    if (stat(old, &st) != 0 || stat(a, &st) == 0) return;
    static const char *const keep[] = { "settings.conf", "mapping.conf", "music_dir.txt", "cache" };
    for (int i = 0; i < 4; i++) {
        snprintf(a, sizeof a, "%s/%s", old, keep[i]);
        snprintf(b, sizeof b, "%s/%s", out, keep[i]);
        if (stat(a, &st) == 0 && stat(b, &st) != 0) rename(a, b);
    }
}

void plat_music_dir(char *out, size_t n) {
#if defined(_WIN32)
    const char *h = getenv("USERPROFILE");
    snprintf(out, n, "%s\\Music", h && *h ? h : ".");
#else
    const char *h = getenv("HOME");
    snprintf(out, n, "%s/Music", h && *h ? h : ".");
#endif
}

/* the top of the folder tree on Windows: one entry per drive letter */
int plat_drives(char (*out)[8], int max) {
#if defined(_WIN32)
    DWORD m = GetLogicalDrives(); int n = 0;
    for (int i = 0; i < 26 && n < max; i++) if (m & (1u << i)) snprintf(out[n++], 8, "%c:/", 'A' + i);
    return n;
#else
    (void)out; (void)max; return 0;
#endif
}

/* ---- threads -------------------------------------------------------------------- */
void plat_lower_thread(int niceness) {
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
#if defined(__linux__)
    /* SDL's LOW is not enough on 4 small cores: also renice this thread so
     * analysis never competes with the audio and render threads */
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), niceness);
#else
    (void)niceness;
#endif
}

/* ---- MIDI: byte queue shared by the callback-based backends ------------------- */
#if defined(OD2_NO_MIDI)
#  define OD2_MIDI_NONE 1                           /* build without MIDI (any platform) */
#endif

#if !defined(OD2_MIDI_NONE) && (defined(_WIN32) || defined(__APPLE__) || defined(__ANDROID__))
#define MQ 4096                                      /* power of two */
static uint8_t g_mq[MQ];
static _Atomic unsigned g_mq_w, g_mq_r;
static _Atomic int g_m_gone;
static void mq_push(const uint8_t *b, int n) {        /* MIDI thread (single producer) */
    unsigned w = atomic_load_explicit(&g_mq_w, memory_order_relaxed);
    unsigned r = atomic_load_explicit(&g_mq_r, memory_order_acquire);
    for (int i = 0; i < n && w - r < MQ; i++) g_mq[w++ & (MQ - 1)] = b[i];
    atomic_store_explicit(&g_mq_w, w, memory_order_release);
}
static int mq_pop(uint8_t *b, int max) {               /* UI thread (single consumer) */
    unsigned r = atomic_load_explicit(&g_mq_r, memory_order_relaxed);
    unsigned w = atomic_load_explicit(&g_mq_w, memory_order_acquire);
    int n = 0;
    while (r != w && n < max) b[n++] = g_mq[r++ & (MQ - 1)];
    atomic_store_explicit(&g_mq_r, r, memory_order_release);
    return n;
}
static int wants(const char *name) {                  /* OD2_MIDI_DEV: part of a device name */
    const char *f = getenv("OD2_MIDI_DEV");
    return !f || !*f || (name && strstr(name, f));
}
#endif

#if defined(OD2_MIDI_NONE)
int  plat_midi_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_read(uint8_t *buf, int max) { (void)buf; (void)max; return -1; }
void plat_midi_close(void) {}
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}

#elif defined(__ANDROID__)
#include <jni.h>
static atomic_int usb_ready;
/* ADDSONGS_V1: Android's own file picker; Player.java copies the songs and hands the folder back as a drop */
int plat_add_songs(void) {
    JNIEnv *env = SDL_AndroidGetJNIEnv(); jobject a = env ? (jobject)SDL_AndroidGetActivity() : NULL;
    if (!a) return 0;
    jclass c = (*env)->GetObjectClass(env, a);
    jmethodID m = (*env)->GetMethodID(env, c, "addSongs", "()V");
    if (m) (*env)->CallVoidMethod(env, a, m);
    int ok = m && !(*env)->ExceptionCheck(env); (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, c); (*env)->DeleteLocalRef(env, a);
    return ok;
}
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_midiReady(JNIEnv *env,jclass c,jboolean ready) {
    (void)env; (void)c;
    atomic_store(&usb_ready,ready);
}
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_midiInput(JNIEnv *env,jclass c,jbyteArray a,jint offset,jint count) {
    (void)c;
    if (offset<0 || count<=0 || offset>(*env)->GetArrayLength(env,a)-count) return;
    jbyte bytes[256];
    while (count>0) {
        int n=count>256?256:count;
        (*env)->GetByteArrayRegion(env,a,offset,n,bytes);
        mq_push((const uint8_t *)bytes,n);
        offset+=n; count-=n;
    }
}
int plat_midi_open(char *name,size_t n) {
    if (!atomic_load(&usb_ready)) return 0;
    snprintf(name,n,"Android USB MIDI"); return 1;
}
int plat_midi_read(uint8_t *buf,int max) { return atomic_load(&usb_ready)?mq_pop(buf,max):-1; }
void plat_midi_close(void) { atomic_store(&g_mq_r,atomic_load(&g_mq_w)); }
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}
#elif defined(_WIN32)
/* ---- MIDI: Windows (WinMM) ------------------------------------------------------- */
static HMIDIIN g_hin;
static UINT g_ndev;
static void CALLBACK win_midi_cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h; (void)inst; (void)p2;
    if (msg == MIM_DATA) {
        uint8_t b[3] = { (uint8_t)p1, (uint8_t)(p1 >> 8), (uint8_t)(p1 >> 16) };
        int st = b[0], n = st >= 0xF8 ? 1 : (st & 0xE0) == 0xC0 ? 2 : 3;
        if (st >= 0xF0 && st < 0xF8) n = 1;
        mq_push(b, n);
    } else if (msg == MIM_CLOSE) atomic_store(&g_m_gone, 1);
}
int plat_midi_open(char *name, size_t n) {
    UINT cnt = midiInGetNumDevs();
    g_ndev = cnt;
    for (UINT i = 0; i < cnt; i++) {
        MIDIINCAPSA caps;
        if (midiInGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR || !wants(caps.szPname)) continue;
        atomic_store(&g_m_gone, 0);
        if (midiInOpen(&g_hin, i, (DWORD_PTR)win_midi_cb, 0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR) { g_hin = NULL; continue; }
        midiInStart(g_hin);
        snprintf(name, n, "%s", caps.szPname);
        return 1;
    }
    return 0;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (!g_hin) return -1;
    if (atomic_load(&g_m_gone) || midiInGetNumDevs() < g_ndev) return -1;   /* unplugged */
    return mq_pop(buf, max);
}
void plat_midi_close(void) {
    if (g_hin) { midiInStop(g_hin); midiInReset(g_hin); midiInClose(g_hin); g_hin = NULL; }
}
static HMIDIOUT g_hout;
int plat_midi_out_open(char *name, size_t n) {
    UINT cnt = midiOutGetNumDevs();
    for (UINT i = 0; i < cnt; i++) {
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        if (midiOutOpen(&g_hout, i, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            snprintf(name, n, "%s", caps.szPname);
            return 1;
        }
    }
    /* fall back to MIDI Mapper (device -1) */
    if (midiOutOpen(&g_hout, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
        snprintf(name, n, "MIDI Mapper"); return 1;
    }
    return 0;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (!g_hout) return -1;
    for (int i = 0; i < len; i++) midiOutShortMsg(g_hout, buf[i]);
    return len;
}
void plat_midi_out_close(void) {
    if (g_hout) { midiOutReset(g_hout); midiOutClose(g_hout); g_hout = NULL; }
}

#elif defined(__APPLE__)
/* ---- MIDI: macOS (CoreMIDI) ------------------------------------------------------ */
static MIDIClientRef g_mc;
static MIDIPortRef g_mp;
static int g_mopen;
static void mac_notify(const MIDINotification *m, void *ref) {
    (void)ref;
    if (m->messageID == kMIDIMsgSetupChanged) atomic_store(&g_m_gone, 1);  /* reconnect */
}
static void mac_read(const MIDIPacketList *pl, void *ref, void *src) {
    (void)ref; (void)src;
    const MIDIPacket *p = &pl->packet[0];
    for (UInt32 i = 0; i < pl->numPackets; i++) { mq_push(p->data, p->length); p = MIDIPacketNext(p); }
}
int plat_midi_open(char *name, size_t n) {
    if (!g_mc) {
        if (MIDIClientCreate(CFSTR("decks4all"), mac_notify, NULL, &g_mc) != noErr) return 0;
        if (MIDIInputPortCreate(g_mc, CFSTR("in"), mac_read, NULL, &g_mp) != noErr) return 0;
    }
    atomic_store(&g_m_gone, 0);
    int got = 0;
    ItemCount cnt = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < cnt; i++) {
        MIDIEndpointRef src = MIDIGetSource(i);
        char nm[128] = "MIDI";
        CFStringRef s = NULL;
        if (MIDIObjectGetStringProperty(src, kMIDIPropertyDisplayName, &s) == noErr && s) {
            CFStringGetCString(s, nm, sizeof nm, kCFStringEncodingUTF8); CFRelease(s);
        }
        if (!wants(nm)) continue;
        if (MIDIPortConnectSource(g_mp, src, NULL) == noErr) {
            if (!got) snprintf(name, n, "%s", nm);
            got++;
        }
    }
    g_mopen = got > 0;
    return g_mopen;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (!g_mopen || atomic_load(&g_m_gone)) return -1;
    return mq_pop(buf, max);
}
void plat_midi_close(void) {
    if (g_mopen) {
        ItemCount cnt = MIDIGetNumberOfSources();
        for (ItemCount i = 0; i < cnt; i++) MIDIPortDisconnectSource(g_mp, MIDIGetSource(i));
    }
    g_mopen = 0;
}
static MIDIEndpointRef g_mo;
int plat_midi_out_open(char *name, size_t n) {
    if (!g_mc && MIDIClientCreate(CFSTR("decks4all"), mac_notify, NULL, &g_mc) != noErr) return 0;
    if (MIDISourceCreate(g_mc, CFSTR("decks4all clock"), &g_mo) != noErr) return 0;
    snprintf(name, n, "decks4all clock");
    return 1;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (!g_mo) return -1;
    uint8_t storage[512];
    MIDIPacketList *pl = (MIDIPacketList *)storage;
    MIDIPacket *p = MIDIPacketListInit(pl);
    p = MIDIPacketListAdd(pl, sizeof storage, p, 0, len, buf);
    if (!p) return -1;
    MIDIReceived(g_mo, pl);
    return len;
}
void plat_midi_out_close(void) {
    if (g_mo) { MIDIEndpointDispose(g_mo); g_mo = 0; }
}

#elif defined(__linux__)
/* ---- MIDI: Linux (ALSA raw-MIDI device files, no libraries needed) --------------- */
static int g_mfd = -1;
int plat_midi_open(char *name, size_t n) {
    const char *forced = getenv("OD2_MIDI_DEV");
    glob_t gl; memset(&gl, 0, sizeof gl);
    const char *path = NULL;
    if (forced && *forced) path = forced;
    else if (glob("/dev/snd/midiC*D*", 0, NULL, &gl) == 0 && gl.gl_pathc > 0) path = gl.gl_pathv[0];
    int ok = 0;
    if (path) {
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            g_mfd = fd; ok = 1;
            snprintf(name, n, "%s", path);
            int card = -1; sscanf(path, "/dev/snd/midiC%d", &card);
            if (card >= 0) {                          /* friendly name from the sound card id */
                char p[64], id[96] = ""; snprintf(p, sizeof p, "/proc/asound/card%d/id", card);
                FILE *f = fopen(p, "r");
                if (f) { if (fgets(id, sizeof id, f)) { id[strcspn(id, "\n")] = 0; snprintf(name, n, "%s", id); } fclose(f); }
            }
        }
    }
    globfree(&gl);
    return ok;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (g_mfd < 0) return -1;
    ssize_t r = read(g_mfd, buf, (size_t)max);
    if (r < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (r == 0) return getenv("OD2_MIDI_DEV") ? 0 : -1;  /* EOF: device went away */
    return (int)r;
}
void plat_midi_close(void) { if (g_mfd >= 0) close(g_mfd); g_mfd = -1; }
static int g_mfd_out = -1;
int plat_midi_out_open(char *name, size_t n) {
    glob_t gl; memset(&gl, 0, sizeof gl);
    int ok = 0;
    if (glob("/dev/snd/midiC*D*", 0, NULL, &gl) == 0) {
        for (size_t i = 0; i < gl.gl_pathc && !ok; i++) {
            int fd = open(gl.gl_pathv[i], O_WRONLY | O_NONBLOCK);
            if (fd >= 0) { g_mfd_out = fd; ok = 1; snprintf(name, n, "%s", gl.gl_pathv[i]); }
        }
    }
    globfree(&gl);
    return ok;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (g_mfd_out < 0) return -1;
    ssize_t r = write(g_mfd_out, buf, (size_t)len);
    return r < 0 ? (errno == EAGAIN ? 0 : -1) : (int)r;
}
void plat_midi_out_close(void) { if (g_mfd_out >= 0) close(g_mfd_out); g_mfd_out = -1; }

#else
/* ---- MIDI: no backend on this platform ------------------------------------------- */
int  plat_midi_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_read(uint8_t *buf, int max) { (void)buf; (void)max; return -1; }
void plat_midi_close(void) {}
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}
#endif

/* ---- saved Soulseek login (SK_LOGIN_V1) ------------------------------------------- */
#if defined(_WIN32)
/* advapi32 is loaded at run time, so the build needs no extra library */
typedef struct { DWORD Flags, Type; LPWSTR TargetName, Comment; FILETIME LastWritten; DWORD CredentialBlobSize;
                 LPBYTE CredentialBlob; DWORD Persist, AttributeCount; void *Attributes; LPWSTR TargetAlias, UserName; } SkCredW;
typedef BOOL (WINAPI *SkCredWrite)(SkCredW *, DWORD);
typedef BOOL (WINAPI *SkCredRead)(LPCWSTR, DWORD, DWORD, SkCredW **);
typedef BOOL (WINAPI *SkCredDelete)(LPCWSTR, DWORD, DWORD);
typedef void (WINAPI *SkCredFree)(void *);
static HMODULE sk_adv(void) { static HMODULE h; if (!h) h = LoadLibraryA("advapi32.dll"); return h; }
static void sk_wide(const char *s, wchar_t *w, int n) { if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0; }
int plat_cred_save(const char *target, const char *file, const char *user, const char *pass) {
    (void)file;
    SkCredWrite wr = sk_adv() ? (SkCredWrite)(void (*)(void))GetProcAddress(sk_adv(), "CredWriteW") : NULL;
    if (!wr) return 0;
    wchar_t t[128], u[128]; sk_wide(target, t, 128); sk_wide(user, u, 128);
    SkCredW c; memset(&c, 0, sizeof c);
    c.Type = 1 /* CRED_TYPE_GENERIC */; c.TargetName = t; c.UserName = u; c.Persist = 2 /* LOCAL_MACHINE: this user, this PC */;
    c.CredentialBlob = (LPBYTE)pass; c.CredentialBlobSize = (DWORD)strlen(pass);   /* UTF-8 bytes */
    return wr(&c, 0) ? 1 : 0;
}
int plat_cred_load(const char *target, const char *file, char *user, size_t un, char *pass, size_t pn) {
    (void)file;
    SkCredRead rd = sk_adv() ? (SkCredRead)(void (*)(void))GetProcAddress(sk_adv(), "CredReadW") : NULL;
    SkCredFree fr = sk_adv() ? (SkCredFree)(void (*)(void))GetProcAddress(sk_adv(), "CredFree") : NULL;
    if (!rd || !fr) return 0;
    wchar_t t[128]; sk_wide(target, t, 128);
    SkCredW *c = NULL;
    if (!rd(t, 1, 0, &c) || !c) return 0;
    if (user && un) { if (!c->UserName || !WideCharToMultiByte(CP_UTF8, 0, c->UserName, -1, user, (int)un, NULL, NULL)) user[0] = 0; }
    if (pass && pn) {
        size_t k = c->CredentialBlobSize < pn - 1 ? c->CredentialBlobSize : pn - 1;
        memcpy(pass, c->CredentialBlob, k); pass[k] = 0;
    }
    if (c->CredentialBlob && c->CredentialBlobSize) SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
    fr(c);
    return 1;
}
int plat_cred_del(const char *target, const char *file) {
    (void)file;
    SkCredDelete del = sk_adv() ? (SkCredDelete)(void (*)(void))GetProcAddress(sk_adv(), "CredDeleteW") : NULL;
    if (!del) return 0;
    wchar_t t[128]; sk_wide(target, t, 128);
    return del(t, 1, 0) || GetLastError() == 1168 /* ERROR_NOT_FOUND: nothing saved */;
}
#else
#include <fcntl.h>
#include <unistd.h>
/* a two-line file (user, password), mode 0600, in the per-user data folder */
int plat_cred_save(const char *target, const char *file, const char *user, const char *pass) {
    (void)target;
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.tmp", file);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return 0;
    FILE *fp = fdopen(fd, "w"); if (!fp) { close(fd); return 0; }
    int ok = fprintf(fp, "%s\n%s\n", user, pass) > 0;
    ok = fclose(fp) == 0 && ok;
    return ok && rename(tmp, file) == 0;
}
int plat_cred_load(const char *target, const char *file, char *user, size_t un, char *pass, size_t pn) {
    (void)target;
    FILE *fp = fopen(file, "r"); if (!fp) return 0;
    char u[256] = "", p[256] = "";
    int ok = fgets(u, sizeof u, fp) != NULL; if (ok && !fgets(p, sizeof p, fp)) p[0] = 0;
    fclose(fp);
    u[strcspn(u, "\r\n")] = 0; p[strcspn(p, "\r\n")] = 0;
    if (ok && user && un) snprintf(user, un, "%s", u);
    if (ok && pass && pn) snprintf(pass, pn, "%s", p);
    memset(p, 0, sizeof p);
    return ok && u[0];
}
int plat_cred_del(const char *target, const char *file) { (void)target; return remove(file) == 0 || errno == ENOENT; }
#endif

/* ---- SK_SELFSTART_V1 background helper ------------------------------------------- */
#if defined(_WIN32)
static void sk_quote(wchar_t *cl, size_t n, const char *a) {      /* one argument, CommandLineToArgvW rules */
    wchar_t w[1100]; if (!MultiByteToWideChar(CP_UTF8, 0, a, -1, w, 1100)) w[0] = 0;
    size_t k = wcslen(cl);
    if (k && k + 1 < n) cl[k++] = L' ';
    if (k + 1 < n) cl[k++] = L'"';
    for (const wchar_t *p = w; *p && k + 3 < n; p++) {
        int bs = 0; while (p[bs] == L'\\') bs++;
        if (bs) {
            int dbl = !p[bs] || p[bs] == L'"';                       /* backslashes before a quote or the end: double them */
            for (int i = 0; i < bs * (dbl ? 2 : 1) && k + 3 < n; i++) cl[k++] = L'\\';
            p += bs - 1; continue;
        }
        if (*p == L'"') { cl[k++] = L'\\'; }
        cl[k++] = *p;
    }
    if (k + 1 < n) cl[k++] = L'"';
    cl[k] = 0;
}
int plat_spawn(const char *const *argv) {
    wchar_t cl[8192]; cl[0] = 0;
    for (int i = 0; argv[i]; i++) sk_quote(cl, 8192, argv[i]);
    STARTUPINFOW si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); memset(&pi, 0, sizeof pi); si.cb = sizeof si;
    if (!CreateProcessW(NULL, cl, NULL, NULL, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi)) return 0;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return 1;
}
#else
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
int plat_spawn(const char *const *argv) {
#ifdef __ANDROID__
    (void)argv; return 0;                             /* no helper programs on a phone */
#endif
    int fd[2]; if (pipe(fd)) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return 0; }
    if (pid == 0) {                                   /* child: a grandchild runs the helper, so no zombie */
        close(fd[0]); setsid();
        pid_t g = fork();
        if (g == 0) {
            fcntl(fd[1], F_SETFD, FD_CLOEXEC);
            int nul = open("/dev/null", O_RDWR); if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
            execvp(argv[0], (char *const *)argv);
            char bad = 1; (void)!write(fd[1], &bad, 1); _exit(127);
        }
        _exit(g < 0);
    }
    close(fd[1]);
    int st = 0; waitpid(pid, &st, 0);
    char bad = 0; ssize_t r = read(fd[0], &bad, 1); close(fd[0]);
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 && r <= 0;
}
#endif
#ifndef __ANDROID__
int plat_add_songs(void) { return 0; }
#endif

#ifdef __ANDROID__
/* APAD_V1: see main.c. b = our button codes (Player.java holds the map) */
void plat_pad_button(int b, int down); void plat_pad_axis(int a, float v); void plat_pad_here(int on);
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_padButton(JNIEnv *env,jclass c,jint b,jboolean down) { (void)env; (void)c; plat_pad_button(b,down); }
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_padAxes(JNIEnv *env,jclass c,jfloat x,jfloat y,jfloat rx,jfloat ry) { (void)env; (void)c; plat_pad_axis(0,x); plat_pad_axis(1,y); plat_pad_axis(2,rx); plat_pad_axis(3,ry); }
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_padHere(JNIEnv *env,jclass c,jboolean on) { (void)env; (void)c; plat_pad_here(on); }
#endif
