/* frame_clock.h - where the time of a whole frame goes, on the processor and
 * on the graphics card. Off (and free) unless `--bench-game` starts it. */
#ifndef PG_FRAME_CLOCK_H
#define PG_FRAME_CLOCK_H

typedef enum FramePart {
    FRAME_SIM,        /* input, simulation */
    FRAME_SOUND,
    FRAME_MIRROR,     /* camera, water rings, the river's mirror */
    FRAME_WORLD,      /* sky, land, forest, places */
    FRAME_FIGURES,    /* mage, creatures, loot, projectiles */
    FRAME_EFFECTS,    /* water, glow, particles */
    FRAME_POSTFX,     /* ambient occlusion, mist, anti-aliasing */
    FRAME_HUD,        /* everything flat, film grain */
    FRAME_PRESENT,    /* waiting for the card and the screen */
    FRAME_PART_COUNT
} FramePart;

void frame_clock_start(void);    /* from the next frame on; needs an open window */
void frame_clock_begin(void);    /* a frame begins */
void frame_clock_end_of(FramePart part);   /* what was done since the last call was this part */
void frame_clock_restart(void);  /* forgets what was measured so far */
void frame_clock_print(const char *place);   /* the mean since the restart */

#endif
