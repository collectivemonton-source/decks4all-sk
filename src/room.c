/* SPDX-License-Identifier: GPL-3.0-or-later
 * room.c -- ROOM_V1 (Monton 12-26: "la persona que trae el VR con control de Xbox, y el que trae el Ally").
 *
 * One MONOLITH hosts a room with a password, others join it, any device either way.
 * The host makes the sound, and sends it to the guests that want it (room_audio.inc). A guest keeps the same decks (waveform and grid, no audio),
 * images and layers, and runs the same engine muted, so a press shows on its own screen at
 * once and on the others one network trip later. No video travels: only what changed.
 *
 *   every control is a number (params). Each side remembers the last value both agreed on;
 *   a difference is a local change and is sent. The host has the last word: a guest ignores
 *   the host's value for a control it has just moved until the host has seen that move.
 *   decks: play state, position, loop, cues, stamped with the host's clock.
 *   big things (waveforms, images, song list) go in slices between the small ones.
 *
 * TCP 46831 for the room, UDP 46830 to find it on the same Wi-Fi. The password never
 * travels: both prove they know it (HMAC-SHA256 over two random numbers) and every message
 * after that is signed. It is not encrypted, and it is for a local network only. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET Sock;
#define NOSOCK INVALID_SOCKET
#define WOULD (WSAGetLastError() == WSAEWOULDBLOCK || WSAGetLastError() == WSAEINPROGRESS)
#define SFLAG 0
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock;
#define NOSOCK (-1)
#define closesocket close
#define WOULD (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS)
#define SFLAG MSG_NOSIGNAL
#endif
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include "od2.h"
#include "room.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RVER 1
enum { UDP_PORT = 46830, TCP_PORT = 46831, MAXC = 4, MSGMAX = 20000, INCAP = 1 << 16, OUTMAX = 1 << 21, SLICE = 12000, MAXF = 16 };

/* ---- SHA-256 / HMAC ------------------------------------------------------ */
typedef struct { uint32_t h[8]; uint8_t b[64]; uint64_t n; } Sha;
static const uint32_t K256[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void sha_block(Sha *s, const uint8_t *p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, s->h, 32);
    for (int i = 0; i < 64; i++) {
        uint32_t a = v[7] + (ROR(v[4], 6) ^ ROR(v[4], 11) ^ ROR(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K256[i] + w[i];
        uint32_t b = (ROR(v[0], 2) ^ ROR(v[0], 13) ^ ROR(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 28); v[4] += a; v[0] = a + b;
    }
    for (int i = 0; i < 8; i++) s->h[i] += v[i];
}
static void sha_init(Sha *s) { static const uint32_t H[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 }; memcpy(s->h, H, 32); s->n = 0; }
static void sha_add(Sha *s, const void *d, size_t n) {
    const uint8_t *p = d;
    while (n) { size_t o = s->n & 63, k = 64 - o < n ? 64 - o : n; memcpy(s->b + o, p, k); s->n += k; p += k; n -= k; if (!(s->n & 63)) sha_block(s, s->b); }
}
static void sha_end(Sha *s, uint8_t out[32]) {
    uint64_t bits = s->n * 8; uint8_t c = 0x80; sha_add(s, &c, 1); c = 0; while ((s->n & 63) != 56) sha_add(s, &c, 1);
    uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_add(s, l, 8); for (int i = 0; i < 32; i++) out[i] = (uint8_t)(s->h[i / 4] >> (24 - 8 * (i & 3)));
}
typedef struct { const void *p; size_t n; } Part;
static void hmac(const uint8_t key[32], const Part *q, int nq, uint8_t out[32]) {
    uint8_t pad[64]; Sha s;
    for (int i = 0; i < 64; i++) pad[i] = (uint8_t)((i < 32 ? key[i] : 0) ^ 0x36);
    sha_init(&s); sha_add(&s, pad, 64); for (int i = 0; i < nq; i++) sha_add(&s, q[i].p, q[i].n);
    sha_end(&s, out);
    for (int i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
    sha_init(&s); sha_add(&s, pad, 64); sha_add(&s, out, 32); sha_end(&s, out);
}
static void pass_key(const char *pass, uint8_t k[32]) {      /* slow on purpose: a listener cannot try passwords quickly */
    Sha s; sha_init(&s); sha_add(&s, "MONOLITH ROOM 1", 15); sha_add(&s, pass, strlen(pass)); sha_end(&s, k);
    for (int i = 0; i < 20000; i++) { sha_init(&s); sha_add(&s, k, 32); sha_add(&s, pass, strlen(pass)); sha_end(&s, k); }
}
static int same_bytes(const uint8_t *a, const uint8_t *b, int n) { int d = 0; for (int i = 0; i < n; i++) d |= a[i] ^ b[i]; return !d; }
static int rand_bytes(uint8_t *b, int n) {
#ifdef _WIN32
    typedef BOOLEAN (WINAPI *Gen)(PVOID, ULONG); static Gen g;
    if (!g) { HMODULE m = LoadLibraryA("advapi32.dll"); if (m) g = (Gen)(void *)GetProcAddress(m, "SystemFunction036"); }
    return g && g(b, (ULONG)n);
#else
    FILE *f = fopen("/dev/urandom", "rb"); if (!f) return 0; int ok = fread(b, 1, n, f) == (size_t)n; fclose(f); return ok;
#endif
}

/* ---- connections --------------------------------------------------------- */
enum { M_HELLO = 1, M_CHAL, M_PROOF, M_OK, M_NO, M_PARAM, M_DECK, M_POS, M_TRACK, M_WAVE, M_IMGS, M_IMG, M_LAYERS, M_CLIP, M_STICK, M_FOCUS, M_PING, M_PONG, M_LIB, M_LOAD, M_CMD, M_SAY };
enum { C_NONE, C_CONNECT, C_HELLO, C_PROOF, C_IN };
typedef struct {
    Sock s; int st; double at, heard; char name[32];
    uint8_t nc[16], nh[16], key[32]; uint32_t txn, rxn;
    uint8_t *in; int nin; uint8_t *out; int nout, cap;
    uint32_t ack, acked;                    /* host: last change seen from this guest / last one told */
    int img, ioff, woff[2], lib;            /* slices still to send */
    float jog[2], fx[2][2]; RoomFocus focus;
} Conn;
static Conn g_c[MAXC];
static struct {
    int role, port; Sock udp, tcp; char pass[16], name[32], err[80]; uint8_t pk[32]; int fails; double fail_at, who, sweep, ping_at;
    double off, rtt; int have_clock;        /* host clock = ours + off */
    uint32_t seq;
    struct { struct sockaddr_in a; char name[32]; int people; double at; } f[MAXF]; int nf;
#ifdef _WIN32
    int wsa;
#endif
} R0 = { .udp = NOSOCK, .tcp = NOSOCK };
#define RM R0
int room_role(void) { return RM.role; }
int room_guest(void) { return RM.role == ROOM_GUEST; }
const char *room_pass(void) { return RM.pass; }
const char *room_error(void) { return RM.err; }
int room_ping(void) { return RM.have_clock ? (int)lround(RM.rtt * 1000) : -1; }
int room_people(void) { int n = 0; for (int i = 0; i < MAXC; i++) n += g_c[i].st == C_IN; return n; }
const char *room_person(int k) { for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN && !k--) return g_c[i].name; return ""; }
void room_lib_changed(void) { for (int i = 0; i < MAXC; i++) g_c[i].lib = 0; }
static double hclock(void) { return now_seconds() + (RM.role == ROOM_GUEST ? RM.off : 0); }
static int clean_name(char *d, const void *s) {            /* names come from the network: plain text only */
    memcpy(d, s, 31); d[31] = 0; for (char *p = d; *p; p++) if ((unsigned char)*p < 32 || (unsigned char)*p > 126) *p = '?';
    return d[0] != 0;
}
const char *room_name(void) {
    if (!RM.name[0]) {
        char n[128] = "";
#ifdef __ANDROID__
        __system_property_get("ro.product.model", n);
#else
        gethostname(n, sizeof n - 1);
#endif
        char *p = getenv("OD2_ROOM_NAME"); snprintf(RM.name, sizeof RM.name, "%.31s", p && *p ? p : n[0] ? n : "MONOLITH");
        char t[32]; memcpy(t, RM.name, 32); clean_name(RM.name, t);
        for (char *q = RM.name; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
    }
    return RM.name;
}
static int nonblock(Sock s) {
#ifdef _WIN32
    u_long f = 1; return ioctlsocket(s, FIONBIO, &f) == 0;
#else
    return fcntl(s, F_SETFL, O_NONBLOCK) == 0;
#endif
}
static int net_up(void) {
#ifdef _WIN32
    WSADATA d; if (!RM.wsa && WSAStartup(MAKEWORD(2, 2), &d)) return 0; RM.wsa = 1;
#endif
    return 1;
}
static void conn_free(Conn *c) { if (c->st != C_NONE) closesocket(c->s); free(c->in); free(c->out); memset(c, 0, sizeof *c); c->s = NOSOCK; }
static void conn_init(Conn *c, Sock s, int st) {
    memset(c, 0, sizeof *c); c->s = s; c->st = st; c->at = c->heard = now_seconds(); c->focus.kind = -1; c->in = malloc(INCAP);
    int one = 1; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one); nonblock(s);
}
static void flush_out(Conn *c) {
    while (c->nout > 0) {
        int n = (int)send(c->s, (const char *)c->out, c->nout, SFLAG);
        if (n <= 0) { if (!WOULD) c->st = c->st == C_NONE ? C_NONE : -c->st; return; }
        c->nout -= n; memmove(c->out, c->out + n, c->nout);
    }
}
/* [u16 length of the rest][type][payload][8 bytes of signature, once inside] */
static void put(Conn *c, int type, const void *p, int n) {
    if (c->st <= 0 || n < 0 || n > MSGMAX) return;
    int sig = c->st == C_IN ? 8 : 0, tot = 1 + n + sig;
    if (c->nout + tot + 2 > c->cap) { int k = c->cap ? c->cap : 1 << 14; while (k < c->nout + tot + 2) k *= 2; uint8_t *b = k <= OUTMAX ? realloc(c->out, k) : NULL; if (!b) { c->st = -c->st; return; } c->out = b; c->cap = k; }
    uint8_t *o = c->out + c->nout, t = (uint8_t)type; o[0] = (uint8_t)tot; o[1] = (uint8_t)(tot >> 8); o[2] = t; if (n) memcpy(o + 3, p, n);
    if (sig) { uint8_t m[32], dir = RM.role == ROOM_HOST; uint32_t k = c->txn++; hmac(c->key, (Part[]){ { &dir, 1 }, { &k, 4 }, { o + 2, (size_t)n + 1 } }, 3, m); memcpy(o + 3 + n, m, 8); }
    c->nout += tot + 2;
}
static void put_all(int type, const void *p, int n, const Conn *but) { for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN && &g_c[i] != but) put(&g_c[i], type, p, n); }

#include "room_audio.inc"

/* ---- params: every control as a number ----------------------------------- */
enum { D_VOL, D_EQ, D_KILL = D_EQ + 3, D_TRIM = D_KILL + 3, D_FILT, D_TEMPO, D_RANGE, D_KEYLOCK, D_HPF, D_SYNC, D_KEYSHIFT, D_LOOPB, D_FXT, D_STEMM = D_FXT + 2, D_N = D_STEMM + NSTEMS };
enum { P_DECK, P_XF = P_DECK + 2 * D_N, P_QUANT, P_AUTOIMG, P_IDX, P_AUTOMIX = P_IDX + 2, P_FX, P_FXMODE = P_FX + MO_N, P_WANT = P_FXMODE + MO_N, P_AUTOF = P_WANT + 24, P_STRIP = P_AUTOF + 3, P_KEY = P_STRIP + 13, P_SOUND = P_KEY + 4 };
static const char *STRIP[6] = { "level", "gain", "hi", "mid", "low", "filter" };
static const char *SOUND[] = { "level", "decay", "tune", "drive", "wave", "detune", "sub", "filter", "cutoff", "reso", "env", "attack", "lfo", "shape", "target", "rate", "depth",
        "drv", "tone", "crush", "bits", "hold", "delay", "time", "feedback", "mix", "reverb", "size", "wet" };
#define NSOUND ((int)(sizeof SOUND / sizeof *SOUND))
#define NP (P_SOUND + 8 * 29)
_Static_assert(sizeof SOUND / sizeof *SOUND == 29, "NP counts the sounds");
static float g_last[NP], g_stash[NP]; static uint32_t g_mine[NP]; static float g_automix;
int room_automix(void) { return g_automix > .5f; }
static const char *pid(int i, char *b, size_t n) {
    if (i >= P_SOUND) { i -= P_SOUND; int t = i / NSOUND; snprintf(b, n, "%c.%c.%s", t < 4 ? 'L' : 'R', 'A' + t % 4, SOUND[i % NSOUND]); }
    else if (i - P_STRIP == 12) snprintf(b, n, "808.level");
    else snprintf(b, n, "%c.%s", i - P_STRIP < 6 ? 'L' : 'R', STRIP[(i - P_STRIP) % 6]);
    return b;
}
static float pget(int i) {
    char id[32];
    if (i < P_XF) {
        const Deck *d = &g_eng.deck[i / D_N]; int q = i % D_N;
        if (q >= D_STEMM) return (float)d->stem_mute[q - D_STEMM];
        if (q >= D_FXT) return (float)g_eng.fx_type[d->id][q - D_FXT];
        if (q >= D_EQ && q < D_KILL) return d->eq[q - D_EQ];
        if (q >= D_KILL && q < D_TRIM) return (float)d->eq_kill[q - D_KILL];
        switch (q) { case D_VOL: return d->volume; case D_TRIM: return d->trim_db; case D_FILT: return g_ui.touch_filter[d->id]; case D_TEMPO: return (float)d->tempo; case D_RANGE: return (float)d->range;
        case D_KEYLOCK: return (float)d->keylock; case D_HPF: return (float)d->hpf_lock; case D_SYNC: return (float)d->sync; case D_KEYSHIFT: return (float)d->key_shift; case D_LOOPB: return d->loop_beats; }
        return 0;
    }
    if (i >= P_KEY && i < P_SOUND) return (float)(i - P_KEY < 2 ? groove_key(i - P_KEY) : groove_scale(i - P_KEY - 2));
    if (i >= P_STRIP) return groove_param_get(pid(i, id, sizeof id));
    if (i >= P_AUTOF) return (float)groove_auto_on(i - P_AUTOF);
    if (i >= P_WANT) { int g = (i - P_WANT) / 8, t = (i - P_WANT) % 8, w = groove_queued_g(g, t); return (float)(w != -2 ? w : groove_playing_g(g, t)); }     /* what will sound */
    if (i >= P_FXMODE) return g_mono.lock[i - P_FXMODE] ? 2.f : g_mono.held[i - P_FXMODE] ? 1.f : 0.f;
    if (i >= P_FX) return g_mono.lock[i - P_FX] || g_mono.held[i - P_FX] ? g_mono.ovr[i - P_FX] : -1.f;
    switch (i) { case P_XF: return g_eng.xfade; case P_QUANT: return (float)g_eng.quantize; case P_AUTOIMG: return (float)mono_auto(); case P_AUTOMIX: return RM.role == ROOM_HOST ? (float)automix_on() : g_automix; }
    return (float)mono_room_idx(i - P_IDX);
}
static float lim(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void pset(int i, float v) {                          /* values come from the network: every one is limited */
    char id[32]; if (!isfinite(v)) return;
    if (i < P_XF) {
        Deck *d = &g_eng.deck[i / D_N]; int q = i % D_N, b = v > .5f;
        if (q >= D_STEMM) { d->stem_mute[q - D_STEMM] = b; return; }
        if (q >= D_FXT) { g_eng.fx_type[d->id][q - D_FXT] = (int)lim(v, 0, NFX - 1); return; }
        if (q >= D_EQ && q < D_KILL) { d->eq[q - D_EQ] = lim(v, 0, 1); return; }
        if (q >= D_KILL && q < D_TRIM) { d->eq_kill[q - D_KILL] = b; return; }
        switch (q) { case D_VOL: d->volume = lim(v, 0, 1); break; case D_TRIM: deck_trim(d, lim(v, -12, 12)); break; case D_FILT: g_ui.touch_filter[d->id] = lim(v, -1, 1); break;
        case D_TEMPO: engine_lock(); d->tempo = lim(v, -.5f, .5f); engine_unlock(); break; case D_RANGE: d->range = lim(v, .04f, .5f); break;
        case D_KEYLOCK: d->keylock = b; break; case D_HPF: d->hpf_lock = b; break; case D_SYNC: d->sync = b; break; case D_KEYSHIFT: d->key_shift = (int)lroundf(lim(v, -12, 12)); break; case D_LOOPB: d->loop_beats = lim(v, 1 / 32.f, 64); break; }
        return;
    }
    if (i >= P_KEY && i < P_SOUND) { if (i - P_KEY < 2) groove_key_set(i - P_KEY, (int)lim(v, 0, 11)); else groove_scale_set(i - P_KEY - 2, (int)lim(v, 0, groove_scales() - 1)); return; }
    if (i >= P_STRIP) { groove_param_set(pid(i, id, sizeof id), v); return; }
    if (i >= P_AUTOF) { if (RM.role == ROOM_HOST) groove_auto_g(i - P_AUTOF, v > .5f); else groove_room_auto(i - P_AUTOF, v > .5f); return; }
    if (i >= P_WANT) { int c = (int)lim(v, -1, 7); if (c != (int)pget(i)) groove_launch_g((i - P_WANT) / 8, (i - P_WANT) % 8, c); return; }
    if (i >= P_FXMODE) { int k = i - P_FXMODE, m = (int)lim(v, 0, 2); if (!m && g_mono.held[k]) g_mono.rel_at[k] = now_seconds(); if (m) g_mono.rel_at[k] = 0; g_mono.lock[k] = m == 2; g_mono.held[k] = m == 1; return; }
    if (i >= P_FX) { if (v >= 0) g_mono.ovr[i - P_FX] = lim(v, 0, 1); return; }
    switch (i) { case P_XF: g_eng.xfade = lim(v, 0, 1); return; case P_QUANT: g_eng.quantize = v > .5f; return; case P_AUTOIMG: mono_room_auto_set(v > .5f); return; case P_AUTOMIX: g_automix = v; return; }
    mono_room_idx_set(i - P_IDX, (int)lim(v, 0, 127));
}
typedef struct { uint8_t b[MSGMAX]; int n; } Buf;
static void bput(Buf *b, const void *p, int n) { if (b->n + n <= MSGMAX) { memcpy(b->b + b->n, p, n); b->n += n; } }
static void bparam(Buf *b, int i, float v) { uint16_t k = (uint16_t)i; bput(b, &k, 2); bput(b, &v, 4); }
static void params_tick(int all) {                          /* sounds of the instruments are looked at in turns */
    static int slow; static Buf b; b.n = 0; uint32_t zero = 0; bput(&b, &zero, 4);
    int s0 = P_SOUND + slow, s1 = s0 + 29; slow = (slow + 29) % (NP - P_SOUND);
    for (int i = 0; i < NP; i++) {
        if (!all && i >= P_SOUND && (i < s0 || i >= s1)) continue;
        float v = pget(i); if (fabsf(v - g_last[i]) <= 1e-5f) continue;
        g_last[i] = v; if (RM.role == ROOM_GUEST) { if (i == P_AUTOMIX) continue; g_mine[i] = RM.seq + 1; }
        bparam(&b, i, v);
    }
    if (RM.role == ROOM_GUEST) { if (b.n > 4) { RM.seq++; memcpy(b.b, &RM.seq, 4); put_all(M_PARAM, b.b, b.n, NULL); } return; }
    for (int i = 0; i < MAXC; i++) { Conn *c = &g_c[i]; if (c->st != C_IN || (b.n == 4 && c->ack == c->acked)) continue; memcpy(b.b, &c->ack, 4); c->acked = c->ack; put(c, M_PARAM, b.b, b.n); }
}
static void params_in(Conn *c, const uint8_t *p, int n) {
    uint32_t seq; if (n < 4) return; memcpy(&seq, p, 4);
    static Buf o; o.n = 0; uint32_t z = 0; bput(&o, &z, 4);
    if (RM.role == ROOM_HOST) c->ack = seq; else c->acked = seq;
    for (int k = 4; k + 6 <= n; k += 6) {
        uint16_t i; float v; memcpy(&i, p + k, 2); memcpy(&v, p + k + 2, 4); if (i >= NP) continue;
        if (RM.role == ROOM_GUEST && (int32_t)(g_mine[i] - seq) > 0) continue;      /* our own newer move is still on its way */
        if (RM.role == ROOM_HOST && i == P_AUTOMIX) continue;
        pset(i, v); g_last[i] = pget(i); bparam(&o, i, g_last[i]);
    }
    if (RM.role == ROOM_HOST && o.n > 4) for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN && &g_c[i] != c) { memcpy(o.b, &g_c[i].ack, 4); g_c[i].acked = g_c[i].ack; put(&g_c[i], M_PARAM, o.b, o.n); }
}

/* ---- decks ---------------------------------------------------------------- */
typedef struct { int32_t k; uint32_t rev, seq; int32_t flags; double t, pos, ls, le, cue, hot[4]; } DeckMsg;
typedef struct { int32_t k; uint32_t rev; char title[128], artist[128], key[16]; double dur, bpm, first, start, dcue; float gain; int32_t key_det, analysed, done; } TrackMsg;
static struct { const Track *t; char path[256]; uint32_t rev; TrackMsg m; double meta_at; int cols; DeckMsg last; int jumps; double pos, at; uint32_t mine; } g_dk[2];
static int16_t *g_zero;                                      /* the silence a guest's decks play */
static DeckMsg deck_now(int k) {
    const Deck *d = &g_eng.deck[k]; double r = d->track ? d->track->rate : 1; DeckMsg m; memset(&m, 0, sizeof m);
    engine_lock();
    m.k = k; m.rev = g_dk[k].rev; m.flags = (d->playing != 0) | (d->cue_preview != 0) << 1 | (d->play_wait != 0) << 2 | (d->loop_on != 0) << 3 | (d->reverse != 0) << 4 | (d->slip != 0) << 5;
    m.pos = d->pos / r; m.ls = d->loop_start / r; m.le = d->loop_end / r; m.cue = d->cue / r; for (int i = 0; i < 4; i++) m.hot[i] = d->hot[i] < 0 ? -1 : d->hot[i] / r;
    engine_unlock(); m.t = hclock(); return m;
}
static int deck_same(const DeckMsg *a, const DeckMsg *b) {
    if (a->flags != b->flags || a->rev != b->rev || fabs(a->cue - b->cue) > .001 || ((a->flags & 8) && (fabs(a->ls - b->ls) > .001 || fabs(a->le - b->le) > .001))) return 0;
    for (int i = 0; i < 4; i++) if (fabs(a->hot[i] - b->hot[i]) > .001) return 0;
    return 1;
}
static void deck_mark(int k) { g_dk[k].last = deck_now(k); g_dk[k].jumps = atomic_load(&g_eng.deck[k].jumps); g_dk[k].pos = g_dk[k].last.pos; g_dk[k].at = now_seconds(); }
static void decks_tick(double now) {
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k]; if (!d->track || !g_dk[k].rev) continue;
        DeckMsg m = deck_now(k); int j = atomic_load(&d->jumps), moved = 0;
        if (j != g_dk[k].jumps) {                            /* a jump that is not just the loop coming round */
            double e = m.pos - (g_dk[k].pos + (m.flags & 1 ? (now - g_dk[k].at) * (1 + d->tempo) : 0));
            moved = fabs(e) > .06 && !((m.flags & 8) && fabs(fabs(e) - (m.le - m.ls)) < .08);
        }
        g_dk[k].jumps = j; g_dk[k].pos = m.pos; g_dk[k].at = now;
        if (deck_same(&m, &g_dk[k].last) && !moved) continue;
        g_dk[k].last = m;
        if (RM.role == ROOM_GUEST) { m.seq = ++RM.seq; g_dk[k].mine = m.seq; }
        put_all(M_DECK, &m, sizeof m, NULL);
    }
    static double at; if (RM.role != ROOM_HOST || now - at < .2) return; at = now;
    DeckMsg p[2] = { deck_now(0), deck_now(1) }; put_all(M_POS, p, sizeof p, NULL);
}
static int deck_bad(const DeckMsg *m) { const double *v = &m->t; for (int i = 0; i < 9; i++) if (!isfinite(v[i]) || fabs(v[i]) > 1e9) return 1; return m->k < 0 || m->k > 1; }
static double deck_there(const DeckMsg *m) {                 /* where that deck is now */
    double age = hclock() - m->t; if (age < 0) age = 0; if (age > 1) age = 1;
    double p = m->pos + (m->flags & 1 ? age * (1 + g_eng.deck[m->k].tempo) : 0);
    if ((m->flags & 8) && m->le > m->ls + .005 && m->pos <= m->le) while (p >= m->le) p -= m->le - m->ls;
    return p;
}
static void deck_in(Conn *c, const uint8_t *b, int n) {
    DeckMsg m; if (n != sizeof m) return; memcpy(&m, b, n); if (deck_bad(&m)) return;
    int k = m.k; Deck *d = &g_eng.deck[k];
    if (RM.role == ROOM_HOST) c->ack = m.seq;
    if (!d->track || m.rev != g_dk[k].rev) return;
    if (RM.role == ROOM_GUEST && (int32_t)(g_dk[k].mine - c->acked) > 0) return;
    deck_room_apply(d, m.flags, deck_there(&m), m.ls, m.le, m.cue, m.hot, !(m.flags & 1));
    deck_mark(k);
    if (RM.role == ROOM_HOST) { DeckMsg o = deck_now(k); put_all(M_DECK, &o, sizeof o, c); }
}
static void pos_in(Conn *c, const uint8_t *b, int n) {
    DeckMsg m[2]; if (n != sizeof m || RM.role != ROOM_GUEST) return; memcpy(m, b, n);
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k]; if (deck_bad(&m[k]) || m[k].k != k || !d->track || m[k].rev != g_dk[k].rev || (int32_t)(g_dk[k].mine - c->acked) > 0) continue;
        int now = (d->playing != 0) | (d->loop_on != 0) << 3;
        if (now != (m[k].flags & 9)) deck_room_apply(d, m[k].flags, deck_there(&m[k]), m[k].ls, m[k].le, m[k].cue, m[k].hot, 1);   /* the host is right */
        else if (now & 1) deck_room_nudge(d, deck_there(&m[k])); else continue;
        deck_mark(k);
    }
}
static TrackMsg track_msg(int k) {
    const Track *t = g_eng.deck[k].track; TrackMsg m; memset(&m, 0, sizeof m); m.k = k; m.rev = g_dk[k].rev; if (!t) return m;
    snprintf(m.title, sizeof m.title, "%s", t->title); snprintf(m.artist, sizeof m.artist, "%s", t->artist); snprintf(m.key, sizeof m.key, "%s", t->key);
    m.done = atomic_load(&((Track *)t)->decode_state) == 1; m.dur = m.done ? (double)t->total_frames / t->rate : t->cached_dur; m.analysed = atomic_load(&((Track *)t)->analysed) == 1;
    if (m.analysed) { m.bpm = t->bpm; m.first = t->first_beat; m.start = t->audio_start; m.dcue = t->default_cue; }
    m.gain = t->wave_gain; m.key_det = t->key_det; return m;
}
static void tracks_tick(double now) {                        /* host */
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k]; const Track *t = d->track;
        if (t != g_dk[k].t || (t && strncmp(t->path, g_dk[k].path, sizeof g_dk[k].path - 1))) {
            g_dk[k].t = t; snprintf(g_dk[k].path, sizeof g_dk[k].path, "%s", t ? t->path : ""); g_dk[k].rev++;
            for (int i = 0; i < MAXC; i++) g_c[i].woff[k] = 0;
            g_dk[k].m = track_msg(k); put_all(M_TRACK, &g_dk[k].m, sizeof(TrackMsg), NULL); deck_mark(k); g_dk[k].last.flags = -1;
        } else if (t && now - g_dk[k].meta_at > .25) {
            g_dk[k].meta_at = now; TrackMsg m = track_msg(k);
            if (memcmp(&m, &g_dk[k].m, sizeof m)) { g_dk[k].m = m; put_all(M_TRACK, &m, sizeof m, NULL); }
        }
    }
}
static void track_in(const uint8_t *b, int n) {              /* guest: a track with everything but the sound */
    TrackMsg m; if (n != sizeof m) return; memcpy(&m, b, n);
    if (m.k < 0 || m.k > 1 || !isfinite(m.dur) || m.dur < 0 || m.dur > 60 * 45 || !isfinite(m.bpm) || m.bpm < 0 || m.bpm > 1000 || !isfinite(m.first) || !isfinite(m.start) || !isfinite(m.dcue) || !isfinite(m.gain)) return;
    m.title[127] = m.artist[127] = m.key[15] = 0;
    Deck *d = &g_eng.deck[m.k]; Track *t = d->track;
    if (m.rev != g_dk[m.k].rev || !t) {
        float keep[D_N]; for (int i = 0; i < D_N; i++) keep[i] = pget(m.k * D_N + i);
        t = m.title[0] || m.dur > 0 || m.done ? calloc(1, sizeof *t) : NULL;
        if (t && !(t->wave = calloc(MAX_WAVE_COLS, NBANDS))) { free(t); t = NULL; }
        if (t) {
            if (!g_zero) g_zero = calloc(CHUNK_FRAMES * 2, sizeof *g_zero);
            snprintf(t->path, sizeof t->path, "room:%u", m.rev); t->rate = g_eng.rate; t->wave_gain = 1; t->key_det = -1; atomic_store(&t->refs, 1);
            for (int i = 0; i < MAX_CHUNKS && g_zero; i++) t->chunk[i] = g_zero;
        }
        deck_load(d, t); g_dk[m.k].rev = m.rev; g_dk[m.k].mine = 0;
        for (int i = 0; i < D_N; i++) { pset(m.k * D_N + i, keep[i]); g_last[m.k * D_N + i] = pget(m.k * D_N + i); }
        deck_mark(m.k); if (!t) return;
    }
    engine_lock();
    snprintf(t->title, sizeof t->title, "%s", m.title); snprintf(t->artist, sizeof t->artist, "%s", m.artist); snprintf(t->key, sizeof t->key, "%s", m.key);
    t->key_det = m.key_det >= -1 && m.key_det < 24 ? m.key_det : -1; t->wave_gain = m.gain; t->bpm = m.bpm; t->first_beat = m.first; t->audio_start = m.start; t->default_cue = m.dcue;
    double dur = m.dur > 0 ? m.dur : 60 * 20; int64_t f = (int64_t)(dur * t->rate), top = (int64_t)(MAX_CHUNKS - 1) << CHUNK_SHIFT; if (f > top) f = top;
    t->total_frames = f; atomic_store(&t->frames_ready, f); atomic_store(&t->decode_state, 1); atomic_store(&t->analysed, m.analysed && m.bpm > 0);
    engine_unlock();
}
typedef struct { int32_t k; uint32_t rev; int32_t off, n; } Slice;
static void wave_in(const uint8_t *b, int n) {
    Slice s; if (n < (int)sizeof s) return; memcpy(&s, b, sizeof s); if (s.k < 0 || s.k > 1) return;
    Track *t = g_eng.deck[s.k].track;
    if (!t || strncmp(t->path, "room:", 5) || s.rev != g_dk[s.k].rev || s.off < 0 || s.n < 0 || s.n > MAX_WAVE_COLS || s.off > MAX_WAVE_COLS - s.n || n != (int)sizeof s + s.n * NBANDS) return;
    memcpy(t->wave + s.off * NBANDS, b + sizeof s, s.n * NBANDS); if (s.off + s.n > atomic_load(&t->wave_cols)) atomic_store(&t->wave_cols, s.off + s.n);
}

/* ---- images, layers, clips, songs ----------------------------------------- */
enum { IW = 384, IH = 216, IB = IW * IH * 2 };
static uint32_t *g_im[128]; static int g_nim, g_imgot; static unsigned g_isig, g_lsig, g_csig[192]; static uint32_t g_lmine; static int g_nlib;
static uint8_t g_lstash[4096]; static int g_nstash;
static void images_drop(void) { for (int i = 0; i < 128; i++) { free(g_im[i]); g_im[i] = NULL; } g_nim = g_imgot = 0; }
static void imgs_in(const uint8_t *b, int n) { int32_t k; if (n != 4) return; memcpy(&k, b, 4); mono_busy(1); mono_room_images(NULL, 0); images_drop(); mono_busy(0); if (k > 0 && k <= 128) g_nim = k; }
static void img_in(const uint8_t *b, int n) {
    Slice s; if (n < (int)sizeof s) return; memcpy(&s, b, sizeof s);
    if (s.k < 0 || s.k >= g_nim || s.off < 0 || s.n < 0 || s.n > SLICE || (s.off & 1) || (s.n & 1) || s.off > IB - s.n || n != (int)sizeof s + s.n) return;
    if (!g_im[s.k] && !(g_im[s.k] = calloc(IW * IH, 4))) return;
    for (int i = 0; i < s.n; i += 2) { unsigned v = b[sizeof s + i] | b[sizeof s + i + 1] << 8, r = v >> 11, g = v >> 5 & 63, bl = v & 31; g_im[s.k][(s.off + i) / 2] = 0xff000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (bl << 3 | bl >> 2); }
    if (s.off + s.n == IB) g_imgot++;
    if (g_imgot == g_nim) { mono_busy(1); mono_room_images(g_im, g_nim); mono_busy(0); g_imgot++; }
}
static void slices(Conn *c) {                                /* host: a little of the big things, only while the line is clear */
    static uint8_t b[sizeof(Slice) + SLICE + 64];
    for (int turn = 0; turn < 3 && c->nout < 24000; turn++) {
        int k = -1;
        for (int i = 0; i < 2 && k < 0; i++) { Track *t = g_eng.deck[i].track; if (t && t == g_dk[i].t && t->wave && atomic_load(&t->wave_cols) > c->woff[i]) k = i; }
        if (k >= 0) {
            Track *t = g_eng.deck[k].track; int left = atomic_load(&t->wave_cols) - c->woff[k]; Slice s = { k, g_dk[k].rev, c->woff[k], left > SLICE / NBANDS ? SLICE / NBANDS : left };
            memcpy(b, &s, sizeof s); memcpy(b + sizeof s, t->wave + s.off * NBANDS, s.n * NBANDS); put(c, M_WAVE, b, (int)sizeof s + s.n * NBANDS); c->woff[k] += s.n; continue;
        }
        int ni = mono_room_nimg();
        if (c->img < ni) {
            const uint32_t *p = mono_room_px(c->img); Slice s = { c->img, 0, c->ioff, IB - c->ioff > SLICE ? SLICE : IB - c->ioff }; memcpy(b, &s, sizeof s);
            for (int i = 0; i < s.n; i += 2) { uint32_t q = p[(s.off + i) / 2]; unsigned v = (q >> 19 & 31) << 11 | (q >> 10 & 63) << 5 | (q >> 3 & 31); b[sizeof s + i] = (uint8_t)v; b[sizeof s + i + 1] = (uint8_t)(v >> 8); }
            put(c, M_IMG, b, (int)sizeof s + s.n); c->ioff += s.n; if (c->ioff >= IB) { c->ioff = 0; c->img++; } continue;
        }
        if (mono_sx_ready()) {
            const char *pa, *di, *su; int32_t first = c->lib; int o = 4; memcpy(b, &first, 4);
            while (c->lib < 5000 && mono_sx_get(c->lib, &pa, &di, &su)) { int a = (int)strlen(di), z = (int)strlen(su); if (a > 199) a = 199; if (z > 99) z = 99; if (o + a + z + 2 > SLICE) break; memcpy(b + o, di, a); o += a; b[o++] = 0; memcpy(b + o, su, z); o += z; b[o++] = 0; c->lib++; }
            if (c->lib > first) { put(c, M_LIB, b, o); continue; }
        }
        return;
    }
}
static void lib_in(const uint8_t *b, int n) {
    int32_t i; if (n < 6 || b[n - 1]) return; memcpy(&i, b, 4); if (!i && g_nlib) { mono_sx_room(1); g_nlib = 0; } if (i != g_nlib) return;
    for (int o = 4; o < n; ) { const char *d = (const char *)b + o; o += (int)strlen(d) + 1; if (o >= n) return; const char *s = (const char *)b + o; o += (int)strlen(s) + 1; mono_sx_room_add(g_nlib++, d, s); }
}
static void rest_tick(int all) {
    static uint8_t b[MSGMAX]; unsigned s = mono_st_sig();
    if (s != g_lsig) { g_lsig = s; uint32_t q = 0; if (RM.role == ROOM_GUEST) q = g_lmine = ++RM.seq; memcpy(b, &q, 4); int n = mono_st_pack(b + 4, 4096); put_all(M_LAYERS, b, n + 4, NULL); }
    static int at; for (int i = 0; i < (all ? 192 : 8); i++, at = (at + 1) % 192) {
        unsigned h = groove_room_hash(at / 64, at / 8 % 8, at % 8); if (h == g_csig[at]) continue;
        g_csig[at] = h; int n = groove_room_pack(at / 64, at / 8 % 8, at % 8, b, MSGMAX); if (n > 0) put_all(M_CLIP, b, n, NULL);
    }
}
static void layers_in(Conn *c, const uint8_t *b, int n) {
    uint32_t q; if (n < 4 || n > 4100) return; memcpy(&q, b, 4);
    if (RM.role == ROOM_HOST) c->ack = q; else if ((int32_t)(g_lmine - c->acked) > 0) return;
    mono_busy(1); mono_st_unpack(b + 4, n - 4); mono_busy(0); g_lsig = mono_st_sig();
    if (RM.role == ROOM_HOST) put_all(M_LAYERS, b, n, c);
}
static void clip_in(Conn *c, const uint8_t *b, int n) {
    if (n < 5 || b[0] > 2 || b[1] > 7 || b[2] > 7) return;
    groove_room_unpack(b, n); int i = b[0] * 64 + b[1] * 8 + b[2]; g_csig[i] = groove_room_hash(b[0], b[1], b[2]); if (RM.role == ROOM_HOST) put_all(M_CLIP, b, n, c);
}

/* ---- sticks and what each one touches -------------------------------------- */
typedef struct { float jog[2], fx[2][2]; } Stick; static Stick g_me, g_sent; static RoomFocus g_fme, g_fsent;
void room_sticks(int k, float *jog, float fx[2]) {
    if (RM.role != ROOM_HOST && RM.role != ROOM_GUEST) return;
    g_me.jog[k] = *jog; g_me.fx[k][0] = fx[0]; g_me.fx[k][1] = fx[1];
    for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN) { if (fabsf(g_c[i].jog[k]) > fabsf(*jog)) *jog = g_c[i].jog[k]; for (int s = 0; s < 2; s++) if (g_c[i].fx[k][s] > fx[s]) fx[s] = g_c[i].fx[k][s]; }
}
void room_focus_set(const RoomFocus *f) { g_fme = *f; }
const RoomFocus *room_focus(int k) { for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN && !k--) return &g_c[i].focus; return NULL; }
static void sticks_tick(void) {
    if (memcmp(&g_me, &g_sent, sizeof g_me)) {
        g_sent = g_me;
        for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN) { Stick s = g_me;       /* with several guests the host passes on the strongest hand */
            if (RM.role == ROOM_HOST) for (int j = 0; j < MAXC; j++) if (j != i && g_c[j].st == C_IN) for (int k = 0; k < 2; k++) { if (fabsf(g_c[j].jog[k]) > fabsf(s.jog[k])) s.jog[k] = g_c[j].jog[k]; for (int q = 0; q < 2; q++) if (g_c[j].fx[k][q] > s.fx[k][q]) s.fx[k][q] = g_c[j].fx[k][q]; }
            put(&g_c[i], M_STICK, &s, sizeof s); }
    }
    RoomFocus f = g_fme; f.at = 0; if (memcmp(&f, &g_fsent, sizeof f)) { g_fsent = f; put_all(M_FOCUS, &f, sizeof f, NULL); }
}

/* ---- commands a guest cannot do by itself ----------------------------------- */
typedef struct { int32_t what; float a, b; } Cmd;
int room_cmd(int what, float a, float b) { if (RM.role != ROOM_GUEST) return 0; Cmd c = { what, a, b }; put_all(M_CMD, &c, sizeof c, NULL); return 1; }
int room_load(int k, const char *path) {
    if (RM.role != ROOM_GUEST) return 0;
    int32_t m[2] = { k, -1 }; if (strncmp(path, "room:", 5)) { ui_toast("ONLY THE HOST'S SONGS PLAY IN A ROOM"); return 1; }
    m[1] = atoi(path + 5); put_all(M_LOAD, m, sizeof m, NULL); return 1;
}
static void say(Conn *c, const char *s) { put(c, M_SAY, s, (int)strlen(s) + 1); }
static void load_in(Conn *c, const uint8_t *b, int n) {
    int32_t m[2]; const char *p, *d, *s; if (n != sizeof m || RM.role != ROOM_HOST) return; memcpy(m, b, n);
    if (m[0] < 0 || m[0] > 1 || m[1] < 0 || !mono_sx_get(m[1], &p, &d, &s)) return;
    if (g_eng.deck[m[0]].playing) { say(c, m[0] ? "DECK R IS PLAYING -- PAUSE IT TO LOAD" : "DECK L IS PLAYING -- PAUSE IT TO LOAD"); return; }
    if (mono_load_path(m[0], p)) ui_toast("%s: DECK %c", c->name, m[0] ? 'R' : 'L'); else say(c, "THE HOST COULD NOT OPEN THAT SONG");
}
static void cmd_in(Conn *c, const uint8_t *b, int n) {
    Cmd m; if (n != sizeof m || RM.role != ROOM_HOST) return; memcpy(&m, b, n); if (!isfinite(m.a) || !isfinite(m.b)) return;
    if (m.what == RC_AUTOMIX) { automix_toggle(); say(c, automix_on() ? "AUTOMIX ON" : "AUTOMIX OFF"); }
    if (m.what == RC_SKIP && (m.a == 0 || m.a == 1) && fabsf(m.b) <= 64) hyper_skip((int)m.a, m.b);
    if (m.what == RC_REMIX && m.a >= 0 && m.a < 3) groove_remix_g((int)m.a);
}

/* ---- in and out -------------------------------------------------------------- */
static void enter(const Conn *c) {                                    /* guest: put this device's own set aside */
    RM.have_clock = 0; RM.seq = 0; memset(g_mine, 0, sizeof g_mine); g_lmine = 0; g_nlib = 0; g_automix = 0;
    for (int i = 0; i < NP; i++) g_stash[i] = g_last[i] = pget(i);
    g_nstash = mono_st_pack(g_lstash, sizeof g_lstash); g_lsig = mono_st_sig(); groove_room_stash(1); RM.role = ROOM_GUEST; mono_sx_room(1);
    for (int i = 0; i < 192; i++) g_csig[i] = groove_room_hash(i / 64, i / 8 % 8, i % 8);
    for (int k = 0; k < 2; k++) { memset(&g_dk[k], 0, sizeof g_dk[k]); deck_load(&g_eng.deck[k], NULL); }
    for (int i = 0; i < P_XF; i++) g_last[i] = pget(i);
    au_start(0, c);
}
static void restore(void) {
    mono_busy(1);
    for (int k = 0; k < 2; k++) deck_load(&g_eng.deck[k], NULL);
    mono_room_images(NULL, 0); images_drop(); mono_sx_room(0); groove_room_stash(0);
    for (int i = 0; i < NP; i++) if (i != P_AUTOMIX) pset(i, g_stash[i]);
    mono_st_unpack(g_lstash, g_nstash);
    mono_busy(0);
}
void room_leave(void) {
    au_stop();
    int was = RM.role; for (int i = 0; i < MAXC; i++) if (g_c[i].st) { flush_out(&g_c[i]); if (g_c[i].st < 0) g_c[i].st = -g_c[i].st; conn_free(&g_c[i]); }
    if (RM.udp != NOSOCK) closesocket(RM.udp);
    if (RM.tcp != NOSOCK) closesocket(RM.tcp);
    RM.udp = RM.tcp = NOSOCK; RM.nf = 0; RM.role = ROOM_OFF; memset(&g_me, 0, sizeof g_me); g_sent = g_me;
    if (was == ROOM_GUEST) restore();
}
static int udp_open(int port) {
    RM.udp = socket(AF_INET, SOCK_DGRAM, 0); if (RM.udp == NOSOCK) return 0;
    int one = 1; setsockopt(RM.udp, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one); nonblock(RM.udp);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); return bind(RM.udp, (struct sockaddr *)&a, sizeof a) == 0;
}
int room_host(const char *pass) {
    room_leave(); RM.err[0] = 0; if (!net_up()) return 0;
    const char *pe = getenv("OD2_ROOM_PORT"); RM.port = pe ? atoi(pe) : TCP_PORT;
    snprintf(RM.pass, sizeof RM.pass, "%s", pass); pass_key(RM.pass, RM.pk);
    RM.tcp = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)RM.port);
#ifndef _WIN32
    int one = 1; setsockopt(RM.tcp, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
    if (RM.tcp == NOSOCK || bind(RM.tcp, (struct sockaddr *)&a, sizeof a) || listen(RM.tcp, 4)) { room_leave(); snprintf(RM.err, sizeof RM.err, "CAN'T OPEN THE ROOM: THE PORT IS TAKEN"); return 0; }
    nonblock(RM.tcp); if (!udp_open(UDP_PORT)) od2_log("room: no announcements on port %d", UDP_PORT);
    au_start(1, NULL); RM.role = ROOM_HOST; RM.fails = 0; for (int i = 0; i < NP; i++) g_last[i] = pget(i);
    g_lsig = mono_st_sig(); g_isig = mono_room_imgsig(); for (int i = 0; i < 192; i++) g_csig[i] = groove_room_hash(i / 64, i / 8 % 8, i % 8);
    for (int k = 0; k < 2; k++) { uint32_t r = g_dk[k].rev; memset(&g_dk[k], 0, sizeof g_dk[k]); g_dk[k].rev = r + 1; }
    mono_sx_ready(); od2_log("room: open on port %d", RM.port); return 1;
}
void room_look(int on) {
    if (!on) { if (RM.role == ROOM_LOOK) room_leave(); return; }
    room_leave(); RM.err[0] = 0; if (!net_up() || !udp_open(0)) { snprintf(RM.err, sizeof RM.err, "NO NETWORK"); return; }
    RM.role = ROOM_LOOK; RM.who = 0; RM.sweep = now_seconds() + 1.5;
}
int room_found(void) { return RM.nf; } const char *room_found_name(int i) { return i >= 0 && i < RM.nf ? RM.f[i].name : ""; } int room_found_people(int i) { return i >= 0 && i < RM.nf ? RM.f[i].people : 0; }
static void join(struct sockaddr_in a, const char *pass) {
    room_leave(); RM.err[0] = 0; if (!net_up()) return;
    Sock s = socket(AF_INET, SOCK_STREAM, 0); if (s == NOSOCK) return;
    conn_init(&g_c[0], s, C_CONNECT); snprintf(RM.pass, sizeof RM.pass, "%s", pass); pass_key(RM.pass, RM.pk); RM.role = ROOM_JOINING;
    if (connect(s, (struct sockaddr *)&a, sizeof a) && !WOULD) { room_leave(); snprintf(RM.err, sizeof RM.err, "CAN'T REACH THAT ROOM"); }
}
void room_join(int i, const char *pass) { if (i >= 0 && i < RM.nf) join(RM.f[i].a, pass); }
void room_join_ip(const char *ip, int port, const char *pass) { struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)(port ? port : TCP_PORT)); a.sin_addr.s_addr = inet_addr(ip); join(a, pass); }

static const char WHO[8] = "MNLWHO1";
static void look_tick(double now) {
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons(UDP_PORT);
    if (now >= RM.who) { RM.who = now + 1; a.sin_addr.s_addr = htonl(INADDR_BROADCAST); sendto(RM.udp, WHO, 8, 0, (struct sockaddr *)&a, sizeof a); }
    if (now >= RM.sweep) {                                    /* some routers drop broadcasts: ask each address of this /24 once in a while */
        RM.sweep = now + 6; Sock p = socket(AF_INET, SOCK_DGRAM, 0); struct sockaddr_in me = { 0 }, to = { 0 }; socklen_t l = sizeof me;
        to.sin_family = AF_INET; to.sin_port = htons(9); to.sin_addr.s_addr = inet_addr("192.0.2.1");      /* nothing is sent: only to learn our own address */
        if (p != NOSOCK && !connect(p, (struct sockaddr *)&to, sizeof to) && !getsockname(p, (struct sockaddr *)&me, &l)) {
            uint32_t ip = ntohl(me.sin_addr.s_addr);
            if (ip >> 24 == 10 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8) for (uint32_t h = 1; h < 255; h++) { a.sin_addr.s_addr = htonl((ip & ~255u) | h); sendto(RM.udp, WHO, 8, 0, (struct sockaddr *)&a, sizeof a); }
        }
        if (p != NOSOCK) closesocket(p);
    }
    uint8_t b[64]; socklen_t l = sizeof a; int n;
    while ((n = (int)recvfrom(RM.udp, (char *)b, sizeof b, 0, (struct sockaddr *)&a, &l)) >= 0) {
        if (n == 44 && !memcmp(b, "MNLROOM1", 8)) {
            uint16_t port; memcpy(&port, b + 8, 2); a.sin_port = htons(port); int i = 0;
            while (i < RM.nf && (RM.f[i].a.sin_addr.s_addr != a.sin_addr.s_addr || RM.f[i].a.sin_port != a.sin_port)) i++;
            if (i < MAXF) { if (i == RM.nf) RM.nf++; RM.f[i].a = a; RM.f[i].people = b[10]; RM.f[i].at = now; if (!clean_name(RM.f[i].name, b + 12)) snprintf(RM.f[i].name, 32, "ROOM"); }
        }
        l = sizeof a;
    }
    for (int i = 0; i < RM.nf; i++) if (now - RM.f[i].at > 9) { RM.f[i] = RM.f[--RM.nf]; i--; }
}
static void host_net(double now) {
    struct sockaddr_in a; socklen_t l = sizeof a; char b[64]; int n;
    for (int q = 0; q < 16 && RM.udp != NOSOCK && (n = (int)recvfrom(RM.udp, b, sizeof b, 0, (struct sockaddr *)&a, &l)) >= 0; q++) {
        if (n == 8 && !memcmp(b, WHO, 8)) { uint8_t o[44] = "MNLROOM1"; uint16_t p = (uint16_t)RM.port; memcpy(o + 8, &p, 2); o[10] = (uint8_t)room_people(); snprintf((char *)o + 12, 32, "%s", room_name()); sendto(RM.udp, (const char *)o, 44, 0, (struct sockaddr *)&a, l); }
        l = sizeof a;
    }
    Sock s; while ((s = accept(RM.tcp, NULL, NULL)) != NOSOCK) {
        int i = 0; while (i < MAXC && g_c[i].st) i++;
        if (i == MAXC || (RM.fails >= 5 && now - RM.fail_at < 30)) { closesocket(s); continue; }
        if (RM.fails >= 5) RM.fails = 0;
        conn_init(&g_c[i], s, C_HELLO);
    }
}
static void session_key(Conn *c) { hmac(RM.pk, (Part[]){ { "s", 1 }, { c->nc, 16 }, { c->nh, 16 } }, 3, c->key); c->st = C_IN; c->txn = c->rxn = 0; }
static void proof(const Conn *c, const char *who, uint8_t o[32]) { hmac(RM.pk, (Part[]){ { who, 1 }, { c->nc, 16 }, { c->nh, 16 } }, 3, o); }
static void welcome(Conn *c) {                               /* host: all there is, once */
    static Buf b; b.n = 0; uint32_t z = 0; bput(&b, &z, 4); for (int i = 0; i < NP; i++) bparam(&b, i, pget(i));
    int32_t ni = mono_room_nimg(); put(c, M_IMGS, &ni, 4);
    static uint8_t t[MSGMAX]; memcpy(t, &z, 4); put(c, M_LAYERS, t, 4 + mono_st_pack(t + 4, 4096));
    for (int i = 0; i < 192; i++) { int n = groove_room_pack(i / 64, i / 8 % 8, i % 8, t, MSGMAX); if (n > 0) put(c, M_CLIP, t, n); }
    for (int k = 0; k < 2; k++) if (g_eng.deck[k].track) { TrackMsg m = track_msg(k); put(c, M_TRACK, &m, sizeof m); }
    put(c, M_PARAM, b.b, b.n);
    for (int k = 0; k < 2; k++) if (g_eng.deck[k].track) { DeckMsg m = deck_now(k); put(c, M_DECK, &m, sizeof m); }
    put(c, M_FOCUS, &g_fsent, sizeof g_fsent); ui_toast("%s JOINED THE ROOM", c->name); od2_log("room: %s joined", c->name);
}
static int message(Conn *c, int type, const uint8_t *p, int n) {        /* 0: drop this connection */
    int host = RM.role == ROOM_HOST; uint8_t h[32];
    if (c->st == C_HELLO && host) {
        if (type != M_HELLO || n != 52 || p[0] != RVER) { uint8_t v = 2; put(c, M_NO, &v, 1); flush_out(c); return 0; }
        memcpy(c->nc, p + 4, 16); clean_name(c->name, p + 20); if (!rand_bytes(c->nh, 16)) return 0;
        uint8_t o[48]; memcpy(o, c->nh, 16); memset(o + 16, 0, 32); snprintf((char *)o + 16, 32, "%s", room_name()); put(c, M_CHAL, o, 48); c->st = C_PROOF; return 1;
    }
    if (c->st == C_PROOF && host) {
        proof(c, "g", h); if (type != M_PROOF || n != 32 || !same_bytes(h, p, 32)) { RM.fails++; RM.fail_at = now_seconds(); uint8_t v = 1; put(c, M_NO, &v, 1); flush_out(c); od2_log("room: wrong password"); return 0; }
        proof(c, "h", h); put(c, M_OK, h, 32); session_key(c); au_peer((int)(c - g_c), c); welcome(c); return 1;
    }
    if (!host && c->st != C_IN) {
        if (type == M_NO) { snprintf(RM.err, sizeof RM.err, n > 0 && p[0] == 2 ? "THAT ROOM RUNS ANOTHER VERSION OF MONOLITH" : "WRONG PASSWORD"); return 0; }
        if (type == M_CHAL && c->st == C_HELLO && n == 48) { memcpy(c->nh, p, 16); clean_name(c->name, p + 16); proof(c, "g", h); put(c, M_PROOF, h, 32); c->st = C_PROOF; return 1; }
        if (type == M_OK && c->st == C_PROOF && n == 32) { proof(c, "h", h); if (!same_bytes(h, p, 32)) return 0; session_key(c); enter(c); ui_toast("IN THE ROOM OF %s", c->name); return 1; }
        return 0;
    }
    if (c->st != C_IN) return 0;
    switch (type) {
    case M_PARAM: params_in(c, p, n); break;
    case M_DECK: deck_in(c, p, n); break;
    case M_POS: pos_in(c, p, n); break;
    case M_LAYERS: layers_in(c, p, n); break;
    case M_CLIP: clip_in(c, p, n); break;
    case M_STICK: { Stick s; if (n != sizeof s) break; memcpy(&s, p, n); for (int k = 0; k < 2; k++) { c->jog[k] = isfinite(s.jog[k]) ? lim(s.jog[k], -1, 1) : 0; for (int q = 0; q < 2; q++) c->fx[k][q] = isfinite(s.fx[k][q]) ? lim(s.fx[k][q], 0, 1) : 0; } if (host) g_sent.jog[0] = 9; break; }
    case M_FOCUS: if (n == sizeof(RoomFocus)) { memcpy(&c->focus, p, n); c->focus.at = now_seconds(); if (host) put_all(M_FOCUS, p, n, c); } break;
    case M_PING: if (host && n == 8) { double t[2]; memcpy(t, p, 8); t[1] = now_seconds(); put(c, M_PONG, t, 16); } break;
    case M_PONG: if (!host && n == 16) { double t[2], now = now_seconds(); memcpy(t, p, 16); double r = now - t[0]; if (isfinite(t[1]) && r >= 0 && r < 5) { if (!RM.have_clock || r <= RM.rtt * 1.2) { RM.off = t[1] - (now + t[0]) / 2; RM.rtt = r; } else RM.rtt += (r - RM.rtt) * .1; RM.have_clock = 1; } } break;
    case M_LOAD: load_in(c, p, n); break;
    case M_CMD: cmd_in(c, p, n); break;
    case M_TRACK: if (!host) { mono_busy(1); track_in(p, n); mono_busy(0); } break;
    case M_WAVE: if (!host) wave_in(p, n); break;
    case M_IMGS: if (!host) imgs_in(p, n); break;
    case M_IMG: if (!host) img_in(p, n); break;
    case M_LIB: if (!host) lib_in(p, n); break;
    case M_SAY: if (!host && n > 0 && n < 120 && !p[n - 1]) ui_toast("%s", (const char *)p); break;
    }
    return 1;
}
static int conn_read(Conn *c, double now) {                  /* 0: gone */
    for (int turn = 0; turn < 8; turn++) {
        int n = (int)recv(c->s, (char *)c->in + c->nin, INCAP - c->nin, 0);
        if (n == 0 || (n < 0 && !WOULD)) return 0;
        if (n < 0) break;
        c->nin += n; c->heard = now; int o = 0;
        while (c->nin - o >= 2) {
            int len = c->in[o] | c->in[o + 1] << 8, sig = c->st == C_IN ? 8 : 0; if (len < 1 + sig || len > MSGMAX + 9 || (c->st != C_IN && len > 64)) return 0;
            if (c->nin - o < len + 2) break;
            uint8_t *m = c->in + o + 2;
            if (sig) { uint8_t h[32], dir = RM.role != ROOM_HOST; uint32_t k = c->rxn++; hmac(c->key, (Part[]){ { &dir, 1 }, { &k, 4 }, { m, (size_t)len - 8 } }, 3, h); if (!same_bytes(h, m + len - 8, 8)) return 0; }
            if (!message(c, m[0], m + 1, len - 1 - sig)) return 0;
            o += len + 2;
        }
        memmove(c->in, c->in + o, c->nin - o); c->nin -= o;
    }
    return 1;
}
void room_tick(double now) {
    if (RM.role == ROOM_OFF) return;
    if (RM.role == ROOM_LOOK) { look_tick(now); return; }
    /* ASYNC_V1: what the visual reads (images, layers, tracks) is changed under mono_busy, message by message. Holding it for
     * the whole tick made the decks as slow as the visual on a console. */
    if (room_people()) decks_tick(now);                      /* what was pressed here goes out before older news of the same deck comes in and undoes it */
    if (RM.role == ROOM_HOST) { host_net(now); tracks_tick(now); }
    for (int i = 0; i < MAXC; i++) {
        Conn *c = &g_c[i]; if (!c->st) continue;
        int ok = c->st > 0;
        if (ok && c->st == C_CONNECT) {
            fd_set w, e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(c->s, &w); FD_SET(c->s, &e); struct timeval z = { 0, 0 };
            select((int)c->s + 1, NULL, &w, &e, &z); int er = 0; socklen_t l = sizeof er;
            if (FD_ISSET(c->s, &w) || FD_ISSET(c->s, &e)) {
                getsockopt(c->s, SOL_SOCKET, SO_ERROR, (char *)&er, &l); if (er || !rand_bytes(c->nc, 16)) ok = 0;
                else { uint8_t o[52] = { RVER }; memcpy(o + 4, c->nc, 16); snprintf((char *)o + 20, 32, "%s", room_name()); c->st = C_HELLO; put(c, M_HELLO, o, 52); }
            }
        } else if (ok) ok = conn_read(c, now);
        if (ok && c->st != C_IN && now - c->at > 5) ok = 0;
        if (ok && now - c->heard > 6) ok = 0;
        if (ok) continue;
        int in = c->st == C_IN || c->st == -C_IN; char nm[32]; memcpy(nm, c->name, 32); if (c->st < 0) c->st = -c->st; conn_free(c); if (RM.role == ROOM_HOST) au_peer(i, NULL);
        if (RM.role != ROOM_HOST) { char er[80]; snprintf(er, sizeof er, "%s", RM.err[0] ? RM.err : in ? "THE ROOM CLOSED" : "CAN'T REACH THAT ROOM"); room_leave(); snprintf(RM.err, sizeof RM.err, "%s", er); ui_toast("%s", er); return; }
        if (in) { ui_toast("%s LEFT THE ROOM", nm); od2_log("room: %s left", nm); }
    }
    if (room_people()) {
        if (RM.role == ROOM_HOST && mono_room_imgsig() != g_isig) { g_isig = mono_room_imgsig(); int32_t n = mono_room_nimg(); for (int i = 0; i < MAXC; i++) { g_c[i].img = g_c[i].ioff = 0; } put_all(M_IMGS, &n, 4, NULL); }
        params_tick(0); decks_tick(now); rest_tick(0); sticks_tick();
        if (now - RM.ping_at > (RM.have_clock ? 1 : .2)) { RM.ping_at = now; if (RM.role == ROOM_GUEST) put_all(M_PING, &now, 8, NULL); else put_all(M_SAY, "", 0, NULL); }
        for (int i = 0; i < MAXC; i++) if (g_c[i].st == C_IN && RM.role == ROOM_HOST) slices(&g_c[i]);
    } else if (RM.role == ROOM_HOST) for (int i = 0; i < NP; i++) g_last[i] = pget(i);
    for (int i = 0; i < MAXC; i++) if (g_c[i].st > C_CONNECT) flush_out(&g_c[i]);
}

void room_dump(void) { for (int i = 0; i < NP; i += 16) { char b[256]; int n = 0; for (int k = i; k < i + 16 && k < NP; k++) n += snprintf(b + n, sizeof b - (size_t)n, " %.4g", pget(k)); od2_log("room: p%03d%s", i, b); } }
void room_state(char *b, int n) {
    unsigned h = 0; for (int i = 0; i < 192; i++) h = h * 31 + groove_room_hash(i / 64, i / 8 % 8, i % 8);
    float p = 0; for (int i = 0; i < NP; i++) p += pget(i) * (float)(i % 97 + 1);
    const Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1]; const char *x, *d = "-", *s; mono_sx_get(0, &x, &d, &s);
    snprintf(b, n, "t %.3f role %d in %d found %d ping %d | L %d %.3f loop %d wave %d | R %d %.3f wave %d | params %.3f clips %08x layers %08x images %d/%08x songs %d sound %d ms late %d", hclock(), RM.role, room_people(), RM.nf, room_ping(),
        A->playing, A->track ? A->pos / A->track->rate : -1, A->loop_on, A->track ? atomic_load(&((Track *)A->track)->wave_cols) : 0, B->playing, B->track ? B->pos / B->track->rate : -1, B->track ? atomic_load(&((Track *)B->track)->wave_cols) : 0,
        p, h, mono_st_sig(), mono_room_nimg(), mono_room_nimg() ? mono_room_px(0)[1000] & 0xf8fcf8 : 0, g_nlib, room_sound_ms(), atomic_load(&AU.late));
}
