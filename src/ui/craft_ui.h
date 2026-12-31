/* craft_ui.h - the crafting panel (sim/crafting.h): the armor sets and
 * accessories that can be made, what they cost and where to find it, the
 * mage's pouch of materials, and the market when one is at hand.
 *
 * It opens anywhere (B), so a hunt can be planned; making things takes a
 * workbench. German around the items' own English text, like the settlers'
 * dialogue. Immediate mode: a click becomes a CMD_CRAFT, CMD_BUY_MATERIAL or
 * CMD_SELL_MATERIAL that goes through the normal input path and the replay. */
#ifndef PG_CRAFT_UI_H
#define PG_CRAFT_UI_H

#include "ui.h"

UiCommand ui_craft_panel(const UiArt *art, const SimState *sim);

/* "B  Werkbank", beside one. */
void ui_craft_prompt(const SimState *sim);

/* What the last kills left in the pouch: icons and counts, fading, bottom
 * left with `bottom` as their lower edge. */
void ui_material_notices(const UiArt *art, const SimState *sim, int bottom);

#endif
