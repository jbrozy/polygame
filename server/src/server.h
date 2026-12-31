/* server.h - sockets, clients and the main loop. */
#ifndef PGS_SERVER_H
#define PGS_SERVER_H

#include <signal.h>

#include "core/base.h"

typedef struct ServerConfig {
    const char *bind_address;    /* NULL: every address, IPv6 and IPv4 */
    u16  port;
    const char *data_dir;
    u32  max_clients;
    u32  max_clients_per_address;
    u32  max_lobbies;
    u32  max_game_minutes;       /* longest co-op game */
    u32  max_run_minutes;        /* longest run that may be submitted */
    u32  runs_per_hour;          /* submissions per address */
    u32  verify_jobs;            /* runs re-simulated at the same time */
    u32  history_mb;             /* memory for the inputs of running games */
    u32  runs_mb;                /* disk space for the ranked runs' inputs */
} ServerConfig;

ServerConfig server_default_config(void);

/* Runs until *stop is set (from a signal handler). Returns the exit code. */
int server_run(const ServerConfig *config, volatile sig_atomic_t *stop);

#endif
