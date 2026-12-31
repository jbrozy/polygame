#include "craft_ui.h"
#include "popup.h"
#include "../sim/crafting.h"
#include "../sim/economy.h"
#include "../sim/party.h"

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 132, 122, 106, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };
static const Color WARM      = { 236, 170, 96, 255 };

/* What the panel remembers between frames: presentation only. */
static struct {
    bool accessories;    /* which of the two lists */
    u32  set, piece;     /* the armor on show, both from 0 */
    u32  accessory;      /* from 0, after the armor recipes */
} page;

static u32 page_recipe(void)
{
    return page.accessories ? ARMOR_RECIPES + page.accessory : page.set * ARMOR_PIECES + page.piece;
}

static bool affordable(const PlayerState *ps, const Recipe *r)
{
    for (u32 i = 0; i < CRAFT_COST_MAX; ++i)
        if (ps->materials[r->cost[i].material] < r->cost[i].count) return false;
    for (u32 p = 0; p < 2; ++p) {
        bool has = r->part[p] == ACCESSORY_NONE;
        for (int i = 0; i < PLAYER_BAG_SIZE; ++i) has |= ps->bag[i].present && ps->bag[i].accessory == r->part[p];
        if (!has) return false;
    }
    return true;
}

static bool recipe_affordable(const PlayerState *ps, u32 index)
{
    Recipe r;
    return recipe_get(index, &r) && affordable(ps, &r);
}

static bool clicked(bool hot) { return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); }

/* ---------------------------------------------------------------- the list */

/* One name. A green mark: there is enough in the pouch for it. */
static bool list_row(const UiArt *art, int x, int y, int w, const char *name, Color c, bool chosen, bool ready)
{
    int s = ui_scale(), h = 15 * s;
    bool hot = ui_hovered(x, y, w, h);
    if (hot || chosen) DrawRectangle(x, y, w, h, ColorAlpha(c, chosen ? 0.22f : 0.1f));
    if (chosen) DrawRectangle(x, y, s, h, c);
    ui_text(art, name, x + 5 * s, y + 2 * s, 1, c);
    if (ready) DrawPoly((Vector2){ (float)(x + w - 8 * s), (float)(y + 7 * s) }, 4, 3.5f * (float)s, 0.0f, TEXT_GOOD);
    return clicked(hot);
}

static void recipe_list(const UiArt *art, const SimState *sim, int x, int y, int w)
{
    const PlayerState *ps = &sim->player;
    int s = ui_scale();
    if (!page.accessories) {
        for (u32 set = 0; set + 1 < ARMOR_SET_COUNT; ++set, y += 15 * s) {
            const ArmorSetDef *d = armor_set_def((ArmorSet)(set + 1));
            bool ready = false;
            for (u32 p = 0; p < ARMOR_PIECES; ++p) ready |= recipe_affordable(ps, set * ARMOR_PIECES + p);
            if (list_row(art, x, y, w, d->name, ui_rarity_color((Rarity)d->rarity), page.set == set, ready)) page.set = set;
        }
        return;
    }
    Recipe r;
    for (u32 a = 0; recipe_get(ARMOR_RECIPES + a, &r); ++a, y += 15 * s) {
        const AccessoryDef *d = accessory_def((AccessoryId)r.accessory);
        if (list_row(art, x, y, w, d->name, ui_rarity_color((Rarity)d->rarity), page.accessory == a, affordable(ps, &r))) page.accessory = a;
    }
}

/* -------------------------------------------------------------- the recipe */

/* Who carries an accessory, for the parts of a combination. */
static const char *accessory_source(AccessoryId id)
{
    for (u32 k = 1; k < MOB_KIND_COUNT; ++k)
        if (mob_drops((MobKind)k)->accessory == id) return TextFormat("selten bei: %s", mob_def((MobKind)k)->name);
    return "an der Werkbank";
}

static int cost_rows(const UiArt *art, const SimState *sim, const Recipe *r, int x, int y, int w)
{
    const PlayerState *ps = &sim->player;
    int s = ui_scale();
    for (u32 p = 0; p < 2; ++p) {
        if (!r->part[p]) continue;
        bool has = false;
        for (int i = 0; i < PLAYER_BAG_SIZE; ++i) has |= ps->bag[i].present && ps->bag[i].accessory == r->part[p];
        const AccessoryDef *d = accessory_def((AccessoryId)r->part[p]);
        ui_text(art, d->name, x, y, 1, has ? TEXT_GOOD : TEXT_BAD);
        const char *from = has ? "in der Tasche" : accessory_source((AccessoryId)r->part[p]);
        ui_text(art, from, x + w - ui_text_width(art, from, 1), y, 1, TEXT_DIM);
        y += 13 * s;
    }
    for (u32 i = 0; i < CRAFT_COST_MAX && r->cost[i].count; ++i) {
        const MaterialDef *m = material_def((MaterialId)r->cost[i].material);
        u32 have = ps->materials[r->cost[i].material];
        ui_text(art, TextFormat("%u/%u", PG_MIN(have, MATERIAL_PILE_MAX), r->cost[i].count), x, y, 1, have >= r->cost[i].count ? TEXT_GOOD : TEXT_BAD);
        ui_text(art, m->name, x + 38 * s, y, 1, TEXT);
        ui_text(art, m->source, x + w - ui_text_width(art, m->source, 1), y, 1, TEXT_DIM);
        y += 13 * s;
    }
    return y;
}

static const char *craft_label(CraftCheck check)
{
    switch (check) {
    case CRAFT_OK:           return "Herstellen";
    case CRAFT_NO_BENCH:     return "Nur an der Werkbank im Lager oder in einer Schmiede";
    case CRAFT_NO_MATERIALS: return "Es fehlt an Material";
    case CRAFT_NO_PART:      return "Ein Teil fehlt in der Tasche";
    case CRAFT_BAG_FULL:     return "Die Tasche ist voll";
    }
    return "";
}

static UiCommand recipe_page(const UiArt *art, const SimState *sim, int x, int y, int w, int bottom, Tooltip *tip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const PlayerState *ps = &sim->player;
    int s = ui_scale(), tile = 28 * s;
    Recipe r;
    if (!recipe_get(page_recipe(), &r)) return cmd;

    if (r.armor) {
        const ArmorSetDef *d = armor_set_def((ArmorSet)r.armor);
        for (u32 p = 0; p < ARMOR_PIECES; ++p) {
            const ItemSlot slot = (ItemSlot)(ITEM_SLOT_HOOD + p);
            const Item *worn = &ps->equipped[slot];
            /* as it would come from the bench now, before its affixes */
            Item piece = { .present = 1, .slot = (u8)slot, .rarity = d->rarity, .item_level = sim_craft_item_level(sim), .armor = r.armor };
            int tx = x + (int)p * (tile + 4 * s);
            bool hot = ui_hovered(tx, y, tile, tile);
            ui_item_tile(art, &piece, tx, y, hot || page.piece == p);
            if (worn->present && worn->armor == r.armor) ui_text(art, "+", tx + 20 * s, y + 16 * s, 1, TEXT_GOOD);
            if (hot) {
                ui_tip_item(tip, &piece);
                ui_tip_add(tip, TEXT_DIM, worn->present && worn->armor == r.armor ? TextFormat("getragen: Stufe %u", worn->item_level)
                                                                                  : "dazu kommen zufällige Affixe");
            }
            if (clicked(hot)) page.piece = p;
        }
        int tx = x + 3 * (tile + 4 * s) + 6 * s;
        ui_text(art, TextFormat("%s %s", d->name, item_slot_name((ItemSlot)r.slot)), tx, y + 2 * s, 1, ui_rarity_color((Rarity)d->rarity));
        ui_text(art, TextFormat("%u von %u Teilen getragen", armor_pieces_worn(ps->equipped, (ArmorSet)r.armor), ARMOR_PIECES), tx, y + 15 * s, 1, TEXT_DIM);
        y += tile + 8 * s;
        ui_text(art, "Alle drei Teile zusammen:", x, y, 1, TEXT_DIM);
        ui_text_wrapped(art, d->bonus, x, y + 13 * s, w, 1 << 20, TEXT);
    } else {
        const AccessoryDef *d = accessory_def((AccessoryId)r.accessory);
        Item made = { .present = 1, .slot = ITEM_SLOT_ACCESSORY, .rarity = d->rarity, .item_level = sim_craft_item_level(sim), .accessory = r.accessory };
        bool hot = ui_hovered(x, y, tile, tile);
        ui_item_tile(art, &made, x, y, hot);
        if (hot) ui_tip_item(tip, &made);
        ui_text(art, d->name, x + tile + 8 * s, y + 2 * s, 1, ui_rarity_color((Rarity)d->rarity));
        ui_text(art, r.part[0] ? "vereint zwei Accessoires in einem" : "Accessoire", x + tile + 8 * s, y + 15 * s, 1, TEXT_DIM);
        y += tile + 8 * s;
        int below = ui_text_wrapped(art, d->rule, x, y, w, 1 << 20, TEXT);
        for (u32 i = 0; i < ACCESSORY_MODS_MAX; ++i, below += 13 * s) {
            if (!d->mods[i].percent) break;
            ui_text(art, ui_format_mod(d->mods[i].stat, d->mods[i].op, d->mods[i].tags, FX_RATIO(d->mods[i].percent, 100)), x, below, 1, TEXT_GOOD);
        }
    }
    cost_rows(art, sim, &r, x, bottom - 82 * s, w);

    const CraftCheck check = sim_craft_check(sim, page_recipe());
    if (ui_button(art, x, bottom - 20 * s, w, 20 * s, craft_label(check), check == CRAFT_OK))
        cmd = (UiCommand){ CMD_CRAFT, (u8)page_recipe() };
    return cmd;
}

/* --------------------------------------------------------------- the pouch */

/* Shift trades the most one command can carry. */
static u32 trade_count(void) { return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? 8u : 1u; }

static UiCommand pouch(const UiArt *art, const SimState *sim, int x, int y, Tooltip *tip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const PlayerState *ps = &sim->player;
    int s = ui_scale(), step = 26 * s;
    for (u32 m = 1; m < MATERIAL_COUNT; ++m) {
        const MaterialDef *d = material_def((MaterialId)m);
        const u32 have = ps->materials[m];
        int tx = x + (int)(m - 1) * step;
        bool hot = ui_hovered(tx, y, 24 * s, 36 * s);
        ui_material_icon(art, (MaterialId)m, tx, y);
        if (!have) DrawRectangle(tx, y, 24 * s, 24 * s, (Color){ 16, 13, 17, 170 });
        const char *n = TextFormat("%u", have);
        ui_text(art, n, tx + (24 * s - ui_text_width(art, n, 1)) / 2, y + 25 * s, 1, have ? TEXT : TEXT_DIM);
        if (!hot) continue;
        ui_tip_add(tip, ui_rarity_color((Rarity)d->rarity), d->name);
        ui_tip_add(tip, TEXT_DIM, d->source);
        const i32 price = d->good >= 0 ? village_market_price(sim, (Good)d->good) : -1;
        if (price < 0) continue;
        const u32 count = trade_count();
        ui_tip_add(tip, UI_GOLD, TextFormat("Markt: kostet %d Gold, bringt %d, %d auf Lager", price, price * 4 / 5, village_market_stock(sim, (Good)d->good)));
        ui_tip_add(tip, TEXT, TextFormat("Linksklick: %u kaufen, Rechtsklick: %u verkaufen%s", count, count, count == 1 ? " (mit Umschalt 8)" : ""));
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))  cmd = (UiCommand){ CMD_BUY_MATERIAL, cmd_material_arg(m, count) };
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) cmd = (UiCommand){ CMD_SELL_MATERIAL, cmd_material_arg(m, count) };
    }
    return cmd;
}

static bool at_market(const SimState *sim) { return village_market_price(sim, GOOD_WOOD) >= 0; }

/* --------------------------------------------------------------- the panel */

UiCommand ui_craft_panel(const UiArt *art, const SimState *sim)
{
    Tooltip tip = { 0 };
    int s = ui_scale();
    int pw = 540 * s, ph = 292 * s;
    int px = (GetScreenWidth() - pw) / 2, py = (GetScreenHeight() - ph) / 2 + 12 * s;
    if (py < 84) py = 84;   /* below the run timer */
    px -= px % s;
    py -= py % s;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px, (float)py, (float)pw, (float)ph });
    ui_blit(art, UI_PANEL_CREST, px + pw / 2 - 32 * s, py - 24 * s);

    const int x = px + 23 * s, top = py + 18 * s, list_w = 150 * s, right = x + list_w + 16 * s, right_w = pw - 46 * s - list_w - 16 * s;
    const int pouch_y = py + ph - 56 * s;
    const int tab_w = list_w / 2 - s;
    if (ui_button(art, x, top, tab_w, 18 * s, "Rüstungen", true)) page.accessories = false;
    if (ui_button(art, x + tab_w + 2 * s, top, tab_w, 18 * s, "Accessoires", true)) page.accessories = true;
    DrawRectangle(page.accessories ? x + tab_w + 2 * s : x, top + 19 * s, tab_w, 2 * s, WARM);
    recipe_list(art, sim, x, top + 24 * s, list_w);

    UiCommand cmd = recipe_page(art, sim, right, top, right_w, pouch_y - 22 * s, &tip);

    ui_text(art, "Materialbeutel", x, pouch_y - 14 * s, 1, WARM);
    const char *hint = at_market(sim) ? TextFormat("Markt: hier wird gehandelt.  Gold: %s", sim->player.gold == UINT32_MAX ? "unbegrenzt" : TextFormat("%u", sim->player.gold))
                                      : "Was du nicht findest, handelt der Markt eines Dorfes";
    ui_text(art, hint, x + pw - 46 * s - ui_text_width(art, hint, 1), pouch_y - 14 * s, 1, at_market(sim) ? UI_GOLD : TEXT_DIM);
    UiCommand trade = pouch(art, sim, x, pouch_y, &tip);
    if (trade.command != CMD_NONE) cmd = trade;

    ui_tip_draw(art, &tip);
    return cmd;
}

void ui_craft_prompt(const SimState *sim)
{
    if (!sim->debug_unlocks && sim_at_workbench(sim)) popup_prompt("Werkbank", WARM, 1.0f);   /* a debug run crafts anywhere */
}

void ui_material_notices(const UiArt *art, const SimState *sim, int bottom)
{
    enum { SHOW_TICKS = 200, FADE_TICKS = 60 };
    u32 count[MATERIAL_COUNT] = { 0 }, newest[MATERIAL_COUNT] = { 0 };
    u32 first = sim->event_count > SIM_MAX_EVENTS ? sim->event_count - SIM_MAX_EVENTS : 0;
    for (u32 i = first; i < sim->event_count; ++i) {
        const SimEvent *ev = &sim->events[i % SIM_MAX_EVENTS];
        if (ev->type != SIM_EVENT_MATERIAL || !sim_event_mine(sim, ev) || sim->tick - ev->tick > SHOW_TICKS) continue;
        if (ev->amount <= 0 || ev->amount >= MATERIAL_COUNT) continue;
        count[ev->amount] += ev->flags;
        newest[ev->amount] = ev->tick;
    }
    int s = ui_scale(), x = 10 * s, y = bottom - 26 * s;
    for (u32 m = 1; m < MATERIAL_COUNT; ++m) {
        if (!count[m]) continue;
        float a = PG_MIN((float)(SHOW_TICKS - (sim->tick - newest[m])) / (float)FADE_TICKS, 1.0f);
        if (a > 0.3f) ui_material_icon(art, (MaterialId)m, x, y);
        const char *text = TextFormat("+%u", count[m]);
        ui_text(art, text, x + 25 * s, y + 8 * s, 1, ColorAlpha(TEXT, a));
        x += 25 * s + ui_text_width(art, text, 1) + 6 * s;
    }
}
