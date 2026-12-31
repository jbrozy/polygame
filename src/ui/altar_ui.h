/* altar_ui.h - the altar panel (spell crafting). Declared in ui.h as
 * ui_altar_panel; this header exists so render.c can include it by name. */
#ifndef PG_ALTAR_UI_H
#define PG_ALTAR_UI_H

#include "ui.h"
#include "../audio/audio.h"

/* The next sound the panel queued since last asked, ALTAR_SOUND_NONE when
 * there are no more. main.c drains this after drawing and plays them. */
AltarSound ui_altar_take_sound(int *variant);

/* For tools/altar_preview.c: carry a pouch rune as if it was picked up, and
 * where a circle slot's centre is on screen right now. */
void    ui_altar_debug_hold(int pouch, bool flipped);
Vector2 ui_altar_slot_point(u32 circle_slot);
void    ui_altar_debug_book(bool open);   /* open or close the spellbook */

#endif
