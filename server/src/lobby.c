#include "lobby.h"

#include <stdlib.h>
#include <string.h>

void lobby_init(Lobby *l, const char *code, u64 seed, u8 stage, u32 max_players, bool open)
{
    memset(l, 0, sizeof *l);
    l->used = true;
    l->open = open;
    memcpy(l->code, code, NET_CODE_LEN);
    l->seed = seed;
    l->stage = stage;
    l->max_players = PG_CLAMP(max_players, 1u, NET_MAX_PLAYERS);
}

void lobby_free(Lobby *l)
{
    free(l->history);
    memset(l, 0, sizeof *l);
}

/* ----------------------------------------------------------------- seats */

bool lobby_owns_seat(const Lobby *l, u32 seat, const u8 key_hash[SHA256_BYTES])
{
    return memcmp(l->seats[seat].key_hash, key_hash, SHA256_BYTES) == 0;
}

i32 lobby_join(Lobby *l, u32 client, const char *name, const u8 key_hash[SHA256_BYTES])
{
    if (l->running) {
        i32 seat = -1;
        for (u32 i = 0; i < l->seat_count; ++i) {
            if (l->seats[i].client != LOBBY_NO_CLIENT || !lobby_owns_seat(l, i, key_hash)) continue;
            /* two windows on one PC share a key: the name tells them apart */
            bool named = strcmp(l->seats[i].name, name) == 0;
            if (seat < 0 || named) seat = (i32)i;
            if (named) break;
        }
        if (seat < 0) return -1;
        Seat *s = &l->seats[seat];
        s->client = client;
        s->queued = 0;
        s->sent_tick = 0;
        s->sent_bytes = 0;
        l->empty_ticks = 0;
        return seat;
    }
    if (l->seat_count >= l->max_players) return -1;
    Seat *s = &l->seats[l->seat_count];
    memset(s, 0, sizeof *s);
    s->client = client;
    strncpy(s->name, name, NET_NAME_MAX);
    memcpy(s->key_hash, key_hash, SHA256_BYTES);
    return (i32)l->seat_count++;
}

void lobby_drop(Lobby *l, u32 seat)
{
    if (l->running) {
        l->seats[seat].client = LOBBY_NO_CLIENT;
        l->seats[seat].queued = 0;
        return;
    }
    l->seat_count--;
    memmove(&l->seats[seat], &l->seats[seat + 1], (l->seat_count - seat) * sizeof l->seats[0]);
}

u32 lobby_connected(const Lobby *l)
{
    u32 n = 0;
    for (u32 i = 0; i < l->seat_count; ++i) n += l->seats[i].client != LOBBY_NO_CLIENT;
    return n;
}

bool lobby_can_start(const Lobby *l)
{
    if (l->running || l->seat_count == 0) return false;
    for (u32 i = 1; i < l->seat_count; ++i)   /* the host agrees by starting */
        if (!l->seats[i].ready) return false;
    return true;
}

/* ---------------------------------------------------------------- inputs */

static i16 add_turn(i16 a, i16 b) { return (i16)PG_CLAMP((i32)a + b, INT16_MIN, INT16_MAX); }

/* Two inputs become one without losing a turn, a tap or a command. */
static bool merge_inputs(SimInput *first, const SimInput *second)
{
    if (first->command != CMD_NONE && second->command != CMD_NONE) return false;
    SimInput m = *second;
    m.yaw_delta = add_turn(first->yaw_delta, second->yaw_delta);
    m.pitch_delta = add_turn(first->pitch_delta, second->pitch_delta);
    m.buttons = (u16)(first->buttons | second->buttons);
    if (first->command != CMD_NONE) {
        m.command = first->command;
        m.command_arg = first->command_arg;
        memcpy(m.aethran_source, first->aethran_source, sizeof m.aethran_source);
    }
    *first = m;
    return true;
}

void lobby_push_input(Lobby *l, u32 seat, const SimInput *in)
{
    Seat *s = &l->seats[seat];
    SimInput clean = *in;
    if (clean.command == CMD_DEBUG) { clean.command = CMD_NONE; clean.command_arg = 0; }
    if (s->queued < SEAT_QUEUE) s->queue[s->queued++] = clean;
    /* Full: only a client far off the clock gets here. If both carry a
     * command the new one is lost, which keeps the order of the others. */
    else merge_inputs(&s->queue[SEAT_QUEUE - 1], &clean);
}

static void drop_front(Seat *s)
{
    s->queued--;
    memmove(&s->queue[0], &s->queue[1], s->queued * sizeof s->queue[0]);
}

static SimInput take_input(Seat *s)
{
    if (s->queued == 0) {
        /* Late: run on, but do not turn or repeat a command. */
        SimInput held = { 0 };
        if (++s->starved <= SEAT_HOLD_TICKS && s->client != LOBBY_NO_CLIENT) {
            held.move_x = s->last.move_x;
            held.move_z = s->last.move_z;
            held.buttons = s->last.buttons;
        }
        return held;
    }
    if (s->queued > SEAT_QUEUE_TARGET) {
        SimInput both = s->queue[0];
        if (merge_inputs(&both, &s->queue[1])) {
            drop_front(s);
            s->queue[0] = both;
        }
    }
    SimInput in = s->queue[0];
    drop_front(s);
    s->last = in;
    s->starved = 0;
    return in;
}

/* --------------------------------------------------------------- history
 * Per tick: u16 size, then one encoded input per seat. */

static bool reserve_history(Lobby *l, size_t extra, size_t *budget)
{
    if (l->history_size + extra <= l->history_capacity) return true;
    size_t grow = PG_MAX(l->history_capacity, (size_t)64u * 1024u);
    if (grow > *budget) return false;
    u8 *p = realloc(l->history, l->history_capacity + grow);
    if (!p) return false;
    l->history = p;
    l->history_capacity += grow;
    *budget -= grow;
    return true;
}

bool lobby_tick(Lobby *l, size_t *history_budget)
{
    if (!reserve_history(l, 2u + NET_MAX_PLAYERS * NET_INPUT_MAX_BYTES, history_budget)) return false;
    u8 *record = l->history + l->history_size;
    u32 size = 0;
    for (u32 i = 0; i < l->seat_count; ++i) {
        SimInput in = take_input(&l->seats[i]);
        size += net_encode_input(record + 2 + size, &in);
    }
    record[0] = (u8)size;
    record[1] = (u8)(size >> 8);
    l->history_size += 2u + size;
    l->tick++;
    l->empty_ticks = lobby_connected(l) ? 0 : l->empty_ticks + 1u;
    return true;
}

bool lobby_next_ticks(Lobby *l, u32 seat, NetWriter *w)
{
    Seat *s = &l->seats[seat];
    if (s->sent_tick >= l->tick) return false;
    net_begin(w, NET_S_TICKS);
    net_put_u32(w, s->sent_tick);
    u32 count_at = w->len, count = 0;
    net_put_u8(w, 0);
    while (s->sent_tick < l->tick && count < 255u) {
        const u8 *record = l->history + s->sent_bytes;
        u32 size = (u32)record[0] | ((u32)record[1] << 8);
        if (w->len + size > sizeof w->data) break;
        net_put_bytes(w, record + 2, size);
        s->sent_bytes += 2u + size;
        s->sent_tick++;
        count++;
    }
    w->data[count_at] = (u8)count;
    return true;
}

bool lobby_check_hash(Lobby *l, u32 tick, u64 hash)
{
    if (tick == 0 || tick > l->tick || tick % NET_HASH_INTERVAL != 0) return true;
    Checkpoint *c = &l->checkpoints[tick / NET_HASH_INTERVAL % LOBBY_HASHES];
    if (tick > c->tick) *c = (Checkpoint){ tick, hash };
    return tick < c->tick || c->hash == hash;   /* older ones are forgotten */
}
