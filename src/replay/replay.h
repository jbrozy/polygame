/* replay.h - record, save, load and verify runs.
 *
 * A replay is the seed plus every SimInput, one per tick. Because the sim is
 * deterministic that is enough to reproduce the whole run. State hashes are
 * stored every REPLAY_CHECKPOINT_INTERVAL ticks so verification can say
 * exactly when a replay stopped matching, instead of just "it's wrong".
 *
 * Uses: speedrun submissions (verify the run and its in-game time without
 * watching a video), bug reports (attach the replay, reproduce the bug), and
 * later lockstep multiplayer (exchange inputs, compare hashes).
 *
 * File layout, all integers little endian:
 *   "PGRP" | format u32 | sim_version u32 | seed u64 | campaign_stage u8 |
 *   quests u64 | input_count u32 |
 *   checkpoint_interval u32 | checkpoint_count u32 | final_hash u64 |
 *   inputs[input_count] (10 + AETHRAN_SOURCE_MAX bytes each) |
 *   checkpoints[checkpoint_count] (u64)
 */
#ifndef PG_REPLAY_H
#define PG_REPLAY_H

#include "../core/base.h"
#include "../sim/sim.h"

#define REPLAY_FORMAT_VERSION       6u
#define REPLAY_CHECKPOINT_INTERVAL  60u  /* one hash per second of game time */

typedef struct Replay {
    u32 sim_version;
    u64 seed;
    u8 campaign_stage;
    u64 quests;        /* hash of the quest book the run was played with */
    u64 final_hash;
    bool debug;        /* a debug run (sim_enable_debug): never saved, not in the file */

    SimInput *inputs;
    u32 input_count;
    u32 input_capacity;

    u64 *checkpoints;  /* checkpoints[k] = sim_hash after tick (k+1) * interval */
    u32 checkpoint_count;
    u32 checkpoint_capacity;
} Replay;

typedef enum ReplayError {
    REPLAY_OK = 0,
    REPLAY_ERR_IO,
    REPLAY_ERR_BAD_MAGIC,
    REPLAY_ERR_FORMAT_VERSION,
    REPLAY_ERR_SIM_VERSION,   /* recorded with a different ruleset */
    REPLAY_ERR_TRUNCATED,
    REPLAY_ERR_OUT_OF_MEMORY,
    REPLAY_ERR_DEBUG_RUN,     /* debug runs are not saved */
    REPLAY_ERR_QUESTS,        /* played with other quests than the current book */
} ReplayError;

const char *replay_error_string(ReplayError err);

void replay_begin(Replay *r, u64 seed);
void replay_begin_stage(Replay *r, u64 seed, CampaignStage stage);
void replay_free(Replay *r);

/* Call once per tick, after sim_step(sim, input). */
void replay_record(Replay *r, const SimInput *input, const SimState *sim_after);

ReplayError replay_save(const Replay *r, const char *path);
ReplayError replay_load(Replay *r, const char *path);

typedef struct ReplayVerifyResult {
    bool ok;
    u32  ticks;            /* ticks simulated               */
    u32  desync_tick;      /* first checkpoint that failed  */
    u64  final_hash;
    u32  damage_dealt;     /* final totals, for summaries and leaderboards */
} ReplayVerifyResult;

/* Re-simulates the whole replay without rendering. Pure and fast: suitable
 * for a leaderboard server. */
ReplayVerifyResult replay_verify(const Replay *r);

#endif
