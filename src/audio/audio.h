/* audio.h - music and sound effects.
 *
 * Presentation only, like vfx: audio reads sim events and state and never
 * writes back, so nothing here can change a run or a replay. Its randomness
 * (pitch wobble, which footstep) is a local generator.
 *
 * Files come from <exe>/assets/audio, made by tools/gen_audio.py. A missing
 * file is just silent, and without a sound device every call is a no-op.
 */
#ifndef PG_AUDIO_H
#define PG_AUDIO_H

#include "../sim/sim.h"
#include "../render/intro.h"
#include <stdbool.h>

typedef struct Audio Audio;

typedef enum AudioScene {
    AUDIO_SCENE_MENU,     /* menus and the story intro: the hearth */
    AUDIO_SCENE_FOREST,
    AUDIO_SCENE_CRYPT,    /* down in a dungeon */
} AudioScene;

typedef enum UiSound {
    UI_SOUND_MOVE,        /* focus moved to another widget */
    UI_SOUND_CLICK,
    UI_SOUND_BACK,
} UiSound;

/* What happens at the altar's spell circle. The panel is immediate mode and
 * the sim never hears most of it (a rune carried about, turned over, held
 * over a ring), so the panel queues these and main.c hands them over. */
typedef enum AltarSound {
    ALTAR_SOUND_NONE,
    ALTAR_SOUND_OPEN,         /* the panel opened */
    ALTAR_SOUND_CLOSE,
    ALTAR_SOUND_LIFT,         /* a rune was picked up from the pouch */
    ALTAR_SOUND_TURN,         /* the carried rune was turned over */
    ALTAR_SOUND_RETURN,       /* put back into the pouch, unplaced */
    ALTAR_SOUND_SET,          /* a piece settled into the circle, variant = SpellRuneGroup (GROUP_NONE: a bridge stone) */
    ALTAR_SOUND_REMOVE,       /* a piece came back out */
    ALTAR_SOUND_REFUSE,       /* dropped where it does not fit, or no gold */
    ALTAR_SOUND_DISCARD,      /* a rune was thrown away */
    ALTAR_SOUND_FIT_HINT,     /* carried over a ring where it fits; variant 1: fits turned over */
    ALTAR_SOUND_SPELL,        /* another spell's circle was chosen */
    ALTAR_SOUND_RING_CLOSED,  /* variant = ring, 1..3 */
} AltarSound;

/* Opens the sound device. Call after InitWindow. */
Audio *audio_create(void);
void   audio_destroy(Audio *a);

/* Settings sliders, 0..100 each. */
void audio_set_volume(Audio *a, int master, int music, int effects, int voice);

/* Once per frame, after the sim advanced. `sim` is NULL when there is no run;
 * `paused` when the run is frozen behind a menu (the music steps back). */
void audio_update(Audio *a, const SimState *sim, AudioScene scene, bool paused, float dt);

void audio_ui(Audio *a, UiSound sound);
void audio_altar(Audio *a, AltarSound sound, int variant);
void audio_intro(Audio *a, IntroSound sound);

#endif
