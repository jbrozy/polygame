/* spells.h - spell definitions as data.
 *
 * A spell is a row in a table, not a function. Gameplay code reads the row;
 * the rune and gear systems (next step) will modify the numbers through the
 * stat layer instead of touching this table. Adding a spell means adding a
 * row, and maybe a new SpellShape if it behaves in a new way.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_SPELLS_H
#define PG_SPELLS_H

#include "../core/fixed.h"
#include "stats.h"
#include "mobs.h"

typedef enum SpellId {
    SPELL_NONE = 0,
    SPELL_GRAVE_BOLT,   /* ranged: a slow, heavy bolt of grave-light */
    SPELL_HEX_SLAM,     /* melee: a short-range cone, hits everything in it */
    SPELL_LIGHTNING_STRIKE, /* calls lightning down on the nearest foe ahead, after a short telegraph */
    SPELL_RAISE_SKELETON,   /* necromancy: a skeleton rises and fights for a while */
    SPELL_CORPSE_EXPLOSION, /* necromancy: a corpse bursts, the bigger the corpse the bigger the bang */
    SPELL_UMBRAL_RIFT,      /* shadow: step through the dark to the aim point, bursting at both ends */
    SPELL_RIME_NOVA,        /* frost: a ring of frost around the mage; chilled foes freeze */
    SPELL_HOLLOW_MAW,       /* shadow: a maw at the aim point drags foes in, then collapses */
    SPELL_SOUL_SIPHON,      /* necromancy: a held beam through every foe in a line, drinks their life */
    SPELL_EMBER_MANTLE,     /* ember: a cloak of fire that burns all around and stokes every spell */
    SPELL_STORM_TOTEM,      /* storm: a totem that hurls lightning at foes near it */
    SPELL_COUNT
} SpellId;

/* Procedurally forged spells: ids at and above the base table live in the
 * player's crafted spell book (sim.h), built from indicator choices. */
#define SPELL_GENERATED_BASE  SPELL_COUNT
#define SPELL_GENERATED_COUNT 3
#define SPELL_GENERATED_ID(i) ((SpellId)(SPELL_GENERATED_BASE + (i)))

/* Cross-spell combinations: the first spell primes the second, and each
 * different-spell weave also refunds part of the second spell's cooldown. */
typedef enum SpellWeave {
    SPELL_WEAVE_NONE = 0,
    SPELL_WEAVE_FLOW,          /* any other different-spell pair */
    SPELL_WEAVE_GRAVEFIRE,     /* Grave Bolt -> Hex Slam: gravefire bursts */
    SPELL_WEAVE_CONDUIT,       /* Hex Slam -> Lightning Strike: chained strikes */
    SPELL_WEAVE_THUNDERCLAP,   /* Lightning Strike -> Hex Slam: storm nova */
    SPELL_WEAVE_BONEBLOOM,     /* Raise Skeleton -> Corpse Explosion: raises a skeleton */
    SPELL_WEAVE_SOULARMY,      /* Corpse Explosion -> Raise Skeleton: raises two */
    SPELL_WEAVE_COUNT
} SpellWeave;

SpellWeave spell_weave_between(SpellId first, SpellId second);
const char *spell_weave_name(SpellWeave weave);

typedef enum SpellShape {
    SPELL_SHAPE_PROJECTILE,  /* spawns a projectile entity */
    SPELL_SHAPE_CONE,        /* instant hit in front of the caster */
    SPELL_SHAPE_STRIKE,      /* delayed area hit at a target point */
    SPELL_SHAPE_SUMMON,      /* spawns a minion on the caster's team */
    SPELL_SHAPE_CORPSE,      /* consumes a corpse for an area hit; no corpse, no cast */
    SPELL_SHAPE_BLINK,       /* teleports the caster to the aim point, area hits at both ends */
    SPELL_SHAPE_NOVA,        /* instant ring around the caster */
    SPELL_SHAPE_ZONE,        /* a lasting zone or totem at the aim point that pulses */
    SPELL_SHAPE_BEAM,        /* instant line from the staff, hits everything along it */
    SPELL_SHAPE_AURA,        /* a buff on the caster that pulses damage around them */
    SPELL_SHAPE_COUNT
} SpellShape;

/* Only the first five shapes can be forged at camp. */
#define SPELL_SHAPE_FORGE_COUNT 5

/* How a zone behaves (SpellDef.zone_kind). */
typedef enum SpellZoneKind {
    SPELL_ZONE_MAW = 0,      /* pulls foes in, pulses area damage, collapses with a burst */
    SPELL_ZONE_TOTEM,        /* hurls a bolt of lightning at the nearest foe on every pulse */
} SpellZoneKind;

typedef struct SpellDef {
    const char *name;
    const char *text;       /* one line on what it does, for the spellbook */
    SpellShape  shape;
    u16 tags;               /* SpellTag bits: which modifiers apply (the damage type's tag is added) */
    DamageType damage_type;
    i32 damage;
    u32 cooldown_ticks;
    u32 cast_anim_ticks;    /* how long the caster shows the cast pose */
    fx  range;              /* cone: reach from caster edge; strike, corpse: blast radius */
    fx  cast_range;         /* strike, corpse: how far away the target point may be */
    fx  cone_cos;           /* cone: cos of the half angle */
    fx  projectile_speed;   /* units per tick */
    fx  projectile_radius;
    u32 projectile_life_ticks;
    u32 delay_ticks;        /* strike: telegraph time before it lands */
    u32 summon_life_ticks;  /* summon: how long the minion lasts */
    u32 summon_limit;       /* summon: the oldest crumbles when one more is raised */
    u16 summon_kind;        /* summon: MobKind */
    u16 corpse_health_percent; /* corpse: extra damage, % of the dead mob's max health */
    /* the newer shapes */
    u32 effect_ticks;       /* zone, aura: how long it lasts */
    u32 pulse_ticks;        /* zone, aura: time between pulses */
    u16 effect_percent;     /* nova: chill %; zone: collapse burst % of a pulse; aura: more damage %; beam: leech % */
    u16 freeze_ticks;       /* nova: how long already chilled foes freeze */
    fx  pull;               /* zone: how fast foes are dragged in, units per tick */
    fx  width;              /* beam: half width of the line */
    u8  zone_kind;          /* SpellZoneKind */
} SpellDef;

/* Base spells the mage can know: bit per SpellId (spell pages, the altar). */
#define SPELL_KNOWN_BIT(id) (1u << (u32)(id))
#define SPELL_KNOWN_START   (SPELL_KNOWN_BIT(SPELL_GRAVE_BOLT) | SPELL_KNOWN_BIT(SPELL_HEX_SLAM))
#define SPELL_KNOWN_ALL     (((1u << SPELL_COUNT) - 1u) & ~1u)

/* A forged spell: every field that can differ from the base table, stored
 * as plain data in SimState so replays reproduce it bit for bit. */
typedef struct GeneratedSpell {
    char name[36];
    u8 present;
    u8 shape;               /* SpellShape */
    u8 damage_type;        /* DamageType */
    u8 tier;                /* 0..3, from rare cores and rich indicators */
    u8 gene;                /* MobKind whose behavior was inherited, 0 = none */
    u8 gene_power;
    i32 damage;
    u32 cooldown_ticks;
    u32 cast_anim_ticks;
    fx range;
    fx cast_range;
    fx cone_cos;
    fx projectile_speed;
    fx projectile_radius;
    u32 projectile_life_ticks;
    u32 delay_ticks;
    u32 summon_life_ticks;
    u32 summon_limit;
    u16 summon_kind;
    u16 corpse_health_percent;
} GeneratedSpell;

const SpellDef *spell_def(SpellId id);
bool spell_id_is_generated(SpellId id);
int generated_index_for_id(SpellId id);
void generated_to_def(const GeneratedSpell *g, SpellDef *out);

#endif
