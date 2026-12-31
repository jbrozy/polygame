/* jobs_inline.c - the job pool (jobs.h) without threads, for the browser.
 *
 * Threads in a browser need shared memory, and that only works on HTTPS sites
 * that send two special headers. Without them the game runs on any web space.
 * So a job runs when its result is collected: the caller collects a job at a
 * time for as long as its frame budget lasts, which spreads the work over the
 * frames just as uploading does. */
#include "jobs.h"

#include <stdlib.h>

typedef struct Job {
    JobRun   run;
    JobDone  done;
    void    *data;
    int      priority;
    unsigned order;
} Job;

struct JobPool {
    Job      queued[JOBS_CAPACITY];
    int      count;
    unsigned next_order;
};

JobPool *jobs_create(int workers)
{
    (void)workers;
    return calloc(1, sizeof(JobPool));
}

void jobs_destroy(JobPool *p)
{
    if (!p) return;
    jobs_collect(p, JOBS_CAPACITY);
    free(p);
}

int jobs_worker_count(const JobPool *p) { return p ? 1 : 0; }

bool jobs_submit(JobPool *p, int priority, JobRun run, JobDone done, void *data)
{
    if (p->count == JOBS_CAPACITY) return false;
    p->queued[p->count++] = (Job){ run, done, data, priority, p->next_order++ };
    return true;
}

int jobs_collect(JobPool *p, int max)
{
    int n = 0;
    for (; n < max && p->count > 0; ++n) {
        int best = 0;   /* lowest priority number, then oldest */
        for (int i = 1; i < p->count; ++i) {
            const Job *a = &p->queued[i], *b = &p->queued[best];
            if (a->priority < b->priority || (a->priority == b->priority && (int)(a->order - b->order) < 0)) best = i;
        }
        Job job = p->queued[best];
        p->queued[best] = p->queued[--p->count];
        job.run(job.data, 0);
        if (job.done) job.done(job.data);
    }
    return n;
}

/* Nothing runs on its own here, so what is queued stays for jobs_collect. */
void jobs_wait_idle(JobPool *p) { (void)p; }
