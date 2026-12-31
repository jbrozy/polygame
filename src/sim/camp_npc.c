#include "camp_npc.h"
#include "sim_internal.h"
#include "spellcraft.h"
#include "altar.h"
#include "age.h"
#include "ladder.h"
#include "tuning.h"
#include "../world/sites.h"
#include "../world/world.h"

/* ------------------------------------------------------------------ spots */

/* Candidate places on two rings round the crossroads. The decor camp (fire,
 * tent, logs) lies in the +x/+z quarter (render/glades.c), so the settlers
 * keep to the other three; roads, dummies, the altar and each other keep
 * them apart. Scores are clearances in fx: the widest gap wins. */
#define SPOT_ANGLES 32
static const fx SPOT_RING[2] = { FX_RATIO(55, 10), FX_RATIO(70, 10) };

/* How much room a forest prop takes up to the eye, at scale 1: settlers keep
 * clear of bushes and rocks too, which the mage may walk through. */
static fx prop_room(PropKind k)
{
    if (world_prop_is_tree(k)) return FX_ONE;
    switch (k) {
    case PROP_BUSH_A: case PROP_BUSH_B: case PROP_BRAMBLE:                return FX_RATIO(14, 10);
    case PROP_ROCK_MOSSY_A: case PROP_ROCK_MOSSY_B: case PROP_ROCK_MOSSY_C:
    case PROP_ROCK_MEDIUM: case PROP_ROCK_BOULDER: case PROP_ROCK_CLUSTER: case PROP_ROCK_OUTCROP:
    case PROP_RUNE_STONE:                                                  return FX_RATIO(13, 10);
    case PROP_ROCK_SMALL:                                                  return FX_RATIO(6, 10);
    case PROP_LOG_FALLEN:                                                  return FX_RATIO(18, 10);
    case PROP_STUMP_CUT: case PROP_STUMP_BROKEN:                           return FX_RATIO(7, 10);
    default:                                                               return 0;   /* ferns, grass, caps */
    }
}

#define SPOT_MAX_PROPS 512

static fx spot_clearance(const SimState *sim, const RoadSegment *roads, u32 nr, const WorldProp *props, u32 np,
                         fx x, fx z, u32 placed)
{
    if (x > -FX_ONE && z > -FX_ONE) return -FX_ONE;   /* the decor camp's quarter */
    fx best = FX_INT(10);
    for (u32 k = 0; k < nr; ++k)
        best = PG_MIN(best, road_segment_distance(&roads[k], x, z) - ROAD_HALF_WIDTH - FX_RATIO(15, 10));
    Vec3fx at = v3fx(x, 0, z);
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_TRAINING_DUMMY) best = PG_MIN(best, sim_distance_xz(at, e->home) - FX_INT(2));
    }
    for (u32 i = 0; i < np; ++i) {
        fx room = fx_mul(prop_room((PropKind)props[i].kind), props[i].scale);
        if (room > 0) best = PG_MIN(best, sim_distance_xz(at, v3fx(props[i].x, 0, props[i].z)) - room - FX_RATIO(8, 10));
    }
    Altar a;
    if (altar_in_cell(sim->world_seed, 0, 0, &a))
        best = PG_MIN(best, sim_distance_xz(at, v3fx(a.x, 0, a.z)) - FX_RATIO(45, 10));
    for (u32 n = 0; n < placed; ++n)
        best = PG_MIN(best, sim_distance_xz(at, v3fx(sim->camp.spot[n].x, 0, sim->camp.spot[n].z)) - FX_RATIO(45, 10));
    return best;
}

static void place_spots(SimState *sim)
{
    RoadSegment roads[ROAD_MAX_NEAR];
    u32 nr = world_roads_near(sim->world_seed, 0, 0, roads, ROAD_MAX_NEAR);
    WorldProp props[SPOT_MAX_PROPS];
    u32 np = 0;
    for (i32 cz = -1; cz <= 0; ++cz)
        for (i32 cx = -1; cx <= 0; ++cx)
            np += world_chunk_props(sim->world_seed, cx, cz, props + np, SPOT_MAX_PROPS - np);
    Rng r;
    rng_seed(&r, rng_derive_seed(sim->seed, "camp-spots"), 5);
    Angle turn = (Angle)rng_range(&r, 0, ANGLE_FULL_TURN - 1);
    for (u32 n = 0; n < CAMP_SPOT_COUNT; ++n) {
        fx best = -FX_INT(100), bx = 0, bz = 0;
        for (u32 ring = 0; ring < 2; ++ring)
            for (u32 i = 0; i < SPOT_ANGLES; ++i) {
                Angle a = (Angle)(turn + i * (ANGLE_FULL_TURN / SPOT_ANGLES));
                fx x = fx_mul(fx_sin(a), SPOT_RING[ring]), z = fx_mul(fx_cos(a), SPOT_RING[ring]);
                fx c = spot_clearance(sim, roads, nr, props, np, x, z, n);
                if (c > best) { best = c; bx = x; bz = z; }
            }
        sim->camp.spot[n] = (CampSpot){ bx, bz, angle_from_xz(-bx, -bz) };
    }
}

/* ------------------------------------------------------------------ stock */

/* Bosses that have fallen this run, for "a boss fell since": may wrap. */
static u8 bosses_felled(const SimState *sim)
{
    return (u8)(sim->player.crypt_lords_slain + sim->world_stage);
}

static void restock(SimState *sim)
{
    CampState *c = &sim->camp;
    Rng r;
    rng_seed(&r, rng_derive_seed(sim->seed, "camp-stock") ^ ((u64)c->restocks * 0x9E3779B97F4A7C15ull), 11);
    ModifierList mods;
    character_modifiers(sim, &mods);
    fx rarity_bonus = character_stat(&mods, STAT_ITEM_RARITY);
    /* a little ahead of what the forest drops at this age: worth the walk back */
    u32 ilvl = 3 + age_years_lived(sim->tick) * TUNE_ITEM_LEVELS_PER_YEAR + ladder_item_levels(sim->world_stage);
    rarity_bonus = (fx)((i64)rarity_bonus * ladder_rarity_percent(sim->world_stage) / 100);
    for (u32 i = 0; i < CAMP_STOCK_SIZE; ++i)
        item_generate(&c->stock[i], &r, ilvl + (u32)rng_range(&r, 0, 2), rarity_bonus);
    c->stock_sold = 0;
    c->restocks++;
    c->bosses_seen = bosses_felled(sim);
    c->next_restock_tick = sim->tick + CAMP_RESTOCK_TICKS;
}

/* ---------------------------------------------------------------- arrival */

static bool earned_by(const SimState *sim, const PlayerState *ps, CampNpc npc)
{
    if (sim->debug_unlocks || sim->campaign_stage > CAMPAIGN_STAGE_CRYPT) return true;  /* they stayed */
    switch (npc) {
    case NPC_PEDLAR:     return ps->elites_slain > 0 || ps->grounds_cleared > 0 || ps->kills >= 30;
    case NPC_RUNESMITH:  return ps->crypt_lords_slain > 0 || sim->world_stage > 0;
    case NPC_CHRONICLER: return ps->spell_pages > 0 || (ps->discoveries & DISC_DUNGEON);
    default:             return false;
    }
}

static bool earned(const SimState *sim, CampNpc npc)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat)
        if (earned_by(sim, sim_seat(sim, seat), npc)) return true;
    return false;
}

void camp_npc_init(SimState *sim)
{
    sim->camp = (CampState){ 0 };
    place_spots(sim);
}

bool camp_npc_arrived(const SimState *sim, CampNpc npc)
{
    return (sim->camp.arrived >> npc) & 1u;
}

void camp_npc_update(SimState *sim)
{
    CampState *c = &sim->camp;
    for (u32 n = 0; n < NPC_COUNT; ++n) {
        if (camp_npc_arrived(sim, (CampNpc)n) || !earned(sim, (CampNpc)n)) continue;
        c->arrived |= (u8)(1u << n);
        if (n == NPC_PEDLAR) restock(sim);
        const CampSpot *s = &c->spot[n];
        sim_push_event(sim, SIM_EVENT_NPC_ARRIVED, v3fx(s->x, world_height(sim->world_seed, s->x, s->z), s->z), (i32)n);
    }
    if (camp_npc_arrived(sim, NPC_PEDLAR)
        && (sim->tick >= c->next_restock_tick || bosses_felled(sim) != c->bosses_seen))
        restock(sim);
}

int camp_npc_in_reach(const SimState *sim)
{
    const Entity *p = sim_player(sim);
    if (p->health <= 0 || sim->dungeon.active) return -1;
    for (u32 n = 0; n < NPC_COUNT; ++n) {
        if (!camp_npc_arrived(sim, (CampNpc)n)) continue;
        const CampSpot *s = &sim->camp.spot[n];
        if (sim_distance_xz(p->pos, v3fx(s->x, 0, s->z)) <= CAMP_NPC_REACH) return (int)n;
    }
    return -1;
}

/* ----------------------------------------------------------------- prices */

static const u32 BUY_BASE[RARITY_COUNT] = { 45, 140, 380 };

u32 camp_buy_price(const Item *item)
{
    if (!item->present) return UINT32_MAX;
    u32 price = BUY_BASE[item->rarity] + item->item_level * (4u + 4u * item->rarity);
    return item->relic ? price * 2u : price;   /* a relic changes a build: it costs like it */
}

u32 camp_sell_price(const Item *item)
{
    if (!item->present) return 0;
    return PG_MAX(camp_buy_price(item) / 5u, 3u);
}

static const SpellRune *pouch_rune(const SimState *sim, u32 index)
{
    if (index >= SPELLCRAFT_POUCH_SIZE) return NULL;
    const SpellRune *r = &sim->player.rune_pouch[index];
    return r->kind != SRUNE_NONE ? r : NULL;
}

u32 camp_refine_cost(const SimState *sim, u32 pouch_index)
{
    const SpellRune *r = pouch_rune(sim, pouch_index);
    if (!r || r->rarity + 1u >= RARITY_COUNT) return UINT32_MAX;
    return (r->rarity == RARITY_GREEN ? 90u : 260u) + 35u * sim->camp.smith_works;
}

u32 camp_reforge_cost(const SimState *sim, u32 pouch_index)
{
    const SpellRune *r = pouch_rune(sim, pouch_index);
    if (!r) return UINT32_MAX;
    return 60u + 25u * r->rarity + 20u * sim->camp.smith_works;
}

bool camp_contract_available(const SimState *sim)
{
    const PlayerState *ps = &sim->player;
    return camp_npc_arrived(sim, NPC_CHRONICLER) && !ps->campaign_won && sim->camp.contract_bonus == 0;
}

/* ---------------------------------------------------------------- service */

static bool pay(SimState *sim, u32 cost)
{
    PlayerState *ps = &sim->player;
    if (cost == UINT32_MAX) return false;
    if (ps->gold == UINT32_MAX) return true;   /* debug runs and infinite-gold tuning */
    if (ps->gold < cost) return false;
    ps->gold -= cost;
    return true;
}

static Vec3fx npc_pos(const SimState *sim, CampNpc npc)
{
    const CampSpot *s = &sim->camp.spot[npc];
    return v3fx(s->x, world_height(sim->world_seed, s->x, s->z), s->z);
}

bool camp_npc_command(SimState *sim, u32 arg)
{
    PlayerState *ps = &sim->player;
    CampState *c = &sim->camp;
    u32 op = arg >> 5, param = arg & 31u;
    static const u8 SERVED_BY[NPC_OP_COUNT] = { NPC_PEDLAR, NPC_PEDLAR, NPC_RUNESMITH, NPC_RUNESMITH, NPC_CHRONICLER, NPC_CHRONICLER };
    if (op >= NPC_OP_COUNT) return false;
    CampNpc npc = (CampNpc)SERVED_BY[op];
    if (camp_npc_in_reach(sim) != (int)npc) return false;

    switch ((NpcOp)op) {
    case NPC_OP_BUY: {
        if (param >= CAMP_STOCK_SIZE || ((c->stock_sold >> param) & 1u)) return false;
        Item *space = NULL;
        for (int i = 0; i < PLAYER_BAG_SIZE && !space; ++i)
            if (!ps->bag[i].present) space = &ps->bag[i];
        if (!space || !pay(sim, camp_buy_price(&c->stock[param]))) return false;
        *space = c->stock[param];
        c->stock_sold |= (u8)(1u << param);
        break;
    }
    case NPC_OP_SELL: {
        if (param >= PLAYER_BAG_SIZE || !ps->bag[param].present) return false;
        u32 gold = camp_sell_price(&ps->bag[param]);
        if (ps->gold != UINT32_MAX) ps->gold += gold;
        ps->bag[param] = (Item){ 0 };
        sim_push_event(sim, SIM_EVENT_GOLD, npc_pos(sim, npc), (i32)gold);
        break;
    }
    case NPC_OP_QUEST: {
        int quest = sim_quest_offered(sim);
        if (quest < 0 || !sim_quest_start(sim, (u32)quest)) return false;
        break;
    }
    case NPC_OP_REFINE:
        if (!pay(sim, camp_refine_cost(sim, param))) return false;
        spell_rune_promote(&ps->rune_pouch[param]);
        c->smith_works++;
        break;
    case NPC_OP_REFORGE: {
        if (!pay(sim, camp_reforge_cost(sim, param))) return false;
        SpellRune *rune = &ps->rune_pouch[param];
        Rng r;
        rng_seed(&r, rng_derive_seed(sim->seed, "camp-reforge") ^ ((u64)c->smith_works * 0xC2B2AE3D27D4EB4Full), 13);
        /* any other kind: one roll over the kinds minus its own */
        u32 kind = (u32)rng_range(&r, 1, SRUNE_KIND_COUNT - 2);
        if (kind >= rune->kind) kind++;
        rune->kind = (u8)kind;
        rune->flipped = 0;
        c->smith_works++;
        break;
    }
    case NPC_OP_CONTRACT:
        if (!camp_contract_available(sim)) return false;
        c->contract_bonus = CAMP_CONTRACT_BONUS;
        if (ps->bounty_kind == BOUNTY_NONE) {
            sim->next_bounty_tick = sim->tick;   /* the objectives pick one this tick */
        } else {   /* his seal on the running bounty: more gold and a fresh deadline */
            ps->bounty_reward_gold += ps->bounty_reward_gold * CAMP_CONTRACT_BONUS / 100u;
            ps->bounty_expires_tick = sim->tick + TUNE_BOUNTY_DURATION_TICKS;
        }
        break;
    default:
        return false;
    }
    sim_push_event_flags(sim, SIM_EVENT_NPC_TRADE, npc_pos(sim, npc), (i32)op, (u16)npc);
    return true;
}

/* ------------------------------------------------------------------- hash */

void camp_npc_hash(Hasher *h, const CampState *c)
{
    hasher_u8(h, c->arrived);
    hasher_u8(h, c->stock_sold);
    hasher_u8(h, c->contract_bonus);
    hasher_u8(h, c->bosses_seen);
    hasher_u16(h, c->restocks);
    hasher_u16(h, c->smith_works);
    hasher_u32(h, c->next_restock_tick);
    /* the stock is hashed by sim_hash, with the other items */
}
