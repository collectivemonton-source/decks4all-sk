/* ROOM_V1 sound (Monton 12-26: "¿Hay forma de que salga por el teléfono también?"). Included by room.c.
 * The host's master also travels to the guests that want it: raw 16-bit stereo over UDP, on the same
 * port number as the room, about 1.6 Mbit/s each way of sending it (every packet goes twice, 15 ms
 * apart, so one lost packet is not heard). Threads of its own on both sides: a slow picture never
 * cuts the sound. A guest asks for it four times a second, signed with the key of its connection.
 * The guest keeps a small reserve, grows it when the network was late and gives it back slowly, and
 * follows the host's sound card by reading a hair faster or slower.
 * Headphones (Monton 12-26: "la salida principal a stage es del Ally directo, y que yo tenga el mix de
 * audifonos"): with PHONES on for a deck, the guest also asks for that deck before its fader, and mixes
 * it here with the master. Each device has its own PHONES buttons and mix; the host's output never changes. */
enum { AF = 320, AN = 128, AHOST = 1 << 14, ACH = 3, APKT = 20 + AF * 4 };
typedef struct { int on; uint8_t key[32]; struct sockaddr_in to; uint32_t seen; int decks; double at; } APeer;
static struct {
    SDL_mutex *mu; SDL_Thread *th; SDL_sem *wake; Sock s; atomic_int quit, live;
    APeer p[MAXC];
    int16_t h[ACH][AHOST * 2]; _Atomic uint64_t hw;              /* host: what the sound card got, deck L, deck R */
    int16_t g[ACH][AN * AF * 2]; _Atomic int64_t stamp[ACH][AN], hi;  /* guest: packets by number; hi = the newest */
    atomic_int rate, want, late, lat, epoch;                /* late: times the reserve ran dry */
} AU = { .s = NOSOCK, .want = 1 };
int room_sound(void) { return atomic_load(&AU.want); }
void room_sound_set(int on) { atomic_store(&AU.want, on != 0); }
int room_sound_ms(void) { return room_guest() ? atomic_load(&AU.lat) : -1; }

/* audio thread, host */
void room_audio_push(const float *m, const float *a, const float *b, int n) {
    if (!atomic_load(&AU.live) || RM.role != ROOM_HOST) return;
    uint64_t w = atomic_load_explicit(&AU.hw, memory_order_relaxed);
    const float *in[ACH] = { m, a, b };                       /* a deck alone can go over 0 dB: sent 6 dB lower */
    for (int q = 0; q < ACH; q++) for (int i = 0; i < n; i++) for (int c = 0; c < 2; c++) {
        float v = in[q][2 * i + c] * (q ? .5f : 1); v = v > 1 ? 1 : v < -1 ? -1 : v; AU.h[q][((w + (uint64_t)i) & (AHOST - 1)) * 2 + (uint64_t)c] = (int16_t)lrintf(v * 32767);
    }
    atomic_store_explicit(&AU.hw, w + (uint64_t)n, memory_order_release); SDL_SemPost(AU.wake);
}
static int au_at(int q, int64_t f, float o[2]) {                    /* one frame of the host's sound, 0: not here */
    int64_t b = f / AF; int i = (int)(b % AN);
    if (f < 0 || atomic_load_explicit(&AU.stamp[q][i], memory_order_acquire) != b) return 0;
    const int16_t *p = &AU.g[q][(i * AF + (int)(f % AF)) * 2]; float k = q ? 1 / 16384.f : 1 / 32768.f; o[0] = p[0] * k; o[1] = p[1] * k; return 1;
}
/* audio thread, guest: fills m with the host's sound */
void room_audio_pull(float *m, int n, int rate) {
    static double pos, avg, target = .06, low = 1e9; static int run, since, ep; static float g[ACH], last[ACH][2], mix = 1;
    int hr = atomic_load(&AU.rate), e = atomic_load(&AU.epoch); int64_t hi = atomic_load_explicit(&AU.hi, memory_order_acquire);
    if (e != ep) { ep = e; run = 0; target = .06; }
    int on = atomic_load(&AU.want) && atomic_load(&AU.live) && hr > 0 && hi >= 0;
    double end = (double)(hi + 1) * AF, step = on ? (double)hr / rate : 1, need = n * step + 4;
    if (!on) run = 0;
    if (run && end - pos < need) { run = 0; atomic_fetch_add(&AU.late, 1); target = target + .02 > .3 ? .3 : target + .02; }
    if (run && end - pos > (target + .25) * hr + need) run = 0;                         /* far behind: catch up */
    if (!run && on && g[0] < 1e-3f) {
        static double from; static int wait; if (!wait || end < from) { from = end; wait = 1; }     /* wait here until the reserve is full */
        if (end - from >= target * hr || end - from > AN * AF / 2) { pos = floor(end - target * hr - need); if (pos < from - AF) pos = from - AF; avg = end - pos; low = 1e9; since = 0; run = 1; wait = 0; }
    }
    if (run) {
        double fill = end - pos; avg += (fill - avg) * .02; double err = (avg - target * hr - need) / hr;
        step *= 1 + (err > .02 ? .002 : err < -.02 ? -.002 : err * .1);
        if (fill - need < low) low = fill - need;
        since += n; if (since > rate * 5) { if (low > .03 * hr && target > .035) target -= .005; low = 1e9; since = 0; }
        atomic_store(&AU.lat, (int)(avg / hr * 1000));
    } else atomic_store(&AU.lat, -1);
    float k = 1.f / (.004f * rate), ms = 1.f / (.02f * rate), lv = g_eng.cue_level;
    int cue = g_eng.pfl[0] || g_eng.pfl[1]; float mt = cue || !g_eng.hp_auto ? g_eng.cue_mix : 1;      /* the same headphone mix as engine.c */
    for (int i = 0; i < n; i++) {
        int64_t f = (int64_t)pos; float x = (float)(pos - (double)f), o[2] = { 0, 0 }, u[2] = { 0, 0 };
        mix = mix < mt ? (mix + ms > mt ? mt : mix + ms) : (mix - ms < mt ? mt : mix - ms);
        for (int q = 0; q < ACH; q++) {
            float a[4][2]; int want = !q || g_eng.pfl[q - 1]; if (!want && g[q] <= 0) continue;
            int ok = run && au_at(q, f - 1, a[0]) && au_at(q, f, a[1]) && au_at(q, f + 1, a[2]) && au_at(q, f + 2, a[3]);
            if (ok) for (int c = 0; c < 2; c++) {
                float c1 = .5f * (a[2][c] - a[0][c]), c2 = a[0][c] - 2.5f * a[1][c] + 2 * a[2][c] - .5f * a[3][c], c3 = .5f * (a[3][c] - a[0][c]) + 1.5f * (a[1][c] - a[2][c]);
                last[q][c] = ((c3 * x + c2) * x + c1) * x + a[1][c];
            }
            g[q] = ok && want ? (g[q] + k > 1 ? 1 : g[q] + k) : (g[q] - k < 0 ? 0 : g[q] - k);     /* a hole fades, it does not click */
            for (int c = 0; c < 2; c++) (q ? u : o)[c] += last[q][c] * g[q];
        }
        for (int c = 0; c < 2; c++) {
            float y = (u[c] * (1 - mix) + o[c] * mix) * lv, ay = fabsf(y);
            if (ay > .8f) { float z = .8f + .2f * tanhf((ay - .8f) / .2f); y = y < 0 ? -z : z; }
            m[2 * i + c] = y;
        }
        if (run) pos += step;
    }
}
int room_phones(void) { return room_guest() && room_sound(); }
static void au_sign(const uint8_t key[32], const char *who, const uint8_t *b, int n, uint8_t o[8]) { uint8_t m[32]; hmac(key, (Part[]){ { who, 1 }, { b, (size_t)n } }, 2, m); memcpy(o, m, 8); }
/* packet: 8 signature, 4 rate (top byte: 0 master, 1 and 2 the decks), 8 number, sound.
 * Request: 8 signature, 4 counter whose two low bits say which decks are wanted too. */
static void au_send(int ch, int64_t b) {
    uint8_t q[APKT]; int32_t r = g_eng.rate | ch << 24; memcpy(q + 8, &r, 4); memcpy(q + 12, &b, 8);
    for (int i = 0; i < AF; i++) memcpy(q + 20 + i * 4, &AU.h[ch][(((uint64_t)b * AF + (uint64_t)i) & (AHOST - 1)) * 2], 4);
    double now = now_seconds();
    for (int i = 0; i < MAXC; i++) {
        SDL_LockMutex(AU.mu); APeer p = AU.p[i]; SDL_UnlockMutex(AU.mu); if (!p.on || !p.seen || now - p.at > 2 || (ch && !(p.decks >> (ch - 1) & 1))) continue;
        au_sign(p.key, "S", q + 8, APKT - 8, q); sendto(AU.s, (const char *)q, APKT, 0, (struct sockaddr *)&p.to, sizeof p.to);
    }
}
static int au_wait(int ms) { fd_set r; FD_ZERO(&r); FD_SET(AU.s, &r); struct timeval t = { 0, ms * 1000 }; return select((int)AU.s + 1, &r, NULL, NULL, &t) > 0; }
static int au_host(void *u) {
    (void)u; SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH); int64_t next = (int64_t)(atomic_load(&AU.hw) / AF); const int again = 2;
    while (!atomic_load(&AU.quit)) {
        SDL_SemWaitTimeout(AU.wake, 50);
        uint8_t b[64]; struct sockaddr_in a; socklen_t l = sizeof a; int n;
        for (int t = 0; t < 16 && (n = (int)recvfrom(AU.s, (char *)b, sizeof b, 0, (struct sockaddr *)&a, &l)) >= 0; t++, l = sizeof a) {
            if (n != 12) continue;
            uint32_t c; memcpy(&c, b + 8, 4); SDL_LockMutex(AU.mu);
            for (int i = 0; i < MAXC; i++) { uint8_t h[8]; APeer *p = &AU.p[i]; if (!p->on || c <= p->seen) continue; au_sign(p->key, "G", b + 8, 4, h); if (same_bytes(h, b, 8)) { p->to = a; p->seen = c; p->decks = (int)(c & 3); p->at = now_seconds(); break; } }
            SDL_UnlockMutex(AU.mu);
        }
        int64_t end = (int64_t)(atomic_load_explicit(&AU.hw, memory_order_acquire) / AF); if (end - next > AHOST / AF / 2) next = end;
        for (; next < end; next++) for (int q = 0; q < ACH; q++) { au_send(q, next); if (next >= again) au_send(q, next - again); }
    }
    return 0;
}
static int au_guest(void *u) {
    (void)u; SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH); double ask = 0; uint32_t c = 0; int had = 0;
    while (!atomic_load(&AU.quit)) {
        double now = now_seconds();
        int decks = (g_eng.pfl[0] != 0) | (g_eng.pfl[1] != 0) << 1;
        if ((now - ask > .25 || decks != had) && atomic_load(&AU.want)) { ask = now; had = decks; uint8_t b[12]; c += 4; uint32_t w = c | (uint32_t)decks; memcpy(b + 8, &w, 4); au_sign(AU.p[0].key, "G", b + 8, 4, b); sendto(AU.s, (const char *)b, 12, 0, (struct sockaddr *)&AU.p[0].to, sizeof AU.p[0].to); }
        if (!au_wait(50)) continue;
        uint8_t q[APKT + 4]; int n;
        while ((n = (int)recv(AU.s, (char *)q, sizeof q, 0)) >= 0) {
            uint8_t h[8]; int64_t b, hi = atomic_load(&AU.hi); int32_t r; if (n != APKT) continue; memcpy(&r, q + 8, 4); memcpy(&b, q + 12, 8); int ch = r >> 24 & 255; r &= 0xffffff;
            if (ch >= ACH || r < 8000 || r > 192000 || b < 0 || b > INT64_MAX / AF - AN || b <= hi - AN / 2 || atomic_load(&AU.stamp[ch][b % AN]) == b) continue;
            au_sign(AU.p[0].key, "S", q + 8, APKT - 8, h); if (!same_bytes(h, q, 8)) continue;
            int i = (int)(b % AN); atomic_store(&AU.stamp[ch][i], -1); memcpy(&AU.g[ch][i * AF * 2], q + 20, AF * 4); atomic_store_explicit(&AU.stamp[ch][i], b, memory_order_release);
            atomic_store(&AU.rate, r); if (!ch && b > hi) atomic_store_explicit(&AU.hi, b, memory_order_release);
        }
    }
    return 0;
}
/* UI thread */
static void au_stop(void) {
    if (!AU.th) return;
    atomic_store(&AU.live, 0); atomic_store(&AU.quit, 1); SDL_SemPost(AU.wake); SDL_WaitThread(AU.th, NULL); AU.th = NULL; closesocket(AU.s); AU.s = NOSOCK; memset(AU.p, 0, sizeof AU.p);
}
static void au_start(int host, const Conn *c) {
    au_stop(); if (!AU.mu) { AU.mu = SDL_CreateMutex(); AU.wake = SDL_CreateSemaphore(0); }
    if (!AU.mu || !AU.wake || (AU.s = socket(AF_INET, SOCK_DGRAM, 0)) == NOSOCK) return;
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)(host ? RM.port : 0)); socklen_t l = sizeof a; nonblock(AU.s);
    int big = 1 << 18; setsockopt(AU.s, SOL_SOCKET, host ? SO_SNDBUF : SO_RCVBUF, (const char *)&big, sizeof big);
    if (bind(AU.s, (struct sockaddr *)&a, sizeof a)) { closesocket(AU.s); AU.s = NOSOCK; od2_log("room: no sound for the guests, port %d is taken", RM.port); return; }
    if (!host) { if (getpeername(c->s, (struct sockaddr *)&AU.p[0].to, &l)) { closesocket(AU.s); AU.s = NOSOCK; return; } memcpy(AU.p[0].key, c->key, 32); }
    for (int q = 0; q < ACH; q++) for (int i = 0; i < AN; i++) atomic_store(&AU.stamp[q][i], -1);
    atomic_store(&AU.hi, -1); atomic_store(&AU.rate, 0); atomic_store(&AU.late, 0); atomic_store(&AU.lat, -1); atomic_fetch_add(&AU.epoch, 1); atomic_store(&AU.quit, 0);
    AU.th = SDL_CreateThread(host ? au_host : au_guest, "room sound", NULL);
    if (AU.th) atomic_store(&AU.live, 1); else { closesocket(AU.s); AU.s = NOSOCK; }
}
static void au_peer(int i, const Conn *c) {                  /* host: a guest came in, or (NULL) went */
    if (!AU.mu) return;
    SDL_LockMutex(AU.mu); memset(&AU.p[i], 0, sizeof AU.p[i]); if (c) { AU.p[i].on = 1; memcpy(AU.p[i].key, c->key, 32); } SDL_UnlockMutex(AU.mu);
}
