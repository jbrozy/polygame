/* sim_sites.c - what happens at the seeded sites: crypt guardians, going
 * down into a crypt's dungeon, its monsters and boss, and coming back out.
 *
 * Sites and dungeon layouts come from world/ (pure functions of the seed);
 * this file only keeps what the mage did there (SiteRecord, DungeonState).
 *
 * A crypt's guardians rise when the mage first comes near. While any of them
 * stands by the door it stays shut; with all of them slain, walking onto the
 * stairs takes the mage down. Everything in the open forest is left behind.
 * The dungeon's packs wait in their rooms; the Crypt Lord's death opens the
 * portal in its room, and the portal (or the stairs) lead back up with all
 * the loot that was lying on the dungeon floor. A cleared crypt stays sealed.
 *
 * A cave works the same without guardians: walk into its mouth. Beasts den
 * in its caverns, and an old troll keeps the deepest one.
 */
#include "sim_internal.h"
#include "ladder.h"
#include "tuning.h"
#include "../world/world.h"

#define CRYPT_WAKE_RADIUS    FX_INT(28)   /* guardians rise when the mage comes this close */
#define CRYPT_FORGET_RADIUS  FX_INT(75)   /* past this, they are gone and rise again on return */
#define CRYPT_DOOR_RADIUS    FX_INT(30)   /* a guardian this close keeps the door shut */
#define CRYPT_STAIRS_REACH   FX_RATIO(12, 10)
#define CRYPT_LOOT_HEIGHT    FX_INT(6)    /* loot within this of the dungeon floor comes back up */

/* ---------------------------------------------------------------- records */

const SiteRecord *sim_site_record(const SimState *sim, i32 cell_x, i32 cell_z)
{
    u32 n = PG_MIN(sim->site_record_count, SIM_MAX_SITE_RECORDS);
    for (u32 i = 0; i < n; ++i)
        if (sim->site_records[i].cell_x == cell_x && sim->site_records[i].cell_z == cell_z) return &sim->site_records[i];
    return NULL;
}

static SiteRecord *site_record(SimState *sim, i32 cell_x, i32 cell_z)
{
    SiteRecord *r = (SiteRecord *)sim_site_record(sim, cell_x, cell_z);
    if (r) return r;
    r = &sim->site_records[sim->site_record_count++ % SIM_MAX_SITE_RECORDS];
    *r = (SiteRecord){ cell_x, cell_z, 0, { 0 } };
    return r;
}

bool sim_crypt_guarded(const SimState *sim, const Site *crypt)
{
    Vec3fx door = v3fx(crypt->x, 0, crypt->z);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || !sim_is_alive_target(e)) continue;
        if (mob_def((MobKind)e->mob_kind)->guardian && sim_distance_xz(e->pos, door) < CRYPT_DOOR_RADIUS) return true;
    }
    return false;
}

/* ----------------------------------------------------------- the dungeon */

bool sim_wall_at(const SimState *sim, fx x, fx z)
{
    return sim->dungeon.active && dungeon_tile_at(&sim->dungeon.map, x, z) == TILE_WALL;
}

bool sim_solid_at(const SimState *sim, Vec3fx at)
{
    return sim->dungeon.active ? sim_wall_at(sim, at.x, at.z) : plots_solid(sim->world_seed, at);
}

/* May a mage whose feet are at `at` be there, give or take a step? */
bool sim_has_room(const SimState *sim, Vec3fx at)
{
    if (sim->dungeon.active) return !sim_wall_at(sim, at.x, at.z);
    const fx floor = sim_floor_at(sim, at);
    return plots_ceiling(sim->world_seed, at.x, floor, at.z) - floor >= TUNE_HEADROOM;
}

fx sim_land_at(const SimState *sim, fx x, fx z)
{
    return sim->dungeon.active ? sim->dungeon.map.floor_y : world_block_top(sim->world_seed, x, z);
}

bool sim_can_see(const SimState *sim, Vec3fx a, Vec3fx b)
{
    return !sim->dungeon.active || dungeon_line_clear(&sim->dungeon.map, a, b);
}

Vec3fx sim_path_point(const SimState *sim, Vec3fx from, Vec3fx to)
{
    if (sim_can_see(sim, from, to)) return to;
    /* around the corner: one tile downhill on the walking distance to the mage */
    const DungeonState *d = &sim->dungeon;
    i32 tx = dungeon_tile_coord(from.x, d->map.origin_x), tz = dungeon_tile_coord(from.z, d->map.origin_z);
    static const i32 DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    u16 best = DUNGEON_FAR;
    Vec3fx goal = to;
    for (int k = 0; k < 4; ++k) {
        i32 nx = tx + DX[k], nz = tz + DZ[k];
        if (dungeon_tile(&d->map, nx, nz) == TILE_WALL) continue;
        u16 dist = d->flow[nz * DUNGEON_TILES + nx];
        if (dist < best) { best = dist; goal = dungeon_tile_centre(&d->map, nx, nz); }
    }
    return goal;
}

/* Clears the stage for a change of scene: monsters, missiles, strikes and
 * corpses vanish. The mage, minions, dummies and loot stay. */
static void clear_scene(SimState *sim)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        bool keep = e->kind == ENTITY_PLAYER || e->kind == ENTITY_LOOT || e->kind == ENTITY_TRAINING_DUMMY
                 || (e->kind == ENTITY_MOB && e->team == TEAM_PLAYER);
        if (!keep) e->flags |= ENTITY_FLAG_REMOVE;
    }
    sim_remove_flagged(sim);
}

/* Puts the mages at 'at' and the minions in a ring around it. */
static void move_party(SimState *sim, Vec3fx at)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        Entity *mage = &sim->entities[seat];
        mage->pos = at;
        mage->vel = v3fx(0, 0, 0);
        sim_seat_mut(sim, seat)->grounded = 1;
        if (seat == 0) continue;
        mage->pos = v3fx_add(at, v3fx_scale(sim_forward((Angle)(seat * (ANGLE_FULL_TURN / 3))), FX_RATIO(11, 10)));
        sim_resolve_terrain(sim, &mage->pos, NULL, mage->radius);
        mage->pos.y = sim_ground_at(sim, mage->pos.x, mage->pos.z);
    }
    u32 k = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_PLAYER) continue;
        Angle a = (Angle)(k++ * (ANGLE_FULL_TURN / 5));
        e->pos = v3fx_add(at, v3fx_scale(sim_forward(a), FX_RATIO(15, 10)));
        sim_resolve_terrain(sim, &e->pos, NULL, e->radius);
        e->pos.y = sim_ground_at(sim, e->pos.x, e->pos.z);
        e->vel = v3fx(0, 0, 0);
        e->target_id = 0;
    }
}

static MobKind dungeon_pack_kind(Rng *rng, u32 years)
{
    i32 roll = rng_range(rng, 0, 99);
    if (roll < 55) return MOB_GRAVE_GUARD;
    if (roll < 80 || years < 1) return MOB_GHOUL;
    return MOB_WISP;
}

static MobKind cave_pack_kind(Rng *rng)
{
    i32 roll = rng_range(rng, 0, 99);
    if (roll < 38) return MOB_WOLF;
    if (roll < 70) return MOB_GHOUL;
    if (roll < 86) return MOB_WISP;
    return MOB_TROLL;
}

/* Beasts in every cavern but the first, and the keeper in the deepest. */
static void populate_cave(SimState *sim, const Site *cave)
{
    const DungeonMap *map = &sim->dungeon.map;
    Rng rng;
    rng_seed(&rng, cave->layout_seed, 32);
    for (u32 r = 1; r < map->room_count; ++r) {
        bool deepest = r == map->boss_room;
        MobKind kind = cave_pack_kind(&rng);
        u32 pack = (u32)rng_range(&rng, 2, 4);
        if (deepest || kind == MOB_TROLL) pack = 1;
        for (u32 k = 0; k < pack; ++k) {
            Vec3fx at = dungeon_room_centre(map, r);
            at.x += rng_range(&rng, -FX_INT(3), FX_INT(3));
            at.z += rng_range(&rng, -FX_INT(3), FX_INT(3));
            dungeon_resolve_circle(map, &at, NULL, FX_ONE);
            Angle yaw = (Angle)rng_range(&rng, 0, ANGLE_FULL_TURN - 1);
            Entity *m = sim_spawn_mob(sim, deepest ? MOB_TROLL : kind, TEAM_MONSTER, at);
            if (!m) continue;
            m->yaw = yaw;
            if (!deepest) continue;
            sim_make_elite(sim, m, ELITE_RARE, sim_roll_elite_affixes(sim, m->pos, ELITE_RARE, MOB_TROLL));
            sim->dungeon.keeper_id = m->id;
        }
    }
}

/* Every room but the stairs' has a pack; the boss's room has the Crypt Lord
 * and two guards. The same crypt always has the same monsters. */
static void populate_dungeon(SimState *sim, const Site *crypt)
{
    const DungeonMap *map = &sim->dungeon.map;
    Rng rng;
    rng_seed(&rng, crypt->layout_seed, 31);
    u32 years = age_years_lived(sim->tick);
    for (u32 r = 1; r < map->room_count; ++r) {
        bool boss = r == map->boss_room;
        MobKind kind = dungeon_pack_kind(&rng, years);
        u32 pack = boss ? 3 : (u32)rng_range(&rng, 2, 4);
        Vec3fx centre = dungeon_room_centre(map, r);
        for (u32 k = 0; k < pack; ++k) {
            Vec3fx at = centre;
            at.x += rng_range(&rng, -FX_INT(3), FX_INT(3));
            at.z += rng_range(&rng, -FX_INT(3), FX_INT(3));
            dungeon_resolve_circle(map, &at, NULL, FX_ONE);
            MobKind who = boss ? (k == 0 ? (sim->dungeon.final_crypt ? MOB_HOLLOW_KING : MOB_CRYPT_LORD) : MOB_GRAVE_GUARD) : kind;
            Entity *m = sim_spawn_mob(sim, who, TEAM_MONSTER, at);
            if (m) {
                if (who == MOB_CRYPT_LORD && sim->world_stage == 0) {
                    m->max_health = m->health = m->max_health * TUNE_FIRST_LORD_HEALTH / 100;
                    m->damage = m->damage * TUNE_FIRST_LORD_DAMAGE / 100;
                }
                m->yaw = (Angle)rng_range(&rng, 0, ANGLE_FULL_TURN - 1);
                if (who == MOB_HOLLOW_KING) {
                    u32 perk_bits = 0;
                    for (u32 b = 0; b < 32u; ++b) perk_bits += (sim->player.perks_mask >> b) & 1u;
                    m->max_health += (i32)((i64)m->max_health * (i64)perk_bits * 5 / 100);
                    m->health = m->max_health;
                    if (sim->player.spells_forged >= 2) m->damage = m->damage * 115 / 100;
                    DamageType dominant = DAMAGE_PHYSICAL;
                    u32 best_essence = 0;
                    for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t)
                        if (sim->player.essence[t] > best_essence) { best_essence = sim->player.essence[t]; dominant = (DamageType)t; }
                    if (best_essence > 0) {
                        m->damage_type = (u8)dominant;
                        m->resist[dominant] = (i8)PG_MIN((i32)m->resist[dominant] + 20, MOB_RESIST_MAX);
                    }
                }
            }
        }
    }
}

static void enter_dungeon(SimState *sim, const Site *crypt)
{
    DungeonState *d = &sim->dungeon;
    clear_scene(sim);
    sim->gather_ticks = 0;
    d->active    = 1;
    d->boss_dead = 0;
    d->armed     = 0;
    d->cell_x    = crypt->cell_x;
    d->cell_z    = crypt->cell_z;
    d->keeper_id = 0;
    d->final_crypt = (crypt->kind == SITE_CRYPT && !sim->player.campaign_won && sim->world_stage < 2u && sim->player.sigils >= TUNE_SIGILS_REQUIRED) ? 1u : 0u;
    dungeon_generate(sim->world_seed, crypt, &d->map);

    /* two tiles in front of the stairs */
    const DungeonRoom *start = &d->map.rooms[0];
    Vec3fx arrive = dungeon_tile_centre(&d->map, start->x + start->w / 2, start->z + start->h / 2 + 2);
    move_party(sim, arrive);
    if (crypt->kind == SITE_CAVE) populate_cave(sim, crypt);
    else populate_dungeon(sim, crypt);
    sim_push_event(sim, SIM_EVENT_DESCEND, arrive, 0);
}

static void leave_dungeon(SimState *sim)
{
    DungeonState *d = &sim->dungeon;
    Site crypt = world_site(sim->world_seed, d->cell_x, d->cell_z);
    if (d->boss_dead) site_record(sim, d->cell_x, d->cell_z)->flags |= SITE_FLAG_CLEARED;
    fx floor_y = d->map.floor_y;
    clear_scene(sim);
    sim->gather_ticks = 0;
    d->active = 0;

    Vec3fx out = world_crypt_front(&crypt);
    out.y = sim_ground_at(sim, out.x, out.z);
    move_party(sim, out);
    if (ladder_leads_below(sim)) ladder_place_lair(sim);   /* on to the next crypt */

    /* what lay on the dungeon floor comes up with the mage, scattered at the door */
    u32 k = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_LOOT || fx_abs(e->pos.y - floor_y) > CRYPT_LOOT_HEIGHT) continue;
        Angle a = (Angle)(k * 9973u);
        fx r = FX_RATIO(12, 10) + (fx)(k % 4) * FX_RATIO(4, 10);
        e->pos = v3fx_add(out, v3fx_scale(sim_forward(a), r));
        e->pos.y = sim_ground_at(sim, e->pos.x, e->pos.z);
        k++;
    }
    sim->next_spawn_tick = sim->tick + TUNE_SPAWN_INTERVAL_TICKS;   /* a breath of fresh air */
    sim_push_event(sim, SIM_EVENT_ASCEND, out, 0);
}

void sim_boss_slain(SimState *sim, Vec3fx at)
{
    if (!sim->dungeon.active || sim->dungeon.boss_dead) return;
    sim->dungeon.boss_dead = 1;
    for (int i = 0; i < 2; ++i) sim_drop_loot(sim, at, 100);   /* on top of its own drop */
    sim_push_event(sim, SIM_EVENT_PORTAL_OPEN, dungeon_room_centre(&sim->dungeon.map, sim->dungeon.map.boss_room), 0);
}

void sim_keeper_slain(SimState *sim, u32 mob_id, Vec3fx at)
{
    if (sim->dungeon.active && sim->dungeon.keeper_id == mob_id) sim_boss_slain(sim, at);
}

static DungeonTile tile_under(const SimState *sim, u32 seat)
{
    const DungeonMap *map = &sim->dungeon.map;
    Vec3fx at = sim_seat_entity(sim, seat)->pos;
    return dungeon_tile(map, dungeon_tile_coord(at.x, map->origin_x), dungeon_tile_coord(at.z, map->origin_z));
}

/* Walking distance to the nearest mage still standing. */
static void update_flow(SimState *sim)
{
    DungeonState *d = &sim->dungeon;
    bool any = sim_party_alive(sim), first = true;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (any && !sim_seat_alive(sim, seat)) continue;
        Vec3fx at = sim_seat_entity(sim, seat)->pos;
        i32 tx = dungeon_tile_coord(at.x, d->map.origin_x), tz = dungeon_tile_coord(at.z, d->map.origin_z);
        if (first) { dungeon_flow_field(&d->map, tx, tz, d->flow); first = false; continue; }
        u16 other[DUNGEON_TILES * DUNGEON_TILES];
        dungeon_flow_field(&d->map, tx, tz, other);
        for (u32 i = 0; i < ARRAY_COUNT(other); ++i) d->flow[i] = PG_MIN(d->flow[i], other[i]);
    }
}

static void update_dungeon(SimState *sim)
{
    DungeonState *d = &sim->dungeon;
    update_flow(sim);
    if (!sim_party_alive(sim)) return;

    bool on_stairs = false;
    for (u32 seat = 0; seat < sim->player_count; ++seat)
        if (sim_seat_alive(sim, seat) && tile_under(sim, seat) == TILE_STAIRS) on_stairs = true;
    if (!on_stairs) d->armed = 1;
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (!sim_seat_alive(sim, seat)) continue;
        DungeonTile under = tile_under(sim, seat);
        bool out = (under == TILE_STAIRS && d->armed) || (under == TILE_PORTAL && d->boss_dead);
        if (!out || !sim_party_gathered(sim, sim_seat_entity(sim, seat)->pos)) continue;
        sim_select_player(sim, seat);
        leave_dungeon(sim);
        return;
    }
}

/* --------------------------------------------------------- crypt guardians */

static void raise_guardians(SimState *sim, const Site *crypt)
{
    Rng *rng = &sim->spawn_rng;
    u32 years = age_years_lived(sim->tick);
    u32 guards = PG_MIN(2 + years / 2, 6u);
    Vec3fx front = world_crypt_front(crypt);
    for (u32 k = 0; k <= guards; ++k) {
        bool wight = k == guards;   /* the wight keeps the door itself */
        Angle a = (Angle)(crypt->yaw + rng_range(rng, -ANGLE_QUARTER, ANGLE_QUARTER));
        fx r = wight ? 0 : rng_range(rng, FX_INT(3), FX_INT(7));
        Vec3fx at = v3fx_add(front, v3fx_scale(sim_forward(a), r));
        world_resolve_circle(sim->world_seed, &at, NULL, FX_ONE);
        Entity *m = sim_spawn_mob(sim, wight ? MOB_BARROW_WIGHT : MOB_GRAVE_GUARD, TEAM_MONSTER, at);
        if (!m) continue;
        sim_corrupt_mob(m, (Corruption)world_corruption(sim->world_seed, at.x, at.z).kind);
        m->yaw = crypt->yaw;
    }
    sim_push_event(sim, SIM_EVENT_GUARDS_RISE, front, 0);
}

static void forget_guardians(SimState *sim)
{
    /* guardians are forgotten once the mage is far away; they despawn with
     * the forest's packs and stand up again on return */
    u32 n = PG_MIN(sim->site_record_count, SIM_MAX_SITE_RECORDS);
    for (u32 i = 0; i < n; ++i) {
        SiteRecord *r = &sim->site_records[i];
        if (!(r->flags & SITE_FLAG_GUARDED)) continue;
        Site s = world_site(sim->world_seed, r->cell_x, r->cell_z);
        if (sim_party_distance(sim, v3fx(s.x, 0, s.z)) > CRYPT_FORGET_RADIUS) r->flags &= (u8)~SITE_FLAG_GUARDED;
    }
}

/* The crypts and caves around the active mage. */
static void update_crypts_near(SimState *sim)
{
    const Entity *player = sim_player(sim);
    i32 pcx = world_site_cell(player->pos.x), pcz = world_site_cell(player->pos.z);

    if (!sim_player_alive(sim)) return;
    for (i32 cz = pcz - 1; cz <= pcz + 1; ++cz) {
        for (i32 cx = pcx - 1; cx <= pcx + 1; ++cx) {
            Site s = world_site(sim->world_seed, cx, cz);
            if (!site_has_depths(&s)) continue;
            fx dist = sim_distance_xz(player->pos, v3fx(s.x, 0, s.z));
            if (dist > CRYPT_WAKE_RADIUS) continue;
            const SiteRecord *known = sim_site_record(sim, cx, cz);
            u8 flags = known ? known->flags : 0;
            if (flags & SITE_FLAG_CLEARED) continue;
            if (s.kind == SITE_CRYPT && !(flags & SITE_FLAG_GUARDED)) {
                site_record(sim, cx, cz)->flags |= SITE_FLAG_GUARDED;
                raise_guardians(sim, &s);
                continue;
            }
            Vec3fx stairs = world_crypt_stairs(&s);
            if (sim_distance_xz(player->pos, stairs) < CRYPT_STAIRS_REACH && (s.kind == SITE_CAVE || !sim_crypt_guarded(sim, &s))
                && sim_party_gathered(sim, stairs)) {
                enter_dungeon(sim, &s);
                return;
            }
        }
    }
}

void sim_update_sites(SimState *sim)
{
    u32 waited = sim->gather_ticks;
    if (sim->dungeon.active) {
        update_dungeon(sim);
    } else {
        forget_guardians(sim);
        for (u32 seat = 0; seat < sim->player_count && !sim->dungeon.active; ++seat) {
            sim_select_player(sim, seat);
            update_crypts_near(sim);
        }
    }
    if (sim->gather_ticks == waited) sim->gather_ticks = 0;   /* nobody waits any more */
}
