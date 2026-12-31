#include "npc_ui.h"
#include "popup.h"
#include "../sim/spellcraft.h"
#include "../sim/tuning.h"

#include <stdio.h>
#include <string.h>

static const Color TEXT      = { 214, 202, 178, 255 };
static const Color TEXT_DIM  = { 132, 122, 106, 255 };
static const Color TEXT_GOOD = { 140, 226, 140, 255 };
static const Color TEXT_BAD  = { 226, 122, 100, 255 };
static const Color WARM      = { 236, 170, 96, 255 };   /* settlers speak in firelight */
static const Color SELECTED  = { 190, 120, 255, 255 };

/* ------------------------------------------------------------------ words */

static const char *const NAMES[NPC_COUNT]  = { "Grete", "Bertolt", "Bruder Anselm" };
static const char *const TITLES[NPC_COUNT] = { "die Krämerin", "der Runenschmied", "der Chronist" };

const char *ui_npc_name(CampNpc npc)  { return (u32)npc < NPC_COUNT ? NAMES[npc] : ""; }
const char *ui_npc_title(CampNpc npc) { return (u32)npc < NPC_COUNT ? TITLES[npc] : ""; }

const char *ui_npc_arrival_text(CampNpc npc)
{
    switch (npc) {
    case NPC_PEDLAR:     return "Grete, die Krämerin, hat ihren Karren im Lager abgestellt";
    case NPC_RUNESMITH:  return "Bertolt, der Runenschmied, hat im Lager seine Esse entfacht";
    case NPC_CHRONICLER: return "Bruder Anselm ist ins Lager gekommen und schreibt";
    default:             return "";
    }
}

/* The first line is what they say the first time; then they take turns. */
static const char *const GREETINGS[NPC_COUNT][5] = {
    [NPC_PEDLAR] = {
        "Na sieh einer an, ein Zauberlehrling, der noch atmet. Ich bin Grete. Was die Wölfe nicht fressen, verkaufe ich.",
        "Das Grüne ist billig, das Blaue ist gut, und das Violette ... frag lieber nicht, wo ich das herhabe.",
        "Wer bei mir verkauft, bekommt ehrliches Gold. Wer feilscht, bekommt Grete.",
        "Seit die Grüfte offen stehen, laufen die Geschäfte. Die Kunden leider nicht lange.",
        "Frische Ware aus dem Grenzland. Gut, frisch ist übertrieben. Aber sie hält.",
    },
    [NPC_RUNESMITH] = {
        "Bertolt. Runenschmied. Die Steine reden mit mir, und meistens schimpfen sie.",
        "Gib her. Ein grüner Stein ist nur ein blauer, der noch nicht genug geschlagen wurde.",
        "Umschmieden ist Glück. Veredeln ist Arbeit. Ich mag Arbeit.",
        "Der Gruftfürst hatte gute Steine im Leib. Bring mir mehr davon.",
        "Halt die Finger vom Amboss. Der beißt.",
    },
    [NPC_CHRONICLER] = {
        "Bruder Anselm. Ich schreibe auf, was dieser Wald frisst. Die Liste ist lang.",
        "Die Seite, die du gefunden hast ... die Tinte ist älter als das Kloster. Und sie ist noch feucht.",
        "Meister Aldric hat hier gelehrt. Wovor er den Wald hütete, hat er nie gesagt. Vielleicht wusste er es selbst nicht.",
        "Nimm einen Auftrag. Gold ist ein schlechter Grund zu kämpfen, aber ein besserer als gar keiner.",
        "Wenn die Kerzen grün brennen, sprich leise. Dann hört der Wald zu.",
    },
};

/* A line that follows the campaign, said instead of a greeting now and then. */
static const char *progress_line(const SimState *sim, CampNpc npc)
{
    const PlayerState *ps = &sim->player;
    u32 stage = sim->world_stage;   /* ladder.h: which boss comes next */
    if (sim->campaign_stage == CAMPAIGN_STAGE_DROWNED_WYRM) stage = ps->campaign_won ? 3u : PG_MAX(stage, 2u);
    if (npc == NPC_PEDLAR)
        return stage >= 6 ? "Der alte Troll ist tot? Dann steigen meine Preise. Frieden ist schlecht fürs Geschäft."
             : stage == 2 ? "Niemand kauft mehr Fisch, seit das Ding im Fluss wohnt. Ich auch nicht."
             : stage >= 1 ? "Seit es dunkler wird, finde ich bessere Ware. Frag nicht, bei wem." : NULL;
    if (npc == NPC_RUNESMITH)
        return stage >= 6 ? "Es ist still geworden. Fast vermisse ich das Summen."
             : stage >= 2 ? "Der Hohle König ist Asche. Der Amboss summt trotzdem weiter."
             : ps->sigils >= 2 ? "So viele Siegel schon? Der Amboss summt, seit du sie trägst. Das gefällt mir nicht." : NULL;
    switch (stage) {
    case 0:
    case 1:
        if (ps->sigils >= TUNE_SIGILS_REQUIRED)
            return "Die Siegel sind vollständig. Der Hohle König wartet unter der nächsten Gruft. Geh nicht ohne Runen.";
        return ps->sigils == 0 ? "Drei Siegel liegen bei den Gruftfürsten. Erst wenn du alle trägst, zeigt sich der Hohle König."
                               : "Hör auf das Summen unter der Erde. Es wird lauter, je mehr Siegel du trägst.";
    case 2:  return "Der König ist gefallen, doch der Fluss ist unruhig. Sie nennen ihn den Ertrunkenen Lindwurm.";
    case 3:  return "Der Lindwurm ist tot. Jetzt trinkt die Fäule das schwarze Wasser, und tief in ihr sitzt die Rottmutter.";
    case 4:  return "Die Fäule blutet aus. Wo der Hexenwald am dichtesten ist, ruft eine alte Frau den Donner.";
    case 5:  return "Der Sturm ist verstummt. Im Dickicht aber regt sich der Älteste von allen, der Urtroll.";
    default: return "Der Wald verneigt sich. Ich habe keine Seite mehr, auf die ich schreiben könnte.";
    }
}

/* -------------------------------------------------------------- the state */

/* What the panel remembers between frames: presentation only. */
static struct {
    int   npc;           /* open dialogue, -1 = closed last frame */
    float opened_at;
    const char *line;
    u32   talks[NPC_COUNT];
    int   rune;          /* the runesmith's selected pouch slot, -1 = none */
} talk = { -1, 0.0f, NULL, { 0 }, -1 };

static const char *pick_line(const SimState *sim, CampNpc npc)
{
    u32 n = talk.talks[npc]++;
    const char *p = progress_line(sim, npc);
    if (n > 0 && p && n % 2 == 1) return p;
    return GREETINGS[npc][n == 0 ? 0 : 1 + (n / 2 + n) % 4];
}

/* ---------------------------------------------------------------- widgets */

static const char *gold_text(u32 gold) { return gold == UINT32_MAX ? "Gold: unbegrenzt" : TextFormat("Gold: %u", gold); }

static void rune_tip(Tooltip *t, const SpellRune *r)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
    ui_tip_add(t, ui_rarity_color((Rarity)r->rarity), TextFormat("%s  (%s)", d->name, rarity_name((Rarity)r->rarity)));
    ui_tip_add(t, TEXT_DIM, TextFormat("power %u%%", r->power));
    ui_tip_add(t, TEXT, TextFormat(d->text, spell_rune_value(r)));
}

static void tip_line(Tooltip *t, const char *text) { ui_tip_add(t, TEXT_DIM, text); }

/* ---------------------------------------------------------------- services */

static UiCommand pedlar(const UiArt *art, const SimState *sim, int x, int y, int w, Tooltip *tip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const CampState *c = &sim->camp;
    const PlayerState *ps = &sim->player;
    int s = ui_scale(), step = 32 * s;
    ui_heading(art, x, y, "Ware");
    y += 28 * s;
    for (u32 i = 0; i < CAMP_STOCK_SIZE; ++i) {
        const Item *it = &c->stock[i];
        bool sold = (c->stock_sold >> i) & 1u;
        int tx = x + (int)i * (step + 16 * s);
        bool hov = ui_hovered(tx, y, 28 * s, 28 * s);
        ui_item_tile(art, sold ? &(Item){ 0 } : it, tx, y, hov);
        u32 price = camp_buy_price(it);
        bool afford = ps->gold == UINT32_MAX || ps->gold >= price;
        ui_text(art, sold ? "verkauft" : TextFormat("%u", price), tx, y + 30 * s, 1, sold ? TEXT_DIM : afford ? UI_GOLD : TEXT_BAD);
        if (hov && !sold) {
            ui_tip_item(tip, it);
            ui_tip_add(tip, afford ? TEXT_GOOD : TEXT_BAD, afford ? TextFormat("Klick: kaufen für %u Gold", price) : "Zu wenig Gold");
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_BUY, i) };
        }
    }
    y += 46 * s;
    ui_heading(art, x, y, "Verkaufen");
    u32 left = c->next_restock_tick > sim->tick ? (c->next_restock_tick - sim->tick) / SIM_TICK_RATE : 0;
    const char *restock = TextFormat("Neue Ware in %u:%02u, oder wenn ein Boss fällt", left / 60, left % 60);
    ui_text(art, restock, x + w - ui_text_width(art, restock, 1), y + 4 * s, 1, TEXT_DIM);
    y += 28 * s;
    int tile = 28 * s, gap = 2 * s;
    for (int i = 0; i < PLAYER_BAG_SIZE; ++i) {
        const Item *it = &ps->bag[i];
        int tx = x + (i % 10) * (tile + gap), ty = y + (i / 10) * (tile + gap);
        bool hov = ui_hovered(tx, ty, tile, tile);
        ui_item_tile(art, it, tx, ty, hov);
        if (hov && it->present) {
            ui_tip_item(tip, it);
            ui_tip_add(tip, TEXT_GOOD, TextFormat("Rechtsklick: verkaufen für %u Gold", camp_sell_price(it)));
            if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_SELL, (u32)i) };
        }
    }
    return cmd;
}

static UiCommand runesmith(const UiArt *art, const SimState *sim, int x, int y, int w, Tooltip *tip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const PlayerState *ps = &sim->player;
    int s = ui_scale(), tile = 28 * s, gap = 4 * s;
    ui_heading(art, x, y, "Runenbeutel");
    y += 34 * s;
    if (talk.rune >= 0 && ps->rune_pouch[talk.rune].kind == SRUNE_NONE) talk.rune = -1;
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i) {
        const SpellRune *r = &ps->rune_pouch[i];
        int tx = x + (i % 8) * (tile + gap), ty = y + (i / 8) * (tile + gap);
        bool has = r->kind != SRUNE_NONE;
        bool hov = has && ui_hovered(tx, ty, tile, tile);
        ui_slot_tile(art, has ? ui_rarity_frame((Rarity)r->rarity) : UI_SLOT_EMPTY, UI_SLOT_EMPTY, false, tx, ty, hov);
        if (has) ui_spell_rune_icon((SpellRuneKind)r->kind, tx + 2 * s, ty + 2 * s, 24 * s);
        if (talk.rune == i) DrawRectangleLinesEx((Rectangle){ (float)tx, (float)ty, (float)tile, (float)tile }, (float)s, SELECTED);
        if (hov) {
            rune_tip(tip, r);
            ui_tip_add(tip, TEXT_DIM, "Klick: auswählen");
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) talk.rune = i;
        }
    }
    y += 2 * (tile + gap) + 8 * s;
    if (talk.rune < 0) {
        ui_text(art, "Wähle einen Runenstein aus dem Beutel.", x, y + 6 * s, 1, TEXT_DIM);
        return cmd;
    }
    const SpellRune *r = &ps->rune_pouch[talk.rune];
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)r->kind);
    ui_text(art, TextFormat("%s, %s, Kraft %u%%", d->name, rarity_name((Rarity)r->rarity), r->power), x, y, 1, ui_rarity_color((Rarity)r->rarity));
    y += 14 * s;
    u32 refine = camp_refine_cost(sim, (u32)talk.rune), reforge = camp_reforge_cost(sim, (u32)talk.rune);
    bool can_refine = refine != UINT32_MAX && (ps->gold == UINT32_MAX || ps->gold >= refine);
    bool can_reforge = reforge != UINT32_MAX && (ps->gold == UINT32_MAX || ps->gold >= reforge);
    int bw = (w - 8 * s) / 2, bh = 20 * s;
    if (ui_button(art, x, y, bw, bh, refine == UINT32_MAX ? "Veredeln: schon violett" : TextFormat("Veredeln: %u Gold", refine), can_refine))
        cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_REFINE, (u32)talk.rune) };
    if (ui_hovered(x, y, bw, bh)) {
        ui_tip_add(tip, TEXT, "Veredeln");
        ui_tip_add(tip, TEXT_DIM, "Eine Seltenheit höher, die Kraft steigt mit");
    }
    if (ui_button(art, x + bw + 8 * s, y, bw, bh, TextFormat("Umschmieden: %u Gold", reforge), can_reforge))
        cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_REFORGE, (u32)talk.rune) };
    if (ui_hovered(x + bw + 8 * s, y, bw, bh)) {
        ui_tip_add(tip, TEXT, "Umschmieden");
        ui_tip_add(tip, TEXT_DIM, "Eine andere Rune, gleiche Seltenheit und Kraft");
    }
    y += bh + 6 * s;
    ui_text(art, TextFormat("Jede Arbeit kostet mehr als die letzte (%u bisher)", sim->camp.smith_works), x, y, 1, TEXT_DIM);
    return cmd;
}

static const char *bounty_text(BountyKind kind)
{
    switch (kind) {
    case BOUNTY_ELITE:      return "Vernichte das Elite-Rudel";
    case BOUNTY_CRYPT:      return "Erschlage den Gruftfürsten";
    case BOUNTY_DESCEND:    return "Steig in die markierte Gruft hinab";
    case BOUNTY_CORRUPTION: return "Töte verderbte Kreaturen";
    default:                return "";
    }
}

static UiCommand chronicler(const UiArt *art, const SimState *sim, int x, int y, int w, Tooltip *tip)
{
    UiCommand cmd = { CMD_NONE, 0 };
    const PlayerState *ps = &sim->player;
    int s = ui_scale();
    ui_heading(art, x, y, "Aufträge");
    y += 34 * s;
    if (ps->bounty_kind != BOUNTY_NONE) {
        ui_text(art, TextFormat("%s: %u Gold%s", bounty_text((BountyKind)ps->bounty_kind), ps->bounty_reward_gold,
                                sim->camp.contract_bonus ? ", von Anselm besiegelt" : ""), x, y, 1, TEXT);
        y += 14 * s;
    }
    if (sim->camp.contract_bonus == 0) {
        bool ok = camp_contract_available(sim);
        const char *label = !ok ? "Kein Auftrag zu vergeben" : ps->bounty_kind == BOUNTY_NONE
            ? TextFormat("Auftrag annehmen: +%u%% Gold", CAMP_CONTRACT_BONUS)
            : TextFormat("Auftrag besiegeln: +%u%% Gold, neue Frist", CAMP_CONTRACT_BONUS);
        if (ui_button(art, x, y, w, 20 * s, label, ok))
            cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_CONTRACT, 0) };
        if (ok && ui_hovered(x, y, w, 20 * s)) tip_line(tip, "Ein Siegel pro Auftrag");
        y += 26 * s;
    } else {
        y += 6 * s;
    }
    int offered = sim_quest_offered(sim);
    if (offered >= 0) {
        const QuestDef *q = &quest_book()->quests[offered];
        ui_heading(art, x, y, q->title);
        y = ui_text_wrapped(art, q->text, x, y + 34 * s, w, 1 << 20, TEXT);
        if (ui_button(art, x, y + 4 * s, w, 20 * s, "Quest annehmen", true))
            cmd = (UiCommand){ CMD_CAMP_NPC, cmd_npc_arg(NPC_OP_QUEST, 0) };
        return cmd;   /* the chronicle has to wait, there is no room for both */
    }
    ui_heading(art, x, y, "Chronik");
    y += 34 * s;
    const char *lore = progress_line(sim, NPC_CHRONICLER);
    if (lore) y = ui_text_wrapped(art, lore, x, y, w, 1 << 20, TEXT_DIM);
    ui_text(art, TextFormat("Gruftfürsten erschlagen: %u   Siegel: %u/%u   Elite-Rudel: %u",
                            ps->crypt_lords_slain, ps->sigils, TUNE_SIGILS_REQUIRED, ps->elites_slain), x, y + 4 * s, 1, TEXT_DIM);
    return cmd;
}

/* ------------------------------------------------------------------ panel */

void ui_npc_prompt(const SimState *sim)
{
    int npc = camp_npc_in_reach(sim);
    if (npc >= 0) popup_prompt(TextFormat("Mit %s sprechen", ui_npc_name((CampNpc)npc)), WARM, 1.0f);
}

UiCommand ui_npc_panel(const UiArt *art, const SimState *sim, CampNpc npc, float time)
{
    UiCommand cmd = { CMD_NONE, 0 };
    Tooltip tip = { 0 };
    if (talk.npc != (int)npc) {
        talk.npc = (int)npc;
        talk.opened_at = time;
        talk.line = pick_line(sim, npc);
        talk.rune = -1;
    }
    int s = ui_scale(), W = GetScreenWidth(), H = GetScreenHeight();

    /* the dialogue box, like the intro's */
    Rectangle box = { (float)(W / 2 - 250 * s), (float)(H - 104 * s), (float)(500 * s), (float)(70 * s) };
    box.x -= (float)((int)box.x % s);
    ui_npatch(art, UI_PANEL, 20, box);
    const char *name = TextFormat("%s, %s", ui_npc_name(npc), ui_npc_title(npc));
    Rectangle plate = { box.x + 16.0f * s, box.y - 14.0f * s, (float)(ui_text_width(art, name, 1) + 36 * s), 28.0f * s };
    ui_npatch(art, UI_TITLE_PLATE, 14, plate);
    ui_text(art, name, (int)plate.x + 18 * s, (int)plate.y + 9 * s, 1, WARM);
    int visible = (int)((time - talk.opened_at) * 45.0f);
    ui_text_wrapped(art, talk.line, (int)box.x + 22 * s, (int)box.y + 18 * s, (int)box.width - 44 * s, visible, TEXT);

    /* the services, above it */
    int pw = 360 * s, ph = 200 * s;
    int px = W / 2 - pw / 2, py = (int)box.y - ph - 14 * s;
    if (py < 84) py = 84;
    px -= px % s;
    py -= py % s;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px, (float)py, (float)pw, (float)ph });
    const char *gold = gold_text(sim->player.gold);
    ui_text(art, gold, px + pw - 22 * s - ui_text_width(art, gold, 1), py + 20 * s, 1, UI_GOLD);
    int x = px + 22 * s, y = py + 16 * s, w = pw - 44 * s;
    switch (npc) {
    case NPC_PEDLAR:     cmd = pedlar(art, sim, x, y, w, &tip); break;
    case NPC_RUNESMITH:  cmd = runesmith(art, sim, x, y, w, &tip); break;
    case NPC_CHRONICLER: cmd = chronicler(art, sim, x, y, w, &tip); break;
    default: break;
    }
    ui_tip_draw(art, &tip);
    return cmd;
}

/* Called when no dialogue is open, so the next one greets anew. */
void ui_npc_panel_closed(void) { talk.npc = -1; }

void ui_npc_notices(const SimState *sim)
{
    static EventCursor cursor;
    for (const SimEvent *ev; (ev = popup_next_event(sim, &cursor)) != NULL;)
        if (ev->type == SIM_EVENT_NPC_ARRIVED) popup_banner(POPUP_WAITS, "Neu im Lager", ui_npc_arrival_text((CampNpc)ev->amount), NULL, WARM);
}
