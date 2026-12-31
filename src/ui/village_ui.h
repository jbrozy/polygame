/* village_ui.h - the words of the living village (sim/village.h): names, the
 * talk over people's heads, and the notice board. German, like the rest of
 * the dialogue.
 *
 * Nothing is made up here. Every sentence is picked by what the simulation
 * holds: whom they like, what they remember, what they lack. Immediate mode,
 * like the other panels: a click becomes a CMD_VILLAGER or CMD_ERRAND. */
#ifndef PG_VILLAGE_UI_H
#define PG_VILLAGE_UI_H

#include "ui.h"

const char *ui_villager_name(const VillageState *v, u32 who);   /* "Else" */
const char *ui_villager_trade(const Villager *p);               /* "Wäscherin" */

/* "F  Anschlagbrett lesen", when the notice board is in reach. */
void ui_village_prompt(const SimState *sim);

/* Names and what people say to each other, over their heads. */
void ui_village_words(const UiArt *art, const SimState *sim, Camera3D cam, float time);

/* The notice board of village_here: slips with errands, answers, the
 * story, and the prices of the day. */
UiCommand ui_village_board(const UiArt *art, const SimState *sim, float time);

/* An errand of sim->villages for the journal and the tracker:
 * "Ein Brief nach Hagenheim", "Gib den Brief der Wache von Hagenheim". */
void ui_errand_title(const SimState *sim, const Errand *e, char *out, size_t size);
void ui_errand_goal(const SimState *sim, const Errand *e, char *out, size_t size);

/* Call on frames without the board, so that it opens afresh. */
void ui_village_board_closed(void);

#endif
