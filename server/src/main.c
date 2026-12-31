/* main.c - command line of the dedicated server. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../common/find_quests.h"
#include "server.h"

static volatile sig_atomic_t g_stop;

static void on_signal(int number)
{
    (void)number;
    g_stop = 1;
}

typedef struct Option {
    const char *name;
    u32        *value;
    u32         min, max;
    const char *help;
} Option;

int main(int argc, char **argv)
{
    ServerConfig config = server_default_config();
    u32 port = config.port;
    const char *quests = NULL;
    const Option options[] = {
        { "--port",            &port,                           1, 65535, "TCP port" },
        { "--max-clients",     &config.max_clients,             1,  1000, "connections" },
        { "--max-per-address", &config.max_clients_per_address, 1,  1000, "connections from one address" },
        { "--max-lobbies",     &config.max_lobbies,             1,  1000, "lobbies and running games" },
        { "--max-game-minutes",&config.max_game_minutes,        1,  1440, "longest co-op game" },
        { "--max-run-minutes", &config.max_run_minutes,         1,   600, "longest run for the leaderboard" },
        { "--runs-per-hour",   &config.runs_per_hour,           1, 10000, "submitted runs per address" },
        { "--verify-jobs",     &config.verify_jobs,             1,    16, "runs checked at once, one CPU core each" },
        { "--history-mb",      &config.history_mb,              1, 65536, "memory for running games" },
        { "--runs-mb",         &config.runs_mb,                 1, 1048576, "disk space for ranked runs" },
    };

    for (int i = 1; i < argc; ++i) {
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        const Option *option = NULL;
        for (size_t k = 0; k < ARRAY_COUNT(options); ++k)
            if (strcmp(argv[i], options[k].name) == 0) option = &options[k];
        if (value && strcmp(argv[i], "--data") == 0)      config.data_dir = value;
        else if (value && strcmp(argv[i], "--bind") == 0) config.bind_address = value;
        else if (value && strcmp(argv[i], "--quests") == 0) quests = value;
        else if (value && option) {
            char *end;
            unsigned long v = strtoul(value, &end, 10);
            if (*end || end == value || v < option->min || v > option->max) {
                fprintf(stderr, "%s takes a number from %u to %u\n", option->name, option->min, option->max);
                return 2;
            }
            *option->value = (u32)v;
        } else {
            printf("Polygame server\n\n  --data DIR            where the leaderboard lives (%s)\n"
                   "  --bind ADDRESS        listen on one address only\n"
                   "  --quests FILE         the game's assets/quests/quests.txt\n", config.data_dir);
            for (size_t k = 0; k < ARRAY_COUNT(options); ++k)
                printf("  %-20s  %s (%u)\n", options[k].name, options[k].help, *options[k].value);
            return strcmp(argv[i], "--help") == 0 ? 0 : 2;
        }
        ++i;
    }
    config.port = (u16)port;
    if (!find_quests(quests)) return 1;

    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_signal;
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    return server_run(&config, &g_stop);
}
