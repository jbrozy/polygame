/* dread_render.h - how the forest's malice (sim/dread.h) looks: eyes that open
 * in the dark and close under a direct gaze, mist that rises, and a red
 * breath at the edge of the picture on the side a hunt will come from.
 * Reads the sim, never writes it. */
#ifndef PG_DREAD_RENDER_H
#define PG_DREAD_RENDER_H

#include "vfx.h"
#include "../sim/sim.h"

#include <raylib.h>

#define DREAD_EYES 6

typedef struct DreadRender {
    struct { Vector3 at; Vector3 side; float open, age, life; bool hunts; } eyes[DREAD_EYES];   /* open 0..1; life 0: a free place */
    float next;      /* seconds until the next pair opens */
    float dread;     /* 0..1, eased */
    float pulse;     /* seconds since a hunt was announced */
} DreadRender;

/* Inside BeginMode3D. */
void  dread_render_eyes(DreadRender *d, Vfx *v, const SimState *s, Camera3D cam, float dt);
/* How much of its mist the forest has drawn up (PostFxSettings.dread). */
float dread_render_mist(DreadRender *d, const SimState *s, float dt);
/* Over the 3D picture, under the HUD. */
void  dread_render_screen(const DreadRender *d, const SimState *s);
/* The notice for a SIM_EVENT_DREAD; NULL: none is worth words. */
const char *dread_line(DreadEvent what);

#endif
