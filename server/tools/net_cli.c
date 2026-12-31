/* net_cli.c - talk to a server from the command line.
 *
 *   polygame_net_cli HOST[:PORT] ping
 *   polygame_net_cli HOST[:PORT] daily
 *   polygame_net_cli HOST[:PORT] top SEED [STAGE]
 *   polygame_net_cli HOST[:PORT] submit RUN.pgr
 *   polygame_net_cli HOST[:PORT] lobbytest [PLAYERS] [SECONDS]
 *   options for submit: --name NAME, --key FILE (default player.key, made on first use)
 *   --quests FILE: the game's quests.txt, if it is not found by itself
 *
 * It checks a server without the game, and its code is the example for the
 * game's own online menu.
 */
#define _CRT_SECURE_NO_WARNINGS
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../common/find_quests.h"
#include "core/hash.h"
#include "net/net_client.h"
#include "net/sim_fingerprint.h"
#include "replay/replay.h"

#define ANSWER_MS 10000u

typedef struct Session {
    const char *host;
    u16 port;
    const char *name;
    u8  key[NET_KEY_BYTES];
    u64 fingerprint;
    u32 day;
    u64 daily_seed;
} Session;

static bool load_key(const char *path, u8 key[NET_KEY_BYTES])
{
    FILE *f = fopen(path, "rb");
    if (f) {
        bool ok = fread(key, 1, NET_KEY_BYTES, f) == NET_KEY_BYTES;
        fclose(f);
        return ok;
    }
    if (!net_random_bytes(key, NET_KEY_BYTES)) return false;
    f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(key, 1, NET_KEY_BYTES, f) == NET_KEY_BYTES;
    return fclose(f) == 0 && ok;
}

/* Waits for one kind of message and prints errors that arrive instead. */
static bool wait_for(NetClient *c, NetMsg type, NetEvent *event, u32 timeout_ms)
{
    u64 end = net_time_ms() + timeout_ms;
    for (u64 now = net_time_ms(); now < end; now = net_time_ms()) {
        if (!net_poll(c, event, (u32)PG_MIN(end - now, 1000u))) {
            if (net_connected(c)) continue;
            fprintf(stderr, "the server closed the connection\n");
            return false;
        }
        if (event->type == type) return true;
        if (event->type == NET_S_ERROR) {
            char text[256];
            net_get_u8(&event->body);
            net_get_str(&event->body, text, sizeof text);
            fprintf(stderr, "server: %s\n", text);
            return false;
        }
    }
    fprintf(stderr, "no answer\n");
    return false;
}

static NetClient *sign_in(Session *s, const u8 key[NET_KEY_BYTES], const char *name)
{
    NetClient *c = net_connect(s->host, s->port, 5000);
    if (!c) { fprintf(stderr, "cannot reach %s port %u\n", s->host, (unsigned)s->port); return NULL; }
    NetEvent e;
    if (!net_send_hello(c, key, name, s->fingerprint) || !wait_for(c, NET_S_WELCOME, &e, ANSWER_MS)) {
        net_close(c);
        return NULL;
    }
    s->day = net_get_u32(&e.body);
    s->daily_seed = net_get_u64(&e.body);
    return c;
}

/* ---------------------------------------------------------------- simple */

static bool do_ping(NetClient *c)
{
    for (u32 i = 0; i < 4; ++i) {
        NetWriter w;
        NetEvent e;
        u64 start = net_time_ms();
        net_begin(&w, NET_C_PING);
        net_put_u32(&w, i);
        if (!net_send(c, &w) || !wait_for(c, NET_S_PONG, &e, ANSWER_MS)) return false;
        printf("answer after %u ms\n", (unsigned)(net_time_ms() - start));
    }
    return true;
}

static bool do_top(NetClient *c, u64 seed, u8 stage)
{
    NetWriter w;
    NetEvent e;
    net_begin(&w, NET_C_BOARD);
    net_put_u64(&w, seed);
    net_put_u8(&w, stage);
    if (!net_send(c, &w) || !wait_for(c, NET_S_BOARD, &e, ANSWER_MS)) return false;
    net_get_u64(&e.body);
    net_get_u8(&e.body);
    u32 count = net_get_u8(&e.body);
    printf("seed %" PRIu64 ", stage %u: %u runs\n", seed, stage, count);
    for (u32 i = 0; i < count && e.body.ok; ++i) {
        char name[NET_NAME_MAX + 1];
        net_get_str(&e.body, name, sizeof name);
        bool won = net_get_u8(&e.body) != 0;
        u32 ms = sim_ticks_to_ms(net_get_u32(&e.body));
        u32 world_stage = net_get_u8(&e.body);
        u32 kills = net_get_u32(&e.body);
        printf("%3u  %-20s  %s  %02u:%02u.%03u  world stage %u, %u kills\n", i + 1, name, won ? "won " : "died",
               ms / 60000u, ms / 1000u % 60u, ms % 1000u, world_stage, kills);
    }
    return e.body.ok;
}

/* ---------------------------------------------------------------- submit */

static bool send_run(NetClient *c, const Replay *r, u8 *data, u32 size)
{
    NetWriter w;
    NetEvent e;
    net_begin(&w, NET_C_RUN_BEGIN);
    net_put_u64(&w, r->seed);
    net_put_u8(&w, r->campaign_stage);
    net_put_u32(&w, r->input_count);
    net_put_u64(&w, r->final_hash);
    net_put_u32(&w, size);
    if (!net_send(c, &w) || !wait_for(c, NET_S_RUN_STATUS, &e, ANSWER_MS)) return false;
    if (net_get_u8(&e.body) != NET_RUN_SEND) { fprintf(stderr, "the server does not take runs like this one\n"); return false; }

    for (u32 at = 0; at < size;) {
        if (net_send_pending(c) > 16u * 1024u) {   /* let the network catch up */
            if (net_poll(c, &e, 20) || !net_connected(c)) { fprintf(stderr, "upload interrupted\n"); return false; }
            continue;
        }
        u32 n = PG_MIN(size - at, NET_MAX_PAYLOAD);
        net_begin(&w, NET_C_RUN_DATA);
        net_put_bytes(&w, data + at, n);
        if (!net_send(c, &w)) return false;
        at += n;
    }

    for (u32 quiet = 0;;) {
        if (!net_poll(c, &e, 5000)) {
            if (!net_connected(c)) { fprintf(stderr, "the server closed the connection\n"); return false; }
            net_begin(&w, NET_C_PING);             /* a long check: stay connected */
            net_put_u32(&w, quiet++);
            net_send(c, &w);
            continue;
        }
        if (e.type != NET_S_RUN_STATUS) continue;
        NetRunStatus status = (NetRunStatus)net_get_u8(&e.body);
        u32 rank = net_get_u32(&e.body);
        switch (status) {
        case NET_RUN_QUEUED:   printf("sent, the server is checking the run\n"); fflush(stdout); break;
        case NET_RUN_RANKED:   printf("verified: place %u\n", rank); return true;
        case NET_RUN_NOT_BEST: printf("verified, but you already have a better run (place %u)\n", rank); return true;
        case NET_RUN_DESYNC:   fprintf(stderr, "rejected: the run plays out differently on the server\n"); return false;
        case NET_RUN_INVALID:  fprintf(stderr, "rejected: broken data, or someone else submitted this run\n"); return false;
        default:               fprintf(stderr, "the server could not check the run\n"); return false;
        }
    }
}

static bool do_submit(NetClient *c, const char *path)
{
    Replay r = { 0 };
    ReplayError err = replay_load(&r, path);
    if (err != REPLAY_OK) { fprintf(stderr, "%s: %s\n", path, replay_error_string(err)); return false; }
    u8 *data = malloc((size_t)r.input_count * NET_INPUT_MAX_BYTES + 1u);
    bool ok = false;
    if (data) {
        u32 size = 0;
        for (u32 i = 0; i < r.input_count; ++i) size += net_encode_input(data + size, &r.inputs[i]);
        ok = send_run(c, &r, data, size);
    }
    free(data);
    replay_free(&r);
    return ok;
}

/* ------------------------------------------------------------- lobbytest
 * Plays a game with several made-up players and checks that all of them
 * receive the same ticks. */

typedef struct Bot {
    NetClient *net;
    Hasher ticks_hash;
    u32 ticks;
    u32 worst_gap_ms;
    u64 last_ms;
    bool started;
} Bot;

static bool bot_receive(Bot *b, u32 players)
{
    NetEvent e;
    for (u32 wait = 1; net_poll(b->net, &e, wait); wait = 0) {
        if (e.type == NET_S_GAME_START) { b->started = true; b->last_ms = net_time_ms(); }
        if (e.type == NET_S_DESYNC || e.type == NET_S_GAME_END) return false;
        if (e.type != NET_S_TICKS) continue;
        u32 first = net_get_u32(&e.body), count = net_get_u8(&e.body);
        if (first != b->ticks) return false;
        for (const u8 *p = e.body.p; p < e.body.p + e.body.left; ++p) hasher_u8(&b->ticks_hash, *p);
        for (u32 i = 0; i < count * players; ++i) {
            SimInput in;
            net_decode_input(&e.body, &in);
        }
        if (!net_reader_done(&e.body)) return false;
        b->ticks += count;
        u64 now = net_time_ms();
        b->worst_gap_ms = PG_MAX(b->worst_gap_ms, (u32)(now - b->last_ms));
        b->last_ms = now;
    }
    return net_connected(b->net);
}

static bool do_lobbytest(Session *s, u32 players, u32 seconds)
{
    Bot bots[NET_MAX_PLAYERS] = { 0 };
    char code[NET_CODE_LEN + 1] = { 0 };
    NetWriter w;
    NetEvent e;
    bool ok = true;

    for (u32 i = 0; i < players && ok; ++i) {
        u8 key[NET_KEY_BYTES];
        char name[NET_NAME_MAX + 1];
        snprintf(name, sizeof name, "testbot-%u", i + 1);
        hasher_init(&bots[i].ticks_hash);
        ok = net_random_bytes(key, sizeof key) && (bots[i].net = sign_in(s, key, name)) != NULL;
        if (!ok) break;
        net_begin(&w, i == 0 ? NET_C_LOBBY_CREATE : NET_C_LOBBY_JOIN);
        if (i == 0) { net_put_u8(&w, 0); net_put_u8(&w, (u8)players); net_put_u64(&w, 0); net_put_u8(&w, 0); }
        else        net_put_bytes(&w, code, NET_CODE_LEN);
        ok = net_send(bots[i].net, &w) && wait_for(bots[i].net, NET_S_LOBBY_STATE, &e, ANSWER_MS);
        if (ok && i == 0) net_get_bytes(&e.body, code, NET_CODE_LEN);
        net_begin(&w, NET_C_READY);
        net_put_u8(&w, 1);
        ok = ok && net_send(bots[i].net, &w);
    }
    /* the host sees everyone ready before it starts */
    for (u32 ready = 0; ok && ready < players;) {
        ok = wait_for(bots[0].net, NET_S_LOBBY_STATE, &e, ANSWER_MS);
        u8 skip[NET_CODE_LEN + 1 + 8 + 1 + 1 + 1];
        net_get_bytes(&e.body, skip, sizeof skip);
        u32 count = net_get_u8(&e.body);
        ready = 0;
        for (u32 i = 0; ok && i < count; ++i) {
            char name[NET_NAME_MAX + 1];
            net_get_str(&e.body, name, sizeof name);
            ready += net_get_u8(&e.body);
            net_get_u8(&e.body);
        }
    }
    if (ok) {
        net_begin(&w, NET_C_START);
        ok = net_send(bots[0].net, &w);
        printf("lobby %s, %u players, %u seconds\n", code, players, seconds);
        fflush(stdout);
    }

    const u32 wanted = seconds * SIM_TICK_RATE;
    u64 start = net_time_ms(), sent = 0;
    bool done = false;
    while (ok && !done && net_time_ms() - start < (u64)(seconds + 10u) * 1000u) {
        done = true;
        bool send = (net_time_ms() - start) * SIM_TICK_RATE / 1000u > sent;
        for (u32 i = 0; i < players && ok; ++i) {
            ok = bot_receive(&bots[i], players);
            if (send && bots[i].started) {
                SimInput in = { .move_z = 127, .yaw_delta = (i16)(sent % 200u), .buttons = (u16)(1u << i) };
                u8 bytes[NET_INPUT_MAX_BYTES];
                net_begin(&w, NET_C_INPUT);
                net_put_bytes(&w, bytes, net_encode_input(bytes, &in));
                net_send(bots[i].net, &w);
            }
            done = done && bots[i].ticks >= wanted;
        }
        if (send) ++sent;
    }
    for (u32 i = 0; i < players; ++i) {
        if (bots[i].net) printf("player %u: %u ticks, longest pause %u ms\n", i + 1, bots[i].ticks, bots[i].worst_gap_ms);
        net_close(bots[i].net);
    }
    return ok && done;
}

/* ------------------------------------------------------------------ main */

static int usage(void)
{
    fprintf(stderr, "polygame_net_cli HOST[:PORT] ping | daily | top SEED [STAGE] | submit RUN.pgr | lobbytest [PLAYERS] [SECONDS]\n"
                    "  --name NAME   your name on the leaderboard\n"
                    "  --key FILE    your player key (player.key)\n"
                    "  --quests FILE the game's assets/quests/quests.txt\n");
    return 2;
}

int main(int argc, char **argv)
{
    Session s = { .port = NET_DEFAULT_PORT, .name = "player" };
    const char *key_path = "player.key", *quests = NULL;
    char *args[4] = { 0 };
    u32 count = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--name") == 0 && i + 1 < argc)     s.name = argv[++i];
        else if (strcmp(argv[i], "--key") == 0 && i + 1 < argc) key_path = argv[++i];
        else if (strcmp(argv[i], "--quests") == 0 && i + 1 < argc) quests = argv[++i];
        else if (count < ARRAY_COUNT(args))                     args[count++] = argv[i];
        else return usage();
    }
    if (count < 2) return usage();
    char *colon = strrchr(args[0], ':');
    if (colon && strchr(args[0], ':') == colon) {   /* more than one: an IPv6 address */
        *colon = 0;
        s.port = (u16)strtoul(colon + 1, NULL, 10);
    }
    s.host = args[0];
    if (!net_name_valid(s.name)) { fprintf(stderr, "names are 2 to 20 letters, digits, spaces, _ or -\n"); return 2; }
    if (!find_quests(quests)) return 1;
    s.fingerprint = sim_fingerprint();

    const char *command = args[1];
    if (strcmp(command, "lobbytest") == 0) {
        u32 players = args[2] ? (u32)strtoul(args[2], NULL, 10) : 4u;
        u32 seconds = args[3] ? (u32)strtoul(args[3], NULL, 10) : 10u;
        if (players < 1 || players > NET_MAX_PLAYERS || seconds < 1 || seconds > 3600) return usage();
        return do_lobbytest(&s, players, seconds) ? 0 : 1;
    }
    char guest[NET_NAME_MAX + 1];
    if (strcmp(command, "submit") == 0) {
        if (!load_key(key_path, s.key)) { fprintf(stderr, "cannot read or make the key file %s\n", key_path); return 1; }
    } else {   /* just looking: no key file, and nobody else's name */
        net_random_bytes(s.key, sizeof s.key);
        snprintf(guest, sizeof guest, "guest-%02x%02x%02x%02x", s.key[0], s.key[1], s.key[2], s.key[3]);
        s.name = guest;
    }
    NetClient *c = sign_in(&s, s.key, s.name);
    if (!c) return 1;
    bool ok;
    if (strcmp(command, "ping") == 0)       ok = do_ping(c);
    else if (strcmp(command, "daily") == 0) { printf("daily seed: %" PRIu64 "\n", s.daily_seed); ok = true; }
    else if (strcmp(command, "top") == 0 && args[2]) ok = do_top(c, strtoull(args[2], NULL, 10), args[3] ? (u8)strtoul(args[3], NULL, 10) : 0);
    else if (strcmp(command, "submit") == 0 && args[2]) ok = do_submit(c, args[2]);
    else { net_close(c); return usage(); }
    net_close(c);
    return ok ? 0 : 1;
}
