#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "mdns.h"
#include "app.h"

#define MDNS_GROUP 0xFB0000E0u
#define MAX_IF 16

static SOCKET ms = INVALID_SOCKET;
static HANDLE th;
static volatile int stopping;
static char host[64];

typedef struct { uint32_t ip, mask; } IfAddr;
static IfAddr ifs[MAX_IF];
static int nifs;

static void rescan(void) {
    ULONG sz = 32768; IP_ADAPTER_ADDRESSES *aa = malloc(sz);
    ULONG fl = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    if (GetAdaptersAddresses(AF_INET, fl, NULL, aa, &sz) == ERROR_BUFFER_OVERFLOW) { free(aa); aa = malloc(sz); if (GetAdaptersAddresses(AF_INET, fl, NULL, aa, &sz) != NO_ERROR) { free(aa); return; } }
    IfAddr nw[MAX_IF]; int n = 0;
    for (IP_ADAPTER_ADDRESSES *a = aa; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u && n < MAX_IF; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            uint32_t ip = ((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr;
            if ((ip & 0xFFFF) == (169 | 254 << 8)) continue;
            int pl = u->OnLinkPrefixLength; if (pl <= 0 || pl > 32) pl = 24;
            uint32_t m = pl == 32 ? 0xFFFFFFFFu : htonl(~(0xFFFFFFFFu >> pl));
            nw[n].ip = ip; nw[n].mask = m; n++;
        }
    }
    free(aa);
    for (int i = 0; i < n; i++) {
        int known = 0;
        for (int j = 0; j < nifs; j++) if (ifs[j].ip == nw[i].ip) known = 1;
        if (known) continue;
        struct ip_mreq mr; mr.imr_multiaddr.s_addr = MDNS_GROUP; mr.imr_interface.s_addr = nw[i].ip;
        setsockopt(ms, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char *)&mr, sizeof mr);
    }
    memcpy(ifs, nw, sizeof nw); nifs = n;
}

static int read_name(const uint8_t *p, int len, int off, char *out, int on, int *end) {
    int k = 0, jumped = 0, guard = 0;
    *end = -1;
    while (off < len && guard++ < 64) {
        uint8_t l = p[off];
        if (l == 0) { if (!jumped) *end = off + 1; out[k] = 0; return 1; }
        if ((l & 0xC0) == 0xC0) {
            if (off + 1 >= len) return 0;
            if (!jumped) *end = off + 2;
            off = ((l & 0x3F) << 8) | p[off + 1]; jumped = 1; continue;
        }
        if (off + 1 + l > len || k + l + 2 >= on) return 0;
        if (k) out[k++] = '.';
        for (int i = 0; i < l; i++) out[k++] = (char)tolower(p[off + 1 + i]);
        off += 1 + l;
    }
    return 0;
}

static int put_name(uint8_t *o, const char *name) {
    int k = 0;
    while (*name) {
        const char *dot = strchr(name, '.');
        int l = dot ? (int)(dot - name) : (int)strlen(name);
        o[k++] = (uint8_t)l; memcpy(o + k, name, l); k += l;
        name += l; if (*name == '.') name++;
    }
    o[k++] = 0;
    return k;
}

static uint32_t pick_ip(uint32_t src) {
    for (int i = 0; i < nifs; i++) if ((ifs[i].ip & ifs[i].mask) == (src & ifs[i].mask)) return ifs[i].ip;
    return 0;
}

static void answer(const uint8_t *q, int qlen, struct sockaddr_in *from) {
    if (qlen < 12) return;
    uint16_t flags = (uint16_t)(q[2] << 8 | q[3]);
    if (flags & 0x8000) return;
    int qd = q[4] << 8 | q[5];
    int off = 12, want = 0, qu = 0, qend = 0;
    for (int i = 0; i < qd && off < qlen; i++) {
        char nm[256]; int end;
        if (!read_name(q, qlen, off, nm, sizeof nm, &end) || end < 0 || end + 4 > qlen) return;
        uint16_t type = (uint16_t)(q[end] << 8 | q[end + 1]), cls = (uint16_t)(q[end + 2] << 8 | q[end + 3]);
        if (!strcmp(nm, host) && (type == 1 || type == 255) && ((cls & 0x7FFF) == 1 || (cls & 0x7FFF) == 255)) { want = 1; if (cls & 0x8000) qu = 1; if (!qend) qend = end + 4; }
        off = end + 4;
    }
    if (!want) return;
    uint32_t ip = pick_ip(from->sin_addr.s_addr);
    if (!ip) return;
    int legacy = ntohs(from->sin_port) != 5353;
    uint8_t r[512]; int k = 0;
    r[k++] = legacy ? q[0] : 0; r[k++] = legacy ? q[1] : 0;
    r[k++] = 0x84; r[k++] = 0x00;
    r[k++] = 0; r[k++] = legacy ? 1 : 0;
    r[k++] = 0; r[k++] = 1;
    r[k++] = 0; r[k++] = 0; r[k++] = 0; r[k++] = 0;
    if (legacy) { k += put_name(r + k, host); r[k++] = 0; r[k++] = 1; r[k++] = 0; r[k++] = 1; }
    k += put_name(r + k, host);
    r[k++] = 0; r[k++] = 1;
    r[k++] = legacy ? 0x00 : 0x80; r[k++] = 1;
    r[k++] = 0; r[k++] = 0; r[k++] = 0; r[k++] = 120;
    r[k++] = 0; r[k++] = 4;
    memcpy(r + k, &ip, 4); k += 4;
    sendto(ms, (char *)r, k, 0, (struct sockaddr *)from, sizeof *from);
    if (!legacy && !qu) {
        struct in_addr ia; ia.s_addr = ip;
        setsockopt(ms, IPPROTO_IP, IP_MULTICAST_IF, (char *)&ia, sizeof ia);
        struct sockaddr_in g = {0}; g.sin_family = AF_INET; g.sin_port = htons(5353); g.sin_addr.s_addr = MDNS_GROUP;
        sendto(ms, (char *)r, k, 0, (struct sockaddr *)&g, sizeof g);
    }
}

static DWORD WINAPI mdns_thread(void *arg) {
    (void)arg;
    DWORD last = 0;
    while (!stopping) {
        if (GetTickCount() - last > 5000) { rescan(); last = GetTickCount(); }
        fd_set rs; FD_ZERO(&rs); FD_SET(ms, &rs);
        struct timeval tv = {0, 500000};
        if (select(0, &rs, NULL, NULL, &tv) <= 0) continue;
        uint8_t b[1500]; struct sockaddr_in from; int fl = sizeof from;
        int n = recvfrom(ms, (char *)b, sizeof b, 0, (struct sockaddr *)&from, &fl);
        if (n > 0) answer(b, n, &from);
    }
    return 0;
}

int mdns_start(const char *name) {
    snprintf(host, sizeof host, "%s.local", name);
    for (char *p = host; *p; p++) *p = (char)tolower(*p);
    ms = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ms == INVALID_SOCKET) return 0;
    BOOL on = TRUE; setsockopt(ms, SOL_SOCKET, SO_REUSEADDR, (char *)&on, sizeof on);
    struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(5353);
    if (bind(ms, (struct sockaddr *)&a, sizeof a)) { log_add(L"WRN", L"mDNS: port 5353 busy (%d)", WSAGetLastError()); closesocket(ms); ms = INVALID_SOCKET; return 0; }
    int ttl = 255; setsockopt(ms, IPPROTO_IP, IP_MULTICAST_TTL, (char *)&ttl, sizeof ttl);
    stopping = 0;
    th = CreateThread(NULL, 0, mdns_thread, NULL, 0, NULL);
    log_add(L"NET", L"mDNS name %hs", host);
    return 1;
}

void mdns_stop(void) {
    if (ms == INVALID_SOCKET) return;
    stopping = 1;
    if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); th = NULL; }
    closesocket(ms); ms = INVALID_SOCKET;
}
