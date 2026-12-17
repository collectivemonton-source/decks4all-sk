/* SPDX-License-Identifier: GPL-3.0-or-later
 * The link worker owns every DNS-SD reference. Only the status crosses
 * threads. Role zero advertises, controllers resolve on the interface
 * where the matching session appeared. The UDP handshake is unchanged. */
#include <dns_sd.h>
#include <poll.h>

#define DECK_SERVICE "_decks4all._udp"
static atomic_int bonjour_error;
typedef struct {
    DNSServiceRef service, resolve, lookup;
    char name[64];
    uint32_t ip, retry, deadline, poll_at;
    DNSServiceErrorType error;
} Bonjour;

static void bonjour_close(Bonjour *b) {
    if (b->lookup) DNSServiceRefDeallocate(b->lookup);
    if (b->resolve) DNSServiceRefDeallocate(b->resolve);
    if (b->service) DNSServiceRefDeallocate(b->service);
    *b=(Bonjour){0};
}

static void bonjour_registered(DNSServiceRef ref, DNSServiceFlags flags,
    DNSServiceErrorType error, const char *name, const char *type,
    const char *domain, void *context) {
    Bonjour *b=context;
    b->error=error;
    atomic_store(&bonjour_error,error);
}

static void bonjour_address(DNSServiceRef ref, DNSServiceFlags flags, uint32_t iface,
    DNSServiceErrorType error, const char *host, const struct sockaddr *address,
    uint32_t ttl, void *context) {
    Bonjour *b=context;
    if (error) { b->error=error; return; }
    if (address->sa_family!=AF_INET) return;
    uint32_t ip=((const struct sockaddr_in *)address)->sin_addr.s_addr;
    if (!(flags & kDNSServiceFlagsAdd)) {
        if (b->ip==ip) b->ip=0;
    } else if (ip && ntohl(ip)<0xe0000000u) {
        b->ip=ip;
        atomic_store(&bonjour_error,0);
    }
}

static void bonjour_resolved(DNSServiceRef ref, DNSServiceFlags flags, uint32_t iface,
    DNSServiceErrorType error, const char *fullname, const char *host, uint16_t port,
    uint16_t txtlen, const unsigned char *txt, void *context) {
    Bonjour *b=context;
    if (error) { b->error=error; return; }
    if (b->lookup || port!=htons(PORT)) return;
    DNSServiceRef lookup;
    b->error=DNSServiceGetAddrInfo(&lookup,0,iface,kDNSServiceProtocol_IPv4,
                                   host,bonjour_address,b);
    if (!b->error) b->lookup=lookup;
}

static void bonjour_found(DNSServiceRef ref, DNSServiceFlags flags, uint32_t iface,
    DNSServiceErrorType error, const char *name, const char *type,
    const char *domain, void *context) {
    Bonjour *b=context;
    if (error) { b->error=error; return; }
    atomic_store(&bonjour_error,0);
    if (b->resolve || !(flags & kDNSServiceFlagsAdd)) return;
    /* Bonjour can append " (2)" to a conflicting instance name. */
    size_t n=strlen(b->name);
    if (strncmp(name,b->name,n) || (name[n] && strncmp(name+n," (",2))) return;
    DNSServiceRef resolve;
    b->error=DNSServiceResolve(&resolve,0,iface,name,type,domain,bonjour_resolved,b);
    if (!b->error) {
        b->resolve=resolve;
        b->deadline=SDL_GetTicks()+5000;
    }
}

static void bonjour_poll(Bonjour *b, DNSServiceRef ref) {
    if (!ref || b->error) return;
    struct pollfd p={DNSServiceRefSockFD(ref),POLLIN,0};
    if (poll(&p,1,0)>0) {
        DNSServiceErrorType e=DNSServiceProcessResult(ref);
        if (e) b->error=e;
    }
}

static void bonjour_tick(Bonjour *b) {
    uint32_t now=SDL_GetTicks();
    if (b->poll_at && !SDL_TICKS_PASSED(now,b->poll_at)) return;
    if (role && linked) {
        /* The normal peer timeout resumes browsing after a disconnect. */
        if (b->service) bonjour_close(b);
        return;
    }
    if (b->retry && !SDL_TICKS_PASSED(now,b->retry)) return;
    b->poll_at=now+50;
    if (!b->service) {
        if (three_instance())
            snprintf(b->name,sizeof b->name,"decks4all Host %02d",session+1);
        else
            snprintf(b->name,sizeof b->name,"decks4all Player A %02d Mix %d",session+1,sharing);
        DNSServiceRef service;
        b->error=role ? DNSServiceBrowse(&service,0,0,DECK_SERVICE,"local.",bonjour_found,b)
                      : DNSServiceRegister(&service,0,0,b->name,DECK_SERVICE,"local.",NULL,
                                           htons(PORT),0,NULL,bonjour_registered,b);
        if (!b->error) b->service=service;
    }
    bonjour_poll(b,b->service);
    bonjour_poll(b,b->resolve);
    bonjour_poll(b,b->lookup);
    if (b->error || (b->resolve && SDL_TICKS_PASSED(now,b->deadline))) {
        /* Retry after a privacy prompt, stale advertisement or Wi-Fi change. */
        if (b->error) atomic_store(&bonjour_error,b->error);
        bonjour_close(b);
        b->retry=now+1000;
    }
}
