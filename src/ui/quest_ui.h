/* quest_ui.h - what the player sees of quests and puzzles on the HUD.
 *
 * The tracker (current goals, with a needle towards the nearest place that
 * would do; it shows when a goal moves on and on H, see popup.h), banners when
 * a quest starts or moves on, the words at a puzzle, and the journal on J. All text about a quest comes from the quest book.
 *
 * Presentation only: nothing here touches SimState.
 */
#ifndef PG_QUEST_UI_H
#define PG_QUEST_UI_H

#include "../sim/sim.h"
#include "ui_art.h"

#include <raylib.h>

/* Every frame. `top` is where the tracker may begin; `tracker` and `words`
 * are off while a panel covers them (the search and the banners go on). */
typedef struct QuestHud { int top; bool tracker, words; } QuestHud;
void quest_ui_hud(const UiArt *art, const SimState *sim, Camera3D cam, QuestHud show);

/* The journal over the game, like the map: the mouse wheel scrolls. */
void quest_ui_journal(const UiArt *art, const SimState *sim);

#endif
