#include "ui.h"
#include "../sim/armor.h"
#include "../sim/character.h"
#include "../sim/crafting.h"
#include "../sim/tuning.h"

#include <raylib.h>
#include <raymath.h>
#include <stdio.h>
#include <string.h>

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 132, 122, 106, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };
static const Color HEADER    = { 236, 220, 182, 255 };
static const Color SHADE     = { 0, 0, 0, 170 };

#define FONT 16
#define ROW_H 22
#define TOOLTIP_MAX_LINES UI_TOOLTIP_MAX_LINES
#define TOOLTIP_LINE_LEN  UI_TOOLTIP_LINE_LEN

/* ------------------------------------------------------------- formatting */

static float pct(fx v) { return fx_to_float(v) * 100.0f; }

const char *ui_format_stat(StatId stat, fx value)
{
    if (stat == STAT_CRIT_CHANCE) return TextFormat("%.1f%%", pct(value));
    if (stat_def(stat)->percent)  return TextFormat("%.0f%%", pct(value));
    return TextFormat("%.0f", fx_to_float(value));
}

const char *ui_format_affix(const ItemAffix *a)
{
    const AffixDef *d = affix_def((AffixId)a->affix);
    int shown = d->percent ? (int)(pct(a->value) + 0.5f) : fx_to_int(a->value);
    return TextFormat(d->text, shown);
}

Color ui_rarity_color(Rarity r)
{
    switch (r) {
    case RARITY_GREEN:  return (Color){ 90, 200, 100, 255 };
    case RARITY_BLUE:   return (Color){ 90, 140, 235, 255 };
    case RARITY_VIOLET: return (Color){ 180, 100, 235, 255 };
    case RARITY_COUNT:  break;
    }
    return TEXT;
}

Color ui_relic_color(void) { return (Color){ 236, 172, 64, 255 }; }

static void slot_tile(const UiArt *art, UiTex frame, UiTex icon, bool has_icon, int x, int y, bool hover);

static const char *op_text(const Modifier *m, StatId stat)
{
    float v = fx_to_float(m->value);
    switch ((ModOp)m->op) {
    case MOD_FLAT:
        return stat_def(stat)->percent ? TextFormat("%+.1f%%", v * 100.0f) : TextFormat("%+.0f", v);
    case MOD_INCREASED: return TextFormat("%+.0f%% increased", v * 100.0f);
    case MOD_MORE:      return TextFormat("%+.0f%% more", v * 100.0f);
    }
    return "";
}

const char *ui_format_mod(u32 stat, u32 op, u32 tags, fx value)
{
    Modifier m = { .stat = (u8)stat, .op = (u8)op, .value = value };
    const char *what = tags & TAG_PROJECTILE ? "projectile " : tags & TAG_MELEE ? "melee " : tags & TAG_AREA ? "area " : tags & TAG_MINION ? "minion "
                     : tags & TAG_NECROTIC ? "necrotic " : tags & TAG_LIGHTNING ? "lightning " : "";
    return TextFormat("%s %s%s", op_text(&m, (StatId)stat), what, stat_def((StatId)stat)->name);
}

static void text_shadowed(const char *s, int x, int y, int size, Color c)
{
    ui_label(s, x + 1, y + 1, size, (Color){ 0, 0, 0, 200 });
    ui_label(s, x, y, size, c);
}

static void text_centered(const char *s, int cx, int y, int size, Color c)
{
    text_shadowed(s, cx - ui_label_width(s, size) / 2, y, size, c);
}

/* ------------------------------------------------------------ art lookups */

static UiTex item_icon(ItemSlot slot)
{
    static const UiTex ICONS[ITEM_SLOT_COUNT] = { UI_ITEM_STAFF, UI_ITEM_HOOD, UI_ITEM_ROBE, UI_ITEM_BOOTS, UI_ITEM_RING, UI_ITEM_AMULET };
    return ICONS[slot];
}

/* Crafted armor wears its set's colour over the common icon. */
static const Color ARMOR_TINTS[ARMOR_SET_COUNT] = {
    [ARMOR_NONE]       = { 255, 255, 255, 255 },
    [ARMOR_WOLFPELT]   = { 214, 176, 120, 255 }, [ARMOR_BONEWARDEN] = { 255, 246, 206, 255 },
    [ARMOR_WISPWEAVE]  = { 120, 255, 214, 255 }, [ARMOR_TROLLHIDE]  = { 150, 200, 110, 255 },
    [ARMOR_ROTWEAVE]   = { 220, 226, 80, 255 },  [ARMOR_HEXSILVER]  = { 226, 220, 255, 255 },
    [ARMOR_HOLLOW]     = { 255, 214, 110, 255 }, [ARMOR_WYRMSCALE]  = { 90, 220, 230, 255 },
    [ARMOR_ROTMOTHER]  = { 255, 120, 110, 255 }, [ARMOR_STORMCRONE] = { 130, 160, 255, 255 },
    [ARMOR_ELDERBARK]  = { 190, 130, 80, 255 },
};

static void strip_icon(const UiArt *art, UiTex strip, u32 count, u32 id, int x, int y)
{
    if (id > 0 && id <= count) ui_blit_frame(art, strip, (int)count, (int)id - 1, x, y, -1);
}

void ui_accessory_icon(const UiArt *art, AccessoryId id, int x, int y) { strip_icon(art, UI_ACCESSORIES, ACCESSORY_COUNT - 1, id, x, y); }
void ui_material_icon(const UiArt *art, MaterialId id, int x, int y)   { strip_icon(art, UI_MATERIALS, MATERIAL_COUNT - 1, id, x, y); }

static UiTex rarity_slot(const Item *it)
{
    if (!it->present) return UI_SLOT_EMPTY;
    static const UiTex SLOTS[RARITY_COUNT] = { UI_SLOT_GREEN, UI_SLOT_BLUE, UI_SLOT_VIOLET };
    return SLOTS[it->rarity];
}

static UiTex rune_icon(RuneId id)
{
    static const UiTex ICONS[RUNE_COUNT] = {
        [RUNE_EMBER] = UI_RUNE_EMBER, [RUNE_BONE] = UI_RUNE_BONE, [RUNE_HOLLOW] = UI_RUNE_HOLLOW,
        [RUNE_WOLF] = UI_RUNE_WOLF, [RUNE_RAVEN] = UI_RUNE_RAVEN, [RUNE_WITCH] = UI_RUNE_WITCH,
        [RUNE_HEARTH] = UI_RUNE_HEARTH, [RUNE_MOON] = UI_RUNE_MOON,
    };
    return ICONS[id];
}

static UiTex spell_icon(SpellId id)
{
    switch (id) {
    case SPELL_HEX_SLAM:         return UI_ICON_HEX_SLAM;
    case SPELL_LIGHTNING_STRIKE: return UI_ICON_LIGHTNING_STRIKE;
    case SPELL_RAISE_SKELETON:   return UI_ICON_RAISE_SKELETON;
    case SPELL_CORPSE_EXPLOSION: return UI_ICON_CORPSE_EXPLOSION;
    case SPELL_UMBRAL_RIFT:      return UI_ICON_UMBRAL_RIFT;
    case SPELL_RIME_NOVA:        return UI_ICON_RIME_NOVA;
    case SPELL_HOLLOW_MAW:       return UI_ICON_HOLLOW_MAW;
    case SPELL_SOUL_SIPHON:      return UI_ICON_SOUL_SIPHON;
    case SPELL_EMBER_MANTLE:     return UI_ICON_EMBER_MANTLE;
    case SPELL_STORM_TOTEM:      return UI_ICON_STORM_TOTEM;
    default:                     return UI_ICON_GRAVE_BOLT;
    }
}

UiTex ui_spell_icon_for_sim(const SimState *sim, SpellId id)
{
    int idx = generated_index_for_id(id);
    if (idx >= 0 && sim && sim->player.crafted_spells[idx].present) {
        return UI_ICON_FORGED;
    }
    return spell_icon(id);
}

/* ---------------------------------------------------------------- tooltip */

static void tip_add(Tooltip *t, Color c, const char *text)
{
    if (t->count >= TOOLTIP_MAX_LINES) return;
    snprintf(t->lines[t->count], TOOLTIP_LINE_LEN, "%s", text);
    t->colors[t->count++] = c;
}

static void tip_draw(const UiArt *art, const Tooltip *t)
{
    if (t->count == 0) return;
    int s = ui_scale(), pad = 8 * s;
    int w = 0;
    for (int i = 0; i < t->count; ++i) { int lw = ui_label_width(t->lines[i], FONT); if (lw > w) w = lw; }
    int box_w = w + 2 * pad, box_h = t->count * 20 + 2 * pad;
    box_w += (s - box_w % s) % s;   /* whole art pixels keep the nine-patch crisp */
    box_h += (s - box_h % s) % s;
    Vector2 m = GetMousePosition();
    int x = (int)m.x + 18 * s / 2, y = (int)m.y + 10;
    if (x + box_w > GetScreenWidth())  x = (int)m.x - box_w - 8;
    if (y + box_h > GetScreenHeight()) y = GetScreenHeight() - box_h;
    x -= x % s;
    y -= y % s;
    ui_npatch(art, UI_TOOLTIP, 6, (Rectangle){ (float)x, (float)y, (float)box_w, (float)box_h });
    for (int i = 0; i < t->count; ++i) ui_label(t->lines[i], x + pad, y + pad + i * 20, FONT, t->colors[i]);
}

static void tip_item(Tooltip *t, const Item *it)
{
    if (it->relic) {
        const RelicDef *r = relic_def((RelicId)it->relic);
        tip_add(t, ui_relic_color(), r->name);
        tip_add(t, ui_rarity_color((Rarity)it->rarity),
                TextFormat("Relic %s  -  item level %u", item_slot_name((ItemSlot)it->slot), it->item_level));
        tip_add(t, ColorBrightness(ui_relic_color(), 0.35f), r->rule);
    } else if (it->accessory) {
        const AccessoryDef *d = accessory_def((AccessoryId)it->accessory);
        tip_add(t, ui_rarity_color((Rarity)it->rarity), d->name);
        tip_add(t, TEXT_DIM, TextFormat("Accessory  -  item level %u", it->item_level));
        tip_add(t, TEXT_GOOD, d->rule);
        for (u32 i = 0; i < ACCESSORY_MODS_MAX; ++i)
            if (d->mods[i].percent) tip_add(t, TEXT, ui_format_mod(d->mods[i].stat, d->mods[i].op, d->mods[i].tags, FX_RATIO(d->mods[i].percent, 100)));
    } else if (it->armor) {
        const ArmorSetDef *d = armor_set_def((ArmorSet)it->armor);
        i32 health;
        fx value;
        armor_piece_stats(it, &health, &value);
        tip_add(t, ui_rarity_color((Rarity)it->rarity), TextFormat("%s %s", d->name, item_slot_name((ItemSlot)it->slot)));
        tip_add(t, TEXT_DIM, TextFormat("%s  -  item level %u", rarity_name((Rarity)it->rarity), it->item_level));
        tip_add(t, TEXT, TextFormat("+%d max health", health));
        tip_add(t, TEXT, ui_format_mod(d->piece.stat, d->piece.op, d->piece.tags, value));
    } else {
        tip_add(t, ui_rarity_color((Rarity)it->rarity),
                TextFormat("%s %s", rarity_name((Rarity)it->rarity), item_slot_name((ItemSlot)it->slot)));
        tip_add(t, TEXT_DIM, TextFormat("Item level %u", it->item_level));
    }
    for (u32 i = 0; i < it->affix_count; ++i) tip_add(t, TEXT, ui_format_affix(&it->affixes[i]));
    if (it->relic) tip_add(t, TEXT_DIM, relic_def((RelicId)it->relic)->lore);
    if (it->accessory) tip_add(t, TEXT_DIM, accessory_def((AccessoryId)it->accessory)->lore);
}

/* What the whole set gives, and how much of it is on. */
static void tip_armor_set(Tooltip *t, const Item *it, const Item equipped[ITEM_SLOT_COUNT])
{
    if (!it->armor) return;
    u32 worn = armor_pieces_worn(equipped, (ArmorSet)it->armor);
    tip_add(t, worn == ARMOR_PIECES ? TEXT_GOOD : TEXT_DIM, TextFormat("Set %u/%u: %s", worn, ARMOR_PIECES, armor_set_def((ArmorSet)it->armor)->bonus));
}

/* A relic's mark on its slot tile: a small gold diamond in the top corner. */
static void relic_mark(const Item *it, int x, int y)
{
    if (!it->present || !it->relic) return;
    int s = ui_scale();
    Vector2 c = { (float)(x + 23 * s), (float)(y + 5 * s) };
    float r = 3.5f * (float)s;
    DrawPoly(c, 4, r + (float)s, 0.0f, (Color){ 30, 18, 10, 230 });
    DrawPoly(c, 4, r, 0.0f, ui_relic_color());
}

static void item_tile(const UiArt *art, const Item *it, int x, int y, bool hover)
{
    int s = ui_scale();
    slot_tile(art, rarity_slot(it), UI_SLOT_EMPTY, false, x, y, false);
    if (!it->present) return;
    if (it->accessory) ui_accessory_icon(art, (AccessoryId)it->accessory, x + 2 * s, y + 2 * s);
    else ui_stretch(art, item_icon((ItemSlot)it->slot), (Rectangle){ (float)(x + 2 * s), (float)(y + 2 * s), 24.0f * (float)s, 24.0f * (float)s },
                    ARMOR_TINTS[it->armor < ARMOR_SET_COUNT ? it->armor : 0]);
    relic_mark(it, x, y);
    if (hover) DrawRectangleLinesEx((Rectangle){ (float)x, (float)y, 28.0f * (float)s, 28.0f * (float)s }, (float)s, TEXT_GOOD);
}

static void tip_rune(Tooltip *t, RuneId id)
{
    const RuneDef *d = rune_def(id);
    tip_add(t, HEADER, d->name);
    tip_add(t, TEXT_DIM, d->lore);
    for (u32 m = 0; m < d->mod_count; ++m) {
        Modifier tmp = { .stat = d->mods[m].stat, .op = d->mods[m].op, .value = d->mods[m].value };
        tip_add(t, tmp.value >= 0 ? TEXT_GOOD : TEXT_BAD,
                TextFormat("%s %s", stat_def((StatId)tmp.stat)->name, op_text(&tmp, (StatId)tmp.stat)));
    }
}

static void tip_stat(Tooltip *t, const ModifierList *mods, StatId stat)
{
    StatBreakdown b;
    stat_compute(mods, stat, 0, &b);
    tip_add(t, HEADER, stat_def(stat)->name);
    tip_add(t, TEXT_DIM, TextFormat("(base %s + flat) x (1 %+.0f%% increased) x %.2f more",
                                    ui_format_stat(stat, b.base), pct(b.increased), fx_to_float(b.more)));
    int listed = 0;
    for (u32 i = 0; i < mods->count; ++i) {
        const Modifier *m = &mods->mods[i];
        if (m->stat != stat) continue;
        const char *cond = m->required_tags & TAG_PROJECTILE ? " (projectile)"
                         : m->required_tags & TAG_MELEE      ? " (melee)"
                         : m->required_tags & TAG_AREA       ? " (area)"
                         : m->required_tags & TAG_MINION     ? " (minion)" : "";
        tip_add(t, m->value >= 0 ? TEXT_GOOD : TEXT_BAD,
                TextFormat("%-14s %s%s", modifier_source_name(m), op_text(m, stat), cond));
        listed++;
    }
    if (!listed) tip_add(t, TEXT_DIM, "no modifiers");
    tip_add(t, TEXT, TextFormat("= %s", ui_format_stat(stat, b.final)));
}

/* -------------------------------------------------------------------- HUD */

int ui_health_bar(const UiArt *art, const SimState *sim, int x, int y)
{
    int s = ui_scale();
    const Entity *p = sim_player(sim);
    int frame = ui_anim_frame(4);
    float frac = p->max_health > 0 ? (float)p->health / (float)p->max_health : 0.0f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    int fill_w = (int)(118.0f * frac + 0.5f);

    ui_blit(art, UI_HEALTH_BACK, x + 40 * s, y + 17 * s);
    ui_blit_frame(art, UI_HEALTH_FILL, 4, frame, x + 40 * s, y + 17 * s, fill_w);
    if (fill_w > 0 && fill_w < 118) ui_blit(art, UI_HEALTH_EDGE, x + (40 + fill_w - 3) * s, y + 17 * s);
    ui_blit_frame(art, UI_HEALTH_ORB, 4, frame, x + 7 * s, y + 8 * s, -1);
    ui_blit(art, UI_HEALTH_FRAME, x, y);

    /* the age lives in the orb */
    const char *age = TextFormat("%u", age_from_ticks(sim->tick).years);
    int size = 10 * s;
    text_centered(age, x + 20 * s, y + 21 * s - size / 2, size, (Color){ 230, 255, 230, 255 });

    text_centered(TextFormat("%d / %d", p->health, p->max_health), x + 99 * s, y + 18 * s, 7 * s, TEXT);
    return y + 42 * s;
}

void ui_action_bar(const UiArt *art, const SimState *sim)
{
    int s = ui_scale();
    const PlayerState *ps = &sim->player;
    enum { SLOTS = 1 + PLAYER_SPELL_SLOTS };

    ModifierList mods;
    character_modifiers(sim, &mods);
    UiTex icons[SLOTS] = { UI_ICON_DASH };
    u32 left[SLOTS]    = { ps->dash_cooldown_left };
    u32 total[SLOTS]   = { TUNE_DASH_COOLDOWN_TICKS };
    for (int i = 0; i < PLAYER_SPELL_SLOTS; ++i) {
        SpellId id = (SpellId)ps->slot_spell[i];
        icons[i + 1] = id == SPELL_NONE ? UI_SLOT_EMPTY : ui_spell_icon_for_sim(sim, id);
        left[i + 1]  = ps->spell_cooldown_left[i];
        total[i + 1] = id == SPELL_NONE ? 1 : character_slot_stats(sim, &mods, (u32)i).cooldown_ticks;
        total[i + 1] = PG_MAX(total[i + 1], left[i + 1]);
    }

    int width = (44 + 34 * SLOTS + 44) * s;
    int x = (GetScreenWidth() - width) / 2;
    int y = GetScreenHeight() - 72 * s;
    int frame = ui_anim_frame(4);

    ui_blit_frame(art, UI_ACTIONBAR_LEFT, 4, frame, x, y, -1);
    for (int i = 0; i < SLOTS; ++i) {
        int sx = x + (44 + 34 * i) * s, sy = y + 24 * s;
        ui_blit(art, UI_ACTIONBAR_SLOT, sx, sy);
        const bool next = i > 0 && ps->weave_count > 0 && ps->weave_queue[0] == i;   /* pressed during a cast: it follows */
        if (icons[i] != UI_SLOT_EMPTY) ui_blit(art, icons[i], sx + 5 * s, sy + 6 * s);
        else DrawRectangle(sx + 16 * s, sy + 17 * s, 2 * s, 2 * s, TEXT_DIM);
        if (left[i] > 0 && total[i] > 0) {
            /* dark cover over the part of the icon still recharging */
            int h = (int)(24.0f * (float)PG_MIN(left[i], total[i]) / (float)total[i] + 0.5f);
            DrawRectangle(sx + 5 * s, sy + 6 * s, 24 * s, h * s, SHADE);
        } else {
            ui_blit_frame(art, UI_ACTIONBAR_READY, 4, frame, sx, sy, -1);
        }
        if (next) DrawRectangleLinesEx((Rectangle){ (float)(sx + 4 * s), (float)(sy + 5 * s), 26.0f * (float)s, 26.0f * (float)s }, (float)s, UI_GOLD);
    }
    ui_blit_frame(art, UI_ACTIONBAR_RIGHT, 4, frame, x + (44 + 34 * SLOTS) * s, y, -1);
}

void ui_crosshair(const UiArt *art)
{
    int s = ui_scale();
    ui_blit(art, UI_CROSSHAIR, GetScreenWidth() / 2 - 7 * s, GetScreenHeight() / 2 - 7 * s);
}

void ui_cursor(const UiArt *art)
{
    Vector2 m = GetMousePosition();
    ui_blit(art, UI_CURSOR, (int)m.x, (int)m.y);
}

/* ------------------------------------------------------------------ panel */

static void heading(const UiArt *art, int x, int y, const char *text)
{
    text_shadowed(text, x, y, 20, HEADER);
    ui_blit(art, UI_DIVIDER, x - 4, y + 24);
}

static bool hovered(int x, int y, int w, int h)
{
    return CheckCollisionPointRec(GetMousePosition(), (Rectangle){ (float)x, (float)y, (float)w, (float)h });
}

/* A 28x28 art slot with a 24x24 icon at 2,2. */
static void slot_tile(const UiArt *art, UiTex frame, UiTex icon, bool has_icon, int x, int y, bool hover)
{
    int s = ui_scale();
    ui_blit(art, frame, x, y);
    if (has_icon) ui_blit(art, icon, x + 2 * s, y + 2 * s);
    if (hover) DrawRectangleLinesEx((Rectangle){ (float)x, (float)y, 28.0f * s, 28.0f * s }, (float)s, TEXT_GOOD);
}

static UiCommand character_panel(const UiArt *art, const SimState *sim, int screen_w, int screen_h, Tooltip *tooltip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    Tooltip tip = { 0 };
    const PlayerState *ps = &sim->player;
    bool left  = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    bool right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    int s = ui_scale();
    int tile = 28 * s, gap = 4 * s, step = tile + gap;

    ModifierList mods;
    character_modifiers(sim, &mods);

    /* keep the crest below the run timer: speedrunners never lose the clock */
    int pw = 1200, ph = 620;
    int px = (screen_w - pw) / 2, py = (screen_h - ph) / 2 + 30;
    if (py < 84) py = 84;
    px -= px % s;
    py -= py % s;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px, (float)py, (float)pw, (float)ph });
    ui_blit(art, UI_PANEL_CREST, px + pw / 2 - 32 * s, py - 24 * s);

    int top = py + 20 * s;

    /* --- column 1: age, stats, spells --- */
    int x = px + 22 * s, y = top, w = 340;
    Age age = age_from_ticks(sim->tick);
    heading(art, x, y, TextFormat("Age %u years, %u months", age.years, age.months));
    y += 40;
    for (int st = 0; st < STAT_COUNT; ++st) {
        bool hov = hovered(x, y, w, ROW_H);
        if (hov) {
            ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)x - 4, (float)y, (float)w + 8, (float)ROW_H }, WHITE);
            tip_stat(&tip, &mods, (StatId)st);
        }
        ui_label(stat_def((StatId)st)->name, x + 4, y + 3, FONT, TEXT);
        const char *v = st == STAT_DAMAGE
            ? TextFormat("%+.0f%%", pct(stat_compute_with_base(&mods, STAT_DAMAGE, 0, FX_ONE, NULL) - FX_ONE))
            : ui_format_stat((StatId)st, character_stat(&mods, (StatId)st));
        ui_label(v, x + w - 4 - ui_label_width(v, FONT), y + 3, FONT, TEXT);
        y += ROW_H;
    }

    /* the loot filter: what the mage stoops for (relics always) */
    y += 14;
    heading(art, x, y, "Loot filter");
    y += 40;
    u8 filter = ps->loot_filter;
    Rarity min_r = loot_filter_min_rarity(filter);
    ui_label("pick up", x + 4, y + 7, FONT, TEXT_DIM);
    for (int r = 0; r < RARITY_COUNT; ++r) {
        int bw = 74, bx = x + 86 + r * (bw + 6);
        bool on = (Rarity)r == min_r, hov = hovered(bx, y, bw, 28);
        Color c = ui_rarity_color((Rarity)r);
        DrawRectangle(bx, y, bw, 28, on ? ColorAlpha(c, 0.35f) : (Color){ 0, 0, 0, 90 });
        DrawRectangleLines(bx, y, bw, 28, on || hov ? c : ColorAlpha(c, 0.45f));
        const char *label = TextFormat("%s+", rarity_name((Rarity)r));
        ui_label(label, bx + (bw - ui_label_width(label, FONT)) / 2, y + 7, FONT, on ? TEXT : c);
        if (hov) {
            tip_add(&tip, c, TextFormat("Pick up %s items and better", rarity_name((Rarity)r)));
            tip_add(&tip, TEXT_DIM, "the rest stays on the ground, dimmed; relics are always picked up");
            if (left) cmd = (UiCommand){ CMD_LOOT_FILTER, loot_filter_make((Rarity)r, (u32)(filter >> LOOT_FILTER_SLOT_SHIFT)) };
        }
    }
    y += 36;
    ui_label("slots", x + 4, y + 10, FONT, TEXT_DIM);
    for (int sl = 0; sl < ITEM_SLOT_COUNT; ++sl) {
        int bs = 36, bx = x + 86 + sl * (bs + 6);
        bool skip = loot_filter_skips_slot(filter, (ItemSlot)sl), hov = hovered(bx, y, bs, bs);
        ui_stretch(art, item_icon((ItemSlot)sl), (Rectangle){ (float)bx, (float)y, (float)bs, (float)bs },
                   skip ? (Color){ 90, 84, 76, 160 } : WHITE);
        if (skip) {
            DrawLineEx((Vector2){ (float)bx + 4, (float)y + 4 }, (Vector2){ (float)(bx + bs - 4), (float)(y + bs - 4) }, 3.0f, TEXT_BAD);
            DrawLineEx((Vector2){ (float)(bx + bs - 4), (float)y + 4 }, (Vector2){ (float)bx + 4, (float)(y + bs - 4) }, 3.0f, TEXT_BAD);
        }
        if (hov) {
            DrawRectangleLines(bx, y, bs, bs, TEXT_GOOD);
            tip_add(&tip, TEXT, TextFormat("%s: %s", item_slot_name((ItemSlot)sl), skip ? "left lying" : "picked up"));
            tip_add(&tip, TEXT_DIM, "click to switch");
            if (left) cmd = (UiCommand){ CMD_LOOT_FILTER, (u8)(filter ^ (1u << (LOOT_FILTER_SLOT_SHIFT + sl))) };
        }
    }

    /* --- column 2: equipment, rune sockets, runes --- */
    x = px + pw / 2 - 3 * step / 2 - 80; y = top;
    heading(art, x, y, "Equipped");
    y += 44;
    for (int sl = 0; sl < ITEM_SLOT_COUNT; ++sl) {
        const Item *it = &ps->equipped[sl];
        int tx = x + (sl % 3) * step, ty = y + (sl / 3) * step;
        bool hov = hovered(tx, ty, tile, tile);
        item_tile(art, it, tx, ty, hov);
        if (!it->present) {   /* ghosted: what goes here */
            slot_tile(art, UI_SLOT_EMPTY, item_icon((ItemSlot)sl), true, tx, ty, hov);
            DrawRectangle(tx + 2 * s, ty + 2 * s, 24 * s, 24 * s, SHADE);
        }
        if (hov) {
            if (it->present) { tip_item(&tip, it); tip_armor_set(&tip, it, ps->equipped); tip_add(&tip, TEXT_DIM, "click to take off"); }
            else tip_add(&tip, TEXT_DIM, TextFormat("%s: empty", item_slot_name((ItemSlot)sl)));
            if (left && it->present) cmd = (UiCommand){ CMD_UNEQUIP, (u8)sl };
        }
    }
    /* accessories beside it */
    const u32 places = sim_accessory_slots(sim);
    const int ax = x + 3 * step + 24;
    heading(art, ax, top, "Accessories");
    for (int i = 0; i < ACCESSORY_SLOTS; ++i) {
        const Item *it = &ps->accessories[i];
        int tx = ax + (i % 3) * step, ty = y + (i / 3) * step;
        bool hov = hovered(tx, ty, tile, tile);
        if ((u32)i >= places && !it->present) {
            ui_blit(art, UI_SOCKET_LOCKED, tx, ty);
            if (hov) tip_add(&tip, TEXT_DIM, i == 3 && !ps->crypt_lords_slain ? "opens with your first Crypt Lord" : "opens when the third world stage begins");
            continue;
        }
        item_tile(art, it, tx, ty, hov);
        if (!hov) continue;
        if (it->present) { tip_item(&tip, it); tip_add(&tip, TEXT_DIM, "click to take off"); }
        else tip_add(&tip, TEXT_DIM, "empty: some monsters carry one, others are crafted (B)");
        if (left && it->present) cmd = (UiCommand){ CMD_UNEQUIP, (u8)(ITEM_SLOT_COUNT + i) };
    }
    y += 2 * step + 18;

    u32 open = sim_rune_sockets(sim);
    const int camp_y = y;
    heading(art, x, y, TextFormat("Rune sockets %u/%u", open, AGE_MAX_RUNE_SOCKETS));
    y += 44;
    int first_free = -1;
    for (u32 i = 0; i < AGE_MAX_RUNE_SOCKETS; ++i) {
        int tx = x + (int)(i % 3) * step, ty = y + (int)(i / 3) * step;
        bool locked = i >= open;
        RuneId rid = (RuneId)ps->rune_sockets[i];
        bool hov = hovered(tx, ty, tile, tile);
        UiTex frame = locked ? UI_SOCKET_LOCKED : (hov ? UI_SOCKET_HOVER : UI_SOCKET_EMPTY);
        slot_tile(art, frame, rid != RUNE_NONE ? rune_icon(rid) : UI_SOCKET_EMPTY, !locked && rid != RUNE_NONE, tx, ty, false);
        if (locked) {
            if (hov) tip_add(&tip, TEXT_DIM, TextFormat("opens at age %u", AGE_START_YEARS + i * 3));
            continue;
        }
        if (rid == RUNE_NONE) {
            if (first_free < 0) first_free = (int)i;
            if (hov) tip_add(&tip, TEXT_DIM, "empty socket: click a rune below");
            continue;
        }
        if (hov) {
            tip_rune(&tip, rid);
            tip_add(&tip, TEXT_DIM, "click to remove");
            if (left) cmd = (UiCommand){ CMD_UNSOCKET_RUNE, (u8)i };
        }
    }
    y += 2 * step + 18;

    heading(art, x, y, "Runes");
    y += 44;
    for (int r = 1; r < RUNE_COUNT; ++r) {
        int tx = x + ((r - 1) % 4) * step, ty = y + ((r - 1) / 4) * step;
        bool socketed = false;
        for (u32 i = 0; i < AGE_MAX_RUNE_SOCKETS; ++i) if (ps->rune_sockets[i] == r) socketed = true;
        bool hov = hovered(tx, ty, tile, tile);
        slot_tile(art, socketed ? UI_SLOT_GREEN : UI_SLOT_EMPTY, rune_icon((RuneId)r), true, tx, ty, hov);
        if (socketed) DrawRectangle(tx + 2 * s, ty + 2 * s, 24 * s, 24 * s, (Color){ 0, 0, 0, 110 });
        if (hov) {
            tip_rune(&tip, (RuneId)r);
            if (socketed) tip_add(&tip, TEXT_GOOD, "socketed");
            else if (first_free < 0) tip_add(&tip, TEXT_BAD, "no free socket");
            else tip_add(&tip, TEXT_DIM, "click to socket");
            if (left && !socketed && first_free >= 0)
                cmd = (UiCommand){ CMD_SOCKET_RUNE, cmd_socket_arg((u32)first_free, (u32)r) };
        }
    }
    /* the camp, right of the sockets */
    heading(art, ax, camp_y, "Camp");
    int cy = camp_y + 44, cw = 3 * step - 4;
    for (int up = 0; up < CAMP_COUNT; ++up) {
        u32 lvl = ps->camp_level[up];
        u32 cost = sim_camp_upgrade_cost(sim, (u32)up);
        bool hov = hovered(ax, cy, cw, ROW_H);
        if (hov) {
            ui_stretch(art, UI_ROW_HOVER, (Rectangle){ (float)ax - 4, (float)cy, (float)cw + 8, (float)ROW_H }, WHITE);
            tip_add(&tip, TEXT, camp_upgrade_name((u32)up));
            tip_add(&tip, TEXT_DIM, up == CAMP_FORGE ? "Cheaper forged spells" :
                                    up == CAMP_WARD ? "+2% resistances per level" : "Faster healing at camp");
            if (cost == UINT32_MAX) tip_add(&tip, TEXT_DIM, "max level");
            else tip_add(&tip, sim_player_at_camp(sim) && ps->gold >= cost ? TEXT_DIM : TEXT_BAD,
                         sim_player_at_camp(sim) ? TextFormat("click: upgrade for %u gold", cost) : "return to camp");
            if (left) cmd = (UiCommand){ CMD_CAMP_UPGRADE, (u8)up };
        }
        ui_label(camp_upgrade_name((u32)up), ax + 4, cy + 3, FONT, TEXT);
        const char *right_txt = cost == UINT32_MAX ? "MAX" : TextFormat("%u: %u gold", lvl, cost);
        ui_label(right_txt, ax + cw - 4 - ui_label_width(right_txt, FONT), cy + 3, FONT, cost == UINT32_MAX ? TEXT_DIM : UI_GOLD);
        cy += ROW_H;
    }

    /* --- column 3: bag --- */
    x = px + pw - 22 * s - 5 * step; y = top;
    heading(art, x, y, "Bag");
    y += 44;
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) {
        const Item *it = &ps->bag[i];
        int tx = x + (i % 5) * step, ty = y + (i / 5) * step;
        bool hov = hovered(tx, ty, tile, tile);
        item_tile(art, it, tx, ty, hov);
        if (!it->present || !hov) continue;
        tip_item(&tip, it);
        tip_armor_set(&tip, it, ps->equipped);
        const Item *worn = it->accessory ? &(Item){ 0 } : &ps->equipped[it->slot];
        if (it->accessory && accessory_worn(ps->accessories, (AccessoryId)it->accessory)) tip_add(&tip, TEXT_BAD, "you already wear one of these");
        if (worn->present) {
            tip_add(&tip, TEXT_DIM, "--- currently equipped ---");
            if (worn->relic) tip_add(&tip, TEXT_DIM, relic_def((RelicId)worn->relic)->name);
            if (worn->armor) tip_add(&tip, TEXT_DIM, armor_set_def((ArmorSet)worn->armor)->name);
            for (u32 a = 0; a < worn->affix_count; ++a) tip_add(&tip, TEXT_DIM, ui_format_affix(&worn->affixes[a]));
        }
        tip_add(&tip, TEXT_DIM, "left click: equip   right click: discard");
        if (left)  cmd = (UiCommand){ CMD_EQUIP, (u8)i };
        if (right) cmd = (UiCommand){ CMD_DISCARD, (u8)i };
    }
    y += 4 * step + 10;

    /* spells, compact: one row each under the bag */
    heading(art, x, y, "Spells");
    y += 40;
    int sw = 5 * step - 8;
    for (int slot = 0; slot < PLAYER_SPELL_SLOTS; ++slot) {
        SpellId id = (SpellId)ps->slot_spell[slot];
        SpellStats st = character_slot_stats(sim, &mods, (u32)slot);
        if (id != SPELL_NONE) ui_stretch(art, ui_spell_icon_for_sim(sim, id), (Rectangle){ (float)x, (float)y, 32.0f, 32.0f }, WHITE);
        int tx = x + 40;
        ui_label(sim_spell_name(sim, id), tx, y, FONT, id == SPELL_NONE ? TEXT_DIM : TEXT);
        if (id == SPELL_NONE) {
            ui_label("forge one at an altar", tx, y + 18, FONT, TEXT_DIM);
        } else {
            const char *dps = TextFormat("%.1f dps", fx_to_float(st.average_dps));
            ui_label(dps, x + sw - ui_label_width(dps, FONT), y, FONT, TEXT_GOOD);
            ui_label(TextFormat("hit %d  crit %.0f%%  every %.1f s", st.hit_damage, pct(st.crit_chance), (float)st.cooldown_ticks / SIM_TICK_RATE),
                     tx, y + 18, FONT, TEXT_DIM);
        }
        y += 38;
    }

    *tooltip = tip;
    return cmd;
}

/* The panel is laid out in pixels for a UI scale of 2. On a bigger scale the
 * finished layout is magnified, and the mouse brought to it. */
UiCommand ui_character_panel(const UiArt *art, const SimState *sim)
{
    enum { LAYOUT_SCALE = 2 };
    Tooltip tip = { 0 };
    const float zoom = ui_scale() > LAYOUT_SCALE ? (float)ui_scale() / (float)LAYOUT_SCALE : 1.0f;
    const int scale_was = ui_set_scale_override(zoom > 1.0f ? LAYOUT_SCALE : ui_scale());
    SetMouseScale(1.0f / zoom, 1.0f / zoom);
    BeginMode2D((Camera2D){ .zoom = zoom });
    UiCommand cmd = character_panel(art, sim, (int)((float)GetScreenWidth() / zoom), (int)((float)GetScreenHeight() / zoom), &tip);
    EndMode2D();
    SetMouseScale(1.0f, 1.0f);
    ui_set_scale_override(scale_was);
    tip_draw(art, &tip);
    return cmd;
}

/* ------------------------------------------------ shared with the other panels */

void  ui_tip_add(Tooltip *t, Color c, const char *text) { tip_add(t, c, text); }
void  ui_tip_item(Tooltip *t, const Item *it)            { tip_item(t, it); }
void  ui_item_tile(const UiArt *art, const Item *it, int x, int y, bool hover) { item_tile(art, it, x, y, hover); }
void  ui_tip_draw(const UiArt *art, const Tooltip *t)   { tip_draw(art, t); }
void  ui_heading(const UiArt *art, int x, int y, const char *text) { heading(art, x, y, text); }
bool  ui_hovered(int x, int y, int w, int h)            { return hovered(x, y, w, h); }
void  ui_slot_tile(const UiArt *art, UiTex frame, UiTex icon, bool has_icon, int x, int y, bool hover)
{
    slot_tile(art, frame, icon, has_icon, x, y, hover);
}
void ui_needle(int cx, int cy, float turn, Color c)
{
    float r = 5.0f * (float)ui_scale();
    Vector2 at = { (float)cx, (float)cy }, p[3];
    static const Vector2 SHAPE[3] = { { 0.0f, -1.0f }, { -0.62f, 0.75f }, { 0.62f, 0.75f } };   /* counter-clockwise on screen */
    for (int i = 0; i < 3; ++i) p[i] = Vector2Add(at, Vector2Scale(Vector2Rotate(SHAPE[i], turn), r));
    DrawTriangle(p[0], p[1], p[2], c);
}

int ui_text_wrapped(const UiArt *art, const char *text, int x, int y, int width, int visible, Color c)
{
    int s = ui_scale(), line_h = ui_text_height(art, 1) + 3 * s;
    int cx = x, cy = y, shown = 0;
    const char *p = text;
    char glyph[8];
    while (*p && shown < visible) {
        const char *w = p;
        while (*w == ' ') ++w;
        const char *e = w;
        while (*e && *e != ' ') ++e;
        char word[96];
        int wl = (int)(e - p) < (int)sizeof word - 1 ? (int)(e - p) : (int)sizeof word - 1;
        memcpy(word, p, (size_t)wl);
        word[wl] = 0;
        if (cx > x && cx + ui_text_width(art, word, 1) > x + width) { cx = x; cy += line_h; p = w; }
        for (; p < e && shown < visible; ++shown) {
            int len = 0;
            GetCodepointNext(p, &len);
            memcpy(glyph, p, (size_t)len);
            glyph[len] = 0;
            p += len;
            ui_text(art, glyph, cx, cy, 1, c);
            cx += ui_text_width(art, glyph, 1) + s;
        }
    }
    return cy + line_h;
}

bool ui_button(const UiArt *art, int x, int y, int w, int h, const char *label, bool enabled)
{
    bool hot = enabled && ui_hovered(x, y, w, h);
    UiTex t = !enabled ? UI_BUTTON_DISABLED : hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT) ? UI_BUTTON_PRESSED
            : hot ? UI_BUTTON_HOVER : UI_BUTTON_NORMAL;
    ui_npatch(art, t, 6, (Rectangle){ (float)x, (float)y, (float)w, (float)h });
    int tw = ui_text_width(art, label, 1), th = ui_text_height(art, 1);
    ui_text(art, label, x + (w - tw) / 2, y + (h - th) / 2, 1, enabled ? TEXT : TEXT_DIM);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

UiTex ui_spell_icon(SpellId id) { return spell_icon(id); }

UiTex ui_rarity_frame(Rarity r)
{
    static const UiTex SLOTS[RARITY_COUNT] = { UI_SLOT_GREEN, UI_SLOT_BLUE, UI_SLOT_VIOLET };
    return (u32)r < RARITY_COUNT ? SLOTS[r] : UI_SLOT_EMPTY;
}

Color ui_spell_rune_group_color(SpellRuneGroup g)
{
    switch (g) {
    case GROUP_STORM:      return (Color){ 170, 210, 255, 255 };
    case GROUP_NECROMANCY: return (Color){ 120, 255, 140, 255 };
    case GROUP_EMBER:      return (Color){ 255, 140, 50, 255 };
    case GROUP_FROST:      return (Color){ 150, 235, 255, 255 };
    case GROUP_SHADOW:     return (Color){ 175, 120, 230, 255 };
    case GROUP_COUNT:      break;
    }
    return TEXT;
}

void ui_spell_rune_icon(SpellRuneKind kind, int x, int y, int size)
{
    if (kind == SRUNE_NONE) return;
    const SpellRuneDef *d = spell_rune_def(kind);
    Color c = ui_spell_rune_group_color((SpellRuneGroup)d->group);
    Vector2 centre = { (float)x + (float)size / 2.0f, (float)y + (float)size / 2.0f };
    float r = (float)size * 0.42f;
    int sides = d->type == SRUNE_TYPE_ELEMENT ? 4 : d->type == SRUNE_TYPE_FORM ? 6 : 3;
    float rot = d->type == SRUNE_TYPE_TRIGGER ? -90.0f : 0.0f;
    DrawRectangle(x, y, size, size, (Color){ 22, 20, 24, 255 });
    DrawPoly(centre, sides, r, rot, ColorAlpha(c, 0.25f));
    DrawPolyLinesEx(centre, sides, r, rot, (float)size / 12.0f, c);
    /* the first letter of its name, carved in the middle */
    char mark[2] = { d->name[0], 0 };
    int fs = size / 2;
    ui_label(mark, (int)centre.x - ui_label_width(mark, fs) / 2, (int)centre.y - fs / 2, fs, c);
}
