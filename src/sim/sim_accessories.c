/* sim_accessories.c - the rules of worn accessories that act on their own:
 * on a blow taken, a kill, a dash. The rest is a line where it belongs
 * (jumping and climbing in sim.c, materials in crafting.c). */
#include "sim_internal.h"
#include "crafting.h"
#include "tuning.h"

/* What the primary spell deals, so that these rules keep up with a build. */
static i32 primary_hit(const SimState *sim, u32 percent)
{
    ModifierList mods;
    character_modifiers(sim, &mods);
    i32 hit = character_slot_stats(sim, &mods, 0).hit_damage;
    return PG_MAX((i32)((i64)PG_MAX(hit, 10) * percent / 100), 1);
}

static Hit accessory_hit(const SimState *sim, i32 amount, DamageType type)
{
    return (Hit){ .amount = amount, .team = TEAM_PLAYER, .type = (u8)type, .flags = HIT_SECONDARY, .seat = (u8)sim->active_player };
}

static bool is_foe(const Entity *e) { return sim_is_hostile(TEAM_PLAYER, e) && e->kind == ENTITY_MOB; }

void sim_accessory_struck(SimState *sim, Entity *mage, i32 amount)
{
    PlayerState *ps = &sim->player;
    const AccessoryEffects worn = accessory_effects(ps->accessories);
    const bool storm = worn.storm > 0 && ps->storm_ticks == 0;
    if (!worn.thorns && !storm) return;

    const Vec3fx at = mage->pos;
    const Hit thorns = accessory_hit(sim, PG_MAX(amount * worn.thorns / 100, 1), DAMAGE_PHYSICAL);
    const Hit bolt   = accessory_hit(sim, storm ? primary_hit(sim, worn.storm) : 0, DAMAGE_LIGHTNING);
    const u32 count  = sim->entity_count;   /* what falls now leaves loot behind at the end of the list */
    bool struck = false, torn = false;
    for (u32 i = 0; i < count; ++i) {
        Entity *e = &sim->entities[i];
        if (!is_foe(e)) continue;
        const fx gap = sim_distance_xz(e->pos, at) - e->radius;
        if (storm && gap <= ACCESSORY_STORM_RADIUS) {
            sim_push_arc(sim, at, e->pos, DAMAGE_LIGHTNING);
            sim_apply_damage(sim, e, bolt);
            struck = true;
        }
        if (worn.thorns && gap <= ACCESSORY_THORNS_RADIUS && is_foe(e)) {
            sim_apply_damage(sim, e, thorns);
            torn = true;
        }
    }
    if (torn) sim_push_event(sim, SIM_EVENT_ACCESSORY, at, ACCESSORY_BRAMBLE_BAND);
    if (!struck) return;
    ps->storm_ticks = ACCESSORY_STORM_TICKS;
    sim_push_event(sim, SIM_EVENT_ACCESSORY, at, ACCESSORY_BOTTLED_STORM);
}

bool sim_accessory_deadly(SimState *sim, Entity *mage)
{
    PlayerState *ps = &sim->player;
    const u32 left = accessory_effects(ps->accessories).last_breath;
    if (!left || ps->breath_ticks > 0) return false;
    ps->breath_ticks = ACCESSORY_BREATH_TICKS;
    mage->health = PG_MAX(mage->max_health * (i32)left / 100, 1);
    sim_push_event(sim, SIM_EVENT_ACCESSORY, mage->pos, ACCESSORY_LAST_BREATH);
    return true;
}

void sim_accessory_kill(SimState *sim)
{
    const i32 percent = accessory_effects(sim->player.accessories).kill_heal;
    Entity *mage = &sim->entities[sim->player.entity_index];
    if (!percent || mage->health <= 0 || mage->health >= mage->max_health) return;
    const i32 heal = PG_MIN(PG_MAX(mage->max_health * percent / 100, 1), mage->max_health - mage->health);
    mage->health += heal;
    sim_push_event(sim, SIM_EVENT_HEAL, mage->pos, heal);
}

/* A foe is hit on the tick the dash first reaches it, so once per dash. */
void sim_accessory_dash(SimState *sim)
{
    const u32 percent = accessory_effects(sim->player.accessories).trample;
    if (!percent) return;
    const Entity *mage = sim_player(sim);
    const Vec3fx now = v3fx_add(mage->pos, mage->vel), before = mage->pos;
    const Hit hit = accessory_hit(sim, primary_hit(sim, percent), DAMAGE_PHYSICAL);
    const bool first = sim->player.dash_started != 0;
    const u32 count = sim->entity_count;
    for (u32 i = 0; i < count; ++i) {
        Entity *e = &sim->entities[i];
        if (!is_foe(e) || fx_abs(e->pos.y - now.y) > FX_INT(2)) continue;
        const fx reach = e->radius + TUNE_PLAYER_RADIUS + FX_RATIO(5, 10);
        if (sim_distance_xz(e->pos, now) > reach || (!first && sim_distance_xz(e->pos, before) <= reach)) continue;
        sim_push_event(sim, SIM_EVENT_ACCESSORY, e->pos, ACCESSORY_RAMMING_TUSK);
        sim_apply_damage(sim, e, hit);
    }
}
