/* age.h - the character grows older with play time, and only with play time.
 *
 * There is no experience. Age is a pure function of the tick counter, so two
 * runs of the same length always reach the same age, and it cannot be farmed.
 * Age feeds the modifier system like any other source, and unlocks rune
 * sockets.
 *
 * The default curve trades things off on purpose:
 *   wisdom   - damage and crit grow every year, without a cap (endless)
 *   youth    - a move speed bonus that fades over the first ten years
 *   frailty  - past AGE_FRAILTY_YEARS, max health and speed slowly decline
 * All numbers are in age.c. Changing them changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_AGE_H
#define PG_AGE_H

#include "../core/base.h"
#include "stats.h"

#define AGE_START_YEARS     16u
#define AGE_TICKS_PER_YEAR  (60u * 60u * 3u)   /* one year per 3 minutes of play */
#define AGE_MONTHS_PER_YEAR 12u
#define AGE_FRAILTY_YEARS   40u
#define AGE_MAX_RUNE_SOCKETS 6u

typedef struct Age {
    u32 years;
    u32 months;
} Age;

Age age_from_ticks(u32 tick);
u32 age_years_lived(u32 tick);         /* years since AGE_START_YEARS */
u32 age_rune_sockets(u32 tick);        /* how many rune sockets are open */
u32 age_ticks_until_next_socket(u32 tick);  /* 0 when all are open */
void age_add_modifiers(u32 tick, ModifierList *list);

#endif
