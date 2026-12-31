/* person_look.h - who wears what (person_render.h): the clothes of a trade,
 * and within them a face, hair and dyes of their own for every seed. */
#ifndef PG_PERSON_LOOK_H
#define PG_PERSON_LOOK_H

#include "person_render.h"
#include "../sim/camp_npc.h"
#include "../sim/village.h"

PersonLook person_look_villager(VillageJob job, bool female, u32 age, u32 seed);
PersonLook person_look_settler(CampNpc who);

#endif
