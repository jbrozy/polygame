/* test_coop.c - the game's side of a co-op run (src/game/coop.c) against a
 * real server on this machine: lobby, play, losing the connection, coming
 * back from a fresh start, and noticing a desync. Runs in real time. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "core/rng.h"
#include "game/coop.h"
#include "server.h"

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define PLAYERS   2
#define MAX_TICKS 20000u
#define FRAME     (1.0 / 60.0)

static char g_dir[64] = "/tmp/polygame_coop_test_XXXXXX";
static u16  g_port;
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
    if (!freopen("/dev/null", "w", stdout)) _exit(1);
    _exit(server_run(&config, &g_stop));
}

typedef struct Player {
    char  name[8], key_path[128];
    Coop *coop;
    Game *game;
    Rng   rng;
    bool  idle;
    i32   turned;                 /* all the mouse did */
    u32   started, lost;          /* events seen */
    u64   hash[MAX_TICKS];        /* by tick, 0 = not seen */
} Player;

static Player *g_players[PLAYERS];
static u32 g_compared;

static void player_open(Player *p)
{
    p->coop = coop_create(p->key_path);
    p->game = game_create();
    p->turned = 0;
}

static void player_close(Player *p)
{
    coop_destroy(p->coop);
    game_destroy(p->game);
    p->coop = NULL;
    p->game = NULL;
}

static void player_frame(Player *p)
{
    FrameInput in = { 0 };
    const CoopView *v = coop_view(p->coop);
    if (!p->idle && v->place == COOP_RUN && v->link == COOP_LINK_UP && !v->catching_up) {
        in.move_z = 127;
        in.yaw_delta = rng_range(&p->rng, -400, 420);
        in.pitch_delta = rng_range(&p->rng, -300, 300);
        in.buttons = (u16)rng_range(&p->rng, 0, 0x3FF);
        p->turned += in.yaw_delta;
    }
    CoopEvent e = coop_update(p->coop, p->game, FRAME, &in);
    p->started += e == COOP_RUN_STARTED;
    p->lost += e == COOP_RUN_LOST;
    const SimState *s = &p->game->shared;
    if (v->place == COOP_RUN && s->tick < MAX_TICKS) p->hash[s->tick] = sim_hash(s);
}

/* Everybody plays on until `done` or the time is up. */
static bool play_until(bool (*done)(void), double seconds)
{
    for (u32 frame = 0; frame < (u32)(seconds / FRAME); ++frame) {
        for (u32 i = 0; i < PLAYERS; ++i) if (g_players[i]->coop) player_frame(g_players[i]);
        if (done && done()) return true;
        nanosleep(&(struct timespec){ 0, (long)(FRAME * 1e9) - 300000 }, NULL);
    }
    return done == NULL;
}

static const CoopView *view(u32 i) { return coop_view(g_players[i]->coop); }
static const SimState *shared(u32 i) { return &g_players[i]->game->shared; }

static bool a_browses(void)     { return view(0)->place == COOP_BROWSING; }
static bool a_in_lobby(void)    { return view(0)->place == COOP_LOBBY; }
static bool a_listed(void)      { return view(1)->place == COOP_BROWSING && view(1)->list_count == 1; }
static bool b_browses(void)     { return view(1)->place == COOP_BROWSING; }
static bool both_in_lobby(void) { return view(0)->seat_count == 2 && view(1)->place == COOP_LOBBY; }
static bool a_can_start(void)   { return coop_can_start(view(0)); }
static bool both_run(void)      { return view(0)->place == COOP_RUN && view(1)->place == COOP_RUN && shared(0)->tick > 60 && shared(1)->tick > 60; }
static bool b_link_down(void)   { return view(1)->link != COOP_LINK_UP; }
static bool b_is_back(void)     { return view(1)->link == COOP_LINK_UP && !view(1)->catching_up && shared(1)->tick + 20 > shared(0)->tick; }
static bool b_failed(void)      { return view(1)->link == COOP_LINK_DOWN; }
static bool a_sees_desync(void) { return view(0)->desync; }

static void compare_hashes(void)
{
    g_compared = 0;
    for (u32 t = 0; t < MAX_TICKS; ++t) {
        if (!g_players[0]->hash[t] || !g_players[1]->hash[t]) continue;
        g_compared++;
        if (g_players[0]->hash[t] != g_players[1]->hash[t]) { CHECK(!"the players' runs differ"); return; }
    }
}

static void check_view_catches_up(u32 i)
{
    Player *p = g_players[i];
    if (sim_player(&p->game->curr)->health <= 0) return;   /* the fallen do not turn */
    CHECK(p->game->turn_ahead == 0 && p->game->tilt_ahead == 0);
    CHECK(p->game->curr.active_player == view(i)->seat);
}

int main(void)
{
    if (!mkdtemp(g_dir)) return 1;
    g_port = (u16)(40000 + getpid() % 20000);
    char address[32];
    snprintf(address, sizeof address, "127.0.0.1:%u", (unsigned)g_port);
    for (u32 i = 0; i < PLAYERS; ++i) {
        Player *p = g_players[i] = calloc(1, sizeof *p);
        snprintf(p->name, sizeof p->name, "Mage %u", i + 1);
        snprintf(p->key_path, sizeof p->key_path, "%s/key%u", g_dir, i);
        rng_seed(&p->rng, 77 + i, 1);
        player_open(p);
    }
    Coop *a = g_players[0]->coop, *b = g_players[1]->coop;

    /* what a person can get wrong */
    CHECK(!coop_connect(a, "", "Ann") && view(0)->message[0]);
    CHECK(!coop_connect(a, "host:99999", "Ann") && !coop_connect(a, "host:", "Ann") && !coop_connect(a, "[::1", "Ann"));
    CHECK(!coop_connect(a, address, "x"));
    CHECK(coop_connect(b, address, "Ann"));                 /* nobody listens there yet */
    CHECK(play_until(b_failed, 8) && view(1)->place == COOP_NOWHERE && view(1)->message[0]);

    pid_t server = start_server();
    nanosleep(&(struct timespec){ 0, 400000000 }, NULL);

    CHECK(coop_connect(a, address, g_players[0]->name));
    CHECK(play_until(a_browses, 5));
    coop_create_lobby(a, 2, true);
    CHECK(play_until(a_in_lobby, 5));
    CHECK(coop_connect(b, address, g_players[1]->name));
    CHECK(play_until(a_listed, 5));
    coop_join_lobby(b, "ZZZZZZ");
    play_until(NULL, 0.3);
    CHECK(view(1)->place == COOP_BROWSING && view(1)->message[0]);
    char code[NET_CODE_LEN + 1];
    for (u32 i = 0; i <= NET_CODE_LEN; ++i) code[i] = (char)(view(1)->list[0].code[i] | (view(1)->list[0].code[i] >= 'A' ? 32 : 0));
    coop_join_lobby(b, code);                               /* small letters do as well */
    CHECK(play_until(both_in_lobby, 5));
    CHECK(!coop_can_start(view(0)));
    coop_set_ready(b, true);
    CHECK(play_until(a_can_start, 5));
    coop_start_run(a);
    CHECK(play_until(both_run, 8));
    CHECK(g_players[0]->started == 1 && g_players[1]->started == 1);
    CHECK(shared(0)->player_count == 2 && view(0)->seat == 0 && view(1)->seat == 1);

    play_until(NULL, 5);
    for (u32 i = 0; i < PLAYERS; ++i) g_players[i]->idle = true;
    play_until(NULL, 1);
    if (sim_player(&g_players[0]->game->curr)->health > 0)
        CHECK(g_players[0]->game->curr.camera_yaw == (Angle)g_players[0]->turned);
    check_view_catches_up(0);
    check_view_catches_up(1);
    for (u32 i = 0; i < PLAYERS; ++i) g_players[i]->idle = false;
    compare_hashes();
    CHECK(g_compared > 200);

    /* a second session of the same player takes the seat: B's connection
     * breaks in the middle of the run, and B dials again by itself */
    Coop *twin = coop_create(g_players[1]->key_path);
    Game *twin_game = game_create();
    FrameInput none = { 0 };
    CHECK(coop_connect(twin, address, g_players[1]->name));
    bool joined = false;
    for (u32 i = 0; i < 300 && !b_link_down(); ++i) {
        coop_update(twin, twin_game, FRAME, &none);
        if (!joined && coop_view(twin)->place == COOP_BROWSING) { coop_join_lobby(twin, view(0)->code); joined = true; }
        play_until(NULL, FRAME);
    }
    CHECK(b_link_down());
    coop_destroy(twin);
    game_destroy(twin_game);
    CHECK(play_until(b_is_back, 10));
    CHECK(g_players[1]->started == 1 && g_players[1]->lost == 0);   /* the same run went on */
    play_until(NULL, 2);
    compare_hashes();

    /* B's game was closed and started again: everything from tick 0 */
    snprintf(code, sizeof code, "%s", view(0)->code);
    player_close(g_players[1]);
    play_until(NULL, 1);
    memset(g_players[1]->hash, 0, sizeof g_players[1]->hash);
    player_open(g_players[1]);
    b = g_players[1]->coop;
    CHECK(coop_connect(b, address, g_players[1]->name));
    CHECK(play_until(b_browses, 5));
    coop_join_lobby(b, code);
    CHECK(play_until(both_run, 5) && play_until(b_is_back, 10));
    CHECK(g_players[1]->started == 2);
    play_until(NULL, 2);
    compare_hashes();
    CHECK(g_compared > 100);
    CHECK(!view(0)->desync && !view(1)->desync);
    u32 ticks = shared(0)->tick;

    g_players[1]->game->shared.player.kills += 1000;        /* a broken PC */
    CHECK(play_until(a_sees_desync, 5) && view(1)->desync);

    kill(server, SIGTERM);
    int status = 0;
    waitpid(server, &status, 0);
    play_until(NULL, 0.5);
    CHECK(g_players[0]->lost == 1 || view(0)->link != COOP_LINK_UP);

    for (u32 i = 0; i < PLAYERS; ++i) { player_close(g_players[i]); free(g_players[i]); }
    if (g_failures) { fprintf(stderr, "%d check(s) failed, data in %s\n", g_failures, g_dir); return 1; }
    char command[128];
    snprintf(command, sizeof command, "rm -rf %s", g_dir);
    if (system(command) != 0) return 1;
    printf("all co-op tests passed, %u ticks\n", ticks);
    return 0;
}
