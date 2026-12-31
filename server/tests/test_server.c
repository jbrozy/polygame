/* test_server.c - the server's parts one by one, then the whole server over
 * a real connection on this machine, including clients that misbehave. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "board.h"
#include "core/rng.h"
#include "lobby.h"
#include "net/net_client.h"
#include "net/sim_fingerprint.h"
#include "replay/replay.h"
#include "server.h"
#include "verify.h"
#include "websocket.h"

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

static char g_dir[64] = "/tmp/polygame_server_test_XXXXXX";
static u16  g_port;
static u64  g_fingerprint;

static SimInput random_input(Rng *rng)
{
    SimInput in = { 0 };
    in.move_x = (i8)rng_range(rng, -127, 127);
    in.move_z = (i8)rng_range(rng, -127, 127);
    if (rng_range(rng, 0, 1)) in.yaw_delta = (i16)rng_range(rng, -300, 300);
    if (rng_range(rng, 0, 3) == 0) in.pitch_delta = (i16)rng_range(rng, -300, 300);
    in.buttons = (u16)rng_range(rng, 0, 0x3FF);
    if (rng_range(rng, 0, 20) == 0) {
        in.command = (u8)rng_range(rng, 0, 255);
        in.command_arg = (u8)rng_range(rng, 0, 255);
        if (in.command == CMD_AETHRAN_CAST) snprintf(in.aethran_source, sizeof in.aethran_source, "set NARA = NARA + %d", rng_range(rng, 1, 9));
    }
    return in;
}

/* ----------------------------------------------------------------- parts */

static void test_sha256(void)
{
    static const u8 ABC[4] = { 0xba, 0x78, 0x16, 0xbf }, EMPTY[4] = { 0xe3, 0xb0, 0xc4, 0x42 }, LONG[4] = { 0xcd, 0xc7, 0x6e, 0x5c };
    u8 out[SHA256_BYTES];
    sha256("abc", 3, out);
    CHECK(memcmp(out, ABC, 4) == 0);
    sha256("", 0, out);
    CHECK(memcmp(out, EMPTY, 4) == 0);
    Sha256 s;                       /* a million 'a', in odd pieces */
    sha256_init(&s);
    char a[997];
    memset(a, 'a', sizeof a);
    for (u32 left = 1000000; left;) { u32 n = PG_MIN(left, (u32)sizeof a); sha256_add(&s, a, n); left -= n; }
    sha256_done(&s, out);
    CHECK(memcmp(out, LONG, 4) == 0);
}

static void test_input_codec(void)
{
    Rng rng;
    rng_seed(&rng, 1, 1);
    for (u32 i = 0; i < 20000; ++i) {
        SimInput in = random_input(&rng), back;
        u8 bytes[NET_INPUT_MAX_BYTES];
        u32 n = net_encode_input(bytes, &in);
        NetReader r = net_reader(bytes, n);
        net_decode_input(&r, &back);
        CHECK(net_reader_done(&r));
        if (in.command == CMD_NONE) in.command_arg = 0;
        CHECK(memcmp(&in, &back, sizeof in) == 0);
        r = net_reader(bytes, n - 1);       /* cut short */
        net_decode_input(&r, &back);
        CHECK(!r.ok);
    }
    SimInput full = { .command = CMD_AETHRAN_CAST }, back;   /* a source without its terminator */
    memset(full.aethran_source, 'x', sizeof full.aethran_source);
    u8 bytes[NET_INPUT_MAX_BYTES];
    NetReader r = net_reader(bytes, net_encode_input(bytes, &full));
    net_decode_input(&r, &back);
    CHECK(net_reader_done(&r) && strlen(back.aethran_source) == AETHRAN_SOURCE_MAX - 1u);

    for (u32 i = 0; i < 200000; ++i) {      /* noise never reads or writes out of bounds */
        for (u32 k = 0; k < 24; ++k) bytes[k] = (u8)rng_range(&rng, 0, 255);
        r = net_reader(bytes, (u32)rng_range(&rng, 0, 24));
        net_decode_input(&r, &back);
        CHECK(!r.ok || back.aethran_source[AETHRAN_SOURCE_MAX - 1u] == 0);
    }
}

/* What a browser sends for these bytes: one masked frame. */
static u32 browser_frame(u8 *out, u32 opcode, const u8 *data, u32 size)
{
    static const u8 MASK[4] = { 0x11, 0xA5, 0x00, 0xFE };
    u32 n = ws_header(out, opcode, size);
    out[1] |= 0x80u;
    memcpy(out + n, MASK, 4);
    n += 4;
    for (u32 i = 0; i < size; ++i) out[n + i] = data[i] ^ MASK[i & 3u];
    return n + size;
}

static void test_websocket(void)
{
    static const char ASK[] = "GET /ws HTTP/1.1\r\nHost: x\r\nupgrade: WebSocket\r\nConnection: keep-alive, Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nX-Forwarded-For: 1.2.3.4, 203.0.113.9\r\n\r\n";
    char reply[WS_REPLY_MAX], from[WS_ADDRESS_MAX];
    u32 used = 0;
    const u32 ask = sizeof ASK - 1u;
    for (u32 n = 0; n < ask; ++n) CHECK(ws_handshake((const u8 *)ASK, n, &used, reply, from) == WS_MORE);
    CHECK(ws_handshake((const u8 *)ASK, ask, &used, reply, from) == WS_ACCEPT && used == ask);
    CHECK(strstr(reply, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n") != NULL);   /* the example in RFC 6455 */
    CHECK(strcmp(from, "203.0.113.9") == 0);
    static const char PAGE[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";
    CHECK(ws_handshake((const u8 *)PAGE, sizeof PAGE - 1u, &used, reply, from) == WS_REFUSE && from[0] == 0);

    /* a stream of frames with pings in between, cut into odd pieces */
    static u8 wire[200000], sent[150000], got[150000];
    Rng rng;
    rng_seed(&rng, 8, 8);
    for (u32 round = 0; round < 40; ++round) {
        u32 wire_len = 0, sent_len = 0, got_len = 0, pings = 0, pongs = 0;
        while (sent_len < 60000) {
            u32 n = (u32)rng_range(&rng, 0, rng_range(&rng, 0, 9) ? 200 : 3000);
            for (u32 i = 0; i < n; ++i) sent[sent_len + i] = (u8)rng_range(&rng, 0, 255);
            wire_len += browser_frame(wire + wire_len, WS_OP_BINARY, sent + sent_len, n);
            sent_len += n;
            if (rng_range(&rng, 0, 3) == 0) { wire_len += browser_frame(wire + wire_len, WS_OP_PING, (const u8 *)"abc", 3); ++pings; }
        }
        WsReader r = { 0 };
        for (u32 at = 0; at < wire_len;) {
            u32 piece = (u32)rng_range(&rng, 1, 700), size, eaten;
            size = piece = PG_MIN(piece, wire_len - at);
            u8 buffer[700];
            memcpy(buffer, wire + at, piece);
            WsEvent event = ws_read(&r, buffer, &size, &eaten);
            CHECK(event == WS_NOTHING ? eaten == piece : event == WS_PING);
            if (event == WS_PING) { ++pongs; CHECK(r.control_len == 3 && memcmp(r.control, "abc", 3) == 0); }
            memcpy(got + got_len, buffer, size);
            got_len += size;
            at += eaten;
        }
        CHECK(got_len == sent_len && memcmp(got, sent, sent_len) == 0 && pings == pongs);
    }

    static const u8 BAD[][2] = { { 0x82, 0x01 }, { 0xC2, 0x81 }, { 0x81, 0x81 }, { 0x89, 0xFE }, { 0x09, 0x81 }, { 0x83, 0x80 } };
    for (u32 i = 0; i < ARRAY_COUNT(BAD); ++i) {   /* unmasked, reserved bit, text, long ping, cut ping, unknown */
        u8 bytes[16] = { BAD[i][0], BAD[i][1] };
        WsReader r = { 0 };
        u32 size = sizeof bytes, eaten;
        CHECK(ws_read(&r, bytes, &size, &eaten) == WS_BROKEN);
    }
    for (u32 i = 0; i < 100000; ++i) {             /* noise stays in bounds */
        u8 bytes[64];
        for (u32 k = 0; k < sizeof bytes; ++k) bytes[k] = (u8)rng_range(&rng, 0, 255);
        bytes[0] = (u8)(0x80u | (bytes[0] & 0x0Fu));
        WsReader r = { 0 };
        u32 size = sizeof bytes, eaten;
        ws_read(&r, bytes, &size, &eaten);
        CHECK(size <= eaten && eaten <= sizeof bytes);
    }
}

/* Two windows on one PC share a key. Each gets its own seat back. */
static void test_shared_key(void)
{
    Lobby l;
    u8 key[SHA256_BYTES] = { 7 }, other[SHA256_BYTES] = { 8 };
    lobby_init(&l, "ABCDEF", 5, 0, 4, true);
    CHECK(lobby_join(&l, 1, "Ann", key) == 0 && lobby_join(&l, 2, "Bob", key) == 1 && lobby_join(&l, 3, "Cid", other) == 2);
    l.running = true;
    lobby_drop(&l, 0);
    lobby_drop(&l, 1);
    CHECK(lobby_join(&l, 5, "Bob", key) == 1);
    CHECK(lobby_join(&l, 6, "Ann", key) == 0);
    lobby_drop(&l, 1);
    CHECK(lobby_join(&l, 7, "Renamed", key) == 1);
    CHECK(lobby_join(&l, 8, "Ann", key) == -1);
    lobby_free(&l);
}

static void test_names(void)
{
    CHECK(net_name_valid("jo") && net_name_valid("Meister Aldric") && net_name_valid("a_b-9"));
    CHECK(!net_name_valid("") && !net_name_valid("x") && !net_name_valid(" ab") && !net_name_valid("ab "));
    CHECK(!net_name_valid("a  b") && !net_name_valid("a\tb") && !net_name_valid("a\nb") && !net_name_valid("abcdefghijklmnopqrstu"));
}

static BoardRun make_run(const char *name, u8 key, u8 id, bool won, u32 ticks, u32 kills)
{
    BoardRun r = { .sim_version = 1, .seed = 77, .won = won, .ticks = ticks, .kills = kills, .time = 5 };
    snprintf(r.name, sizeof r.name, "%s", name);
    memset(r.key_hash, key, sizeof r.key_hash);
    memset(r.run_hash, id, sizeof r.run_hash);
    return r;
}

static void test_board(void)
{
    char path[128];
    snprintf(path, sizeof path, "%s/test_board.tsv", g_dir);
    Board b;
    CHECK(board_open(&b, path, 4));
    bool replaced;
    u8 old[SHA256_BYTES];
    BoardRun ann = make_run("Ann", 1, 1, false, 5000, 10), bob = make_run("Bob B", 2, 2, true, 9000, 3);
    CHECK(board_add(&b, &ann, &replaced, old) == BOARD_RANKED && !replaced);
    CHECK(board_add(&b, &bob, &replaced, old) == BOARD_RANKED);
    CHECK(board_rank(&b, &bob) == 1 && board_rank(&b, &ann) == 2);

    BoardRun thief = make_run("ann", 9, 3, true, 10, 0);          /* another key, other capitals */
    CHECK(board_add(&b, &thief, &replaced, old) == BOARD_TAKEN);
    BoardRun copy = make_run("Cid", 3, 2, true, 9000, 3);         /* Bob's very run */
    CHECK(board_add(&b, &copy, &replaced, old) == BOARD_TAKEN);
    BoardRun worse = make_run("Ann", 1, 4, false, 5000, 9);
    CHECK(board_add(&b, &worse, &replaced, old) == BOARD_NOT_BEST);
    BoardRun better = make_run("Ann", 1, 5, true, 8000, 0);
    CHECK(board_add(&b, &better, &replaced, old) == BOARD_RANKED && replaced && old[0] == 1);
    CHECK(board_rank(&b, &ann) == 1);
    BoardRun dan = make_run("Dan", 4, 6, false, 100, 0), eve = make_run("Eve", 5, 7, false, 100, 1), fay = make_run("Fay", 6, 8, false, 100, 2);
    CHECK(board_add(&b, &dan, &replaced, old) == BOARD_RANKED && board_add(&b, &eve, &replaced, old) == BOARD_RANKED);
    CHECK(board_add(&b, &fay, &replaced, old) == BOARD_FULL);
    board_close(&b);

    FILE *f = fopen(path, "a");      /* a crash in the middle of a line */
    fputs("1\t1\t77\t0", f);
    fclose(f);
    CHECK(board_open(&b, path, 100));
    CHECK(b.count == 4);
    CHECK(board_add(&b, &fay, &replaced, old) == BOARD_RANKED);
    board_close(&b);
    CHECK(board_open(&b, path, 100));
    const BoardRun *top[3];
    CHECK(b.count == 5 && board_top(&b, 1, 77, 0, top, 3) == 3);
    CHECK(strcmp(top[0]->name, "Ann") == 0 && strcmp(top[1]->name, "Bob B") == 0 && strcmp(top[2]->name, "Fay") == 0);
    CHECK(board_top(&b, 2, 77, 0, top, 3) == 0);
    board_close(&b);
}

static void test_lobby(void)
{
    Lobby l;
    u8 key[2][SHA256_BYTES] = { { 1 }, { 2 } };
    size_t budget = 1024u * 1024u;
    lobby_init(&l, "ABCDEF", 5, 0, 2, true);
    CHECK(lobby_join(&l, 10, "Ann", key[0]) == 0 && lobby_join(&l, 11, "Bob", key[1]) == 1);
    CHECK(lobby_join(&l, 12, "Cid", key[1]) == -1);
    CHECK(!lobby_can_start(&l));
    l.seats[1].ready = true;
    CHECK(lobby_can_start(&l));
    l.running = true;

    /* turning and taps survive a burst of late inputs; debug commands do not pass */
    i32 sent_yaw = 0, got_yaw = 0;
    u32 taps = 0;
    for (u32 i = 0; i < 6; ++i) {
        SimInput in = { .yaw_delta = 100, .buttons = i == 2 ? BUTTON_DASH : 0, .command = i == 4 ? CMD_DEBUG : i == 5 ? CMD_EQUIP : 0, .command_arg = 3 };
        lobby_push_input(&l, 0, &in);
        sent_yaw += 100;
    }
    for (u32 i = 0; i < 100; ++i) CHECK(lobby_tick(&l, &budget));
    lobby_drop(&l, 1);
    CHECK(l.seat_count == 2 && lobby_connected(&l) == 1);
    CHECK(lobby_join(&l, 20, "Bob", key[1]) == 1);     /* back, and gets everything from tick 0 */
    NetWriter w;
    u32 tick = 0, equips = 0;
    while (lobby_next_ticks(&l, 1, &w)) {
        CHECK(net_end(&w));
        NetReader r = net_reader(w.data + 3, w.len - 3);
        CHECK(net_get_u32(&r) == tick);
        for (u32 n = net_get_u8(&r); n; --n, ++tick)
            for (u32 p = 0; p < 2; ++p) {
                SimInput in;
                net_decode_input(&r, &in);
                got_yaw += in.yaw_delta;
                taps += (in.buttons & BUTTON_DASH) != 0;
                equips += in.command == CMD_EQUIP && in.command_arg == 3;
                CHECK(in.command != CMD_DEBUG);
            }
        CHECK(net_reader_done(&r));
    }
    CHECK(tick == 100 && got_yaw == sent_yaw && taps >= 1 && equips == 1);

    CHECK(lobby_check_hash(&l, 60, 7) && lobby_check_hash(&l, 60, 7) && !lobby_check_hash(&l, 60, 8));
    CHECK(lobby_check_hash(&l, 6000, 1) && lobby_check_hash(&l, 61, 1));   /* not there yet, not a checkpoint */
    budget = 0;
    while (lobby_tick(&l, &budget)) CHECK(l.tick < 100000);                 /* the budget is a hard end */
    lobby_free(&l);
}

/* ---------------------------------------------------------- whole server */

static volatile sig_atomic_t g_stop;
static void on_term(int n) { (void)n; g_stop = 1; }

static pid_t start_server(void)
{
    fflush(NULL);
    pid_t pid = fork();
    if (pid != 0) return pid;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    signal(SIGTERM, on_term);
    ServerConfig config = server_default_config();
    config.port = g_port;
    config.bind_address = "127.0.0.1";
    config.data_dir = g_dir;
    config.runs_per_hour = 8;
    config.max_clients_per_address = 12;
    if (!freopen("/dev/null", "w", stdout)) _exit(1);
    _exit(server_run(&config, &g_stop));
}

static bool wait_for(NetClient *c, NetMsg type, NetEvent *e)
{
    for (u32 i = 0; i < 2000 && (net_connected(c) || i == 0); ++i)
        if (net_poll(c, e, 10) && e->type == type) return true;
    return false;
}

static NetClient *sign_in(const char *name, u8 key_byte)
{
    NetClient *c = NULL;
    for (u32 i = 0; i < 300 && !c; ++i) {
        c = net_connect("127.0.0.1", g_port, 1000);
        if (!c) nanosleep(&(struct timespec){ 0, 20000000 }, NULL);
    }
    if (!c) { CHECK(!"the server does not answer"); exit(1); }
    u8 key[NET_KEY_BYTES];
    memset(key, key_byte, sizeof key);
    net_send_hello(c, key, name, g_fingerprint);
    return c;
}

static NetClient *sign_in_ok(const char *name, u8 key_byte)
{
    NetClient *c = sign_in(name, key_byte);
    NetEvent e;
    CHECK(wait_for(c, NET_S_WELCOME, &e));
    return c;
}

static void send_simple(NetClient *c, NetMsg type)
{
    NetWriter w;
    net_begin(&w, type);
    net_send(c, &w);
}

typedef struct Run { u8 *data; u32 size, ticks; u64 seed, hash; } Run;

static Run make_random_run(u64 seed, u32 ticks)
{
    Run run = { malloc((size_t)ticks * NET_INPUT_MAX_BYTES), 0, ticks, seed, 0 };
    SimState *sim = malloc(sizeof *sim);
    Rng rng;
    rng_seed(&rng, seed, 9);
    sim_init(sim, seed);
    for (u32 i = 0; i < ticks; ++i) {
        SimInput in = random_input(&rng);
        run.size += net_encode_input(run.data + run.size, &in);
        sim_step(sim, &in);
    }
    run.hash = sim_hash(sim);
    free(sim);
    return run;
}

/* Returns the final status; 0 if the server answered with an error. */
static u32 submit(NetClient *c, const Run *run, u32 *rank)
{
    NetWriter w;
    NetEvent e;
    net_begin(&w, NET_C_RUN_BEGIN);
    net_put_u64(&w, run->seed);
    net_put_u8(&w, 0);
    net_put_u32(&w, run->ticks);
    net_put_u64(&w, run->hash);
    net_put_u32(&w, run->size);
    net_send(c, &w);
    for (u32 i = 0; i < 6000 && net_connected(c); ++i) {
        if (!net_poll(c, &e, 10)) continue;
        if (e.type == NET_S_ERROR) return 0;
        if (e.type != NET_S_RUN_STATUS) continue;
        u32 status = net_get_u8(&e.body);
        *rank = net_get_u32(&e.body);
        if (status == NET_RUN_QUEUED) continue;
        if (status != NET_RUN_SEND) return status;
        for (u32 at = 0; at < run->size;) {
            u32 n = PG_MIN(run->size - at, 1500u);
            net_begin(&w, NET_C_RUN_DATA);
            net_put_bytes(&w, run->data + at, n);
            net_send(c, &w);
            at += n;
        }
    }
    return 0;
}

static void test_verify(const Run *run)
{
    char path[128];
    snprintf(path, sizeof path, "%s/verify_test", g_dir);
    FILE *f = fopen(path, "wb");
    fwrite(run->data, 1, run->size, f);
    fclose(f);
    VerifyJob job = { run->seed, 0, run->ticks, run->hash };
    int fd;
    pid_t pid = verify_start(&job, path, &fd);
    CHECK(pid > 0);
    VerifyReport r = verify_finish(pid, fd);
    CHECK(r.finished && r.valid_data && r.hash_ok && r.ticks == run->ticks);
    job.ticks++;                                         /* one input too few */
    CHECK(!verify_run(&job, path).valid_data);
    job.ticks -= 2;                                      /* bytes left over */
    CHECK(!verify_run(&job, path).valid_data);
    CHECK(!verify_run(&job, "/nonexistent").finished);
}

static void test_runs(const Run *run)
{
    u32 rank = 0;
    NetClient *ann = sign_in_ok("Ann", 1);
    CHECK(submit(ann, run, &rank) == NET_RUN_RANKED && rank == 1);
    CHECK(submit(ann, run, &rank) == NET_RUN_NOT_BEST);

    Run forged = *run;
    forged.hash ^= 1;
    NetClient *eve = sign_in_ok("Eve", 2);
    CHECK(submit(eve, &forged, &rank) == NET_RUN_DESYNC);
    CHECK(submit(eve, run, &rank) == NET_RUN_INVALID);   /* Ann's run */
    forged = *run;
    forged.data = malloc(run->size);
    memset(forged.data, 0xFF, run->size);
    CHECK(submit(eve, &forged, &rank) == NET_RUN_INVALID);
    free(forged.data);
    forged = *run;
    forged.ticks = UINT32_MAX;
    CHECK(submit(eve, &forged, &rank) == NET_RUN_INVALID);

    NetClient *thief = sign_in("ann", 3);                /* the name is taken */
    NetEvent e;
    CHECK(wait_for(thief, NET_S_ERROR, &e) && net_get_u8(&e.body) == NET_ERR_NAME);
    net_close(thief);

    NetWriter w;
    net_begin(&w, NET_C_BOARD);
    net_put_u64(&w, run->seed);
    net_put_u8(&w, 0);
    net_send(eve, &w);
    CHECK(wait_for(eve, NET_S_BOARD, &e));
    char name[NET_NAME_MAX + 1];
    CHECK(net_get_u64(&e.body) == run->seed && net_get_u8(&e.body) == 0 && net_get_u8(&e.body) == 1);
    net_get_str(&e.body, name, sizeof name);
    CHECK(strcmp(name, "Ann") == 0);

    u32 refused = 0;                                     /* 5 were counted so far */
    for (u32 i = 0; i < 5 && !refused; ++i) refused = submit(eve, run, &rank) == 0;
    CHECK(refused);
    net_close(ann);
    net_close(eve);
}

/* Reads ticks until `until`; every decoded byte goes into the hash. */
static bool read_ticks(NetClient *c, u32 *tick, u32 until, u64 *hash)
{
    NetEvent e;
    while (*tick < until) {
        if (!wait_for(c, NET_S_TICKS, &e)) return false;
        if (net_get_u32(&e.body) != *tick) return false;
        u32 count = net_get_u8(&e.body);
        for (u32 i = 0; i < count * 2u; ++i) {
            SimInput in;
            u8 bytes[NET_INPUT_MAX_BYTES];
            net_decode_input(&e.body, &in);
            if (*tick + i / 2u >= until) continue;
            for (u32 k = 0, n = net_encode_input(bytes, &in); k < n; ++k) *hash = (*hash ^ bytes[k]) * 1099511628211ull;
        }
        if (!net_reader_done(&e.body)) return false;
        *tick += count;
    }
    return true;
}

static void test_game(void)
{
    NetWriter w;
    NetEvent e;
    char code[NET_CODE_LEN];
    NetClient *host = sign_in_ok("Host", 20), *guest = sign_in_ok("Guest", 21);
    net_begin(&w, NET_C_LOBBY_CREATE);
    net_put_u8(&w, 1); net_put_u8(&w, 2); net_put_u64(&w, 4711); net_put_u8(&w, 0);
    net_send(host, &w);
    CHECK(wait_for(host, NET_S_LOBBY_STATE, &e));
    net_get_bytes(&e.body, code, sizeof code);

    send_simple(guest, NET_C_LOBBY_LIST);
    CHECK(wait_for(guest, NET_S_LOBBY_LIST, &e) && net_get_u8(&e.body) == 1);
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, code, sizeof code);
    net_send(guest, &w);
    CHECK(wait_for(guest, NET_S_LOBBY_STATE, &e));
    send_simple(host, NET_C_START);                      /* the guest is not ready */
    CHECK(wait_for(host, NET_S_ERROR, &e) && net_get_u8(&e.body) == NET_ERR_STATE);
    net_begin(&w, NET_C_READY);
    net_put_u8(&w, 1);
    net_send(guest, &w);
    CHECK(wait_for(guest, NET_S_LOBBY_STATE, &e));
    send_simple(guest, NET_C_START);                     /* only the host may */
    CHECK(wait_for(guest, NET_S_ERROR, &e));
    send_simple(host, NET_C_START);
    CHECK(wait_for(host, NET_S_GAME_START, &e) && net_get_u64(&e.body) == 4711);
    CHECK(wait_for(guest, NET_S_GAME_START, &e));

    Rng rng;
    rng_seed(&rng, 3, 3);
    for (u32 i = 0; i < 20; ++i) {
        SimInput in = random_input(&rng);
        u8 bytes[NET_INPUT_MAX_BYTES];
        net_begin(&w, NET_C_INPUT);
        net_put_bytes(&w, bytes, net_encode_input(bytes, &in));
        net_send(i % 2 ? host : guest, &w);
    }
    u32 host_tick = 0, guest_tick = 0;
    u64 host_hash = 1, guest_hash = 1;
    CHECK(read_ticks(host, &host_tick, 90, &host_hash));

    net_close(guest);                                    /* the line drops, the game goes on */
    guest = sign_in_ok("Guest", 21);
    NetClient *stranger = sign_in_ok("Stranger", 22);
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, code, sizeof code);
    net_send(stranger, &w);
    CHECK(wait_for(stranger, NET_S_ERROR, &e) && net_get_u8(&e.body) == NET_ERR_NO_LOBBY);
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, code, sizeof code);
    net_send(guest, &w);
    CHECK(wait_for(guest, NET_S_GAME_START, &e));
    CHECK(read_ticks(guest, &guest_tick, 90, &guest_hash));
    CHECK(guest_hash == host_hash);

    net_begin(&w, NET_C_HASH); net_put_u32(&w, 60); net_put_u64(&w, 1); net_send(host, &w);
    send_simple(host, NET_C_LOBBY_LIST);                 /* its answer proves the hash was read */
    CHECK(wait_for(host, NET_S_LOBBY_LIST, &e));
    net_begin(&w, NET_C_HASH); net_put_u32(&w, 60); net_put_u64(&w, 2); net_send(guest, &w);
    CHECK(wait_for(host, NET_S_DESYNC, &e) && net_get_u32(&e.body) == 60 && net_get_u8(&e.body) == 1);

    /* the same player from a second machine takes the seat over */
    NetClient *again = sign_in_ok("Guest", 21);
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, code, sizeof code);
    net_send(again, &w);
    CHECK(wait_for(again, NET_S_GAME_START, &e));
    for (u32 i = 0; i < 300 && net_connected(guest); ++i) net_poll(guest, &e, 10);
    CHECK(!net_connected(guest));
    net_close(host); net_close(guest); net_close(again); net_close(stranger);
}

static int raw_connect(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(g_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) { close(fd); return -1; }
    return fd;
}

/* ------------------------------------------------------------- browsers */

static bool read_all(int fd, void *out, u32 size)
{
    struct timeval wait = { .tv_sec = 3 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    return recv(fd, out, size, MSG_WAITALL) == (ssize_t)size;
}

/* Opens a WebSocket, through a proxy that says it speaks for `from`. */
static int browser_connect(const char *from)
{
    char ask[512], reply[129 + 1] = "";
    int n = snprintf(ask, sizeof ask, "GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\nX-Forwarded-For: %s\r\n\r\n", from);
    int fd = raw_connect();
    if (fd < 0) return -1;
    if (send(fd, ask, 7, MSG_NOSIGNAL) != 7) { close(fd); return -1; }   /* in two pieces */
    nanosleep(&(struct timespec){ 0, 20000000 }, NULL);
    if (send(fd, ask + 7, (size_t)n - 7u, MSG_NOSIGNAL) != n - 7 || !read_all(fd, reply, 129) ||
        strncmp(reply, "HTTP/1.1 101 ", 13) != 0 || strcmp(reply + 125, "\r\n\r\n") != 0) { close(fd); return -1; }
    return fd;
}

static void browser_send(int fd, NetWriter *w)
{
    u8 frame[NET_MAX_FRAME + 8];
    net_end(w);
    u32 n = browser_frame(frame, WS_OP_BINARY, w->data, w->len);
    CHECK(send(fd, frame, n, MSG_NOSIGNAL) == (ssize_t)n);
}

/* The next message must be this one; its payload goes to out. */
static u32 browser_expect(int fd, NetMsg type, u8 out[NET_MAX_FRAME])
{
    u8 head[4];
    if (!read_all(fd, head, 2) || head[0] != 0x82) return 0;
    u32 size = head[1];
    if (size == 126) { if (!read_all(fd, head + 2, 2)) return 0; size = (u32)head[2] << 8 | head[3]; }
    if (size > NET_MAX_FRAME || !read_all(fd, out, size) || net_frame_size(out, size) != (i32)size) return 0;
    return out[2] == type ? size : 0;
}

static int browser_sign_in(const char *from, const char *name, u8 key_byte)
{
    u8 key[NET_KEY_BYTES] = { key_byte }, answer[NET_MAX_FRAME];
    int fd = browser_connect(from);
    CHECK(fd >= 0);
    NetWriter w;
    net_begin(&w, NET_C_HELLO);
    net_put_u32(&w, NET_MAGIC);
    net_put_u16(&w, (u16)NET_PROTOCOL_VERSION);
    net_put_u32(&w, SIM_VERSION);
    net_put_u64(&w, g_fingerprint);
    net_put_bytes(&w, key, sizeof key);
    net_put_str(&w, name);
    browser_send(fd, &w);
    CHECK(browser_expect(fd, NET_S_WELCOME, answer));
    return fd;
}

static void test_browsers(void)
{
    u8 got[NET_MAX_FRAME];
    NetWriter w;
    NetEvent e;

    /* a browser and the desktop game meet in one lobby */
    int web = browser_sign_in("203.0.113.1", "Web", 60);
    net_begin(&w, NET_C_LOBBY_CREATE);
    net_put_u8(&w, 0); net_put_u8(&w, 2); net_put_u64(&w, 9); net_put_u8(&w, 0);
    browser_send(web, &w);
    CHECK(browser_expect(web, NET_S_LOBBY_STATE, got));
    NetClient *desk = sign_in_ok("Desk", 61);
    net_begin(&w, NET_C_LOBBY_JOIN);
    net_put_bytes(&w, got + NET_FRAME_HEADER, NET_CODE_LEN);
    net_send(desk, &w);
    CHECK(wait_for(desk, NET_S_LOBBY_STATE, &e));
    CHECK(browser_expect(web, NET_S_LOBBY_STATE, got));
    net_begin(&w, NET_C_READY);
    net_put_u8(&w, 1);
    net_send(desk, &w);
    CHECK(browser_expect(web, NET_S_LOBBY_STATE, got));
    net_begin(&w, NET_C_START);
    browser_send(web, &w);
    CHECK(wait_for(desk, NET_S_GAME_START, &e));
    CHECK(browser_expect(web, NET_S_GAME_START, got));
    for (u32 i = 0; i < 30; ++i) CHECK(browser_expect(web, NET_S_TICKS, got));
    net_close(desk);

    u8 ping[16], pong[5];                       /* pings are answered between the ticks */
    CHECK(send(web, ping, browser_frame(ping, WS_OP_PING, (const u8 *)"hey", 3), MSG_NOSIGNAL) > 0);
    bool answered = false;
    for (u32 i = 0; i < 200 && !answered; ++i) {
        u8 head[2];
        if (!read_all(web, head, 2)) break;
        answered = head[0] == 0x8A && head[1] == 3 && read_all(web, pong, 3) && memcmp(pong, "hey", 3) == 0;
        if (!answered && !(head[0] == 0x82 && head[1] < 126 && read_all(web, got, head[1]))) break;
    }
    CHECK(answered);
    close(web);

    /* behind one proxy the limit of 12 counts for each browser's own address */
    int many[14];
    for (u32 i = 0; i < 14; ++i) many[i] = browser_connect(i < 7 ? "203.0.113.2" : "2001:db8::7");
    CHECK(many[13] >= 0);
    for (u32 i = 0; i < 14; ++i) close(many[i]);
    nanosleep(&(struct timespec){ 0, 200000000 }, NULL);
    for (u32 i = 0; i < 13; ++i) many[i] = browser_connect("203.0.113.3");
    CHECK(many[11] >= 0 && many[12] < 0);
    for (u32 i = 0; i < 13; ++i) if (many[i] >= 0) close(many[i]);
    nanosleep(&(struct timespec){ 0, 200000000 }, NULL);

    static const char PAGE[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";   /* someone opens the address itself */
    int fd = raw_connect();
    CHECK(send(fd, PAGE, sizeof PAGE - 1u, MSG_NOSIGNAL) > 0 && read_all(fd, got, 12) && memcmp(got, "HTTP/1.1 426", 12) == 0);
    close(fd);

    Rng rng;                                    /* noise inside a proper WebSocket */
    rng_seed(&rng, 12, 12);
    for (u32 round = 0; round < 60; ++round) {
        u8 noise[600];
        for (u32 i = 0; i < sizeof noise; ++i) noise[i] = (u8)rng_range(&rng, 0, 255);
        fd = browser_connect("203.0.113.4");
        CHECK(fd >= 0);
        if (send(fd, noise, sizeof noise, MSG_NOSIGNAL) < 0) { /* already refused */ }
        close(fd);
    }
}

static void test_abuse(void)
{
    NetEvent e;
    NetWriter w;
    u8 key[NET_KEY_BYTES] = { 50 };
    NetClient *c = net_connect("127.0.0.1", g_port, 1000);
    net_send_hello(c, key, "Other", g_fingerprint + 1);  /* other rules */
    CHECK(wait_for(c, NET_S_ERROR, &e) && net_get_u8(&e.body) == NET_ERR_VERSION);
    net_close(c);

    Rng rng;                                             /* noise, before and after signing in */
    rng_seed(&rng, 4, 4);
    for (u32 round = 0; round < 60; ++round) {
        u8 noise[600];
        for (u32 i = 0; i < sizeof noise; ++i) noise[i] = (u8)rng_range(&rng, 0, 255);
        int fd = raw_connect();
        if (fd >= 0) { if (send(fd, noise, sizeof noise, MSG_NOSIGNAL) < 0) { /* already refused */ } close(fd); }

        c = sign_in_ok("Noise", 51);                     /* well-formed frames, senseless content */
        for (u32 k = 0; k < 30 && net_connected(c); ++k) {
            net_begin(&w, (NetMsg)rng_range(&rng, 1, 14));
            net_put_bytes(&w, noise + k, (u32)rng_range(&rng, 0, 40));
            net_send(c, &w);
        }
        net_close(c);
    }

    c = sign_in_ok("Flood", 52);
    for (u32 i = 0; i < 20000 && net_connected(c); ++i) {
        net_begin(&w, NET_C_PING);
        net_put_u32(&w, i);
        net_send(c, &w);
        net_poll(c, &e, 0);
    }
    for (u32 i = 0; i < 300 && net_connected(c); ++i) net_poll(c, &e, 10);
    CHECK(!net_connected(c));
    net_close(c);

    nanosleep(&(struct timespec){ 0, 200000000 }, NULL);
    NetClient *many[13];                                 /* one address may hold 12 */
    for (u32 i = 0; i < 13; ++i) many[i] = net_connect("127.0.0.1", g_port, 1000);
    for (u32 i = 0; i < 300 && many[12] && net_connected(many[12]); ++i) net_poll(many[12], &e, 10);
    CHECK(!many[12] || !net_connected(many[12]));
    CHECK(many[0] && !net_poll(many[0], &e, 0) && net_connected(many[0]));
    for (u32 i = 0; i < 13; ++i) net_close(many[i]);
    nanosleep(&(struct timespec){ 0, 200000000 }, NULL);

    c = sign_in_ok("Still here", 53);                    /* and after all that it works */
    net_close(c);
}

int main(void)
{
    if (!mkdtemp(g_dir)) return 1;
    g_port = (u16)(20000 + getpid() % 20000);
    g_fingerprint = sim_fingerprint();
    CHECK(g_fingerprint != 0 && g_fingerprint == sim_fingerprint());

    test_sha256();
    test_input_codec();
    test_names();
    test_websocket();
    test_board();
    test_lobby();
    test_shared_key();
    Run run = make_random_run(1234, 900);
    test_verify(&run);

    pid_t server = start_server();
    test_runs(&run);
    test_game();
    test_browsers();
    test_abuse();
    int status = 0;
    CHECK(waitpid(server, &status, WNOHANG) == 0);       /* survived all of it */
    kill(server, SIGTERM);
    CHECK(waitpid(server, &status, 0) == server && WIFEXITED(status) && WEXITSTATUS(status) == 0);

    server = start_server();                             /* the board and the names outlive a restart */
    NetClient *thief = sign_in("Ann", 99);
    NetEvent e;
    CHECK(wait_for(thief, NET_S_ERROR, &e) && net_get_u8(&e.body) == NET_ERR_NAME);
    net_close(thief);
    kill(server, SIGTERM);
    waitpid(server, &status, 0);
    free(run.data);

    if (g_failures) { fprintf(stderr, "%d check(s) failed, data in %s\n", g_failures, g_dir); return 1; }
    char command[128];
    snprintf(command, sizeof command, "rm -rf %s", g_dir);
    if (system(command) != 0) return 1;
    printf("all server tests passed\n");
    return 0;
}
