/* sim_mobs.c - creatures: the monster spawner, one AI for monsters and
 * minions alike, deaths and corpses.
 *
 * The AI is a four-state machine (sim.h, MobAiState). Every attack has a
 * windup that the renderer shows, and the hit only lands if the target is
 * still in reach when it ends, so a well-timed dash always gets out. All
 * monster decisions draw from sim->spawn_rng; loot rolls use sim->rng like
 * every other drop.
 */
#include <stdlib.h>

#include "sim_internal.h"
#include "spell_pages.h"
#include "crafting.h"
#include "tuning.h"
#include "ladder.h"
#include "../world/world.h"

static i32 scale_percent(i32 value, u32 years, i32 percent_per_year)
{
    return value + (i32)((i64)value * percent_per_year * (i64)years / 100);
}

static void encounter_remove_mob(SimState *sim, Entity *mob, bool killed);

Entity *sim_spawn_mob(SimState *sim, MobKind kind, Team team, Vec3fx pos)
{
    const MobDef *d = mob_def(kind);
    pos.y = sim_ground_at(sim, pos.x, pos.z);
    if (!sim->dungeon.active && kind != MOB_WATER_SNAKE) plots_deck(sim->world_seed, pos.x, pos.z, &pos.y);   /* on a bridge, not below it */
    Entity *m = sim_spawn_entity(sim, ENTITY_MOB, pos);
    if (!m) return NULL;

    u32 years = age_years_lived(sim->tick);
    m->flags      = ENTITY_FLAG_SOLID | ENTITY_FLAG_DAMAGEABLE;
    m->team       = (u8)team;
    m->mob_kind   = (u8)kind;
    m->radius     = d->radius;
    m->height     = d->height;
    m->max_health = scale_percent(d->health, years, TUNE_MOB_HEALTH_PERCENT_PER_YEAR);
    m->health     = m->max_health;
    m->damage     = scale_percent(d->damage, years, TUNE_MOB_DAMAGE_PERCENT_PER_YEAR);
    if (team == TEAM_MONSTER) {   /* the world stage hardens all that hunts the mage (ladder.h) */
        u32 stage = sim_stage_at(sim, pos);
        m->max_health = (i32)((i64)m->max_health * ladder_health_percent(stage) / 100);
        m->max_health = (i32)((i64)m->max_health * (100 + PARTY_HEALTH_PER_MAGE * ((i64)sim->player_count - 1)) / 100);
        m->health     = m->max_health;
        m->damage     = (i32)((i64)m->damage * ladder_damage_percent(stage) / 100);
    }
    m->damage_type = (u8)d->damage_type;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t) m->resist[t] = d->resist[t];
    m->ai_state   = AI_IDLE;
    return m;
}

void sim_corrupt_mob(Entity *m, Corruption land)
{
    if (land == CORRUPTION_NONE) return;
    const CorruptionDef *c = corruption_def(land);
    m->corruption  = (u8)land;
    m->damage_type = (u8)c->damage_type;
    m->max_health  = m->max_health * c->health_percent / 100;
    m->health      = m->max_health;
    m->damage      = m->damage * c->damage_percent / 100;
    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t)
        m->resist[t] = (i8)PG_CLAMP(m->resist[t] + c->resist[t], -100, MOB_RESIST_MAX);
}

/* What a slain monster means for the active mage's run. Every mage of the
 * party gets it, whoever struck the last blow. */
static void credit_kill(SimState *sim, const Entity *mob, Vec3fx at)
{
    const MobDef *d = mob_def((MobKind)mob->mob_kind);
    MobKind kind = (MobKind)mob->mob_kind;
    u8 elite = mob->elite;
    if (mob->damage_type < DAMAGE_TYPE_COUNT)
        sim->player.essence[mob->damage_type] += (elite || d->boss) ? 5u : 1u;
    if ((u32)kind < MOB_KIND_COUNT)
        sim->player.genes[kind] += (elite || d->boss) ? 3u : 1u;
    sim_ease_dread(sim, d->boss ? (u32)DREAD_FULL : elite ? 3u * TUNE_DREAD_KILL : TUNE_DREAD_KILL);
    if (elite) {
        sim->player.elites_slain++;
        sim->player.discoveries |= DISC_ELITE;
    }
    sim_pages_on_kill(sim, mob);   /* before the ladder moves on: is it this boss's turn? */
    if (kind == MOB_CRYPT_LORD) {
        sim->player.crypt_lords_slain++;
        if (sim->player.sigils < TUNE_SIGILS_REQUIRED && !sim->player.campaign_won) {
            static const PerkId MEMORIES[TUNE_SIGILS_REQUIRED] = { PERK_VITALITY, PERK_HASTE, PERK_LEECH };
            sim->player.sigils++;
            sim->player.discoveries |= DISC_SIGIL;
            PerkId memory = MEMORIES[sim->player.sigils - 1u];
            if (!(sim->player.perks_mask & (1u << memory))) {
                sim->player.perks_mask |= 1u << memory;
                sim_push_event(sim, SIM_EVENT_PERK, at, (i32)memory);
            }
            sim_push_event(sim, SIM_EVENT_SIGIL, at, (i32)sim->player.sigils);
        }
    }
    /* The Hollow King no longer ends the run: he is a rung of the ladder,
     * and the ladder's last boss decides victory (ladder.c). */
    if (kind == MOB_HOLLOW_KING) sim->player.discoveries |= DISC_VICTORY;
    if (kind == MOB_WATER_SNAKE && sim->campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM && !sim->player.campaign_won) {
        sim->player.campaign_won = 1;
        sim->player.discoveries |= DISC_VICTORY;
        sim_push_event(sim, SIM_EVENT_VICTORY, at, MOB_WATER_SNAKE);
    }
    sim_bounty_on_kill(sim, mob);
}

void sim_kill_mob(SimState *sim, Entity *mob)
{
    if (mob->flags & ENTITY_FLAG_REMOVE) return;
    mob->flags |= ENTITY_FLAG_REMOVE;
    mob->health = 0;
    sim_push_event(sim, SIM_EVENT_MOB_DEATH, mob->pos, mob->mob_kind);
    if (mob->team != TEAM_MONSTER) return;  /* minions crumble to dust */

    sim->player.kills++;
    const MobDef *d = mob_def((MobKind)mob->mob_kind);
    Vec3fx at = mob->pos;
    const u32 mob_id = mob->id;
    MobKind kind = (MobKind)mob->mob_kind;
    i32 max_health = mob->max_health;
    u8 corruption = mob->corruption;
    u8 elite = mob->elite;
    fx radius = mob->radius;
    Angle yaw = mob->yaw;

    encounter_remove_mob(sim, mob, true);
    u32 slayer = sim->active_player;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        credit_kill(sim, mob, at);
    }
    sim_select_player(sim, slayer);
    const CorruptionDef *land = corruption_def((Corruption)corruption);
    u32 loot_percent = d->loot_percent + land->loot_bonus_percent + (elite ? 25u : 0u);
    u32 rune_percent = d->rune_percent + land->rune_bonus_percent + (elite ? 15u : 0u);
    /* Materials are what hunting is for. Finished gear is a lucky find on an
     * ordinary monster and never armor; a boss has everything. */
    sim_drop_materials(sim, kind, (Corruption)corruption, elite, at);
    if (d->boss) sim_drop_loot(sim, at, PG_MIN(loot_percent, 100u));
    else         sim_drop_trinket(sim, at, PG_MIN(loot_percent, 100u) * TUNE_TRINKET_PERCENT / 100u);
    sim_drop_spell_rune(sim, at, PG_MIN(rune_percent, 100u));

    /* gold goes straight into the purse: no walking back for coins */
    u32 gold = (u32)scale_percent(d->gold, age_years_lived(sim->tick), TUNE_GOLD_PERCENT_PER_YEAR) * land->gold_percent / 100u;
    gold = gold * ladder_gold_percent(sim_stage_at(sim, at)) / 100u;
    if (elite) gold += gold * (elite == ELITE_RARE ? 3u : 1u) / 2u;
    if (gold > 0) sim_share_gold(sim, at, gold);
    if (d->boss) sim_boss_slain(sim, at);
    sim_keeper_slain(sim, mob_id, at);
    if (d->boss) ladder_on_boss_slain(sim, kind, at);
    sim_elite_on_death(sim, mob, at);
    Entity *corpse = sim_spawn_entity(sim, ENTITY_CORPSE, at);
    if (!corpse) return;
    corpse->mob_kind    = (u8)kind;
    corpse->max_health  = max_health;   /* Corpse Explosion feeds on it */
    corpse->radius      = radius;
    corpse->yaw         = yaw;
    corpse->corruption  = corruption;
    corpse->elite       = elite;
    corpse->timer_ticks = TUNE_CORPSE_LIFETIME_TICKS;
}

void sim_update_corpse(Entity *corpse)
{
    if (corpse->timer_ticks == 0 || --corpse->timer_ticks == 0) corpse->flags |= ENTITY_FLAG_REMOVE;
}

/* ----------------------------------------------------------------- spawner */

static u32 count_monsters(const SimState *sim)
{
    u32 n = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        n += e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && !(e->flags & ENTITY_FLAG_REMOVE);
    }
    return n;
}

/* Monsters alive at once. Companions bring more of them. */
static u32 monster_cap(const SimState *sim, u32 years)
{
    u32 cap = PG_MIN(TUNE_SPAWN_CAP_BASE + TUNE_SPAWN_CAP_PER_YEAR * years, TUNE_SPAWN_CAP_MAX) + ladder_spawn_cap_bonus(sim->world_stage);
    return cap + cap * PARTY_CAP_PER_MAGE * (sim->player_count - 1u) / 100u;
}

/* Weighted pick among the kinds that live in this land and are old enough
 * to appear. Every land has a kind for year 0, so the total is never 0. */
static MobKind pick_mob_kind(Rng *rng, u32 years, Corruption land, u32 stage)
{
    i32 total = 0;
    for (int k = 1; k < MOB_KIND_COUNT; ++k) {
        const MobDef *d = mob_def((MobKind)k);
        if (years >= d->min_years_lived && stage >= d->min_world_stage) total += d->spawn_weight[land];
    }
    i32 roll = rng_range(rng, 0, total - 1);
    for (int k = 1; k < MOB_KIND_COUNT; ++k) {
        const MobDef *d = mob_def((MobKind)k);
        if (years < d->min_years_lived || stage < d->min_world_stage) continue;
        if (roll < d->spawn_weight[land]) return (MobKind)k;
        roll -= d->spawn_weight[land];
    }
    return MOB_GHOUL;
}

/* The land a pack is born in: corrupted only well inside a region's edge,
 * and everywhere inside a boss's scar. */
Corruption sim_land_kind(const SimState *sim, Vec3fx pos)
{
    const WorldChange *scar = sim_scar_at(sim, pos);
    if (scar) return sim_scar_land(scar->subtype);
    CorruptionSample c = world_corruption(sim->world_seed, pos.x, pos.z);
    i32 pct = 100 + (i32)age_years_lived(sim->tick) * 8 + (sim->corruption_surge_ticks > 0 ? 35 : 0);
    pct += ladder_corruption_bonus(sim->world_stage);   /* later stages: the corruption bleeds */
    if (pct > 180 + ladder_corruption_bonus(sim->world_stage)) pct = 180 + ladder_corruption_bonus(sim->world_stage);
    fx strength = fx_mul(c.strength, FX_INT(pct) / 100);
    return strength >= TUNE_CORRUPT_PACK_STRENGTH ? (Corruption)c.kind : CORRUPTION_NONE;
}

/* -------------------------------------------------------- hunting grounds */

static const EncounterRecord *find_encounter_record_const(const SimState *sim, i32 cell_x, i32 cell_z)
{
    u32 n = PG_MIN(sim->encounter_record_count, SIM_MAX_ENCOUNTER_RECORDS);
    for (u32 i = 0; i < n; ++i) {
        u32 index = (sim->encounter_record_count - 1u - i) % SIM_MAX_ENCOUNTER_RECORDS;
        const EncounterRecord *r = &sim->encounter_records[index];
        if (r->cell_x == cell_x && r->cell_z == cell_z) return r;
    }
    return NULL;
}

u8 sim_encounter_state(const SimState *sim, i32 cell_x, i32 cell_z)
{
    const EncounterRecord *r = find_encounter_record_const(sim, cell_x, cell_z);
    return r ? r->state : ENCOUNTER_STATE_NONE;
}

static EncounterRecord *find_encounter_record(SimState *sim, i32 cell_x, i32 cell_z)
{
    return (EncounterRecord *)find_encounter_record_const(sim, cell_x, cell_z);
}

static EncounterRecord *encounter_record_for_spawn(SimState *sim, i32 cell_x, i32 cell_z)
{
    EncounterRecord *r = find_encounter_record(sim, cell_x, cell_z);
    if (r) return r;
    r = &sim->encounter_records[sim->encounter_record_count++ % SIM_MAX_ENCOUNTER_RECORDS];
    *r = (EncounterRecord){ cell_x, cell_z, ENCOUNTER_STATE_NONE, WORLD_ENCOUNTER_NONE, { 0 } };
    return r;
}

static bool encounter_has_survivors(const SimState *sim, i32 cell_x, i32 cell_z, const Entity *except)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e == except || e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || !e->encounter_active) continue;
        if (e->encounter_x != cell_x || e->encounter_z != cell_z) continue;
        if (sim_is_alive_target(e)) return true;
    }
    return false;
}

/* The last removal either clears the ground (a kill) or makes it available
 * again (a despawn/abandoned fight). No reward is given for walking away. */
static void encounter_remove_mob(SimState *sim, Entity *mob, bool killed)
{
    if (!mob->encounter_active) return;
    EncounterRecord *r = find_encounter_record(sim, mob->encounter_x, mob->encounter_z);
    if (!r || r->state != ENCOUNTER_STATE_ACTIVE) return;
    if (encounter_has_survivors(sim, mob->encounter_x, mob->encounter_z, mob)) return;
    if (!killed) {
        r->state = ENCOUNTER_STATE_NONE;
        r->kind = WORLD_ENCOUNTER_NONE;
        return;
    }

    u8 kind = r->kind;
    r->state = ENCOUNTER_STATE_CLEARED;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_seat_mut(sim, seat)->grounds_cleared++;
        sim_seat_mut(sim, seat)->discoveries |= DISC_GROUND;
    }
    sim_push_event(sim, SIM_EVENT_ENCOUNTER_CLEARED, mob->pos, (i32)kind);
    u32 bonus = kind == WORLD_ENCOUNTER_ELITE ? 80u : 30u;
    sim_share_gold(sim, mob->pos, bonus);
    if (kind == WORLD_ENCOUNTER_ELITE) sim_drop_spell_rune(sim, mob->pos, 100u);
}

static void encounter_reconcile(SimState *sim)
{
    u32 n = PG_MIN(sim->encounter_record_count, SIM_MAX_ENCOUNTER_RECORDS);
    for (u32 i = 0; i < n; ++i) {
        EncounterRecord *r = &sim->encounter_records[i];
        if (r->state != ENCOUNTER_STATE_ACTIVE) continue;
        if (!encounter_has_survivors(sim, r->cell_x, r->cell_z, NULL)) {
            r->state = ENCOUNTER_STATE_NONE;
            r->kind = WORLD_ENCOUNTER_NONE;
        }
    }
}

static bool spawn_encounter(SimState *sim, const WorldEncounter *w)
{
    EncounterRecord *existing = find_encounter_record(sim, w->cell_x, w->cell_z);
    if (existing && existing->state != ENCOUNTER_STATE_NONE) return false;

    u32 years = age_years_lived(sim->tick);
    u32 cap = monster_cap(sim, years);
    u32 alive = count_monsters(sim);
    if (alive >= cap) return false;
    u32 room = cap - alive;
    Rng *rng = &sim->spawn_rng;
    Vec3fx centre = v3fx(w->x, 0, w->z);
    Corruption land = sim_land_kind(sim, centre);
    u32 wanted = w->kind == WORLD_ENCOUNTER_ELITE ? 4u : (u32)rng_range(rng, 3, 5);
    u32 pack = PG_MIN(wanted, room);
    u32 spawned = 0;
    sim_select_nearest(sim, centre);   /* they go for the mage who woke them */

    for (u32 k = 0; k < pack; ++k) {
        MobKind kind = pick_mob_kind(rng, years, land, sim_stage_at(sim, centre));
        Angle a = (Angle)rng_range(rng, 0, ANGLE_FULL_TURN - 1);
        fx dist = FX_INT(3) + rng_range(rng, 0, FX_INT(3));
        Vec3fx at = v3fx_add(centre, v3fx_scale(sim_forward(a), dist));
        world_resolve_circle(sim->world_seed, &at, NULL, mob_def(kind)->radius);
        Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
        if (!m) continue;
        sim_corrupt_mob(m, land);
        bool elite = w->kind == WORLD_ENCOUNTER_ELITE && spawned == 0;
        m->encounter_active = 1;
        m->encounter_x = w->cell_x;
        m->encounter_z = w->cell_z;
        if (elite) sim_make_elite(sim, m, ELITE_RARE, sim_roll_elite_affixes(sim, m->pos, ELITE_RARE, kind));
        m->target_id = sim_player(sim)->id;
        m->ai_state = AI_CHASE;
        Vec3fx face = v3fx_sub(sim_player(sim)->pos, m->pos);
        m->yaw = angle_from_xz(face.x, face.z);
        spawned++;
    }
    if (spawned == 0) return false;

    EncounterRecord *r = encounter_record_for_spawn(sim, w->cell_x, w->cell_z);
    r->state = ENCOUNTER_STATE_ACTIVE;
    r->kind = w->kind;
    centre.y = sim_ground_at(sim, centre.x, centre.z);
    sim_push_event(sim, SIM_EVENT_ENCOUNTER, centre, (i32)w->kind);
    return true;
}

/* Wakes the hunting grounds around the active mage. */
static bool update_encounters(SimState *sim)
{
    if (!sim_player_alive(sim)) return false;
    const Entity *player = sim_player(sim);   /* stays put when a spawn selects someone else */
    i32 cx = world_encounter_coord(player->pos.x), cz = world_encounter_coord(player->pos.z);
    bool spawned = false;
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            WorldEncounter candidate = world_encounter_candidate(sim->world_seed, cx + dx, cz + dz);
            if (candidate.kind == WORLD_ENCOUNTER_NONE || candidate.kind == WORLD_ENCOUNTER_PUZZLE) continue;
            fx distance = sim_distance_xz(player->pos, v3fx(candidate.x, 0, candidate.z));
            if (distance > candidate.radius + TUNE_ENCOUNTER_WAKE_RADIUS) continue;
            WorldEncounter w = world_encounter(sim->world_seed, cx + dx, cz + dz);
            if (w.kind == WORLD_ENCOUNTER_NONE) continue;
            if (spawn_encounter(sim, &w)) spawned = true;
        }
    }
    return spawned;
}

static bool update_party_encounters(SimState *sim)
{
    bool spawned = false;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        if (update_encounters(sim)) spawned = true;
    }
    return spawned;
}

static void spawn_event_mob(SimState *sim, MobKind kind, Vec3fx at, bool elite)
{
    Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
    if (!m) return;
    sim_corrupt_mob(m, sim_land_kind(sim, at));
    if (elite) sim_make_elite(sim, m, ELITE_RARE, sim_roll_elite_affixes(sim, m->pos, ELITE_RARE, kind));
    m->target_id = sim_player(sim)->id;
    m->ai_state = AI_CHASE;
    Vec3fx face = v3fx_sub(sim_player(sim)->pos, m->pos);
    m->yaw = angle_from_xz(face.x, face.z);
}

/* Would anyone in the party see a monster made here appear, or have it on
 * top of them? Past TUNE_SPAWN_HIDDEN_REACH the mist hides it and the
 * renderer lets it condense out of the fog. */
static bool party_watches(const SimState *sim, Vec3fx at)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (!sim_seat_alive(sim, seat)) continue;
        Vec3fx to = v3fx_sub(at, sim_seat_entity(sim, seat)->pos);
        fx dist = v3fx_length_xz(to);
        if (dist < TUNE_SPAWN_DISTANCE_MIN) return true;
        if (dist > TUNE_SPAWN_HIDDEN_REACH) continue;
        to.y = 0;
        Vec3fx view = sim_forward(sim_seat_view(sim, seat).camera_yaw);
        if (v3fx_dot(v3fx_normalize_xz(to), view) > fx_cos((Angle)TUNE_SPAWN_HIDDEN_CONE)) return true;
    }
    return false;
}

/* A place for a new pack: anywhere in the wide ring around the mage, spread
 * evenly over its area (distance from the square root of a uniform area), so
 * the forest is lived in near and far. Out of sight of the whole party. False
 * if none was found this time. */
static bool spawn_place(const SimState *sim, Rng *rng, Vec3fx around, Angle *out_angle, Vec3fx *out)
{
    i32 lo = TUNE_SPAWN_DISTANCE_MIN / FX_ONE, hi = TUNE_SPAWN_DISTANCE_MAX / FX_ONE;
    for (int attempt = 0; attempt < 8; ++attempt) {
        *out_angle = (Angle)rng_range(rng, 0, ANGLE_FULL_TURN - 1);
        fx dist = fx_sqrt(FX_INT(rng_range(rng, lo * lo, hi * hi)));
        *out = v3fx_add(around, v3fx_scale(sim_forward(*out_angle), dist));
        if (plots_near(sim->world_seed, out->x, out->z, FX_INT(3))) continue;   /* not in anyone's parlour */
        if (!party_watches(sim, *out)) return true;
    }
    return false;
}

void sim_update_world_events(SimState *sim)
{
    if (sim->corruption_surge_ticks > 0) sim->corruption_surge_ticks--;
    if (!sim_player_alive(sim) || sim->dungeon.active) return;
    if (sim->tick < sim->next_world_event_tick) return;
    Rng *rng = &sim->spawn_rng;
    sim->next_world_event_tick = sim->tick + TUNE_WORLD_EVENT_INTERVAL_TICKS
                               + (u32)rng_range(rng, 0, 60 * 15);
    u32 years = age_years_lived(sim->tick);
    u32 cap = monster_cap(sim, years);
    if (count_monsters(sim) >= cap) return;
    const Entity *player = sim_player(sim);
    u32 choice = (u32)rng_range(rng, 0, 2);
    if (choice == 0) {
        Angle a;
        Vec3fx centre;
        if (!spawn_place(sim, rng, player->pos, &a, &centre)) return;
        Corruption land = sim_land_kind(sim, centre);
        MobKind kind = pick_mob_kind(rng, years, land, sim_stage_at(sim, centre));
        for (u32 k = 0; k < 3; ++k) {
            Vec3fx at = centre;
            at.x += rng_range(rng, -FX_INT(2), FX_INT(2));
            at.z += rng_range(rng, -FX_INT(2), FX_INT(2));
            world_resolve_circle(sim->world_seed, &at, NULL, mob_def(kind)->radius);
            spawn_event_mob(sim, kind, at, k == 0);
            if (count_monsters(sim) >= cap) break;
        }
        centre.y = sim_ground_at(sim, centre.x, centre.z);
        sim_push_event(sim, SIM_EVENT_WORLD_EVENT, centre, 0);
    } else if (choice == 1 && sim_player_at_altar(sim)) {
        for (u32 k = 0; k < 3; ++k) {
            Angle a = (Angle)(k * (ANGLE_FULL_TURN / 3));
            Vec3fx at = v3fx_add(player->pos, v3fx_scale(sim_forward(a), FX_INT(8)));
            world_resolve_circle(sim->world_seed, &at, NULL, FX_ONE);
            spawn_event_mob(sim, k == 2 ? MOB_BARROW_WIGHT : MOB_GRAVE_GUARD, at, k == 2);
            if (count_monsters(sim) >= cap) break;
        }
        sim_push_event(sim, SIM_EVENT_WORLD_EVENT, player->pos, 1);
    } else {
        sim->corruption_surge_ticks = TUNE_CORRUPTION_SURGE_TICKS;
        sim_push_event(sim, SIM_EVENT_WORLD_EVENT, player->pos, 2);
    }
}

void sim_update_spawner(SimState *sim)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || (e->flags & ENTITY_FLAG_REMOVE)) continue;
        if (sim_party_distance(sim, e->pos) > TUNE_DESPAWN_DISTANCE) {
            encounter_remove_mob(sim, e, false);
            e->flags |= ENTITY_FLAG_REMOVE;  /* left behind in the dark: no loot, no corpse */
        }
    }
    encounter_reconcile(sim);
    sim_select_someone(sim);
    sim_update_world_events(sim);
    ladder_update(sim);
    if (update_party_encounters(sim)) {
        sim->next_spawn_tick = sim->tick + TUNE_SPAWN_INTERVAL_TICKS;
        return;
    }

    sim_select_someone(sim);
    if (sim->tick < sim->next_spawn_tick || !sim_player_alive(sim)) return;
    sim->next_spawn_tick = sim->tick + TUNE_SPAWN_INTERVAL_TICKS / sim->player_count;
    Vec3fx centre = sim_player(sim)->pos;

    u32 years = age_years_lived(sim->tick);
    u32 cap = monster_cap(sim, years);
    u32 alive = count_monsters(sim);
    if (alive >= cap) return;

    /* Guarantee a Drowned Wyrm spawns in the nearby river on the first spawn
     * cycle (and rarely thereafter when exploring near rivers). */
    bool snake_alive = false;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_MOB && e->mob_kind == MOB_WATER_SNAKE && !(e->flags & ENTITY_FLAG_REMOVE)) {
            snake_alive = true;
            break;
        }
    }
    bool first_spawn = sim->tick <= TUNE_SPAWN_FIRST_TICK + 10u && v3fx_length_xz(centre) < FX_INT(50);
    if (sim->campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM && !snake_alive &&
        (first_spawn || rng_range(&sim->spawn_rng, 0, 99) < 8)) {
        for (int attempt = 0; attempt < (first_spawn ? 24 : 8); ++attempt) {
            Angle sa = first_spawn ? (Angle)(rng_range(&sim->spawn_rng, -ANGLE_DEGREES(40), ANGLE_DEGREES(40)))
                                   : (Angle)rng_range(&sim->spawn_rng, 0, ANGLE_FULL_TURN - 1);
            fx sdist = first_spawn ? FX_INT(30 + (attempt / 3) * 4)
                                   : rng_range(&sim->spawn_rng, FX_INT(22), FX_INT(40));
            Vec3fx sat = v3fx_add(centre, v3fx_scale(sim_forward(sa), sdist));
            if (world_river_distance(sim->world_seed, sat.x, sat.z) < WORLD_RIVER_HALF_WIDTH) {
                Entity *ws = sim_spawn_mob(sim, MOB_WATER_SNAKE, TEAM_MONSTER, sat);
                if (ws) {
                    ws->yaw = angle_from_xz(centre.x - sat.x, centre.z - sat.z);
                    break;
                }
            }
        }
    }

    Rng *rng = &sim->spawn_rng;
    Angle a;
    Vec3fx pack_centre;
    if (!spawn_place(sim, rng, centre, &a, &pack_centre)) return;
    if (world_river_distance(sim->world_seed, pack_centre.x, pack_centre.z) < WORLD_RIVER_HALF_WIDTH + FX_INT(2))
        return;  /* land packs never spawn underwater */
    Corruption land = sim_land_kind(sim, pack_centre);

    MobKind kind = pick_mob_kind(rng, years, land, sim_stage_at(sim, pack_centre));
    const MobDef *d = mob_def(kind);
    u32 pack = (u32)rng_range(rng, d->pack_min, d->pack_max);
    pack = PG_MIN(pack, cap - alive);
    /* A champion pack shares its modifiers; a rare leads an ordinary pack. */
    EliteRank rank = sim_roll_pack_rank(sim, pack_centre);
    u16 affixes = rank != ELITE_NONE ? sim_roll_elite_affixes(sim, pack_centre, rank, kind) : 0;

    for (u32 k = 0; k < pack; ++k) {
        Vec3fx at = pack_centre;
        at.x += rng_range(rng, -FX_INT(2), FX_INT(2));
        at.z += rng_range(rng, -FX_INT(2), FX_INT(2));
        world_resolve_circle(sim->world_seed, &at, NULL, d->radius);  /* not inside a trunk */
        Entity *m = sim_spawn_mob(sim, kind, TEAM_MONSTER, at);
        if (!m) continue;
        sim_corrupt_mob(m, land);
        if (rank == ELITE_CHAMPION || (rank == ELITE_RARE && k == 0)) sim_make_elite(sim, m, rank, affixes);
        m->home = pack_centre;                      /* the pack's den: it roams there, together */
        m->yaw  = (Angle)rng_range(rng, 0, ANGLE_FULL_TURN - 1);
    }
}

/* ---------------------------------------------------------------------- AI */

u32 sim_mob_windup_ticks(const Entity *m)
{
    const MobDef *d = mob_def((MobKind)m->mob_kind);
    return d->boss ? sim_boss_windup_ticks(m) : sim_elite_ticks(m, d->windup_ticks);
}

/* Monsters hunt the player's side; minions hunt monsters. Neutral things
 * like training dummies are never chased. */
static bool is_prey(const Entity *mob, const Entity *t)
{
    return t->team != TEAM_NEUTRAL && sim_is_hostile((Team)mob->team, t);
}

Entity *sim_find_prey(SimState *sim, const Entity *mob, Vec3fx from, fx range)
{
    Entity *best = NULL;
    fx best_dist = range;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *t = &sim->entities[i];
        if (!is_prey(mob, t)) continue;
        fx dist = sim_distance_xz(t->pos, from);
        if (dist < best_dist && sim_can_see(sim, from, t->pos)) { best = t; best_dist = dist; }
    }
    return best;
}

fx sim_edge_distance(const Entity *a, const Entity *b)
{
    return sim_distance_xz(a->pos, b->pos) - a->radius - b->radius;
}

void sim_face(Entity *m, Vec3fx towards)
{
    Vec3fx d = v3fx_sub(towards, m->pos);
    if (d.x != 0 || d.z != 0) m->yaw = angle_from_xz(d.x, d.z);
}

/* Procedural obstacle-weaving steering for the Drowned Wyrm: probes ahead
 * with 7 feelers so the snake smoothly curves around trees, boulders and walls
 * while weaving with a continuous sinusoidal slither. */
static void snake_steer(const SimState *sim, Entity *m, Vec3fx towards, fx speed)
{
    Vec3fx to = v3fx_sub(towards, m->pos);
    to.y = 0;
    if (to.x == 0 && to.z == 0) { m->vel = v3fx(0, 0, 0); return; }
    Angle base = angle_from_xz(to.x, to.z);
    bool hunting = m->target_id != 0;   /* then trees are no obstacle: it goes through them */
    static const i32 OFFSETS[7] = {
        0, ANGLE_DEGREES(22), -ANGLE_DEGREES(22),
        ANGLE_DEGREES(48), -ANGLE_DEGREES(48),
        ANGLE_DEGREES(74), -ANGLE_DEGREES(74),
    };
    Angle best_yaw = base;
    fx best_score = -FX_INT(100);
    fx probe_r = m->radius + FX_RATIO(25, 100);
    for (int i = 0; i < 7; ++i) {
        Angle cand = (Angle)(base + OFFSETS[i]);
        Vec3fx dir = sim_forward(cand);
        Vec3fx p1 = v3fx_add(m->pos, v3fx_scale(dir, FX_RATIO(28, 10)));
        Vec3fx p2 = v3fx_add(m->pos, v3fx_scale(dir, FX_RATIO(56, 10)));
        bool b1 = sim->dungeon.active ? sim_wall_at(sim, p1.x, p1.z) : world_circle_blocked_felled(sim->world_seed, p1, probe_r, &sim->felled, hunting);
        bool b2 = sim->dungeon.active ? sim_wall_at(sim, p2.x, p2.z) : world_circle_blocked_felled(sim->world_seed, p2, probe_r, &sim->felled, hunting);
        fx score = FX_INT(10) - FX_INT(abs(OFFSETS[i]) / ANGLE_DEGREES(12));
        if (b1) score -= FX_INT(18);
        if (b2) score -= FX_INT(8);
        if (score > best_score) { best_score = score; best_yaw = cand; }
    }
    /* A slow, lazy S-weave layered on top of obstacle avoidance. */
    Angle weave = (Angle)(fx_to_int(fx_mul(fx_sin((Angle)(sim->tick * 420u + m->id * 7331u)),
                                           FX_INT(ANGLE_DEGREES(12)))));
    Angle final_yaw = (Angle)(best_yaw + weave);
    m->vel = v3fx_scale(sim_forward(final_yaw), speed);
    m->yaw = final_yaw;
}

/* The hunting Wyrm does not go around trees, nor does the Elder Troll on a
 * rampage: every trunk its body or its
 * next few metres touch goes down, falling away from it. Felled trees leave
 * the collision at once, so it never snags on one; until then they still
 * stop missiles, so the mage can hide behind them. */
#define SNAKE_FELL_REACH  FX_RATIO(12, 10)   /* metres past its body */
#define SNAKE_FELL_AHEAD  FX_RATIO(25, 10)

void sim_fell_trees(SimState *sim, const Entity *m)
{
    if (sim->dungeon.active) return;
    Vec3fx probes[2] = { m->pos, v3fx_add(m->pos, v3fx_scale(sim_forward(m->yaw), SNAKE_FELL_AHEAD)) };
    for (int k = 0; k < 2; ++k) {
        WorldPropRef hit[8];
        u32 n = world_trees_in_circle(sim->world_seed, probes[k].x, probes[k].z, m->radius + SNAKE_FELL_REACH,
                                      &sim->felled, hit, 8);
        for (u32 i = 0; i < n; ++i) {
            fx dx = hit[i].prop.x - m->pos.x, dz = hit[i].prop.z - m->pos.z;
            Angle away = (dx != 0 || dz != 0) ? angle_from_xz(dx, dz) : m->yaw;
            FelledTree *t = &sim->felled.trees[sim->felled.count % WORLD_MAX_FELLED];
            *t = (FelledTree){ hit[i].cx, hit[i].cz, hit[i].index, away, sim->tick };
            sim->felled.count++;
            Vec3fx at = v3fx(hit[i].prop.x, sim_ground_at(sim, hit[i].prop.x, hit[i].prop.z), hit[i].prop.z);
            sim_push_event_flags(sim, SIM_EVENT_TREE_FELLED, at, (i32)hit[i].prop.kind, away);
        }
    }
}

/* Heads for 'towards', around the dungeon's corners when it is out of sight,
 * up onto a bridge and down from it by its ends. */
void sim_walk(const SimState *sim, Entity *m, Vec3fx towards, fx speed)
{
    if (m->mob_kind == MOB_WATER_SNAKE) {
        snake_steer(sim, m, sim_path_point(sim, m->pos, towards), speed);
        return;
    }
    towards = sim->dungeon.active ? sim_path_point(sim, m->pos, towards) : plots_way(sim->world_seed, m->pos, towards);
    Vec3fx d = v3fx_sub(towards, m->pos);
    d.y = 0;
    m->vel = v3fx_scale(v3fx_normalize_xz(d), speed);
    if (m->vel.x != 0 || m->vel.z != 0) m->yaw = angle_from_xz(m->vel.x, m->vel.z);
}

static void land_attack(SimState *sim, Entity *m, const MobDef *d, Entity *target)
{
    sim_push_event(sim, SIM_EVENT_MOB_ATTACK, m->pos, m->mob_kind);
    if (!target) return;

    if (d->keep_distance > 0) {  /* ranged: throw an orb at the chest */
        Vec3fx from = v3fx_add(m->pos, v3fx(0, fx_mul(m->height, FX_RATIO(7, 10)), 0));
        Vec3fx to   = v3fx_add(target->pos, v3fx(0, target->height / 2, 0));
        Vec3fx dir  = v3fx_normalize(v3fx_sub(to, from));
        from = v3fx_add(from, v3fx_scale(dir, m->radius + TUNE_MOB_ORB_RADIUS));
        sim_spawn_projectile(sim, from, v3fx_scale(dir, d->projectile_speed), TUNE_MOB_ORB_RADIUS,
                             TUNE_MOB_ORB_LIFE_TICKS, sim_entity_hit(m), m->id, SPELL_NONE);
        return;
    }
    if (fx_abs(m->pos.y - target->pos.y) > m->height + FX_ONE) return;   /* a floor above or below */
    if (sim_edge_distance(m, target) <= d->attack_range + TUNE_MOB_HIT_LEEWAY) {
        i32 before = target->health;
        sim_apply_damage(sim, target, sim_entity_hit(m));
        sim_elite_on_blow(sim, m, before - target->health);   /* Vampiric */
    }
}

/* No prey: minions keep close to the player. Guardians and everything in a
 * dungeon keep to their post. Other monsters roam about their den and leave
 * the mage alone until the mage comes within their aggro range. */
static void idle(SimState *sim, Entity *m, const MobDef *d)
{
    if (m->team == TEAM_PLAYER) {
        const Entity *player = sim_player(sim);
        if (sim_distance_xz(m->pos, player->pos) > FX_INT(3)) sim_walk(sim, m, player->pos, d->wander_speed);
        else m->vel = v3fx(0, 0, 0);
        return;
    }
    if (m->encounter_active) {
        /* A hunting pack defends its clearing instead of wandering across
         * the whole forest after the mage. */
        if (sim_distance_xz(m->pos, m->home) > FX_INT(3)) sim_walk(sim, m, m->home, d->speed / 2);
        else m->vel = v3fx(0, 0, 0);
        return;
    }
    if (m->mob_kind == MOB_WATER_SNAKE) {
        /* Unprovoked River Wyrm silently patrols the water until attacked. */
        if (m->timer_ticks == 0) {
            m->timer_ticks = 150u;
            Angle a = (Angle)rng_range(&sim->spawn_rng, 0, ANGLE_FULL_TURN - 1);
            Vec3fx dir = sim_forward(a);
            Vec3fx goal = v3fx_add(m->home, v3fx_scale(dir, FX_INT(8)));
            snake_steer(sim, m, goal, d->wander_speed);
        }
        return;
    }
    if (d->guardian || sim->dungeon.active) {
        if (sim_distance_xz(m->pos, m->home) > FX_INT(2)) sim_walk(sim, m, m->home, d->speed / 2);
        else m->vel = v3fx(0, 0, 0);
        return;
    }
    if (m->timer_ticks > 0) return;  /* keep the current stroll */
    m->timer_ticks = TUNE_MOB_WANDER_TICKS;
    if (sim_distance_xz(m->pos, m->home) > TUNE_MOB_ROAM_RADIUS) { sim_walk(sim, m, m->home, d->wander_speed); return; }
    if (rng_range(&sim->spawn_rng, 0, 1) == 0) { m->vel = v3fx(0, 0, 0); return; }
    Angle a = (Angle)rng_range(&sim->spawn_rng, 0, ANGLE_FULL_TURN - 1);
    m->vel = v3fx_scale(sim_forward(a), d->wander_speed);
    m->yaw = a;
}

static void chase(SimState *sim, Entity *m, const MobDef *d, Entity *target)
{
    fx gap = sim_edge_distance(m, target);
    if (m->elite && sim_elite_blink(sim, m, target, gap)) return;
    bool in_reach = gap <= d->attack_range;
    fx speed = sim_elite_speed(m, d->speed);
    if (d->keep_distance > 0 && gap < d->keep_distance) {
        Vec3fx away = v3fx_sub(m->pos, v3fx_sub(target->pos, m->pos));  /* a point behind us */
        sim_walk(sim, m, away, speed);
    } else if (!in_reach) {
        sim_walk(sim, m, target->pos, speed);
    } else {
        m->vel = v3fx(0, 0, 0);
    }
    sim_face(m, target->pos);
    if (in_reach) {
        m->ai_state    = AI_WINDUP;
        m->timer_ticks = sim_mob_windup_ticks(m);
        m->vel         = v3fx(0, 0, 0);
    }
}

void sim_update_mob(SimState *sim, Entity *m)
{
    const MobDef *d = mob_def((MobKind)m->mob_kind);
    bool boss = d->boss != 0;
    if (m->hit_flash_ticks > 0) m->hit_flash_ticks--;
    if (m->life_ticks > 0 && --m->life_ticks == 0) { sim_kill_mob(sim, m); return; }
    if (!sim_update_conditions(sim, m)) return;   /* burned to death */
    sim_update_elite(sim, m);
    if (boss) sim_boss_begin_tick(sim, m);
    if (m->freeze_ticks > 0) { m->vel = v3fx(0, 0, 0); return; }   /* frozen: the world waits for it */
    if (m->stagger_ticks > 0) {
        m->stagger_ticks--;
        m->vel = v3fx_scale(m->vel, FX_RATIO(85, 100));
        if (m->vel.x != 0 || m->vel.z != 0) sim_move_and_collide(sim, m);
        return;                                   /* a finisher interrupts the windup */
    }
    if (m->timer_ticks > 0) m->timer_ticks--;

    /* Minions stay near the player; monsters give up once the chase drags
     * them a leash away from their den, and go back to it. Bosses hunt on. */
    Vec3fx anchor = m->team == TEAM_PLAYER ? sim_player(sim)->pos : (boss ? m->pos : m->home);
    fx leash = d->aggro_range * TUNE_MOB_LEASH_FACTOR;

    Entity *target = sim_find_entity(sim, m->target_id);
    if (target && (!is_prey(m, target) || sim_distance_xz(target->pos, anchor) > leash)) target = NULL;
    if (!target && m->ai_state != AI_WINDUP && m->ai_state != AI_ACT) {
        /* The Drowned Wyrm ignores the player completely until attacked. */
        bool provoked = m->hit_flash_ticks > 0 || m->health < m->max_health;
        if (m->mob_kind != MOB_WATER_SNAKE || provoked) {
            fx sight = provoked ? leash : d->aggro_range;
            target = sim_find_prey(sim, m, anchor, sight);
            if (target && m->mob_kind == MOB_WATER_SNAKE && m->target_id == 0)
                sim_push_event_flags(sim, SIM_EVENT_BOSS_PHASE, m->pos, 0, MOB_WATER_SNAKE);
        }
    }
    m->target_id = target ? target->id : 0;
    if (m->mob_kind == MOB_WATER_SNAKE && target) sim_fell_trees(sim, m);

    if (m->mob_kind == MOB_STILLWALKER && sim_stillwalker_held(sim, m)) { m->vel = v3fx(0, 0, 0); return; }

    switch ((MobAiState)m->ai_state) {
    case AI_IDLE:
    case AI_CHASE:
        if (target) {
            m->ai_state = AI_CHASE;
            if (boss) sim_boss_chase(sim, m, target);
            else      chase(sim, m, d, target);
        } else {
            m->ai_state = AI_IDLE;
            idle(sim, m, d);
        }
        break;
    case AI_WINDUP:
        m->vel = v3fx(0, 0, 0);
        if (boss) { sim_boss_windup(sim, m, target); break; }
        if (target) sim_face(m, target->pos);
        if (m->timer_ticks > 0) break;
        land_attack(sim, m, d, target);
        m->ai_state    = AI_RECOVER;
        m->timer_ticks = sim_elite_ticks(m, d->recover_ticks);
        break;
    case AI_ACT:
        sim_boss_act(sim, m, target);
        break;
    case AI_RECOVER:
        m->vel = v3fx(0, 0, 0);
        if (m->timer_ticks == 0) m->ai_state = target ? AI_CHASE : AI_IDLE;
        break;
    }

    if (m->mob_kind == MOB_STILLWALKER && m->boss_phase == STILLWALKER_RESTLESS) m->vel = v3fx_scale(m->vel, FX_HALF);

    /* one that let go of a wall falls, though it goes nowhere */
    if (m->vel.x != 0 || m->vel.z != 0 || m->pos.y - sim_floor_at(sim, m->pos) > TUNE_STEP_DOWN) {
        Vec3fx vel = m->vel;
        if (m->chill_ticks > 0) m->vel = v3fx_scale(m->vel, FX_RATIO(100 - m->chill, 100));
        sim_move_and_collide(sim, m);
        if (m->chill_ticks > 0 && m->ai_state != AI_ACT) m->vel = vel;   /* chill slows the step, not the intent */
    }
}
