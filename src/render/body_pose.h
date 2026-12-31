/* body_pose.h - posing a skeleton: what the mage (mage_render.c) and the
 * people (person_render.c) share. Raylib keeps poses in model space; the
 * procedural layer bends them in the space of each bone's parent, so a bent
 * spine carries the arms, and turns them back. No drawing, no state of its own. */
#ifndef PG_BODY_POSE_H
#define PG_BODY_POSE_H

#include "ground.h"

#include <raylib.h>
#include <stdbool.h>

#define RIG_MAX_BONES 256

typedef struct Rig {
    int count;
    int parent[RIG_MAX_BONES];
    int order[RIG_MAX_BONES];   /* bones, every parent before its children */
} Rig;

int  rig_bone(const Model *m, const char *name);   /* -1: none */
bool rig_order(Rig *r);                            /* fills `order`. False on a loop */

/* A clip between its keyframes. Loops wrap on keyframeCount - 1, because their
 * last frame repeats the first; one-shots hold their last frame. */
void pose_sample(const ModelAnimation *clip, float frame, bool loop, Transform *out, int bones);
void pose_blend(Transform *out, const Transform *a, const Transform *b, float t, int bones);
void pose_to_local(const Rig *r, const Transform *model, Transform *local);
void pose_to_model(const Rig *r, const Transform *local, Transform *model);

Quaternion quat_axis(float x, float y, float z, float deg);
/* Turns a bone of `local` by q, given in model axes, about its own joint; its
 * children follow. `model` is the pose the small procedural turns start from. */
void pose_turn(const Rig *r, const Transform *model, Transform *local, int bone, Quaternion q);

/* A chain of two bones and the joint at its end: thigh, shin, foot, or upper
 * arm, forearm, hand. */
typedef struct Limb { int upper, lower, end; } Limb;
/* Moves the end to `target`, the middle joint bending the way it already
 * bends. Model space. */
void solve_limb(Transform *pose, Limb limb, Vector3 target);

/* Hanging cloth, hair and beards: a damped spring for each bone. */
typedef struct ClothNode {
    float x, z;     /* angular deflection (degrees) */
    float vx, vz;   /* angular velocity (deg/s) */
} ClothNode;
void cloth_step(ClothNode *n, float tx, float tz, float stiffness, float damping, float max_deg, float dt);
/* Bends a bone by its node. `above` is the node of the bone above in the chain
 * or NULL: that bend already reaches this bone, so only the difference is added. */
void cloth_bend(const Rig *r, const Transform *model, Transform *local, int bone, const ClothNode *n, const ClothNode *above);

/* Feet on blocks. */
#define TREAD_REACH 0.6f        /* metres up or down from the land under the body */
typedef struct Tread {
    bool    on;                 /* the rest is set */
    Vector2 at;                 /* world, last frame */
    Vector2 spot;               /* where it came down: a planted foot keeps its block */
    float   height;             /* smoothed height of the ground it walks on */
} Tread;
/* The height a foot treads at. A swinging foot (`lift` metres over its rest)
 * looks along its way and rises before it reaches a step; a planted one stands
 * still on the block it came down on, though the clip slides it a little.
 * `centre` is the land under the body; no foot may be lower than *sole. */
float tread_step(Tread *f, Ground g, Vector2 at, float y, float yaw, float lift, float centre, float dt, float *sole);

#endif
