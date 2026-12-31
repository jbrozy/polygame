/* verify.h - re-simulates submitted runs, each in a process of its own.
 *
 * The inputs come from strangers and drive the whole simulation. In a child
 * process with hard limits on CPU time and memory, a run that finds a bug in
 * the sim costs that one submission and not the server, and the main loop
 * keeps its 60 Hz while a long run is being checked.
 */
#ifndef PGS_VERIFY_H
#define PGS_VERIFY_H

#include <sys/types.h>

#include "core/base.h"

typedef struct VerifyJob {
    u64 seed;
    u8  stage;
    u32 ticks;
    u64 final_hash;      /* what the client claims */
} VerifyJob;

typedef struct VerifyReport {
    u8  finished;        /* 0: the child died or ran out of time */
    u8  valid_data;      /* the file held exactly `ticks` well-formed inputs */
    u8  hash_ok;
    u8  won;
    u8  world_stage;     /* at the win, or at the end */
    u32 ticks;           /* until the win, or the whole run */
    u32 kills;
    u64 final_hash;
} VerifyReport;

/* The verification itself, in this process. */
VerifyReport verify_run(const VerifyJob *job, const char *path);

/* Starts it in a child. *result_fd becomes readable when the child is done;
 * then call verify_finish. Returns -1 if it could not start. */
pid_t        verify_start(const VerifyJob *job, const char *path, int *result_fd);
VerifyReport verify_finish(pid_t pid, int result_fd);

#endif
