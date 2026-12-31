/* feel.h - game feel: what makes a hit land.
 *
 * Hit-stop, screen shake, camera kicks and per-creature hit reactions, all
 * worked out from the sim's events. Nothing here flows back into the sim:
 * hit-stop only slows the wall clock that feeds the fixed-tick loop (like the
 * pause menu does), so every tick still gets the same input and replays and
 * hashes are untouched.
 */
#ifndef PG_FEEL_H
#define PG_FEEL_H

#include "../sim/sim.h"
#include <raylib.h>

typedef struct Feel Feel;

Feel *feel_create(void);
void  feel_destroy(Feel *f);

/* 0..1 from the settings: how hard the camera shakes and kicks (hit-stop and
 * hit reactions stay, they carry the timing). */
void feel_set_intensity(Feel *f, float shake);

/* Reads the events the sim wrote since the last call. A restart or a replay
 * jump starts over silently. */
void feel_read_events(Feel *f, const SimState *curr);
/* Real seconds, every frame, also while frozen. */
void feel_update(Feel *f, float dt);

/* Multiplies the frame time fed to the sim: 0 during a hit-stop, 1 normally. */
float feel_time_scale(const Feel *f);

/* Shake, recoil and fov kick, added to the gameplay camera. Small, so the
 * crosshair stays honest. */
void feel_apply_camera(const Feel *f, Camera3D *cam);

/* Screen overlay after the 3D pass: the warm edge flash of a crit or a kill. */
void feel_draw_screen(const Feel *f);

/* How a creature was hit last: for the flash, squash and recoil it shows. */
typedef struct FeelHit {
    float   age;       /* real seconds since the hit */
    Vector3 dir;       /* xz, away from the mage */
    float   power;     /* 0..~1.6 */
    Color   color;     /* the damage type's colour */
    bool    crit;
    bool    frozen;    /* a hit-stop is holding the world right now */
} FeelHit;

/* False when the entity was not hit recently. */
bool feel_hit_for(const Feel *f, u32 entity_id, FeelHit *out);

#endif
