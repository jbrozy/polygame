/* npc_ui.h - talking to the camp settlers (sim/camp_npc.h): the prompt when
 * the mage is near one, and the dialogue with their services. German, like
 * the intro. Immediate mode, like the other panels: a click becomes a
 * CMD_CAMP_NPC that goes through the normal input path and the replay. */
#ifndef PG_NPC_UI_H
#define PG_NPC_UI_H

#include "ui.h"

const char *ui_npc_name(CampNpc npc);    /* "Grete" */
const char *ui_npc_title(CampNpc npc);   /* "die Krämerin" */

/* "F  mit Grete sprechen", when a settler is in reach. */
void ui_npc_prompt(const SimState *sim);

/* The dialogue with settler `npc`; `time` drives the typing of the greeting. */
UiCommand ui_npc_panel(const UiArt *art, const SimState *sim, CampNpc npc, float time);

/* Call on frames without the dialogue, so the next one greets anew. */
void ui_npc_panel_closed(void);

/* A banner when a settler arrives at the camp (SIM_EVENT_NPC_ARRIVED). */
const char *ui_npc_arrival_text(CampNpc npc);
void ui_npc_notices(const SimState *sim);

#endif
