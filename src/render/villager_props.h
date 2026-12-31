/* villager_props.h - what villagers carry about (sim/village.h Carry): a sack
 * of grain on the shoulder, logs in the arms, a mug in the hand. Each is a
 * small model of boxes made in code (figure_render.h): in the voxel look it is
 * cut into the same small blocks as who carries it. Render only. */
#ifndef PG_VILLAGER_PROPS_H
#define PG_VILLAGER_PROPS_H

#include <raylib.h>
#include "cull.h"
#include "person_render.h"
#include "../sim/village.h"

void villager_props_load(Shader fog);
void villager_props_unload(void);   /* after figure_render_wait */

/* Where their hands hold it; not between figure_begin and figure_end. Water
 * and herbs go in a bucket and a basket, which are tools. */
void villager_props_draw(const Person *who, Carry carry, const Culler *culler);

/* The notice board of a settlement (village_board_at), foot at `world`. */
void villager_props_draw_board(const Culler *culler, Matrix world);

#endif
