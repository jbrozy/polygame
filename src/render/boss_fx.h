/* boss_fx.h - the light of the boss fights: warnings on the ground, what a
 * move sets off, and everything of a hazard that glows, smokes or lies flat.
 * Its solid pieces are in hazard_render.h.
 *
 * One language for all six: a red edge is where it will hurt, the fill is the
 * boss's own colour and grows until the blow falls. A pale edge is safe.
 * Presentation only. */
#ifndef PG_BOSS_FX_H
#define PG_BOSS_FX_H

#include "vfx.h"

typedef struct BossColors { Color light, deep, matter; } BossColors;   /* glow, shadow, what it throws about */
BossColors boss_colors(MobKind boss);

/* SIM_EVENT_BOSS, SIM_EVENT_HAZARD and a boss's SIM_EVENT_MOB_ATTACK. */
void boss_fx_event(Vfx *v, const SimState *s, const SimEvent *ev);

/* The body as it stands in this frame, in world space: attacks leave from
 * where they would. mob_render.c reads it off the bones; what a boss does not
 * have (a wisp's hands, a ghoul's blade) lies where it would be. */
typedef struct BossBody {
    u32     id;
    MobKind kind;
    float   seen;              /* seconds, when */
    float   scale;             /* 1 = as big as a man */
    Vector3 foot;              /* where it stands */
    Vector3 mouth, gaze;       /* gaze: the way the open mouth points, length 1 */
    Vector3 chest;
    Vector3 hand[2];           /* right, left: the claws, not the wrist */
    Vector3 grip, tip;         /* the weapon, and its far end */
    bool    armed;             /* there is a weapon */
} BossBody;

/* While a boss winds a move up (progress 0..1), while one goes on, and just
 * after the blow (strength 1..0). */
void boss_fx_windup(Vfx *v, const Entity *boss, const BossBody *body, float progress, float time);
void boss_fx_act(Vfx *v, const Entity *boss, const BossBody *body, float alpha, float time);
void boss_fx_after(Vfx *v, const Entity *boss, BossMove move, const BossBody *body, float strength, float time);

/* Every hazard in the arena. Call inside BeginMode3D, after hazard_render_draw. */
void boss_fx_hazards(Vfx *v, const SimState *prev, const SimState *s, float alpha, float time);

/* How far a hazard is, for both files that draw it. */
typedef struct HazardView {
    Vector3 pos, home;
    float   yaw, radius;
    float   arming;      /* 0..1 while it warns, 1 after */
    float   age;         /* seconds since it was armed, 0 before */
    float   left;        /* seconds it still has */
    bool    armed;
} HazardView;
HazardView hazard_view(const SimState *prev, const Entity *z, float alpha);
bool       hazard_is_blade(const Entity *e);                       /* a loose sword: a projectile that is drawn here */
float      hazard_toll(const Entity *z, const HazardView *h);   /* 0..1, how near a pulsing one is to its next hit */

#endif
