/* ladder.c - the boss ladder and what each world stage does (ladder.h). */
#include "ladder.h"
#include "sim_internal.h"
#include "../world/world.h"

static const LadderRung RUNGS[LADDER_TIERS] = {
    { MOB_CRYPT_LORD,   LAIR_CRYPT,   "The Graves Stir",     "The dead below the crypts turn in their sleep" },
    { MOB_HOLLOW_KING,  LAIR_CRYPT,   "The Crownless Wood",  "The king is ash; something in the rivers wakes" },
    { MOB_WATER_SNAKE,  LAIR_RIVER,   "The Drowned Age",     "Black water rises; the blight drinks it" },
    { MOB_ROT_MOTHER,   LAIR_BLIGHT,  "The Bleeding Marches","The blight spills its banks; the hex answers" },
    { MOB_STORM_CRONE,  LAIR_HEX,     "The Witching Storm",  "Thunder without rain; the old troll stirs in the thicket" },
    { MOB_ELDER_TROLL,  LAIR_THICKET, "The Ashen Crown",     "The forest bows. Nothing older walks these woods" },
};

static const char *STAGE_ZERO_NAME = "The Quiet Wood";

/* Per stage, in percent or points. Stage 0 is the forest as it always was. */
#define STAGE_HEALTH_PERCENT   20u   /* monsters' health per stage */
#define STAGE_DAMAGE_PERCENT   12u
#define STAGE_GOLD_PERCENT     15u
#define STAGE_RARITY_PERCENT   20u   /* blue and violet weight per stage */
#define STAGE_ITEM_LEVELS       5u
#define STAGE_CORRUPTION_PCT   10    /* packs: corruption counts this much stronger */

#define LAIR_WAKE_DISTANCE     FX_INT(46)   /* the lair's boss rises when the mage comes this close */
#define LAIR_MIN_DISTANCE      FX_INT(120)  /* a journey from the spawn clearing, never beside it */
#define LAIR_CHECK_TICKS       30u
#define LAIR_SEARCH_STEP       8            /* metres between search rings */
#define LAIR_SEARCH_RINGS      80
#define LAIR_SEARCH_BEARINGS   48
#define LAIR_MAX_RISE          FX_INT(5)
#define LAIR_CORRUPTION        FX_RATIO(80, 100)   /* well inside a region, not at its edge */

const LadderRung *ladder_rung(u32 tier) { return tier < LADDER_TIERS ? &RUNGS[tier] : NULL; }

int ladder_tier_of(MobKind kind)
{
    for (int t = 0; t < (int)LADDER_TIERS; ++t)
        if (RUNGS[t].boss == kind) return t;
    return -1;
}

const char *world_stage_name(u32 stage)
{
    if (stage == 0) return STAGE_ZERO_NAME;
    return RUNGS[PG_MIN(stage, WORLD_STAGE_MAX) - 1u].stage_name;
}

u32 ladder_health_percent(u32 stage)  { return 100u + STAGE_HEALTH_PERCENT * stage; }
u32 ladder_damage_percent(u32 stage)  { return 100u + STAGE_DAMAGE_PERCENT * stage; }
u32 ladder_gold_percent(u32 stage)    { return 100u + STAGE_GOLD_PERCENT * stage; }
u32 ladder_rarity_percent(u32 stage)  { return 100u + STAGE_RARITY_PERCENT * stage; }
u32 ladder_item_levels(u32 stage)     { return STAGE_ITEM_LEVELS * stage; }
u32 ladder_spawn_cap_bonus(u32 stage) { return stage; }
i32 ladder_corruption_bonus(u32 stage){ return STAGE_CORRUPTION_PCT * (i32)stage; }

/* ------------------------------------------------------------------- lairs */

static u64 mix64(u64 x)
{
    x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27; x *= 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/* `strict` asks for the right land too; otherwise dry, open ground will do. */
static bool lair_fits(u64 seed, LairKind kind, bool strict, fx x, fx z)
{
    fx river = world_river_distance(seed, x, z);
    if (kind == LAIR_RIVER) return river < WORLD_RIVER_HALF_WIDTH / 2;
    if (river < WORLD_RIVER_HALF_WIDTH + FX_INT(6)) return false;     /* land bosses stay dry */
    if (world_brook_distance(seed, x, z) < WORLD_BROOK_OUTER + FX_INT(3)) return false;   /* and out of the brooks */
    if (!strict) {
        /* any land */
    } else if (kind == LAIR_BLIGHT || kind == LAIR_HEX) {
        CorruptionSample c = world_corruption(seed, x, z);
        Corruption want = kind == LAIR_BLIGHT ? CORRUPTION_BLIGHT : CORRUPTION_HEX;
        if (c.kind != want || c.strength < LAIR_CORRUPTION) return false;
    } else if (world_biome(seed, x, z) != WORLD_BIOME_THICKET) {
        return false;
    }
    if (world_ground_rise(seed, x, z, FX_INT(8)) > LAIR_MAX_RISE) return false;   /* no boss on a cliff */
    return !world_circle_blocked(seed, v3fx(x, 0, z), FX_INT(3));   /* room to fight */
}

bool ladder_find_lair(u64 seed, u32 tier, fx *out_x, fx *out_z)
{
    const LadderRung *r = ladder_rung(tier);
    if (!r || r->lair == LAIR_CRYPT) return false;
    /* A seeded bearing, farther out for every tier: the ladder is also a map. */
    u64 h = mix64(seed ^ (0x1ADDE5ull + tier * 0x9E3779B97F4A7C15ull));
    Angle bearing = (Angle)(h & 0xFFFFu);
    i32 metres = 150 + (i32)tier * 55 + (i32)((h >> 16) % 60u);
    Vec3fx anchor = v3fx_scale(v3fx(fx_sin(bearing), 0, fx_cos(bearing)), FX_INT(metres));
    for (int pass = 0; pass < 2; ++pass) {   /* the right land; failing that, any open ground */
        for (i32 ring = 0; ring <= LAIR_SEARCH_RINGS; ++ring) {
            i32 n = ring == 0 ? 1 : LAIR_SEARCH_BEARINGS;
            for (i32 k = 0; k < n; ++k) {
                Angle a = (Angle)(bearing + k * ANGLE_FULL_TURN / LAIR_SEARCH_BEARINGS);
                fx x = anchor.x + fx_mul(fx_sin(a), FX_INT(ring * LAIR_SEARCH_STEP));
                fx z = anchor.z + fx_mul(fx_cos(a), FX_INT(ring * LAIR_SEARCH_STEP));
                if (v3fx_length_xz(v3fx(x, 0, z)) < LAIR_MIN_DISTANCE) continue;
                if (lair_fits(seed, r->lair, pass == 0, x, z)) { *out_x = x; *out_z = z; return true; }
            }
        }
    }
    *out_x = anchor.x;
    *out_z = anchor.z;
    return true;
}

#define CRYPT_SEARCH_CELLS 7

bool ladder_leads_below(const SimState *sim)
{
    const LadderRung *r = ladder_rung(sim->world_stage);
    return r && r->lair == LAIR_CRYPT && sim->campaign_stage == CAMPAIGN_STAGE_CRYPT;
}

static bool crypt_is_done(const SimState *sim, i32 cell_x, i32 cell_z)
{
    const DungeonState *d = &sim->dungeon;
    if (d->active && d->boss_dead && d->cell_x == cell_x && d->cell_z == cell_z) return true;
    const SiteRecord *r = sim_site_record(sim, cell_x, cell_z);
    return r && (r->flags & SITE_FLAG_CLEARED);
}

bool ladder_find_crypt(const SimState *sim, Vec3fx from, Site *out)
{
    const i32 cx = world_site_cell(from.x), cz = world_site_cell(from.z);
    fx best[2] = { INT32_MAX, INT32_MAX };   /* by a road, up in the wilds */
    Site found[2];
    for (i32 ring = 0; ring <= CRYPT_SEARCH_CELLS; ++ring) {
        if (best[0] < FX_INT((ring - 1) * SITE_CELL_METRES)) break;   /* nothing out here is nearer */
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; dx += (dz == -ring || dz == ring || ring == 0) ? 1 : 2 * ring) {
                const Site s = world_site(sim->world_seed, cx + dx, cz + dz);
                if (s.kind != SITE_CRYPT || crypt_is_done(sim, cx + dx, cz + dz)) continue;
                const u32 wild = world_site_in_wilds(sim->world_seed, &s) ? 1u : 0u;
                const fx d = sim_distance_xz(from, v3fx(s.x, 0, s.z));
                if (d < best[wild]) { best[wild] = d; found[wild] = s; }
            }
    }
    if (best[0] == INT32_MAX && best[1] == INT32_MAX) return false;
    *out = found[best[0] == INT32_MAX ? 1 : 0];
    return true;
}

void ladder_place_lair(SimState *sim)
{
    fx x = 0, z = 0;
    if (ladder_leads_below(sim)) {
        Site crypt;
        sim->ladder_lair = ladder_find_crypt(sim, sim_player(sim)->pos, &crypt) ? 1u : 0u;
        sim->ladder_lair_x = sim->ladder_lair ? crypt.x : 0;
        sim->ladder_lair_z = sim->ladder_lair ? crypt.z : 0;
        return;
    }
    sim->ladder_lair = ladder_find_lair(sim->world_seed, sim->world_stage, &x, &z) ? 1u : 0u;
    sim->ladder_lair_x = x;
    sim->ladder_lair_z = z;
}

void ladder_set_stage(SimState *sim, u32 stage)
{
    sim->world_stage = (u8)PG_MIN(stage, WORLD_STAGE_MAX);
    ladder_place_lair(sim);
}

/* ------------------------------------------------------------------ hooks */

void ladder_on_boss_slain(SimState *sim, MobKind kind, Vec3fx at)
{
    int tier = ladder_tier_of(kind);
    if (tier < 0 || (u32)tier != sim->world_stage) return;
    sim_add_scar(sim, (u32)tier, at);   /* the land remembers where it fell (scars.h) */
    ladder_set_stage(sim, sim->world_stage + 1u);
    /* the world turns: a spoil for the climb, on top of the boss's own drop */
    for (int i = 0; i < 2; ++i) sim_drop_loot(sim, at, 100);
    sim_drop_relic(sim, at);   /* and a relic (relics.h): every rung is worth the climb */
    sim_push_event_flags(sim, SIM_EVENT_WORLD_STAGE, at, (i32)sim->world_stage, (u16)kind);
    if (sim->world_stage == WORLD_STAGE_MAX && sim->campaign_stage == CAMPAIGN_STAGE_CRYPT && !sim->player.campaign_won) {
        for (u32 seat = 0; seat < sim->player_count; ++seat) {
            sim_seat_mut(sim, seat)->campaign_won = 1;
            sim_seat_mut(sim, seat)->discoveries |= DISC_VICTORY;
        }
        sim_push_event(sim, SIM_EVENT_VICTORY, at, (i32)kind);
        sim_last_event(sim)->seat = SIM_SEAT_ALL;
    }
}

static bool boss_alive(const SimState *sim, MobKind kind)
{
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_MOB && e->mob_kind == kind && !(e->flags & ENTITY_FLAG_REMOVE)) return true;
    }
    return false;
}

void ladder_update(SimState *sim)
{
    if (!sim->ladder_lair || sim->dungeon.active || sim->tick % LAIR_CHECK_TICKS != 0) return;
    const LadderRung *r = ladder_rung(sim->world_stage);
    if (!r || r->lair == LAIR_CRYPT) return;   /* below a crypt they wait by themselves (sim_sites.c) */
    Vec3fx lair = v3fx(sim->ladder_lair_x, 0, sim->ladder_lair_z);
    sim_select_nearest(sim, lair);
    if (!sim_player_alive(sim)) return;
    const Entity *p = sim_player(sim);
    if (sim_distance_xz(p->pos, lair) > LAIR_WAKE_DISTANCE || boss_alive(sim, r->boss)) return;
    if (r->lair != LAIR_RIVER) sim_resolve_terrain(sim, &lair, NULL, mob_def(r->boss)->radius);
    Entity *m = sim_spawn_mob(sim, r->boss, TEAM_MONSTER, lair);
    if (m) m->yaw = angle_from_xz(p->pos.x - lair.x, p->pos.z - lair.z);
}
