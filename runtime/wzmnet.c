/* wzmnet: online play as a virtual LAN (design: claude/design-2026-12-01-p2p-online.md) + the internet server browser.
 *
 * PHASE 1 (carrier). With [net] p2p=1 (or WZM_P2P=1) every player gets a virtual IPv4 address 10.77.x.y. getifaddrs
 * reports only that interface, so the game (Demonware) advertises it. The game's own sockets never reach other players:
 * traffic to a 10.77.x.y address, and LAN broadcasts, go through ONE real UDP socket ("carrier", dual stack,
 * [net] p2p_port, default 26100) with a 12-byte header to the peer. Incoming carrier packets are handed to the game's
 * socket over loopback from a per-(peer, source port) proxy socket; recvfrom turns 127.0.0.1:<proxy port> back into
 * 10.77.x.y:<source port>. The game's sockets are real host sockets, so poll/select/FIONREAD keep working.
 * Header: 'W' 'Z' ver type | src_port u16 | dst_port u16 | token u32 (network order). token = the RECEIVER's token
 * (learned from its HELLO); HELLO/HELLO_ACK carry token 0. Packets with a wrong token are dropped.
 * HELLO payload: id u64 | vip u32 | token u32 | carrier port u16 | flags u8 (1 = LAN beacon).
 *
 * PHASES 2+3 (2026-12-03): the internet server browser, without a server of our own.
 *  - Game list and introductions go over public MQTT brokers ([net] brokers, default broker.emqx.io:1883,
 *    broker.hivemq.com:1883; both at once, so one may be down). Topics (prefix TOPIC below):
 *      games/<id>  retained JSON of a hosted game (re-sent every 20 s; empty = gone; the MQTT last will is the empty
 *                  message, so a crashed game leaves the list by itself)
 *      in/<id>     each player's inbox: join (player -> host), welcome (host -> player), member (host -> the others),
 *                  nope (host -> player: not hosting any more)
 *    Addresses ("candidates") are only in inbox messages, never in the list.
 *  - [private] Inbox messages are encrypted from player to player, the brokers (anyone can read along there)
 *    see no address, name or password. Every start makes a new X25519 key; a player's id is the hash of it, and the list
 *    entry carries the host's key ("k"), so an entry or message with another key is noticed. Wire format:
 *    {"v":2,"k":"<sender's key>","x":"<nonce + box>"}, inside it the JSON from before plus "to". Builds with
 *    addresses in the clear are not talked to.
 *  - [section] a hosted game's list entry says which side it belongs to ("sec": wz / mp / dmz; lan:net_host=...|<sec>),
 *    so Warzone, Multiplayer and DMZ lists show only their own games (DMZ and Resurgence share the Rebirth map).
 *    A game with a password (lan:net_pw=, kept until the game closes, never saved or logged) is listed with "pw":1. A join
 *    carries a proof of the password, tied to both keys; without it the host sends no address and punches no path, doesn't
 *    answer ping requests, and ignores game packets from players who connected another way (same network, typed address).
 *  - Candidates: the carrier's LAN IPv4 and global IPv6 address (UDP connect trick, no packet sent) and its public IPv4
 *    address:port from STUN ([net] stun, default stun.l.google.com:19302,stun.cloudflare.com:3478), asked on the carrier.
 *  - Punching: both sides send HELLO to all of the other side's candidates every 100 ms for 20 s; the first answer opens
 *    the path; a better path (LAN < IPv6 < public IPv4) that answers later takes over. HELLOs are only accepted from
 *    private addresses or from addresses that were introduced (typed in, or from the broker), so strangers who read the
 *    list can't join the virtual LAN.
 *  - LAN: a HELLO beacon (UDP broadcast to [net] p2p_beacon, default 26101, every 3 s; the port is shared) connects p2p players on the same network by
 *    themselves, so LAN play keeps working in p2p mode.
 *  - Menu: wzmnet_cmd() (lan:net_host=mode|map|n|max|state, lan:net_host=0, lan:net_join=<id>[|<password>],
 *    lan:net_pw=[<password>], lan:net_cancel, lan:net_p2p=0|1) and wzmnet_cfg() (net_* fields in the menu cfg: net_games, net_join, ...). Once net_join is
 *    'connected' the menu joins the host's 10.77 address with the normal JOIN BY IP flow. */
#ifdef WZM_CMODULE
/* ---- Android: compiled by Frida's CModule (TinyCC) from wzm_android.js. No system socket headers there: the types and
 * constants below are Linux / bionic arm64 (WZM_GLIBC: glibc x86_64, for the test harness); the libc functions come as
 * symbols from the JS side; the game's own calls of sendto / recvfrom / connect / send / sendmsg / getifaddrs come here
 * (Interceptor.replaceFast, the wz_* functions at the end), and this file calls the originals (wzm_net_orig). CModule
 * globals are not writable: all state is in WState, a zeroed cell from the JS side (wzm_net_state). */
#include <glib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
typedef int nsock_t;
typedef uint32_t socklen_t;
#define NS_BAD (-1)
#define AF_INET 2
#define AF_INET6 10
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41
#define IPV6_V6ONLY 26
#define SOL_SOCKET 1
#define SO_TYPE 3
#define SO_REUSEADDR 2
#define SO_BROADCAST 6
#define SO_RCVTIMEO 20
#define AI_NUMERICHOST 4
#define F_GETFL 3
#define F_SETFL 4
#define O_NONBLOCK 04000
#define MSG_NOSIGNAL 0x4000
#define POLLIN 1
#define CLOCK_MONOTONIC 1
struct in_addr { uint32_t s_addr; };
struct in6_addr { uint8_t s6_addr[16]; };
struct sockaddr { uint16_t sa_family; char sa_data[14]; };
struct sockaddr_in { uint16_t sin_family; uint16_t sin_port; struct in_addr sin_addr; uint8_t sin_zero[8]; };
struct sockaddr_in6 { uint16_t sin6_family; uint16_t sin6_port; uint32_t sin6_flowinfo; struct in6_addr sin6_addr; uint32_t sin6_scope_id; };
#ifdef WZM_GLIBC
struct addrinfo { int ai_flags, ai_family, ai_socktype, ai_protocol; socklen_t ai_addrlen; struct sockaddr *ai_addr; char *ai_canonname; struct addrinfo *ai_next; };
#else
struct addrinfo { int ai_flags, ai_family, ai_socktype, ai_protocol; socklen_t ai_addrlen; char *ai_canonname; struct sockaddr *ai_addr; struct addrinfo *ai_next; };
#endif
struct pollfd { int fd; short events, revents; };
struct timeval { long tv_sec, tv_usec; };
struct wz_timespec { long tv_sec, tv_nsec; };
struct iovec { void *iov_base; size_t iov_len; };
struct msghdr { void *msg_name; socklen_t msg_namelen; struct iovec *msg_iov; size_t msg_iovlen; void *msg_control; size_t msg_controllen; int msg_flags; };
struct ifaddrs { struct ifaddrs *ifa_next; char *ifa_name; unsigned int ifa_flags; struct sockaddr *ifa_addr; struct sockaddr *ifa_netmask; struct sockaddr *ifa_broadaddr; void *ifa_data; };
typedef struct { int64_t p[5]; } pthread_mutex_t;   /* bionic arm64 / glibc x86_64: 40 bytes, all zero = PTHREAD_MUTEX_INITIALIZER */
typedef int pthread_once_t;
typedef unsigned long pthread_t;
#define PTHREAD_MUTEX_INITIALIZER {{0}}
#define PTHREAD_ONCE_INIT 0
static uint16_t htons(uint16_t v) { return (uint16_t)(v << 8 | v >> 8); }
static uint32_t htonl(uint32_t v) { return v << 24 | (v & 0xff00) << 8 | (v >> 8 & 0xff00) | v >> 24; }
#define ntohs htons
#define ntohl htonl
static int wz_v4mapped(const struct in6_addr *a) { for (int i = 0; i < 10; i++) if (a->s6_addr[i]) return 0; return a->s6_addr[10] == 0xff && a->s6_addr[11] == 0xff; }
static int wz_loop6(const struct in6_addr *a) { for (int i = 0; i < 15; i++) if (a->s6_addr[i]) return 0; return a->s6_addr[15] == 1; }
#define IN6_IS_ADDR_V4MAPPED(a) wz_v4mapped(a)
#define IN6_IS_ADDR_LOOPBACK(a) wz_loop6(a)
static const struct in6_addr wz_in6any = {{0}};
#define in6addr_any wz_in6any
int socket(int, int, int);
int bind(int, const struct sockaddr *, socklen_t);
int setsockopt(int, int, int, const void *, socklen_t);
int getsockopt(int, int, int, void *, socklen_t *);
int getsockname(int, struct sockaddr *, socklen_t *);
int close(int);
int fcntl(int, int, ...);
int poll(struct pollfd *, unsigned long, int);
long recv(int, void *, size_t, int);
int getaddrinfo(const char *, const char *, const struct addrinfo *, struct addrinfo **);
void freeaddrinfo(struct addrinfo *);
const char *inet_ntop(int, const void *, char *, socklen_t);
int inet_pton(int, const char *, void *);
int usleep(unsigned int);
int clock_gettime(int, struct wz_timespec *);
long time(long *);
int pthread_create(pthread_t *, const void *, void *(*)(void *), void *);
int pthread_detach(pthread_t);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
int pthread_mutex_init(pthread_mutex_t *, const void *);
int pthread_once(pthread_once_t *, void (*)(void));
uint32_t arc4random(void);
int *__errno(void);
int snprintf(char *, size_t, const char *, ...);
unsigned long long strtoull(const char *, char **, int);
long long strtoll(const char *, char **, int);
int atoi(const char *);
void *malloc(size_t);
void free(void *);
size_t strcspn(const char *, const char *);
int memcmp(const void *, const void *, size_t);
extern void *wzm_net_orig[];    /* the original sendto, recvfrom, connect, send, sendmsg, getifaddrs */
typedef long (*wz_sendto_t)(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
typedef long (*wz_recvfrom_t)(int, void *, size_t, int, struct sockaddr *, socklen_t *);
typedef int (*wz_connect_t)(int, const struct sockaddr *, socklen_t);
typedef long (*wz_send_t)(int, const void *, size_t, int);
typedef long (*wz_sendmsg_t)(int, const struct msghdr *, int);
typedef int (*wz_getifaddrs_t)(struct ifaddrs **);
/* the originals; while the JS side is still installing the hooks (a slot is 0) the system call itself */
long syscall(long, ...);
#ifdef WZM_GLIBC
enum { NR_sendto = 44, NR_recvfrom = 45, NR_connect = 42, NR_sendmsg = 46 };
#else
enum { NR_sendto = 206, NR_recvfrom = 207, NR_connect = 203, NR_sendmsg = 211 };
#endif
#define sendto(fd, b, n, f, t, l) (wzm_net_orig[0] ? ((wz_sendto_t)wzm_net_orig[0])(fd, b, n, f, t, l) : syscall(NR_sendto, (long)(fd), (b), (n), (long)(f), (t), (long)(l)))
#define recvfrom(fd, b, n, f, t, l) (wzm_net_orig[1] ? ((wz_recvfrom_t)wzm_net_orig[1])(fd, b, n, f, t, l) : syscall(NR_recvfrom, (long)(fd), (b), (n), (long)(f), (t), (l)))
#define connect(fd, t, l) (wzm_net_orig[2] ? ((wz_connect_t)wzm_net_orig[2])(fd, t, l) : (int)syscall(NR_connect, (long)(fd), (t), (long)(l)))
#define send(fd, b, n, f) (wzm_net_orig[3] ? ((wz_send_t)wzm_net_orig[3])(fd, b, n, f) : syscall(NR_sendto, (long)(fd), (b), (n), (long)(f), (void *)0, 0L))
#define o_sendmsg(fd, m, f) (wzm_net_orig[4] ? ((wz_sendmsg_t)wzm_net_orig[4])(fd, m, f) : syscall(NR_sendmsg, (long)(fd), (m), (long)(f)))
#define ns_close close
static void wz_log(const char *s);
#undef fprintf
#define fprintf(f, ...) do { char wz_lb[320]; snprintf(wz_lb, sizeof wz_lb, __VA_ARGS__); wz_log(wz_lb); } while (0)
#define fflush(f) ((void)0)
#define getenv(x) ((const char *)0)
static void ms_sleep(int ms) { usleep((unsigned)ms * 1000u); }
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
typedef SOCKET nsock_t;
#define NS_BAD INVALID_SOCKET
#define ns_close closesocket
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
static void ms_sleep(int ms) { Sleep((DWORD)ms); }
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <poll.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/time.h>
typedef int nsock_t;
#define NS_BAD (-1)
#define ns_close close
static void ms_sleep(int ms) { struct timespec t = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&t, NULL); }
#endif
#endif   /* WZM_CMODULE */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifdef WZM_CMODULE   /* the CModule has no include path: wzmnet.h's declarations */
int wzmnet_on(void); uint32_t wzmnet_vip(void); int wzmnet_is_vip(uint32_t a); void wzmnet_add_peer(const char *list);
int wzmnet_route(uint32_t dst, uint16_t dport, uint16_t sport, const void *buf, size_t n); int wzmnet_map_src(uint32_t *ip, uint16_t *port);
void wzmnet_cmd(const char *cmd); void wzmnet_cfg(char *out, size_t cap);
#else
#include "wzmnet.h"
#endif

extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int rt_setting_set(const char *sec, const char *key, const char *val);
extern int rt_settings_save(void);

#define VNET      0x0a4d0000u        /* 10.77.0.0/16 */
#define VMASK     0xffff0000u
#define VBCAST    0x0a4dffffu
#define MAXPEER   16
#define MAXCAND   8
#define MAXCALL   48
#define MAXPROXY  64
#define MAXALT    3
#define MAXGAME   64
#define MAXMEM    16
#define HDR       12
#define T_HELLO   1
#define T_ACK     2
#define T_DATA    3
#define T_KEEP    4
#define T_BYE     5
#define T_PING    6                  /* [ping] (2026-12-13) a connected peer: echo request (token = theirs), 8-byte timestamp */
#define T_PONG    7                  /* the echo (token = the asker's) */
#define T_PROBE   8                  /* a listed game before joining: echo request between addresses swapped over the inbox */
#define T_PROBE_ACK 9
#define MAXPROBE  32
#define PAYLOAD_BUDGET 1268          /* 1280 (IPv6 minimum MTU) - header */
#define TOPIC     "wzm-recompiled/1/"   /* the number is the network protocol: builds with another one do not see each other */
#define PUNCH_S   20.0
#define STUN_COOKIE 0x2112A442u

/* ---------------------------------------------------------------------------------------------------------------------
 * [private] encryption of the inbox messages: X25519 + XSalsa20-Poly1305 (NaCl "crypto_box"), SHA-512 for
 * player ids and passwords. Plain C in the style of TweetNaCl (public domain): no tables, no secret-dependent branches,
 * no 128-bit integers, so the phones' TinyCC compiles it too. Test vectors: tests/integration/net_crypto_harness.c. */
typedef int64_t cg[16];
typedef uint8_t cu8;
static int c_ver(const cu8 *x, const cu8 *y, int n) { uint32_t d = 0; for (int i = 0; i < n; i++) d |= x[i] ^ y[i]; return d == 0; }   /* constant time */
static uint32_t c_l32(const cu8 *x) { return (uint32_t)x[3] << 24 | (uint32_t)x[2] << 16 | (uint32_t)x[1] << 8 | x[0]; }
static void c_s32(cu8 *x, uint32_t u) { for (int i = 0; i < 4; i++) { x[i] = (cu8)u; u >>= 8; } }
static uint32_t c_rotl(uint32_t x, int c) { return x << c | x >> (32 - c); }
static void c_salsa(cu8 *out, const cu8 *in, const cu8 *k, int h) {   /* h: HSalsa20 (32 bytes out), else Salsa20 (64) */
    static const char sg[17] = "expand 32-byte k";
    uint32_t w[16], x[16], y[16], t[4]; int i, j, m;
    for (i = 0; i < 4; i++) { x[5 * i] = c_l32((const cu8 *)sg + 4 * i); x[1 + i] = c_l32(k + 4 * i); x[6 + i] = c_l32(in + 4 * i); x[11 + i] = c_l32(k + 16 + 4 * i); }
    for (i = 0; i < 16; i++) y[i] = x[i];
    for (i = 0; i < 20; i++) {
        for (j = 0; j < 4; j++) {
            for (m = 0; m < 4; m++) t[m] = x[(5 * j + 4 * m) % 16];
            t[1] ^= c_rotl(t[0] + t[3], 7); t[2] ^= c_rotl(t[1] + t[0], 9); t[3] ^= c_rotl(t[2] + t[1], 13); t[0] ^= c_rotl(t[3] + t[2], 18);
            for (m = 0; m < 4; m++) w[4 * j + (j + m) % 4] = t[m];
        }
        for (m = 0; m < 16; m++) x[m] = w[m];
    }
    if (h) for (i = 0; i < 4; i++) { c_s32(out + 4 * i, x[5 * i]); c_s32(out + 16 + 4 * i, x[6 + i]); }
    else for (i = 0; i < 16; i++) c_s32(out + 4 * i, x[i] + y[i]);
}
/* XSalsa20: xor m (or zeros) into c, the stream starts `skip` bytes in */
static void c_xor(cu8 *c, const cu8 *m, size_t n, const cu8 *nonce, const cu8 *k, size_t skip) {
    cu8 s[32], z[16], b[64]; size_t o = 0, pos = 0; uint32_t ctr = 0;
    c_salsa(s, nonce, k, 1);
    for (int i = 0; i < 16; i++) z[i] = i < 8 ? nonce[16 + i] : 0;
    while (o < n) {
        c_s32(z + 8, ctr++); c_salsa(b, z, s, 0);
        for (int i = 0; i < 64 && o < n; i++, pos++) if (pos >= skip) { c[o] = (m ? m[o] : 0) ^ b[i]; o++; }
    }
}
static void c_add1305(uint32_t *h, const uint32_t *c) { uint32_t u = 0; for (int j = 0; j < 17; j++) { u += h[j] + c[j]; h[j] = u & 255; u >>= 8; } }
static void c_poly(cu8 *out, const cu8 *m, size_t n, const cu8 *k) {
    static const uint32_t minusp[17] = {5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 252};
    uint32_t s, u, x[17], r[17], h[17], c[17], g[17]; int i, j;
    for (j = 0; j < 17; j++) r[j] = h[j] = 0;
    for (j = 0; j < 16; j++) r[j] = k[j];
    r[3] &= 15; r[4] &= 252; r[7] &= 15; r[8] &= 252; r[11] &= 15; r[12] &= 252; r[15] &= 15;
    while (n > 0) {
        for (j = 0; j < 17; j++) c[j] = 0;
        for (j = 0; j < 16 && (size_t)j < n; j++) c[j] = m[j];
        c[j] = 1; m += j; n -= (size_t)j;
        c_add1305(h, c);
        for (i = 0; i < 17; i++) { x[i] = 0; for (j = 0; j < 17; j++) x[i] += h[j] * ((j <= i) ? r[i - j] : 320 * r[i + 17 - j]); }
        for (i = 0; i < 17; i++) h[i] = x[i];
        u = 0;
        for (j = 0; j < 16; j++) { u += h[j]; h[j] = u & 255; u >>= 8; }
        u += h[16]; h[16] = u & 3; u = 5 * (u >> 2);
        for (j = 0; j < 16; j++) { u += h[j]; h[j] = u & 255; u >>= 8; }
        u += h[16]; h[16] = u;
    }
    for (j = 0; j < 17; j++) g[j] = h[j];
    c_add1305(h, minusp);
    s = (uint32_t)-(int32_t)(h[16] >> 7);
    for (j = 0; j < 17; j++) h[j] ^= s & (g[j] ^ h[j]);
    for (j = 0; j < 16; j++) c[j] = k[j + 16];
    c[16] = 0; c_add1305(h, c);
    for (j = 0; j < 16; j++) out[j] = (cu8)h[j];
}
/* out = 16-byte tag + ciphertext (NaCl's secretbox without the zero padding) */
static void c_seal(cu8 *out, const cu8 *m, size_t n, const cu8 *nonce, const cu8 *k) {
    cu8 pk[32]; c_xor(pk, NULL, 32, nonce, k, 0); c_xor(out + 16, m, n, nonce, k, 32); c_poly(out, out + 16, n, pk);
}
static int c_open(cu8 *m, const cu8 *in, size_t n, const cu8 *nonce, const cu8 *k) {   /* n = with the tag */
    cu8 pk[32], tag[16]; if (n < 16) return 0;
    c_xor(pk, NULL, 32, nonce, k, 0); c_poly(tag, in + 16, n - 16, pk);
    if (!c_ver(tag, in, 16)) return 0;
    c_xor(m, in + 16, n - 16, nonce, k, 32); return 1;
}
static void c_car(int64_t *o) { for (int i = 0; i < 16; i++) { o[i] += (int64_t)1 << 16; int64_t c = o[i] >> 16; o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15); o[i] -= c * 65536; } }
static void c_sel(int64_t *p, int64_t *q, int b) { int64_t c = ~((int64_t)b - 1); for (int i = 0; i < 16; i++) { int64_t t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; } }
static void c_pack(cu8 *o, const int64_t *n) {
    cg m, t; int i, j, b;
    for (i = 0; i < 16; i++) t[i] = n[i];
    c_car(t); c_car(t); c_car(t);
    for (j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1); b = (int)((m[15] >> 16) & 1); m[14] &= 0xffff;
        c_sel(t, m, 1 - b);
    }
    for (i = 0; i < 16; i++) { o[2 * i] = (cu8)(t[i] & 0xff); o[2 * i + 1] = (cu8)(t[i] >> 8); }
}
static void c_M(int64_t *o, const int64_t *a, const int64_t *b) {
    int64_t t[31]; int i, j;
    for (i = 0; i < 31; i++) t[i] = 0;
    for (i = 0; i < 16; i++) for (j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (i = 0; i < 16; i++) o[i] = t[i];
    c_car(o); c_car(o);
}
static void c_A(int64_t *o, const int64_t *a, const int64_t *b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void c_Z(int64_t *o, const int64_t *a, const int64_t *b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
/* q = n * p (X25519); p NULL = the base point. 0 = the result is zero (a bad key) */
static int c_x25519(cu8 *q, const cu8 *n, const cu8 *p) {
    static const int64_t k121665[16] = {0xDB41, 1};
    cu8 z[32]; cg x, a, b, c, d, e, f, g; int i, r; uint32_t nz = 0;
    for (i = 0; i < 32; i++) z[i] = n[i];
    z[31] = (n[31] & 127) | 64; z[0] &= 248;
    for (i = 0; i < 16; i++) x[i] = p ? p[2 * i] + ((int64_t)p[2 * i + 1] << 8) : (i ? 0 : 9);
    x[15] &= 0x7fff;
    for (i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (i = 254; i >= 0; i--) {
        r = (z[i >> 3] >> (i & 7)) & 1;
        c_sel(a, b, r); c_sel(c, d, r);
        c_A(e, a, c); c_Z(a, a, c); c_A(c, b, d); c_Z(b, b, d);
        c_M(d, e, e); c_M(f, a, a); c_M(a, c, a); c_M(c, b, e);
        c_A(e, a, c); c_Z(a, a, c); c_M(b, a, a); c_Z(c, d, f);
        c_M(a, c, k121665); c_A(a, a, d); c_M(c, c, a); c_M(a, d, f); c_M(d, b, x); c_M(b, e, e);
        c_sel(a, b, r); c_sel(c, d, r);
    }
    for (i = 0; i < 16; i++) g[i] = c[i];      /* 1 / c */
    for (i = 253; i >= 0; i--) { c_M(g, g, g); if (i != 2 && i != 4) c_M(g, g, c); }
    c_M(a, a, g); c_pack(q, a);
    for (i = 0; i < 32; i++) nz |= q[i];
    return nz != 0;
}
/* the NaCl box key of two players (the same on both sides) */
static int c_shared(cu8 *k, const cu8 *their_pub, const cu8 *my_sec) {
    static const cu8 z[16] = {0}; cu8 s[32];
    if (!c_x25519(s, my_sec, their_pub)) return 0;
    c_salsa(k, z, s, 1); return 1;
}
static uint64_t c_r64(uint64_t x, int c) { return x >> c | x << (64 - c); }
static void c_sha512(cu8 *out, const cu8 *m, size_t n) {
    static const uint64_t K[80] = {
        0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
        0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL, 0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
        0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
        0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
        0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL, 0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
        0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
        0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
        0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL, 0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
        0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
        0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL };
    uint64_t h[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL, 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
    cu8 b[128]; size_t o = 0, tot = (n + 17 + 127) / 128 * 128;
    for (; o < tot; o += 128) {
        uint64_t w[80], a[8]; int i;
        for (i = 0; i < 128; i++) { size_t p = o + (size_t)i; b[i] = p < n ? m[p] : p == n ? 0x80 : (p >= tot - 8) ? (cu8)((uint64_t)n * 8 >> (8 * (tot - 1 - p))) : 0; }
        for (i = 0; i < 16; i++) { w[i] = 0; for (int j = 0; j < 8; j++) w[i] = w[i] << 8 | b[8 * i + j]; }
        for (i = 16; i < 80; i++) w[i] = w[i - 16] + (c_r64(w[i - 15], 1) ^ c_r64(w[i - 15], 8) ^ w[i - 15] >> 7) + w[i - 7] + (c_r64(w[i - 2], 19) ^ c_r64(w[i - 2], 61) ^ w[i - 2] >> 6);
        for (i = 0; i < 8; i++) a[i] = h[i];
        for (i = 0; i < 80; i++) {
            uint64_t t1 = a[7] + (c_r64(a[4], 14) ^ c_r64(a[4], 18) ^ c_r64(a[4], 41)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
            uint64_t t2 = (c_r64(a[0], 28) ^ c_r64(a[0], 34) ^ c_r64(a[0], 39)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
            for (int j = 7; j > 0; j--) a[j] = a[j - 1];
            a[4] += t1; a[0] = t1 + t2;
        }
        for (i = 0; i < 8; i++) h[i] += a[i];
    }
    for (int i = 0; i < 64; i++) out[i] = (cu8)(h[i / 8] >> (56 - 8 * (i % 8)));
}
static void c_hex(char *out, const cu8 *b, size_t n) { static const char d[17] = "0123456789abcdef"; for (size_t i = 0; i < n; i++) { out[2 * i] = d[b[i] >> 4]; out[2 * i + 1] = d[b[i] & 15]; } out[2 * n] = 0; }
static int c_unhex(cu8 *out, const char *s, size_t n) {   /* exactly 2n hex digits first */
    for (size_t i = 0; i < 2 * n; i++) {
        int c = s[i], v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (v < 0) return 0;
        out[i / 2] = (cu8)(i & 1 ? out[i / 2] | v : v << 4);
    }
    return 1;
}
/* a player id is the hash of their key: a list entry or message with somebody else's key is noticed */
static uint64_t c_key_id(const cu8 *pub) { cu8 h[64]; c_sha512(h, pub, 32); uint64_t r = 0; for (int i = 0; i < 8; i++) r = r << 8 | h[i]; return r ? r : 1; }
/* slow on purpose, and tied to one host's key: what a fake host collects is no use at the real one, and guessing the
 * password from it costs this much per try */
#define PW_ROUNDS 16384
static void c_pw_key(cu8 *out32, const char *pw, const cu8 *host_pub) {
    cu8 b[64 + 32 + 16 + 8], h[64]; size_t l = strlen(pw); if (l > 16) l = 16;
    memset(b, 0, sizeof b); memcpy(b, "wzm-pw-1", 8); memcpy(b + 8, host_pub, 32); memcpy(b + 40, pw, l); b[56] = (cu8)l;
    c_sha512(h, b, 57);
    for (int i = 0; i < PW_ROUNDS; i++) { memcpy(b, h, 64); memcpy(b + 64, host_pub, 32); memcpy(b + 96, pw, l); c_sha512(h, b, 96 + l); }
    memcpy(out32, h, 32);
}
static void c_pw_proof(cu8 *out16, const cu8 *pwkey, const cu8 *joiner_pub, const cu8 *host_pub) {
    cu8 b[96], h[64]; memcpy(b, pwkey, 32); memcpy(b + 32, joiner_pub, 32); memcpy(b + 64, host_pub, 32);
    c_sha512(h, b, 96); memcpy(out16, h, 16);
}

typedef struct {
    uint32_t vip;                    /* 0 = free slot */
    uint64_t id;
    uint32_t token;                  /* theirs: put on everything we send them */
    struct sockaddr_in6 ep;          /* where we send to (IPv4 as v4-mapped) */
    struct sockaddr_in6 alt[MAXALT]; int nalt;   /* other paths they answered on: their packets from there count too */
    double last_rx, last_tx;
    /* stats since the last stats line */
    uint64_t tx_n, tx_b, rx_n, rx_b; uint32_t tx_max, rx_max;
    uint32_t tx_port_n[4], rx_port_n[4];   /* 3074 / 26016-26025 / other / broadcast fan-out */
    double game_t;                   /* [private] last packet to / from the game port 3074 */
    double born;                     /* [fullpeers] connected since */
    int rtt_ms; double rtt_t;        /* [ping] round trip over the carrier (smoothed), when it was last measured */
} Peer;
typedef struct { int peer; uint16_t src_port; nsock_t s; uint16_t lport; double used; } Proxy;   /* used: last packet ([fullpeers]) */
typedef struct { struct sockaddr_in6 ep; double until; } Call;   /* an introduced address: HELLO every 100 ms until `until` */
typedef struct { uint64_t id; char name[24], mode[24], map[32], st[8], sec[4]; int n, max; double seen; int ping; double ping_t, ask_t; int pw; cu8 pub[32]; int im; } Game;   /* pw: needs a password; im: in a match ([inmatch]) */
typedef struct { struct sockaddr_in6 ep; uint64_t game; double until; } Probe;   /* [ping] game 0 = a player asking us (host) */
typedef struct { uint64_t id; char c[240]; cu8 pub[32]; } Mem;                  /* host: players who asked to join, and their candidates */
typedef struct { char host[96]; int port; nsock_t s; volatile int up; pthread_mutex_t wmu; } Broker;

enum { J_IDLE, J_ASK, J_PUNCH, J_OK, J_FAIL };
static const char *const J_NAME[] = { "idle", "asking", "punching", "connected", "failed" };
/* all mutable state in one struct (Android: CModule globals are not writable, the JS side gives a zeroed cell) */
typedef struct {
    int g_on, g_port, g_bport;
    uint32_t g_vip, g_token; uint64_t g_id;
    nsock_t g_car, g_bc;
    Peer peers[MAXPEER];
    struct sockaddr_in6 cands[MAXCAND]; int ncand;       /* typed in: called once a second until they answer */
    Call calls[MAXCALL]; int ncall;
    Proxy proxies[MAXPROXY]; int nproxy;
    pthread_mutex_t mu;
    pthread_once_t once;
    /* our own addresses */
    struct sockaddr_in6 g_lan4, g_v6, g_pub4; int have_lan4, have_v6, have_pub4;
    struct sockaddr_in6 stun_srv[4]; int nstun; uint8_t stun_tid[12];
    volatile int g_addr_changed;
    /* server browser */
    Broker brokers[3]; int nbroker;
    Game games[MAXGAME];
    Mem mems[MAXMEM]; int nmem;
    int g_hosting; char g_ad[160]; volatile int g_ad_dirty, g_ad_gone;
    volatile int g_im;   /* [inmatch] we are in a match (lan:net_im from the menu script of every Lua state) */
    char g_name[24];
    uint64_t g_join_id; int g_join_st; double g_join_t, g_join_sent; char g_join_msg[80];
    char seen_m[64][12]; int nseen_m;
    Probe probes[MAXPROBE]; int nprobe; volatile double g_ping_until; double ping_win; int ping_n;   /* [ping] */
    /* [private] our key pair (new at every start), box keys already worked out, the hosted game's password */
    cu8 g_sec[32], g_pub[32];
    struct { uint64_t id; cu8 k[32]; } bk[32]; int nbk;
    char g_pw[16]; cu8 g_pwkey[32]; int g_pwkey_ok; double pw_win; int pw_bad;
    cu8 g_join_pub[32]; char g_join_pw[16]; int g_join_priv; char g_join_proof[40]; char g_join_why[8];
    /* rate limits and timers that were static locals */
    uint16_t own_ports[16]; int nown;   /* [ownports] ports the game itself has sent from, besides the usual ones */
    int said[16]; double stats_last, bc_next; uint64_t rnd_ctr;
    /* Android: connected UDP sockets, the log ring the JS side drains */
    struct { int fd; uint32_t ip; uint16_t port; } conn[32];
    pthread_mutex_t logmu; int log_head, log_tail, log_drop; char logr[64][320];
} WState;
#ifdef WZM_CMODULE
extern unsigned char wzm_net_state[];
#define W ((WState *)wzm_net_state)
int wzm_net_state_size(void) { return (int)sizeof(WState); }
#else
static WState W_s = { .g_on = -1, .g_port = 26100, .g_bport = 26101, .g_car = NS_BAD, .g_bc = NS_BAD, .mu = PTHREAD_MUTEX_INITIALIZER, .once = PTHREAD_ONCE_INIT, .logmu = PTHREAD_MUTEX_INITIALIZER };
#define W (&W_s)
#endif
#define g_on (W->g_on)
#define g_port (W->g_port)
#define g_bport (W->g_bport)
#define g_vip (W->g_vip)
#define g_token (W->g_token)
#define g_id (W->g_id)
#define g_car (W->g_car)
#define g_bc (W->g_bc)
#define peers (W->peers)
#define cands (W->cands)
#define ncand (W->ncand)
#define calls (W->calls)
#define ncall (W->ncall)
#define proxies (W->proxies)
#define nproxy (W->nproxy)
#define mu (W->mu)
#define once (W->once)
#define g_lan4 (W->g_lan4)
#define g_v6 (W->g_v6)
#define g_pub4 (W->g_pub4)
#define have_lan4 (W->have_lan4)
#define have_v6 (W->have_v6)
#define have_pub4 (W->have_pub4)
#define stun_srv (W->stun_srv)
#define nstun (W->nstun)
#define stun_tid (W->stun_tid)
#define g_addr_changed (W->g_addr_changed)
#define brokers (W->brokers)
#define nbroker (W->nbroker)
#define games (W->games)
#define mems (W->mems)
#define nmem (W->nmem)
#define g_hosting (W->g_hosting)
#define g_ad (W->g_ad)
#define g_ad_dirty (W->g_ad_dirty)
#define g_ad_gone (W->g_ad_gone)
#define g_name (W->g_name)
#define g_join_id (W->g_join_id)
#define g_join_st (W->g_join_st)
#define g_join_t (W->g_join_t)
#define g_join_sent (W->g_join_sent)
#define g_join_msg (W->g_join_msg)
#define seen_m (W->seen_m)
#define nseen_m (W->nseen_m)

#ifdef WZM_CMODULE
static double now_s(void) { struct wz_timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
#else
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
#endif
static const char *ep_text(const struct sockaddr_in6 *a, char *b, size_t n) {
    char h[64];
    if (IN6_IS_ADDR_V4MAPPED(&a->sin6_addr)) { struct in_addr v4; memcpy(&v4, a->sin6_addr.s6_addr + 12, 4); inet_ntop(AF_INET, &v4, h, sizeof h); snprintf(b, n, "%s:%u", h, ntohs(a->sin6_port)); }
    else { inet_ntop(AF_INET6, &a->sin6_addr, h, sizeof h); snprintf(b, n, "[%s]:%u", h, ntohs(a->sin6_port)); }
    return b;
}
static const char *vip_text(uint32_t v, char *b, size_t n) { snprintf(b, n, "%u.%u.%u.%u", v >> 24, (v >> 16) & 255, (v >> 8) & 255, v & 255); return b; }
/* the system's secure random numbers: keys, nonces, tokens. 0 = none (online play stays off then) */
static int rnd_bytes(uint8_t *b, size_t n) {
#if defined(WZM_CMODULE)
    for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(arc4random() >> 11);
    return 1;
#elif defined(_WIN32)
    return BCryptGenRandom(NULL, b, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    FILE *f = fopen("/dev/urandom", "rb"); if (!f) return 0;
    size_t k = fread(b, 1, n, f); fclose(f); return k == n;
#endif
}
static uint64_t rnd64(void) { uint64_t r = 0; if (!rnd_bytes((uint8_t *)&r, sizeof r)) r = 0; return r ? r : ++W->rnd_ctr; }
static uint32_t vip_of(uint64_t id) {
    uint64_t h = id * 0x9E3779B97F4A7C15ull; h ^= h >> 29;
    uint32_t a = (uint32_t)(h >> 8) & 255, b = (uint32_t)h & 255;
    if (a == 255) a = 254;
    if (b == 0) b = 1;
    if (b == 255) b = 254;
    return VNET | a << 8 | b;
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
/* one entry of a comma list: "1.2.3.4", "1.2.3.4:26100", "[2001:db8::1]:26100", "2001:db8::1", or (typed only) a host name */
static int parse_ep(const char *s, struct sockaddr_in6 *out, int numeric) {
    char seg[160], host[160]; unsigned port = (unsigned)g_port;
    while (*s == ' ') s++;
    size_t l = strcspn(s, ", ;");
    if (!l || l >= sizeof seg) return 0;
    memcpy(seg, s, l); seg[l] = 0;
    if (seg[0] == '[') {
        char *p = strchr(seg, ']'); if (!p) return 0;
        *p = 0; snprintf(host, sizeof host, "%s", seg + 1);
        if (p[1] == ':') port = (unsigned)atoi(p + 2);
    } else {
        char *c1 = strchr(seg, ':'), *c2 = strrchr(seg, ':');
        if (c1 && c1 == c2) { *c1 = 0; port = (unsigned)atoi(c1 + 1); }   /* one colon: host:port; more: bare IPv6 */
        snprintf(host, sizeof host, "%s", seg);
    }
    if (!port || port > 65535) return 0;
    struct addrinfo hints, *ai = NULL; memset(&hints, 0, sizeof hints); hints.ai_socktype = SOCK_DGRAM;
    if (numeric) hints.ai_flags = AI_NUMERICHOST;
    if (getaddrinfo(host, NULL, &hints, &ai) || !ai) return 0;
    memset(out, 0, sizeof *out); out->sin6_family = AF_INET6; out->sin6_port = htons((uint16_t)port);
    if (ai->ai_family == AF_INET) { uint8_t *b = out->sin6_addr.s6_addr; b[10] = b[11] = 0xff; memcpy(b + 12, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, 4); }
    else memcpy(&out->sin6_addr, &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr, 16);
    freeaddrinfo(ai);
    return 1;
}
static int same_ep(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b) { return a->sin6_port == b->sin6_port && !memcmp(&a->sin6_addr, &b->sin6_addr, 16); }
static int same_ip(const struct sockaddr_in6 *a, const struct sockaddr_in6 *b) { return !memcmp(&a->sin6_addr, &b->sin6_addr, 16); }
static void map4(struct sockaddr_in6 *o, uint32_t ip, uint16_t port) {   /* host order -> v4-mapped */
    memset(o, 0, sizeof *o); o->sin6_family = AF_INET6; o->sin6_port = htons(port);
    o->sin6_addr.s6_addr[10] = o->sin6_addr.s6_addr[11] = 0xff; wr32(o->sin6_addr.s6_addr + 12, ip);
}
/* path rank: 0 = same network (private / link-local / ULA), 1 = IPv6, 2 = public IPv4 */
static int ep_rank(const struct sockaddr_in6 *a) {
    const uint8_t *b = a->sin6_addr.s6_addr;
    if (IN6_IS_ADDR_V4MAPPED(&a->sin6_addr)) {
        uint32_t v = rd32(b + 12);
        if ((v >> 24) == 10 || (v >> 20) == 0xac1 || (v >> 16) == 0xc0a8 || (v >> 16) == 0xa9fe || (v >> 24) == 127) return 0;
        return 2;
    }
    if ((b[0] == 0xfe && (b[1] & 0xc0) == 0x80) || (b[0] & 0xfe) == 0xfc || IN6_IS_ADDR_LOOPBACK(&a->sin6_addr)) return 0;
    return 1;
}
static const char *RANK_NAME[] = { "lan", "ipv6", "ipv4" };
static void car_send(const struct sockaddr_in6 *to, int type, uint16_t sp, uint16_t dp, uint32_t token, const void *pl, size_t n) {
    uint8_t buf[HDR + 2048]; if (n > sizeof buf - HDR) n = sizeof buf - HDR;
    buf[0] = 'W'; buf[1] = 'Z'; buf[2] = 1; buf[3] = (uint8_t)type; wr16(buf + 4, sp); wr16(buf + 6, dp); wr32(buf + 8, token);
    if (n) memcpy(buf + HDR, pl, n);
    sendto(g_car, (const char *)buf, (int)(HDR + n), 0, (const struct sockaddr *)to, sizeof *to);
}
static size_t hello_payload(uint8_t *p, int flags) {
    wr32(p, (uint32_t)(g_id >> 32)); wr32(p + 4, (uint32_t)g_id); wr32(p + 8, g_vip); wr32(p + 12, g_token);
    wr16(p + 16, (uint16_t)g_port); p[18] = (uint8_t)flags;
    return 19;
}
static void send_hello(const struct sockaddr_in6 *to, int type) { uint8_t p[24]; size_t n = hello_payload(p, 0); car_send(to, type, 0, 0, 0, p, n); }
/* [ownports] what another player sends is handed to 127.0.0.1:<the port in the packet>, and that was any port: a player could send to
 * every program on this computer that listens there. Only the game's own now: 3074 (and the next ones, if that is taken), the search for games, and
 * whatever port the game has sent from itself. Under mu. */
static uint16_t tgt_lo, tgt_game, tgt_hi;   /* the target's ports: tgt_lo..tgt_game play, up to tgt_hi search for games */
void wzmnet_target_ports(uint16_t lo, uint16_t game, uint16_t hi) { tgt_lo = lo; tgt_game = game; tgt_hi = hi; }
static int game_port(uint16_t p) { return p == 3074 || (p && p >= tgt_lo && p <= tgt_game); }
static int own_port(uint16_t p) { if ((p && p >= tgt_lo && p <= tgt_hi) || (p >= 3074 && p <= 3090) || (p >= 26016 && p <= 26025)) return 1; for (int i = 0; i < W->nown; i++) if (W->own_ports[i] == p) return 1; return 0; }
static void own_port_add(uint16_t p) { if (p && !own_port(p)) { W->own_ports[W->nown < 16 ? W->nown++ : p % 16] = p; } }
static int port_class(uint16_t p) { return p == 3074 ? 0 : (p >= 26016 && p <= 26025) ? 1 : 2; }
/* [ping] (2026-12-13, user: "add ping time to the online lobby selection and inside the match") echo payload: our clock in us */
static void ts_put(uint8_t *p, double t) { uint64_t u = (uint64_t)(t * 1e6); wr32(p, (uint32_t)(u >> 32)); wr32(p + 4, (uint32_t)u); }
static int ts_rtt(const uint8_t *p, size_t n, double t) {
    if (n < 8) return -1;
    double s = (double)((uint64_t)rd32(p) << 32 | rd32(p + 4)) / 1e6, d = (t - s) * 1000;
    return (d >= 0 && d < 10000) ? (int)(d + 0.5) : -1;
}
static void probe_add(const struct sockaddr_in6 *a, uint64_t game, double secs) {   /* mu held */
    double t = now_s(); int i = -1;
    for (int k = 0; k < W->nprobe; k++) if (same_ep(&W->probes[k].ep, a) && W->probes[k].game == game) i = k;
    if (i < 0) {
        if (W->nprobe < MAXPROBE) i = W->nprobe++;
        else { i = 0; for (int k = 1; k < W->nprobe; k++) if (W->probes[k].until < W->probes[i].until) i = k; }
    }
    W->probes[i].ep = *a; W->probes[i].game = game; W->probes[i].until = t + secs;
}
static void probes_from_list(const char *list, uint64_t game, double secs) {   /* numeric candidates from the inbox */
    int n = 0;
    while (list && *list && n < 3) {   /* (LAN, IPv6, public IPv4: what cand_text sends) */
        while (*list == ',' || *list == ' ') list++;
        if (!*list || *list == ';') break;
        struct sockaddr_in6 a;
        if (parse_ep(list, &a, 1)) { pthread_mutex_lock(&mu); probe_add(&a, game, secs); pthread_mutex_unlock(&mu); n++; }
        list += strcspn(list, ",;");
    }
}
static int probe_ip_known(const struct sockaddr_in6 *a) {   /* mu held: an address someone introduced for probing, recently */
    double t = now_s();
    for (int k = 0; k < W->nprobe; k++) if (W->probes[k].until + 10 > t && same_ip(&W->probes[k].ep, a)) return 1;
    return 0;
}

/* the loopback proxy that delivers (peer, src_port) traffic to the game; called with mu held */
static Proxy *proxy_for(int pi, uint16_t sp) {
    double t = now_s(); int old = 0;
    for (int i = 0; i < nproxy; i++) { if (proxies[i].peer == pi && proxies[i].src_port == sp) { proxies[i].used = t; return &proxies[i]; } if (proxies[i].used < proxies[old].used) old = i; }
    /* [fullpeers] all in use: the one that was quiet for the longest makes room. A new socket, so a new port: a packet the game has not read yet keeps its sender */
    if (nproxy >= MAXPROXY && t - proxies[old].used < 10) return NULL;
    nsock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s == NS_BAD) return NULL;
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(0x7f000001);
    socklen_t al = sizeof a;
    if (bind(s, (struct sockaddr *)&a, sizeof a) || getsockname(s, (struct sockaddr *)&a, &al)) { ns_close(s); return NULL; }
#ifdef _WIN32
    { BOOL f = FALSE; DWORD br = 0; WSAIoctl(s, SIO_UDP_CONNRESET, &f, sizeof f, NULL, 0, &br, NULL, NULL); }
#endif
    Proxy *x = &proxies[old]; if (nproxy < MAXPROXY) x = &proxies[nproxy++]; else ns_close(x->s);
    x->peer = pi; x->src_port = sp; x->s = s; x->lport = ntohs(a.sin_port); x->used = t;
    return x;
}
static int peer_by_ep(const struct sockaddr_in6 *a) {
    for (int i = 0; i < MAXPEER; i++) if (peers[i].vip) {
        if (same_ep(&peers[i].ep, a)) return i;
        for (int k = 0; k < peers[i].nalt; k++) if (same_ep(&peers[i].alt[k], a)) return i;
    }
    return -1;
}
static int peer_by_vip(uint32_t v) { for (int i = 0; i < MAXPEER; i++) if (peers[i].vip == v) return i; return -1; }
/* [fullpeers] A connection lasted as long as both games ran: both sides keep it alive, and nobody says that he has left a lobby (T_BYE is
 * never sent). So after 16 different players in one evening, those of every earlier lobby counted in, the table was full: nobody new could connect
 * ("cannot reach the host") until the game was started again. Now a new player takes the place of the one who has not played with us for the longest. */
static double peer_quiet(const Peer *q, double t) { return t - (q->game_t > q->born ? q->game_t : q->born); }
#define QUIET_S 30
#define GONE_S 180   /* no packet of the game from him for so long: he has left the lobby (loading a map takes less) */
static int peer_slot(double t) {   /* mu held; a free place, -1 = everybody plays */
    int o = -1; char t2[24];
    for (int i = 0; i < MAXPEER; i++) { if (!peers[i].vip) return i; if (o < 0 || peer_quiet(&peers[i], t) > peer_quiet(&peers[o], t)) o = i; }
    if (peer_quiet(&peers[o], t) < QUIET_S) return -1;
    fprintf(stderr, "[p2p] no place left: peer %s, quiet for %.0f s, makes room\n", vip_text(peers[o].vip, t2, sizeof t2), peer_quiet(&peers[o], t));
    peers[o].vip = 0; return o;
}
/* may this address join our virtual LAN? same network, or introduced (typed in / broker) - any port of that IP, since a
 * NAT may give the other side's carrier a different public port than STUN saw. Called with mu held. */
static int ep_allowed(const struct sockaddr_in6 *a) {
    if (ep_rank(a) == 0) return 1;
    for (int k = 0; k < ncand; k++) if (same_ip(&cands[k], a)) return 1;
    double t = now_s();
    for (int k = 0; k < ncall; k++) if (calls[k].until + 120 > t && same_ip(&calls[k].ep, a)) return 1;
    for (int i = 0; i < MAXPEER; i++) if (peers[i].vip && same_ip(&peers[i].ep, a)) return 1;
    return 0;
}
/* [private] may this player's game traffic pass? Only a host with a password says no: to everyone who didn't prove it
 * (the same network's beacon and typed addresses connect without asking). Called with mu held. */
static int peer_may_play(const Peer *q) {
    if (!g_hosting || !W->g_pw[0]) return 1;
    for (int k = 0; k < nmem; k++) if (mems[k].id == q->id) return 1;
    return 0;
}
static void call_add(const struct sockaddr_in6 *a, double secs) {   /* mu held */
    double t = now_s();
    for (int k = 0; k < ncall; k++) if (same_ep(&calls[k].ep, a)) { if (calls[k].until < t + secs) calls[k].until = t + secs; return; }
    if (ncall == MAXCALL) { int o = 0; for (int k = 1; k < ncall; k++) if (calls[k].until < calls[o].until) o = k; calls[o] = calls[--ncall]; }
    calls[ncall].ep = *a; calls[ncall].until = t + secs; ncall++;
}
static void calls_from_list(const char *list, double secs, const char *why) {   /* candidates from the broker: numeric only */
    char t[80]; int n = 0;   /* at most 4: a player has 3, and a longer list would push out the calls to the others or make us send to whom a stranger likes */
    while (list && *list && *list != ';' && n < 4) {
        while (*list == ',' || *list == ' ') list++;
        if (!*list || *list == ';') break;
        struct sockaddr_in6 a;
        if (parse_ep(list, &a, 1)) { pthread_mutex_lock(&mu); call_add(&a, secs); pthread_mutex_unlock(&mu);
            if (n++ < 6) fprintf(stderr, "[net] %s: punching %s\n", why, ep_text(&a, t, sizeof t)); }
        list += strcspn(list, ",;");
    }
    fflush(stderr);
}

static void on_hello(const struct sockaddr_in6 *from, const uint8_t *p, size_t n, int type) {
    if (n < 16) return;
    uint64_t id = (uint64_t)rd32(p) << 32 | rd32(p + 4); uint32_t vip = rd32(p + 8), tok = rd32(p + 12);
    char t1[80], t2[24];
    if ((vip & VMASK) != VNET || vip == VBCAST || id == g_id) return;
    if (vip == g_vip) {  if (W->said[1]++ < 5) fprintf(stderr, "[p2p] %s has OUR virtual address %s (id clash): restart the game on one of them\n", ep_text(from, t1, sizeof t1), vip_text(vip, t2, sizeof t2)); return; }
    pthread_mutex_lock(&mu);
    if (!ep_allowed(from)) { pthread_mutex_unlock(&mu);  if (W->said[2]++ < 10) { fprintf(stderr, "[p2p] HELLO from %s ignored (not introduced)\n", ep_text(from, t1, sizeof t1)); fflush(stderr); } return; }
    int i = peer_by_vip(vip), fresh = 0, moved = 0;
    if (i >= 0 && peers[i].id != id) { pthread_mutex_unlock(&mu); fprintf(stderr, "[p2p] two players claim %s: ignoring %s\n", vip_text(vip, t2, sizeof t2), ep_text(from, t1, sizeof t1)); return; }
    /* a new player at the address of an old one: that game was restarted (new id every start). Without this the old entry
     * took all its packets, the new one timed out after 60 s and calls to the address were skipped: no rejoin */
    for (int k = 0, o; k < MAXPEER && (o = peer_by_ep(from)) >= 0 && peers[o].id != id; k++) {
        fprintf(stderr, "[p2p] peer %s replaced (its game was restarted)\n", vip_text(peers[o].vip, t2, sizeof t2)); peers[o].vip = 0; }
    if (i < 0) { i = peer_slot(now_s()); if (i < 0) { pthread_mutex_unlock(&mu); return; } fresh = 1; memset(&peers[i], 0, sizeof peers[i]); peers[i].born = now_s(); }
    Peer *q = &peers[i];
    if (fresh) q->ep = *from;
    else if (!same_ep(&q->ep, from)) {
        int known = 0; for (int k = 0; k < q->nalt; k++) known |= same_ep(&q->alt[k], from);
        if (ep_rank(from) < ep_rank(&q->ep)) {   /* a better path: send there from now on, keep the old one for receiving */
            if (q->nalt < MAXALT) q->alt[q->nalt++] = q->ep; else q->alt[MAXALT - 1] = q->ep;
            q->ep = *from; moved = 1;
        } else if (!known) { if (q->nalt < MAXALT) q->alt[q->nalt++] = *from; else q->alt[MAXALT - 1] = *from; }
    }
    q->vip = vip; q->id = id; q->token = tok; q->last_rx = now_s();
    pthread_mutex_unlock(&mu);
    if (fresh || moved) { fprintf(stderr, "[p2p] peer %s %s via %s (%s)\n", vip_text(vip, t2, sizeof t2), fresh ? "connected" : "moved", ep_text(from, t1, sizeof t1), RANK_NAME[ep_rank(from)]); fflush(stderr); }
    if (type == T_HELLO) send_hello(from, T_ACK);
}
static void on_data(const struct sockaddr_in6 *from, uint16_t sp, uint16_t dp, uint32_t tok, const uint8_t *p, size_t n) {
    if (tok != g_token) return;
    pthread_mutex_lock(&mu);
    int i = peer_by_ep(from);
    if (i < 0) { pthread_mutex_unlock(&mu); return; }
    if (!peer_may_play(&peers[i])) { pthread_mutex_unlock(&mu); char t2[24]; if (W->said[7]++ < 5) { fprintf(stderr, "[net] private game: packets from %s ignored (no password given)\n", vip_text(peers[i].vip, t2, sizeof t2)); fflush(stderr); } return; }
    if (!own_port(dp)) { pthread_mutex_unlock(&mu); char t2[24]; if (W->said[9]++ < 5) { fprintf(stderr, "[net] packets from %s to port %u ignored: not a port of the game\n", vip_text(peers[i].vip, t2, sizeof t2), dp); fflush(stderr); } return; }
    Peer *q = &peers[i]; q->last_rx = now_s(); if (game_port(dp) || game_port(sp)) q->game_t = q->last_rx; q->rx_n++; q->rx_b += n; if (n > q->rx_max) q->rx_max = (uint32_t)n; q->rx_port_n[port_class(dp)]++;
    Proxy *x = proxy_for(i, sp);
    nsock_t s = x ? x->s : NS_BAD;
    pthread_mutex_unlock(&mu);
    if (s == NS_BAD) return;
    struct sockaddr_in to; memset(&to, 0, sizeof to); to.sin_family = AF_INET; to.sin_addr.s_addr = htonl(0x7f000001); to.sin_port = htons(dp);
    sendto(s, (const char *)p, (int)n, 0, (struct sockaddr *)&to, sizeof to);
}
/* STUN binding response on the carrier: our public address as the internet sees the carrier */
static void on_stun(const uint8_t *b, size_t n) {
    if (n < 20 || rd16(b) != 0x0101 || rd32(b + 4) != STUN_COOKIE || memcmp(b + 8, stun_tid, 12)) return;
    size_t len = rd16(b + 2), o = 20; if (len + 20 > n) return;
    while (o + 4 <= 20 + len) {
        uint16_t at = rd16(b + o), al = rd16(b + o + 2); const uint8_t *v = b + o + 4;
        if (o + 4 + al > 20 + len) break;
        if ((at == 0x0020 || at == 0x0001) && al >= 8 && v[1] == 1) {   /* (XOR-)MAPPED-ADDRESS, IPv4 */
            uint16_t port = rd16(v + 2); uint32_t ip = rd32(v + 4);
            if (at == 0x0020) { port ^= (uint16_t)(STUN_COOKIE >> 16); ip ^= STUN_COOKIE; }
            struct sockaddr_in6 a; map4(&a, ip, port);
            pthread_mutex_lock(&mu); int ch = !have_pub4 || !same_ep(&g_pub4, &a); g_pub4 = a; have_pub4 = 1; pthread_mutex_unlock(&mu);
            if (ch) { char t[80]; fprintf(stderr, "[net] public IPv4 address (STUN): %s%s\n", ep_text(&a, t, sizeof t), port != g_port ? " (the router changes the port)" : ""); fflush(stderr); }
            if (at == 0x0020) return;
        }
        o += 4 + ((al + 3u) & ~3u);
    }
}
static void stats(double t) {
    if (t - W->stats_last < 10) return; W->stats_last = t;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < MAXPEER; i++) { Peer *q = &peers[i]; if (!q->vip || !(q->tx_n | q->rx_n)) continue;
        char t1[80], t2[24];
        fprintf(stderr, "[p2p] stats %s (%s) 10s: tx %llu pkts %llu B max %u [3074 %u, disc %u, other %u, bcast %u] | rx %llu pkts %llu B max %u [3074 %u, disc %u, other %u]%s\n",
            vip_text(q->vip, t2, sizeof t2), ep_text(&q->ep, t1, sizeof t1), (unsigned long long)q->tx_n, (unsigned long long)q->tx_b, q->tx_max,
            q->tx_port_n[0], q->tx_port_n[1], q->tx_port_n[2], q->tx_port_n[3], (unsigned long long)q->rx_n, (unsigned long long)q->rx_b, q->rx_max,
            q->rx_port_n[0], q->rx_port_n[1], q->rx_port_n[2], (q->tx_max > PAYLOAD_BUDGET || q->rx_max > PAYLOAD_BUDGET) ? " OVER 1268-BYTE BUDGET" : "");
        q->tx_n = q->tx_b = q->rx_n = q->rx_b = 0; q->tx_max = q->rx_max = 0; memset(q->tx_port_n, 0, sizeof q->tx_port_n); memset(q->rx_port_n, 0, sizeof q->rx_port_n); }
    pthread_mutex_unlock(&mu);
    fflush(stderr);
}
/* LAN beacon socket (IPv4, [net] p2p_beacon, shared by every p2p game on this PC): beacons from other p2p players on this network -> HELLO to their carrier */
static void beacon_tick(double t) {
    if (g_bc == NS_BAD) return;
    if (t >= W->bc_next) {
        W->bc_next = t + 3;
        uint8_t buf[HDR + 24]; buf[0] = 'W'; buf[1] = 'Z'; buf[2] = 1; buf[3] = T_HELLO; wr16(buf + 4, 0); wr16(buf + 6, 0); wr32(buf + 8, 0);
        size_t n = hello_payload(buf + HDR, 1);
        struct sockaddr_in to; memset(&to, 0, sizeof to); to.sin_family = AF_INET; to.sin_addr.s_addr = htonl(0xffffffffu); to.sin_port = htons((uint16_t)g_bport);
        sendto(g_bc, (const char *)buf, (int)(HDR + n), 0, (struct sockaddr *)&to, sizeof to);
    }
    for (int k = 0; k < 16; k++) {
        uint8_t b[128]; struct sockaddr_in from; socklen_t fl = sizeof from;
        int r = (int)recvfrom(g_bc, (char *)b, sizeof b, 0, (struct sockaddr *)&from, &fl);
        if (r < HDR + 19) break;
        if (b[0] != 'W' || b[1] != 'Z' || b[2] != 1 || b[3] != T_HELLO || !(b[HDR + 18] & 1)) continue;
        uint64_t id = (uint64_t)rd32(b + HDR) << 32 | rd32(b + HDR + 4); uint32_t vip = rd32(b + HDR + 8);
        if (id == g_id || (vip & VMASK) != VNET) continue;
        struct sockaddr_in6 a; map4(&a, ntohl(from.sin_addr.s_addr), rd16(b + HDR + 16));
        if (ep_rank(&a) != 0) continue;
        pthread_mutex_lock(&mu); int have = peer_by_vip(vip) >= 0; if (!have) call_add(&a, 5); pthread_mutex_unlock(&mu);
        if (!have) {  char t1[80]; if (W->said[3]++ < 10) { fprintf(stderr, "[net] p2p player on this network at %s: calling\n", ep_text(&a, t1, sizeof t1)); fflush(stderr); } }
    }
}
static void *car_main(void *arg) {
    (void)arg; uint8_t buf[4096]; double next_hello = 0, next_punch = 0, next_keep = 0, next_ping = 0, next_probe = 0;
    for (;;) {
        struct sockaddr_in6 from; socklen_t fl = sizeof from;
        int r = (int)recvfrom(g_car, (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        double t = now_s();
        if (r >= HDR && buf[0] == 'W' && buf[1] == 'Z' && buf[2] == 1 && from.sin6_family == AF_INET6) {
            int type = buf[3]; uint16_t sp = rd16(buf + 4), dp = rd16(buf + 6); uint32_t tok = rd32(buf + 8);
            if (type == T_HELLO || type == T_ACK) on_hello(&from, buf + HDR, (size_t)r - HDR, type);
            else if (type == T_DATA) on_data(&from, sp, dp, tok, buf + HDR, (size_t)r - HDR);
            else if (type == T_KEEP && tok == g_token) { pthread_mutex_lock(&mu); int i = peer_by_ep(&from); if (i >= 0) peers[i].last_rx = t; pthread_mutex_unlock(&mu); }
            else if (type == T_PING && tok == g_token) {   /* [ping] a connected peer asks: echo with its token */
                pthread_mutex_lock(&mu); int i = peer_by_ep(&from); uint32_t pt = i >= 0 ? peers[i].token : 0; if (i >= 0) peers[i].last_rx = t; pthread_mutex_unlock(&mu);
                if (i >= 0) car_send(&from, T_PONG, 0, 0, pt, buf + HDR, (size_t)r - HDR > 8 ? 8 : (size_t)r - HDR);
            } else if (type == T_PONG && tok == g_token) {
                int ms = ts_rtt(buf + HDR, (size_t)r - HDR, t);
                pthread_mutex_lock(&mu); int i = peer_by_ep(&from);
                if (i >= 0 && ms >= 0) { Peer *q = &peers[i]; q->rtt_ms = (q->rtt_t > 0 && t - q->rtt_t < 30) ? (q->rtt_ms * 3 + ms + 2) / 4 : ms; q->rtt_t = t; q->last_rx = t; }
                pthread_mutex_unlock(&mu);
            } else if (type == T_PROBE || type == T_PROBE_ACK) {   /* [ping] a listed game / a player looking at the list */
                pthread_mutex_lock(&mu); int ok = probe_ip_known(&from); pthread_mutex_unlock(&mu);
                if (ok && type == T_PROBE) car_send(&from, T_PROBE_ACK, 0, 0, 0, buf + HDR, (size_t)r - HDR > 8 ? 8 : (size_t)r - HDR);
                else if (ok) {
                    int ms = ts_rtt(buf + HDR, (size_t)r - HDR, t);
                    pthread_mutex_lock(&mu);
                    for (int k = 0; k < W->nprobe; k++) { Probe *pr = &W->probes[k]; if (!pr->game || !same_ip(&pr->ep, &from)) continue;
                        for (int g = 0; g < MAXGAME; g++) if (games[g].id == pr->game && ms >= 0) {
                            if (games[g].ping_t <= 0 || t - games[g].ping_t > 5 || ms < games[g].ping) games[g].ping = ms;
                            games[g].ping_t = t; }
                        uint64_t gid = pr->game; for (int j = 0; j < W->nprobe; j++) if (W->probes[j].game == gid) W->probes[j].until = t;   /* answered: done */
                        break; }
                    pthread_mutex_unlock(&mu);
                }
            }
            else if (type == T_BYE && tok == g_token) { pthread_mutex_lock(&mu); int i = peer_by_ep(&from); char t2[24];
                if (i >= 0) { fprintf(stderr, "[p2p] peer %s left\n", vip_text(peers[i].vip, t2, sizeof t2)); peers[i].vip = 0; } pthread_mutex_unlock(&mu); }
        } else if (r >= 20 && (buf[0] & 0xc0) == 0) on_stun(buf, (size_t)r);
        if (t >= next_hello) {   /* typed-in addresses without an answer yet: HELLO once a second */
            next_hello = t + 1;
            struct sockaddr_in6 c[MAXCAND]; int nc;
            pthread_mutex_lock(&mu); nc = ncand; memcpy(c, cands, sizeof c[0] * nc);
            for (int k = 0; k < nc; k++) if (peer_by_ep(&c[k]) >= 0) { c[k] = c[--nc]; k--; }
            pthread_mutex_unlock(&mu);
            for (int k = 0; k < nc; k++) send_hello(&c[k], T_HELLO);
        }
        if (t >= next_punch) {   /* introduced addresses (broker, LAN beacon): HELLO every 100 ms while the call lasts */
            next_punch = t + 0.1;
            struct sockaddr_in6 c[MAXCALL]; int nc = 0;
            pthread_mutex_lock(&mu);
            for (int k = 0; k < ncall; k++) if (calls[k].until > t && peer_by_ep(&calls[k].ep) < 0) c[nc++] = calls[k].ep;
            pthread_mutex_unlock(&mu);
            for (int k = 0; k < nc; k++) send_hello(&c[k], T_HELLO);
        }
        if (t >= next_ping) {    /* [ping] every 2 s to each connected peer (older builds don't answer: no ping shown) */
            next_ping = t + 2; uint8_t ts[8]; ts_put(ts, t);
            pthread_mutex_lock(&mu);
            for (int i = 0; i < MAXPEER; i++) if (peers[i].vip) car_send(&peers[i].ep, T_PING, 0, 0, peers[i].token, ts, 8);
            pthread_mutex_unlock(&mu);
        }
        if (t >= next_probe) {   /* [ping] probes to the swapped addresses every 250 ms while they last (both sides: opens the NATs) */
            next_probe = t + 0.25; uint8_t ts[8]; ts_put(ts, t);
            struct sockaddr_in6 c[MAXPROBE]; int nc = 0;
            pthread_mutex_lock(&mu);
            for (int k = 0; k < W->nprobe; k++) if (W->probes[k].until > t) c[nc++] = W->probes[k].ep;
            pthread_mutex_unlock(&mu);
            for (int k = 0; k < nc; k++) car_send(&c[k], T_PROBE, 0, 0, 0, ts, 8);
        }
        if (t >= next_keep) {    /* keepalive every 15 s; a peer silent for 60 s is dropped */
            next_keep = t + 15;
            pthread_mutex_lock(&mu);
            for (int i = 0; i < MAXPEER; i++) { Peer *q = &peers[i]; if (!q->vip) continue;
                if (t - q->last_rx > 60) { char t2[24]; fprintf(stderr, "[p2p] peer %s timed out\n", vip_text(q->vip, t2, sizeof t2)); q->vip = 0; continue; }
                car_send(&q->ep, T_KEEP, 0, 0, q->token, NULL, 0); }
            pthread_mutex_unlock(&mu);
        }
        beacon_tick(t);
        stats(t);
    }
    return NULL;
}
static void add_cands(const char *list) {
    if (!list) return;
    char t[80];
    while (*list) {
        while (*list == ',' || *list == ' ') list++;
        if (!*list) break;
        struct sockaddr_in6 a;
        if (parse_ep(list, &a, 0)) { pthread_mutex_lock(&mu); int dup = 0; for (int k = 0; k < ncand; k++) dup |= same_ep(&cands[k], &a);
            if (!dup && ncand < MAXCAND) { cands[ncand++] = a; fprintf(stderr, "[p2p] will call %s\n", ep_text(&a, t, sizeof t)); } pthread_mutex_unlock(&mu); }
        else fprintf(stderr, "[p2p] can't use peer address '%.*s'\n", (int)strcspn(list, ","), list);
        list += strcspn(list, ",");
    }
    fflush(stderr);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * our addresses: LAN IPv4 / global IPv6 of the default route (connect a UDP socket, no packet is sent), STUN for IPv4 */
static int route_addr(int fam, struct sockaddr_in6 *out) {
    nsock_t s = socket(fam, SOCK_DGRAM, IPPROTO_UDP); if (s == NS_BAD) return 0;
    int ok = 0;
    if (fam == AF_INET) {
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons(53); a.sin_addr.s_addr = htonl(0x08080808);
        struct sockaddr_in me; socklen_t ml = sizeof me;
        if (!connect(s, (struct sockaddr *)&a, sizeof a) && !getsockname(s, (struct sockaddr *)&me, &ml) && me.sin_addr.s_addr) { map4(out, ntohl(me.sin_addr.s_addr), (uint16_t)g_port); ok = 1; }
    } else {
        struct sockaddr_in6 a; memset(&a, 0, sizeof a); a.sin6_family = AF_INET6; a.sin6_port = htons(53);
        inet_pton(AF_INET6, "2001:4860:4860::8888", &a.sin6_addr);
        struct sockaddr_in6 me; socklen_t ml = sizeof me;
        if (!connect(s, (struct sockaddr *)&a, sizeof a) && !getsockname(s, (struct sockaddr *)&me, &ml) && ep_rank(&me) == 1 && !IN6_IS_ADDR_V4MAPPED(&me.sin6_addr)) {
            memset(out, 0, sizeof *out); out->sin6_family = AF_INET6; out->sin6_addr = me.sin6_addr; out->sin6_port = htons((uint16_t)g_port); ok = 1; }
    }
    ns_close(s);
    return ok;
}
static void stun_resolve(void) {
    const char *list = rt_setting("net", "stun", NULL); if (!list || !*list) list = "stun.l.google.com:19302,stun.cloudflare.com:3478";
    nstun = 0;
    while (*list && nstun < 4) {
        while (*list == ',' || *list == ' ') list++;
        char hp[100]; size_t l = strcspn(list, ","); if (!l) break; if (l >= sizeof hp) l = sizeof hp - 1;
        memcpy(hp, list, l); hp[l] = 0; list += strcspn(list, ",");
        char *c = strrchr(hp, ':'); const char *port = c ? c + 1 : "3478"; if (c) *c = 0;
        struct addrinfo hints, *ai = NULL; memset(&hints, 0, sizeof hints); hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(hp, port, &hints, &ai) || !ai) { fprintf(stderr, "[net] STUN server %s: no address\n", hp); continue; }
        struct sockaddr_in *v = (struct sockaddr_in *)ai->ai_addr; map4(&stun_srv[nstun++], ntohl(v->sin_addr.s_addr), ntohs(v->sin_port));
        freeaddrinfo(ai);
    }
    fflush(stderr);
}
static void stun_ask(void) {
    uint8_t b[20]; wr16(b, 0x0001); wr16(b + 2, 0); wr32(b + 4, STUN_COOKIE);
    for (int k = 0; k < 12; k++) stun_tid[k] = (uint8_t)rnd64();
    memcpy(b + 8, stun_tid, 12);
    for (int k = 0; k < nstun; k++) sendto(g_car, (const char *)b, 20, 0, (struct sockaddr *)&stun_srv[k], sizeof stun_srv[k]);
}
/* our LAN IPv4 / global IPv6 now (cheap: no packet); returns 1 if they changed */
static int addr_refresh(int quiet) {
    struct sockaddr_in6 a4, a6; int h4 = route_addr(AF_INET, &a4), h6 = route_addr(AF_INET6, &a6);
    pthread_mutex_lock(&mu); int ch = h4 != have_lan4 || h6 != have_v6 || (h4 && !same_ep(&a4, &g_lan4)) || (h6 && !same_ep(&a6, &g_v6));
    if (h4) g_lan4 = a4;
    if (h6) g_v6 = a6;
    have_lan4 = h4; have_v6 = h6;
    if (ch) have_pub4 = 0;   /* another network: the public address is unknown until STUN answers again */
    pthread_mutex_unlock(&mu);
    if (ch) { g_addr_changed = 1; if (!quiet) { char t1[80], t2[80]; fprintf(stderr, "[net] our addresses: home network %s, IPv6 %s\n", h4 ? ep_text(&a4, t1, sizeof t1) : "-", h6 ? ep_text(&a6, t2, sizeof t2) : "none"); fflush(stderr); } }
    return ch;
}
/* our candidates as "a,b,c" (no quotes, no ';'); the addresses are looked up again first (network changes) */
static void cand_text(char *b, size_t n) {
    char t[80]; size_t o = 0; b[0] = 0;
    addr_refresh(0);
    pthread_mutex_lock(&mu);
    struct sockaddr_in6 l[3]; int nl = 0;
    if (have_lan4) l[nl++] = g_lan4;
    if (have_v6) l[nl++] = g_v6;
    if (have_pub4 && !(have_lan4 && same_ep(&g_pub4, &g_lan4))) l[nl++] = g_pub4;
    pthread_mutex_unlock(&mu);
    for (int k = 0; k < nl && o + 2 < n; k++) { int w = snprintf(b + o, n - o, "%s%s", o ? "," : "", ep_text(&l[k], t, sizeof t)); if (w < 0 || (size_t)w >= n - o) break; o += (size_t)w; }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * MQTT 3.1.1 (plain TCP, QoS 0): one thread per broker */
static int wait_rd(nsock_t s, int ms) {
#if defined WZM_CMODULE || !defined _WIN32   /* Linux: select() cannot take a socket number from 1024 on (the file limit is raised, shims_io.c) */
    struct pollfd p; p.fd = s; p.events = POLLIN; p.revents = 0;
    int k = poll(&p, 1, ms); return k < 0 ? -1 : k > 0;
#else
    fd_set r; FD_ZERO(&r); FD_SET(s, &r); struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    int k = select((int)s + 1, &r, NULL, NULL, &tv); return k < 0 ? -1 : k > 0;
#endif
}
static int recv_exact(nsock_t s, uint8_t *b, size_t n, int ms) {
    size_t got = 0; double end = now_s() + ms / 1000.0;
    while (got < n) {
        int w = wait_rd(s, 500); if (w < 0) return 0;
        if (!w) { if (now_s() > end) return 0; continue; }
        int r = (int)recv(s, (char *)b + got, (int)(n - got), 0); if (r <= 0) return 0; got += (size_t)r;
    }
    return 1;
}
static int send_all(nsock_t s, const uint8_t *b, size_t n) {
    while (n) { int w = (int)send(s, (const char *)b, (int)n, MSG_NOSIGNAL); if (w <= 0) return 0; b += w; n -= (size_t)w; }
    return 1;
}
static size_t put_str(uint8_t *p, const char *s, size_t n) { wr16(p, (uint16_t)n); memcpy(p + 2, s, n); return n + 2; }
static int mq_send(Broker *b, int type, const uint8_t *body, size_t n) {
    uint8_t h[5]; size_t hl = 1; h[0] = (uint8_t)type;
    size_t x = n; do { uint8_t d = x % 128; x /= 128; if (x) d |= 128; h[hl++] = d; } while (x && hl < 5);
    pthread_mutex_lock(&b->wmu);
    int ok = b->s != NS_BAD && send_all(b->s, h, hl) && (!n || send_all(b->s, body, n));
    pthread_mutex_unlock(&b->wmu);
    return ok;
}
static int mq_publish(Broker *b, const char *topic, const char *msg, int retain) {
    uint8_t p[2800]; size_t tl = strlen(topic), ml = strlen(msg); if (tl + ml + 2 > sizeof p) return 0;
    size_t o = put_str(p, topic, tl); memcpy(p + o, msg, ml); o += ml;
    return mq_send(b, 0x30 | (retain ? 1 : 0), p, o);
}
static int pub_all(const char *topic, const char *msg, int retain) {
    int n = 0; for (int k = 0; k < nbroker; k++) if (brokers[k].up && mq_publish(&brokers[k], topic, msg, retain)) n++;
    return n;
}
static void on_mqtt(const char *topic, const char *msg, int live);
static nsock_t tcp_connect(const char *host, int port) {
    char ps[8]; snprintf(ps, sizeof ps, "%d", port);
    struct addrinfo hints, *ai = NULL, *a; memset(&hints, 0, sizeof hints); hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &ai) || !ai) return NS_BAD;
    nsock_t s = NS_BAD;
    for (a = ai; a; a = a->ai_next) {
        s = socket(a->ai_family, SOCK_STREAM, IPPROTO_TCP); if (s == NS_BAD) continue;
        if (!connect(s, a->ai_addr, (int)a->ai_addrlen)) break;
        ns_close(s); s = NS_BAD;
    }
    freeaddrinfo(ai);
    return s;
}
static void *broker_main(void *arg) {
    Broker *b = (Broker *)arg; int fails = 0;
    char cid[40], will[80], sub1[80], sub2[80];
    snprintf(cid, sizeof cid, "wzm-%016llx", (unsigned long long)g_id);
    snprintf(will, sizeof will, TOPIC "games/%016llx", (unsigned long long)g_id);
    snprintf(sub1, sizeof sub1, TOPIC "games/+");
    snprintf(sub2, sizeof sub2, TOPIC "in/%016llx", (unsigned long long)g_id);
    for (;;) {
        nsock_t s = tcp_connect(b->host, b->port);
        if (s == NS_BAD) { if (fails++ < 3) { fprintf(stderr, "[net] game list: can't reach broker %s:%d\n", b->host, b->port); fflush(stderr); } ms_sleep(fails < 4 ? 5000 : 30000); continue; }
        pthread_mutex_lock(&b->wmu); b->s = s; pthread_mutex_unlock(&b->wmu);
        uint8_t p[512]; size_t o = put_str(p, "MQTT", 4);
        p[o++] = 4; p[o++] = 0x02 | 0x04 | 0x20; p[o++] = 0; p[o++] = 60;   /* clean session, will (retained, QoS 0), keepalive 60 s */
        o += put_str(p + o, cid, strlen(cid)); o += put_str(p + o, will, strlen(will)); o += put_str(p + o, "", 0);
        uint8_t ack[4];
        int ok = mq_send(b, 0x10, p, o) && recv_exact(s, ack, 4, 10000) && ack[0] == 0x20 && ack[3] == 0;
        if (ok) {
            o = 0; p[o++] = 0; p[o++] = 1;
            o += put_str(p + o, sub1, strlen(sub1)); p[o++] = 0; o += put_str(p + o, sub2, strlen(sub2)); p[o++] = 0;
            ok = mq_send(b, 0x82, p, o);
        }
        if (!ok) { fprintf(stderr, "[net] game list: broker %s refused the connection\n", b->host); fflush(stderr); }
        else {
            fails = 0; b->up = 1; g_ad_dirty = 1;
            fprintf(stderr, "[net] game list: connected to %s:%d\n", b->host, b->port); fflush(stderr);
            double last_rx = now_s(), last_ping = now_s();
            uint8_t body[8192];   /* per broker thread */
            for (;;) {
                double t = now_s();
                if (t - last_ping > 25) { if (!mq_send(b, 0xc0, NULL, 0)) break; last_ping = t; }
                if (t - last_rx > 90) { fprintf(stderr, "[net] game list: %s silent, reconnecting\n", b->host); break; }
                int w = wait_rd(s, 1000); if (w < 0) break; if (!w) continue;
                uint8_t h; if (!recv_exact(s, &h, 1, 5000)) break;
                size_t len = 0, mul = 1; uint8_t d; int k = 0;
                do { if (!recv_exact(s, &d, 1, 5000) || k++ > 3) goto drop; len += (d & 127) * mul; mul *= 128; } while (d & 128);
                if (len > sizeof body - 1) {   /* [skip] longer than any message of ours: read past it. Ending the connection here let one message that
                                                * a stranger had the broker keep under games/ take the game list from everybody, again at every new connection */
                    while (len) { size_t c = len < sizeof body ? len : sizeof body; if (!recv_exact(s, body, c, 10000)) goto drop; len -= c; }
                    last_rx = now_s(); continue;
                }
                if (len && !recv_exact(s, body, len, 10000)) break;
                last_rx = now_s();
                if ((h & 0xf0) == 0x30 && len >= 2) {
                    size_t tl = rd16(body); if (tl + 2 > len) continue;
                    size_t po = 2 + tl + (((h >> 1) & 3) ? 2 : 0); if (po > len) continue;
                    char topic[128]; if (tl >= sizeof topic) continue; memcpy(topic, body + 2, tl); topic[tl] = 0;
                    body[len] = 0; on_mqtt(topic, (const char *)body + po, !(h & 1));
                }
            }
        drop:
            fprintf(stderr, "[net] game list: lost broker %s\n", b->host); fflush(stderr);
        }
        b->up = 0;
        pthread_mutex_lock(&b->wmu); ns_close(b->s); b->s = NS_BAD; pthread_mutex_unlock(&b->wmu);
        ms_sleep(5000);
    }
    return NULL;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * small JSON reading (our own messages; everything is checked, unknown fields ignored) */
static int js_str(const char *js, const char *key, char *out, size_t n) {
    char k[40]; snprintf(k, sizeof k, "\"%s\":\"", key);
    const char *p = strstr(js, k); out[0] = 0; if (!p) return 0;
    p += strlen(k); size_t o = 0;
    for (; *p && *p != '"' && o + 1 < n; p++) { unsigned char c = (unsigned char)*p; if (c >= 32 && c < 127 && c != '\'' && c != '\\') out[o++] = (char)c; }
    out[o] = 0; return 1;
}
static long long js_num(const char *js, const char *key, long long def) {
    char k[40]; snprintf(k, sizeof k, "\"%s\":", key);
    const char *p = strstr(js, k); if (!p) return def;
    return strtoll(p + strlen(k), NULL, 10);
}
static uint64_t hex_id(const char *s) { if (strlen(s) != 16) return 0; for (int i = 0; i < 16; i++) if (!strchr("0123456789abcdef", s[i])) return 0; return strtoull(s, NULL, 16); }
static void clean(char *dst, size_t n, const char *s) {   /* menu text: printable ASCII, no quotes or field separators */
    size_t o = 0; for (; s && *s && o + 1 < n; s++) { unsigned char c = (unsigned char)*s; if (c >= 32 && c < 127 && c != '\'' && c != '"' && c != '\\' && c != '|') dst[o++] = (char)c; }
    dst[o] = 0;
}
/* [private] the box key of another player, worked out once (some ms on a phone) */
static int box_key(uint64_t id, const cu8 *pub, cu8 *k) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < 32; i++) if (W->bk[i].id == id) { memcpy(k, W->bk[i].k, 32); pthread_mutex_unlock(&mu); return 1; }
    pthread_mutex_unlock(&mu);
    if (!c_shared(k, pub, W->g_sec)) return 0;
    pthread_mutex_lock(&mu);
    int i = W->nbk++ & 31; W->bk[i].id = id; memcpy(W->bk[i].k, k, 32);
    pthread_mutex_unlock(&mu);
    return 1;
}
#define INBOX_MAX 1200   /* a message before encryption */
static void send_inbox(uint64_t to, const cu8 *pub, const char *fmt_body) {
    char topic[80], msg[INBOX_MAX], out[2 * (INBOX_MAX + 40) + 120], mid[12]; uint8_t box[24 + 16 + INBOX_MAX], k[32];
    snprintf(topic, sizeof topic, TOPIC "in/%016llx", (unsigned long long)to);
    snprintf(mid, sizeof mid, "%08x", (unsigned)rnd64());
    int l = snprintf(msg, sizeof msg, "{\"v\":2,\"to\":\"%016llx\",\"m\":\"%s\",%s}", (unsigned long long)to, mid, fmt_body);
    if (l < 0 || (size_t)l >= sizeof msg) { fprintf(stderr, "[net] message too long (%d): not sent\n", l); fflush(stderr); return; }
    if (!box_key(to, pub, k) || !rnd_bytes(box, 24)) { fprintf(stderr, "[net] message to %016llx could not be encrypted: not sent\n", (unsigned long long)to); fflush(stderr); return; }
    c_seal(box + 24, (const cu8 *)msg, (size_t)l, box, k);
    size_t o = (size_t)snprintf(out, sizeof out, "{\"v\":2,\"k\":\""); c_hex(out + o, W->g_pub, 32); o += 64;
    o += (size_t)snprintf(out + o, sizeof out - o, "\",\"x\":\""); c_hex(out + o, box, 24 + 16 + (size_t)l); o += 2 * (40 + (size_t)l);
    snprintf(out + o, sizeof out - o, "\"}");
    int n = pub_all(topic, out, 0);
    if (!n) { fprintf(stderr, "[net] no broker reachable: message to %016llx not sent\n", (unsigned long long)to); fflush(stderr); }
}
/* an inbox message: the sender's key (their id is its hash) and the JSON inside; 0 = not for us, damaged or not encrypted */
static uint64_t open_inbox(const char *in, char *msg, size_t cap, cu8 *pub) {
    const char *k = strstr(in, "\"k\":\""), *x = strstr(in, "\"x\":\""); uint8_t box[24 + 16 + INBOX_MAX], key[32]; char to[20];
    if (js_num(in, "v", 0) != 2 || !k || !x || !c_unhex(pub, k + 5, 32)) return 0;
    x += 5; size_t n = strcspn(x, "\""); if (n % 2 || n / 2 < 24 + 16 || n / 2 > sizeof box || n / 2 - 40 >= cap || !c_unhex(box, x, n / 2)) return 0;
    uint64_t id = c_key_id(pub); n = n / 2 - 24;
    if (id == g_id || !box_key(id, pub, key) || !c_open((cu8 *)msg, box + 24, n, box, key)) return 0;
    msg[n - 16] = 0;
    js_str(msg, "to", to, sizeof to);   /* our own message sent back to us says somebody else */
    return hex_id(to) == g_id ? id : 0;
}
/* [clock] live: the broker passes this on the moment the host sent it (retain flag 0), so it is fresh whatever the clocks say. Only what
 * the broker had kept is judged by its time. Before, a player or host whose PC clock was more than 2 minutes off (no time sync, Windows and
 * Linux on one PC) saw no games, or was seen by nobody, without any message. Now the game shows up with its next message, within 20 s. */
static void on_game(uint64_t id, const char *msg, int live) {
    if (id == g_id) return;
    cu8 pub[32]; const char *ks = strstr(msg, "\"k\":\"");
    if (*msg && (!ks || !c_unhex(pub, ks + 5, 32) || c_key_id(pub) != id)) return;   /* [private] not this player's key */
    pthread_mutex_lock(&mu);
    int i = -1, fr = -1; for (int k = 0; k < MAXGAME; k++) { if (games[k].id == id) i = k; if (!games[k].id && fr < 0) fr = k; }
    if (!*msg) { if (i >= 0) games[i].id = 0; pthread_mutex_unlock(&mu); return; }
    long long ts = js_num(msg, "ts", 0), age = (long long)time(NULL) - ts;
    int old = age > 120 || age < -600;
    if (js_num(msg, "v", 0) != 2 || (old && !live)) { if (i >= 0 && now_s() - games[i].seen > 70) games[i].id = 0; pthread_mutex_unlock(&mu); return; }   /* (seen live a moment ago, this is the other broker's copy) */
    if (old && W->said[8]++ < 3) { fprintf(stderr, "[net] game list: our clock and a host's are %lld s apart\n", age); fflush(stderr); }
    if (i < 0) i = fr;
    if (i < 0) { double o = 1e30; for (int k = 0; k < MAXGAME; k++) if (games[k].seen < o) { o = games[k].seen; i = k; } }
    Game *g = &games[i]; char tmp[48]; if (g->id != id) g->ping_t = g->ask_t = 0;   /* not the ping of the game that had this place before */
    js_str(msg, "name", tmp, sizeof tmp); clean(g->name, sizeof g->name, tmp);
    js_str(msg, "mode", tmp, sizeof tmp); clean(g->mode, sizeof g->mode, tmp);
    js_str(msg, "map", tmp, sizeof tmp); clean(g->map, sizeof g->map, tmp);
    js_str(msg, "st", tmp, sizeof tmp); clean(g->st, sizeof g->st, tmp);
    js_str(msg, "sec", tmp, sizeof tmp); clean(g->sec, sizeof g->sec, tmp);   /* [section] wz / mp / dmz */
    g->n = (int)js_num(msg, "n", 1); g->max = (int)js_num(msg, "max", 12);
    if (g->n < 0 || g->n > 99) g->n = 1;
    if (g->max < 1 || g->max > 99) g->max = 12;
    g->pw = js_num(msg, "pw", 0) != 0; memcpy(g->pub, pub, 32);
    g->im = js_num(msg, "im", 0) != 0;   /* [inmatch] (0 from an older host) */
    g->id = id; g->seen = now_s();
    pthread_mutex_unlock(&mu);
}
static void mem_del(int i) { memmove(mems + i, mems + i + 1, sizeof mems[0] * (size_t)(nmem - 1 - i)); nmem--; }   /* mu held */
static void mem_add(uint64_t id, const cu8 *pub, const char *c) {   /* mu held */
    int i = -1; for (int k = 0; k < nmem; k++) if (mems[k].id == id) i = k;
    if (i < 0) {
        if (nmem == MAXMEM) { int o = 0; double t = now_s(), most = -1;   /* one who is gone, else the one who has not played with us for the longest: with a password only members may play */
            for (int k = 0; k < nmem; k++) { int p = peer_by_vip(vip_of(mems[k].id)); double q = p < 0 ? 1e30 : peer_quiet(&peers[p], t); if (q > most) { most = q; o = k; } } mem_del(o); }
        i = nmem++; }
    mems[i].id = id; memcpy(mems[i].pub, pub, 32); clean(mems[i].c, sizeof mems[i].c, c);
}
/* [private] the proof of the password in a join message: 1 = right, 0 = wrong, -1 = too many wrong ones this minute */
static int pw_check(const char *msg, const cu8 *pub) {
    char hx[40], pw[16]; cu8 got[16], want[16], key[32]; int ready; double t = now_s();
    pthread_mutex_lock(&mu);
    if (t - W->pw_win > 60) { W->pw_win = t; W->pw_bad = 0; }
    int many = W->pw_bad >= 10; ready = W->g_pwkey_ok; memcpy(key, W->g_pwkey, 32); memcpy(pw, W->g_pw, sizeof pw);
    pthread_mutex_unlock(&mu);
    if (!pw[0]) return 1;
    if (many) return -1;
    if (!ready) {
        c_pw_key(key, pw, W->g_pub);
        pthread_mutex_lock(&mu); if (!strcmp(pw, W->g_pw)) { memcpy(W->g_pwkey, key, 32); W->g_pwkey_ok = 1; } pthread_mutex_unlock(&mu);
    }
    c_pw_proof(want, key, pub, W->g_pub);
    js_str(msg, "pw", hx, sizeof hx);
    if (strlen(hx) == 32 && c_unhex(got, hx, 16) && c_ver(got, want, 16)) return 1;
    pthread_mutex_lock(&mu); W->pw_bad++; pthread_mutex_unlock(&mu);
    return 0;
}
static void on_inbox(const char *sealed) {
    char msg[INBOX_MAX + 8], t[12], from[20], m[12], c[240], why[64]; cu8 pub[32];
    uint64_t fid = open_inbox(sealed, msg, sizeof msg, pub);
    if (!fid) return;
    snprintf(from, sizeof from, "%016llx", (unsigned long long)fid);
    js_str(msg, "t", t, sizeof t); js_str(msg, "m", m, sizeof m);
    pthread_mutex_lock(&mu);
    for (int k = 0; k < 64; k++) if (seen_m[k][0] && !strcmp(seen_m[k], m)) { pthread_mutex_unlock(&mu); return; }   /* the same message from the 2nd broker */
    snprintf(seen_m[nseen_m], sizeof seen_m[0], "%s", m); nseen_m = (nseen_m + 1) % 64;
    pthread_mutex_unlock(&mu);
    js_str(msg, "c", c, sizeof c);
    if (!strcmp(t, "join")) {
        char name[24]; js_str(msg, "name", why, sizeof why); clean(name, sizeof name, why);
        if (!g_hosting) { send_inbox(fid, pub, "\"t\":\"nope\",\"why\":\"not hosting any more\""); return; }
        int pwok = pw_check(msg, pub);
        if (pwok <= 0) {   /* no address of ours goes out */
            fprintf(stderr, "[net] %s (%s) wants to join: %s\n", name, from, pwok ? "too many wrong passwords, refused for a minute" : "wrong password, refused"); fflush(stderr);
            send_inbox(fid, pub, pwok ? "\"t\":\"nope\",\"why\":\"too many wrong passwords, wait a minute\",\"pw\":1" : "\"t\":\"nope\",\"why\":\"wrong password\",\"pw\":1"); return; }
        fprintf(stderr, "[net] %s (%s) wants to join: punching\n", name, from); fflush(stderr);
        calls_from_list(c, PUNCH_S, "join");
        char mine[240], memb[700], body[1000]; cand_text(mine, sizeof mine);
        size_t o = 0; memb[0] = 0;
        pthread_mutex_lock(&mu);
        uint64_t others[MAXMEM]; cu8 op[MAXMEM][32]; int no = 0;
        char rest[MAXMEM][sizeof mems[0].c]; uint64_t rid[MAXMEM]; int nrest = 0;   /* those who no longer fit into the welcome */
        double tq = now_s();
        for (int k = 0, p; k < nmem; k++) if (mems[k].id != fid && mems[k].c[0] && (p = peer_by_vip(vip_of(mems[k].id))) >= 0 && peer_quiet(&peers[p], tq) < GONE_S) {   /* members still connected, and still with us ([fullpeers]) */
            int w = snprintf(memb + o, sizeof memb - o, "%s%016llx=%s", o ? ";" : "", (unsigned long long)mems[k].id, mems[k].c);
            if (w > 0 && (size_t)w < sizeof memb - o) o += (size_t)w;
            else { memb[o] = 0; rid[nrest] = mems[k].id; snprintf(rest[nrest++], sizeof rest[0], "%s", mems[k].c); }   /* not half an address */
            others[no] = mems[k].id; memcpy(op[no], mems[k].pub, 32); no++;
        }
        mem_add(fid, pub, c);
        pthread_mutex_unlock(&mu);
        snprintf(body, sizeof body, "\"t\":\"welcome\",\"c\":\"%s\",\"mem\":\"%s\"", mine, memb);
        fprintf(stderr, "[net] join: our addresses for %s: %s\n", name, mine); fflush(stderr);
        send_inbox(fid, pub, body);
        for (int k = 0; k < nrest; k++) { snprintf(body, sizeof body, "\"t\":\"member\",\"who\":\"%016llx\",\"c\":\"%s\"", (unsigned long long)rid[k], rest[k]); send_inbox(fid, pub, body); }   /* one message each; every version understands it */
        for (int k = 0; k < no; k++) { snprintf(body, sizeof body, "\"t\":\"member\",\"who\":\"%s\",\"c\":\"%s\"", from, c); send_inbox(others[k], op[k], body); }
    } else if (fid == g_join_id && (!strcmp(t, "welcome") || !strcmp(t, "member"))) {
        if (!strcmp(t, "welcome")) {
            if (g_join_st == J_IDLE || g_join_st == J_FAIL) return;
            if (g_join_st == J_ASK) {   /* (already connected through the LAN beacon: its other addresses are still worth knowing) */
                pthread_mutex_lock(&mu); g_join_t = now_s(); snprintf(g_join_msg, sizeof g_join_msg, "CONNECTING TO THE HOST..."); g_join_st = J_PUNCH; pthread_mutex_unlock(&mu);
            }
            fprintf(stderr, "[net] the host answered: punching\n"); fflush(stderr);
            calls_from_list(c, PUNCH_S, "host");
            char mem[700]; js_str(msg, "mem", mem, sizeof mem);
            for (char *p = mem; *p; ) { char *eq = strchr(p, '='); if (!eq) break; calls_from_list(eq + 1, PUNCH_S, "member"); p = strchr(eq, ';'); if (!p) break; p++; }
        } else calls_from_list(c, PUNCH_S, "member");
    } else if (!strcmp(t, "ping")) {   /* [ping] a player looking at the game list: swap addresses, both sides probe for 4 s */
        if (!g_hosting || W->g_pw[0]) return;   /* [private] a game with a password tells nobody its address */
        { double tn = now_s(); if (tn - W->ping_win > 10) { W->ping_win = tn; W->ping_n = 0; } if (++W->ping_n > 12) return; }   /* at most 12 per 10 s */
        probes_from_list(c, 0, 4);
        char mine[240], body[300]; cand_text(mine, sizeof mine);
        snprintf(body, sizeof body, "\"t\":\"pong\",\"c\":\"%s\"", mine);
        send_inbox(fid, pub, body);
    } else if (!strcmp(t, "pong")) {   /* [ping] a listed game answered with its addresses */
        pthread_mutex_lock(&mu); int known = 0; for (int k = 0; k < MAXGAME; k++) known |= games[k].id == fid; pthread_mutex_unlock(&mu);
        if (known) probes_from_list(c, fid, 4);
    } else if (fid == g_join_id && !strcmp(t, "nope") && g_join_st == J_ASK) {
        js_str(msg, "why", why, sizeof why);
        for (char *q = why; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
        snprintf(W->g_join_why, sizeof W->g_join_why, "%s", js_num(msg, "pw", 0) ? "pw" : "");
        pthread_mutex_lock(&mu); snprintf(g_join_msg, sizeof g_join_msg, "THE HOST SAID NO: %s", why); g_join_st = J_FAIL; pthread_mutex_unlock(&mu);
        fprintf(stderr, "[net] join refused: %s\n", why); fflush(stderr);
    }
}
static void on_mqtt(const char *topic, const char *msg, int live) {
    size_t tl = strlen(TOPIC); if (strncmp(topic, TOPIC, tl)) return;
    const char *r = topic + tl;
    if (!strncmp(r, "games/", 6)) { uint64_t id = hex_id(r + 6); if (id) on_game(id, msg, live); }
    else if (!strncmp(r, "in/", 3) && hex_id(r + 3) == g_id) on_inbox(msg);
}
static void send_join(void) {
    char mine[240], body[440], pw[16]; cu8 pub[32], key[32], pr[16];
    pthread_mutex_lock(&mu); uint64_t to = g_join_id; memcpy(pub, W->g_join_pub, 32); memcpy(pw, W->g_join_pw, sizeof pw); pthread_mutex_unlock(&mu);
    char proof[40]; pthread_mutex_lock(&mu); memcpy(proof, W->g_join_proof, sizeof proof); pthread_mutex_unlock(&mu);
    if (pw[0] && !proof[0]) {   /* [private] takes a moment on a phone: kept only if it is still the same game and password, or the next join would go out with this one's proof */
        c_pw_key(key, pw, pub); c_pw_proof(pr, key, W->g_pub, pub); c_hex(proof, pr, 16);
        pthread_mutex_lock(&mu); int same = g_join_id == to && !memcmp(pw, W->g_join_pw, sizeof pw); if (same) memcpy(W->g_join_proof, proof, sizeof proof); pthread_mutex_unlock(&mu);
        if (!same) return; }
    cand_text(mine, sizeof mine);
    snprintf(body, sizeof body, "\"t\":\"join\",\"name\":\"%s\",\"c\":\"%s\",\"pw\":\"%s\"", g_name, mine, pw[0] ? proof : "");
    {  if (W->said[4]++ < 10) { fprintf(stderr, "[net] join: our addresses for the host: %s\n", mine); fflush(stderr); } }
    send_inbox(to, pub, body);
    pthread_mutex_lock(&mu); if (g_join_id == to) g_join_sent = now_s(); pthread_mutex_unlock(&mu);   /* (another game picked meanwhile: that one is asked at once) */
}
/* address finding, the host's list entry, the join steps */
static void *net_main(void *arg) {
    (void)arg; double next_addr = 0, next_stun = 0, last_ad = 0; int stun_tries = 0;
    stun_resolve();
    for (;;) {
        double t = now_s();
        if (t >= next_addr) { next_addr = t + 10; addr_refresh(0); }
        if (g_addr_changed) { g_addr_changed = 0; next_stun = 0; stun_tries = 0; }   /* another network: ask STUN at once */
        if (t >= next_stun && nstun) { stun_ask(); next_stun = t + (have_pub4 ? 25 : (stun_tries++ < 5 ? 2 : 30)); }   /* also keeps the router's port open */
        int up = 0; for (int k = 0; k < nbroker; k++) up += brokers[k].up;
        if (up) {
            if (g_ad_gone) { g_ad_gone = 0; char topic[80]; snprintf(topic, sizeof topic, TOPIC "games/%016llx", (unsigned long long)g_id); pub_all(topic, "", 1);
                fprintf(stderr, "[net] game list: our game removed\n"); fflush(stderr); }
            if (g_hosting && (g_ad_dirty || t - last_ad > 20)) {
                char topic[80], msg[520], kh[68], ad[160], mode[24], map[32], st[8], sec[4]; int n = 1, max = 12;
                pthread_mutex_lock(&mu); snprintf(ad, sizeof ad, "%s", g_ad); pthread_mutex_unlock(&mu);
                mode[0] = map[0] = st[0] = sec[0] = 0;
                { char f[6][40] = {{0}}; int k = 0; for (char *p = ad; k < 6; k++) { size_t l = strcspn(p, "|"); if (l >= 40) l = 39; memcpy(f[k], p, l); f[k][l] = 0; p += strcspn(p, "|"); if (*p) p++; else { k++; break; } }
                  clean(mode, sizeof mode, f[0]); clean(map, sizeof map, f[1]); n = atoi(f[2]) > 0 ? atoi(f[2]) : 1; max = atoi(f[3]) > 0 ? atoi(f[3]) : 12; clean(st, sizeof st, f[4][0] ? f[4] : "lobby"); clean(sec, sizeof sec, f[5]); }
                /* [inmatch] [netchange] in a match the menu script has a new Lua state that does not know it hosts: the
                 * entry kept saying "lobby". Now "im":1 says it, and "st" stays "lobby": a version before this one lets nobody join a
                 * game whose st is not "lobby", and a join request while the host is in a match is handled as before this change (the entry said "lobby" then too). Older
                 * versions ignore "im". */
                int im = W->g_im || !strcmp(st, "match"); snprintf(st, sizeof st, "lobby");
                snprintf(topic, sizeof topic, TOPIC "games/%016llx", (unsigned long long)g_id);
                c_hex(kh, W->g_pub, 32);
                snprintf(msg, sizeof msg, "{\"v\":2,\"name\":\"%s\",\"mode\":\"%s\",\"map\":\"%s\",\"n\":%d,\"max\":%d,\"st\":\"%s\",\"im\":%d,\"sec\":\"%s\",\"ts\":%lld,\"pw\":%d,\"k\":\"%s\"}", g_name, mode, map, n, max, st, im, sec, (long long)time(NULL), W->g_pw[0] != 0, kh);
                if (pub_all(topic, msg, 1)) { if (g_ad_dirty) {  if (W->said[5]++ < 20) { fprintf(stderr, "[net] game list: our game listed (%s %s, %d/%d, %s%s%s%s%s)\n", mode, map, n, max, st, im ? " (in a match)" : "", sec[0] ? ", side " : "", sec, W->g_pw[0] ? ", with a password" : ""); fflush(stderr); } } g_ad_dirty = 0; last_ad = t; }
            }
        }
        if (up && t < W->g_ping_until) {   /* [ping] the list is open: ask each listed game for its addresses, every 15 s */
            uint64_t ask[24]; cu8 ap[24][32]; int na = 0;
            pthread_mutex_lock(&mu);
            for (int k = 0; k < MAXGAME && na < 24; k++) { Game *g = &games[k];
                if (g->id && !g->pw && t - g->seen <= 70 && t - g->ask_t >= 15) { g->ask_t = t; memcpy(ap[na], g->pub, 32); ask[na++] = g->id; } }
            pthread_mutex_unlock(&mu);
            if (na) { char mine[240], body[300]; cand_text(mine, sizeof mine); snprintf(body, sizeof body, "\"t\":\"ping\",\"c\":\"%s\"", mine);
                for (int k = 0; k < na; k++) send_inbox(ask[k], ap[k], body); }
        }
        pthread_mutex_lock(&mu); int jst = g_join_st; double jt = g_join_t; pthread_mutex_unlock(&mu);
        if (jst == J_ASK) {
            if (t - jt > 15) { g_join_st = J_FAIL; snprintf(g_join_msg, sizeof g_join_msg, "THE HOST DID NOT ANSWER (GONE, OR A DIFFERENT GAME VERSION)."); fprintf(stderr, "[net] join: no answer from the host\n"); fflush(stderr); }
            else if (up && t - g_join_sent > 3) send_join();
        }
        if (g_join_st == J_PUNCH || g_join_st == J_ASK) {
            pthread_mutex_lock(&mu); int i = peer_by_vip(vip_of(g_join_id)); int rk = i >= 0 ? ep_rank(&peers[i].ep) : -1; pthread_mutex_unlock(&mu);
            if (i >= 0 && (jst == J_PUNCH || !W->g_join_priv)) { g_join_st = J_OK;   /* (a game with a password: not before the host's yes) */ snprintf(g_join_msg, sizeof g_join_msg, "CONNECTED (%s).", rk == 0 ? "SAME NETWORK" : rk == 1 ? "IPV6" : "IPV4");
                fprintf(stderr, "[net] join: connected to the host\n"); fflush(stderr); }
            else if (jst == J_PUNCH && g_join_st == J_PUNCH && t - jt > PUNCH_S) { g_join_st = J_FAIL;
                snprintf(g_join_msg, sizeof g_join_msg, "CANNOT REACH THE HOST (STRICT NAT). THE HOST CAN FORWARD UDP %d.", g_port);
                fprintf(stderr, "[net] join: no path to the host after %.0f s\n", PUNCH_S); fflush(stderr); }
        }
        ms_sleep(250);
    }
    return NULL;
}

static void init_once(void) {
    g_port = 26100; g_bport = 26101; g_car = g_bc = NS_BAD;
    const char *e = getenv("WZM_P2P"), *s = rt_setting("net", "p2p", "0");
    g_on = e && *e ? strcmp(e, "0") != 0 : (s && *s && strcmp(s, "0") != 0);
    if (!g_on) return;
#ifdef _WIN32
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
    const char *pp = getenv("WZM_P2P_PORT"); if (!pp || !*pp) pp = rt_setting("net", "p2p_port", NULL);
    if (pp && atoi(pp) > 0 && atoi(pp) < 65535) g_port = atoi(pp);
    /* [private] a new key at every start: nothing to steal from a settings file or a log, old messages stay closed */
    if (!rnd_bytes(W->g_sec, 32) || !c_x25519(W->g_pub, W->g_sec, NULL)) { fprintf(stderr, "[p2p] no secure random numbers: online play off\n"); g_on = 0; return; }
    g_id = c_key_id(W->g_pub);
    g_vip = vip_of(g_id); g_token = (uint32_t)rnd64() | 1;
    clean(g_name, sizeof g_name, rt_setting("game", "player_name", "")); if (!g_name[0]) snprintf(g_name, sizeof g_name, "PLAYER");
    g_car = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (g_car == NS_BAD) { fprintf(stderr, "[p2p] no IPv6 UDP socket: online play off\n"); g_on = 0; return; }
    { int off = 0; setsockopt(g_car, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&off, sizeof off); }
#ifdef _WIN32
    { BOOL f = FALSE; DWORD br = 0; WSAIoctl(g_car, SIO_UDP_CONNRESET, &f, sizeof f, NULL, 0, &br, NULL, NULL); }   /* ICMP "unreachable" must not break recvfrom */
    { DWORD ms = 50; setsockopt(g_car, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms); }
#else
    { struct timeval tv = {0, 50000}; setsockopt(g_car, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); }
#endif
    struct sockaddr_in6 a; memset(&a, 0, sizeof a); a.sin6_family = AF_INET6; a.sin6_addr = in6addr_any; a.sin6_port = htons((uint16_t)g_port);
    if (bind(g_car, (struct sockaddr *)&a, sizeof a)) { fprintf(stderr, "[p2p] UDP port %d is taken: online play off\n", g_port); ns_close(g_car); g_car = NS_BAD; g_on = 0; return; }
    /* LAN beacon socket, IPv4 broadcast on [net] p2p_beacon (shared: SO_REUSEADDR), non-blocking */
    const char *bp = rt_setting("net", "p2p_beacon", NULL); if (bp && atoi(bp) > 0 && atoi(bp) < 65536) g_bport = atoi(bp);
    g_bc = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_bc != NS_BAD) {
        int one = 1; setsockopt(g_bc, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one); setsockopt(g_bc, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
        struct sockaddr_in b4; memset(&b4, 0, sizeof b4); b4.sin_family = AF_INET; b4.sin_port = htons((uint16_t)g_bport);
#ifdef _WIN32
        u_long nb = 1; ioctlsocket(g_bc, FIONBIO, &nb);
        { BOOL f = FALSE; DWORD br = 0; WSAIoctl(g_bc, SIO_UDP_CONNRESET, &f, sizeof f, NULL, 0, &br, NULL, NULL); }
#else
        fcntl(g_bc, F_SETFL, fcntl(g_bc, F_GETFL, 0) | O_NONBLOCK);
#endif
        if (bind(g_bc, (struct sockaddr *)&b4, sizeof b4)) { fprintf(stderr, "[p2p] UDP port %d is taken: no automatic LAN discovery\n", g_bport); ns_close(g_bc); g_bc = NS_BAD; }
    }
    char t2[24];
    fprintf(stderr, "[p2p] online (virtual LAN) on: our address %s (id %016llx), carrier UDP %d (dual stack), LAN beacon UDP %d\n", vip_text(g_vip, t2, sizeof t2), (unsigned long long)g_id, g_port, g_bport);
    const char *pe = getenv("WZM_P2P_PEERS"); add_cands(pe && *pe ? pe : rt_setting("net", "p2p_peers", NULL));
    pthread_t th; if (pthread_create(&th, NULL, car_main, NULL)) { fprintf(stderr, "[p2p] no carrier thread: online play off\n"); g_on = 0; return; }
    pthread_detach(th);
    /* server browser: brokers + address finding */
    const char *bl = rt_setting("net", "brokers", NULL); if (!bl || !*bl) bl = "broker.emqx.io:1883,broker.hivemq.com:1883";
    if (strcmp(bl, "0")) while (*bl && nbroker < 3) {
        while (*bl == ',' || *bl == ' ') bl++;
        size_t l = strcspn(bl, ","); if (!l) break;
        Broker *b = &brokers[nbroker]; char hp[100]; if (l >= sizeof hp) l = sizeof hp - 1; memcpy(hp, bl, l); hp[l] = 0; bl += strcspn(bl, ",");
        char *c = strrchr(hp, ':'); b->port = c ? atoi(c + 1) : 1883; if (c) *c = 0; if (b->port <= 0) b->port = 1883;
        snprintf(b->host, sizeof b->host, "%s", hp); b->s = NS_BAD; pthread_mutex_init(&b->wmu, NULL);
        if (!pthread_create(&th, NULL, broker_main, b)) { pthread_detach(th); nbroker++; }
    }
    if (!pthread_create(&th, NULL, net_main, NULL)) pthread_detach(th);
    fflush(stderr);
}

int wzmnet_on(void) { pthread_once(&once, init_once); return g_on > 0; }
uint32_t wzmnet_vip(void) { return wzmnet_on() ? g_vip : 0; }
int wzmnet_is_vip(uint32_t a) { return wzmnet_on() && (a & VMASK) == VNET; }
void wzmnet_add_peer(const char *list) { if (wzmnet_on()) add_cands(list); }

/* game -> peers. dst host order. Broadcasts (255.255.255.255, 10.77.255.255, any x.x.x.255) on the discovery ports go
 * to every peer. Returns 1 if handled (the real network is not used), 0 if this is not ours. */
int wzmnet_route(uint32_t dst, uint16_t dport, uint16_t sport, const void *buf, size_t n) {
    if (!wzmnet_on()) return 0;
    int bcast = dst == 0xffffffffu || dst == VBCAST || ((dst & 0xff) == 0xff && ((dport >= 26016 && dport <= 26025) || (dport >= 28960 && dport <= 28999)));
    if (!bcast && (dst & VMASK) != VNET) return 0;
    if (dst == g_vip) return 0;      /* to ourselves: the game's own path (loopback is not involved) */
    struct sockaddr_in6 to[MAXPEER]; uint32_t tok[MAXPEER]; int nt = 0;
    pthread_mutex_lock(&mu); own_port_add(sport);
    for (int i = 0; i < MAXPEER; i++) { Peer *q = &peers[i];
        if (!q->vip || (!bcast && q->vip != dst) || !peer_may_play(q)) continue;
        to[nt] = q->ep; tok[nt++] = q->token;
        q->tx_n++; q->tx_b += n; if (n > q->tx_max) q->tx_max = (uint32_t)n; q->tx_port_n[bcast ? 3 : port_class(dport)]++; q->last_tx = now_s(); }
    pthread_mutex_unlock(&mu);
    for (int k = 0; k < nt; k++) car_send(&to[k], T_DATA, sport, dport, tok[k], buf, n);
    if (!nt && !bcast) {  char t2[24]; if (W->said[6]++ < 20) fprintf(stderr, "[p2p] no peer %s: %u bytes to port %u dropped\n", vip_text(dst, t2, sizeof t2), (unsigned)n, dport); }
    return 1;
}
/* recvfrom: 127.0.0.1:<proxy port> -> the peer's 10.77.x.y:<its source port>. ip/port host order, changed in place. */
int wzmnet_map_src(uint32_t *ip, uint16_t *port) {
    if (g_on <= 0 || *ip != 0x7f000001u) return 0;
    int hit = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nproxy; i++) if (proxies[i].lport == *port) { Peer *q = &peers[proxies[i].peer]; if (q->vip) { *ip = q->vip; *port = proxies[i].src_port; hit = 1; } break; }
    pthread_mutex_unlock(&mu);
    return hit;
}

static int pw_clean(char *out16, const char *s) {   /* [private] a password: up to 12 of A-Z 0-9 (small letters count as big ones); returns its length */
    int o = 0; memset(out16, 0, 16);
    for (; *s && o < 12; s++) { char c = *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s; if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out16[o++] = c; }
    return o;
}
/* lab commands from the ONLINE page (lan:net_...) */
void wzmnet_cmd(const char *cmd) {
    if (!strncmp(cmd, "net_p2p=", 8)) {   /* the INTERNET switch: used from the next start (bdNet reads its addresses at start) */
        int v = atoi(cmd + 8) != 0;
        rt_setting_set("net", "p2p", v ? "1" : "0"); rt_settings_save();
        fprintf(stderr, "[net] internet play %s from the next start\n", v ? "on" : "off"); fflush(stderr);
        return;
    }
    if (!wzmnet_on()) return;
    if (!strncmp(cmd, "net_host=", 9)) {
        const char *v = cmd + 9;
        if (!strcmp(v, "0")) { if (g_hosting) { g_hosting = 0; g_ad_gone = 1; nmem = 0; } return; }
        pthread_mutex_lock(&mu);
        if (!g_hosting || strcmp(g_ad, v)) { snprintf(g_ad, sizeof g_ad, "%s", v); g_ad_dirty = 1; }
        g_hosting = 1; g_ad_gone = 0;
        pthread_mutex_unlock(&mu);
    } else if (!strncmp(cmd, "net_pw=", 7)) {   /* [private] the password of our hosted game, empty = anyone may join */
        char pw[16]; int l = pw_clean(pw, cmd + 7);
        if (l && l < 4) { fprintf(stderr, "[net] password too short: not changed\n"); fflush(stderr); return; }
        pthread_mutex_lock(&mu);
        if (strcmp(pw, W->g_pw)) {
            double t = now_s();
            if (pw[0] && g_hosting) {   /* who is in the lobby stays, everybody else needs the new password */
                static const cu8 nokey[32] = {0};
                for (int k = nmem - 1; k >= 0; k--) if (peer_by_vip(vip_of(mems[k].id)) < 0) mem_del(k);
                for (int i = 0; i < MAXPEER; i++) if (peers[i].vip && peers[i].game_t > 0 && t - peers[i].game_t < 15) {
                    int have = 0; for (int k = 0; k < nmem; k++) have |= mems[k].id == peers[i].id;
                    if (!have) mem_add(peers[i].id, nokey, ""); }
            }
            memcpy(W->g_pw, pw, sizeof pw); W->g_pwkey_ok = 0; W->pw_bad = 0; g_ad_dirty = 1;
        }
        pthread_mutex_unlock(&mu);
        fprintf(stderr, "[net] hosted games %s\n", pw[0] ? "need a password now" : "are open to everyone"); fflush(stderr);
    } else if (!strncmp(cmd, "net_join=", 9)) {   /* <id> or <id>|<password> */
        char ids[20], pw[16] = {0}; size_t il = strcspn(cmd + 9, "|"); if (il > 16) il = 17;
        memcpy(ids, cmd + 9, il); ids[il] = 0; if (cmd[9 + il] == '|') pw_clean(pw, cmd + 10 + il);
        uint64_t id = hex_id(ids); cu8 pub[32]; int found = 0, priv = 0;
        pthread_mutex_lock(&mu); for (int k = 0; k < MAXGAME; k++) if (id && games[k].id == id) { found = 1; priv = games[k].pw; memcpy(pub, games[k].pub, 32); } pthread_mutex_unlock(&mu);
        W->g_join_why[0] = 0;
        if (!found || id == g_id) { g_join_st = J_FAIL; snprintf(g_join_msg, sizeof g_join_msg, "THAT GAME IS NOT IN THE LIST."); return; }
        pthread_mutex_lock(&mu);   /* the time before the state: net_main must not see "asking" with the old time (it failed the join at once) */
        g_join_t = now_s(); g_join_sent = 0; g_join_id = id; memcpy(W->g_join_pub, pub, 32); memcpy(W->g_join_pw, pw, sizeof pw); W->g_join_proof[0] = 0; W->g_join_priv = priv;
         snprintf(g_join_msg, sizeof g_join_msg, "ASKING THE HOST..."); g_join_st = J_ASK;
        pthread_mutex_unlock(&mu);
        fprintf(stderr, "[net] join %s%s: asking the host\n", ids, priv ? " (needs a password)" : ""); fflush(stderr);   /* (net_main sends it within 0.25 s) */
    } else if (!strcmp(cmd, "net_ping")) {   /* [ping] the game list is open (sent every few seconds while it is) */
        W->g_ping_until = now_s() + 8;
    } else if (!strncmp(cmd, "net_im=", 7)) {   /* [inmatch] in a match or not; the list entry tells it at once */
        int v = atoi(cmd + 7) != 0;
        if (v != W->g_im) { W->g_im = v; if (g_hosting) g_ad_dirty = 1; }
    } else if (!strcmp(cmd, "net_cancel")) {
        g_join_st = J_IDLE; g_join_id = 0; g_join_msg[0] = 0; memset(W->g_join_pw, 0, sizeof W->g_join_pw); W->g_join_proof[0] = 0;
    }
}
/* menu cfg: net_p2p=0|1 (on now), net_p2p_next (the setting), net_vip, net_brokers (connected), net_pub (public IPv4
 * found), net_v6, net_peers, net_hosting, net_join (idle/asking/punching/connected/failed), net_join_msg, net_join_vip,
 * net_pw (our hosted games' password or ''), net_join_why ('pw' = failed over the password),
 * net_games={{id,name,mode,map,n,max,st,ping,pw,sec,im},...} (at most 24, games seen in the last 70 s; ping -1 = not measured),
 * net_rtt='<vip>=<ms>,...', net_host_rtt ([ping]) */
void wzmnet_cfg(char *out, size_t cap) {
    out[0] = 0; if (cap < 64) return;
    const char *s = rt_setting("net", "p2p", "0"); int next = s && *s && strcmp(s, "0") != 0;
    if (!wzmnet_on()) { snprintf(out, cap, "net_p2p=0,net_p2p_next=%d", next); return; }
    char t2[24], jv[24]; int up = 0; for (int k = 0; k < nbroker; k++) up += brokers[k].up;
    pthread_mutex_lock(&mu);
    int np = 0; for (int i = 0; i < MAXPEER; i++) np += peers[i].vip != 0;
    size_t o = (size_t)snprintf(out, cap, "net_p2p=1,net_p2p_next=%d,net_vip='%s',net_brokers=%d,net_pub=%d,net_v6=%d,net_peers=%d,net_hosting=%d,net_join='%s',net_join_msg='%s',net_join_vip='%s',net_pw='%s',net_join_why='%s',net_games={",
        next, vip_text(g_vip, t2, sizeof t2), up, have_pub4, have_v6, np, g_hosting, J_NAME[g_join_st], g_join_msg, g_join_id ? vip_text(vip_of(g_join_id), jv, sizeof jv) : "", W->g_pw, W->g_join_why);
    double t = now_s(); int ng = 0;
    for (int k = 0; k < MAXGAME && o < cap && ng < 24; k++) { Game *g = &games[k];
        if (!g->id || t - g->seen > 70) continue;
        int w = snprintf(out + o, cap - o, "{id='%016llx',name='%s',mode='%s',map='%s',n=%d,max=%d,st='%s',ping=%d,pw=%d,sec='%s',im=%d},", (unsigned long long)g->id, g->name, g->mode, g->map, g->n, g->max, g->st,
                         (g->ping_t > 0 && t - g->ping_t < 60) ? g->ping : -1, g->pw, g->sec, g->im);
        if (w < 0 || (size_t)w + 420 >= cap - o) { out[o] = 0; break; }   /* (room for the ping fields below) */
        o += (size_t)w; ng++;
    }
    if (o + 2 <= cap) { out[o++] = '}'; out[o] = 0; } else { pthread_mutex_unlock(&mu); out[0] = 0; return; }
    /* [ping] net_rtt='<vip>=<ms>,...' (connected peers measured in the last 10 s), net_host_rtt = the joined host's or -1 */
    int hr = -1; uint32_t hv = g_join_id ? vip_of(g_join_id) : 0;
    int w = snprintf(out + o, cap - o, ",net_rtt='"); if (w > 0 && (size_t)w < cap - o) o += (size_t)w;
    int first = 1;
    for (int i = 0; i < MAXPEER; i++) { Peer *q = &peers[i]; if (!q->vip || q->rtt_t <= 0 || t - q->rtt_t > 10) continue;
        if (q->vip == hv) hr = q->rtt_ms;
        w = snprintf(out + o, cap - o, "%s%s=%d", first ? "" : ",", vip_text(q->vip, t2, sizeof t2), q->rtt_ms);
        if (w < 0 || (size_t)w + 32 >= cap - o) { out[o] = 0; break; } o += (size_t)w; first = 0; }
    snprintf(out + o, cap - o, "',net_host_rtt=%d", hr);
    pthread_mutex_unlock(&mu);
}

#ifdef WZM_CMODULE
/* =====================================================================================================================
 * Android (CModule): settings from the JS side, the log ring, and the game's socket calls (what runtime/shims_io.c does
 * on PC: imp_sendto / imp_recvfrom / imp_connect / imp_send / getifaddrs). */
extern char wzm_net_cfg[];   /* "sec.key=value\0" ... "\0", written by wzm_android.js before the first call */
const char *rt_setting(const char *sec, const char *key, const char *def) {
    char k[64]; snprintf(k, sizeof k, "%s.%s=", sec, key); size_t kl = strlen(k);
    for (const char *p = wzm_net_cfg; *p; p += strlen(p) + 1) if (!strncmp(p, k, kl)) return p + kl;
    return def;
}
int rt_setting_set(const char *sec, const char *key, const char *val) { (void)sec; (void)key; (void)val; return 0; }   /* the JS side keeps files/wzm_net.json */
int rt_settings_save(void) { return 0; }
static void wz_log(const char *s) {
    pthread_mutex_lock(&W->logmu);
    if (W->log_head - W->log_tail < 64) { snprintf(W->logr[W->log_head % 64], sizeof W->logr[0], "%s", s); W->log_head++; } else W->log_drop++;
    pthread_mutex_unlock(&W->logmu);
}
/* next log line into out (without the newline); -1 = none */
int wzm_net_log_pop(char *out, int n) {
    int r = -1;
    pthread_mutex_lock(&W->logmu);
    if (W->log_tail < W->log_head) {
        snprintf(out, (size_t)n, "%s", W->logr[W->log_tail % 64]); W->log_tail++;
        r = (int)strlen(out); while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == '\r')) out[--r] = 0;
    }
    pthread_mutex_unlock(&W->logmu);
    return r;
}
static void conn_set(int fd, uint32_t ip, uint16_t port) {
    pthread_mutex_lock(&mu); int k, f = -1;
    for (k = 0; k < 32; k++) { if (W->conn[k].ip && W->conn[k].fd == fd) break; if (f < 0 && !W->conn[k].ip) f = k; }
    if (k == 32) k = f;
    if (k >= 0) { W->conn[k].fd = fd; W->conn[k].ip = ip; W->conn[k].port = port; }
    pthread_mutex_unlock(&mu);
}
static void conn_del(int fd) { pthread_mutex_lock(&mu); for (int k = 0; k < 32; k++) if (W->conn[k].ip && W->conn[k].fd == fd) W->conn[k].ip = 0; pthread_mutex_unlock(&mu); }
static int conn_get(int fd, uint32_t *ip, uint16_t *port) {
    int hit = 0; pthread_mutex_lock(&mu);
    for (int k = 0; k < 32; k++) if (W->conn[k].ip && W->conn[k].fd == fd) { *ip = W->conn[k].ip; *port = W->conn[k].port; hit = 1; break; }
    pthread_mutex_unlock(&mu); return hit;
}
static uint16_t sock_port(int fd) {
    struct sockaddr_in6 me; socklen_t ml = sizeof me; memset(&me, 0, sizeof me);
    if (getsockname(fd, (struct sockaddr *)&me, &ml)) return 0;
    return ntohs(me.sin6_port);   /* sin_port and sin6_port are at the same place */
}
static int wz_ours(uint32_t d, uint16_t dport) {   /* what wzmnet_route takes: a 10.77 player or a LAN broadcast */
    return d == 0xffffffffu || (d & VMASK) == VNET || ((d & 0xff) == 0xff && dport >= 26016 && dport <= 26025);
}
long wz_sendto(int fd, const void *buf, size_t n, int fl, const struct sockaddr *to, socklen_t tl) {
    if (g_on > 0) {
        if (!to) { uint32_t ip; uint16_t p; if (conn_get(fd, &ip, &p) && wzmnet_route(ip, p, sock_port(fd), buf, n)) return (long)n; }
        else if (tl >= 16 && to->sa_family == AF_INET) {
            const struct sockaddr_in *s = (const struct sockaddr_in *)to; uint32_t d = ntohl(s->sin_addr.s_addr); uint16_t dp = ntohs(s->sin_port);
            if (wz_ours(d, dp) && wzmnet_route(d, dp, sock_port(fd), buf, n)) return (long)n;
            if (d == g_vip) { struct sockaddr_in c = *s; c.sin_addr.s_addr = htonl(0x7f000001); return sendto(fd, buf, n, fl, (const struct sockaddr *)&c, sizeof c); }
        }
    }
    return sendto(fd, buf, n, fl, to, tl);
}
long wz_recvfrom(int fd, void *buf, size_t n, int fl, struct sockaddr *from, socklen_t *fromlen) {
    long r = recvfrom(fd, buf, n, fl, from, fromlen);
    if (r >= 0 && g_on > 0 && from && fromlen && *fromlen >= 8 && from->sa_family == AF_INET) {
        struct sockaddr_in *s = (struct sockaddr_in *)from; uint32_t ip = ntohl(s->sin_addr.s_addr); uint16_t p = ntohs(s->sin_port);
        if (wzmnet_map_src(&ip, &p)) { s->sin_addr.s_addr = htonl(ip); s->sin_port = htons(p); }
    }
    return r;
}
int wz_connect(int fd, const struct sockaddr *to, socklen_t tl) {
    if (g_on > 0 && to && tl >= 16 && to->sa_family == AF_INET) {
        const struct sockaddr_in *s = (const struct sockaddr_in *)to; uint32_t d = ntohl(s->sin_addr.s_addr);
        if ((d & VMASK) == VNET) {
            char t2[24]; int ty = 0; socklen_t l = sizeof ty; getsockopt(fd, SOL_SOCKET, SO_TYPE, &ty, &l);
            if (d == g_vip) { struct sockaddr_in c = *s; c.sin_addr.s_addr = htonl(0x7f000001); return connect(fd, (const struct sockaddr *)&c, sizeof c); }
            fprintf(stderr, "[p2p] connect %s:%u (%s)\n", vip_text(d, t2, sizeof t2), ntohs(s->sin_port), ty == SOCK_DGRAM ? "udp: via peers" : "TCP is not carried yet");
            if (ty == SOCK_DGRAM) { conn_set(fd, d, ntohs(s->sin_port)); return 0; }
            *__errno() = 101; return -1;   /* ENETUNREACH */
        }
        conn_del(fd);
    }
    return connect(fd, to, tl);
}
long wz_send(int fd, const void *buf, size_t n, int fl) {
    if (g_on > 0) { uint32_t ip; uint16_t p; if (conn_get(fd, &ip, &p) && wzmnet_route(ip, p, sock_port(fd), buf, n)) return (long)n; }
    return send(fd, buf, n, fl);
}
long wz_sendmsg(int fd, const struct msghdr *m, int fl) {
    if (g_on > 0 && m) {
        uint32_t d = 0; uint16_t dp = 0; int have = 0;
        const struct sockaddr_in *s = (const struct sockaddr_in *)m->msg_name;
        if (s && m->msg_namelen >= 16 && s->sin_family == AF_INET) { d = ntohl(s->sin_addr.s_addr); dp = ntohs(s->sin_port); have = 1; }
        else if (!s) have = conn_get(fd, &d, &dp);
        if (have && wz_ours(d, dp) && d != g_vip) {
            uint8_t b[2048]; size_t n = 0; int fits = 1;
            for (size_t i = 0; i < m->msg_iovlen; i++) { size_t l = m->msg_iov[i].iov_len; if (n + l > sizeof b) { fits = 0; break; } memcpy(b + n, m->msg_iov[i].iov_base, l); n += l; }
            if (fits && wzmnet_route(d, dp, sock_port(fd), b, n)) return (long)n;
        }
        if (have && s && d == g_vip) {
            struct sockaddr_in c = *s; c.sin_addr.s_addr = htonl(0x7f000001);
            struct msghdr m2 = *m; m2.msg_name = &c; m2.msg_namelen = sizeof c;
            return o_sendmsg(fd, &m2, fl);
        }
    }
    return o_sendmsg(fd, m, fl);
}
/* bdNet reads the interfaces at start: only lo and wzm0 10.77.x.y/16 (the game then advertises its 10.77 address).
 * Every node is one malloc block: bionic's freeifaddrs frees the nodes one by one. */
static struct ifaddrs *ifa_node(const char *name, uint32_t ip, uint32_t mask, unsigned flags) {
    size_t sz = sizeof(struct ifaddrs) + 3 * sizeof(struct sockaddr_in) + 16;
    uint8_t *m = (uint8_t *)malloc(sz); if (!m) return 0;
    memset(m, 0, sz);
    struct ifaddrs *a = (struct ifaddrs *)m; struct sockaddr_in *s = (struct sockaddr_in *)(m + sizeof(struct ifaddrs));
    char *nm = (char *)(s + 3);
    snprintf(nm, 16, "%s", name);
    s[0].sin_family = AF_INET; s[0].sin_addr.s_addr = htonl(ip);
    s[1].sin_family = AF_INET; s[1].sin_addr.s_addr = htonl(mask);
    s[2].sin_family = AF_INET; s[2].sin_addr.s_addr = htonl(ip | ~mask);
    a->ifa_name = nm; a->ifa_flags = flags; a->ifa_addr = (struct sockaddr *)&s[0]; a->ifa_netmask = (struct sockaddr *)&s[1];
    if (flags & 0x2) a->ifa_broadaddr = (struct sockaddr *)&s[2];
    return a;
}
int wz_getifaddrs(struct ifaddrs **out) {
    if (g_on <= 0 || !out || !wzm_net_orig[5]) return wzm_net_orig[5] ? ((wz_getifaddrs_t)wzm_net_orig[5])(out) : -1;
    struct ifaddrs *lo = ifa_node("lo", 0x7f000001u, 0xff000000u, 0x1 | 0x8 | 0x40), *v = ifa_node("wzm0", g_vip, 0xffff0000u, 0x1 | 0x2 | 0x40 | 0x1000);
    if (!lo || !v) { free(lo); free(v); return ((wz_getifaddrs_t)wzm_net_orig[5])(out); }
    lo->ifa_next = v; *out = lo;
    if (W->said[15]++ < 3) { char t2[24]; fprintf(stderr, "[p2p] getifaddrs: wzm0 %s/16 only\n", vip_text(g_vip, t2, sizeof t2)); }
    return 0;
}
#endif
