/* elites.h - elite monsters and their modifiers.
 *
 * The forest does not get harder by inflating every monster's health each
 * year. It gets harder by fielding more elites, with more modifiers, that
 * hit harder: a shielded wolf pack is a different fight from a plain one,
 * and that difference is what a build has to answer.
 *
 * Two ranks, as in the old ARPGs:
 *   champion  a whole pack shares one or two modifiers (blue plate)
 *   rare      a single leader with two to four modifiers (gold plate)
 * Hunting-ground leaders and roaming elite packs are rares.
 *
 * Threat = years lived + ELITE_THREAT_PER_STAGE x world stage. It decides how
 * often packs come out as elites, how many modifiers they roll and how strong
 * each modifier is. Every roll draws from sim->spawn_rng, so the elites of a
 * run come from its seed like everything else.
 *
 * Every value here changes outcomes: bump SIM_VERSION when editing.
 */
#ifndef PG_ELITES_H
#define PG_ELITES_H

#include "../core/base.h"

typedef enum EliteRank {
    ELITE_NONE = 0,
    ELITE_CHAMPION,
    ELITE_RARE,
    ELITE_RANK_COUNT
} EliteRank;

typedef enum EliteAffix {
    ELITE_AFFIX_SHIELDED = 0,  /* a ward soaks hits first and comes back when left alone */
    ELITE_AFFIX_BLINKING,      /* tears through the dark to land beside its prey */
    ELITE_AFFIX_VAMPIRIC,      /* heals for part of every blow it lands */
    ELITE_AFFIX_VOLATILE,      /* bursts a moment after it dies */
    ELITE_AFFIX_HASTED,        /* runs faster, winds up and recovers sooner */
    ELITE_AFFIX_STALWART,      /* cannot be frozen or staggered, barely chilled */
    ELITE_AFFIX_WARDED,        /* resists every damage type: penetration matters */
    ELITE_AFFIX_MENDING,       /* pulses healing into the monsters around it */
    ELITE_AFFIX_COUNT
} EliteAffix;

STATIC_ASSERT(ELITE_AFFIX_COUNT <= 16, "affixes are a u16 bit set on Entity");

#define ELITE_THREAT_PER_STAGE 3u

typedef struct EliteAffixDef {
    const char *name;     /* shown on the name plate */
    u8 r, g, b;           /* plate and aura colour */
    u8 weight;            /* relative chance to roll */
    u8 min_threat;        /* first rolls at this threat */
} EliteAffixDef;

const EliteAffixDef *elite_affix_def(EliteAffix affix);
const char *elite_rank_name(EliteRank rank);

#endif
