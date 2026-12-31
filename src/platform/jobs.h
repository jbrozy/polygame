/* jobs.h - a small pool of worker threads for render-side work that may run
 * in any order: building world chunks, baking decor.
 *
 * Never give it simulation work. The sim runs on one thread, in tick order,
 * so replays stay bit-identical; everything here only decides how soon
 * something appears on screen, never what it looks like.
 *
 * A job is run(data, worker) on a worker thread, then done(data) on the thread
 * that calls jobs_collect (the main thread, which owns the GPU). run must
 * only touch its own data plus read-only shared state; 'worker' (0..count-1)
 * indexes per-worker scratch. Lower priority numbers run first.
 */
#ifndef PG_JOBS_H
#define PG_JOBS_H

#include <stdbool.h>

#define JOBS_MAX_WORKERS 8
#define JOBS_CAPACITY    256   /* queued + running + finished, not yet collected */

typedef struct JobPool JobPool;

typedef void (*JobRun)(void *data, int worker);
typedef void (*JobDone)(void *data);

/* workers <= 0: one per CPU core, less one for the main thread, at most
 * JOBS_MAX_WORKERS. Returns NULL if no thread could be started. */
JobPool *jobs_create(int workers);

/* Runs what is still queued, waits for it, collects everything, then stops. */
void jobs_destroy(JobPool *p);

int  jobs_worker_count(const JobPool *p);

/* False when the pool is full: try again next frame. */
bool jobs_submit(JobPool *p, int priority, JobRun run, JobDone done, void *data);

/* Calls done for up to max finished jobs, on the calling thread. Returns how many. */
int  jobs_collect(JobPool *p, int max);

/* Blocks until nothing is queued or running (finished jobs still wait for jobs_collect). */
void jobs_wait_idle(JobPool *p);

#endif
