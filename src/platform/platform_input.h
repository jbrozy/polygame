/* platform_input.h - turns devices into a FrameInput. The only input code
 * that knows about keyboards, mice and gamepads. */
#ifndef PG_PLATFORM_INPUT_H
#define PG_PLATFORM_INPUT_H

#include "../game/game.h"

typedef struct InputSettings {
    float mouse_sensitivity;  /* binary angle units per pixel */
    bool  mouse_captured;
} InputSettings;

FrameInput platform_gather_input(const InputSettings *settings);

#endif
