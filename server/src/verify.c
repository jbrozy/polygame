#define _GNU_SOURCE
#include "verify.h"

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include "net/net_protocol.h"
#include "sim/sim.h"

#define VERIFY_MEMORY_BYTES  (256u * 1024u * 1024u)
/* The sim manages several hundred ticks per second on a weak core. */
#define VERIFY_CPU_BASE      30u
#define VERIFY_TICKS_PER_CPU 100u

/* Keeps at least one whole encoded input in memory, reading as it goes. */
typedef struct InputFile {
    FILE *f;
    u32   start, end;
    u8    data[64u * 1024u];
} InputFile;

static bool read_input(InputFile *in, SimInput *out)
{
    if (in->end - in->start < NET_INPUT_MAX_BYTES) {
        memmove(in->data, in->data + in->start, in->end - in->start);
        in->end -= in->start;
        in->start = 0;
        in->end += (u32)fread(in->data + in->end, 1, sizeof in->data - in->end, in->f);
    }
    NetReader r = net_reader(in->data + in->start, in->end - in->start);
    net_decode_input(&r, out);
    in->start = in->end - r.left;
    return r.ok;
}

VerifyReport verify_run(const VerifyJob *job, const char *path)
{
    VerifyReport report = { 0 };
    SimState *sim = malloc(sizeof *sim);
    InputFile *in = calloc(1, sizeof *in);
    if (in) in->f = fopen(path, "rb");

    if (sim && in && in->f) {
        SimInput input;
        bool data_ok = true;
        sim_init_stage(sim, job->seed, (CampaignStage)job->stage);
        for (u32 t = 0; t < job->ticks && data_ok; ++t) {
            data_ok = read_input(in, &input);
            if (!data_ok) break;
            sim_step(sim, &input);
            if (sim->player.campaign_won && !report.won) {
                report.won = 1;
                report.ticks = sim->tick;
                report.world_stage = (u8)sim_world_stage(sim);
                report.kills = sim->player.kills;
            }
        }
        if (!report.won) {
            report.ticks = sim->tick;
            report.world_stage = (u8)sim_world_stage(sim);
            report.kills = sim->player.kills;
        }
        report.valid_data = data_ok && in->start == in->end && fgetc(in->f) == EOF;
        report.final_hash = sim_hash(sim);
        report.hash_ok = report.final_hash == job->final_hash;
        report.finished = 1;
    }
    if (in && in->f) fclose(in->f);
    free(in);
    free(sim);
    return report;
}

static void limit(int resource, rlim_t value)
{
    struct rlimit r = { value, value };
    if (setrlimit(resource, &r) != 0) _exit(1);
}

/* Through syscall(): musl has no close_range. Kernels before 5.9 neither. */
static void close_from(int first)
{
    if (syscall(SYS_close_range, first, ~0u, 0) == 0) return;
    for (long fd = first, end = sysconf(_SC_OPEN_MAX); fd < end; ++fd) close((int)fd);
}

static void child_main(const VerifyJob *job, const char *path, int out)
{
    /* The server's sockets are none of this process's business. */
    if (dup2(out, 3) < 0) _exit(1);
    close_from(4);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    limit(RLIMIT_CPU, VERIFY_CPU_BASE + job->ticks / VERIFY_TICKS_PER_CPU);
#if !defined(__SANITIZE_ADDRESS__)
    limit(RLIMIT_AS, VERIFY_MEMORY_BYTES);
#endif
    limit(RLIMIT_CORE, 0);
    limit(RLIMIT_FSIZE, 0);
    if (nice(10) == -1) { /* only a courtesy to the main loop */ }

    VerifyReport report = verify_run(job, path);
    _exit(write(3, &report, sizeof report) == (ssize_t)sizeof report ? 0 : 1);
}

pid_t verify_start(const VerifyJob *job, const char *path, int *result_fd)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return -1;
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) child_main(job, path, fds[1]);
    close(fds[1]);
    if (pid < 0) { close(fds[0]); return -1; }
    *result_fd = fds[0];
    return pid;
}

VerifyReport verify_finish(pid_t pid, int result_fd)
{
    VerifyReport report;
    ssize_t n = read(result_fd, &report, sizeof report);
    close(result_fd);
    kill(pid, SIGKILL);   /* it has nothing left to do either way */
    waitpid(pid, NULL, 0);
    if (n != (ssize_t)sizeof report) memset(&report, 0, sizeof report);
    return report;
}
