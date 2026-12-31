/* intro.h - the story intro: the dying master hands the apprentice his book
 * and staff, and his last words, a spell in a forgotten tongue, wake them.
 *
 * A cutscene drawn over the run's own spawn camp before the first tick. It
 * runs on wall-clock time and only reads SimState, so the run timer stands at
 * 00:00.000 until the intro is over and nothing of it is in the replay.
 * Space, Enter or a click shows the next line; Esc skips the whole intro.
 * The script (German lines, camera, pace) is data at the top of intro.c;
 * the book is tome.c, the effects are intro_fx.c.
 */
#ifndef PG_INTRO_H
#define PG_INTRO_H

#include "render.h"

typedef struct Intro Intro;

/* What there is to hear; main.c hands these to audio_intro. */
typedef enum IntroSound {
    INTRO_SOUND_NONE,
    INTRO_SOUND_BOOK_RISES,
    INTRO_SOUND_CHAINS,
    INTRO_SOUND_BOOK_LANDS,
    INTRO_SOUND_STAFF,
    INTRO_SOUND_FIRE_DIES,
    INTRO_SOUND_RING_1, INTRO_SOUND_RING_2, INTRO_SOUND_RING_3,
    INTRO_SOUND_CHAIN_SNAPS,
    INTRO_SOUND_EYE_OPENS,
    INTRO_SOUND_BURST,
    INTRO_SOUND_ANCESTORS,
    INTRO_SOUND_MASTER_FALLS,
    INTRO_SOUND_FOREST_WAKES,
    INTRO_SOUND_COUNT
} IntroSound;

/* Loads the master (the oldest mage stage) and builds the stage at the camp
 * of this run's spawn clearing. NULL if the character assets are missing:
 * then there is no intro. */
Intro *intro_create(const Renderer *r, const Game *g, bool voxels);
void   intro_destroy(Intro *in);

/* Draws one frame (inside BeginDrawing) and returns false once it is over. */
bool intro_frame(Intro *in, Renderer *r, const Game *g, const HudInfo *hud, float dt);

/* The next sound since the last frame, INTRO_SOUND_NONE when there is no more. */
IntroSound intro_take_sound(Intro *in);

#endif
