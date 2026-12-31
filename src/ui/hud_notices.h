/* hud_notices.h - turns what happens in a run into popups (popup.h).
 * Presentation only: reads sim events, changes nothing. */
#ifndef PG_HUD_NOTICES_H
#define PG_HUD_NOTICES_H

#include "../sim/sim.h"

/* Every HUD frame, after popup_frame. `status` is the game's own short
 * message ("Replay saved"): it comes up when it changes. */
void hud_notices(const SimState *s, const char *status);

#endif
