/* dread.h - the forest's own malice.
 *
 * Every mage carries a dread that grows the longer they are off the roads in
 * dark woods (world_gloom) and sinks on safe ground: a road, the camp, a
 * settlement. Slaying monsters eases it. It never harms by itself, it decides
 * what the forest does:
 *
 *   DREAD_NOTICED   nothing yet, but the woods go quiet and eyes open (render)
 *   DREAD_STIRRED   roots reach up ahead of the mage (HAZARD_SNARE)
 *   DREAD_FULL      a pack takes the scent. It is heard from where it will
 *                   come, TUNE_HUNT_WARNING_TICKS before it does; who stands
 *                   on safe ground by then has shaken it off. In the black
 *                   woods a Stillwalker comes with it, from behind.
 *
 * The numbers are in tuning.h, the rules in dread.c.
 */
#ifndef PG_DREAD_H
#define PG_DREAD_H

#include "../core/base.h"

#define DREAD_NOTICED 350
#define DREAD_STIRRED 700
#define DREAD_FULL    1000

typedef enum DreadStage { DREAD_STAGE_CALM = 0, DREAD_STAGE_NOTICED, DREAD_STAGE_STIRRED } DreadStage;

typedef enum DreadEvent {
    DREAD_EVENT_NOTICED = 0,  /* at the mage */
    DREAD_EVENT_STIRRED,
    DREAD_EVENT_SCENT,        /* at the place the hunt will come from */
    DREAD_EVENT_HUNT,         /* it is here */
    DREAD_EVENT_SHAKEN,       /* the mage reached safe ground in time */
    DREAD_EVENT_STILLWALKER,  /* one has come, at its place */
    DREAD_EVENT_HELD,         /* it felt a gaze and stands */
    DREAD_EVENT_RESTLESS,     /* it has been stared at for too long and walks all the same */
} DreadEvent;

/* A Stillwalker walks only while no mage looks its way (Entity.boss_phase). */
typedef enum StillwalkerState { STILLWALKER_LOOSE = 0, STILLWALKER_HELD, STILLWALKER_RESTLESS } StillwalkerState;

#endif
