#include "spell_offer.h"
#include "popup.h"
#include "spell_preview.h"
#include "../sim/spell_pages.h"

#include <string.h>

#define ROW_WIDTH   (UI_CHOICES_WIDTH - 6)   /* clear of the boss's bar */
#define NAME_HEIGHT 16
#define TEXT_LEFT   36           /* beside the icon */
#define ROW_GAP     3
#define PERK_HEIGHT 26
#define PERK_CHOICES 3
#define CHOICE_SECONDS 12.0f

static const Color INK      = { 222, 214, 196, 255 };
static const Color PERK_INK = { 120, 255, 140, 255 };
static const Color BACKDROP = { 14, 11, 16, 205 };

/* Small print, broken at spaces to fit the width. Returns the y below it;
 * with draw false it only measures. */
static int small_print(const UiArt *art, const char *text, int x, int y, int width, Color c, bool draw)
{
    const int pitch = 10 * ui_scale();
    char line[96];
    while (*text) {
        size_t fits = 0;
        for (size_t n = 1; n < sizeof line; ++n) {
            if (text[n] != ' ' && text[n] != 0) continue;
            memcpy(line, text, n);
            line[n] = 0;
            if (fits > 0 && ui_text_width(art, line, 1) > width) break;
            fits = n;
            if (text[n] == 0) break;
        }
        if (fits == 0) break;   /* one word longer than any line */
        memcpy(line, text, fits);
        line[fits] = 0;
        if (draw) ui_text(art, line, x, y, 1, c);
        y += pitch;
        text += fits;
        while (*text == ' ') ++text;
    }
    return y;
}

void ui_page_progress(const UiArt *art, const PlayerState *ps, int x, int y, float a)
{
    const u32 cost = spell_page_cost(ps);
    if (cost == 0 || a <= 0.0f) return;
    const int s = ui_scale(), width = 60 * s, below = y + ui_text_height(art, 1) + s;
    ui_text_shadowed(art, TextFormat("spell page %u/%u", (unsigned)ps->page_scraps, (unsigned)cost), x, y, 1, ColorAlpha(INK, a));
    DrawRectangle(x, below, width, 2 * s, ColorAlpha(BACKDROP, a));
    DrawRectangle(x, below, width * (int)ps->page_scraps / (int)cost, 2 * s, ColorAlpha(UI_GOLD, a));
}

/* A choice opens as a window, and after a while folds into one line: it waits as long as the player likes, out of the way. */
static Reveal perk_window, spell_window;

static u64 options_value(u32 waiting, u32 a, u32 b, u32 c) { return waiting ? (u64)waiting << 48 | (u64)a << 32 | (u64)b << 16 | c : 0; }

static void heading(const UiArt *art, const char *text, int x, int y, float a)
{
    ui_text_shadowed(art, text, x, y, 1, ColorAlpha(UI_GOLD, a));
}

static int folded_line(const UiArt *art, const char *text, int bottom)
{
    const int s = ui_scale(), x = 10 * s, h = ui_text_height(art, 1) + 6 * s, y = bottom - h;
    DrawRectangle(x, y, ui_text_width(art, text, 1) + 13 * s, h, BACKDROP);
    DrawRectangle(x, y, 2 * s, h, UI_GOLD);
    ui_text(art, text, x + 7 * s, y + 3 * s, 1, UI_GOLD);
    return y - 3 * s;
}

static int spell_choice(const UiArt *art, const PlayerState *ps, int bottom)
{
    const float a = popup_reveal(&spell_window, options_value(ps->pages_waiting, ps->spell_options[0], ps->spell_options[1], ps->spell_options[2]),
                                 CHOICE_SECONDS, REVEAL_AT_START);
    if (!spell_offer_open(ps)) return bottom;
    if (a <= 0.0f) return folded_line(art, "A spell page waits", bottom);
    const int s = ui_scale(), x = 10 * s;
    int rows = 0;
    while (rows < SPELL_OFFER && ps->spell_options[rows] != SPELL_NONE) ++rows;
    const int width = (ROW_WIDTH - TEXT_LEFT) * s;
    int height[SPELL_OFFER], y = bottom;
    for (int i = 0; i < rows; ++i) {   /* as tall as its text */
        height[i] = PG_MAX(small_print(art, spell_def((SpellId)ps->spell_options[i])->text, 0, NAME_HEIGHT * s, width, INK, false) + 2 * s, 40 * s);
        y -= height[i] + ROW_GAP * s;
    }
    const int top = y - ui_text_height(art, 1) - 3 * s;
    heading(art, ps->pages_waiting > 1 ? TextFormat("Learn one spell (%u pages)", (unsigned)ps->pages_waiting) : "Learn one spell", x, top, a);
    for (int i = 0; i < rows; y += height[i] + ROW_GAP * s, ++i) {
        const SpellId id = (SpellId)ps->spell_options[i];
        const SpellDef *def = spell_def(id);
        const Color element = ColorAlpha(spell_preview_element_color(def->damage_type), a);
        const int tx = x + TEXT_LEFT * s;
        DrawRectangle(x, y, ROW_WIDTH * s, height[i], ColorAlpha(BACKDROP, 0.8f * a));
        DrawRectangle(x, y, 2 * s, height[i], element);
        ui_stretch(art, ui_spell_icon(id), (Rectangle){ (float)(x + 7 * s), (float)(y + 8 * s), 24.0f * (float)s, 24.0f * (float)s }, ColorAlpha(WHITE, a));
        ui_text(art, TextFormat("[%d]  %s", i + 7, def->name), tx, y + 3 * s, 1, element);
        small_print(art, def->text, tx, y + NAME_HEIGHT * s, width, ColorAlpha(INK, a), true);
    }
    return top - 6 * s;
}

static int perk_choice(const UiArt *art, const PlayerState *ps, int bottom)
{
    const float a = popup_reveal(&perk_window, options_value(ps->perk_pending, ps->perk_options[0], ps->perk_options[1], ps->perk_options[2]),
                                 CHOICE_SECONDS, REVEAL_AT_START);
    if (!ps->perk_pending) return bottom;
    if (a <= 0.0f) return folded_line(art, "A perk waits", bottom);
    const int s = ui_scale(), x = 10 * s;
    int y = bottom - PERK_CHOICES * (PERK_HEIGHT + ROW_GAP) * s;
    const int top = y - ui_text_height(art, 1) - 3 * s;
    heading(art, "Choose a perk", x, top, a);
    for (int i = 0; i < PERK_CHOICES; ++i, y += (PERK_HEIGHT + ROW_GAP) * s) {
        const PerkId id = (PerkId)ps->perk_options[i];
        if (id == PERK_NONE) continue;
        DrawRectangle(x, y, ROW_WIDTH * s, PERK_HEIGHT * s, ColorAlpha(BACKDROP, 0.8f * a));
        DrawRectangle(x, y, 2 * s, PERK_HEIGHT * s, ColorAlpha(PERK_INK, a));
        ui_text(art, TextFormat("[%d]  %s", i + 4, perk_name(id)), x + 8 * s, y + 3 * s, 1, ColorAlpha(PERK_INK, a));
        small_print(art, perk_text(id), x + 8 * s, y + 14 * s, (ROW_WIDTH - 10) * s, ColorAlpha(INK, a), true);
    }
    return top - 6 * s;
}

int ui_choices(const UiArt *art, const SimState *sim)
{
    const int bottom = GetScreenHeight() - 12 * ui_scale();
    return perk_choice(art, &sim->player, spell_choice(art, &sim->player, bottom));
}

UiCommand ui_choice_key(const SimState *sim)
{
    static const KeyboardKey KEYS[PERK_CHOICES + SPELL_OFFER] = { KEY_FOUR, KEY_FIVE, KEY_SIX, KEY_SEVEN, KEY_EIGHT, KEY_NINE };
    const PlayerState *ps = &sim->player;
    for (int i = 0; i < PERK_CHOICES + SPELL_OFFER; ++i) {
        const bool perk = i < PERK_CHOICES;
        const int pick = perk ? i : i - PERK_CHOICES;
        if (!IsKeyPressed(KEYS[i]) || !(perk ? ps->perk_pending && ps->perk_options[pick] != PERK_NONE
                                             : spell_offer_open(ps) && ps->spell_options[pick] != SPELL_NONE)) continue;
        if (popup_reveal_again(perk ? &perk_window : &spell_window, CHOICE_SECONDS)) break;   /* it was folded: look first */
        return (UiCommand){ (u8)(perk ? CMD_CHOOSE_PERK : CMD_CHOOSE_SPELL), (u8)pick };
    }
    return (UiCommand){ CMD_NONE, 0 };
}
