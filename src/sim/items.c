#include "items.h"
#include "relics.h"

#include <string.h>

#define S(slot) (1u << (slot))
#define ARMOR   (S(ITEM_SLOT_HOOD) | S(ITEM_SLOT_ROBE) | S(ITEM_SLOT_BOOTS))
#define JEWEL   (S(ITEM_SLOT_RING) | S(ITEM_SLOT_AMULET))
#define PCT(n)  FX_RATIO(n, 100)

static const AffixDef AFFIXES[AFFIX_COUNT] = {
    [AFFIX_NONE]                 = { .text = "" },
    [AFFIX_FLAT_HEALTH]          = { "+%d Max Health",                       STAT_MAX_HEALTH,       MOD_FLAT,      0,              ARMOR | JEWEL,               100, FX_INT(6), FX_INT(14), PCT(15), false },
    [AFFIX_INC_HEALTH]           = { "%d%% increased Max Health",            STAT_MAX_HEALTH,       MOD_INCREASED, 0,              S(ITEM_SLOT_ROBE) | S(ITEM_SLOT_BOOTS) | JEWEL, 60, PCT(4),    PCT(9),     PCT(4),  true  },
    [AFFIX_INC_MOVE_SPEED]       = { "%d%% increased Move Speed",            STAT_MOVE_SPEED,       MOD_INCREASED, 0,              S(ITEM_SLOT_BOOTS),           90, PCT(4),    PCT(10),    PCT(2),  true  },
    [AFFIX_INC_DAMAGE]           = { "%d%% increased Damage",                STAT_DAMAGE,           MOD_INCREASED, 0,              S(ITEM_SLOT_STAFF) | JEWEL,   80, PCT(6),    PCT(14),    PCT(6),  true  },
    [AFFIX_INC_PROJECTILE_DAMAGE]= { "%d%% increased Projectile Damage",     STAT_DAMAGE,           MOD_INCREASED, TAG_PROJECTILE, S(ITEM_SLOT_STAFF) | JEWEL | S(ITEM_SLOT_HOOD), 70, PCT(10), PCT(22), PCT(6), true },
    [AFFIX_INC_MELEE_DAMAGE]     = { "%d%% increased Melee Damage",          STAT_DAMAGE,           MOD_INCREASED, TAG_MELEE,      S(ITEM_SLOT_STAFF) | JEWEL | S(ITEM_SLOT_ROBE), 70, PCT(10), PCT(22), PCT(6), true },
    [AFFIX_INC_AREA_DAMAGE]      = { "%d%% increased Area Damage",           STAT_DAMAGE,           MOD_INCREASED, TAG_AREA,       S(ITEM_SLOT_ROBE) | S(ITEM_SLOT_AMULET), 50, PCT(8), PCT(18), PCT(6), true },
    [AFFIX_FLAT_DAMAGE]          = { "+%d Spell Damage",                     STAT_DAMAGE,           MOD_FLAT,      0,              S(ITEM_SLOT_STAFF) | S(ITEM_SLOT_RING), 70, FX_INT(2), FX_INT(5), PCT(12), false },
    [AFFIX_INC_CAST_SPEED]       = { "%d%% increased Cast Speed",            STAT_CAST_SPEED,       MOD_INCREASED, 0,              S(ITEM_SLOT_STAFF) | S(ITEM_SLOT_HOOD) | S(ITEM_SLOT_RING), 60, PCT(4), PCT(9), PCT(3), true },
    [AFFIX_FLAT_CRIT_CHANCE]     = { "+%d%% Crit Chance",                    STAT_CRIT_CHANCE,      MOD_FLAT,      0,              S(ITEM_SLOT_HOOD) | JEWEL,    50, PCT(1),    PCT(3),     PCT(2),  true  },
    [AFFIX_FLAT_CRIT_MULTIPLIER] = { "+%d%% Crit Multiplier",                STAT_CRIT_MULTIPLIER,  MOD_FLAT,      0,              S(ITEM_SLOT_AMULET) | S(ITEM_SLOT_HOOD), 50, PCT(10), PCT(25), PCT(5), true },
    [AFFIX_INC_PROJECTILE_SPEED] = { "%d%% increased Projectile Speed",      STAT_PROJECTILE_SPEED, MOD_INCREASED, 0,              S(ITEM_SLOT_STAFF) | S(ITEM_SLOT_BOOTS), 40, PCT(8), PCT(20), PCT(2), true },
    [AFFIX_INC_AREA]             = { "%d%% increased Area",                  STAT_AREA,             MOD_INCREASED, 0,              S(ITEM_SLOT_ROBE) | S(ITEM_SLOT_AMULET), 40, PCT(6), PCT(14), PCT(2), true },
    [AFFIX_INC_ITEM_RARITY]      = { "%d%% increased Item Rarity",           STAT_ITEM_RARITY,      MOD_INCREASED, 0,              S(ITEM_SLOT_HOOD) | S(ITEM_SLOT_BOOTS) | JEWEL, 40, PCT(8),    PCT(18),    PCT(3),  true  },
    [AFFIX_INC_MINION_DAMAGE]    = { "%d%% increased Minion Damage",         STAT_DAMAGE,           MOD_INCREASED, TAG_MINION,     S(ITEM_SLOT_STAFF) | S(ITEM_SLOT_AMULET) | S(ITEM_SLOT_HOOD), 60, PCT(12), PCT(26), PCT(6), true },
    [AFFIX_INC_PHYSICAL_DAMAGE]  = { "%d%% increased Physical Damage",       STAT_DAMAGE,           MOD_INCREASED, TAG_PHYSICAL,   S(ITEM_SLOT_STAFF) | JEWEL,   60, PCT(10),   PCT(22),    PCT(6),  true  },
    [AFFIX_INC_NECROTIC_DAMAGE]  = { "%d%% increased Necrotic Damage",       STAT_DAMAGE,           MOD_INCREASED, TAG_NECROTIC,   S(ITEM_SLOT_STAFF) | JEWEL,   60, PCT(10),   PCT(22),    PCT(6),  true  },
    [AFFIX_INC_LIGHTNING_DAMAGE] = { "%d%% increased Lightning Damage",      STAT_DAMAGE,           MOD_INCREASED, TAG_LIGHTNING,  S(ITEM_SLOT_STAFF) | JEWEL,   60, PCT(10),   PCT(22),    PCT(6),  true  },
    [AFFIX_RES_PHYSICAL]         = { "+%d%% Physical Resistance",            STAT_RES_PHYSICAL,     MOD_FLAT,      0,              ARMOR | S(ITEM_SLOT_RING),    60, PCT(4),    PCT(9),     PCT(2),  true  },
    [AFFIX_RES_NECROTIC]         = { "+%d%% Necrotic Resistance",            STAT_RES_NECROTIC,     MOD_FLAT,      0,              ARMOR | S(ITEM_SLOT_RING),    60, PCT(6),    PCT(12),    PCT(2),  true  },
    [AFFIX_RES_LIGHTNING]        = { "+%d%% Lightning Resistance",           STAT_RES_LIGHTNING,    MOD_FLAT,      0,              ARMOR | S(ITEM_SLOT_RING),    60, PCT(6),    PCT(12),    PCT(2),  true  },
    [AFFIX_PENETRATION]          = { "Hits ignore %d%% of Resistances",      STAT_PENETRATION,      MOD_FLAT,      0,              S(ITEM_SLOT_STAFF) | S(ITEM_SLOT_AMULET), 30, PCT(4), PCT(8), PCT(2), true },
};

/* Per rarity: base drop weight and how many affixes it rolls. */
static const struct { u16 weight; u8 min_affixes, max_affixes; } RARITY_RULES[RARITY_COUNT] = {
    [RARITY_GREEN]  = { 700, 1, 2 },
    [RARITY_BLUE]   = { 250, 2, 3 },
    [RARITY_VIOLET] = {  50, 4, 5 },
};

const AffixDef *affix_def(AffixId id)
{
    if ((u32)id >= AFFIX_COUNT) id = AFFIX_NONE;
    return &AFFIXES[id];
}

const char *item_slot_name(ItemSlot slot)
{
    static const char *NAMES[ITEM_SLOT_COUNT] = { "Staff", "Hood", "Robe", "Boots", "Ring", "Amulet" };
    if (slot == ITEM_SLOT_ACCESSORY) return "Accessory";
    return (u32)slot < ITEM_SLOT_COUNT ? NAMES[slot] : "?";
}

const char *rarity_name(Rarity r)
{
    static const char *NAMES[RARITY_COUNT] = { "Green", "Blue", "Violet" };
    return (u32)r < RARITY_COUNT ? NAMES[r] : "?";
}

static Rarity roll_rarity(Rng *rng, fx rarity_bonus)
{
    /* Item rarity scales the weight of the better tiers, never green. */
    u32 w[RARITY_COUNT];
    u32 total = 0;
    for (int r = 0; r < RARITY_COUNT; ++r) {
        u32 base = RARITY_RULES[r].weight;
        w[r] = r == RARITY_GREEN ? base : (u32)(((u64)base * (u32)rarity_bonus) >> FX_SHIFT);
        total += w[r];
    }
    i32 roll = rng_range(rng, 0, (i32)total - 1);
    for (int r = 0; r < RARITY_COUNT; ++r) {
        if (roll < (i32)w[r]) return (Rarity)r;
        roll -= (i32)w[r];
    }
    return RARITY_GREEN;
}

static bool item_has_affix(const Item *item, AffixId id)
{
    for (u32 i = 0; i < item->affix_count; ++i)
        if (item->affixes[i].affix == id) return true;
    return false;
}

static AffixId roll_affix(Rng *rng, const Item *item, ItemSlot as_slot)
{
    u32 total = 0;
    for (int a = 1; a < AFFIX_COUNT; ++a) {
        const AffixDef *d = &AFFIXES[a];
        if ((d->slot_mask & (1u << as_slot)) && !item_has_affix(item, (AffixId)a)) total += d->weight;
    }
    if (total == 0) return AFFIX_NONE;
    i32 roll = rng_range(rng, 0, (i32)total - 1);
    for (int a = 1; a < AFFIX_COUNT; ++a) {
        const AffixDef *d = &AFFIXES[a];
        if (!(d->slot_mask & (1u << as_slot)) || item_has_affix(item, (AffixId)a)) continue;
        if (roll < (i32)d->weight) return (AffixId)a;
        roll -= (i32)d->weight;
    }
    return AFFIX_NONE;
}

static fx roll_affix_value(Rng *rng, const AffixDef *d, u32 item_level)
{
    fx v = d->min + rng_range(rng, 0, d->max - d->min);
    /* linear growth with item level, no cap: endless progression */
    fx scale = FX_ONE + d->growth * (i32)(item_level - 1);
    v = fx_mul(v, scale);
    if (!d->percent) v = FX_INT(fx_to_int(v + FX_HALF));         /* flat values are whole numbers */
    else             v = FX_RATIO(fx_to_int(fx_mul(v, FX_INT(100)) + FX_HALF), 100);  /* whole percents */
    return v;
}

void item_generate(Item *out, Rng *rng, u32 item_level, fx rarity_bonus)
{
    item_generate_min(out, rng, item_level, rarity_bonus, RARITY_GREEN);
}

void item_generate_min(Item *out, Rng *rng, u32 item_level, fx rarity_bonus, Rarity min_rarity)
{
    item_generate_ex(out, rng, item_level, rarity_bonus, min_rarity, RELIC_BASE_PERCENT, ITEM_ANY_SLOT);
}

void item_roll_affixes(Item *item, Rng *rng, ItemSlot as_slot, u32 count)
{
    for (u32 i = 0; i < count && item->affix_count < ITEM_MAX_AFFIXES; ++i) {
        AffixId id = roll_affix(rng, item, as_slot);
        if (id == AFFIX_NONE) break;
        ItemAffix *a = &item->affixes[item->affix_count++];
        a->affix = (u16)id;
        a->value = roll_affix_value(rng, &AFFIXES[id], item->item_level);
    }
}

/* Evenly among the slots of the mask. */
static ItemSlot roll_slot(Rng *rng, u32 slot_mask)
{
    ItemSlot options[ITEM_SLOT_COUNT];
    i32 n = 0;
    for (u32 s = 0; s < ITEM_SLOT_COUNT; ++s)
        if ((slot_mask >> s) & 1u) options[n++] = (ItemSlot)s;
    return n ? options[rng_range(rng, 0, n - 1)] : ITEM_SLOT_STAFF;
}

void item_generate_ex(Item *out, Rng *rng, u32 item_level, fx rarity_bonus, Rarity min_rarity, u32 relic_percent, u32 slot_mask)
{
    memset(out, 0, sizeof *out);
    out->present    = 1;
    out->item_level = PG_MAX(item_level, 1u);
    out->slot       = (u8)roll_slot(rng, slot_mask);
    out->rarity     = (u8)PG_MAX((u32)roll_rarity(rng, rarity_bonus), (u32)PG_MIN((u32)min_rarity, (u32)RARITY_VIOLET));

    u32 count = (u32)rng_range(rng, RARITY_RULES[out->rarity].min_affixes, RARITY_RULES[out->rarity].max_affixes);
    /* A violet item may carry a relic; the rule costs it an affix. */
    if (out->rarity == RARITY_VIOLET && (u32)rng_range(rng, 0, 99) < relic_percent) {
        out->relic = (u8)relic_roll(rng, (ItemSlot)out->slot);
        if (out->relic) count--;
    }
    item_roll_affixes(out, rng, (ItemSlot)out->slot, count);
}

void item_add_modifiers(const Item *item, ModifierList *list)
{
    if (!item->present) return;
    for (u32 i = 0; i < item->affix_count; ++i) {
        const AffixDef *d = affix_def((AffixId)item->affixes[i].affix);
        modlist_add(list, (StatId)d->stat, (ModOp)d->op, item->affixes[i].value, d->required_tags,
                    SOURCE_GEAR, item->slot);
    }
}
