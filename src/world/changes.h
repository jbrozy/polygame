/* changes.h - what a run has changed in the seeded world.
 *
 * The world is a pure function of its seed and stays one. The few things a
 * run alters for good are kept here instead, as short descriptions rather
 * than as terrain: "a scar of this kind, here, since that tick". Whoever
 * needs the details (veins, one day the houses of a new village) generates
 * them from the description, the same on every machine.
 *
 * The list is part of SimState and hashed. Entries keep their order.
 */
#ifndef PG_WORLD_CHANGES_H
#define PG_WORLD_CHANGES_H

#include "../core/fixed.h"

typedef enum WorldChangeKind {
    WORLD_CHANGE_NONE = 0,
    WORLD_CHANGE_SCAR,       /* subtype: the ladder tier of the boss that fell (scar.h) */
} WorldChangeKind;

#define WORLD_MAX_CHANGES     16
#define WORLD_CHANGE_PENDING  0xFFFFFFFFu   /* decided, but not begun: nobody is there to see it */

typedef struct WorldChange {
    u8  kind;       /* WorldChangeKind */
    u8  subtype;
    fx  x, z;
    u32 since;      /* tick it began, or WORLD_CHANGE_PENDING */
} WorldChange;

typedef struct WorldChanges {
    u32 count;
    WorldChange item[WORLD_MAX_CHANGES];
} WorldChanges;

#endif
