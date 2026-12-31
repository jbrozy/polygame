/* mage_render.h - the animated player character.
 *
 * Loads the rigged mage from assets/character (8 age stages, 8 clips) and
 * poses it from the simulation state every frame: idle, walk and run blended
 * by ground speed, dash, casting (on the upper body while the legs keep
 * running), hit and death. The look follows the run's age: the two nearest
 * stages are blended, so the mage greys and stoops a little every month.
 *
 * What the mage wears is seen on him (mage_gear.h).
 *
 * On top of the clips sits a procedural layer: cloth springs, leans, and the
 * terrain reaction (foot IK, pelvis height, slope lean), all solved on the
 * bone hierarchy so a bend carries everything below it.
 *
 * Everything here only reads SimState. Animation timing comes from sim ticks
 * where it must line up with gameplay (casts, dash) and from wall-clock time
 * where it is purely cosmetic (idle breathing, stride phase). Nothing here can
 * change a run. If the assets are missing, mage_render_create returns NULL
 * and the caller draws a placeholder.
 */
#ifndef PG_MAGE_RENDER_H
#define PG_MAGE_RENDER_H

#include "../sim/sim.h"
#include "ground.h"
#include "mage_gear.h"
#include "../platform/jobs.h"

#include <raylib.h>

typedef struct MageRenderer MageRenderer;

/* The clips in assets/character, found by name. */
typedef enum MageClip {
    MAGE_CLIP_IDLE, MAGE_CLIP_WALK, MAGE_CLIP_RUN, MAGE_CLIP_DASH, MAGE_CLIP_JUMP,
    MAGE_CLIP_CAST_BOLT, MAGE_CLIP_SLAM, MAGE_CLIP_HIT, MAGE_CLIP_DEATH,
    MAGE_CLIP_COUNT
} MageClip;

MageRenderer *mage_render_create(void);
void          mage_render_destroy(MageRenderer *m);
void          mage_render_set_material(MageRenderer *m, Shader shader, Texture2D grit);
/* Workers that cut the voxel figure anew each year; without them it is done
 * in one go. The pool must be destroyed after the mage. */
void          mage_render_set_jobs(MageRenderer *m, JobPool *jobs);
/* Starts cutting the figure into voxels at this age, so that the first draw need not. */
void          mage_render_prepare_voxels(MageRenderer *m, float age);

/* The ground the feet stand on (ground.h). It should be the surface as
 * drawn, so the feet meet what the player sees. A NULL `height` means flat
 * ground at the mage's own height. */
typedef Ground MageGround;

/* Advances the pose and draws the mage at pos facing yaw (radians, 0 = +z).
 * `alpha` is the interpolation between the previous and current tick, `dt`
 * the wall-clock frame time. The legs reach for `ground`: feet planted on
 * slopes and steps, pelvis lowered, torso leaning into climbs. Call inside
 * BeginMode3D. Returns the world position of the staff crystal, for the glow. */
Vector3 mage_render_draw(MageRenderer *m, const SimState *curr, float alpha, float dt,
                         Vector3 pos, float yaw, MageGround ground, Color tint);

/* The light of the staff's crystal, as last drawn. */
Color   mage_render_light(const MageRenderer *m);

/* Draws the pose from the last mage_render_draw again, elsewhere (the water
 * reflection) without advancing any animation state. */
Vector3 mage_render_redraw(MageRenderer *m, Vector3 pos, float yaw, Color tint);

/* Puppet mode for cutscenes: one clip at a given frame, at a fixed age,
 * in the plain clothes everybody starts in.
 * Loops wrap, one-shots hold their last frame. */
typedef struct MagePuppet {
    float    age;
    MageClip clip;
    float    frame;
    bool     loop;
    float    staff;      /* 0 folded away into the hand .. 1 whole */
    float    reach[2];   /* left, right arm: 0 as in the clip .. 1 the hand is at `hand` */
    Vector3  hand[2];    /* world */
} MagePuppet;

/* Returns the staff crystal. */
Vector3 mage_render_draw_puppet(MageRenderer *m, const MagePuppet *p, Vector3 pos, float yaw, Color tint);
int     mage_render_clip_frames(const MageRenderer *m, MageClip clip);

#endif
