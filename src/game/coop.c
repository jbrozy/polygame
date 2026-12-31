#define _CRT_SECURE_NO_WARNINGS
#include "coop.h"

#include "../net/net_client.h"
#include "../net/sim_fingerprint.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#define TICK_SECONDS     (1.0 / SIM_TICK_RATE)
#define DIAL_TIMEOUT_MS  5000u
#define GREET_TIMEOUT_MS 10000u
#define SILENCE_MS       10000u   /* pings are answered and ticks never stop: longer means gone */
#define PING_EVERY_MS    1000u
#define LIST_EVERY_MS    2000u    /* the list of open lobbies keeps itself up to date */
#define REDIAL_AFTER_MS  2000u
#define REDIALS          20u      /* the server closes a deserted run after two minutes */

/* Received ticks wait here. The server sends at most 255 per message, and
 * nothing is read while the next message might not fit: TCP then holds a long
 * history back until we have simulated what we got. */
#define QUEUE_TICKS      1024u
#define MESSAGE_TICKS    255u

/* A few ticks in hand hide an uneven connection. The buffer grows when it ran
 * dry and slowly shrinks again. */
#define BUFFER_MIN       2u
#define BUFFER_MAX       10u
#define BUFFER_CALM      (30u * SIM_TICK_RATE)
#define CATCH_UP_TICKS   30u      /* more than this in hand: simulate as fast as possible */
#define CATCH_UP_MS      12u      /* per frame, so the window stays alive */

typedef struct TickInputs { SimInput seat[SIM_MAX_PLAYERS]; } TickInputs;

/* Shared with the dialling thread, which may outlive our interest in it.
 * Whoever comes last frees it. */
typedef struct Dial {
    mtx_t mu;
    bool  done, abandoned;
    NetClient *net;
    char  host[COOP_HOST_MAX];
    u16   port;
} Dial;

struct Coop {
    CoopView view;
    char  key_path[512];
    char  host[COOP_HOST_MAX];
    u16   port;
    char  name[NET_NAME_MAX + 1];
    u64   fingerprint;
    Dial *dial;
    NetClient *net;
    u64   greeted_ms, heard_ms, pinged_ms, listed_ms, redial_ms;
    u32   redials;

    u32   live_tick;              /* where the run was when we came (back) */
    u32   next_tick;              /* the next one the server will send */
    TickInputs queue[QUEUE_TICKS];
    u32   queue_first, queue_count;
    u32   buffer, calm_ticks;
    bool  buffering;
    double send_clock;
    u32   quiet_inputs;           /* sent since the last one with a turn in it */
    CoopEvent event;
};

static void say(Coop *c, const char *text) { snprintf(c->view.message, sizeof c->view.message, "%s", text); }

/* ------------------------------------------------------------- the player */

static bool load_key(const char *path, u8 key[NET_KEY_BYTES])
{
    FILE *f = fopen(path, "rb");
    if (f) {
        bool ok = fread(key, 1, NET_KEY_BYTES, f) == NET_KEY_BYTES;
        fclose(f);
        if (ok) return true;
    }
    if (!net_random_bytes(key, NET_KEY_BYTES)) return false;
    f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(key, 1, NET_KEY_BYTES, f) == NET_KEY_BYTES;
    return fclose(f) == 0 && ok;
}

/* HOST, HOST:PORT, an IPv6 address, or [IPv6]:PORT. In a browser also a whole
 * WebSocket address, which is kept as it is with port 0; without a port the
 * browser's net_connect picks one (0) that fits the page. */
static bool parse_address(const char *text, char host[COOP_HOST_MAX], u16 *port)
{
    char copy[COOP_HOST_MAX];
    while (*text == ' ') ++text;
    size_t len = strlen(text);
    while (len && text[len - 1] == ' ') --len;
    if (len == 0 || len >= sizeof copy) return false;
    memcpy(copy, text, len);
    copy[len] = 0;
#ifdef __EMSCRIPTEN__
    if (strncmp(copy, "ws://", 5) == 0 || strncmp(copy, "wss://", 6) == 0) {
        snprintf(host, COOP_HOST_MAX, "%s", copy);
        *port = 0;
        return true;
    }
#endif

    char *name = copy, *colon = strrchr(copy, ':'), *bracket = strchr(copy, ']');
    if (copy[0] == '[') {
        if (!bracket) return false;
        name = copy + 1;
        *bracket = 0;
        colon = bracket[1] == ':' ? bracket + 1 : NULL;
    } else if (colon && strchr(copy, ':') != colon) {
        colon = NULL;                 /* several colons: IPv6 without a port */
    }
#ifdef __EMSCRIPTEN__
    *port = 0;
#else
    *port = NET_DEFAULT_PORT;
#endif
    if (colon) {
        char *end;
        unsigned long p = strtoul(colon + 1, &end, 10);
        if (end == colon + 1 || *end || p == 0 || p > 65535) return false;
        *port = (u16)p;
        *colon = 0;
    }
    if (!name[0]) return false;
    snprintf(host, COOP_HOST_MAX, "%s", name);
    return true;
}

/* ---------------------------------------------------------------- dialling */

static void free_dial(Dial *d)
{
    net_close(d->net);
    mtx_destroy(&d->mu);
    free(d);
}

static int dial_main(void *arg)
{
    Dial *d = arg;
    NetClient *net = net_connect(d->host, d->port, DIAL_TIMEOUT_MS);
    mtx_lock(&d->mu);
    d->net = net;
    d->done = true;
    bool abandoned = d->abandoned;
    mtx_unlock(&d->mu);
    if (abandoned) free_dial(d);
    return 0;
}

static void start_dial(Coop *c)
{
    Dial *d = calloc(1, sizeof *d);
    if (!d) return;
    if (mtx_init(&d->mu, mtx_plain) != thrd_success) { free(d); return; }
    snprintf(d->host, sizeof d->host, "%s", c->host);
    d->port = c->port;
#ifdef __EMSCRIPTEN__
    dial_main(d);   /* a browser connects in the background by itself */
#else
    thrd_t thread;
    if (thrd_create(&thread, dial_main, d) != thrd_success) { free_dial(d); return; }
    thrd_detach(thread);
#endif
    c->dial = d;
    c->view.link = COOP_LINK_DIALING;
}

static void abandon_dial(Coop *c)
{
    Dial *d = c->dial;
    if (!d) return;
    c->dial = NULL;
    mtx_lock(&d->mu);
    d->abandoned = true;
    bool done = d->done;
    mtx_unlock(&d->mu);
    if (done) free_dial(d);
}

static void drop_link(Coop *c)
{
    abandon_dial(c);
    net_close(c->net);
    c->net = NULL;
    c->view.link = COOP_LINK_DOWN;
    c->view.ping_ms = 0;
    c->queue_count = 0;
}

/* The connection is gone or never came. Outside a run that is the end of it;
 * in one we try again for a while. */
static void link_failed(Coop *c, const char *why)
{
    drop_link(c);
    if (c->view.place != COOP_RUN) {
        c->view.place = COOP_NOWHERE;
        say(c, why);
        return;
    }
    if (c->redials++ < REDIALS) { c->redial_ms = net_time_ms() + REDIAL_AFTER_MS; return; }
    c->view.place = COOP_NOWHERE;
    say(c, "The connection was lost");
    c->event = COOP_RUN_LOST;
}

static void poll_dial(Coop *c)
{
    Dial *d = c->dial;
    mtx_lock(&d->mu);
    bool done = d->done;
    mtx_unlock(&d->mu);
    if (!done) return;
    c->net = d->net;
    d->net = NULL;
    c->dial = NULL;
    free_dial(d);

    u8 key[NET_KEY_BYTES];
    if (!c->net) { link_failed(c, "No server answers at this address"); return; }
    if (!load_key(c->key_path, key)) { link_failed(c, "Could not write player.key next to the game"); return; }
    net_send_hello(c->net, key, c->name, c->fingerprint);
    c->view.link = COOP_LINK_GREETING;
    c->greeted_ms = c->heard_ms = c->pinged_ms = net_time_ms();
}

/* ---------------------------------------------------------------- requests */

static void send_simple(Coop *c, NetMsg type)
{
    if (c->view.link != COOP_LINK_UP) return;
    NetWriter w;
    net_begin(&w, type);
    net_send(c->net, &w);
}

static void send_join(Coop *c, const char *code)
{
    NetWriter w;
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, code, NET_CODE_LEN);
    net_send(c->net, &w);
}

void coop_refresh(Coop *c)
{
    c->listed_ms = net_time_ms();
    send_simple(c, NET_C_LOBBY_LIST);
}

void coop_create_lobby(Coop *c, u32 max_players, bool open)
{
    if (c->view.link != COOP_LINK_UP || c->view.place != COOP_BROWSING) return;
    c->view.message[0] = 0;
    NetWriter w;
    net_begin(&w, NET_C_LOBBY_CREATE);
    net_put_u8(&w, open);
    net_put_u8(&w, (u8)max_players);
    net_put_u64(&w, 0);                   /* the server picks the seed */
    net_put_u8(&w, CAMPAIGN_STAGE_CRYPT);
    net_send(c->net, &w);
}

void coop_join_lobby(Coop *c, const char *code)
{
    if (c->view.link != COOP_LINK_UP || c->view.place != COOP_BROWSING) return;
    c->view.message[0] = 0;
    if (strlen(code) != NET_CODE_LEN) { say(c, "A lobby code has six characters"); return; }
    char upper[NET_CODE_LEN];
    for (u32 i = 0; i < NET_CODE_LEN; ++i) upper[i] = (char)toupper((unsigned char)code[i]);
    send_join(c, upper);
}

void coop_leave_lobby(Coop *c)
{
    if (c->view.place == COOP_LOBBY) send_simple(c, NET_C_LOBBY_LEAVE);
}

void coop_set_ready(Coop *c, bool ready)
{
    if (c->view.link != COOP_LINK_UP || c->view.place != COOP_LOBBY) return;
    NetWriter w;
    net_begin(&w, NET_C_READY);
    net_put_u8(&w, ready);
    net_send(c->net, &w);
}

void coop_start_run(Coop *c)
{
    if (coop_can_start(&c->view)) send_simple(c, NET_C_START);
}

bool coop_can_start(const CoopView *v)
{
    if (v->place != COOP_LOBBY || v->seat != 0) return false;
    for (u32 i = 1; i < v->seat_count; ++i) if (!v->seats[i].ready) return false;
    return true;
}

/* ----------------------------------------------------------------- answers
 * The server is not trusted blindly either: everything is checked before use,
 * and a message that makes no sense ends the connection. */

static bool on_lobby_state(Coop *c, NetReader *r)
{
    CoopView *v = &c->view;
    CoopSeat seats[SIM_MAX_PLAYERS] = { 0 };
    char code[NET_CODE_LEN + 1] = { 0 };
    net_get_bytes(r, code, NET_CODE_LEN);
    net_get_u8(r);
    net_get_u64(r);
    net_get_u8(r);
    u32 max_players = net_get_u8(r);
    u32 seat = net_get_u8(r);
    u32 count = net_get_u8(r);
    if (!r->ok || count == 0 || count > SIM_MAX_PLAYERS || seat >= count) return false;
    for (u32 i = 0; i < count; ++i) {
        net_get_str(r, seats[i].name, sizeof seats[i].name);
        seats[i].ready = net_get_u8(r) != 0;
        seats[i].connected = net_get_u8(r) != 0;
    }
    if (!net_reader_done(r)) return false;
    memcpy(v->code, code, sizeof code);
    memcpy(v->seats, seats, sizeof seats);
    v->seat_count = count;
    v->max_players = max_players;
    v->seat = seat;
    if (v->place != COOP_RUN) v->place = COOP_LOBBY;
    return true;
}

static bool on_lobby_list(Coop *c, NetReader *r)
{
    u32 count = net_get_u8(r);
    if (!r->ok || count > NET_LIST_ROWS) return false;
    CoopListing list[NET_LIST_ROWS] = { 0 };
    for (u32 i = 0; i < count; ++i) {
        net_get_bytes(r, list[i].code, NET_CODE_LEN);
        list[i].players = net_get_u8(r);
        list[i].max_players = net_get_u8(r);
        net_get_u8(r);
        net_get_str(r, list[i].host, sizeof list[i].host);
    }
    if (!net_reader_done(r)) return false;
    memcpy(c->view.list, list, sizeof list);
    c->view.list_count = count;
    return true;
}

static bool on_game_start(Coop *c, Game *g, NetReader *r)
{
    CoopView *v = &c->view;
    u64 seed = net_get_u64(r);
    u32 stage = net_get_u8(r);
    u32 count = net_get_u8(r);
    u32 seat = net_get_u8(r);
    c->live_tick = net_get_u32(r);
    if (!net_reader_done(r) || stage >= CAMPAIGN_STAGE_COUNT || count == 0 || count > SIM_MAX_PLAYERS || seat >= count) return false;

    bool same_run = v->place == COOP_RUN && g->mode == GAME_MODE_ONLINE && g->shared.seed == seed &&
                    g->shared.player_count == count && g->seat == seat;
    if (!same_run) {
        game_start_online(g, seed, (CampaignStage)stage, count, seat);
        v->desync = false;
        c->event = COOP_RUN_STARTED;
    }
    game_online_forget_turns(g);
    v->place = COOP_RUN;
    v->seat = seat;
    v->seat_count = count;
    v->message[0] = 0;
    c->redials = 0;
    c->next_tick = 0;             /* the history always comes from its beginning */
    c->queue_first = c->queue_count = 0;
    c->buffer = BUFFER_MIN;
    c->calm_ticks = 0;
    c->buffering = true;
    c->send_clock = 0.0;
    c->quiet_inputs = 0;
    return true;
}

static bool on_ticks(Coop *c, const Game *g, NetReader *r)
{
    u32 first = net_get_u32(r);
    u32 count = net_get_u8(r);
    if (!r->ok || first != c->next_tick || count > QUEUE_TICKS - c->queue_count) return false;
    for (u32 i = 0; i < count; ++i) {
        TickInputs in = { 0 };
        for (u32 s = 0; s < g->shared.player_count; ++s) net_decode_input(r, &in.seat[s]);
        if (!r->ok) return false;
        if (c->next_tick++ < g->shared.tick) continue;   /* simulated before the connection broke */
        c->queue[(c->queue_first + c->queue_count++) % QUEUE_TICKS] = in;
    }
    return net_reader_done(r);
}

static bool handle(Coop *c, Game *g, const NetEvent *e)
{
    CoopView *v = &c->view;
    NetReader r = e->body;
    if (e->type == NET_S_ERROR) {
        char text[160] = "";
        net_get_u8(&r);
        net_get_str(&r, text, sizeof text);
        if (!net_reader_done(&r)) return false;
        if (v->link == COOP_LINK_UP && v->place == COOP_RUN && c->next_tick == 0) {
            /* coming back into the run was refused: it is over */
            drop_link(c);
            v->place = COOP_NOWHERE;
            say(c, "The server has closed this run");
            c->event = COOP_RUN_LOST;
            return true;
        }
        snprintf(v->message, sizeof v->message, "Server: %s", text);
        return true;
    }
    if (v->link == COOP_LINK_GREETING) {
        if (e->type != NET_S_WELCOME) return false;
        v->link = COOP_LINK_UP;
        if (v->place == COOP_RUN) { c->next_tick = 0; send_join(c, v->code); }
        else { v->place = COOP_BROWSING; v->message[0] = 0; coop_refresh(c); }
        return true;
    }
    switch (e->type) {
    case NET_S_PONG:        v->ping_ms = (u32)net_time_ms() - net_get_u32(&r); return net_reader_done(&r);
    case NET_S_LOBBY_STATE: return on_lobby_state(c, &r);
    case NET_S_LOBBY_LIST:  return on_lobby_list(c, &r);
    case NET_S_LOBBY_LEFT:  if (v->place == COOP_LOBBY) { v->place = COOP_BROWSING; coop_refresh(c); } return true;
    case NET_S_GAME_START:  return on_game_start(c, g, &r);
    case NET_S_TICKS:       return v->place == COOP_RUN && on_ticks(c, g, &r);
    case NET_S_DESYNC: {
        u32 tick = net_get_u32(&r);
        u32 seat = net_get_u8(&r);
        if (!net_reader_done(&r)) return false;
        /* the first hash the server heard is not the truth, so everybody is told */
        if (!v->desync) { v->desync = true; v->desync_tick = tick; }
        (void)seat;
        return true;
    }
    case NET_S_GAME_END: {
        bool limit = net_get_u8(&r) == NET_END_LIMIT;
        v->place = COOP_BROWSING;
        say(c, limit ? "The run reached the server's time limit" : "The server had to end the run");
        c->event = COOP_RUN_LOST;
        return true;
    }
    default: return true;   /* leaderboard answers: not asked for here */
    }
}

static void poll_link(Coop *c, Game *g)
{
    u64 now = net_time_ms();
    NetEvent e;
    while (c->net && c->queue_count + MESSAGE_TICKS <= QUEUE_TICKS) {
        if (!net_poll(c->net, &e, 0)) {
            if (net_connected(c->net)) break;
            /* a refusal closes the connection too: keep what it said */
            char why[160];
            snprintf(why, sizeof why, "%s", c->view.message[0] ? c->view.message
                     : c->view.link == COOP_LINK_GREETING ? "No Polygame server answers at this address"
                     : "The server closed the connection");
            link_failed(c, why);
            return;
        }
        c->heard_ms = now;
        if (!handle(c, g, &e)) { link_failed(c, "The server sent something this game does not understand"); return; }
    }
    if (!c->net) return;
    if (c->queue_count + MESSAGE_TICKS > QUEUE_TICKS) c->heard_ms = now;   /* we did not listen */
    if (c->view.link == COOP_LINK_GREETING && now - c->greeted_ms > GREET_TIMEOUT_MS) {
        link_failed(c, "This does not seem to be a Polygame server");
    } else if (now - c->heard_ms > SILENCE_MS) {
        link_failed(c, "The server stopped answering");
    } else if (c->view.link == COOP_LINK_UP && now - c->pinged_ms >= PING_EVERY_MS) {
        c->pinged_ms = now;
        NetWriter w;
        net_begin(&w, NET_C_PING);
        net_put_u32(&w, (u32)now);
        net_send(c->net, &w);
    }
    if (c->view.place == COOP_BROWSING && now - c->listed_ms >= LIST_EVERY_MS) coop_refresh(c);
}

/* ----------------------------------------------------------------- the run */

static void send_inputs(Coop *c, Game *g, double frame_seconds, const FrameInput *input)
{
    if (c->view.link != COOP_LINK_UP || c->next_tick == 0 || c->view.catching_up) return;
    c->send_clock = PG_MIN(c->send_clock + frame_seconds, 4.0 * TICK_SECONDS);
    while (c->send_clock >= TICK_SECONDS) {
        c->send_clock -= TICK_SECONDS;
        SimInput in = game_online_input(g, input);
        u8 bytes[NET_INPUT_MAX_BYTES];
        NetWriter w;
        net_begin(&w, NET_C_INPUT);
        net_put_bytes(&w, bytes, net_encode_input(bytes, &in));
        net_send(c->net, &w);
        c->quiet_inputs = in.yaw_delta || in.pitch_delta ? 0 : c->quiet_inputs + 1;
    }
    /* Everything sent has long come back, so nothing is ahead. If the server
     * had to throw an input away, the view finds the sim's angles again here. */
    if (c->quiet_inputs > 3 * SIM_TICK_RATE && sim_player(&g->curr)->health > 0) {
        g->turn_ahead = g->pending_yaw;
        g->tilt_ahead = g->pending_pitch;
    }
}

static void play_tick(Coop *c, Game *g)
{
    game_online_tick(g, c->queue[c->queue_first].seat);
    c->queue_first = (c->queue_first + 1) % QUEUE_TICKS;
    c->queue_count--;
    u32 tick = g->shared.tick;
    if (tick % NET_HASH_INTERVAL != 0 || c->view.link != COOP_LINK_UP || c->view.catching_up) return;
    NetWriter w;
    net_begin(&w, NET_C_HASH);
    net_put_u32(&w, tick);
    net_put_u64(&w, sim_hash(&g->shared));
    net_send(c->net, &w);
}

static void play_ticks(Coop *c, Game *g, double frame_seconds)
{
    CoopView *v = &c->view;
    v->catching_up = c->queue_count > CATCH_UP_TICKS || (v->link == COOP_LINK_UP && g->shared.tick < c->live_tick);
    v->catch_up_percent = c->live_tick ? (u32)PG_MIN(100u, (u64)g->shared.tick * 100u / c->live_tick) : 100u;
    if (v->catching_up) {
        u64 end = net_time_ms() + CATCH_UP_MS;
        while (c->queue_count > c->buffer && net_time_ms() < end) play_tick(c, g);
        g->accumulator = TICK_SECONDS;
        return;
    }
    /* 0..TICK_SECONDS between frames: how far the picture is between prev and
     * curr. It stands at the end while there is nothing to play. */
    if (c->buffering) {
        g->accumulator = TICK_SECONDS;
        if (c->queue_count < c->buffer) return;
        c->buffering = false;
    } else {
        u32 spare = c->queue_count > c->buffer + 1u ? c->queue_count - c->buffer - 1u : 0u;
        g->accumulator += frame_seconds * (1.0 + 0.04 * (double)spare);   /* unnoticeable, but it catches up */
    }
    while (g->accumulator >= TICK_SECONDS) {
        if (c->queue_count == 0) {
            g->accumulator = TICK_SECONDS;
            c->buffering = true;
            c->buffer = PG_MIN(c->buffer + 1u, BUFFER_MAX);
            c->calm_ticks = 0;
            return;
        }
        g->accumulator -= TICK_SECONDS;
        play_tick(c, g);
        if (++c->calm_ticks >= BUFFER_CALM) {
            c->calm_ticks = 0;
            c->buffer = PG_MAX(c->buffer - 1u, BUFFER_MIN);
        }
    }
}

CoopEvent coop_update(Coop *c, Game *g, double frame_seconds, const FrameInput *input)
{
    c->event = COOP_NOTHING;
    if (c->dial) poll_dial(c);
    if (c->net) poll_link(c, g);
    if (c->view.place == COOP_RUN) {
        if (c->view.link == COOP_LINK_DOWN && net_time_ms() >= c->redial_ms) start_dial(c);
        game_online_gather(g, input);
        send_inputs(c, g, frame_seconds, input);
        play_ticks(c, g, frame_seconds);
    }
    return c->event;
}

/* --------------------------------------------------------------- coming, going */

Coop *coop_create(const char *key_path)
{
    Coop *c = calloc(1, sizeof *c);
    if (c) snprintf(c->key_path, sizeof c->key_path, "%s", key_path);
    return c;
}

void coop_destroy(Coop *c)
{
    if (!c) return;
    drop_link(c);
    free(c);
}

const CoopView *coop_view(const Coop *c) { return &c->view; }

bool coop_connect(Coop *c, const char *address, const char *name)
{
    coop_disconnect(c);
    if (!parse_address(address, c->host, &c->port)) { say(c, "Enter the server as address or address:port"); return false; }
    if (!net_name_valid(name)) { say(c, "Names are 2 to 20 letters, digits, spaces, _ or -"); return false; }
    snprintf(c->name, sizeof c->name, "%s", name);
    c->fingerprint = sim_fingerprint();
    c->redials = 0;
    start_dial(c);
    if (!c->dial) say(c, "Could not start connecting");
    return c->dial != NULL;
}

void coop_disconnect(Coop *c)
{
    drop_link(c);
    c->view.place = COOP_NOWHERE;
    c->view.list_count = 0;
    c->view.message[0] = 0;
    c->view.desync = false;
    c->view.catching_up = false;
}
