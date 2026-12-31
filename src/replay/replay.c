#include "replay.h"
#include "../sim/quest_book.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const u8 REPLAY_MAGIC[4] = { 'P', 'G', 'R', 'P' };
#define REPLAY_INPUT_BYTES (10u + AETHRAN_SOURCE_MAX)

const char *replay_error_string(ReplayError err)
{
    switch (err) {
    case REPLAY_OK:                 return "ok";
    case REPLAY_ERR_DEBUG_RUN:      return "debug runs are not saved as replays";
    case REPLAY_ERR_IO:             return "could not read or write the file";
    case REPLAY_ERR_BAD_MAGIC:      return "not a replay file";
    case REPLAY_ERR_FORMAT_VERSION: return "unsupported replay format version";
    case REPLAY_ERR_SIM_VERSION:    return "replay was recorded with a different game version";
    case REPLAY_ERR_TRUNCATED:      return "replay file is truncated";
    case REPLAY_ERR_OUT_OF_MEMORY:  return "out of memory";
    case REPLAY_ERR_QUESTS:         return "replay was recorded with a different quest file";
    }
    return "unknown error";
}

/* ------------------------------------------------------------- recording */

static bool grow(void **data, u32 *capacity, u32 needed, size_t elem_size)
{
    if (needed <= *capacity) return true;
    u32 cap = *capacity ? *capacity : 1024;
    while (cap < needed) cap *= 2;
    void *p = realloc(*data, (size_t)cap * elem_size);
    if (!p) return false;
    *data = p;
    *capacity = cap;
    return true;
}

void replay_begin(Replay *r, u64 seed)
{
    replay_begin_stage(r, seed, CAMPAIGN_STAGE_CRYPT);
}

void replay_begin_stage(Replay *r, u64 seed, CampaignStage stage)
{
    replay_free(r);
    r->sim_version = SIM_VERSION;
    r->seed = seed;
    r->campaign_stage = (u8)stage;
    r->quests = quest_book()->hash;
}

void replay_free(Replay *r)
{
    free(r->inputs);
    free(r->checkpoints);
    memset(r, 0, sizeof *r);
}

void replay_record(Replay *r, const SimInput *input, const SimState *sim_after)
{
    if (!grow((void **)&r->inputs, &r->input_capacity, r->input_count + 1, sizeof *r->inputs)) {
        assert(!"replay: out of memory");
        return;
    }
    r->inputs[r->input_count++] = *input;

    u64 h = sim_hash(sim_after);
    r->final_hash = h;
    if (sim_after->tick % REPLAY_CHECKPOINT_INTERVAL == 0) {
        if (grow((void **)&r->checkpoints, &r->checkpoint_capacity, r->checkpoint_count + 1, sizeof *r->checkpoints))
            r->checkpoints[r->checkpoint_count++] = h;
    }
}

/* ------------------------------------------------------------ byte writer */

typedef struct ByteWriter { FILE *f; bool ok; } ByteWriter;

static void put_bytes(ByteWriter *w, const void *p, size_t n) { if (w->ok && fwrite(p, 1, n, w->f) != n) w->ok = false; }
static void put_u8(ByteWriter *w, u8 v)   { put_bytes(w, &v, 1); }
static void put_u16(ByteWriter *w, u16 v) { put_u8(w, (u8)v); put_u8(w, (u8)(v >> 8)); }
static void put_u32(ByteWriter *w, u32 v) { put_u16(w, (u16)v); put_u16(w, (u16)(v >> 16)); }
static void put_u64(ByteWriter *w, u64 v) { put_u32(w, (u32)v); put_u32(w, (u32)(v >> 32)); }

typedef struct ByteReader { const u8 *p; size_t left; bool ok; } ByteReader;

static u8 get_u8(ByteReader *r)
{
    if (r->left < 1) { r->ok = false; return 0; }
    r->left--;
    return *r->p++;
}
static u16 get_u16(ByteReader *r) { u16 lo = get_u8(r); return (u16)(lo | ((u16)get_u8(r) << 8)); }
static u32 get_u32(ByteReader *r) { u32 lo = get_u16(r); return lo | ((u32)get_u16(r) << 16); }
static u64 get_u64(ByteReader *r) { u64 lo = get_u32(r); return lo | ((u64)get_u32(r) << 32); }

/* ---------------------------------------------------------- save and load */

ReplayError replay_save(const Replay *r, const char *path)
{
    if (r->debug) return REPLAY_ERR_DEBUG_RUN;   /* unlocked runs never become replays */
    FILE *f = fopen(path, "wb");
    if (!f) return REPLAY_ERR_IO;
    ByteWriter w = { f, true };

    put_bytes(&w, REPLAY_MAGIC, sizeof REPLAY_MAGIC);
    put_u32(&w, REPLAY_FORMAT_VERSION);
    put_u32(&w, r->sim_version);
    put_u64(&w, r->seed);
    put_u8(&w, r->campaign_stage);
    put_u64(&w, r->quests);
    put_u32(&w, r->input_count);
    put_u32(&w, REPLAY_CHECKPOINT_INTERVAL);
    put_u32(&w, r->checkpoint_count);
    put_u64(&w, r->final_hash);
    for (u32 i = 0; i < r->input_count; ++i) {
        const SimInput *in = &r->inputs[i];
        put_u8(&w, (u8)in->move_x);
        put_u8(&w, (u8)in->move_z);
        put_u16(&w, (u16)in->yaw_delta);
        put_u16(&w, (u16)in->pitch_delta);
        put_u16(&w, in->buttons);
        put_u8(&w, in->command);
        put_u8(&w, in->command_arg);
        put_bytes(&w, in->aethran_source, AETHRAN_SOURCE_MAX);
    }
    for (u32 i = 0; i < r->checkpoint_count; ++i) put_u64(&w, r->checkpoints[i]);

    bool closed = fclose(f) == 0;
    return (w.ok && closed) ? REPLAY_OK : REPLAY_ERR_IO;
}

static u8 *read_whole_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    u8 *data = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long len = ftell(f);
        if (len >= 0 && fseek(f, 0, SEEK_SET) == 0) {
            data = malloc((size_t)len + 1);
            if (data && fread(data, 1, (size_t)len, f) == (size_t)len) {
                *size = (size_t)len;
            } else {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(f);
    return data;
}

ReplayError replay_load(Replay *out, const char *path)
{
    size_t size = 0;
    u8 *data = read_whole_file(path, &size);
    if (!data) return REPLAY_ERR_IO;

    ByteReader rd = { data, size, true };
    Replay r = { 0 };
    ReplayError err = REPLAY_OK;

    u8 magic[4];
    for (int i = 0; i < 4; ++i) magic[i] = get_u8(&rd);
    u32 format = get_u32(&rd);
    r.sim_version = get_u32(&rd);
    r.seed = get_u64(&rd);
    r.campaign_stage = get_u8(&rd);
    r.quests = get_u64(&rd);
    u32 input_count = get_u32(&rd);
    u32 interval = get_u32(&rd);
    u32 checkpoint_count = get_u32(&rd);
    r.final_hash = get_u64(&rd);

    if (size < 4 || memcmp(magic, REPLAY_MAGIC, 4) != 0)   err = REPLAY_ERR_BAD_MAGIC;
    else if (!rd.ok)                                       err = REPLAY_ERR_TRUNCATED;
    else if (format != REPLAY_FORMAT_VERSION || interval != REPLAY_CHECKPOINT_INTERVAL)
                                                           err = REPLAY_ERR_FORMAT_VERSION;
    else if (r.sim_version != SIM_VERSION)                 err = REPLAY_ERR_SIM_VERSION;
    else if (r.campaign_stage >= CAMPAIGN_STAGE_COUNT)     err = REPLAY_ERR_FORMAT_VERSION;
    else if (r.quests != quest_book()->hash)               err = REPLAY_ERR_QUESTS;
    else if ((u64)input_count * REPLAY_INPUT_BYTES + (u64)checkpoint_count * 8u > rd.left)
                                                           err = REPLAY_ERR_TRUNCATED;
    else if (!grow((void **)&r.inputs, &r.input_capacity, input_count, sizeof *r.inputs) ||
             !grow((void **)&r.checkpoints, &r.checkpoint_capacity, checkpoint_count, sizeof *r.checkpoints))
                                                           err = REPLAY_ERR_OUT_OF_MEMORY;

    if (err == REPLAY_OK) {
        for (u32 i = 0; i < input_count; ++i) {
            SimInput *in = &r.inputs[i];
            in->move_x    = (i8)get_u8(&rd);
            in->move_z    = (i8)get_u8(&rd);
            in->yaw_delta = (i16)get_u16(&rd);
            in->pitch_delta = (i16)get_u16(&rd);
            in->buttons   = get_u16(&rd);
            in->command     = get_u8(&rd);
            in->command_arg = get_u8(&rd);
            for (u32 j = 0; j < AETHRAN_SOURCE_MAX; ++j) in->aethran_source[j] = (char)get_u8(&rd);
        }
        for (u32 i = 0; i < checkpoint_count; ++i) r.checkpoints[i] = get_u64(&rd);
        r.input_count = input_count;
        r.checkpoint_count = checkpoint_count;
    }

    free(data);
    if (err != REPLAY_OK) {
        replay_free(&r);
        return err;
    }
    replay_free(out);
    *out = r;
    return REPLAY_OK;
}

/* ----------------------------------------------------------------- verify */

ReplayVerifyResult replay_verify(const Replay *r)
{
    ReplayVerifyResult result = { 0 };
    /* SimState is large; keep it off the stack. */
    SimState *sim = malloc(sizeof *sim);
    if (!sim) return result;

    sim_init_stage(sim, r->seed, (CampaignStage)r->campaign_stage);
    u32 next_checkpoint = 0;
    result.ok = true;

    for (u32 i = 0; i < r->input_count; ++i) {
        sim_step(sim, &r->inputs[i]);
        if (sim->tick % REPLAY_CHECKPOINT_INTERVAL == 0 && next_checkpoint < r->checkpoint_count) {
            if (sim_hash(sim) != r->checkpoints[next_checkpoint]) {
                result.ok = false;
                result.desync_tick = sim->tick;
                break;
            }
            next_checkpoint++;
        }
    }

    result.ticks = sim->tick;
    result.final_hash = sim_hash(sim);
    result.damage_dealt = sim->player.damage_dealt;
    if (result.ok && r->input_count > 0 && result.final_hash != r->final_hash) {
        result.ok = false;
        result.desync_tick = sim->tick;
    }
    free(sim);
    return result;
}
