/* net_websocket.h - the browser's side of net_client.c: a WebSocket that
 * behaves like a non-blocking socket. */
#ifndef PG_NET_WEBSOCKET_H
#define PG_NET_WEBSOCKET_H

#include "../core/base.h"

/* host is a name, or a whole ws:// or wss:// address (port ignored). A page
 * served over HTTPS may only open encrypted connections, so there a bare name
 * becomes wss://HOST/ws and otherwise ws://HOST:7777. 0 if it makes no sense. */
int  web_socket_open(const char *host, u16 port);
void web_socket_close(int socket);

/* Bytes taken or given, -1 for not now, 0 once the connection is gone. */
int  web_socket_send(int socket, const u8 *data, u32 size);
int  web_socket_recv(int socket, u8 *out, u32 capacity);

#endif
