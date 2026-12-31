/* daylight.h - the light of the hour: from a dull, overcast day to a night
 * that is nearly black. The sun never comes through.
 *
 * It follows the clock the villagers live by (village_hour: six minutes a
 * day), so co-op players and replays see the same sky. Only looks depend on
 * it: nothing here can influence the simulation.
 */
#ifndef PG_DAYLIGHT_H
#define PG_DAYLIGHT_H

#include "../sim/sim.h"

#include <raylib.h>

typedef struct Daylight {
    Vector3 light;     /* what the sky's light multiplies a surface with */
    Color   fog;       /* also the sky at the horizon */
    Color   mist;      /* PostFxSettings.mist_color */
    Vector3 zenith;    /* the sky overhead */
    Vector3 halo;      /* the glow round the moon, or where the sun must be */
    Vector3 body;      /* towards the moon or the hidden sun */
    float   night;     /* 0 day .. 1 night: stars, the moon's disc, fireflies */
    float   lantern;   /* how strongly the staff lights the ground outdoors */
} Daylight;

float    daylight_hour(const SimState *s, float alpha);   /* 0 .. 24, alpha as for interpolation */
Daylight daylight_at(float hour);
/* The one light of crypts, caves and the story's opening, whatever the hour. */
Daylight daylight_timeless(void);

/* GLSL: dayLit(colour) is the colour under the sky's light, share of it 0..1.
 * Brightening bends towards white instead of clipping. */
#define DAYLIGHT_GLSL \
    "uniform vec3 skyLight;\n" \
    "vec3 dayLit(vec3 c, float share) {\n" \
    "    vec3 l = mix(vec3(1.0), skyLight, share);\n" \
    "    return c * l / (1.0 + c * max(l - 1.0, vec3(0.0)));\n" \
    "}\n"

#endif
