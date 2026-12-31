/* net_client.h - one connection to the server, for Windows, Linux and browsers.
 *
 * Never blocks after net_connect: the game polls it once per frame. Plain
 * TCP without encryption; the player key is a throwaway secret made for this
 * game, never a real password.
 *
 * In a browser it is a WebSocket carrying the same bytes, encrypted when the
 * page is. net_connect then returns at once and a failure shows up as
 * net_connected turning false.
 */
#ifndef PG_NET_CLIENT_H
#define PG_NET_CLIENT_H

#include "net_protocol.h"

typedef struct NetClient NetClient;

typedef struct NetEvent {
    NetMsg    type;
    NetReader body;      /* valid until the next net_poll */
} NetEvent;

/* Waits at most timeout_ms per address. NULL if nobody answers. Browser: host
 * may be a ws:// or wss:// address; port 0 picks the usual one for the page. */
NetClient *net_connect(const char *host, u16 port, u32 timeout_ms);
void       net_close(NetClient *c);

/* Queues a finished message. False once the connection is lost. */
bool net_send(NetClient *c, NetWriter *w);
/* Bytes queued but not sent yet; keep it small when uploading. */
u32  net_send_pending(const NetClient *c);

/* Sends what is queued and returns the next message, if one is there,
 * waiting up to wait_ms for it. */
bool net_poll(NetClient *c, NetEvent *event, u32 wait_ms);
bool net_connected(const NetClient *c);

bool net_send_hello(NetClient *c, const u8 key[NET_KEY_BYTES], const char *name, u64 fingerprint);

/* A clock that only runs forward, for timeouts and pings. */
u64  net_time_ms(void);

/* Random bytes from the operating system, for a new player key. */
bool net_random_bytes(void *out, u32 n);

#endif
