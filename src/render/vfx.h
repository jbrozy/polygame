/* vfx.h - spell and combat effects: particles, lightning, shockwaves.
 *
 * Everything here is presentation. Effects are started by sim events
 * (vfx_read_events) or emitted each frame by the renderer for things that
 * exist in the sim (trails, telegraphs). Randomness is a local generator and
 * may differ between machines and frames: nothing flows back into the sim.
 */
#ifndef PG_VFX_H
#define PG_VFX_H

#include "../sim/sim.h"
#include "../world/world.h"
#include "fx_light.h"
#include <raylib.h>

typedef struct Vfx Vfx;
struct BossBody;

Vfx *vfx_create(void);
void vfx_destroy(Vfx *v);

/* Starts effects for events the sim wrote since the last call. Notices a
 * restarted run or a replay jump and starts over instead of replaying. */
void vfx_read_events(Vfx *v, const SimState *curr);
void vfx_update(Vfx *v, float dt);

/* Per-frame emitters for live things. */
void vfx_trail(Vfx *v, Vector3 pos, Vector3 dir, bool hostile, Color color); /* projectile embers */
void vfx_wisp_glow(Vfx *v, Vector3 pos);                             /* will-o'-wisp flicker */
void vfx_strike_telegraph(Vfx *v, Vector3 centre, float radius, float progress, Color color); /* 0..1 until it lands */
void vfx_windup(Vfx *v, Vector3 pos, float yaw, float reach, float progress);     /* a mob about to hit */
void vfx_boss_strike_telegraph(Vfx *v, Vector3 centre, float radius, float progress);
void vfx_boss_aura(Vfx *v, Vector3 pos, float height, u8 phase, Color glow);
void vfx_water_splash(Vfx *v, Vector3 pos, float power);

/* Corrupted land: motes drifting around `around` (the player), and the
 * haze that clings to monsters born there. */
/* Glowing motes and a low haze around a spot, in any colours. */
void vfx_motes(Vfx *v, Vector3 around, Color glow, Color haze, float strength);
/* A monster hurried on by a scar's pulse. */
void vfx_surge(Vfx *v, Vector3 pos, float height, Color color);
void vfx_corruption_motes(Vfx *v, Vector3 around, Corruption kind, float strength);
void vfx_corrupt_aura(Vfx *v, Vector3 pos, float height, Corruption kind);

/* Motes in the colours of an elite's modifiers (elite_render.c draws the rest). */
void vfx_elite_aura(Vfx *v, Vector3 pos, float height, const Entity *e);
/* Spell rune conditions on a creature: flames, frost, ice, sparks. */
void vfx_conditions(Vfx *v, Vector3 pos, float height, const Entity *e);
/* The newer spells: a Hollow Maw or Storm Totem at `at` (life_left 1..0), and
 * the Ember Mantle around the mage. `time` is seconds, for the shimmer. */
void vfx_zone(Vfx *v, Vector3 at, float radius, SpellId spell, float life_left, float time);
void vfx_mantle(Vfx *v, Vector3 at, float radius, float life_left, float time);
/* Motes rising off an altar's rune. */
void vfx_altar(Vfx *v, Vector3 top, Color glow);
/* Sparks and heat over a burning puzzle bowl. */
void vfx_puzzle_fire(Vfx *v, Vector3 top);

/* The colour of a corruption: `glow` for light, otherwise a dark ground tone. */
Color corruption_color(Corruption kind, bool glow);

/* The colour of a damage type, for numbers and sparks. */
Color damage_type_color(DamageType type);

/* The colour a puzzle's piece lights up in, for its model, the effects and
 * the HUD. PUZZLE_GOLD is the pale gold of puzzles in general. */
#define PUZZLE_GOLD (Color){ 255, 214, 132, 255 }
Color puzzle_piece_color(PuzzleKind kind, u32 piece, u8 element);

/* The brushes, for effects that live in files of their own (boss_fx.c).
 * What moves is emitted once and looks after itself ... */
float vfx_random(Vfx *v, float lo, float hi);
int   vfx_rate(Vfx *v, float per_second);                  /* how many to emit this frame */
void  vfx_glow(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c, float gravity);
void  vfx_spot(Vfx *v, Vector3 at, float size, Color c);   /* a soft light for this frame only, at any frame rate: call it again */
void  vfx_smoke(Vfx *v, Vector3 at, Vector3 vel, float life, float size0, float size1, Color c);
void  vfx_burst(Vfx *v, Vector3 at, int count, float speed, float life, float size, Color c);
void  vfx_dust(Vfx *v, Vector3 at, int count, float radius);
void  vfx_chunks(Vfx *v, Vector3 at, int count, float speed, Color c);
void  vfx_souls(Vfx *v, Vector3 at, int count, Color c);
void  vfx_implode(Vfx *v, Vector3 at, int count, float radius, float life, Color c);
void  vfx_wave(Vfx *v, Vector3 centre, float from, float to, float width, float life, Color c);
void  vfx_bolt(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c);
void  vfx_beam(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c);
void  vfx_flash(Vfx *v, float strength);
void  vfx_spark(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c, float gravity);   /* a hot streak along its flight */
void  vfx_rubble(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c);                 /* one solid block, thrown */
/* A blade of light that sweeps an arc from one side (-1, 1) to the other. */
void  vfx_slash(Vfx *v, Vector3 centre, float yaw, float half_angle, float reach, float side, float tilt, float life, Color c);
/* The ground breaks open around `at` (half_angle PI) or along `yaw`; it glows, cools and stays a while. */
void  vfx_crack(Vfx *v, Vector3 at, float yaw, float half_angle, float reach, float soot, float life, Color glow);
/* A thread of light that hangs where `at` has been, soft at its edges and thin
 * at its end. Fed every frame under one key; left alone it fades. */
void  vfx_stream(Vfx *v, u32 key, Vector3 at, float width, float life, Color c);
/* A spell circle drawn into the air, square to `normal`: it writes itself, turns
 * and fades. `star` points, a small ring on its rim for each of `marks`. */
void  vfx_sigil(Vfx *v, Vector3 at, Vector3 normal, float radius, int star, int marks, float life, Color c);
/* vfx_wave with soft edges. */
void  vfx_ripple(Vfx *v, Vector3 centre, float from, float to, float width, float life, Color c);
/* Light on everything near it. Life 0: this frame only, so call it again. */
void  vfx_light(Vfx *v, Vector3 at, Color c, float strength, float reach, float life);
FxLights vfx_lights(const Vfx *v, Vector3 eye);            /* the few that matter most from here */
/* Where a boss's mouth, hands and weapon were when it was last drawn (boss_fx.h):
 * an event comes before the frame that shows it. */
void  vfx_keep_body(Vfx *v, const struct BossBody *body);
const struct BossBody *vfx_body(const Vfx *v, MobKind boss, Vector3 near);      /* NULL: never seen */
/* The path of an edge from `a` to `b`, fed every frame: fast edges leave a trail of light. */
void  vfx_ribbon(Vfx *v, u32 key, Vector3 a, Vector3 b, float fastest, Color c);
/* ... and what lies on the ground is drawn anew every frame, inside BeginMode3D. */
float vfx_land(const Vfx *v, float x, float y, float z);   /* clear of the ground there, or of the floor at about height y */
void  vfx_mark_ring(const Vfx *v, Vector3 centre, float radius, float width, Color c);
void  vfx_mark_sector(const Vfx *v, Vector3 centre, float yaw, float half_angle, float from, float to, Color c, int blend);
void  vfx_mark_lane(const Vfx *v, Vector3 from, Vector3 to, float half_width, Color c, int blend);

/* Draws particles, bolts and rings. Call inside BeginMode3D, after opaque
 * geometry. */
void vfx_draw(Vfx *v, Camera3D cam);

/* Full-screen feedback after the 3D pass: lightning flash, pain vignette. */
void vfx_draw_screen(const Vfx *v);

/* A ring on the ground that follows the terrain. */
void vfx_ground_ring(u64 world_seed, Vector3 centre, float radius, float width, Color color);

#endif
