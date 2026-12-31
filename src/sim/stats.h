/* stats.h - the modifier system that everything in a build plugs into.
 *
 * Every source of power (base character, age, gear, runes, later buffs) is
 * just a list of Modifiers. A stat is computed by one formula:
 *
 *     final = (base + sum(flat)) * (1 + sum(increased)) * product(1 + more)
 *
 * "increased" values add together, "more" values multiply. That split is what
 * gives builds depth: ten 10% increased mods are worth less than they look,
 * a single 30% more is worth exactly what it says.
 *
 * Modifiers can require spell tags: "+20% increased damage" with TAG_MELEE
 * only counts for spells that carry TAG_MELEE.
 */
#ifndef PG_STATS_H
#define PG_STATS_H

#include "../core/fixed.h"

typedef enum StatId {
    STAT_MAX_HEALTH,
    STAT_MOVE_SPEED,       /* multiplier on base run speed */
    STAT_DAMAGE,           /* base comes from the spell     */
    STAT_CAST_SPEED,       /* multiplier: cooldown / cast speed */
    STAT_CRIT_CHANCE,      /* 0..1 */
    STAT_CRIT_MULTIPLIER,  /* damage multiplier on crit     */
    STAT_PROJECTILE_SPEED, /* multiplier */
    STAT_AREA,             /* multiplier on cone reach      */
    STAT_ITEM_RARITY,      /* multiplier on blue/violet drop weight */
    STAT_RES_PHYSICAL,     /* resistances: share of that damage type ignored, */
    STAT_RES_NECROTIC,     /* -1..0.75; in DamageType order, so               */
    STAT_RES_LIGHTNING,    /* STAT_RES_PHYSICAL + type is the right one        */
    STAT_RES_FIRE,
    STAT_RES_COLD,
    STAT_PENETRATION,      /* resistance a spell's hits ignore, 0..0.75        */
    STAT_COUNT
} StatId;

typedef enum ModOp {
    MOD_FLAT,
    MOD_INCREASED,
    MOD_MORE,
} ModOp;

typedef enum SpellTag {
    TAG_PROJECTILE = 1u << 0,
    TAG_MELEE      = 1u << 1,
    TAG_AREA       = 1u << 2,
    TAG_MINION     = 1u << 3,   /* damage dealt by summoned creatures */
    TAG_PHYSICAL   = 1u << 4,   /* one damage-type tag per spell, see damage_type_tag */
    TAG_NECROTIC   = 1u << 5,
    TAG_LIGHTNING  = 1u << 6,
    TAG_FIRE       = 1u << 7,
    TAG_COLD       = 1u << 8,
} SpellTag;

/* Every hit has one damage type; every target resists each type by a
 * percentage. Corrupted lands shift those resistances, so a build that kills
 * everything in the plain forest can stall in the blight. */
typedef enum DamageType {
    DAMAGE_PHYSICAL,
    DAMAGE_NECROTIC,
    DAMAGE_LIGHTNING,
    DAMAGE_FIRE,       /* spell runes only (Ember Sigil): ignites */
    DAMAGE_COLD,       /* spell runes only (Rime Sigil): chills   */
    DAMAGE_TYPE_COUNT
} DamageType;

static inline u16 damage_type_tag(DamageType t) { return (u16)(TAG_PHYSICAL << t); }
static inline StatId damage_type_res_stat(DamageType t) { return (StatId)(STAT_RES_PHYSICAL + t); }
const char *damage_type_name(DamageType t);

typedef enum ModSource {
    SOURCE_BASE,
    SOURCE_AGE,
    SOURCE_GEAR,   /* source_index = ItemSlot */
    SOURCE_RUNE,   /* source_index = RuneId   */
    SOURCE_SPELL_RUNE, /* source_index = SpellRuneKind, or 0 for a synergy bonus */
    SOURCE_BUFF,   /* short-lived effects on the player, source_index = SpellRuneKind, or SOURCE_BUFF_SPELL_BASE + SpellId */
    SOURCE_PERK,   /* source_index = PerkId */
    SOURCE_ARMOR_SET, /* source_index = ArmorSet: the full set's bonus */
} ModSource;

#define SOURCE_BUFF_SPELL_BASE 100u   /* a buff from a spell (Ember Mantle), not a rune */

typedef struct Modifier {
    u8  stat;          /* StatId    */
    u8  op;            /* ModOp     */
    u8  source;        /* ModSource */
    u8  source_index;
    u16 required_tags; /* all of these tags must be present; 0 = always */
    u16 pad_;
    fx  value;         /* flat: in stat units; increased/more: 0.25 = 25% */
} Modifier;

#define MODIFIER_LIST_MAX 128

typedef struct ModifierList {
    Modifier mods[MODIFIER_LIST_MAX];
    u32 count;
} ModifierList;

typedef struct StatDef {
    const char *name;
    fx   base;
    fx   min, max;
    bool percent;      /* display as percentage */
} StatDef;

typedef struct StatBreakdown {
    fx base;
    fx flat;
    fx increased;      /* summed, 0.25 = +25% */
    fx more;           /* product, 1.0 = no change */
    fx final;
} StatBreakdown;

const StatDef *stat_def(StatId id);

void modlist_clear(ModifierList *list);
void modlist_add(ModifierList *list, StatId stat, ModOp op, fx value, u16 required_tags,
                 ModSource source, u32 source_index);

static inline bool modifier_applies(const Modifier *m, StatId stat, u16 tags)
{
    return m->stat == stat && (m->required_tags & tags) == m->required_tags;
}

/* Computes a stat for a context described by tags. 'base' overrides the
 * stat's default base (used for spell damage). 'out' may be NULL. */
fx stat_compute_with_base(const ModifierList *list, StatId stat, u16 tags, fx base, StatBreakdown *out);
fx stat_compute(const ModifierList *list, StatId stat, u16 tags, StatBreakdown *out);

#endif
