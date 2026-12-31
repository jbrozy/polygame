/* hazards.h - what a boss's move leaves in the arena.
 *
 * A hazard is an entity (ENTITY_HAZARD) of one of the kinds below, which is
 * what a row in a table plus one case in hazards.c amounts to. It first arms
 * for a while, which is the player's warning and does no harm, then it lives.
 * It dies with the boss that made it; a snare has none.
 *
 * How it uses the entity's fields:
 *   spell        HazardKind               owner_id    the boss
 *   timer_ticks  until it is armed, then until its next pulse
 *   hazard_arm   ticks it arms for, 0 once armed
 *   life_ticks   life left once armed
 *   pos, home    where it is; a line runs from pos to home, anything thrown
 *                or cast comes from home
 *   radius       its size, or half the width of a line
 *   bounces      one bit per seat it has already struck, for those that
 *                strike everybody once
 *   health       eggs, ribs, stones and swarms can be destroyed
 *
 * Every value changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_HAZARDS_H
#define PG_HAZARDS_H

#include "../core/fixed.h"
#include "stats.h"

typedef enum HazardKind {
    HAZARD_NONE = 0,
    HAZARD_BONE_SPIKE,    /* Crypt Lord: bursts out of the ground */
    HAZARD_BONE_RIB,      /* a bar of the cage: solid, breaks */
    HAZARD_GRAVE,         /* holds feet, then lets a Grave Guard out */
    HAZARD_ORDER,         /* Hollow King: tolls, and strikes who moves */
    HAZARD_SPECTRE,       /* a ghost's charge along a line */
    HAZARD_BLADE,         /* a sword that hangs, then flies */
    HAZARD_CINDER,        /* burning floor */
    HAZARD_WHIRLPOOL,     /* Drowned Wyrm: drags to its middle, bursts at the end */
    HAZARD_TIDE,          /* a wave, a line across its way */
    HAZARD_COIL,          /* a ring that closes */
    HAZARD_EGG,           /* Rot Mother: hatches unless it is burst */
    HAZARD_SPORES,        /* a cloud that drifts after the mage */
    HAZARD_BILE,          /* a puddle that burns and slows */
    HAZARD_CORD,          /* ties the mage to her; tears when stretched */
    HAZARD_FLIES,         /* hunts; dies to any good hit */
    HAZARD_STORM_MARK,    /* Storm Crone: follows, stops, strikes */
    HAZARD_HEX_STONE,     /* a stone and its fence to the next; breaks */
    HAZARD_HEX_SEAL,      /* the sky between the stones */
    HAZARD_WHIRLWIND,     /* wanders after the mage and throws them up */
    HAZARD_GUST,          /* pushes away from its middle */
    HAZARD_QUAKE,         /* Elder Troll: a ring that runs outward; jump */
    HAZARD_BOULDER,       /* flies, lands, rolls on */
    HAZARD_ROOTS,         /* a line of roots that holds who it hits */
    HAZARD_SNARE,         /* the forest's own (dread.c): roots under a mage's feet; nobody owns it */
    HAZARD_KIND_COUNT
} HazardKind;

typedef struct HazardDef {
    u16 arm;              /* ticks of warning */
    u16 life;             /* ticks it lasts after that */
    u16 pulse;            /* ticks between two hits, 0 = not a pulsing one */
    u16 percent;          /* of the boss's damage, per hit */
    u8  damage_type;      /* DamageType */
    u8  slow;             /* percent slower for a mage inside */
    u8  hold;             /* ticks a mage it hits is held in place */
    u8  solid;
    u16 health_percent;   /* of the boss's damage; 0 = cannot be destroyed */
    fx  radius;
    fx  height;           /* how high it reaches: above that a mage is out of it */
    fx  speed;            /* per tick, for those that move */
} HazardDef;

const HazardDef *hazard_def(HazardKind kind);         /* never NULL */

/* A ring hazard's size this tick: a coil shrinks, a quake grows. */
struct Entity;
fx   hazard_ring_radius(const struct Entity *hazard);

#define HAZARD_CORD_LENGTH   FX_INT(13)      /* it tears beyond that */
#define HAZARD_TIDE_HALF     FX_INT(7)       /* half as wide as the wave */
#define HAZARD_COIL_START    FX_RATIO(75, 10)
#define HAZARD_COIL_END      FX_RATIO(16, 10)
#define HAZARD_QUAKE_START   FX_INT(1)
#define HAZARD_MARK_LOCK     26u             /* the storm mark stands still this long before it falls */
#define HAZARD_BURST_WARNING 45u             /* a whirlpool swells this long before it bursts */

#endif
