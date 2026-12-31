/* lobby.h - lobbies and the lockstep tick, without any networking.
 *
 * While a game runs the server's clock makes the ticks: 60 times a second it
 * takes one input from every seat and appends them to the history. The
 * history is the game. Clients simulate it and nothing else, so all of them
 * see the same inputs in the same order and end up in the same SimState.
 * A seat without an input in time does not hold the others up.
 *
 * Since the history starts at tick 0, a player who lost the connection
 * catches up by reading it from the beginning.
 */
#ifndef PGS_LOBBY_H
#define PGS_LOBBY_H

#include "core/base.h"
#include "net/net_protocol.h"
#include "sha256.h"

#define LOBBY_NO_CLIENT      UINT32_MAX
#define SEAT_QUEUE           8u     /* inputs waiting for their tick */
#define SEAT_QUEUE_TARGET    3u     /* more than this is lag: two inputs share a tick */
#define SEAT_HOLD_TICKS      15u    /* a late player keeps running this long */
#define LOBBY_HASHES         64u    /* checkpoints kept for comparison */

typedef struct Seat {
    u32  client;                    /* LOBBY_NO_CLIENT while disconnected */
    char name[NET_NAME_MAX + 1];
    u8   key_hash[SHA256_BYTES];
    bool ready;
    SimInput queue[SEAT_QUEUE];
    u32  queued;
    SimInput last;                  /* repeated while nothing arrives */
    u32  starved;                   /* ticks without an input */
    /* how far the history was sent to this client */
    u32  sent_tick;
    size_t sent_bytes;
} Seat;

typedef struct Checkpoint { u32 tick; u64 hash; } Checkpoint;

typedef struct Lobby {
    bool used;
    bool open;                      /* listed for everyone */
    bool running;
    char code[NET_CODE_LEN + 1];
    u64  seed;
    u8   stage;
    u32  max_players;
    u32  seat_count;
    Seat seats[NET_MAX_PLAYERS];    /* dense; seat 0 is the host */
    u32  tick;                      /* ticks in the history */
    u32  empty_ticks;               /* since the last player disconnected */
    u8  *history;
    size_t history_size, history_capacity;
    Checkpoint checkpoints[LOBBY_HASHES];
} Lobby;

void lobby_init(Lobby *l, const char *code, u64 seed, u8 stage, u32 max_players, bool open);
void lobby_free(Lobby *l);

bool lobby_owns_seat(const Lobby *l, u32 seat, const u8 key_hash[SHA256_BYTES]);
/* Takes a seat; -1 if there is none. In a running game only a player who
 * already has a seat and is disconnected gets it back. */
i32  lobby_join(Lobby *l, u32 client, const char *name, const u8 key_hash[SHA256_BYTES]);
/* Before the start the seat goes away and later ones move up; in a running
 * game it stays, because the sim cannot lose a player. */
void lobby_drop(Lobby *l, u32 seat);
u32  lobby_connected(const Lobby *l);
bool lobby_can_start(const Lobby *l);

void lobby_push_input(Lobby *l, u32 seat, const SimInput *in);
/* Makes one tick. False if the history may not grow by it. */
bool lobby_tick(Lobby *l, size_t *history_budget);

/* Fills a NET_S_TICKS message with what this seat has not been sent yet and
 * advances it. False if it is up to date. */
bool lobby_next_ticks(Lobby *l, u32 seat, NetWriter *w);

/* Compares a reported hash with the first one for that tick. False on a mismatch. */
bool lobby_check_hash(Lobby *l, u32 tick, u64 hash);

#endif
