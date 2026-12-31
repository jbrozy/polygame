/* popup.h - what the HUD says and then takes away again.
 *
 * The screen belongs to the forest: only health, spells and the needle
 * to the next boss stay. Everything else comes up when it changes
 * and goes by itself, in one of four forms:
 *
 *   toast    a small card on the left: finds, gold, a birthday. Equal ones
 *            add up ("x3") instead of piling up
 *   banner   a framed window at the top, one at a time: quests, bosses, omens
 *   prompt   what can be done here, above the action bar. Never the key: keys
 *            are in Options > Controls and in the F1 window
 *   reveal   a line that belongs to a place on the HUD and shows for a few
 *            seconds after its value changed
 *
 * H brings every reveal back for a moment (popup_peek).
 *
 * Time here is the run's own time while nothing covers the HUD: a popup does
 * not run out behind the pause menu or a panel. Presentation only: nothing
 * here touches SimState.
 */
#ifndef PG_POPUP_H
#define PG_POPUP_H

#include "../sim/sim.h"
#include "ui_art.h"

/* First thing in every HUD frame. `covered`: a panel hides the HUD. */
void popup_frame(const SimState *sim, bool covered);
/* Last thing: prompts and the banner; toasts go into their column at (x, y). */
void popup_draw(const UiArt *art, int x, int y);

/* Lines with the same key are one card. key NULL: the text is the key. */
void popup_toast(const char *key, const char *text, Color c);

typedef enum PopupRank { POPUP_WAITS, POPUP_URGENT } PopupRank;   /* urgent: cuts the banner before it short */
/* head and text may be NULL. */
void popup_banner(PopupRank rank, const char *head, const char *title, const char *text, Color c);
int  popup_banner_bottom(void);   /* below the banner on screen, 0 = none is up */

/* For this frame only. */
void popup_prompt(const char *text, Color c, float alpha);

/* One per line of the HUD, static, zeroed. */
typedef struct Reveal {
    u32  run;      /* the run it was last asked in */
    u32  since;
    u64  value;
    bool on;       /* has changed in this run */
} Reveal;

typedef enum RevealStart { REVEAL_SILENT, REVEAL_AT_START } RevealStart;   /* does the first value of a run show? */
/* 0..1, how visible the line is: 1 for `seconds` after `value` changed. */
float popup_reveal(Reveal *r, u64 value, float seconds, RevealStart start);
/* Shows it again. False if it was still up. */
bool  popup_reveal_again(Reveal *r, float seconds);
u64   popup_hash(const char *text);

void  popup_peek(void);

/* New events of the run, each once; NULL when there are no more. Old ones
 * (a replay jumped, a co-op run caught up) are passed over. */
typedef struct EventCursor { u32 run, seen; } EventCursor;
const SimEvent *popup_next_event(const SimState *sim, EventCursor *cursor);

#endif
