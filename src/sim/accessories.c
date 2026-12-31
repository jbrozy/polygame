#include "accessories.h"

static const AccessoryDef ACCESSORIES[ACCESSORY_COUNT] = {
    [ACCESSORY_NONE] = { .name = "", .rule = "", .lore = "" },
    [ACCESSORY_PACK_FANG] = {
        "Packleader's Fang", "Your dash recharges 30% faster", "The pack still listens for it.", RARITY_GREEN,
        { .dash_quicker = 30 }, { { STAT_MOVE_SPEED, MOD_INCREASED, 0, 6 } } },
    [ACCESSORY_BOTTLED_WISP] = {
        "Wisp in a Bottle", "Jump once more in the air", "It wants out. It wants up.", RARITY_BLUE,
        { .air_jumps = 1 }, { { 0 } } },
    [ACCESSORY_RAMMING_TUSK] = {
        "Ramming Tusk", "Dashing tramples foes for 120% of your primary spell's hit", "Snapped off in an oak. The oak lost.", RARITY_BLUE,
        { .trample = 120 }, { { 0 } } },
    [ACCESSORY_TROLL_BLOOD] = {
        "Vial of Troll Blood", "You regenerate health 3 times as fast", "Shake it and it knits back together.", RARITY_BLUE,
        { .regen = 2 }, { { 0 } } },
    [ACCESSORY_GHOULS_HEART] = {
        "Ghoul's Heart", "Kills heal you for 2% of max health", "Still hungry.", RARITY_GREEN,
        { .kill_heal = 2 }, { { 0 } } },
    [ACCESSORY_GRAVE_PENNY] = {
        "Gravedigger's Penny", "Monsters carry 30% more materials and 25% more gold", "Paid to the ferryman, and taken back.", RARITY_BLUE,
        { .more_materials = 30, .more_gold = 25 }, { { 0 } } },
    [ACCESSORY_BOTTLED_STORM] = {
        "Bottled Storm", "Being struck hurls lightning at foes within 5 m for 150% of your primary spell's hit, every 4 s",
        "Hold it to your ear. Do not hold it to your ear.", RARITY_BLUE,
        { .storm = 150 }, { { 0 } } },
    [ACCESSORY_LAST_BREATH] = {
        "Phylactery Shard", "A deadly blow leaves you with 35% health instead, once every 4 minutes", "Someone else's way out.", RARITY_VIOLET,
        { .last_breath = 35 }, { { 0 } } },
    [ACCESSORY_MOTH_MANTLE] = {
        "Moth-Wing Mantle", "Hold jump to glide", "Dust of a thousand wings, all drawn to one light.", RARITY_BLUE,
        { .glide = 1 }, { { 0 } } },
    [ACCESSORY_CLIMBING_CLAWS] = {
        "Climbing Claws", "Climb walls twice as fast", "The badger was not consulted.", RARITY_GREEN,
        { .climb = 100 }, { { 0 } } },
    [ACCESSORY_LODESTONE] = {
        "Lodestone Charm", "Loot within 6 m comes to you", "Points at whatever you want most.", RARITY_GREEN,
        { .magnet = 6 }, { { 0 } } },
    [ACCESSORY_BRAMBLE_BAND] = {
        "Bramble Band", "Every blow you take tears at foes within 2.5 m for 150% of it", "It grew around the wrist by itself.", RARITY_GREEN,
        { .thorns = 150 }, { { 0 } } },
    [ACCESSORY_BONE_WHISTLE] = {
        "Bone Whistle", "Your minions hit harder", "Only the dead can hear it.", RARITY_BLUE,
        { 0 }, { { STAT_DAMAGE, MOD_MORE, TAG_MINION, 25 } } },
    [ACCESSORY_STORMWINGS] = {
        "Stormwings", "Jump twice more in the air; hold jump to glide", "The wisp found its wings.", RARITY_VIOLET,
        { .air_jumps = 2, .glide = 1 }, { { STAT_MOVE_SPEED, MOD_INCREASED, 0, 5 } } },
    [ACCESSORY_HUNTSMANS_KIT] = {
        "Huntsman's Kit", "Your dash recharges 40% faster; climb walls 2.5 times as fast", "Everything needed to never be prey.", RARITY_VIOLET,
        { .dash_quicker = 40, .climb = 150 }, { { STAT_MOVE_SPEED, MOD_INCREASED, 0, 10 } } },
    [ACCESSORY_OLD_WOOD_HEART] = {
        "Heart of the Old Wood", "You regenerate health 4 times as fast; kills heal you for 3% of max health", "It beats once a year.", RARITY_VIOLET,
        { .regen = 3, .kill_heal = 3 }, { { STAT_MAX_HEALTH, MOD_INCREASED, 0, 10 } } },
    [ACCESSORY_THUNDERBRAMBLE] = {
        "Thunderbramble", "Blows you take tear at foes within 2.5 m for 200%; every 4 s they also hurl lightning for 200% of your primary hit",
        "Planted where lightning struck twice.", RARITY_VIOLET,
        { .thorns = 200, .storm = 200 }, { { STAT_RES_PHYSICAL, MOD_FLAT, 0, 6 } } },
    [ACCESSORY_HOARDERS_CHAIN] = {
        "Hoarder's Chain", "Loot within 9 m comes to you; monsters carry 40% more materials and gold", "Every link was somebody's.", RARITY_VIOLET,
        { .magnet = 9, .more_materials = 40, .more_gold = 40 }, { { STAT_ITEM_RARITY, MOD_INCREASED, 0, 15 } } },
};

const AccessoryDef *accessory_def(AccessoryId id)
{
    if ((u32)id >= ACCESSORY_COUNT) id = ACCESSORY_NONE;
    return &ACCESSORIES[id];
}

void accessory_generate(Item *out, Rng *rng, AccessoryId id, u32 item_level)
{
    *out = (Item){ .present = 1, .slot = ITEM_SLOT_ACCESSORY, .item_level = PG_MAX(item_level, 1u) };
    out->accessory = (u8)id;
    out->rarity    = accessory_def(id)->rarity;
    item_roll_affixes(out, rng, ITEM_SLOT_AMULET, 1);
}

AccessoryEffects accessory_effects(const Item worn[ACCESSORY_SLOTS])
{
    AccessoryEffects all = { 0 };
    for (u32 i = 0; i < ACCESSORY_SLOTS; ++i) {
        if (!worn[i].present) continue;
        const AccessoryEffects *e = &accessory_def((AccessoryId)worn[i].accessory)->effects;
        all.air_jumps      = PG_MAX(all.air_jumps, e->air_jumps);
        all.glide          = PG_MAX(all.glide, e->glide);
        all.climb          = PG_MAX(all.climb, e->climb);
        all.dash_quicker   = PG_MAX(all.dash_quicker, e->dash_quicker);
        all.trample        = PG_MAX(all.trample, e->trample);
        all.regen          = PG_MAX(all.regen, e->regen);
        all.kill_heal      = PG_MAX(all.kill_heal, e->kill_heal);
        all.thorns         = PG_MAX(all.thorns, e->thorns);
        all.storm          = PG_MAX(all.storm, e->storm);
        all.magnet         = PG_MAX(all.magnet, e->magnet);
        all.more_materials = PG_MAX(all.more_materials, e->more_materials);
        all.more_gold      = PG_MAX(all.more_gold, e->more_gold);
        all.last_breath    = PG_MAX(all.last_breath, e->last_breath);
    }
    return all;
}

bool accessory_worn(const Item worn[ACCESSORY_SLOTS], AccessoryId id)
{
    for (u32 i = 0; i < ACCESSORY_SLOTS; ++i)
        if (worn[i].present && worn[i].accessory == id) return true;
    return false;
}

void accessory_add_modifiers(const Item *item, ModifierList *list)
{
    if (!item->present) return;
    const AccessoryDef *d = accessory_def((AccessoryId)item->accessory);
    for (u32 i = 0; i < ACCESSORY_MODS_MAX; ++i)
        if (d->mods[i].percent)
            modlist_add(list, (StatId)d->mods[i].stat, (ModOp)d->mods[i].op, FX_RATIO(d->mods[i].percent, 100),
                        d->mods[i].tags, SOURCE_GEAR, ITEM_SLOT_ACCESSORY);
    item_add_modifiers(item, list);
}
