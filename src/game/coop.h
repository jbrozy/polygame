/* coop.h - playing with others over a server (server/README.md).
 *
 * The menus and main.c talk to this; it talks to the server. coop_update runs
 * once per frame, never blocks, and does all the work:
 *
 *   - connecting, on a thread of its own, because looking up a name can take
 *     seconds
 *   - the lobby: what is open, who is in, who is ready
 *   - the run: this mage's input goes out 60 times a second, everyone's comes
 *     back with the server's ticks, and those drive the Game (game_online_tick)
 *
 * A lost connection does not end a run. The server keeps the run's whole
 * history, so the client dials again and picks up at the tick it had reached.
 */
#ifndef PG_COOP_H
#define PG_COOP_H

#include "game.h"
#include "../net/net_protocol.h"

#define COOP_HOST_MAX 128

typedef enum CoopLink {
    COOP_LINK_DOWN = 0,
    COOP_LINK_DIALING,
    COOP_LINK_GREETING,      /* connected, the server has not let us in yet */
    COOP_LINK_UP,
} CoopLink;

typedef enum CoopPlace {
    COOP_NOWHERE = 0,        /* offline, or not let in yet */
    COOP_BROWSING,           /* on the server, in no lobby */
    COOP_LOBBY,
    COOP_RUN,                /* also while a lost connection is being dialled again */
} CoopPlace;

typedef struct CoopListing {
    char code[NET_CODE_LEN + 1];
    char host[NET_NAME_MAX + 1];
    u32  players, max_players;
} CoopListing;

typedef struct CoopSeat {
    char name[NET_NAME_MAX + 1];
    bool ready, connected;
} CoopSeat;

typedef struct Coop Coop;

/* What the menus and the HUD may know. */
typedef struct CoopView {
    CoopLink  link;
    CoopPlace place;
    char      message[160];              /* why something did not work, or empty */
    CoopListing list[NET_LIST_ROWS];     /* open lobbies, as of the last coop_refresh */
    u32       list_count;
    char      code[NET_CODE_LEN + 1];    /* the lobby, also during the run */
    CoopSeat  seats[SIM_MAX_PLAYERS];    /* seat 0 is the host */
    u32       seat_count, max_players, seat;
    u32       ping_ms;
    bool      catching_up;               /* simulating the history after a rejoin */
    u32       catch_up_percent;
    bool      desync;                    /* this PC's run is no longer the others' run */
    u32       desync_tick;
} CoopView;

/* What coop_update did that the caller must act on. */
typedef enum CoopEvent {
    COOP_NOTHING = 0,
    COOP_RUN_STARTED,        /* the Game was set up for the run */
    COOP_RUN_LOST,           /* the server ended it or cannot be reached; see message */
} CoopEvent;

/* key_path: where this player's secret key is kept; made on first use. */
Coop *coop_create(const char *key_path);
void  coop_destroy(Coop *c);
const CoopView *coop_view(const Coop *c);

/* address: HOST or HOST:PORT; in a browser also ws://... or wss://... False if address or name cannot be right; see message.
 * The quest file must have been read before: server and players compare it. */
bool coop_connect(Coop *c, const char *address, const char *name);
void coop_disconnect(Coop *c);

void coop_refresh(Coop *c);
void coop_create_lobby(Coop *c, u32 max_players, bool open);
void coop_join_lobby(Coop *c, const char *code);
void coop_leave_lobby(Coop *c);
void coop_set_ready(Coop *c, bool ready);
void coop_start_run(Coop *c);            /* host only, once the others are ready */
bool coop_can_start(const CoopView *v);

CoopEvent coop_update(Coop *c, Game *g, double frame_seconds, const FrameInput *input);

#endif
