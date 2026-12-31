/* ui_art.h - the pixel-art UI textures and how to draw them.
 *
 * Art is authored at 1x and drawn at a whole-number scale (2x at 720p) with
 * point filtering, so pixels stay crisp. Coordinates passed to these helpers
 * are screen pixels; sizes inside the art (the README's numbers) are art
 * pixels and get multiplied by ui_scale(). A texture that failed to load is
 * drawn as a flat placeholder, never a crash.
 */
#ifndef PG_UI_ART_H
#define PG_UI_ART_H

#include <raylib.h>
#include <stdbool.h>

#define UI_CIRCLE_SLOT_TEXTURES 13   /* CIRCLE_SLOTS: core, Ring I-III */

typedef enum UiTex {
    UI_ACTIONBAR_LEFT, UI_ACTIONBAR_RIGHT, UI_ACTIONBAR_SLOT, UI_ACTIONBAR_READY,
    UI_BUTTON_NORMAL, UI_BUTTON_HOVER, UI_BUTTON_PRESSED, UI_BUTTON_DISABLED,
    UI_CROSSHAIR, UI_CURSOR, UI_DIVIDER,
    UI_HEALTH_BACK, UI_HEALTH_EDGE, UI_HEALTH_FILL, UI_HEALTH_FRAME, UI_HEALTH_ORB,
    UI_ICON_DASH, UI_ICON_GRAVE_BOLT, UI_ICON_HEX_SLAM,
    UI_ICON_LIGHTNING_STRIKE, UI_ICON_RAISE_SKELETON, UI_ICON_CORPSE_EXPLOSION, UI_ICON_FORGED, /* assets/spells */
    UI_ICON_UMBRAL_RIFT, UI_ICON_RIME_NOVA, UI_ICON_HOLLOW_MAW, UI_ICON_SOUL_SIPHON, UI_ICON_EMBER_MANTLE, UI_ICON_STORM_TOTEM,
    UI_ITEM_STAFF, UI_ITEM_HOOD, UI_ITEM_ROBE, UI_ITEM_BOOTS, UI_ITEM_RING, UI_ITEM_AMULET,
    UI_PANEL, UI_PANEL_CREST, UI_ROW_HOVER, UI_SPELLBOOK_TAB,
    UI_RUNE_EMBER, UI_RUNE_BONE, UI_RUNE_HOLLOW, UI_RUNE_WOLF, UI_RUNE_RAVEN, UI_RUNE_WITCH,
    UI_RUNE_HEARTH, UI_RUNE_MOON,
    UI_SLOT_EMPTY, UI_SLOT_GREEN, UI_SLOT_BLUE, UI_SLOT_VIOLET,
    UI_SOCKET_EMPTY, UI_SOCKET_HOVER, UI_SOCKET_LOCKED,
    UI_TOOLTIP,
    /* menus */
    UI_ARROW_LEFT, UI_ARROW_LEFT_HOVER, UI_ARROW_RIGHT, UI_ARROW_RIGHT_HOVER,
    UI_FIELD_NORMAL, UI_FIELD_FOCUS, UI_KEYCAP,
    UI_LIST_ROW, UI_LIST_ROW_HOVER, UI_LIST_ROW_SELECTED,
    UI_MENU_BEAM, UI_MENU_BG_SKY, UI_MENU_BG_FAR, UI_MENU_BG_MID, UI_MENU_BG_MIST, UI_MENU_BG_NEAR,
    UI_MENU_CHAIN, UI_MENU_LOGO, UI_MENU_MAGE, UI_MENU_MARKER,
    UI_MI_AGE, UI_MI_AUDIO, UI_MI_CONTINUE, UI_MI_CONTROLS, UI_MI_DAMAGE, UI_MI_DELETE, UI_MI_DICE,
    UI_MI_DPS, UI_MI_GEAR, UI_MI_GRAPHICS, UI_MI_MAIN_MENU, UI_MI_NEW_RUN, UI_MI_OPTIONS, UI_MI_QUIT,
    UI_MI_REPLAYS, UI_MI_RESTART, UI_MI_RUNES, UI_MI_SAVE, UI_MI_SEED, UI_MI_TIME,
    UI_MOUSE_LEFT, UI_MOUSE_MOVE, UI_MOUSE_RIGHT,
    UI_OVERLAY_DEATH, UI_OVERLAY_PAUSE,
    UI_SCROLL_THUMB, UI_SCROLL_TRACK, UI_SEAL_DESYNC, UI_SEAL_VALID,
    UI_SLIDER_FILL, UI_SLIDER_KNOB, UI_SLIDER_KNOB_HOVER, UI_SLIDER_TRACK,
    UI_SUMMARY_HEADSTONE, UI_TAB_ACTIVE, UI_TAB_NORMAL, UI_TITLE_PLATE,
    UI_TOGGLE_OFF, UI_TOGGLE_OFF_HOVER, UI_TOGGLE_ON, UI_TOGGLE_ON_HOVER,
    UI_AETHRAN_GLYPH, UI_AETHRAN_CREST, UI_AETHRAN_FOCUS,
    UI_AETHRAN_RING_OUTER, UI_AETHRAN_RING_MIDDLE, UI_AETHRAN_RING_INNER, UI_AETHRAN_ESSENCE,
    /* the spell circle at the altar (tools/gen_spellcircle_assets.lua) */
    UI_CIRCLE_PLATE,
    UI_CIRCLE_PIECE_0,                                   /* one stone per circle slot */
    UI_CIRCLE_INLAY_0 = UI_CIRCLE_PIECE_0 + UI_CIRCLE_SLOT_TEXTURES,   /* its glowing channel */
    UI_CIRCLE_EDGES   = UI_CIRCLE_INLAY_0 + UI_CIRCLE_SLOT_TEXTURES,
    UI_CIRCLE_FX_SNAP, UI_CIRCLE_FX_FIZZLE, UI_CIRCLE_FX_CORE, UI_CIRCLE_FX_TWINKLE,
    /* strips of 24x24 icons, by MaterialId - 1 and AccessoryId - 1 (tools/gen_craft_icons.py) */
    UI_MATERIALS, UI_ACCESSORIES,
    UI_SCRY_FRAME, UI_SCRY_MAGE, UI_SCRY_FOE, UI_SCRY_SKELETON, UI_SCRY_PARTICLES,
    UI_TEX_COUNT
} UiTex;

typedef struct UiArt {
    Texture2D tex[UI_TEX_COUNT];
    Font      font;         /* text, 11 px a line; raylib's own if the file is missing */
    Font      title_font;   /* blackletter for names and headings, 22 px */
} UiArt;

void ui_art_load(UiArt *art);
void ui_art_unload(UiArt *art);

int  ui_scale(void);                       /* 2 at 720p, 3 at 1080p, ... */
int  ui_set_scale_override(int scale);     /* 0 = follow the window height; returns what it was */
int  ui_anim_frame(int frame_count);       /* shared 140 ms animation clock */

/* Draw a whole texture, or one frame of a horizontal strip, cropped to
 * crop_w art pixels (-1 = full frame). */
void ui_blit(const UiArt *art, UiTex t, int x, int y);
void ui_blit_rotated(const UiArt *art, UiTex t, int cx, int cy, int scale, float degrees);
void ui_blit_frame(const UiArt *art, UiTex t, int frames, int frame, int x, int y, int crop_w);
/* Stretch to a screen rectangle (for row_hover). */
void ui_stretch(const UiArt *art, UiTex t, Rectangle dest, Color tint);
/* Nine-patch with borders scaled like the rest of the art. */
void ui_npatch(const UiArt *art, UiTex t, int border, Rectangle dest);
void ui_npatch_tinted(const UiArt *art, UiTex t, int border, Rectangle dest, Color tint);

/* Text in the pixel font at `size` times its 11 px base (times the UI scale):
 * 1 for body text, 2 for headings. UTF-8, so umlauts work. */
void  ui_text(const UiArt *art, const char *text, int x, int y, int size, Color c);
int   ui_text_width(const UiArt *art, const char *text, int size);
int   ui_text_height(const UiArt *art, int size);
/* Text sized in screen pixels, for what is not laid out in art pixels.
 * Never raylib's DrawText: its font does not belong in this forest. */
void  ui_label(const char *text, int x, int y, int px, Color c);
int   ui_label_width(const char *text, int px);
void  ui_text_shadowed(const UiArt *art, const char *text, int x, int y, int size, Color c);

/* Body text broken at spaces; x is the left edge, the centre or the right
 * edge. Returns the y below. */
typedef enum UiAlign { UI_ALIGN_LEFT, UI_ALIGN_CENTRE, UI_ALIGN_RIGHT } UiAlign;
int   ui_line_height(const UiArt *art);
int   ui_text_block(const UiArt *art, const char *text, int x, int y, int width, UiAlign align, Color c);
int   ui_text_block_height(const UiArt *art, const char *text, int width);

#endif
