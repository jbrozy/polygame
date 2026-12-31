/* sky.h - the sky behind the forest, by day and by night.
 *
 * A procedural sky drawn on a cube around the camera before anything else:
 * a gradient that starts at the fog colour on the horizon, so the fogged
 * forest melts into it, then stars, a pale moon with a halo, and slow thin
 * clouds that drift across both. By day the clouds close, with a pale smudge
 * where the sun must be (daylight.h). It writes no depth, so the post effects
 * still see it as "infinitely far". Visual only: it never touches the sim.
 */
#ifndef PG_SKY_H
#define PG_SKY_H

#include "daylight.h"

#include <raylib.h>

typedef struct Sky Sky;

Sky *sky_create(void);
void sky_destroy(Sky *sky);

/* Call inside BeginMode3D, first. */
void sky_draw(Sky *sky, Camera3D cam, const Daylight *light);

#endif
