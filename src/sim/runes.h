/* runes.h - runes: fixed trade-offs you socket to shape a build.
 *
 * Gear is random; runes are not. Every rune always does the same thing, most
 * have a drawback, and each can be socketed once. Sockets open with age
 * (see age.h), so the build gets more room the longer the run lasts.
 */
#ifndef PG_RUNES_H
#define PG_RUNES_H

#include "stats.h"

typedef enum RuneId {
    RUNE_NONE = 0,
    RUNE_EMBER,     /* projectile damage, slower casting      */
    RUNE_BONE,      /* melee damage and area                  */
    RUNE_HOLLOW,    /* crit chance, less health               */
    RUNE_WOLF,      /* speed                                  */
    RUNE_RAVEN,     /* fast, harder-hitting projectiles       */
    RUNE_WITCH,     /* more damage, much slower casting       */
    RUNE_HEARTH,    /* health                                 */
    RUNE_MOON,      /* crit multiplier, less area             */
    RUNE_COUNT
} RuneId;

#define RUNE_MAX_MODS 3

typedef struct RuneMod {
    u8  stat;
    u8  op;
    u16 required_tags;
    fx  value;
} RuneMod;

typedef struct RuneDef {
    const char *name;
    const char *lore;
    RuneMod mods[RUNE_MAX_MODS];
    u32 mod_count;
} RuneDef;

const RuneDef *rune_def(RuneId id);
void rune_add_modifiers(RuneId id, ModifierList *list);

#endif
