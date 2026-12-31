/* Tests for materials, crafting, armor sets and accessories.
 * Run: ctest, or the polygame_crafting_tests executable directly. */
#include "../src/sim/sim_internal.h"   /* white-box: hits and spawns directly */
#include "../src/sim/crafting.h"
#include "../src/sim/economy.h"
#include "../src/sim/tuning.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); g_failures++; } \
} while (0)

/* An empty clearing: no dummies, no packs. */
static SimState *new_clearing(u64 seed, u32 players)
{
    SimState *s = malloc(sizeof *s);
    if (!s) abort();
    sim_init_party(s, seed, CAMPAIGN_STAGE_CRYPT, players);
    s->next_spawn_tick = UINT32_MAX;
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    SimInput none[SIM_MAX_PLAYERS] = { 0 };
    sim_step(s, none);
    return s;
}

static void step_n(SimState *s, SimInput in, u32 n)
{
    SimInput all[SIM_MAX_PLAYERS] = { in };
    for (u32 i = 0; i < n; ++i) sim_step(s, all);
}

static void command(SimState *s, SimCommand c, u32 arg)
{
    step_n(s, (SimInput){ .command = (u8)c, .command_arg = (u8)arg }, 1);
}

static Entity *spawn_near(SimState *s, u32 seat, MobKind kind, fx metres)
{
    Vec3fx at = s->entities[seat].pos;
    at.z += metres;
    return sim_spawn_mob(s, kind, TEAM_MONSTER, at);
}

static Hit kill_hit(u32 seat) { return (Hit){ 1000000, 0, TEAM_PLAYER, DAMAGE_PHYSICAL, 100, 0, 0, (u8)seat }; }

static void clear_loot(SimState *s)
{
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].kind != ENTITY_PLAYER) s->entities[i].flags |= ENTITY_FLAG_REMOVE;
    sim_remove_flagged(s);
}

static Item trinket(AccessoryId id)
{
    return (Item){ .present = 1, .slot = ITEM_SLOT_ACCESSORY, .rarity = accessory_def(id)->rarity, .item_level = 1, .accessory = (u8)id };
}

static Item armor_piece(ArmorSet set, ItemSlot slot, u32 level)
{
    return (Item){ .present = 1, .slot = (u8)slot, .rarity = armor_set_def(set)->rarity, .item_level = level, .armor = (u8)set };
}

static u32 count_events(const SimState *s, SimEventType type, i32 amount, u32 since)
{
    u32 n = 0;
    for (u32 i = since; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        n += ev->type == type && ev->amount == amount;
    }
    return n;
}

static u32 recipe_of(ArmorSet set, ItemSlot slot, AccessoryId id)
{
    Recipe r;
    for (u32 i = 0; recipe_get(i, &r); ++i)
        if (id ? r.accessory == id : r.armor == set && r.slot == slot) return i;
    CHECK(!"no such recipe");
    return 0;
}

static void pay_for(SimState *s, u32 recipe)
{
    Recipe r;
    CHECK(recipe_get(recipe, &r));
    for (u32 i = 0; i < CRAFT_COST_MAX; ++i)
        s->player.materials[r.cost[i].material] = (u16)(s->player.materials[r.cost[i].material] + r.cost[i].count);
}

/* ------------------------------------------------------------------- tables */

static void test_tables(void)
{
    /* every material has a name, and somebody who carries it or a market that sells it */
    bool dropped[MATERIAL_COUNT] = { false }, used[MATERIAL_COUNT] = { false };
    for (u32 k = 1; k < MOB_KIND_COUNT; ++k)
        for (u32 i = 0; i < MATERIAL_DROPS_MAX; ++i) {
            const MaterialDrop *d = &mob_drops((MobKind)k)->material[i];
            dropped[d->material] = true;
            CHECK(!d->material || (d->percent && d->min && d->min <= d->max));
        }
    dropped[land_drop(CORRUPTION_BLIGHT).material] = dropped[land_drop(CORRUPTION_HEX).material] = true;

    CHECK(recipe_count() <= 256u);   /* the number travels in a command's argument */
    bool made[ACCESSORY_COUNT] = { false };
    Recipe r;
    for (u32 i = 0; recipe_get(i, &r); ++i) {
        CHECK((r.armor != 0) != (r.accessory != 0));
        CHECK(r.cost[0].material && r.cost[0].count);
        for (u32 c = 0; c < CRAFT_COST_MAX; ++c) used[r.cost[c].material] = true;
        made[r.accessory] = true;
    }
    CHECK(MATERIAL_COUNT <= 32);     /* five bits of cmd_material_arg */
    for (u32 m = 1; m < MATERIAL_COUNT; ++m) {
        const MaterialDef *d = material_def((MaterialId)m);
        CHECK(d->name[0] && d->source[0]);
        CHECK(dropped[m] || d->good >= 0);
        CHECK(used[m]);
    }
    /* every accessory is either somebody's or can be made */
    for (u32 a = 1; a < ACCESSORY_COUNT; ++a) {
        bool found = false;
        for (u32 k = 1; k < MOB_KIND_COUNT; ++k) found |= mob_drops((MobKind)k)->accessory == a;
        CHECK(found != made[a]);
        CHECK(accessory_def((AccessoryId)a)->name[0] && accessory_def((AccessoryId)a)->rule[0]);
    }
    /* one boss pays for one whole set */
    static const MaterialId TROPHY[] = { MATERIAL_KING_SHARD, MATERIAL_WYRM_SCALE, MATERIAL_ROT_HEART, MATERIAL_CRONE_FEATHER, MATERIAL_TROLL_HEART };
    for (u32 t = 0; t < ARRAY_COUNT(TROPHY); ++t) {
        u32 need = 0;
        for (u32 i = 0; recipe_get(i, &r); ++i)
            for (u32 c = 0; c < CRAFT_COST_MAX; ++c) if (r.cost[c].material == TROPHY[t]) need += r.cost[c].count;
        CHECK(need > 0 && need <= 8);
    }
}

/* -------------------------------------------------------------------- drops */

static void test_monsters_carry_materials(void)
{
    SimState *s = new_clearing(5, 1);
    u32 gear = 0, fangs = 0;
    for (int i = 0; i < 400; ++i) {
        sim_apply_damage(s, spawn_near(s, 0, MOB_WOLF, FX_INT(30)), kill_hit(0));
        for (u32 e = 0; e < s->entity_count; ++e) {
            const Entity *l = &s->entities[e];
            if (l->kind != ENTITY_LOOT || l->rune.kind != SRUNE_NONE) continue;
            if (l->item.accessory) { fangs++; CHECK(l->item.accessory == ACCESSORY_PACK_FANG && l->item.slot == ITEM_SLOT_ACCESSORY); continue; }
            gear++;
            CHECK(!(ITEM_ARMOR & (1u << l->item.slot)));   /* armor is crafted */
        }
        clear_loot(s);
    }
    CHECK(s->player.materials[MATERIAL_PELT] > 200);
    CHECK(s->player.materials[MATERIAL_TROLLHIDE] == 0);
    CHECK(gear > 0 && gear < 200);
    CHECK(fangs > 0 && fangs < 30);
    CHECK(s->player.materials[MATERIAL_NONE] == 0);

    /* the pile has an end */
    s->player.materials[MATERIAL_TROLLHIDE] = MATERIAL_PILE_MAX - 1;
    sim_apply_damage(s, spawn_near(s, 0, MOB_TROLL, FX_INT(30)), kill_hit(0));
    CHECK(s->player.materials[MATERIAL_TROLLHIDE] == MATERIAL_PILE_MAX);
    free(s);
}

static void test_everyone_gets_their_share(void)
{
    SimState *s = new_clearing(6, 3);
    sim_apply_damage(s, spawn_near(s, 0, MOB_TROLL, FX_INT(20)), kill_hit(1));
    for (u32 p = 0; p < 3; ++p) CHECK(sim_seat(s, p)->materials[MATERIAL_TROLLHIDE] >= 3);
    CHECK(s->active_player == 0);

    /* a penny is worth more to the one who wears it */
    sim_seat_mut(s, 2)->accessories[0] = trinket(ACCESSORY_GRAVE_PENNY);
    u32 before[3];
    for (u32 p = 0; p < 3; ++p) before[p] = sim_seat(s, p)->materials[MATERIAL_TROLLHIDE];
    for (int i = 0; i < 20; ++i) sim_apply_damage(s, spawn_near(s, 0, MOB_TROLL, FX_INT(20)), kill_hit(0));
    CHECK(sim_seat(s, 0)->materials[MATERIAL_TROLLHIDE] - before[0] == sim_seat(s, 1)->materials[MATERIAL_TROLLHIDE] - before[1]);
    CHECK(sim_seat(s, 2)->materials[MATERIAL_TROLLHIDE] - before[2] > sim_seat(s, 0)->materials[MATERIAL_TROLLHIDE] - before[0]);
    free(s);
}

/* ----------------------------------------------------------------- crafting */

static void go_to_bench(SimState *s)
{
    const CampSpot *bench = &s->camp.spot[CAMP_SPOT_BENCH];
    s->entities[0].pos.x = bench->x;
    s->entities[0].pos.z = bench->z + FX_ONE;
    s->entities[0].pos.y = sim_ground_at(s, s->entities[0].pos.x, s->entities[0].pos.z);
}

static void test_crafting(void)
{
    SimState *s = new_clearing(7, 1);
    const Vec3fx start = s->entities[0].pos;
    const CampSpot *bench = &s->camp.spot[CAMP_SPOT_BENCH];
    CHECK(!sim_at_workbench(s) || sim_distance_xz(start, v3fx(bench->x, 0, bench->z)) <= CRAFT_BENCH_REACH);
    go_to_bench(s);
    CHECK(sim_at_workbench(s) && sim_player_at_camp(s));
    const u32 robe = recipe_of(ARMOR_WOLFPELT, ITEM_SLOT_ROBE, ACCESSORY_NONE);

    CHECK(sim_craft_check(s, robe) == CRAFT_NO_MATERIALS);
    command(s, CMD_CRAFT, robe);
    CHECK(!s->player.bag[0].present);

    pay_for(s, robe);
    s->player.materials[MATERIAL_PELT] += 1;
    CHECK(sim_craft_check(s, robe) == CRAFT_OK);
    const Vec3fx home = s->entities[0].pos;
    s->entities[0].pos.x += FX_INT(60);
    CHECK(sim_craft_check(s, robe) == CRAFT_NO_BENCH);
    s->entities[0].pos = home;

    u32 since = s->event_count;
    command(s, CMD_CRAFT, robe);
    const Item *made = &s->player.bag[0];
    CHECK(made->present && made->armor == ARMOR_WOLFPELT && made->slot == ITEM_SLOT_ROBE && !made->relic && made->affix_count > 0);
    CHECK(s->player.materials[MATERIAL_PELT] == 1 && s->player.materials[MATERIAL_BONE] == 0);
    CHECK(count_events(s, SIM_EVENT_CRAFT, (i32)robe, since) == 1);

    /* a full bag, and a number that is no recipe */
    pay_for(s, robe);
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) s->player.bag[i] = *made;
    CHECK(sim_craft_check(s, robe) == CRAFT_BAG_FULL);
    u64 before = s->player.materials[MATERIAL_PELT];
    command(s, CMD_CRAFT, robe);
    command(s, CMD_CRAFT, 255);
    CHECK(s->player.materials[MATERIAL_PELT] == before);

    /* two accessories become one, also with a full bag */
    const u32 wings = recipe_of(ARMOR_NONE, 0, ACCESSORY_STORMWINGS);
    pay_for(s, wings);
    CHECK(sim_craft_check(s, wings) == CRAFT_NO_PART);
    s->player.bag[3] = trinket(ACCESSORY_BOTTLED_WISP);
    CHECK(sim_craft_check(s, wings) == CRAFT_NO_PART);
    s->player.bag[9] = trinket(ACCESSORY_MOTH_MANTLE);
    CHECK(sim_craft_check(s, wings) == CRAFT_OK);
    command(s, CMD_CRAFT, wings);
    CHECK(s->player.bag[3].accessory == ACCESSORY_STORMWINGS && !s->player.bag[9].present);
    CHECK(s->player.materials[MATERIAL_HEX_SILVER] == 0);
    free(s);
}

static void test_every_recipe_can_be_made(void)
{
    SimState *s = new_clearing(8, 1);
    go_to_bench(s);
    Recipe r;
    for (u32 i = 0; recipe_get(i, &r); ++i) {
        memset(s->player.bag, 0, sizeof s->player.bag);
        pay_for(s, i);
        for (u32 p = 0; p < 2; ++p) if (r.part[p]) s->player.bag[p] = trinket((AccessoryId)r.part[p]);
        CHECK(sim_craft_check(s, i) == CRAFT_OK);
        command(s, CMD_CRAFT, i);
        const Item *it = &s->player.bag[0];
        CHECK(it->present && it->armor == r.armor && it->accessory == r.accessory);
        if (r.armor) CHECK(it->slot == r.slot && it->rarity >= armor_set_def((ArmorSet)r.armor)->rarity);
        for (u32 m = 0; m < MATERIAL_COUNT; ++m) CHECK(s->player.materials[m] == 0);
    }
    free(s);
}

/* -------------------------------------------------------------------- armor */

static void test_armor_sets(void)
{
    SimState *s = new_clearing(9, 1);
    ModifierList mods;
    character_modifiers(s, &mods);
    const i32 bare = fx_to_int(character_stat(&mods, STAT_MAX_HEALTH));
    for (u32 slot = ITEM_SLOT_HOOD; slot <= ITEM_SLOT_BOOTS; ++slot) {
        CHECK(armor_set_worn(s->player.equipped) == ARMOR_NONE);
        s->player.equipped[slot] = armor_piece(ARMOR_TROLLHIDE, (ItemSlot)slot, 1);
    }
    CHECK(armor_set_worn(s->player.equipped) == ARMOR_TROLLHIDE && armor_pieces_worn(s->player.equipped, ARMOR_TROLLHIDE) == 3);
    character_modifiers(s, &mods);
    CHECK(fx_to_int(character_stat(&mods, STAT_MAX_HEALTH)) > bare + 48);          /* 24 + 12 + 12, and 15 % on top */
    s->player.equipped[ITEM_SLOT_HOOD] = armor_piece(ARMOR_WOLFPELT, ITEM_SLOT_HOOD, 1);
    CHECK(armor_set_worn(s->player.equipped) == ARMOR_NONE);

    /* a piece grows with the run */
    i32 low, high;
    fx value_low, value_high;
    Item a = armor_piece(ARMOR_HOLLOW, ITEM_SLOT_ROBE, 1), b = armor_piece(ARMOR_HOLLOW, ITEM_SLOT_ROBE, 30);
    armor_piece_stats(&a, &low, &value_low);
    armor_piece_stats(&b, &high, &value_high);
    CHECK(low == armor_set_def(ARMOR_HOLLOW)->health && high > low * 4 && value_high > value_low);

    /* the bonus reaches the spells it names and no others */
    for (u32 set = 1; set < ARMOR_SET_COUNT; ++set) {
        for (u32 slot = ITEM_SLOT_HOOD; slot <= ITEM_SLOT_BOOTS; ++slot)
            s->player.equipped[slot] = armor_piece((ArmorSet)set, (ItemSlot)slot, 1);
        const u16 need = armor_set_def((ArmorSet)set)->spell.tags;
        for (u32 id = 1; id < SPELL_COUNT; ++id) {
            SpellEffects none = { 0 }, eff = { 0 };
            const SpellDef *def = spell_def((SpellId)id);
            armor_apply(s->player.equipped, def, &eff);
            const u16 tags = (u16)((def->tags & (TAG_PHYSICAL - 1u)) | damage_type_tag(def->damage_type));
            if ((tags & need) != need) CHECK(memcmp(&none, &eff, sizeof eff) == 0);
            else if (set == ARMOR_HOLLOW) CHECK(eff.echo_damage == 25);
        }
    }
    free(s);
}

/* -------------------------------------------------------------- accessories */

static void test_wearing(void)
{
    SimState *s = new_clearing(10, 1);
    static const AccessoryId BAG[] = { ACCESSORY_PACK_FANG, ACCESSORY_PACK_FANG, ACCESSORY_BOTTLED_WISP, ACCESSORY_LODESTONE, ACCESSORY_BONE_WHISTLE };
    for (u32 i = 0; i < ARRAY_COUNT(BAG); ++i) s->player.bag[i] = trinket(BAG[i]);
    CHECK(sim_accessory_slots(s) == 3);
    for (u32 i = 0; i < ARRAY_COUNT(BAG); ++i) command(s, CMD_EQUIP, i);
    CHECK(!s->player.bag[0].present && s->player.bag[1].present);         /* each kind once */
    CHECK(s->player.accessories[2].accessory == ACCESSORY_LODESTONE);
    CHECK(s->player.bag[4].present && !s->player.accessories[3].present); /* three places */
    s->player.crypt_lords_slain = 1;
    command(s, CMD_EQUIP, 4);
    CHECK(s->player.accessories[3].accessory == ACCESSORY_BONE_WHISTLE);

    command(s, CMD_UNEQUIP, ITEM_SLOT_COUNT + 0);
    CHECK(!s->player.accessories[0].present && s->player.bag[0].accessory == ACCESSORY_PACK_FANG);
    command(s, CMD_UNEQUIP, ITEM_SLOT_COUNT + ACCESSORY_SLOTS);           /* no such place */
    /* a part and its combination do not add up */
    s->player.accessories[0] = trinket(ACCESSORY_STORMWINGS);
    CHECK(accessory_effects(s->player.accessories).air_jumps == 2);
    free(s);
}

/* Highest point above the start with a second press of jump on the way up. */
static fx jump_height(SimState *s, u32 *air_ticks)
{
    step_n(s, (SimInput){ 0 }, 60);
    const fx floor = s->entities[0].pos.y;
    fx top = 0;
    *air_ticks = 0;
    for (u32 t = 0; t < 600; ++t) {
        const bool press = t < 2 || t >= 18;     /* let go once, then hold */
        step_n(s, (SimInput){ .buttons = press ? BUTTON_JUMP : 0 }, 1);
        top = PG_MAX(top, s->entities[0].pos.y - floor);
        if (s->player.grounded && t > 2) break;
        ++*air_ticks;
    }
    return top;
}

static void test_jumps(void)
{
    SimState *s = new_clearing(11, 1);
    u32 plain_ticks, ticks;
    const fx plain = jump_height(s, &plain_ticks);
    s->player.accessories[0] = trinket(ACCESSORY_BOTTLED_WISP);
    CHECK(jump_height(s, &ticks) > plain + plain / 3);
    CHECK(s->player.air_jumps_used <= 1);
    s->player.accessories[0] = trinket(ACCESSORY_MOTH_MANTLE);
    CHECK(jump_height(s, &ticks) == plain && ticks > plain_ticks + 10);
    free(s);
}

static void test_dash(void)
{
    SimState *s = new_clearing(12, 1);
    step_n(s, (SimInput){ .buttons = BUTTON_DASH, .move_z = 127 }, 1);
    const u32 plain = s->player.dash_cooldown_left;
    step_n(s, (SimInput){ 0 }, 120);
    s->player.accessories[0] = trinket(ACCESSORY_PACK_FANG);
    s->player.accessories[1] = trinket(ACCESSORY_RAMMING_TUSK);
    /* three metres ahead, in the way */
    Entity *troll = spawn_near(s, 0, MOB_TROLL, FX_INT(3));
    const u32 id = troll->id;
    u32 since = s->event_count;
    step_n(s, (SimInput){ .buttons = BUTTON_DASH, .move_z = 127 }, 1);
    CHECK(s->player.dash_cooldown_left < plain);
    step_n(s, (SimInput){ 0 }, TUNE_DASH_TICKS + 2);
    CHECK(count_events(s, SIM_EVENT_ACCESSORY, ACCESSORY_RAMMING_TUSK, since) == 1);
    for (u32 i = 0; i < s->entity_count; ++i)
        if (s->entities[i].id == id) CHECK(s->entities[i].health < s->entities[i].max_health);
    free(s);
}

static Hit blow(i32 amount) { return (Hit){ amount, 0, TEAM_MONSTER, DAMAGE_PHYSICAL, 100, 0, 0, 0 }; }

static void test_blows(void)
{
    SimState *s = new_clearing(13, 2);
    sim_seat_mut(s, 1)->accessories[0] = trinket(ACCESSORY_BRAMBLE_BAND);
    sim_seat_mut(s, 1)->accessories[1] = trinket(ACCESSORY_BOTTLED_STORM);
    sim_seat_mut(s, 1)->accessories[2] = trinket(ACCESSORY_LAST_BREATH);
    Entity *close = spawn_near(s, 1, MOB_TROLL, FX_RATIO(15, 10));
    Entity *away  = spawn_near(s, 1, MOB_TROLL, FX_RATIO(-52, 10));
    Entity *far   = spawn_near(s, 1, MOB_TROLL, FX_INT(12));

    /* a companion's thorns are not mine */
    sim_apply_damage(s, &s->entities[0], blow(5));
    CHECK(close->health == close->max_health);

    sim_apply_damage(s, &s->entities[1], blow(5));
    CHECK(close->health < close->max_health && away->health < away->max_health && far->health == far->max_health);
    CHECK(sim_seat(s, 1)->storm_ticks > 0 && sim_seat(s, 0)->storm_ticks == 0);
    const i32 away_after = away->health, close_after = close->health;
    sim_apply_damage(s, &s->entities[1], blow(5));
    CHECK(away->health == away_after && close->health < close_after);     /* the storm gathers, thorns stay */

    /* one deadly blow, then the next one counts */
    sim_apply_damage(s, &s->entities[1], blow(100000));
    CHECK(s->entities[1].health == s->entities[1].max_health * 35 / 100);
    sim_apply_damage(s, &s->entities[1], blow(100000));
    CHECK(s->entities[1].health <= 0);
    CHECK(s->active_player == 0);
    free(s);
}

static void test_healing(void)
{
    SimState *s = new_clearing(14, 1);
    s->entities[0].health = 10;
    s->player.accessories[0] = trinket(ACCESSORY_GHOULS_HEART);
    sim_apply_damage(s, spawn_near(s, 0, MOB_WOLF, FX_INT(30)), kill_hit(0));
    const i32 fed = s->entities[0].health;
    CHECK(fed > 10);
    s->player.accessories[0] = trinket(ACCESSORY_TROLL_BLOOD);
    clear_loot(s);
    step_n(s, (SimInput){ 0 }, TUNE_PLAYER_REGEN_TICKS);
    CHECK(s->entities[0].health == fed + 3);
    free(s);
}

static void test_lodestone(void)
{
    SimState *s = new_clearing(15, 1);
    sim_drop_accessory(s, v3fx_add(s->entities[0].pos, v3fx(0, 0, FX_INT(4))), ACCESSORY_PACK_FANG);
    step_n(s, (SimInput){ 0 }, 90);
    CHECK(!s->player.bag[0].present);
    s->player.accessories[0] = trinket(ACCESSORY_LODESTONE);
    step_n(s, (SimInput){ 0 }, 90);
    CHECK(s->player.bag[0].accessory == ACCESSORY_PACK_FANG);
    free(s);
}

/* ------------------------------------------------------------------ markets */

static void test_market_and_smithy(void)
{
    SimState *s = new_clearing(17, 1);
    CHECK(village_market_price(s, GOOD_PELTS) < 0);
    s->player.gold = 1000;
    s->player.materials[MATERIAL_PELT] = 20;
    command(s, CMD_SELL_MATERIAL, cmd_material_arg(MATERIAL_PELT, 8));    /* nobody here to buy */
    CHECK(s->player.materials[MATERIAL_PELT] == 20 && s->player.gold == 1000);

    Site site;
    CHECK(village_nearest_to_start(s->world_seed, &site));
    s->entities[0].pos = v3fx(site.x, world_height(s->world_seed, site.x, site.z), site.z);
    step_n(s, (SimInput){ 0 }, 60);   /* settlements wake twice a second */
    CHECK(village_market_price(s, GOOD_PELTS) > 0);
    s->player.gold = 1000;

    const i32 stock = village_market_stock(s, GOOD_PELTS);
    command(s, CMD_SELL_MATERIAL, cmd_material_arg(MATERIAL_PELT, 8));
    CHECK(s->player.materials[MATERIAL_PELT] == 12 && s->player.gold > 1000);
    CHECK(village_market_stock(s, GOOD_PELTS) == stock + 8);
    const u32 rich = s->player.gold;
    command(s, CMD_BUY_MATERIAL, cmd_material_arg(MATERIAL_PELT, 3));
    CHECK(s->player.materials[MATERIAL_PELT] == 15 && s->player.gold < rich);
    CHECK(village_market_stock(s, GOOD_PELTS) == stock + 5);

    command(s, CMD_SELL_MATERIAL, cmd_material_arg(MATERIAL_BONE, 1));    /* no market knows bones */
    s->player.materials[MATERIAL_BONE] = 5;
    command(s, CMD_SELL_MATERIAL, cmd_material_arg(MATERIAL_BONE, 1));
    CHECK(s->player.materials[MATERIAL_BONE] == 5);
    s->player.gold = 0;
    command(s, CMD_BUY_MATERIAL, cmd_material_arg(MATERIAL_PELT, 1));
    CHECK(s->player.materials[MATERIAL_PELT] == 15);

    /* a smith lets a mage use the anvil: at the anvil, not all over the place */
    const VillagePlan *plan = village_plan(s->world_seed, &site);
    CHECK(!sim_at_workbench(s));
    if (village_places_of(plan, PLACE_ANVIL)) {
        const VillagePlace *anvil = &plan->place[village_place_of(plan, PLACE_ANVIL, 0)];
        s->entities[0].pos = v3fx(anvil->x, anvil->y, anvil->z);
        CHECK(sim_at_workbench(s));
    }
    free(s);
}

/* -------------------------------------------------------------- determinism */

/* Two runs, same inputs, everything worn and every command in reach. */
static void test_same_inputs_same_run(void)
{
    SimState *a = new_clearing(16, 2), *b = new_clearing(16, 2);
    a->next_spawn_tick = b->next_spawn_tick = 0;
    go_to_bench(a);
    go_to_bench(b);
    for (u32 p = 0; p < 2; ++p)
        for (u32 i = 0; i < ACCESSORY_SLOTS; ++i) {
            Item it = trinket((AccessoryId)(1 + (p * ACCESSORY_SLOTS + i) % (ACCESSORY_COUNT - 1)));
            sim_seat_mut(a, p)->accessories[i] = sim_seat_mut(b, p)->accessories[i] = it;
            for (u32 m = 1; m < MATERIAL_COUNT; ++m) sim_seat_mut(a, p)->materials[m] = sim_seat_mut(b, p)->materials[m] = 60;
        }
    Rng r;
    rng_seed(&r, 16, 0);
    SimInput in[SIM_MAX_PLAYERS] = { 0 };
    for (u32 t = 0; t < 60 * 40; ++t) {
        for (u32 p = 0; p < 2; ++p) {
            in[p].command = CMD_NONE;
            if (t % 9u == p) {
                in[p].move_x    = (i8)rng_range(&r, -127, 127);
                in[p].move_z    = (i8)rng_range(&r, -127, 127);
                in[p].yaw_delta = (i16)rng_range(&r, -400, 400);
                in[p].buttons   = (u16)rng_next(&r);
            }
            if (t % 50u == p) {
                static const u8 COMMANDS[] = { CMD_CRAFT, CMD_EQUIP, CMD_UNEQUIP, CMD_BUY_MATERIAL, CMD_SELL_MATERIAL };
                in[p].command     = COMMANDS[rng_range(&r, 0, (i32)ARRAY_COUNT(COMMANDS) - 1)];
                in[p].command_arg = (u8)rng_range(&r, 0, 50);
            }
        }
        sim_step(a, in);
        sim_step(b, in);
        if (t % 40u == 0 && sim_hash(a) != sim_hash(b)) { CHECK(!"two equal runs parted"); break; }
    }
    CHECK(sim_hash(a) == sim_hash(b));
    const u64 whole = sim_hash(a);
    a->player.materials[MATERIAL_BONE] ^= 1;
    CHECK(sim_hash(a) != whole);
    printf("crafting run %016llx\n", (unsigned long long)whole);
    free(a); free(b);
}

int main(void)
{
    test_tables();
    test_monsters_carry_materials();
    test_everyone_gets_their_share();
    test_crafting();
    test_every_recipe_can_be_made();
    test_armor_sets();
    test_wearing();
    test_jumps();
    test_dash();
    test_blows();
    test_healing();
    test_lodestone();
    test_market_and_smithy();
    test_same_inputs_same_run();
    if (g_failures) { fprintf(stderr, "%d check(s) failed\n", g_failures); return 1; }
    printf("all crafting tests passed\n");
    return 0;
}
