/* websocket.h - the WebSocket protocol (RFC 6455) as a server needs it for
 * browsers: the handshake, taking client frames apart, frame headers.
 *
 * No sockets in here, only bytes. Everything read comes from strangers.
 */
#ifndef PGS_WEBSOCKET_H
#define PGS_WEBSOCKET_H

#include "core/base.h"

#define WS_MAX_HEADER   4u       /* of the frames we send */
#define WS_MAX_CONTROL  125u     /* payload of a ping, pong or close */
#define WS_REPLY_MAX    256u
#define WS_ADDRESS_MAX  46u      /* as INET6_ADDRSTRLEN */

typedef enum WsHandshake { WS_MORE = 0, WS_ACCEPT, WS_REFUSE } WsHandshake;

/* Reads an HTTP request from the start of data. WS_MORE: it is not complete.
 * Otherwise reply holds the text to send and *used the size of the request.
 * forwarded gets the last address in X-Forwarded-For, or "": who a reverse
 * proxy says is asking. Only believe a proxy you know. */
WsHandshake ws_handshake(const u8 *data, u32 size, u32 *used, char reply[WS_REPLY_MAX], char forwarded[WS_ADDRESS_MAX]);

/* Takes a client's stream of frames apart, in whatever pieces it arrives. */
typedef struct WsReader {
    u8  header[14];
    u32 header_len;
    u64 left;            /* of the current frame's payload */
    u32 mask_at;
    u8  opcode;          /* 0 between frames */
    u8  control[WS_MAX_CONTROL];
    u32 control_len;
} WsReader;

typedef enum WsEvent {
    WS_NOTHING = 0,
    WS_PING,             /* answer with a pong carrying r->control */
    WS_CLOSE,
    WS_BROKEN,           /* against the protocol: hang up */
} WsEvent;

/* Decodes *size bytes at data in place: what is left is game data, *size its
 * length. On an event other than WS_NOTHING it stops: *used says how much of
 * the input it had read, the rest is to be passed in again. */
WsEvent ws_read(WsReader *r, u8 *data, u32 *size, u32 *used);

#define WS_OP_BINARY 2u
#define WS_OP_CLOSE  8u
#define WS_OP_PING   9u
#define WS_OP_PONG   10u

/* The header of an unfragmented frame of up to 65535 bytes. Returns its size. */
u32 ws_header(u8 out[WS_MAX_HEADER], u32 opcode, u32 payload);

#endif
