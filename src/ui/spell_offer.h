/* spell_offer.h - what the mage may choose during a run, on the HUD: a spell
 * from a whole page (sim/spell_pages.h, keys 7 8 9) and a birthday's perk
 * (keys 4 5 6). A choice opens as a window in the corner, never stops the
 * fight, and folds into one line when it is left alone; the same keys open it
 * again, and only then take something.
 *
 * Presentation only: nothing here touches SimState.
 */
#ifndef PG_SPELL_OFFER_H
#define PG_SPELL_OFFER_H

#include "ui.h"

/* "spell page 3/7" and its bar. `a`: how visible. */
void ui_page_progress(const UiArt *art, const PlayerState *ps, int x, int y, float a);
#define UI_CHOICES_WIDTH 148   /* art pixels, with the gap beside them */
/* Bottom left, nothing while there is no choice. Returns the y above them. */
int  ui_choices(const UiArt *art, const SimState *sim);
/* CMD_CHOOSE_SPELL or CMD_CHOOSE_PERK when a key took one, else CMD_NONE. */
UiCommand ui_choice_key(const SimState *sim);

#endif
