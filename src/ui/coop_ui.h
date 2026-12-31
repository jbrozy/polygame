/* coop_ui.h - what playing with others adds to the screen: names over the
 * companions, a line with their health for each, how to raise the fallen,
 * and the state of the connection. Draws nothing in a solo run. */
#ifndef PG_COOP_UI_H
#define PG_COOP_UI_H

#include "../game/coop.h"

#include <raylib.h>

/* Every seat has its colour, on name tags, in the list and on the map. */
Color coop_seat_color(u32 seat);

/* prev, curr and t as in render_frame; v may be NULL. */
void coop_ui_draw(const CoopView *v, const SimState *prev, const SimState *curr, float t, Camera3D cam);

#endif
