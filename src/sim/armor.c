#include "armor.h"

#define ARMOR_HEALTH_GROWTH FX_RATIO(15, 100)   /* per item level, as the affixes do */
#define ARMOR_VALUE_GROWTH  FX_RATIO(4, 100)

static const ArmorSetDef SETS[ARMOR_SET_COUNT] = {
    [ARMOR_NONE] = { .name = "", .bonus = "" },
    [ARMOR_WOLFPELT] = {
        .name = "Wolfpelt", .rarity = RARITY_GREEN, .health = 12,
        .bonus = "20% more melee damage, 8% increased move speed",
        .piece = { STAT_MOVE_SPEED, MOD_INCREASED, 0, 2 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_MELEE, 20 }, { STAT_MOVE_SPEED, MOD_INCREASED, 0, 8 } },
        .cost = { { MATERIAL_PELT, 6 }, { MATERIAL_BONE, 2 } } },
    [ARMOR_BONEWARDEN] = {
        .name = "Bonewarden", .rarity = RARITY_GREEN, .health = 10,
        .bonus = "25% more minion damage; necrotic kills raise a skeleton 15% of the time",
        .piece = { STAT_DAMAGE, MOD_INCREASED, TAG_MINION, 8 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_MINION, 25 } },
        .spell = { .tags = TAG_NECROTIC, .raise_chance = 15 },
        .cost = { { MATERIAL_BONE, 8 }, { MATERIAL_GRAVECLOTH, 3 } } },
    [ARMOR_WISPWEAVE] = {
        .name = "Wispweave", .rarity = RARITY_BLUE, .health = 9,
        .bonus = "12% more projectile damage; projectiles arc to 1 more foe for 35% of the hit",
        .piece = { STAT_DAMAGE, MOD_INCREASED, TAG_PROJECTILE, 8 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_PROJECTILE, 12 } },
        .spell = { .tags = TAG_PROJECTILE, .chain_targets = 1, .chain_damage = 35 },
        .cost = { { MATERIAL_WISPLIGHT, 6 }, { MATERIAL_CLOTH, 4 } } },
    [ARMOR_TROLLHIDE] = {
        .name = "Trollhide", .rarity = RARITY_BLUE, .health = 24,
        .bonus = "15% more max health, +15% physical resistance",
        .piece = { STAT_RES_PHYSICAL, MOD_FLAT, 0, 4 },
        .set = { { STAT_MAX_HEALTH, MOD_MORE, 0, 15 }, { STAT_RES_PHYSICAL, MOD_FLAT, 0, 15 } },
        .cost = { { MATERIAL_TROLLHIDE, 5 }, { MATERIAL_IRON, 3 } } },
    [ARMOR_ROTWEAVE] = {
        .name = "Rotweave", .rarity = RARITY_BLUE, .health = 12,
        .bonus = "12% more necrotic damage; necrotic hits leech 3%",
        .piece = { STAT_DAMAGE, MOD_INCREASED, TAG_NECROTIC, 8 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_NECROTIC, 12 } },
        .spell = { .tags = TAG_NECROTIC, .leech = 3 },
        .cost = { { MATERIAL_ROT_RESIN, 6 }, { MATERIAL_GRAVECLOTH, 3 }, { MATERIAL_HERBS, 3 } } },
    [ARMOR_HEXSILVER] = {
        .name = "Hexsilver", .rarity = RARITY_BLUE, .health = 11,
        .bonus = "+8% crit chance; lightning hits shock for 12%",
        .piece = { STAT_DAMAGE, MOD_INCREASED, TAG_LIGHTNING, 8 },
        .set = { { STAT_CRIT_CHANCE, MOD_FLAT, 0, 8 } },
        .spell = { .tags = TAG_LIGHTNING, .shock = 12 },
        .cost = { { MATERIAL_HEX_SILVER, 6 }, { MATERIAL_IRON, 2 }, { MATERIAL_CLOTH, 2 } } },
    [ARMOR_HOLLOW] = {
        .name = "Hollow Regalia", .rarity = RARITY_VIOLET, .health = 16,
        .bonus = "Every spell echoes for 25% of its hit",
        .piece = { STAT_DAMAGE, MOD_INCREASED, 0, 7 },
        .spell = { .echo_damage = 25 },
        .cost = { { MATERIAL_KING_SHARD, 2 }, { MATERIAL_LORD_BONE, 1 }, { MATERIAL_CLOTH, 5 } } },
    [ARMOR_WYRMSCALE] = {
        .name = "Wyrmscale", .rarity = RARITY_VIOLET, .health = 20,
        .bonus = "20% more area damage; hits ignore 8% of resistances",
        .piece = { STAT_AREA, MOD_INCREASED, 0, 5 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_AREA, 20 }, { STAT_PENETRATION, MOD_FLAT, 0, 8 } },
        .cost = { { MATERIAL_WYRM_SCALE, 2 }, { MATERIAL_IRON, 6 }, { MATERIAL_TOOLS, 1 } } },
    [ARMOR_ROTMOTHER] = {
        .name = "Rotmother's Shroud", .rarity = RARITY_VIOLET, .health = 18,
        .bonus = "15% more necrotic damage; kills set foes around the dead ablaze for 40%",
        .piece = { STAT_DAMAGE, MOD_INCREASED, TAG_NECROTIC, 10 },
        .set = { { STAT_DAMAGE, MOD_MORE, TAG_NECROTIC, 15 } },
        .spell = { .pyre_damage = 40 },
        .cost = { { MATERIAL_ROT_HEART, 2 }, { MATERIAL_ROT_RESIN, 4 }, { MATERIAL_HERBS, 6 } } },
    [ARMOR_STORMCRONE] = {
        .name = "Cronefeather", .rarity = RARITY_VIOLET, .health = 15,
        .bonus = "15% more cast speed; kills hurl lightning at the next foe for 60%",
        .piece = { STAT_CAST_SPEED, MOD_INCREASED, 0, 4 },
        .set = { { STAT_CAST_SPEED, MOD_MORE, 0, 15 } },
        .spell = { .stormcall_damage = 60 },
        .cost = { { MATERIAL_CRONE_FEATHER, 2 }, { MATERIAL_STORMGLASS, 3 }, { MATERIAL_CLOTH, 5 } } },
    [ARMOR_ELDERBARK] = {
        .name = "Elderbark", .rarity = RARITY_VIOLET, .health = 34,
        .bonus = "25% more max health, 12% more damage",
        .piece = { STAT_MAX_HEALTH, MOD_INCREASED, 0, 4 },
        .set = { { STAT_MAX_HEALTH, MOD_MORE, 0, 25 }, { STAT_DAMAGE, MOD_MORE, 0, 12 } },
        .cost = { { MATERIAL_TROLL_HEART, 2 }, { MATERIAL_TROLLHIDE, 6 }, { MATERIAL_WOOD, 10 } } },
};

const ArmorSetDef *armor_set_def(ArmorSet set)
{
    if ((u32)set >= ARMOR_SET_COUNT) set = ARMOR_NONE;
    return &SETS[set];
}

u32 armor_pieces_worn(const Item equipped[ITEM_SLOT_COUNT], ArmorSet set)
{
    u32 n = 0;
    for (u32 s = ITEM_SLOT_HOOD; s <= ITEM_SLOT_BOOTS; ++s) n += set != ARMOR_NONE && equipped[s].present && equipped[s].armor == set;
    return n;
}

ArmorSet armor_set_worn(const Item equipped[ITEM_SLOT_COUNT])
{
    ArmorSet set = (ArmorSet)equipped[ITEM_SLOT_HOOD].armor;
    return armor_pieces_worn(equipped, set) == ARMOR_PIECES ? set : ARMOR_NONE;
}

void armor_piece_stats(const Item *item, i32 *health, fx *value)
{
    const ArmorSetDef *d = armor_set_def((ArmorSet)item->armor);
    const i32 levels = (i32)PG_MAX(item->item_level, 1u) - 1;
    fx base = FX_INT(d->health) / (item->slot == ITEM_SLOT_ROBE ? 1 : 2);
    *health = fx_to_int(fx_mul(base, FX_ONE + ARMOR_HEALTH_GROWTH * levels) + FX_HALF);
    *value  = fx_mul(FX_RATIO(d->piece.percent, 100), FX_ONE + ARMOR_VALUE_GROWTH * levels);
}

void armor_add_modifiers(const Item equipped[ITEM_SLOT_COUNT], ModifierList *list)
{
    for (u32 s = ITEM_SLOT_HOOD; s <= ITEM_SLOT_BOOTS; ++s) {
        const Item *it = &equipped[s];
        if (!it->present || !it->armor) continue;
        const ArmorMod *m = &armor_set_def((ArmorSet)it->armor)->piece;
        i32 health;
        fx value;
        armor_piece_stats(it, &health, &value);
        modlist_add(list, STAT_MAX_HEALTH, MOD_FLAT, FX_INT(health), 0, SOURCE_GEAR, s);
        modlist_add(list, (StatId)m->stat, (ModOp)m->op, value, m->tags, SOURCE_GEAR, s);
    }
    ArmorSet set = armor_set_worn(equipped);
    if (set == ARMOR_NONE) return;
    const ArmorSetDef *d = armor_set_def(set);
    for (u32 i = 0; i < ARRAY_COUNT(d->set); ++i)
        if (d->set[i].percent)
            modlist_add(list, (StatId)d->set[i].stat, (ModOp)d->set[i].op, FX_RATIO(d->set[i].percent, 100), d->set[i].tags,
                        SOURCE_ARMOR_SET, set);
}

void armor_apply(const Item equipped[ITEM_SLOT_COUNT], const SpellDef *def, SpellEffects *eff)
{
    const ArmorSpell *a = &armor_set_def(armor_set_worn(equipped))->spell;
    DamageType type = eff->has_element ? (DamageType)eff->element : def->damage_type;
    u16 tags = (u16)((def->tags & (TAG_PHYSICAL - 1u)) | damage_type_tag(type));
    if ((tags & a->tags) != a->tags) return;
    eff->raise_chance     = (u16)PG_MIN((u32)eff->raise_chance + a->raise_chance, 100u);
    eff->leech            = (u16)(eff->leech + a->leech);
    eff->shock            = (u16)(eff->shock + a->shock);
    eff->echo_damage      = (u16)(eff->echo_damage + a->echo_damage);
    eff->stormcall_damage = (u16)(eff->stormcall_damage + a->stormcall_damage);
    eff->pyre_damage      = (u16)(eff->pyre_damage + a->pyre_damage);
    eff->chain_targets    = (u8)(eff->chain_targets + a->chain_targets);
    eff->chain_damage     = PG_MAX(eff->chain_damage, a->chain_damage);
}

void armor_generate(Item *out, Rng *rng, ArmorSet set, ItemSlot slot, u32 item_level, fx rarity_bonus)
{
    item_generate_ex(out, rng, item_level, rarity_bonus, (Rarity)armor_set_def(set)->rarity, 0, 1u << slot);
    out->armor = (u8)set;
}
