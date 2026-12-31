/* intro_fx.h - the effects of the story intro: sparks and motes, the rune
 * circle on the forest floor, the light that bursts out of the book, arcs,
 * the shockwave, and the eyes in the wood.
 *
 * The intro (intro.c) owns the timing and calls these; nothing here knows the
 * script. Presentation only, with its own throwaway randomness. */
#ifndef PG_INTRO_FX_H
#define PG_INTRO_FX_H

#include <raylib.h>
#include "../core/base.h"

#define INTRO_GREEN (Color){ 110, 255, 140, 255 }

typedef struct IntroFx IntroFx;

/* `centre` is the middle of the stage; the ground around it is sampled once. */
IntroFx *intro_fx_create(u64 world_seed, Vector3 centre);
void     intro_fx_destroy(IntroFx *efx);
void     intro_fx_update(IntroFx *efx, float dt);
float    intro_fx_random(IntroFx *efx, float lo, float hi);

/* Particle emitters. `n` is particles, fractions are kept by chance. */
void intro_fx_trail(IntroFx *efx, Vector3 from, float spread, float n, Color c);           /* drifting motes */
void intro_fx_stream(IntroFx *efx, Vector3 from, Vector3 to, float n, Color c);            /* curl from a to b */
void intro_fx_gather(IntroFx *efx, Vector3 to, float radius, float n, Color c);            /* sucked in from around */
void intro_fx_burst(IntroFx *efx, Vector3 at, float speed, int n, Color c);
void intro_fx_runes(IntroFx *efx, Vector3 at, float n);                                    /* letters fly up in a spiral */
void intro_fx_smoke(IntroFx *efx, Vector3 at, float n);

/* All of these are additive: call between begin and end, after opaque things. */
void intro_fx_begin(void);
void intro_fx_end(void);
void intro_fx_draw(IntroFx *efx, Camera3D cam);                                            /* the particles */
void intro_fx_circle(IntroFx *efx, const float ring[3], float flare, float time);          /* each ring 0..1 */
void intro_fx_wave(IntroFx *efx, float radius, float strength);
void intro_fx_beam(IntroFx *efx, Camera3D cam, Vector3 base, float height, float strength, float time);
void intro_fx_rays(IntroFx *efx, Camera3D cam, Vector3 at, float length, float strength, float time);
void intro_fx_arc(IntroFx *efx, Camera3D cam, Vector3 a, Vector3 b, float strength);
void intro_fx_glow(IntroFx *efx, Camera3D cam, Vector3 at, float size, Color c, float strength);
void intro_fx_flame(IntroFx *efx, Camera3D cam, Vector3 at, float size, Color c, float strength, float time);
/* A pair of eyes at `at` looking at the camera; open 0..1. */
void intro_fx_eyes(IntroFx *efx, Camera3D cam, Vector3 at, float open, Color c);

#endif
