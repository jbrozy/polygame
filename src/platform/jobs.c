/* jobs.c - see jobs.h. One mutex guards everything; jobs are milliseconds
 * long, so the lock is never the bottleneck. */
#define _POSIX_C_SOURCE 200809L
#include "jobs.h"

#include <stdlib.h>
#include <threads.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

typedef struct Job {
    JobRun        run;
    JobDone       done;
    void         *data;
    int           priority;
    unsigned      order;     /* submission order: equal priorities run first come, first served */
} Job;

struct JobPool {
    mtx_t    mu;
    cnd_t    work;           /* signalled when a job is queued or the pool stops */
    cnd_t    idle;           /* signalled when a worker finishes a job */
    thrd_t   threads[JOBS_MAX_WORKERS];
    int      thread_count;
    bool     stop;
    Job      queued[JOBS_CAPACITY];
    int      queued_count;
    Job      finished[JOBS_CAPACITY];
    int      finished_count;
    int      running;
    unsigned next_order;
};

typedef struct WorkerStart { JobPool *pool; int index; } WorkerStart;

static int cpu_count(void)
{
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
#endif
}

/* The queued job to run next: lowest priority number, then oldest. */
static int pick_job(const JobPool *p)
{
    int best = 0;
    for (int i = 1; i < p->queued_count; ++i) {
        const Job *a = &p->queued[i], *b = &p->queued[best];
        if (a->priority < b->priority || (a->priority == b->priority && (int)(a->order - b->order) < 0)) best = i;
    }
    return best;
}

static int worker_main(void *arg)
{
    WorkerStart start = *(WorkerStart *)arg;
    free(arg);
    JobPool *p = start.pool;
    mtx_lock(&p->mu);
    for (;;) {
        while (!p->stop && p->queued_count == 0) cnd_wait(&p->work, &p->mu);
        if (p->queued_count == 0) break;   /* stopping, and nothing left to run */
        int i = pick_job(p);
        Job job = p->queued[i];
        p->queued[i] = p->queued[--p->queued_count];
        p->running++;
        mtx_unlock(&p->mu);

        job.run(job.data, start.index);

        mtx_lock(&p->mu);
        p->running--;
        p->finished[p->finished_count++] = job;   /* never overflows: submit caps the total */
        cnd_broadcast(&p->idle);
    }
    mtx_unlock(&p->mu);
    return 0;
}

JobPool *jobs_create(int workers)
{
    if (workers <= 0) workers = cpu_count() - 1;
    if (workers < 1) workers = 1;
    if (workers > JOBS_MAX_WORKERS) workers = JOBS_MAX_WORKERS;

    JobPool *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    if (mtx_init(&p->mu, mtx_plain) != thrd_success) { free(p); return NULL; }
    if (cnd_init(&p->work) != thrd_success) { mtx_destroy(&p->mu); free(p); return NULL; }
    if (cnd_init(&p->idle) != thrd_success) { cnd_destroy(&p->work); mtx_destroy(&p->mu); free(p); return NULL; }
    for (int i = 0; i < workers; ++i) {
        WorkerStart *start = malloc(sizeof *start);
        if (!start) break;
        *start = (WorkerStart){ p, i };
        if (thrd_create(&p->threads[i], worker_main, start) != thrd_success) { free(start); break; }
        p->thread_count++;
    }
    if (p->thread_count == 0) { jobs_destroy(p); return NULL; }
    return p;
}

void jobs_destroy(JobPool *p)
{
    if (!p) return;
    mtx_lock(&p->mu);
    p->stop = true;
    cnd_broadcast(&p->work);
    mtx_unlock(&p->mu);
    for (int i = 0; i < p->thread_count; ++i) thrd_join(p->threads[i], NULL);
    jobs_collect(p, JOBS_CAPACITY);
    cnd_destroy(&p->idle);
    cnd_destroy(&p->work);
    mtx_destroy(&p->mu);
    free(p);
}

int jobs_worker_count(const JobPool *p) { return p ? p->thread_count : 0; }

bool jobs_submit(JobPool *p, int priority, JobRun run, JobDone done, void *data)
{
    mtx_lock(&p->mu);
    bool ok = !p->stop && p->queued_count + p->running + p->finished_count < JOBS_CAPACITY;
    if (ok) {
        p->queued[p->queued_count++] = (Job){ run, done, data, priority, p->next_order++ };
        cnd_signal(&p->work);
    }
    mtx_unlock(&p->mu);
    return ok;
}

int jobs_collect(JobPool *p, int max)
{
    Job batch[JOBS_CAPACITY];
    if (max > JOBS_CAPACITY) max = JOBS_CAPACITY;
    mtx_lock(&p->mu);
    int n = p->finished_count < max ? p->finished_count : max;
    /* oldest first; the rest slide down */
    for (int i = 0; i < n; ++i) batch[i] = p->finished[i];
    for (int i = n; i < p->finished_count; ++i) p->finished[i - n] = p->finished[i];
    p->finished_count -= n;
    mtx_unlock(&p->mu);
    for (int i = 0; i < n; ++i) if (batch[i].done) batch[i].done(batch[i].data);
    return n;
}

void jobs_wait_idle(JobPool *p)
{
    mtx_lock(&p->mu);
    while (p->queued_count > 0 || p->running > 0) cnd_wait(&p->idle, &p->mu);
    mtx_unlock(&p->mu);
}
