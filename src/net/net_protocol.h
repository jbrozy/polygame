/* net_protocol.h - the wire format shared by the game and the server.
 *
 * No sockets in here, only bytes, so both sides and the tests use the same
 * code. TCP carries a stream of frames, all integers little endian:
 *
 *   u16 length | u8 type | payload        (length counts type + payload)
 *
 * Everything read from the network goes through NetReader. A reader never
 * runs past its data: a short or malformed message clears `ok`, and the
 * caller must check net_reader_done() before using what it read.
 *
 * Any change to a message bumps NET_PROTOCOL_VERSION.
 */
#ifndef PG_NET_PROTOCOL_H
#define PG_NET_PROTOCOL_H

#include "../core/base.h"
#include "../sim/input.h"

#define NET_PROTOCOL_VERSION 1u
#define NET_MAGIC            0x544E4750u   /* "PGNT" */
#define NET_DEFAULT_PORT     7777u
#define NET_FRAME_HEADER     3u
#define NET_MAX_PAYLOAD      4096u
#define NET_MAX_FRAME        (NET_FRAME_HEADER + NET_MAX_PAYLOAD)

#define NET_MAX_PLAYERS      4u
#define NET_NAME_MAX         20u           /* characters, without the terminator */
#define NET_KEY_BYTES        16u
#define NET_CODE_LEN         6u
#define NET_BOARD_ROWS       20u
#define NET_LIST_ROWS        20u
#define NET_HASH_INTERVAL    60u           /* clients report sim_hash every so many ticks */

typedef enum NetMsg {
    /* client -> server */
    NET_C_HELLO = 1,     /* u32 magic, u16 protocol, u32 sim_version, u64 fingerprint, key[16], str name */
    NET_C_PING,          /* u32 token */
    NET_C_LOBBY_CREATE,  /* u8 public, u8 max_players, u64 seed (0 = server picks), u8 campaign_stage */
    NET_C_LOBBY_JOIN,    /* code[6]; a running game takes back a player who dropped out */
    NET_C_LOBBY_LEAVE,
    NET_C_LOBBY_LIST,
    NET_C_READY,         /* u8 ready */
    NET_C_START,         /* host only, everyone ready */
    NET_C_INPUT,         /* one SimInput (net_write_input) */
    NET_C_HASH,          /* u32 tick, u64 sim_hash after that tick */
    NET_C_RUN_BEGIN,     /* u64 seed, u8 campaign_stage, u32 ticks, u64 final_hash, u32 bytes */
    NET_C_RUN_DATA,      /* the next bytes of the run: one encoded SimInput per tick */
    NET_C_BOARD,         /* u64 seed, u8 campaign_stage */

    /* server -> client */
    NET_S_WELCOME = 64,  /* u32 day, u64 daily_seed */
    NET_S_ERROR,         /* u8 NetError, str text */
    NET_S_PONG,          /* u32 token */
    NET_S_LOBBY_STATE,   /* code[6], u8 running, u64 seed, u8 stage, u8 max_players, u8 your_seat,
                            u8 count, count * { str name, u8 ready, u8 connected }; seat 0 hosts */
    NET_S_LOBBY_LEFT,
    NET_S_LOBBY_LIST,    /* u8 count, count * { code[6], u8 players, u8 max_players, u8 stage, str host } */
    NET_S_GAME_START,    /* u64 seed, u8 stage, u8 player_count, u8 your_seat, u32 live_tick */
    NET_S_TICKS,         /* u32 first_tick, u8 count, then per tick one SimInput per player */
    NET_S_DESYNC,        /* u32 tick, u8 seat: its hash differs from the first one reported */
    NET_S_GAME_END,      /* u8 NetGameEnd */
    NET_S_RUN_STATUS,    /* u8 NetRunStatus, u32 rank, u8 won, u32 ticks */
    NET_S_BOARD,         /* u64 seed, u8 stage, u8 count, count * { str name, u8 won, u32 ticks,
                            u8 world_stage, u32 kills } */
} NetMsg;

typedef enum NetError {
    NET_ERR_PROTOCOL = 1,   /* malformed or unexpected message; the connection closes */
    NET_ERR_VERSION,        /* other protocol, SIM_VERSION or rules; the connection closes */
    NET_ERR_NAME,           /* bad name, or it belongs to another key; the connection closes */
    NET_ERR_FULL,           /* no room left for this right now */
    NET_ERR_NO_LOBBY,       /* no lobby with that code, or it is full or running */
    NET_ERR_STATE,          /* not possible at the moment */
    NET_ERR_RATE,           /* too many requests */
} NetError;

typedef enum NetGameEnd {
    NET_END_LIMIT = 1,      /* the longest game the server allows */
    NET_END_SERVER,         /* the server is out of memory for games, or shutting down */
} NetGameEnd;

typedef enum NetRunStatus {
    NET_RUN_SEND = 1,       /* upload accepted: send the data */
    NET_RUN_QUEUED,         /* received, waiting for or under verification */
    NET_RUN_RANKED,         /* verified; rank is the player's place on the board */
    NET_RUN_NOT_BEST,       /* verified, but the player already has a better run there */
    NET_RUN_DESYNC,         /* re-simulating it gave another result */
    NET_RUN_INVALID,        /* broken data, too long, or a run someone else submitted */
    NET_RUN_FAILED,         /* the server could not verify it (time limit, disk) */
} NetRunStatus;

/* ------------------------------------------------------- writing messages */

typedef struct NetWriter {
    u8   data[NET_MAX_FRAME];
    u32  len;
    bool ok;     /* false once something did not fit */
} NetWriter;

void net_begin(NetWriter *w, NetMsg type);
void net_put_u8(NetWriter *w, u8 v);
void net_put_u16(NetWriter *w, u16 v);
void net_put_u32(NetWriter *w, u32 v);
void net_put_u64(NetWriter *w, u64 v);
void net_put_bytes(NetWriter *w, const void *p, u32 n);
void net_put_str(NetWriter *w, const char *s);     /* u8 length + bytes */
/* Fills in the length. False if the message was too big. */
bool net_end(NetWriter *w);

/* ------------------------------------------------------- reading messages */

typedef struct NetReader {
    const u8 *p;
    u32  left;
    bool ok;
} NetReader;

NetReader net_reader(const void *data, u32 size);
u8   net_get_u8(NetReader *r);
u16  net_get_u16(NetReader *r);
u32  net_get_u32(NetReader *r);
u64  net_get_u64(NetReader *r);
void net_get_bytes(NetReader *r, void *out, u32 n);
/* At most cap - 1 characters, printable ASCII only. Longer is malformed. */
void net_get_str(NetReader *r, char *out, u32 cap);
static inline bool net_reader_done(const NetReader *r) { return r->ok && r->left == 0; }

/* Looks for a whole frame at the start of a receive buffer.
 * Returns its total size, 0 if more bytes are needed, -1 if it is malformed. */
i32  net_frame_size(const u8 *data, u32 size);

/* ----------------------------------------------------------------- inputs
 * A mask byte says which fields follow; the rest are zero. Standing still is
 * one byte, running and turning seven. The AETHRAN source only travels with
 * CMD_AETHRAN_CAST, the only command that reads it. */
#define NET_INPUT_MAX_BYTES (12u + AETHRAN_SOURCE_MAX)

u32  net_encode_input(u8 out[NET_INPUT_MAX_BYTES], const SimInput *in);
/* Clears r->ok for anything a real client cannot produce. */
void net_decode_input(NetReader *r, SimInput *out);

/* 2..NET_NAME_MAX letters, digits, '_', '-' or single inner spaces. */
bool net_name_valid(const char *name);

#endif
