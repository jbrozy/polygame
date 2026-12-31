/* ui.h - HUD widgets and the character panel, drawn with the pixel-art UI.
 *
 * Immediate mode: everything is drawn and hit-tested in one pass from the
 * current SimState. The UI never changes the state itself; a click becomes a
 * SimCommand that goes through the normal input path, so it is recorded in
 * the replay like a key press. The game does not pause while the panel is
 * open: menu time is run time.
 */
#ifndef PG_UI_H
#define PG_UI_H

#include "../sim/accessories.h"
#include "../sim/sim.h"
#include "ui_art.h"

#include <raylib.h>

typedef struct UiCommand {
    u8 command;   /* SimCommand */
    u8 arg;
} UiCommand;

/* HUD pieces. Return the screen-space bottom of what they drew. */
int  ui_health_bar(const UiArt *art, const SimState *sim, int x, int y);
void ui_action_bar(const UiArt *art, const SimState *sim);
void ui_crosshair(const UiArt *art);
void ui_cursor(const UiArt *art);

UiCommand ui_character_panel(const UiArt *art, const SimState *sim);

/* Shared look, also used by the altar panel (altar_ui.c). */
#define UI_GOLD ((Color){ 240, 200, 90, 255 })

#define UI_TOOLTIP_MAX_LINES 18
#define UI_TOOLTIP_LINE_LEN  128
typedef struct Tooltip {
    char  lines[UI_TOOLTIP_MAX_LINES][UI_TOOLTIP_LINE_LEN];
    Color colors[UI_TOOLTIP_MAX_LINES];
    int   count;
} Tooltip;

void   ui_tip_add(Tooltip *t, Color c, const char *text);
void   ui_tip_draw(const UiArt *art, const Tooltip *t);
void   ui_heading(const UiArt *art, int x, int y, const char *text);
bool   ui_hovered(int x, int y, int w, int h);
void   ui_slot_tile(const UiArt *art, UiTex frame, UiTex icon, bool has_icon, int x, int y, bool hover);
UiTex  ui_spell_icon(SpellId id);
UiTex  ui_spell_icon_for_sim(const SimState *sim, SpellId id);
UiTex  ui_rarity_frame(Rarity r);
Color  ui_spell_rune_group_color(SpellRuneGroup g);
/* A spell rune drawn in a 24x24 art-pixel box: its group's colour, its
 * type's shape (element: diamond, form: hexagon, trigger: triangle). */
void   ui_spell_rune_icon(SpellRuneKind kind, int x, int y, int size);

UiCommand ui_altar_panel(const UiArt *art, const SimState *sim);

/* Item art and tooltip, shared with the settlers' dialogue (npc_ui.c). */
void   ui_tip_item(Tooltip *t, const Item *it);
const char *ui_format_mod(u32 stat, u32 op, u32 tags, fx value);   /* "+8% increased necrotic Damage" */
/* An item in its 28x28 slot, with its icon and marks; empty when not present. */
void   ui_item_tile(const UiArt *art, const Item *it, int x, int y, bool hover);
void   ui_accessory_icon(const UiArt *art, AccessoryId id, int x, int y);
void   ui_material_icon(const UiArt *art, MaterialId id, int x, int y);

/* A small arrow that shows a way; turn 0 = up = straight ahead. */
void   ui_needle(int cx, int cy, float turn, Color c);

/* In the pixel font, like the settlers' dialogue. */
bool   ui_button(const UiArt *art, int x, int y, int w, int h, const char *label, bool enabled);
/* Up to `visible` characters. Returns the y below the last line. */
int    ui_text_wrapped(const UiArt *art, const char *text, int x, int y, int width, int visible, Color c);

/* Shared formatting, also used by the HUD. */
const char *ui_format_stat(StatId stat, fx value);
const char *ui_format_affix(const ItemAffix *a);
Color       ui_rarity_color(Rarity r);
Color       ui_relic_color(void);   /* the warm gold of relic names and pillars */

#endif
