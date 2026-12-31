/* board.h - the leaderboard: every player's best verified run per board.
 *
 * A board is one SIM_VERSION, seed and campaign stage, because only runs of
 * the same world under the same rules compare. The file is a text log with
 * one line per accepted run, only ever appended to; loading it replays the
 * log, so a crash can cost at most the line being written.
 *
 * A name belongs to the key that first put a run on any board.
 */
#ifndef PGS_BOARD_H
#define PGS_BOARD_H

#include "core/base.h"
#include "net/net_protocol.h"
#include "sha256.h"

typedef struct BoardRun {
    u32  sim_version;
    u64  seed;
    u8   stage;
    u8   won;
    u8   world_stage;
    u32  ticks;          /* until the win, or the length of the run */
    u32  kills;
    i64  time;           /* unix seconds, when it was submitted */
    char name[NET_NAME_MAX + 1];
    u8   key_hash[SHA256_BYTES];
    u8   run_hash[SHA256_BYTES];
} BoardRun;

typedef struct Board {
    BoardRun *runs;
    u32  count, capacity, max_runs;
    int  file;
} Board;

typedef enum BoardResult {
    BOARD_RANKED,        /* new best of this player */
    BOARD_NOT_BEST,
    BOARD_TAKEN,         /* the name is someone else's, or the run is */
    BOARD_FULL,
    BOARD_IO,
} BoardResult;

bool board_open(Board *b, const char *path, u32 max_runs);
void board_close(Board *b);

/* May this key play under this name? True for names nobody owns yet. */
bool board_name_allowed(const Board *b, const char *name, const u8 key_hash[SHA256_BYTES]);

/* Adds a verified run and writes it to disk. If it replaced an older run,
 * *replaced is set and old_run_hash names it. */
BoardResult board_add(Board *b, const BoardRun *run, bool *replaced, u8 old_run_hash[SHA256_BYTES]);

/* Place on its board, 1 is best; 0 if the player has no run there. */
u32 board_rank(const Board *b, const BoardRun *run);
/* The best runs in order; returns how many. */
u32 board_top(const Board *b, u32 sim_version, u64 seed, u8 stage, const BoardRun **out, u32 max);

/* Won runs first, fastest first. Then how far the world was turned, kills, time. */
bool board_better(const BoardRun *a, const BoardRun *b);

#endif
