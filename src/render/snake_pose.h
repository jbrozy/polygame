/* snake_pose.h - poses the Drowned Wyrm (assets/mobs/water_snake.glb).
 *
 * The ground body lies along the path the snake actually slithered, kept as a
 * trail of world points, so it curls around the trees and banks it passed.
 * On the move the head swings in a travelling wave and the body follows the
 * curve it draws (snake_slither); every bone rests on the terrain as drawn,
 * bridging dips and rolling flat across side slopes.
 * The reared neck, head, jaws and hood take the clip pose and act out the boss
 * moves on top of it.
 *
 * Raylib keeps animation poses in model space, so turning one bone does not
 * carry its children along. This module converts the neck to parent-relative
 * transforms, applies its rotations there and rebuilds model space, so every
 * bone below a turned joint follows it. Render-side only: the sim never sees
 * any of this, and the trail is the only state kept between frames.
 */
#ifndef PG_SNAKE_POSE_H
#define PG_SNAKE_POSE_H

#include "ground.h"

#include <raylib.h>
#include <stdbool.h>

#define SNAKE_MAX_BONES 64
#define SNAKE_TAIL_BONES 13
#define SNAKE_NECK_BONES 4
#define SNAKE_TRAIL_POINTS 72   /* 0.25 m apart: 18 m of path, the body is 10.4 m */

typedef struct SnakeRig {
    bool ok;                              /* every bone below was found */
    int  bone_count;
    int  order[SNAKE_MAX_BONES];          /* parents before children */
    int  base, head, jaw_l, jaw_r, hood_l, hood_r, eye_l, eye_r;
    int  neck[SNAKE_NECK_BONES];
    int  tail[SNAKE_TAIL_BONES];          /* tail[0] next to the base, the last at the tip */
    float tail_len[SNAKE_TAIL_BONES];     /* rest length of each tail bone, metres */
} SnakeRig;

/* The path behind one snake, in world space, and its slither. */
typedef struct SnakeTrail {
    unsigned id;                          /* entity id, 0 = unused */
    int      newest;
    Vector3  pt[SNAKE_TRAIL_POINTS];
    Vector2  last;                        /* sim position (x, z) at the last snake_slither */
    float    travelled;                   /* metres along the ground: the wave's phase */
    float    amp;                         /* metres: the wave's width right now */
} SnakeTrail;

/* Where to draw the snake this frame. */
typedef struct SnakePlace {
    Vector3 pos;          /* on the drawn ground, swung aside by the wave */
    float   yaw;          /* radians: the body's heading along the wave */
    float   turn;         /* radians: yaw minus the sim's heading, for the head to undo */
} SnakePlace;

/* What the snake is doing this frame, from the sim state. */
typedef struct SnakeMotion {
    Vector3 pos;          /* world position of the origin, under the base of the neck */
    float   yaw;          /* radians, model +Z turned by this */
    float   scale;
    float   time;         /* seconds, for the living sway */
    float   speed;        /* m/s over the ground */
    int     move;         /* BossMove while attacking, -1 otherwise */
    float   progress;     /* 0..1 through the windup; 1 during the recovery */
    float   weight;       /* 0..1 how much of the move shows (fades out in the recovery) */
    int     side;         /* +1 / -1, alternates the sweeps of a combo */
    int     phase;        /* boss phase: wider, angrier */
    float   head_lag;     /* degrees the head still looks away from where the body faces */
    float   hit_age;      /* seconds since it was last hurt (large: not lately) */
    bool    dead;
    Ground  ground;       /* the drawn terrain the body lies on */
} SnakeMotion;

bool snake_rig_init(SnakeRig *rig, const Model *model);

/* At half health the PHASE move's windup reaches this point when the head
 * snaps round and it screams (audio.c and the eyes in mob_render.c follow). */
#define SNAKE_SCREAM_AT 0.8f

/* Lateral undulation: the head swings from side to side as it goes, one
 * wave every few body lengths, wider the faster it moves, and the body
 * follows the path the head drew. Every point of the body then travels along
 * the same curve, which is how a snake moves without sliding. The phase is
 * the distance travelled and the width only changes on the move, so nothing
 * slides when the snake stops. `pos`, `yaw` and `speed` (m/s) are the sim's.
 * Call once a frame before snake_trail_follow, with the place it returns;
 * calling it again in the same frame (the reflection) changes nothing. */
SnakePlace snake_slither(SnakeTrail *trail, unsigned id, Vector3 pos, float yaw, float speed,
                         float scale, Ground ground);

/* Records the snake's position; starts a fresh, gently coiled trail for a new id. */
void snake_trail_follow(SnakeTrail *trail, unsigned id, Vector3 pos, float yaw);

/* pose: the model-space pose sampled from the clips; overwritten with the result. */
void snake_pose(const SnakeRig *rig, const Model *model, const SnakeTrail *trail,
                const SnakeMotion *mo, Transform *pose);

#endif
