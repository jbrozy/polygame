/* scars.h - what a boss's scar does to those who walk in it.
 *
 * Every ladder boss slain in its turn leaves one scar (world/scar.h) where it
 * fell; a boss slain below a crypt wounds the land above. It begins to grow
 * once the mages are there to see it, and stays for the rest of the run.
 *
 *   - Everything in it counts as TUNE_SCAR_STAGES world stages later: tougher
 *     and rarer monsters, more elites, better loot and more gold.
 *   - Packs born in it are corrupted.
 *   - Its heart beats. The pulse runs out along the veins, burns a mage who
 *     stands on one (a step aside, a jump or a dash avoids it) and makes
 *     monsters on them faster for a while.
 *
 * Every number (tuning.h, TUNE_SCAR_*) changes outcomes: bump SIM_VERSION.
 */
#ifndef PG_SCARS_H
#define PG_SCARS_H

#include "sim.h"

void sim_add_scar(SimState *sim, u32 tier, Vec3fx at);   /* one per tier: a second moves the first */
void sim_update_scars(SimState *sim);

/* sim_scar_at and sim_stage_at, for everybody, are in sim.h. */
Corruption sim_scar_land(u32 tier);   /* how packs born in it are corrupted */

#endif
