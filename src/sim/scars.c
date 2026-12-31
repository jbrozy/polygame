/* scars.c - scars at work: birth, pulse, and what they do to a fight (scars.h). */
#include "scars.h"
#include "sim_internal.h"
#include "ladder.h"
#include "tuning.h"
#include "../world/scar.h"
#include "../world/sites.h"

void sim_add_scar(SimState *sim, u32 tier, Vec3fx at)
{
    WorldChange scar = { WORLD_CHANGE_SCAR, (u8)tier, at.x, at.z, WORLD_CHANGE_PENDING };
    if (sim->dungeon.active) {   /* the wound opens in the land above */
        Site above = world_site(sim->world_seed, sim->dungeon.cell_x, sim->dungeon.cell_z);
        scar.x = above.x;
        scar.z = above.z;
    }
    WorldChanges *c = &sim->changes;
    u32 i = 0;
    while (i < c->count && !(c->item[i].kind == WORLD_CHANGE_SCAR && c->item[i].subtype == scar.subtype)) ++i;
    if (i == WORLD_MAX_CHANGES) return;
    if (i == c->count) c->count++;
    c->item[i] = scar;
}

Corruption sim_scar_land(u32 tier)
{
    static const u8 LAND[LADDER_TIERS] = {
        CORRUPTION_BLIGHT, CORRUPTION_HEX,      /* Crypt Lord, Hollow King */
        CORRUPTION_BLIGHT, CORRUPTION_BLIGHT,   /* Drowned Wyrm, Rot Mother */
        CORRUPTION_HEX,    CORRUPTION_HEX,      /* Storm Crone, Elder Troll */
    };
    return tier < LADDER_TIERS ? (Corruption)LAND[tier] : CORRUPTION_NONE;
}

const WorldChange *sim_scar_at(const SimState *sim, Vec3fx pos)
{
    if (sim->dungeon.active) return NULL;
    for (u32 i = 0; i < sim->changes.count; ++i) {
        const WorldChange *c = &sim->changes.item[i];
        if (c->kind != WORLD_CHANGE_SCAR) continue;
        fx grown = scar_growth(c, sim->tick);
        if (grown == 0 || sim_distance_xz(pos, v3fx(c->x, 0, c->z)) > fx_mul(SCAR_RADIUS + FX_INT(8), grown)) continue;
        if (scar_area(sim->world_seed, c, pos.x, pos.z) >= TUNE_SCAR_EDGE) return c;
    }
    return NULL;
}

u32 sim_stage_at(const SimState *sim, Vec3fx pos)
{
    return sim->world_stage + (sim_scar_at(sim, pos) ? TUNE_SCAR_STAGES : 0u);
}

/* Is `e` standing on a vein the pulse runs through in this tick? */
static bool pulse_reaches(const SimState *sim, const WorldChange *scar, const Entity *e, fx from, fx to)
{
    fx path;
    if (!sim_is_alive_target(e) || e->health <= 0) return false;
    if (!scar_vein_at(sim->world_seed, scar, e->pos.x, e->pos.z, 0, &path) || path <= from || path > to) return false;
    return e->pos.y <= sim_ground_at(sim, e->pos.x, e->pos.z) + TUNE_SCAR_PULSE_HEIGHT;
}

static void burn_mage(SimState *sim, u32 tier, Entity *mage)
{
    sim_apply_damage(sim, mage, (Hit){
        .amount = PG_MAX(mage->max_health * TUNE_SCAR_PULSE_DAMAGE / 100, 1),
        .team = TEAM_MONSTER,
        .type = (u8)corruption_def(sim_scar_land(tier))->damage_type,
        .flags = HIT_SECONDARY | HIT_BURN,
    });
}

static void run_pulse(SimState *sim, const WorldChange *scar, fx from, fx to)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_PLAYER) {
            if (!pulse_reaches(sim, scar, e, from, to)) continue;
            sim_select_player(sim, e->seat);
            burn_mage(sim, scar->subtype, e);
        } else if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && !mob_def((MobKind)e->mob_kind)->boss) {
            if (pulse_reaches(sim, scar, e, from, to)) e->surge_ticks = TUNE_SCAR_SURGE_TICKS;
        }
    }
    sim_select_player(sim, 0);
}

void sim_update_scars(SimState *sim)
{
    if (sim->changes.count == 0 || sim->dungeon.active) return;
    for (u32 i = 0; i < sim->entity_count; ++i)
        if (sim->entities[i].surge_ticks > 0) sim->entities[i].surge_ticks--;

    for (u32 i = 0; i < sim->changes.count; ++i) {
        WorldChange *c = &sim->changes.item[i];
        if (c->kind != WORLD_CHANGE_SCAR) continue;
        Vec3fx heart = v3fx(c->x, 0, c->z);
        if (c->since == WORLD_CHANGE_PENDING) {
            c->since = sim->tick;
            heart.y = sim_ground_at(sim, c->x, c->z);
            sim_push_event(sim, SIM_EVENT_SCAR, heart, c->subtype);
            sim_last_event(sim)->seat = SIM_SEAT_ALL;
            continue;
        }
        fx to = scar_pulse(c, sim->tick);
        if (to < 0 || sim_party_distance(sim, heart) > SCAR_RADIUS + FX_INT(20)) continue;   /* nobody near */
        if (to == 0) {
            heart.y = sim_ground_at(sim, c->x, c->z);
            sim_push_event(sim, SIM_EVENT_SCAR_PULSE, heart, c->subtype);
            sim_last_event(sim)->seat = SIM_SEAT_ALL;
            continue;
        }
        run_pulse(sim, c, scar_pulse(c, sim->tick - 1u), to);
    }
}
