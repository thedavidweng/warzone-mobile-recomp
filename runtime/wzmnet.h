/* wzmnet.c: online play as a virtual LAN (10.77.x.y) + the internet server browser, see the comment at the top of wzmnet.c */
#ifndef WZMNET_H
#define WZMNET_H
#include <stdint.h>
#include <stddef.h>
int wzmnet_on(void);                       /* [net] p2p=1 / WZM_P2P=1; starts the carrier on first use */
uint32_t wzmnet_vip(void);                 /* our virtual IPv4 (host order), 0 when off */
int wzmnet_is_vip(uint32_t a);             /* a in 10.77.0.0/16 and p2p on */
void wzmnet_add_peer(const char *list);    /* "ip[:port],..." to call (typed in) */
int wzmnet_route(uint32_t dst, uint16_t dport, uint16_t sport, const void *buf, size_t n);   /* 1 = sent via peers */
int wzmnet_map_src(uint32_t *ip, uint16_t *port);   /* loopback proxy source -> peer vip:port */
void wzmnet_cmd(const char *cmd);          /* lab command lan:net_* (server browser: net_host=, net_join=, net_cancel, net_p2p=) */
void wzmnet_cfg(char *out, size_t cap);    /* appends net_*=... fields for the menu Lua (no leading comma) */
#endif
