#define _GNU_SOURCE
#include "board.h"

#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HEX_BYTES (2u * SHA256_BYTES + 1u)

static bool same_board(const BoardRun *a, const BoardRun *b)
{
    return a->sim_version == b->sim_version && a->seed == b->seed && a->stage == b->stage;
}

bool board_better(const BoardRun *a, const BoardRun *b)
{
    if (a->won != b->won) return a->won > b->won;
    if (!a->won) {
        if (a->world_stage != b->world_stage) return a->world_stage > b->world_stage;
        if (a->kills != b->kills) return a->kills > b->kills;
    }
    return a->ticks < b->ticks;
}

/* ------------------------------------------------------------ the log file */

static void to_hex(const u8 *data, char out[HEX_BYTES])
{
    for (u32 i = 0; i < SHA256_BYTES; ++i) snprintf(out + 2 * i, 3, "%02x", data[i]);
}

static bool from_hex(const char *text, u8 *out)
{
    if (strlen(text) != HEX_BYTES - 1u) return false;
    for (u32 i = 0; i < SHA256_BYTES; ++i) {
        unsigned v;
        if (sscanf(text + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (u8)v;
    }
    return true;
}

static int format_run(const BoardRun *r, char *line, size_t size)
{
    char key[HEX_BYTES], run[HEX_BYTES];
    to_hex(r->key_hash, key);
    to_hex(r->run_hash, run);
    return snprintf(line, size, "1\t%u\t%" PRIu64 "\t%u\t%u\t%u\t%u\t%u\t%" PRId64 "\t%s\t%s\t%s\n",
                    r->sim_version, r->seed, r->stage, r->won, r->world_stage, r->ticks, r->kills,
                    r->time, key, run, r->name);
}

static bool parse_run(const char *line, BoardRun *r)
{
    unsigned stage, won, world_stage;
    char key[HEX_BYTES], run[HEX_BYTES];
    memset(r, 0, sizeof *r);
    int n = sscanf(line, "1\t%u\t%" SCNu64 "\t%u\t%u\t%u\t%u\t%u\t%" SCNd64 "\t%64s\t%64s\t%20[^\n]",
                   &r->sim_version, &r->seed, &stage, &won, &world_stage, &r->ticks, &r->kills,
                   &r->time, key, run, r->name);
    if (n != 11 || !net_name_valid(r->name) || !from_hex(key, r->key_hash) || !from_hex(run, r->run_hash)) return false;
    r->stage = (u8)stage;
    r->won = won != 0;
    r->world_stage = (u8)world_stage;
    return true;
}

/* ------------------------------------------------------------- in memory */

static BoardRun *find_entry(const Board *b, const BoardRun *run)
{
    for (u32 i = 0; i < b->count; ++i)
        if (same_board(&b->runs[i], run) && strcasecmp(b->runs[i].name, run->name) == 0) return &b->runs[i];
    return NULL;
}

static bool append_entry(Board *b, const BoardRun *run)
{
    if (b->count == b->capacity) {
        u32 capacity = b->capacity ? b->capacity * 2u : 256u;
        BoardRun *runs = realloc(b->runs, capacity * sizeof *runs);
        if (!runs) return false;
        b->runs = runs;
        b->capacity = capacity;
    }
    b->runs[b->count++] = *run;
    return true;
}

bool board_open(Board *b, const char *path, u32 max_runs)
{
    memset(b, 0, sizeof *b);
    b->max_runs = max_runs;
    b->file = open(path, O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (b->file < 0) return false;

    FILE *f = fopen(path, "r");
    if (!f) { board_close(b); return false; }
    char line[512];
    bool ok = true, whole = true;
    while (ok && fgets(line, sizeof line, f)) {
        BoardRun run;
        whole = strchr(line, '\n') != NULL;
        if (!whole || !parse_run(line, &run)) {
            fprintf(stderr, "board: skipping a damaged line in %s\n", path);
            continue;
        }
        BoardRun *old = find_entry(b, &run);
        if (!old) ok = append_entry(b, &run);
        else if (board_better(&run, old)) *old = run;
    }
    fclose(f);
    /* a crash cut the last line short: keep the next one off it */
    if (ok && !whole) ok = write(b->file, "\n", 1) == 1;
    if (!ok) board_close(b);
    return ok;
}

void board_close(Board *b)
{
    if (b->file >= 0) close(b->file);
    free(b->runs);
    memset(b, 0, sizeof *b);
    b->file = -1;
}

bool board_name_allowed(const Board *b, const char *name, const u8 key_hash[SHA256_BYTES])
{
    for (u32 i = 0; i < b->count; ++i)
        if (strcasecmp(b->runs[i].name, name) == 0) return memcmp(b->runs[i].key_hash, key_hash, SHA256_BYTES) == 0;
    return true;
}

BoardResult board_add(Board *b, const BoardRun *run, bool *replaced, u8 old_run_hash[SHA256_BYTES])
{
    *replaced = false;
    if (!board_name_allowed(b, run->name, run->key_hash)) return BOARD_TAKEN;
    for (u32 i = 0; i < b->count; ++i)
        if (memcmp(b->runs[i].run_hash, run->run_hash, SHA256_BYTES) == 0 && same_board(&b->runs[i], run) &&
            strcasecmp(b->runs[i].name, run->name) != 0) return BOARD_TAKEN;

    BoardRun *old = find_entry(b, run);
    if (old && !board_better(run, old)) return BOARD_NOT_BEST;
    if (!old && b->count >= b->max_runs) return BOARD_FULL;

    char line[512];
    int n = format_run(run, line, sizeof line);
    if (write(b->file, line, (size_t)n) != n || fdatasync(b->file) != 0) return BOARD_IO;

    if (old) {
        *replaced = true;
        memcpy(old_run_hash, old->run_hash, SHA256_BYTES);
        *old = *run;
    } else if (!append_entry(b, run)) {
        return BOARD_IO;
    }
    return BOARD_RANKED;
}

u32 board_rank(const Board *b, const BoardRun *run)
{
    const BoardRun *mine = find_entry(b, run);
    if (!mine) return 0;
    u32 rank = 1;
    for (u32 i = 0; i < b->count; ++i)
        if (same_board(&b->runs[i], mine) && board_better(&b->runs[i], mine)) ++rank;
    return rank;
}

u32 board_top(const Board *b, u32 sim_version, u64 seed, u8 stage, const BoardRun **out, u32 max)
{
    BoardRun key = { .sim_version = sim_version, .seed = seed, .stage = stage };
    u32 count = 0;
    for (u32 i = 0; i < b->count; ++i) {
        const BoardRun *run = &b->runs[i];
        if (!same_board(run, &key)) continue;
        u32 at = count;
        while (at > 0 && board_better(run, out[at - 1])) --at;
        if (at >= max) continue;
        if (count < max) ++count;
        memmove(out + at + 1, out + at, (count - at - 1) * sizeof *out);
        out[at] = run;
    }
    return count;
}
