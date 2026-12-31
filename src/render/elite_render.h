/* elite_render.h - how an elite announces itself: a sigil ring under its
 * feet, a shimmering ward while it has one, motes in its modifiers' colours,
 * and a name plate that lists the modifiers so the player can read the fight
 * before it starts. Presentation only.
 */
#ifndef PG_ELITE_RENDER_H
#define PG_ELITE_RENDER_H

#include "../sim/sim.h"
#include <raylib.h>

typedef struct Vfx Vfx;

/* Inside BeginMode3D, for one living elite drawn at `pos`. */
void elite_render_aura(Vfx *vfx, const Entity *e, Vector3 pos, float time);

/* After the 3D pass: plates over the elites near the camera. */
void elite_render_plates(const SimState *s, Camera3D cam);

/* "Grimbite the Pale": a rare's own name, made from its id and the seed. */
const char *elite_render_rare_name(const SimState *s, const Entity *e);

Color elite_rank_color(EliteRank rank);
Color elite_affix_color(EliteAffix affix);

#endif
