/* party.c - seats, and what mages do for each other (party.h). */
#include "party.h"
#include "sim_internal.h"
#include "crafting.h"

/* ------------------------------------------------------------------ seats */

static PlayerSeat *parked(SimState *sim, u32 seat) { return &sim->parked[seat]; }

void sim_select_player(SimState *sim, u32 seat)
{
    if (seat == sim->active_player || seat >= sim->player_count) return;
    PlayerSeat *out = parked(sim, sim->active_player), *in = parked(sim, seat);
    out->state           = sim->player;
    out->camera_yaw      = sim->camera_yaw;
    out->camera_pitch    = sim->camera_pitch;
    out->camera_shoulder = sim->camera_shoulder;
    sim->player          = in->state;
    sim->camera_yaw      = in->camera_yaw;
    sim->camera_pitch    = in->camera_pitch;
    sim->camera_shoulder = in->camera_shoulder;
    sim->active_player   = seat;
}

const PlayerState *sim_seat(const SimState *sim, u32 seat)
{
    return seat == sim->active_player ? &sim->player : &sim->parked[seat].state;
}

PlayerState *sim_seat_mut(SimState *sim, u32 seat) { return (PlayerState *)sim_seat(sim, seat); }

PlayerSeatView sim_seat_view(const SimState *sim, u32 seat)
{
    if (seat == sim->active_player)
        return (PlayerSeatView){ sim->camera_yaw, sim->camera_pitch, sim->camera_shoulder };
    const PlayerSeat *p = &sim->parked[seat];
    return (PlayerSeatView){ p->camera_yaw, p->camera_pitch, p->camera_shoulder };
}

/* ------------------------------------------------------------- who is near */

bool sim_seat_alive(const SimState *sim, u32 seat) { return sim->entities[seat].health > 0; }

bool sim_party_alive(const SimState *sim)
{
    for (u32 s = 0; s < sim->player_count; ++s) if (sim_seat_alive(sim, s)) return true;
    return false;
}

/* The nearest mage still standing, or the nearest body when none is. */
static u32 nearest_seat(const SimState *sim, Vec3fx at, fx *out_distance)
{
    bool any = sim_party_alive(sim);
    u32 best = 0;
    fx best_dist = INT32_MAX;
    for (u32 s = 0; s < sim->player_count; ++s) {
        if (any && !sim_seat_alive(sim, s)) continue;
        fx d = sim_distance_xz(sim->entities[s].pos, at);
        if (d < best_dist) { best_dist = d; best = s; }
    }
    if (out_distance) *out_distance = best_dist;
    return best;
}

fx sim_party_distance(const SimState *sim, Vec3fx at)
{
    fx d;
    nearest_seat(sim, at, &d);
    return d;
}

void sim_select_nearest(SimState *sim, Vec3fx at)
{
    if (sim->player_count > 1) sim_select_player(sim, nearest_seat(sim, at, NULL));
}

/* Spawns and events happen around one mage at a time. Which one follows from
 * the tick, mixed so that it does not fall in step with any interval. */
void sim_select_someone(SimState *sim)
{
    if (sim->player_count <= 1) return;
    u32 standing = 0;
    for (u32 s = 0; s < sim->player_count; ++s) standing += sim_seat_alive(sim, s);
    if (standing == 0) return;
    u32 pick = ((sim->tick * 2654435761u) >> 16) % standing;
    for (u32 s = 0; s < sim->player_count; ++s)
        if (sim_seat_alive(sim, s) && pick-- == 0) { sim_select_player(sim, s); return; }
}

/* ---------------------------------------------------------------- together */

void sim_share_gold(SimState *sim, Vec3fx at, u32 gold)
{
    for (u32 s = 0; s < sim->player_count; ++s) {
        PlayerState *ps = sim_seat_mut(sim, s);
        if (ps->gold != UINT32_MAX) ps->gold += gold + gold * accessory_effects(ps->accessories).more_gold / 100u;
    }
    sim_push_event(sim, SIM_EVENT_GOLD, at, (i32)gold);
    sim_last_event(sim)->seat = SIM_SEAT_ALL;
}

/* Stairs change the scene for everyone, so they wait for the others, but not
 * for ever: one mage standing about must not lock the rest out. */
bool sim_party_gathered(SimState *sim, Vec3fx at)
{
    bool all = true;
    for (u32 s = 0; s < sim->player_count; ++s)
        if (sim_seat_alive(sim, s) && sim_distance_xz(sim->entities[s].pos, at) > PARTY_GATHER_RADIUS) all = false;
    return all || ++sim->gather_ticks >= PARTY_GATHER_TICKS;
}

bool sim_party_waiting(const SimState *sim) { return sim->gather_ticks > 0; }

void sim_update_fallen(SimState *sim)
{
    if (sim->player_count <= 1 || !sim_party_alive(sim)) return;
    for (u32 s = 0; s < sim->player_count; ++s) {
        PlayerState *ps = sim_seat_mut(sim, s);
        Entity *body = &sim->entities[s];
        if (body->health > 0) { ps->revive_ticks = 0; continue; }
        if (sim_party_distance(sim, body->pos) > PARTY_REVIVE_REACH) { ps->revive_ticks = 0; continue; }
        if (++ps->revive_ticks < PARTY_REVIVE_TICKS) continue;
        ps->revive_ticks = 0;
        body->health = PG_MAX(body->max_health * PARTY_REVIVE_HEALTH / 100, 1);
        body->flags |= ENTITY_FLAG_DAMAGEABLE;
        sim_push_event_flags(sim, SIM_EVENT_HEAL, body->pos, body->health, SIM_EVENT_FLAG_REVIVED);
        sim_last_event(sim)->seat = (u8)s;
    }
}
