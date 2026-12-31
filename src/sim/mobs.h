/* mobs.h - creature definitions as data.
 *
 * Like spells, a creature is a row in a table. Monsters and the player's
 * minions share it and share one AI (sim_mobs.c): a skeleton is just a mob
 * on the player's team. Adding a monster means adding a row here and a
 * model, assets/mobs/<name>.glb (render/mob_render.c).
 *
 * Every value changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_MOBS_H
#define PG_MOBS_H

#include "../core/fixed.h"
#include "../world/world.h"
#include "stats.h"

typedef enum MobKind {
    MOB_NONE = 0,
    MOB_GHOUL,       /* hunched grave-eater, the common melee monster */
    MOB_WOLF,        /* fast, weak, hunts in packs                    */
    MOB_WISP,        /* will-o'-wisp: fragile, keeps its distance, throws orbs */
    MOB_BOAR,        /* tusked brute: charges in fast, hits hard       */
    MOB_TROLL,       /* forest troll: slow, huge, very tough, crushing blows */
    MOB_SKELETON,    /* the player's minion (Raise Skeleton)           */
    MOB_GRAVE_GUARD, /* a skeleton bound to watch a crypt               */
    MOB_BARROW_WIGHT,/* a grey, swollen ghoul that keeps a crypt's door  */
    MOB_CRYPT_LORD,  /* the giant bones at the bottom of every dungeon  */
    MOB_HOLLOW_KING, /* the final Crypt Lord once three sigils are held */
    MOB_WATER_SNAKE, /* rare River Wyrm boss lurking in border rivers   */
    /* the boss ladder (ladder.h) and the monsters later world stages bring */
    MOB_GRAVE_HOUND, /* bone-thin hound off the leash once the graves stir   */
    MOB_STORM_WISP,  /* a wisp that learned lightning in the witching storm  */
    MOB_BARROW_TROLL,/* a troll gone grey in the barrows: the late forest's brute */
    MOB_ROT_MOTHER,  /* ladder boss: the blight's brood-mother                  */
    MOB_STORM_CRONE, /* ladder boss: the hex's storm-witch, fights from afar     */
    MOB_ELDER_TROLL, /* ladder boss: the oldest thing in the thicket            */
    MOB_STILLWALKER, /* a tree that walks while nobody looks (dread.h)          */
    MOB_KIND_COUNT
} MobKind;

typedef struct MobDef {
    const char *name;
    i32 health;            /* before age scaling; minions take theirs from the spell */
    i32 damage;            /* per attack, before age scaling */
    fx  radius, height;
    fx  speed;             /* units per tick while chasing */
    fx  wander_speed;      /* units per tick while idle */
    fx  aggro_range;       /* notices targets this close (centre to centre) */
    fx  attack_range;      /* edge to edge: starts the windup when this close */
    fx  keep_distance;     /* ranged: backs off when closer than this; 0 = melee */
    fx  projectile_speed;  /* ranged: orb speed, units per tick */
    u32 windup_ticks;      /* telegraph before the hit lands: the dodge window */
    u32 recover_ticks;     /* helpless after an attack */
    DamageType damage_type;            /* what its blows or orbs deal */
    i8  resist[DAMAGE_TYPE_COUNT];     /* percent, before corruption */
    u8  pack_min, pack_max;
    u8  spawn_weight[CORRUPTION_COUNT]; /* relative chance per pack in each land; 0 = never */
    u8  min_years_lived;   /* first appears this many years into the run */
    u8  loot_percent;      /* chance to drop an item on death */
    u8  rune_percent;      /* chance to drop a spell rune on death */
    u16 gold;              /* gold on death, before age scaling */
    u8  guardian;          /* keeps to its post instead of roaming after the player */
    u8  boss;              /* its death opens the dungeon's way out */
    u8  min_world_stage;   /* packs: first appears at this world stage (ladder.h) */
} MobDef;

/* What a corrupted land does to the monsters born in it: the same beasts,
 * twisted. They hit with the land's damage type, shrug off one kind of magic
 * and are weak to another, and are tougher and better fed. */
typedef struct CorruptionDef {
    const char *prefix;                /* "Blighted Ghoul" */
    DamageType damage_type;
    i8  resist[DAMAGE_TYPE_COUNT];     /* added to the mob's own */
    u16 health_percent, damage_percent;
    u8  loot_bonus_percent;
    u8  rune_bonus_percent;
    u16 gold_percent;
} CorruptionDef;

#define MOB_RESIST_MAX 90   /* percent: nothing is immune */

const MobDef        *mob_def(MobKind kind);
const CorruptionDef *corruption_def(Corruption land);  /* NONE gives the plain forest */

#endif
