/* server.c - one thread, one poll loop.
 *
 * Every wake: accept, read and handle messages, collect finished
 * verifications, run the 60 Hz ticks that are due, write. Nothing in here
 * blocks; the only long work, re-simulating runs, happens in child processes
 * (verify.c).
 *
 * Everything a client sends is untrusted. A malformed message closes the
 * connection, and every buffer, table and file has a limit.
 */
#define _GNU_SOURCE
#include "server.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "board.h"
#include "lobby.h"
#include "net/net_protocol.h"
#include "net/sim_fingerprint.h"
#include "sha256.h"
#include "sim/sim.h"
#include "verify.h"
#include "websocket.h"

#define TICK_NS            (1000000000ll / SIM_TICK_RATE)
#define MAX_LATE_TICKS     15           /* after a longer stall the games just pause */
#define HELLO_TIMEOUT_MS   10000
#define IDLE_TIMEOUT_MS    60000
#define EMPTY_GAME_TICKS   (120u * SIM_TICK_RATE)   /* time to come back into a deserted game */
#define RECV_CAPACITY      (2u * NET_MAX_FRAME)
#define SEND_CAPACITY      (64u * 1024u)
#define SEND_TICKS_BELOW   (16u * 1024u)   /* history waits while more than this is queued */
#define MESSAGES_PER_SECOND 200u
#define MESSAGE_BURST      600u
#define MIN_RUN_TICKS      (10u * SIM_TICK_RATE)
#define MAX_RUN_BYTES      (32u * 1024u * 1024u)
#define MAX_JOBS           16u          /* uploading, waiting and running */
#define MAX_JOBS_PER_ADDRESS 4u
#define UPLOAD_TIMEOUT_MS  300000
#define MAX_BOARD_RUNS     50000u
#define ADDRESS_SLOTS      1024u
#define NO_LOBBY           UINT32_MAX
#define NO_JOB             UINT32_MAX

typedef struct Address { u8 bytes[16]; } Address;

/* The game speaks plain TCP, a browser the same messages inside a WebSocket,
 * on the same port. The first bytes tell them apart. */
typedef enum Link { LINK_UNKNOWN = 0, LINK_TCP, LINK_HTTP, LINK_WEB } Link;

typedef struct Client {
    int  fd;                 /* -1: free slot */
    Link link;
    WsReader web;            /* LINK_WEB only */
    u32  serial;             /* tells a reused slot apart */
    bool greeted;
    bool closing;            /* send what is queued, then close */
    Address address;
    bool local;              /* from this machine: maybe a web server speaking for someone */
    char name[NET_NAME_MAX + 1];
    u8   key_hash[SHA256_BYTES];
    i64  connected_ms, heard_ms;
    u32  allowance;          /* messages it may send now, in 1/1000 */
    i64  allowance_ms;
    u32  lobby, seat;
    u32  job;                /* its upload, NO_JOB otherwise */
    u32  recv_len, send_len;
    u8   recv[RECV_CAPACITY];
    u8   send[SEND_CAPACITY];
} Client;

typedef enum JobState { JOB_FREE = 0, JOB_UPLOADING, JOB_WAITING, JOB_RUNNING } JobState;

typedef struct Job {
    JobState state;
    u32  client, client_serial;
    Address address;
    i64  started_ms;
    u32  order;              /* first come, first served */
    VerifyJob run;
    u32  bytes_left;
    int  file;
    Sha256 hash;
    u8   run_hash[SHA256_BYTES];
    char name[NET_NAME_MAX + 1];
    u8   key_hash[SHA256_BYTES];
    pid_t pid;
    int  result_fd;
} Job;

typedef struct AddressUse { Address address; i64 hour; u32 runs; } AddressUse;

typedef struct Server {
    ServerConfig config;
    int  listener;
    u64  fingerprint;
    u8   daily_secret[32];
    Board board;
    Client *clients;
    Lobby  *lobbies;
    Job  jobs[MAX_JOBS];
    AddressUse uses[ADDRESS_SLOTS];
    u32  next_serial, next_order;
    size_t history_budget;
    u64  runs_bytes;         /* on disk */
    i64  now_ms;
} Server;

/* --------------------------------------------------------------- helpers */

static i64 clock_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (i64)t.tv_sec * 1000000000ll + t.tv_nsec;
}

/* stdout, one line per event; systemd and Docker add the time. */
__attribute__((format(printf, 1, 2)))
static void log_line(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
}

static void random_bytes(void *out, size_t n)
{
    if (getrandom(out, n, 0) != (ssize_t)n) abort();   /* cannot happen for so few bytes */
}

static void spool_path(const Job *job, const Server *s, char *out, size_t size)
{
    snprintf(out, size, "%s/spool/%u.run", s->config.data_dir, (unsigned)(job - s->jobs));
}

static void run_path(const u8 run_hash[SHA256_BYTES], const Server *s, char *out, size_t size)
{
    int n = snprintf(out, size, "%s/runs/", s->config.data_dir);
    for (u32 i = 0; i < SHA256_BYTES; ++i) n += snprintf(out + n, size - (size_t)n, "%02x", run_hash[i]);
}

static u64 file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (u64)st.st_size : 0;
}

/* --------------------------------------------------------------- sending */

/* Queues bytes; a client that lets the queue fill up is dropped. */
static void queue_bytes(Client *c, const void *data, u32 size)
{
    if (size > SEND_CAPACITY - c->send_len) { c->closing = true; return; }
    memcpy(c->send + c->send_len, data, size);
    c->send_len += size;
}

static void queue_web_frame(Client *c, u32 opcode, const void *data, u32 size)
{
    u8 header[WS_MAX_HEADER];
    u32 n = ws_header(header, opcode, size);
    if (n + size > SEND_CAPACITY - c->send_len) { c->closing = true; return; }
    queue_bytes(c, header, n);
    queue_bytes(c, data, size);
}

static void send_message(Client *c, NetWriter *w)
{
    if (c->fd < 0 || c->closing) return;
    if (!net_end(w)) { c->closing = true; return; }
    if (c->link == LINK_WEB) queue_web_frame(c, WS_OP_BINARY, w->data, w->len);
    else queue_bytes(c, w->data, w->len);
}

static void send_error(Client *c, NetError error, const char *text)
{
    NetWriter w;
    net_begin(&w, NET_S_ERROR);
    net_put_u8(&w, (u8)error);
    net_put_str(&w, text);
    send_message(c, &w);
}

/* For clients that break the rules: say why and hang up. */
static void reject(Client *c, NetError error, const char *text)
{
    send_error(c, error, text);
    c->closing = true;
}

static void send_run_status(Client *c, NetRunStatus status, u32 rank, const VerifyReport *report)
{
    NetWriter w;
    net_begin(&w, NET_S_RUN_STATUS);
    net_put_u8(&w, (u8)status);
    net_put_u32(&w, rank);
    net_put_u8(&w, report ? report->won : 0);
    net_put_u32(&w, report ? report->ticks : 0);
    send_message(c, &w);
}

/* --------------------------------------------------------------- lobbies */

static void send_lobby_state(Server *s, const Lobby *l)
{
    for (u32 i = 0; i < l->seat_count; ++i) {
        if (l->seats[i].client == LOBBY_NO_CLIENT) continue;
        NetWriter w;
        net_begin(&w, NET_S_LOBBY_STATE);
        net_put_bytes(&w, l->code, NET_CODE_LEN);
        net_put_u8(&w, l->running);
        net_put_u64(&w, l->seed);
        net_put_u8(&w, l->stage);
        net_put_u8(&w, (u8)l->max_players);
        net_put_u8(&w, (u8)i);
        net_put_u8(&w, (u8)l->seat_count);
        for (u32 k = 0; k < l->seat_count; ++k) {
            net_put_str(&w, l->seats[k].name);
            net_put_u8(&w, l->seats[k].ready);
            net_put_u8(&w, l->seats[k].client != LOBBY_NO_CLIENT);
        }
        send_message(&s->clients[l->seats[i].client], &w);
    }
}

static void send_game_start(Server *s, const Lobby *l, u32 seat)
{
    NetWriter w;
    net_begin(&w, NET_S_GAME_START);
    net_put_u64(&w, l->seed);
    net_put_u8(&w, l->stage);
    net_put_u8(&w, (u8)l->seat_count);
    net_put_u8(&w, (u8)seat);
    net_put_u32(&w, l->tick);
    send_message(&s->clients[l->seats[seat].client], &w);
}

static void close_lobby(Server *s, Lobby *l)
{
    log_line("lobby %s closed after %u ticks", l->code, l->tick);
    s->history_budget += l->history_capacity;
    lobby_free(l);
}

static void leave_lobby(Server *s, Client *c)
{
    if (c->lobby == NO_LOBBY) return;
    Lobby *l = &s->lobbies[c->lobby];
    lobby_drop(l, c->seat);
    c->lobby = NO_LOBBY;
    if (l->running) {              /* seats keep their numbers */
        send_lobby_state(s, l);
        return;                    /* tick_lobbies closes it once it is deserted */
    }
    if (l->seat_count == 0) { close_lobby(s, l); return; }
    for (u32 i = 0; i < l->seat_count; ++i) s->clients[l->seats[i].client].seat = i;
    send_lobby_state(s, l);
}

static void end_game(Server *s, Lobby *l, NetGameEnd why)
{
    for (u32 i = 0; i < l->seat_count; ++i) {
        if (l->seats[i].client == LOBBY_NO_CLIENT) continue;
        Client *c = &s->clients[l->seats[i].client];
        NetWriter w;
        net_begin(&w, NET_S_GAME_END);
        net_put_u8(&w, (u8)why);
        send_message(c, &w);
        c->lobby = NO_LOBBY;
    }
    close_lobby(s, l);
}

static Lobby *find_lobby(Server *s, const char *code)
{
    for (u32 i = 0; i < s->config.max_lobbies; ++i)
        if (s->lobbies[i].used && memcmp(s->lobbies[i].code, code, NET_CODE_LEN) == 0) return &s->lobbies[i];
    return NULL;
}

/* No 0/O or 1/I: people read these out to each other. */
static void make_code(Server *s, char code[NET_CODE_LEN + 1])
{
    static const char LETTERS[33] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    do {
        u8 r[NET_CODE_LEN];
        random_bytes(r, sizeof r);
        for (u32 i = 0; i < NET_CODE_LEN; ++i) code[i] = LETTERS[r[i] % 32u];
        code[NET_CODE_LEN] = 0;
    } while (find_lobby(s, code));
}

static void enter_lobby(Server *s, Client *c, Lobby *l, u32 seat)
{
    c->lobby = (u32)(l - s->lobbies);
    c->seat = seat;
    send_lobby_state(s, l);
}

static void on_lobby_create(Server *s, Client *c, NetReader *r)
{
    bool open = net_get_u8(r) != 0;
    u32 max_players = net_get_u8(r);
    u64 seed = net_get_u64(r);
    u8 stage = net_get_u8(r);
    if (!net_reader_done(r) || max_players < 1 || max_players > NET_MAX_PLAYERS || stage >= CAMPAIGN_STAGE_COUNT) {
        reject(c, NET_ERR_PROTOCOL, "bad lobby settings");
        return;
    }
    if (c->lobby != NO_LOBBY) { send_error(c, NET_ERR_STATE, "already in a lobby"); return; }
    Lobby *l = NULL;
    for (u32 i = 0; i < s->config.max_lobbies && !l; ++i)
        if (!s->lobbies[i].used) l = &s->lobbies[i];
    if (!l) { send_error(c, NET_ERR_FULL, "no lobby free, try again later"); return; }

    char code[NET_CODE_LEN + 1];
    make_code(s, code);
    if (seed == 0) random_bytes(&seed, sizeof seed);
    lobby_init(l, code, seed, stage, max_players, open);
    log_line("lobby %s opened by %s", code, c->name);
    enter_lobby(s, c, l, (u32)lobby_join(l, (u32)(c - s->clients), c->name, c->key_hash));
}

/* A player who comes back may still seem connected, because the old
 * connection has not timed out yet. The new one wins. Several windows on one
 * PC share a key, so only a seat that nobody else is using may be taken: the
 * one with the same name, and of two such the one that fell silent. */
static void release_seat(Server *s, Lobby *l, const Client *back)
{
    i32 best = -1;
    bool best_named = false, any_free = false;
    for (u32 i = 0; i < l->seat_count; ++i) {
        const Seat *seat = &l->seats[i];
        if (!lobby_owns_seat(l, i, back->key_hash)) continue;
        bool named = strcmp(seat->name, back->name) == 0;
        if (seat->client == LOBBY_NO_CLIENT) {
            if (named) return;
            any_free = true;
            continue;
        }
        bool quieter = best >= 0 && s->clients[seat->client].heard_ms < s->clients[l->seats[best].client].heard_ms;
        if (best < 0 || (named && !best_named) || (named == best_named && quieter)) {
            best = (i32)i;
            best_named = named;
        }
    }
    if (best < 0 || (any_free && !best_named)) return;
    Client *old = &s->clients[l->seats[best].client];
    lobby_drop(l, (u32)best);
    old->lobby = NO_LOBBY;
    old->closing = true;
}

static void on_lobby_join(Server *s, Client *c, NetReader *r)
{
    char code[NET_CODE_LEN];
    net_get_bytes(r, code, sizeof code);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
    if (c->lobby != NO_LOBBY) { send_error(c, NET_ERR_STATE, "already in a lobby"); return; }
    Lobby *l = find_lobby(s, code);
    if (l && l->running) release_seat(s, l, c);
    i32 seat = l ? lobby_join(l, (u32)(c - s->clients), c->name, c->key_hash) : -1;
    if (seat < 0) {
        send_error(c, NET_ERR_NO_LOBBY, !l ? "no lobby has this code" : l->running ? "this run has already started" : "this lobby is full");
        return;
    }
    enter_lobby(s, c, l, (u32)seat);
    if (l->running) {
        log_line("lobby %s: %s is back", l->code, c->name);
        send_game_start(s, l, (u32)seat);
    }
}

static void on_lobby_list(Server *s, Client *c)
{
    NetWriter w;
    net_begin(&w, NET_S_LOBBY_LIST);
    u32 count_at = w.len;
    u8 count = 0;
    net_put_u8(&w, 0);
    for (u32 i = 0; i < s->config.max_lobbies && count < NET_LIST_ROWS; ++i) {
        const Lobby *l = &s->lobbies[i];
        if (!l->used || !l->open || l->running || l->seat_count >= l->max_players) continue;
        net_put_bytes(&w, l->code, NET_CODE_LEN);
        net_put_u8(&w, (u8)l->seat_count);
        net_put_u8(&w, (u8)l->max_players);
        net_put_u8(&w, l->stage);
        net_put_str(&w, l->seats[0].name);
        ++count;
    }
    w.data[count_at] = count;
    send_message(c, &w);
}

static void on_start(Server *s, Client *c)
{
    Lobby *l = c->lobby != NO_LOBBY ? &s->lobbies[c->lobby] : NULL;
    if (!l || c->seat != 0 || !lobby_can_start(l)) {
        send_error(c, NET_ERR_STATE, "only the host starts, once everyone is ready");
        return;
    }
    l->running = true;
    log_line("lobby %s: game with %u players, seed %" PRIu64, l->code, l->seat_count, l->seed);
    for (u32 i = 0; i < l->seat_count; ++i) send_game_start(s, l, i);
}

static void on_input(Server *s, Client *c, NetReader *r)
{
    SimInput in;
    net_decode_input(r, &in);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad input"); return; }
    /* inputs still on their way when a game ends are fine */
    if (c->lobby != NO_LOBBY && s->lobbies[c->lobby].running) lobby_push_input(&s->lobbies[c->lobby], c->seat, &in);
}

static void on_hash(Server *s, Client *c, NetReader *r)
{
    u32 tick = net_get_u32(r);
    u64 hash = net_get_u64(r);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
    if (c->lobby == NO_LOBBY || !s->lobbies[c->lobby].running) return;
    Lobby *l = &s->lobbies[c->lobby];
    if (lobby_check_hash(l, tick, hash)) return;
    log_line("lobby %s: desync at tick %u, seat %u", l->code, tick, c->seat);
    for (u32 i = 0; i < l->seat_count; ++i) {
        if (l->seats[i].client == LOBBY_NO_CLIENT) continue;
        NetWriter w;
        net_begin(&w, NET_S_DESYNC);
        net_put_u32(&w, tick);
        net_put_u8(&w, (u8)c->seat);
        send_message(&s->clients[l->seats[i].client], &w);
    }
}

static void tick_lobbies(Server *s)
{
    for (u32 i = 0; i < s->config.max_lobbies; ++i) {
        Lobby *l = &s->lobbies[i];
        if (!l->used || !l->running) continue;
        if (l->tick >= s->config.max_game_minutes * 60u * SIM_TICK_RATE) end_game(s, l, NET_END_LIMIT);
        else if (!lobby_tick(l, &s->history_budget)) end_game(s, l, NET_END_SERVER);
        else if (l->empty_ticks > EMPTY_GAME_TICKS) close_lobby(s, l);
    }
}

static bool any_game_running(const Server *s)
{
    for (u32 i = 0; i < s->config.max_lobbies; ++i)
        if (s->lobbies[i].used && s->lobbies[i].running) return true;
    return false;
}

static void send_history(Server *s)
{
    for (u32 i = 0; i < s->config.max_clients; ++i) {
        Client *c = &s->clients[i];
        if (c->fd < 0 || c->closing || c->lobby == NO_LOBBY || !s->lobbies[c->lobby].running) continue;
        NetWriter w;
        while (c->send_len < SEND_TICKS_BELOW && lobby_next_ticks(&s->lobbies[c->lobby], c->seat, &w))
            send_message(c, &w);
    }
}

/* ------------------------------------------------------- submitting runs */

static bool same_address(const Address *a, const Address *b) { return memcmp(a, b, sizeof *a) == 0; }

/* Counts a submission. The oldest entry makes room when the table is full. */
static bool may_submit(Server *s, const Address *address)
{
    i64 hour = s->now_ms / 3600000;
    AddressUse *use = &s->uses[0];
    for (u32 i = 0; i < ADDRESS_SLOTS; ++i) {
        AddressUse *u = &s->uses[i];
        if (u->runs && same_address(&u->address, address)) { use = u; break; }
        if (u->hour < use->hour || u->runs == 0) use = u;
    }
    if (use->runs == 0 || !same_address(&use->address, address) || use->hour != hour)
        *use = (AddressUse){ *address, hour, 0 };
    if (use->runs >= s->config.runs_per_hour) return false;
    use->runs++;
    return true;
}

static void free_job(Server *s, Job *job)
{
    char path[512];
    spool_path(job, s, path, sizeof path);
    unlink(path);
    if (job->file >= 0) close(job->file);
    memset(job, 0, sizeof *job);
    job->file = -1;
}

static void on_run_begin(Server *s, Client *c, NetReader *r)
{
    VerifyJob run = { 0 };
    run.seed = net_get_u64(r);
    run.stage = net_get_u8(r);
    run.ticks = net_get_u32(r);
    run.final_hash = net_get_u64(r);
    u32 bytes = net_get_u32(r);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
    if (c->job != NO_JOB) { send_error(c, NET_ERR_STATE, "a run is already being sent"); return; }
    if (run.stage >= CAMPAIGN_STAGE_COUNT || run.ticks < MIN_RUN_TICKS ||
        run.ticks > s->config.max_run_minutes * 60u * SIM_TICK_RATE ||
        bytes < run.ticks || bytes > MAX_RUN_BYTES || bytes > (u64)run.ticks * NET_INPUT_MAX_BYTES) {
        send_run_status(c, NET_RUN_INVALID, 0, NULL);
        return;
    }
    Job *job = NULL;
    u32 same = 0;
    for (u32 i = 0; i < MAX_JOBS; ++i) {
        Job *j = &s->jobs[i];
        if (j->state == JOB_FREE) { if (!job) job = j; continue; }
        /* one at a time per player, so nobody fills the queue */
        if (memcmp(j->key_hash, c->key_hash, SHA256_BYTES) == 0) { send_error(c, NET_ERR_STATE, "your last run is still being checked"); return; }
        same += same_address(&j->address, &c->address);
    }
    if (!job || same >= MAX_JOBS_PER_ADDRESS) { send_error(c, NET_ERR_FULL, "many runs are being checked, try again in a few minutes"); return; }
    if (!may_submit(s, &c->address)) { send_error(c, NET_ERR_RATE, "too many runs this hour"); return; }

    char path[512];
    spool_path(job, s, path, sizeof path);
    int file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (file < 0) { send_run_status(c, NET_RUN_FAILED, 0, NULL); return; }

    job->state = JOB_UPLOADING;
    job->client = (u32)(c - s->clients);
    job->client_serial = c->serial;
    job->address = c->address;
    job->started_ms = s->now_ms;
    job->run = run;
    job->bytes_left = bytes;
    job->file = file;
    memcpy(job->name, c->name, sizeof job->name);
    memcpy(job->key_hash, c->key_hash, sizeof job->key_hash);
    sha256_init(&job->hash);
    sha256_add(&job->hash, &run.seed, sizeof run.seed);
    sha256_add(&job->hash, &run.stage, sizeof run.stage);
    c->job = (u32)(job - s->jobs);
    send_run_status(c, NET_RUN_SEND, 0, NULL);
}

static void on_run_data(Server *s, Client *c, NetReader *r)
{
    if (c->job == NO_JOB) return;   /* the rest of an upload that already failed */
    Job *job = &s->jobs[c->job];
    if (r->left == 0 || r->left > job->bytes_left) { reject(c, NET_ERR_PROTOCOL, "more data than announced"); return; }
    if (write(job->file, r->p, r->left) != (ssize_t)r->left) {
        log_line("cannot write to the spool: %s", strerror(errno));
        free_job(s, job);
        c->job = NO_JOB;
        send_run_status(c, NET_RUN_FAILED, 0, NULL);
        return;
    }
    sha256_add(&job->hash, r->p, r->left);
    job->bytes_left -= r->left;
    if (job->bytes_left > 0) return;

    close(job->file);
    job->file = -1;
    sha256_done(&job->hash, job->run_hash);
    job->state = JOB_WAITING;
    job->order = s->next_order++;
    c->job = NO_JOB;
    send_run_status(c, NET_RUN_QUEUED, 0, NULL);
}

/* The client that sent a job, if it is still here. */
static Client *job_client(Server *s, const Job *job)
{
    Client *c = &s->clients[job->client];
    return c->fd >= 0 && c->serial == job->client_serial ? c : NULL;
}

static void start_jobs(Server *s)
{
    for (;;) {
        u32 running = 0;
        Job *next = NULL;
        for (u32 i = 0; i < MAX_JOBS; ++i) {
            Job *j = &s->jobs[i];
            running += j->state == JOB_RUNNING;
            if (j->state == JOB_WAITING && (!next || (i32)(j->order - next->order) < 0)) next = j;
        }
        if (!next || running >= s->config.verify_jobs) return;
        char path[512];
        spool_path(next, s, path, sizeof path);
        next->pid = verify_start(&next->run, path, &next->result_fd);
        if (next->pid < 0) {
            Client *c = job_client(s, next);
            if (c) send_run_status(c, NET_RUN_FAILED, 0, NULL);
            free_job(s, next);
        } else {
            next->state = JOB_RUNNING;
        }
    }
}

/* Keeps the inputs of a ranked run, so it can be checked again or watched. */
static void keep_run(Server *s, const Job *job, bool replaced, const u8 old_run_hash[SHA256_BYTES])
{
    char spool[512], path[512];
    if (replaced) {
        run_path(old_run_hash, s, path, sizeof path);
        u64 size = file_size(path);
        if (unlink(path) == 0) s->runs_bytes -= PG_MIN(size, s->runs_bytes);
    }
    spool_path(job, s, spool, sizeof spool);
    run_path(job->run_hash, s, path, sizeof path);
    u64 size = file_size(spool);
    if (s->runs_bytes + size > (u64)s->config.runs_mb * 1024u * 1024u) {
        log_line("no space left for run files (--runs-mb), ranking without the file");
        return;
    }
    if (rename(spool, path) == 0) s->runs_bytes += size;
}

static void finish_job(Server *s, Job *job)
{
    VerifyReport report = verify_finish(job->pid, job->result_fd);
    NetRunStatus status = NET_RUN_RANKED;
    u32 rank = 0;

    if (!report.finished)        status = NET_RUN_FAILED;
    else if (!report.valid_data) status = NET_RUN_INVALID;
    else if (!report.hash_ok)    status = NET_RUN_DESYNC;
    else {
        BoardRun run = { .sim_version = SIM_VERSION, .seed = job->run.seed, .stage = job->run.stage,
                         .won = report.won, .world_stage = report.world_stage, .ticks = report.ticks,
                         .kills = report.kills, .time = (i64)time(NULL) };
        memcpy(run.name, job->name, sizeof run.name);
        memcpy(run.key_hash, job->key_hash, sizeof run.key_hash);
        memcpy(run.run_hash, job->run_hash, sizeof run.run_hash);
        bool replaced;
        u8 old_run_hash[SHA256_BYTES];
        switch (board_add(&s->board, &run, &replaced, old_run_hash)) {
        case BOARD_RANKED:   keep_run(s, job, replaced, old_run_hash); break;
        case BOARD_NOT_BEST: status = NET_RUN_NOT_BEST; break;
        case BOARD_TAKEN:    status = NET_RUN_INVALID; break;
        case BOARD_FULL:
        case BOARD_IO:       status = NET_RUN_FAILED; break;
        }
        rank = board_rank(&s->board, &run);
    }
    log_line("run by %s, seed %" PRIu64 ", %u ticks: status %d, rank %u", job->name, job->run.seed, job->run.ticks, (int)status, rank);
    Client *c = job_client(s, job);
    if (c) send_run_status(c, status, rank, &report);
    free_job(s, job);
}

static void on_board(Server *s, Client *c, NetReader *r)
{
    u64 seed = net_get_u64(r);
    u8 stage = net_get_u8(r);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
    const BoardRun *rows[NET_BOARD_ROWS];
    u32 count = board_top(&s->board, SIM_VERSION, seed, stage, rows, NET_BOARD_ROWS);
    NetWriter w;
    net_begin(&w, NET_S_BOARD);
    net_put_u64(&w, seed);
    net_put_u8(&w, stage);
    net_put_u8(&w, (u8)count);
    for (u32 i = 0; i < count; ++i) {
        net_put_str(&w, rows[i]->name);
        net_put_u8(&w, rows[i]->won);
        net_put_u32(&w, rows[i]->ticks);
        net_put_u8(&w, rows[i]->world_stage);
        net_put_u32(&w, rows[i]->kills);
    }
    send_message(c, &w);
}

/* --------------------------------------------------------------- clients */

/* The same seed for everyone all day (UTC), unknown before: it is a hash of
 * the day and a secret only this server has. */
static void daily_seed(const Server *s, u32 *day, u64 *seed)
{
    *day = (u32)(time(NULL) / 86400);
    u8 hash[SHA256_BYTES];
    Sha256 h;
    sha256_init(&h);
    sha256_add(&h, s->daily_secret, sizeof s->daily_secret);
    sha256_add(&h, day, sizeof *day);
    sha256_done(&h, hash);
    memcpy(seed, hash, sizeof *seed);
}

static void send_welcome(Server *s, Client *c)
{
    u32 day;
    u64 seed;
    daily_seed(s, &day, &seed);
    NetWriter w;
    net_begin(&w, NET_S_WELCOME);
    net_put_u32(&w, day);
    net_put_u64(&w, seed);
    send_message(c, &w);
}

static void on_hello(Server *s, Client *c, NetReader *r)
{
    u32 magic = net_get_u32(r);
    u16 protocol = net_get_u16(r);
    u32 sim_version = net_get_u32(r);
    u64 fingerprint = net_get_u64(r);
    u8 key[NET_KEY_BYTES];
    net_get_bytes(r, key, sizeof key);
    if (magic != NET_MAGIC) { reject(c, NET_ERR_PROTOCOL, "not a Polygame client"); return; }
    if (protocol != NET_PROTOCOL_VERSION) { reject(c, NET_ERR_VERSION, "other network protocol version"); return; }
    net_get_str(r, c->name, sizeof c->name);
    if (!net_reader_done(r)) { reject(c, NET_ERR_PROTOCOL, "bad hello"); return; }
    if (sim_version != SIM_VERSION) { reject(c, NET_ERR_VERSION, "other SIM_VERSION, update the game or the server"); return; }
    if (fingerprint != s->fingerprint) { reject(c, NET_ERR_VERSION, "same SIM_VERSION but other game rules, rebuild both from the same source"); return; }
    if (!net_name_valid(c->name)) { reject(c, NET_ERR_NAME, "names are 2 to 20 letters, digits, spaces, _ or -"); return; }
    sha256(key, sizeof key, c->key_hash);
    if (!board_name_allowed(&s->board, c->name, c->key_hash)) { reject(c, NET_ERR_NAME, "this name belongs to someone else"); return; }
    c->greeted = true;
    send_welcome(s, c);
}

static void handle_message(Server *s, Client *c, NetMsg type, NetReader r)
{
    if (!c->greeted) {
        if (type == NET_C_HELLO) on_hello(s, c, &r);
        else reject(c, NET_ERR_PROTOCOL, "say hello first");
        return;
    }
    switch (type) {
    case NET_C_PING: {
        NetWriter w;
        net_begin(&w, NET_S_PONG);
        net_put_u32(&w, net_get_u32(&r));
        if (!net_reader_done(&r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
        send_message(c, &w);
        break;
    }
    case NET_C_LOBBY_CREATE: on_lobby_create(s, c, &r); break;
    case NET_C_LOBBY_JOIN:   on_lobby_join(s, c, &r); break;
    case NET_C_LOBBY_LEAVE: {
        leave_lobby(s, c);
        NetWriter w;
        net_begin(&w, NET_S_LOBBY_LEFT);
        send_message(c, &w);
        break;
    }
    case NET_C_LOBBY_LIST:   on_lobby_list(s, c); break;
    case NET_C_READY: {
        bool ready = net_get_u8(&r) != 0;
        if (!net_reader_done(&r)) { reject(c, NET_ERR_PROTOCOL, "bad message"); return; }
        if (c->lobby == NO_LOBBY || s->lobbies[c->lobby].running) break;
        s->lobbies[c->lobby].seats[c->seat].ready = ready;
        send_lobby_state(s, &s->lobbies[c->lobby]);
        break;
    }
    case NET_C_START:        on_start(s, c); break;
    case NET_C_INPUT:        on_input(s, c, &r); break;
    case NET_C_HASH:         on_hash(s, c, &r); break;
    case NET_C_RUN_BEGIN:    on_run_begin(s, c, &r); break;
    case NET_C_RUN_DATA:     on_run_data(s, c, &r); break;
    case NET_C_BOARD:        on_board(s, c, &r); break;
    default:                 reject(c, NET_ERR_PROTOCOL, "unknown message"); break;
    }
}

/* A token bucket. Upload data is limited by its announced size instead. */
static bool within_rate(Server *s, Client *c, NetMsg type)
{
    if (type == NET_C_RUN_DATA) return true;
    i64 earned = (s->now_ms - c->allowance_ms) * MESSAGES_PER_SECOND + c->allowance;
    c->allowance = (u32)PG_MIN(earned, (i64)MESSAGE_BURST * 1000);
    c->allowance_ms = s->now_ms;
    if (c->allowance < 1000) return false;
    c->allowance -= 1000;
    return true;
}

static void close_client(Server *s, Client *c)
{
    leave_lobby(s, c);
    if (c->job != NO_JOB) free_job(s, &s->jobs[c->job]);
    if (c->greeted) log_line("%s left", c->name);
    close(c->fd);
    c->fd = -1;
}

static Address address_of(const struct sockaddr_storage *a)
{
    Address out = { { 0 } };
    if (a->ss_family == AF_INET6) {
        const u8 *b = ((const struct sockaddr_in6 *)a)->sin6_addr.s6_addr;
        bool v4 = IN6_IS_ADDR_V4MAPPED(&((const struct sockaddr_in6 *)a)->sin6_addr);
        memcpy(out.bytes, b, v4 ? 16 : 8);   /* one IPv6 customer owns a whole /64 */
    } else {
        memcpy(out.bytes, &((const struct sockaddr_in *)a)->sin_addr, 4);
    }
    return out;
}

/* A web server on this machine passes browsers on to us (HTTPS needs one).
 * It is believed about who they are; nobody else is. */
static bool from_this_machine(const struct sockaddr_storage *a)
{
    if (a->ss_family == AF_INET) return (ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr) >> 24) == 127;
    const struct in6_addr *v6 = &((const struct sockaddr_in6 *)a)->sin6_addr;
    return IN6_IS_ADDR_LOOPBACK(v6) || (IN6_IS_ADDR_V4MAPPED(v6) && v6->s6_addr[12] == 127);
}

static bool parse_address(const char *text, Address *out)
{
    struct sockaddr_storage a = { .ss_family = AF_INET6 };
    struct in6_addr *v6 = &((struct sockaddr_in6 *)&a)->sin6_addr;
    char mapped[WS_ADDRESS_MAX + 8];
    snprintf(mapped, sizeof mapped, "::ffff:%s", text);
    if (inet_pton(AF_INET6, text, v6) != 1 && inet_pton(AF_INET6, mapped, v6) != 1) return false;
    *out = address_of(&a);
    return true;
}

static u32 clients_from(const Server *s, const Address *address)
{
    u32 n = 0;
    for (u32 i = 0; i < s->config.max_clients; ++i)
        n += s->clients[i].fd >= 0 && same_address(&s->clients[i].address, address);
    return n;
}

/* The HTTP request a browser opens a WebSocket with. */
static void read_handshake(Server *s, Client *c)
{
    char reply[WS_REPLY_MAX], forwarded[WS_ADDRESS_MAX];
    u32 used = 0;
    WsHandshake answer = ws_handshake(c->recv, c->recv_len, &used, reply, forwarded);
    if (answer == WS_MORE) return;
    c->recv_len -= used;
    memmove(c->recv, c->recv + used, c->recv_len);

    Address address;
    if (c->local && parse_address(forwarded, &address)) {
        c->local = false;
        if (clients_from(s, &address) >= s->config.max_clients_per_address) { c->closing = true; return; }
        c->address = address;
    }
    queue_bytes(c, reply, (u32)strlen(reply));
    if (answer == WS_ACCEPT) c->link = LINK_WEB;
    else c->closing = true;
}

/* Unwraps the newest `fresh` bytes of the receive buffer in place. */
static void unwrap_web(Client *c, u32 fresh)
{
    u8 *at = c->recv + c->recv_len - fresh;
    c->recv_len -= fresh;
    while (fresh > 0 && !c->closing) {
        u32 size = fresh, used;
        WsEvent event = ws_read(&c->web, at, &size, &used);
        fresh -= used;
        memmove(at + size, at + used, fresh);
        at += size;
        c->recv_len += size;
        if (event == WS_PING) queue_web_frame(c, WS_OP_PONG, c->web.control, c->web.control_len);
        if (event == WS_CLOSE || event == WS_BROKEN) c->closing = true;
    }
}

static void read_messages(Server *s, Client *c)
{
    u32 at = 0;
    while (!c->closing) {
        i32 size = net_frame_size(c->recv + at, c->recv_len - at);
        if (size < 0) { reject(c, NET_ERR_PROTOCOL, "bad frame"); break; }
        if (size == 0) break;
        NetMsg type = (NetMsg)c->recv[at + 2];
        c->heard_ms = s->now_ms;
        if (!within_rate(s, c, type)) { reject(c, NET_ERR_RATE, "too many messages"); break; }
        handle_message(s, c, type, net_reader(c->recv + at + NET_FRAME_HEADER, (u32)size - NET_FRAME_HEADER));
        at += (u32)size;
    }
    c->recv_len -= at;
    memmove(c->recv, c->recv + at, c->recv_len);
}

static void read_client(Server *s, Client *c)
{
    ssize_t n = recv(c->fd, c->recv + c->recv_len, RECV_CAPACITY - c->recv_len, 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) { close_client(s, c); return; }
    c->recv_len += (u32)n;
    u32 fresh = (u32)n;

    if (c->link == LINK_UNKNOWN) {
        if (c->recv_len < 2) return;
        c->link = memcmp(c->recv, "GE", 2) == 0 ? LINK_HTTP : LINK_TCP;   /* "GET ": as a game message far too long */
    }
    if (c->link == LINK_HTTP) {
        read_handshake(s, c);
        if (c->link != LINK_WEB) return;
        fresh = c->recv_len;
    }
    if (c->link == LINK_WEB) unwrap_web(c, fresh);
    read_messages(s, c);
}

static void write_client(Server *s, Client *c)
{
    if (c->send_len > 0) {
        ssize_t n = send(c->fd, c->send, c->send_len, MSG_NOSIGNAL);
        if (n < 0 && errno != EAGAIN && errno != EINTR) { close_client(s, c); return; }
        if (n > 0) {
            c->send_len -= (u32)n;
            memmove(c->send, c->send + n, c->send_len);
        }
    }
    if (c->closing && c->send_len == 0) close_client(s, c);
}

static void check_timeouts(Server *s)
{
    for (u32 i = 0; i < s->config.max_clients; ++i) {
        Client *c = &s->clients[i];
        if (c->fd < 0) continue;
        bool silent = c->greeted ? s->now_ms - c->heard_ms > IDLE_TIMEOUT_MS
                                 : s->now_ms - c->connected_ms > HELLO_TIMEOUT_MS;
        bool stuck = c->job != NO_JOB && s->now_ms - s->jobs[c->job].started_ms > UPLOAD_TIMEOUT_MS;
        if (silent || stuck) close_client(s, c);
    }
}

static void accept_clients(Server *s)
{
    for (;;) {
        struct sockaddr_storage from;
        socklen_t size = sizeof from;
        int fd = accept4(s->listener, (struct sockaddr *)&from, &size, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return;
        Address address = address_of(&from);
        Client *slot = NULL;
        for (u32 i = 0; i < s->config.max_clients; ++i) {
            Client *c = &s->clients[i];
            if (c->fd < 0 && !slot) slot = c;
        }
        if (!slot || clients_from(s, &address) >= s->config.max_clients_per_address) { close(fd); continue; }
        int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        memset(slot, 0, offsetof(Client, recv));
        slot->fd = fd;
        slot->serial = ++s->next_serial;
        slot->address = address;
        slot->local = from_this_machine(&from);
        slot->connected_ms = slot->heard_ms = slot->allowance_ms = s->now_ms;
        slot->allowance = MESSAGE_BURST * 1000u;
        slot->lobby = NO_LOBBY;
        slot->job = NO_JOB;
    }
}

/* ----------------------------------------------------------------- setup */

static int open_listener(const char *address, u16 port)
{
    struct sockaddr_in6 v6 = { .sin6_family = AF_INET6, .sin6_port = htons(port), .sin6_addr = IN6ADDR_ANY_INIT };
    struct sockaddr_in  v4 = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY) };
    bool try_v6 = !address || inet_pton(AF_INET6, address, &v6.sin6_addr) == 1;
    bool try_v4 = !address || inet_pton(AF_INET, address, &v4.sin_addr) == 1;

    for (int pass = 0; pass < 2; ++pass) {   /* IPv6 also takes IPv4; without it, IPv4 alone */
        bool use_v6 = pass == 0;
        if (use_v6 ? !try_v6 : !try_v4) continue;
        int fd = socket(use_v6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0) continue;
        int on = 1, off = 0;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        if (use_v6) setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
        const struct sockaddr *a = use_v6 ? (const struct sockaddr *)&v6 : (const struct sockaddr *)&v4;
        if (bind(fd, a, use_v6 ? sizeof v6 : sizeof v4) == 0 && listen(fd, 64) == 0) return fd;
        int error = errno;
        close(fd);
        errno = error;
    }
    return -1;
}

static bool make_dir(const char *base, const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s%s", base, name);
    return mkdir(path, 0700) == 0 || errno == EEXIST;
}

/* Reads the secret behind the daily seeds, or makes it on the first start. */
static bool load_daily_secret(Server *s)
{
    char path[512];
    snprintf(path, sizeof path, "%s/daily_secret", s->config.data_dir);
    int f = open(path, O_RDONLY | O_CLOEXEC);
    if (f >= 0) {
        bool ok = read(f, s->daily_secret, sizeof s->daily_secret) == (ssize_t)sizeof s->daily_secret;
        close(f);
        return ok;
    }
    f = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (f < 0) return false;
    random_bytes(s->daily_secret, sizeof s->daily_secret);
    bool ok = write(f, s->daily_secret, sizeof s->daily_secret) == (ssize_t)sizeof s->daily_secret && fsync(f) == 0;
    close(f);
    return ok;
}

static u64 directory_bytes(const char *base, const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s%s", base, name);
    DIR *d = opendir(path);
    if (!d) return 0;
    u64 total = 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        struct stat st;
        if (fstatat(dirfd(d), e->d_name, &st, 0) == 0 && S_ISREG(st.st_mode)) total += (u64)st.st_size;
    }
    closedir(d);
    return total;
}

static bool open_data(Server *s)
{
    const char *dir = s->config.data_dir;
    char path[512];
    if (!make_dir(dir, "") || !make_dir(dir, "/spool") || !make_dir(dir, "/runs")) return false;
    snprintf(path, sizeof path, "%s/board.tsv", dir);
    if (!board_open(&s->board, path, MAX_BOARD_RUNS)) return false;
    s->runs_bytes = directory_bytes(dir, "/runs");
    return load_daily_secret(s);
}

ServerConfig server_default_config(void)
{
    return (ServerConfig){
        .port = NET_DEFAULT_PORT, .data_dir = "server_data",
        .max_clients = 128, .max_clients_per_address = 16, .max_lobbies = 32,
        .max_game_minutes = 240, .max_run_minutes = 120, .runs_per_hour = 20,
        .verify_jobs = 1, .history_mb = 256, .runs_mb = 2048,
    };
}

/* ------------------------------------------------------------- main loop */

static void serve(Server *s, struct pollfd *polls, volatile sig_atomic_t *stop)
{
    i64 next_tick = clock_ns();
    i64 next_timeout_check = 0;

    while (!*stop) {
        /* slot 0: listener, then the clients, then the running jobs */
        const u32 first_job = 1u + s->config.max_clients;
        polls[0] = (struct pollfd){ .fd = s->listener, .events = POLLIN };
        for (u32 i = 0; i < s->config.max_clients; ++i) {
            const Client *c = &s->clients[i];
            short events = (short)((c->closing ? 0 : POLLIN) | (c->send_len ? POLLOUT : 0));
            polls[1u + i] = (struct pollfd){ .fd = c->fd, .events = events };
        }
        for (u32 i = 0; i < MAX_JOBS; ++i)
            polls[first_job + i] = (struct pollfd){ .fd = s->jobs[i].state == JOB_RUNNING ? s->jobs[i].result_fd : -1, .events = POLLIN };

        bool playing = any_game_running(s);
        i64 wait = playing ? PG_MAX(next_tick - clock_ns(), 0) : 1000000000ll;
        struct timespec timeout = { .tv_sec = wait / 1000000000ll, .tv_nsec = wait % 1000000000ll };
        if (ppoll(polls, first_job + MAX_JOBS, &timeout, NULL) < 0) {
            if (errno == EINTR) continue;
            log_line("poll: %s", strerror(errno));
            return;
        }
        s->now_ms = clock_ns() / 1000000;

        for (u32 i = 0; i < s->config.max_clients; ++i) {
            if (s->clients[i].fd < 0 || !polls[1u + i].revents) continue;
            if (polls[1u + i].revents & (POLLERR | POLLNVAL)) close_client(s, &s->clients[i]);
            else if (polls[1u + i].revents & (POLLIN | POLLHUP)) read_client(s, &s->clients[i]);
        }
        for (u32 i = 0; i < MAX_JOBS; ++i)
            if (polls[first_job + i].revents) finish_job(s, &s->jobs[i]);
        start_jobs(s);
        if (polls[0].revents) accept_clients(s);

        i64 now = clock_ns();
        if (!playing || now - next_tick > MAX_LATE_TICKS * TICK_NS) next_tick = PG_MAX(next_tick, now);
        while (next_tick <= now) {
            tick_lobbies(s);
            next_tick += TICK_NS;
        }
        send_history(s);

        if (s->now_ms >= next_timeout_check) {
            check_timeouts(s);
            next_timeout_check = s->now_ms + 1000;
        }
        for (u32 i = 0; i < s->config.max_clients; ++i)
            if (s->clients[i].fd >= 0 && (s->clients[i].send_len || s->clients[i].closing)) write_client(s, &s->clients[i]);
    }
}

static void shut_down(Server *s)
{
    for (u32 i = 0; i < s->config.max_lobbies; ++i)
        if (s->lobbies[i].used) end_game(s, &s->lobbies[i], NET_END_SERVER);
    for (u32 i = 0; i < MAX_JOBS; ++i) {
        if (s->jobs[i].state == JOB_FREE) continue;
        if (s->jobs[i].state == JOB_RUNNING) {
            kill(s->jobs[i].pid, SIGKILL);
            verify_finish(s->jobs[i].pid, s->jobs[i].result_fd);
        }
        free_job(s, &s->jobs[i]);
    }
    for (u32 i = 0; i < s->config.max_clients; ++i) {
        Client *c = &s->clients[i];
        if (c->fd < 0) continue;
        c->job = NO_JOB;
        write_client(s, c);
        if (c->fd >= 0) close_client(s, c);
    }
}

int server_run(const ServerConfig *config, volatile sig_atomic_t *stop)
{
    Server *s = calloc(1, sizeof *s);
    if (!s) return 1;
    s->config = *config;
    s->history_budget = (size_t)config->history_mb * 1024u * 1024u;
    s->listener = -1;
    s->clients = calloc(config->max_clients, sizeof *s->clients);
    s->lobbies = calloc(config->max_lobbies, sizeof *s->lobbies);
    struct pollfd *polls = calloc(1u + config->max_clients + MAX_JOBS, sizeof *polls);
    int code = 1;

    if (!s->clients || !s->lobbies || !polls) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }
    for (u32 i = 0; i < config->max_clients; ++i) s->clients[i].fd = -1;
    for (u32 i = 0; i < MAX_JOBS; ++i) s->jobs[i].file = -1;
    signal(SIGPIPE, SIG_IGN);
    struct rlimit files;           /* one per client, and some for the jobs */
    if (getrlimit(RLIMIT_NOFILE, &files) == 0) {
        files.rlim_cur = files.rlim_max;
        setrlimit(RLIMIT_NOFILE, &files);
    }

    if (!open_data(s)) {
        fprintf(stderr, "cannot use the data directory %s: %s\n", config->data_dir, strerror(errno));
        goto done;
    }
    s->fingerprint = sim_fingerprint();
    s->listener = open_listener(config->bind_address, config->port);
    if (s->listener < 0) {
        fprintf(stderr, "cannot listen on port %u: %s\n", config->port, strerror(errno));
        goto done;
    }
    log_line("listening on port %u, protocol %u, SIM_VERSION %u, rules %016" PRIx64 ", %u ranked runs",
             config->port, NET_PROTOCOL_VERSION, SIM_VERSION, s->fingerprint, s->board.count);
    serve(s, polls, stop);
    log_line("shutting down");
    shut_down(s);
    code = 0;

done:
    if (s->listener >= 0) close(s->listener);
    board_close(&s->board);
    free(polls);
    free(s->clients);
    free(s->lobbies);
    free(s);
    return code;
}
