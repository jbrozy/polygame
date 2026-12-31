#include "crafting.h"
#include "sim_internal.h"
#include "economy.h"
#include "ladder.h"
#include "tuning.h"

static const Recipe ACCESSORY_RECIPES[] = {
    { .accessory = ACCESSORY_MOTH_MANTLE,    .cost = { { MATERIAL_WISPLIGHT, 8 }, { MATERIAL_CLOTH, 4 }, { MATERIAL_HERBS, 4 } } },
    { .accessory = ACCESSORY_CLIMBING_CLAWS, .cost = { { MATERIAL_IRON, 5 }, { MATERIAL_PELT, 4 } } },
    { .accessory = ACCESSORY_LODESTONE,      .cost = { { MATERIAL_IRON, 8 }, { MATERIAL_WOOD, 4 } } },
    { .accessory = ACCESSORY_BRAMBLE_BAND,   .cost = { { MATERIAL_BONE, 8 }, { MATERIAL_HERBS, 6 } } },
    { .accessory = ACCESSORY_BONE_WHISTLE,   .cost = { { MATERIAL_BONE, 12 }, { MATERIAL_GRAVECLOTH, 4 }, { MATERIAL_WISPLIGHT, 2 } } },
    { .accessory = ACCESSORY_STORMWINGS,     .cost = { { MATERIAL_HEX_SILVER, 6 }, { MATERIAL_TOOLS, 1 } },
      .part = { ACCESSORY_BOTTLED_WISP, ACCESSORY_MOTH_MANTLE } },
    { .accessory = ACCESSORY_HUNTSMANS_KIT,  .cost = { { MATERIAL_PELT, 10 }, { MATERIAL_TOOLS, 1 } },
      .part = { ACCESSORY_PACK_FANG, ACCESSORY_CLIMBING_CLAWS } },
    { .accessory = ACCESSORY_OLD_WOOD_HEART, .cost = { { MATERIAL_WOOD, 12 }, { MATERIAL_ROT_RESIN, 6 }, { MATERIAL_TOOLS, 1 } },
      .part = { ACCESSORY_TROLL_BLOOD, ACCESSORY_GHOULS_HEART } },
    { .accessory = ACCESSORY_THUNDERBRAMBLE, .cost = { { MATERIAL_STORMGLASS, 6 }, { MATERIAL_TOOLS, 1 } },
      .part = { ACCESSORY_BRAMBLE_BAND, ACCESSORY_BOTTLED_STORM } },
    { .accessory = ACCESSORY_HOARDERS_CHAIN, .cost = { { MATERIAL_IRON, 8 }, { MATERIAL_LORD_BONE, 1 }, { MATERIAL_TOOLS, 1 } },
      .part = { ACCESSORY_LODESTONE, ACCESSORY_GRAVE_PENNY } },
};

u32 recipe_count(void) { return ARMOR_RECIPES + (u32)ARRAY_COUNT(ACCESSORY_RECIPES); }

bool recipe_get(u32 index, Recipe *out)
{
    if (index >= recipe_count()) return false;
    if (index >= ARMOR_RECIPES) { *out = ACCESSORY_RECIPES[index - ARMOR_RECIPES]; return true; }
    *out = (Recipe){ .armor = (u8)(1u + index / ARMOR_PIECES), .slot = (u8)(ITEM_SLOT_HOOD + index % ARMOR_PIECES) };
    const ArmorSetDef *d = armor_set_def((ArmorSet)out->armor);
    for (u32 i = 0; i < CRAFT_COST_MAX && d->cost[i].count; ++i) {
        u32 n = d->cost[i].count;
        out->cost[i].material = d->cost[i].material;
        out->cost[i].count    = (u8)(out->slot == ITEM_SLOT_ROBE ? (n * 3u + 1u) / 2u : n);
    }
    return true;
}

/* ------------------------------------------------------------- the bench */

bool sim_at_workbench(const SimState *sim)
{
    const Entity *mage = sim_player(sim);
    if (mage->health <= 0 || sim->dungeon.active) return false;
    const CampSpot *bench = &sim->camp.spot[CAMP_SPOT_BENCH];
    return sim->debug_unlocks || sim_distance_xz(mage->pos, v3fx(bench->x, 0, bench->z)) <= CRAFT_BENCH_REACH
        || village_mage_at(sim, PLACE_ANVIL, CRAFT_BENCH_REACH);
}

static int bag_find(const PlayerState *ps, u32 accessory)
{
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i)
        if (ps->bag[i].present && ps->bag[i].accessory == accessory) return i;
    return -1;
}

CraftCheck sim_craft_check(const SimState *sim, u32 recipe)
{
    Recipe r;
    const PlayerState *ps = &sim->player;
    if (!recipe_get(recipe, &r) || !sim_at_workbench(sim)) return CRAFT_NO_BENCH;
    if (!sim->debug_unlocks) {
        for (u32 i = 0; i < CRAFT_COST_MAX; ++i)
            if (ps->materials[r.cost[i].material] < r.cost[i].count) return CRAFT_NO_MATERIALS;
        for (u32 i = 0; i < 2; ++i)
            if (r.part[i] && bag_find(ps, r.part[i]) < 0) return CRAFT_NO_PART;
        if (r.part[0]) return CRAFT_OK;   /* the parts make room */
    }
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i)
        if (!ps->bag[i].present) return CRAFT_OK;
    return CRAFT_BAG_FULL;
}

/* Things made or carried out keep up with what the forest drops (sim.c). */
static u32 run_item_level(const SimState *sim, u32 stage)
{
    return 2u + age_years_lived(sim->tick) * TUNE_ITEM_LEVELS_PER_YEAR + ladder_item_levels(stage);
}

u32 sim_craft_item_level(const SimState *sim) { return run_item_level(sim, sim->world_stage); }

bool sim_craft_item(SimState *sim, u32 recipe)
{
    Recipe r;
    if (sim_craft_check(sim, recipe) != CRAFT_OK || !recipe_get(recipe, &r)) return false;
    PlayerState *ps = &sim->player;
    for (u32 i = 0; i < CRAFT_COST_MAX; ++i) {
        u16 *pile = &ps->materials[r.cost[i].material];
        *pile = (u16)(*pile - PG_MIN(*pile, r.cost[i].count));   /* a debug run may owe some */
    }
    for (u32 i = 0; i < 2; ++i) {
        int at = r.part[i] ? bag_find(ps, r.part[i]) : -1;
        if (at >= 0) ps->bag[at] = (Item){ 0 };
    }
    Item *space = NULL;
    for (int i = 0; i < PLAYER_BAG_SIZE && !space; ++i)
        if (!ps->bag[i].present) space = &ps->bag[i];
    if (!space) return false;

    const u32 level = sim_craft_item_level(sim);
    if (r.accessory) {
        accessory_generate(space, &sim->rng, (AccessoryId)r.accessory, level);
    } else {
        ModifierList mods;
        character_modifiers(sim, &mods);
        armor_generate(space, &sim->rng, (ArmorSet)r.armor, (ItemSlot)r.slot, level, character_stat(&mods, STAT_ITEM_RARITY));
    }
    sim_push_event_flags(sim, SIM_EVENT_CRAFT, sim_player(sim)->pos, (i32)recipe, space->rarity);
    return true;
}

void sim_trade_material(SimState *sim, u32 arg, bool buy)
{
    const u32 id = arg & 31u, n = (arg >> 5) + 1u;
    if (id >= MATERIAL_COUNT || material_def((MaterialId)id)->good < 0) return;
    const Good good = (Good)material_def((MaterialId)id)->good;
    u16 *pile = &sim->player.materials[id];
    if (buy ? *pile + n > MATERIAL_PILE_MAX : *pile < n) return;
    if (!(buy ? village_market_buy(sim, good, (i32)n) : village_market_sell(sim, good, (i32)n))) return;
    *pile = (u16)(buy ? *pile + n : *pile - n);
    sim_push_event_flags(sim, SIM_EVENT_MATERIAL_TRADE, sim_player(sim)->pos, (i32)id, (u16)(buy ? n : 0));
}

/* ------------------------------------------------------------------ drops */

static void share_material(SimState *sim, Vec3fx at, u32 material, u32 count)
{
    for (u32 s = 0; s < sim->player_count; ++s) {
        PlayerState *ps = sim_seat_mut(sim, s);
        u32 extra = count * accessory_effects(ps->accessories).more_materials;
        u32 roll  = extra ? (u32)rng_range(&sim->rng, 0, 99) : 0;
        u32 n     = count + (extra + roll) / 100u;
        ps->materials[material] = (u16)PG_MIN(ps->materials[material] + n, MATERIAL_PILE_MAX);
        sim_push_event_flags(sim, SIM_EVENT_MATERIAL, at, (i32)material, (u16)n);
        sim_last_event(sim)->seat = (u8)s;
    }
}

static void roll_material(SimState *sim, Vec3fx at, const MaterialDrop *d, u32 factor)
{
    if (!d->material) return;
    if ((u32)rng_range(&sim->rng, 0, 99) >= PG_MIN(d->percent * factor, 100u)) return;
    u32 n = (u32)rng_range(&sim->rng, d->min, d->max);
    share_material(sim, at, d->material, n * factor);
}

void sim_drop_materials(SimState *sim, MobKind kind, Corruption land, u32 elite_rank, Vec3fx at)
{
    const MobDrops *drops = mob_drops(kind);
    const u32 factor = material_elite_factor(elite_rank);
    for (u32 i = 0; i < MATERIAL_DROPS_MAX; ++i) roll_material(sim, at, &drops->material[i], factor);
    const MaterialDrop mark = land_drop(land);
    roll_material(sim, at, &mark, factor);
    if (drops->accessory && (u32)rng_range(&sim->rng, 0, 999) < drops->accessory_permille * factor)
        sim_drop_accessory(sim, at, (AccessoryId)drops->accessory);
}

void sim_drop_accessory(SimState *sim, Vec3fx at, AccessoryId id)
{
    at.x -= FX_RATIO(6, 10);   /* beside a rune or an item */
    at.y = sim_floor_at(sim, at);
    Entity *loot = sim_spawn_entity(sim, ENTITY_LOOT, at);
    if (!loot) return;
    accessory_generate(&loot->item, &sim->rng, id, run_item_level(sim, sim_stage_at(sim, at)));
    loot->radius      = TUNE_LOOT_PICKUP_RADIUS;
    loot->timer_ticks = TUNE_LOOT_LIFETIME_TICKS;
    sim_push_event_flags(sim, SIM_EVENT_LOOT_DROP, at, loot->item.rarity, SIM_EVENT_FLAG_RELIC);
}

/* ------------------------------------------------------------ what's worn */

u32 sim_accessory_slots(const SimState *sim)
{
    if (sim->debug_unlocks) return ACCESSORY_SLOTS;
    return PG_MIN(3u + (sim->player.crypt_lords_slain > 0) + (sim->world_stage >= 3u), (u32)ACCESSORY_SLOTS);
}
