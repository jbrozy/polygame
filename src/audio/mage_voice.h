/* mage_voice.h - the mage speaks, and grows old doing it.
 *
 * One mouth: it says one thing at a time, a cry of pain cuts a spell short,
 * and small grunts are dropped rather than queued. Lines come in one set per
 * age (assets/audio/voice/<age>, made by tools/gen_voice.py); between two
 * sets the pitch glides, so the voice never jumps on a birthday.
 *
 * Presentation only, a part of audio.c: reads the sim, never writes it.
 */
#ifndef PG_MAGE_VOICE_H
#define PG_MAGE_VOICE_H

#include "../sim/sim.h"

typedef struct MageVoice MageVoice;

/* Needs an open audio device. NULL only when out of memory. */
MageVoice *mage_voice_create(void);
void       mage_voice_destroy(MageVoice *v);

/* Another run, or a jump in a replay: forget what was about to be said. */
void mage_voice_reset(MageVoice *v);

void mage_voice_event(MageVoice *v, const SimState *s, const SimEvent *ev);

/* Once per unpaused frame, after the events. `gain` is the finished volume. */
void mage_voice_update(MageVoice *v, const SimState *s, float gain, float dt);

#endif
