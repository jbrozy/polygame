/* armor.h - armor sets: hood, robe and boots that belong together.
 *
 * Armor is made, not found (crafting.c). Every set has its own material, so
 * a build starts with the question what to hunt. A piece gives health and
 * the set's own stat, both growing with item level like any affix, and rolls
 * affixes on top. All three pieces worn wake the set's bonus: a modifier,
 * and for most sets something that every fitting spell does from then on.
 *
 * Relic armor from elites and bosses stays the other way: a rule of its own
 * against a third of a set.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_ARMOR_H
#define PG_ARMOR_H

#include "items.h"
#include "materials.h"
#include "spellcraft.h"

typedef enum ArmorSet {
    ARMOR_NONE = 0,
    ARMOR_WOLFPELT,       /* melee, quick on the feet      */
    ARMOR_BONEWARDEN,     /* minions                       */
    ARMOR_WISPWEAVE,      /* projectiles                   */
    ARMOR_TROLLHIDE,      /* takes a beating               */
    ARMOR_ROTWEAVE,       /* necrotic, leeches             */
    ARMOR_HEXSILVER,      /* lightning, shocks             */
    ARMOR_HOLLOW,         /* Hollow King: echoes           */
    ARMOR_WYRMSCALE,      /* Drowned Wyrm: area            */
    ARMOR_ROTMOTHER,      /* Rot Mother: kills spread      */
    ARMOR_STORMCRONE,     /* Storm Crone: fast casting     */
    ARMOR_ELDERBARK,      /* Elder Troll: health and might */
    ARMOR_SET_COUNT
} ArmorSet;

#define ARMOR_PIECES     3      /* hood, robe, boots */
#define ARMOR_COST_MAX   4

typedef struct ArmorMod {
    u8  stat, op;               /* StatId, ModOp */
    u16 tags;
    i32 percent;                /* hundredths */
} ArmorMod;

/* What the full set adds to the spells it fits (all of `tags`, 0 = every spell). */
typedef struct ArmorSpell {
    u16 tags;
    u16 raise_chance, leech, shock, echo_damage, stormcall_damage, pyre_damage;
    u8  chain_targets;
    u16 chain_damage;
} ArmorSpell;

typedef struct ArmorSetDef {
    const char *name;           /* "Wolfpelt" */
    const char *bonus;          /* the full set's bonus, one line */
    u8  rarity;                 /* the least a piece is made at */
    i32 health;                 /* a robe's, at item level 1; hood and boots give half */
    ArmorMod piece;             /* every piece, at item level 1 */
    ArmorMod set[2];            /* the full set, does not grow */
    ArmorSpell spell;
    struct { u8 material, count; } cost[ARMOR_COST_MAX];   /* a hood or boots; a robe is half as much again */
} ArmorSetDef;

const ArmorSetDef *armor_set_def(ArmorSet set);
/* The set whose three pieces are all worn, or ARMOR_NONE. */
ArmorSet armor_set_worn(const Item equipped[ITEM_SLOT_COUNT]);
u32      armor_pieces_worn(const Item equipped[ITEM_SLOT_COUNT], ArmorSet set);

/* A piece's own stats: *health in points. Also what the tooltip shows. */
void     armor_piece_stats(const Item *item, i32 *health, fx *value);
/* All pieces and the full set's bonus. */
void     armor_add_modifiers(const Item equipped[ITEM_SLOT_COUNT], ModifierList *list);
void     armor_apply(const Item equipped[ITEM_SLOT_COUNT], const SpellDef *def, SpellEffects *eff);

void     armor_generate(Item *out, Rng *rng, ArmorSet set, ItemSlot slot, u32 item_level, fx rarity_bonus);

#endif
