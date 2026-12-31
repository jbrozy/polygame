#include "ui_art.h"
#include "../core/base.h"

#include <rlgl.h>
#include <string.h>

static const char *FILES[UI_TEX_COUNT] = {
    [UI_ACTIONBAR_LEFT] = "actionbar_left", [UI_ACTIONBAR_RIGHT] = "actionbar_right",
    [UI_ACTIONBAR_SLOT] = "actionbar_slot", [UI_ACTIONBAR_READY] = "actionbar_ready",
    [UI_BUTTON_NORMAL] = "button_normal", [UI_BUTTON_HOVER] = "button_hover",
    [UI_BUTTON_PRESSED] = "button_pressed", [UI_BUTTON_DISABLED] = "button_disabled",
    [UI_CROSSHAIR] = "crosshair", [UI_CURSOR] = "cursor", [UI_DIVIDER] = "divider",
    [UI_HEALTH_BACK] = "healthbar_back", [UI_HEALTH_EDGE] = "healthbar_edge", [UI_HEALTH_FILL] = "healthbar_fill",
    [UI_HEALTH_FRAME] = "healthbar_frame", [UI_HEALTH_ORB] = "healthbar_orb",
    [UI_ICON_DASH] = "icon_dash", [UI_ICON_GRAVE_BOLT] = "icon_grave_bolt", [UI_ICON_HEX_SLAM] = "icon_hex_slam",
    [UI_ICON_LIGHTNING_STRIKE] = "spells/icon_lightning_strike", [UI_ICON_RAISE_SKELETON] = "spells/icon_raise_skeleton",
    [UI_ICON_CORPSE_EXPLOSION] = "spells/icon_corpse_explosion", [UI_ICON_FORGED] = "spells/icon_forged",
    [UI_ICON_UMBRAL_RIFT] = "spells/icon_umbral_rift", [UI_ICON_RIME_NOVA] = "spells/icon_rime_nova",
    [UI_ICON_HOLLOW_MAW] = "spells/icon_hollow_maw", [UI_ICON_SOUL_SIPHON] = "spells/icon_soul_siphon",
    [UI_ICON_EMBER_MANTLE] = "spells/icon_ember_mantle", [UI_ICON_STORM_TOTEM] = "spells/icon_storm_totem",
    [UI_ITEM_STAFF] = "item_staff", [UI_ITEM_HOOD] = "item_hood", [UI_ITEM_ROBE] = "item_robe",
    [UI_ITEM_BOOTS] = "item_boots", [UI_ITEM_RING] = "item_ring", [UI_ITEM_AMULET] = "item_amulet",
    [UI_PANEL] = "panel", [UI_PANEL_CREST] = "panel_crest", [UI_ROW_HOVER] = "row_hover",
    [UI_SPELLBOOK_TAB] = "spellbook_tab",
    [UI_RUNE_EMBER] = "rune_ember", [UI_RUNE_BONE] = "rune_bone", [UI_RUNE_HOLLOW] = "rune_hollow",
    [UI_RUNE_WOLF] = "rune_wolf", [UI_RUNE_RAVEN] = "rune_raven", [UI_RUNE_WITCH] = "rune_witch",
    [UI_RUNE_HEARTH] = "rune_hearth", [UI_RUNE_MOON] = "rune_moon",
    [UI_SLOT_EMPTY] = "slot_empty", [UI_SLOT_GREEN] = "slot_green", [UI_SLOT_BLUE] = "slot_blue",
    [UI_SLOT_VIOLET] = "slot_violet",
    [UI_SOCKET_EMPTY] = "socket_empty", [UI_SOCKET_HOVER] = "socket_hover", [UI_SOCKET_LOCKED] = "socket_locked",
    [UI_TOOLTIP] = "tooltip",
    [UI_ARROW_LEFT] = "arrow_left", [UI_ARROW_LEFT_HOVER] = "arrow_left_hover",
    [UI_ARROW_RIGHT] = "arrow_right", [UI_ARROW_RIGHT_HOVER] = "arrow_right_hover",
    [UI_FIELD_NORMAL] = "field_normal", [UI_FIELD_FOCUS] = "field_focus", [UI_KEYCAP] = "keycap",
    [UI_LIST_ROW] = "list_row", [UI_LIST_ROW_HOVER] = "list_row_hover", [UI_LIST_ROW_SELECTED] = "list_row_selected",
    [UI_MENU_BEAM] = "menu_beam", [UI_MENU_BG_SKY] = "menu_bg_sky", [UI_MENU_BG_FAR] = "menu_bg_far",
    [UI_MENU_BG_MID] = "menu_bg_mid", [UI_MENU_BG_MIST] = "menu_bg_mist", [UI_MENU_BG_NEAR] = "menu_bg_near",
    [UI_MENU_CHAIN] = "menu_chain", [UI_MENU_LOGO] = "menu_logo", [UI_MENU_MAGE] = "menu_mage",
    [UI_MENU_MARKER] = "menu_marker",
    [UI_MI_AGE] = "menu_icon_age", [UI_MI_AUDIO] = "menu_icon_audio", [UI_MI_CONTINUE] = "menu_icon_continue",
    [UI_MI_CONTROLS] = "menu_icon_controls", [UI_MI_DAMAGE] = "menu_icon_damage", [UI_MI_DELETE] = "menu_icon_delete",
    [UI_MI_DICE] = "menu_icon_dice", [UI_MI_DPS] = "menu_icon_dps", [UI_MI_GEAR] = "menu_icon_gear",
    [UI_MI_GRAPHICS] = "menu_icon_graphics", [UI_MI_MAIN_MENU] = "menu_icon_main_menu",
    [UI_MI_NEW_RUN] = "menu_icon_new_run", [UI_MI_OPTIONS] = "menu_icon_options", [UI_MI_QUIT] = "menu_icon_quit",
    [UI_MI_REPLAYS] = "menu_icon_replays", [UI_MI_RESTART] = "menu_icon_restart", [UI_MI_RUNES] = "menu_icon_runes",
    [UI_MI_SAVE] = "menu_icon_save", [UI_MI_SEED] = "menu_icon_seed", [UI_MI_TIME] = "menu_icon_time",
    [UI_MOUSE_LEFT] = "mouse_left", [UI_MOUSE_MOVE] = "mouse_move", [UI_MOUSE_RIGHT] = "mouse_right",
    [UI_OVERLAY_DEATH] = "overlay_death", [UI_OVERLAY_PAUSE] = "overlay_pause",
    [UI_SCROLL_THUMB] = "scroll_thumb", [UI_SCROLL_TRACK] = "scroll_track",
    [UI_SEAL_DESYNC] = "seal_desync", [UI_SEAL_VALID] = "seal_valid",
    [UI_SLIDER_FILL] = "slider_fill", [UI_SLIDER_KNOB] = "slider_knob", [UI_SLIDER_KNOB_HOVER] = "slider_knob_hover",
    [UI_SLIDER_TRACK] = "slider_track", [UI_SUMMARY_HEADSTONE] = "summary_headstone",
    [UI_TAB_ACTIVE] = "tab_active", [UI_TAB_NORMAL] = "tab_normal", [UI_TITLE_PLATE] = "title_plate",
    [UI_TOGGLE_OFF] = "toggle_off", [UI_TOGGLE_OFF_HOVER] = "toggle_off_hover",
    [UI_TOGGLE_ON] = "toggle_on", [UI_TOGGLE_ON_HOVER] = "toggle_on_hover",
    [UI_AETHRAN_GLYPH] = "aethran_glyph", [UI_AETHRAN_CREST] = "aethran_crest",
    [UI_AETHRAN_FOCUS] = "aethran_focus",
    [UI_AETHRAN_RING_OUTER] = "aethran_ring_outer", [UI_AETHRAN_RING_MIDDLE] = "aethran_ring_middle",
    [UI_AETHRAN_RING_INNER] = "aethran_ring_inner", [UI_AETHRAN_ESSENCE] = "aethran_essence",
    [UI_CIRCLE_PLATE] = "circle_plate", [UI_CIRCLE_EDGES] = "circle_edges",
    [UI_CIRCLE_FX_SNAP] = "circle_fx_snap", [UI_CIRCLE_FX_FIZZLE] = "circle_fx_fizzle",
    [UI_CIRCLE_FX_CORE] = "circle_fx_core", [UI_CIRCLE_FX_TWINKLE] = "circle_fx_twinkle",
    [UI_MATERIALS] = "crafting/materials", [UI_ACCESSORIES] = "crafting/accessories",
    [UI_SCRY_FRAME] = "scry_frame", [UI_SCRY_MAGE] = "scry_mage", [UI_SCRY_FOE] = "scry_foe",
    [UI_SCRY_SKELETON] = "scry_skeleton", [UI_SCRY_PARTICLES] = "scry_particles",
};

/* The numbered circle textures (circle_piece_00 ...) are named, not listed. */
static const char *tex_name(int i)
{
    if (i >= UI_CIRCLE_PIECE_0 && i < UI_CIRCLE_PIECE_0 + UI_CIRCLE_SLOT_TEXTURES)
        return TextFormat("circle_piece_%02d", i - UI_CIRCLE_PIECE_0);
    if (i >= UI_CIRCLE_INLAY_0 && i < UI_CIRCLE_INLAY_0 + UI_CIRCLE_SLOT_TEXTURES)
        return TextFormat("circle_inlay_%02d", i - UI_CIRCLE_INLAY_0);
    return FILES[i];
}

static const Color PLACEHOLDER = { 90, 40, 110, 200 };

static Font label_font;   /* the body font, for text drawn without an UiArt at hand */

static Font load_font(const char *name)
{
    const char *path = TextFormat("%sassets/ui/%s.fnt", GetApplicationDirectory(), name);
    if (!FileExists(path)) {
        TraceLog(LOG_WARNING, "missing UI font %s, using the default font", path);
        return GetFontDefault();
    }
    Font font = LoadFont(path);   /* the default font again if the file is broken */
    SetTextureFilter(font.texture, TEXTURE_FILTER_POINT);
    return font;
}

void ui_art_load(UiArt *art)
{
    memset(art, 0, sizeof *art);
    for (int i = 0; i < UI_TEX_COUNT; ++i) {
        /* the build copies assets/ next to the executable */
        /* plain names live in assets/ui (regenerated by tools/); others name their folder */
        const char *name = tex_name(i);
        if (!name) continue;
        bool in_ui = strchr(name, '/') == NULL;
        const char *path = TextFormat("%sassets/%s%s.png", GetApplicationDirectory(), in_ui ? "ui/" : "", name);
        if (!FileExists(path)) { TraceLog(LOG_WARNING, "missing UI texture %s", path); continue; }
        art->tex[i] = LoadTexture(path);
        SetTextureFilter(art->tex[i], TEXTURE_FILTER_POINT);
    }
    art->font = load_font("font_body");
    art->title_font = load_font("font_title");
    label_font = art->font;
}

void ui_art_unload(UiArt *art)
{
    label_font = GetFontDefault();
    for (int i = 0; i < UI_TEX_COUNT; ++i) if (art->tex[i].id) UnloadTexture(art->tex[i]);
    UnloadFont(art->font);         /* raylib leaves its own default font alone */
    UnloadFont(art->title_font);
    memset(art, 0, sizeof *art);
}

static int g_scale_override = 0;

int ui_set_scale_override(int scale)
{
    int was = g_scale_override;
    g_scale_override = scale;
    return was;
}

int ui_scale(void)
{
    int fit = GetScreenHeight() / 360;         /* the 640x360 menu canvas must fit */
    if (GetScreenWidth() / 640 < fit) fit = GetScreenWidth() / 640;
    if (fit < 1) fit = 1;
    return g_scale_override > 0 && g_scale_override < fit ? g_scale_override : fit;
}

int ui_anim_frame(int frame_count)
{
    return (int)(GetTime() * 1000.0 / 140.0) % frame_count;
}

void ui_blit_frame(const UiArt *art, UiTex t, int frames, int frame, int x, int y, int crop_w)
{
    const Texture2D *tex = &art->tex[t];
    int s = ui_scale();
    if (!tex->id) return;
    int fw = tex->width / frames;
    int w = crop_w < 0 ? fw : (crop_w < fw ? crop_w : fw);
    if (w <= 0) return;
    Rectangle src = { (float)(fw * frame), 0, (float)w, (float)tex->height };
    Rectangle dst = { (float)x, (float)y, (float)(w * s), (float)(tex->height * s) };
    DrawTexturePro(*tex, src, dst, (Vector2){ 0, 0 }, 0.0f, WHITE);
}

void ui_blit(const UiArt *art, UiTex t, int x, int y)
{
    if (!art->tex[t].id) {
        int s = ui_scale();
        DrawRectangle(x, y, 24 * s, 24 * s, PLACEHOLDER);
        return;
    }
    ui_blit_frame(art, t, 1, 0, x, y, -1);
}

void ui_blit_rotated(const UiArt *art, UiTex t, int cx, int cy, int scale, float degrees)
{
    Texture2D tex = art->tex[t];
    if (!tex.id) return;
    float w = (float)tex.width * scale, h = (float)tex.height * scale;
    Rectangle src = { 0, 0, (float)tex.width, (float)tex.height };
    Rectangle dst = { (float)cx, (float)cy, w, h };
    DrawTexturePro(tex, src, dst, (Vector2){ w / 2.0f, h / 2.0f }, degrees, WHITE);
}

void ui_stretch(const UiArt *art, UiTex t, Rectangle dest, Color tint)
{
    const Texture2D *tex = &art->tex[t];
    if (!tex->id) { DrawRectangleRec(dest, PLACEHOLDER); return; }
    DrawTexturePro(*tex, (Rectangle){ 0, 0, (float)tex->width, (float)tex->height }, dest, (Vector2){ 0, 0 }, 0.0f, tint);
}

void ui_npatch(const UiArt *art, UiTex t, int border, Rectangle dest) { ui_npatch_tinted(art, t, border, dest, WHITE); }

void ui_npatch_tinted(const UiArt *art, UiTex t, int border, Rectangle dest, Color tint)
{
    const Texture2D *tex = &art->tex[t];
    if (!tex->id) { DrawRectangleRec(dest, ColorAlpha((Color){ 18, 15, 20, 255 }, 0.92f * (float)tint.a / 255.0f)); return; }
    float s = (float)ui_scale();
    NPatchInfo info = { (Rectangle){ 0, 0, (float)tex->width, (float)tex->height }, border, border, border, border, NPATCH_NINE_PATCH };
    /* DrawTextureNPatch keeps borders at 1x, so draw at half size under a scale */
    rlPushMatrix();
    rlScalef(s, s, 1.0f);
    DrawTextureNPatch(*tex, info, (Rectangle){ dest.x / s, dest.y / s, dest.width / s, dest.height / s },
                      (Vector2){ 0, 0 }, 0.0f, tint);
    rlPopMatrix();
}

/* ------------------------------------------------------------------ text */

/* Names and headings are blackletter, twice as tall as the text one reads. */
static Font text_font(const UiArt *art, int size) { return size >= 2 ? art->title_font : art->font; }

static float text_px(const UiArt *art, int size) { return (float)(art->font.baseSize * size * ui_scale()); }

void ui_text(const UiArt *art, const char *text, int x, int y, int size, Color c)
{
    DrawTextEx(text_font(art, size), text, (Vector2){ (float)x, (float)y }, text_px(art, size), 0.0f, c);
}

int ui_text_width(const UiArt *art, const char *text, int size)
{
    return (int)MeasureTextEx(text_font(art, size), text, text_px(art, size), 0.0f).x;
}

int ui_text_height(const UiArt *art, int size) { return (int)text_px(art, size); }

void ui_text_shadowed(const UiArt *art, const char *text, int x, int y, int size, Color c)
{
    int s = ui_scale();
    ui_text(art, text, x + s, y + s, size, (Color){ 0, 0, 0, (unsigned char)(c.a * 4 / 5) });
    ui_text(art, text, x, y, size, c);
}

/* A pixel font is only clean at whole multiples: the nearest one to `px`. */
static int label_multiple(int px) { return PG_MAX(1, (px + 4) / 9); }

void ui_label(const char *text, int x, int y, int px, Color c)
{
    const int k = label_multiple(px);
    /* capitals stand in rows 1 to 7 of the cell; keep their middle at 0.35 px */
    const int top = y + px * 35 / 100 - k * 9 / 2;
    DrawTextEx(label_font, text, (Vector2){ (float)x, (float)top }, (float)(label_font.baseSize * k), 0.0f, c);
}

int ui_label_width(const char *text, int px)
{
    return (int)MeasureTextEx(label_font, text, (float)(label_font.baseSize * label_multiple(px)), 0.0f).x;
}

int ui_line_height(const UiArt *art) { return ui_text_height(art, 1) + 3 * ui_scale(); }

/* The next line of `text` that fits in `width`; moves *text past it. */
static bool next_line(const UiArt *art, const char **text, int width, char *line, size_t line_size)
{
    const char *p = *text;
    while (*p == ' ') ++p;
    if (!*p) return false;
    size_t used = 0;
    while (*p) {
        const char *end = p;
        while (*end && *end != ' ') ++end;
        size_t before = used, len = (size_t)(end - p);
        if (used + len + 2 > line_size) break;
        if (used) line[used++] = ' ';
        memcpy(line + used, p, len);
        used += len;
        line[used] = 0;
        if (before && ui_text_width(art, line, 1) > width) { line[before] = 0; break; }
        p = end;
        while (*p == ' ') ++p;
    }
    if (*text == p) p += strlen(p);   /* one word longer than the buffer: give up on the rest */
    *text = p;
    return true;
}

int ui_text_block_height(const UiArt *art, const char *text, int width)
{
    char line[256];
    int h = 0;
    while (next_line(art, &text, width, line, sizeof line)) h += ui_line_height(art);
    return h;
}

int ui_text_block(const UiArt *art, const char *text, int x, int y, int width, UiAlign align, Color c)
{
    char line[256];
    while (next_line(art, &text, width, line, sizeof line)) {
        int w = align == UI_ALIGN_LEFT ? 0 : ui_text_width(art, line, 1);
        ui_text_shadowed(art, line, align == UI_ALIGN_CENTRE ? x - w / 2 : x - w, y, 1, c);
        y += ui_line_height(art);
    }
    return y;
}
