#include "hud_notices.h"
#include "popup.h"
#include "ui.h"
#include "../render/altar_render.h"
#include "../render/dread_render.h"
#include "../render/ladder_render.h"
#include "../render/scar_render.h"
#include "../sim/ladder.h"
#include "../sim/party.h"
#include "../sim/character.h"
#include "../sim/spells.h"

#include <stdio.h>
#include <string.h>

static const Color GLOW  = { 120, 255, 140, 255 };
static const Color WARN  = { 230, 80, 60, 255 };
static const Color GREAT = { 255, 190, 80, 255 };
static const Color PLAIN = { 200, 190, 170, 255 };

static void boss_phase(const SimEvent *ev)
{
    const char *txt = ev->flags == MOB_WATER_SNAKE ? (ev->amount == 0 ? "Something in the black water notices you" : "The Drowned Wyrm stops playing")
                    : ev->flags == MOB_HOLLOW_KING ? (ev->amount >= 2 ? "THE HOLLOW KING KINDLES THE EMBER" : "THE HOLLOW KING AWAKENS")
                    : ladder_phase_line((MobKind)ev->flags, ev->amount);
    popup_banner(POPUP_URGENT, NULL, txt, NULL, GREAT);
}

static void spell_learned(const SimState *s, const SimEvent *ev)
{
    bool in_hand = false;
    for (int i = 0; i < PLAYER_SPELL_SLOTS; ++i) in_hand |= s->player.slot_spell[i] == (u16)ev->amount;
    popup_banner(POPUP_WAITS, "You learned", spell_def((SpellId)ev->amount)->name, in_hand ? NULL : "Take it up at an altar", GLOW);
}

/* Not told here, because the HUD shows it anyway: scraps and pages, the last
 * stack of Bloodrush, weaves, and what a finisher heals. */
static void notice(const SimState *s, const SimEvent *ev)
{
    const bool elite = ev->amount == WORLD_ENCOUNTER_ELITE;
    switch (ev->type) {
    case SIM_EVENT_LOOT_PICKUP:
        popup_toast(NULL, TextFormat("%s item", rarity_name((Rarity)ev->amount)), ui_rarity_color((Rarity)ev->amount));
        break;
    case SIM_EVENT_RUNE_PICKUP:
        popup_toast(NULL, TextFormat("%s spell rune", rarity_name((Rarity)ev->amount)), ui_rarity_color((Rarity)ev->amount));
        break;
    case SIM_EVENT_INSCRIBE:
        popup_toast(NULL, "The altar takes the rune", altar_glow_color());
        break;
    case SIM_EVENT_AGE_UP:
        popup_toast("age", TextFormat("You are now %d years old", ev->amount), GLOW);
        break;
    case SIM_EVENT_DREAD: {
        const char *txt = sim_event_mine(s, ev) ? dread_line((DreadEvent)ev->amount) : NULL;
        if (txt) popup_banner(POPUP_URGENT, NULL, txt, NULL, ev->amount == DREAD_EVENT_SHAKEN ? GLOW : WARN);
        break;
    }
    case SIM_EVENT_GUARDS_RISE:
        popup_banner(POPUP_URGENT, NULL, "The crypt's guardians rise", NULL, WARN);
        break;
    case SIM_EVENT_PORTAL_OPEN:
        popup_banner(POPUP_WAITS, NULL, "The way out is open", NULL, GLOW);
        break;
    case SIM_EVENT_ENCOUNTER:
        popup_toast("ground", elite ? "An elite hunting pack awakens" : "A hunting pack stirs", elite ? WARN : UI_GOLD);
        break;
    case SIM_EVENT_ENCOUNTER_CLEARED:
        popup_toast("cleared", elite ? "Elite ground cleared: bonus rune" : "Hunting ground cleared: bonus gold", GLOW);
        break;
    case SIM_EVENT_HEAL:
        if (sim_event_mine(s, ev) && (ev->flags & SIM_EVENT_FLAG_REVIVED)) popup_toast(NULL, "A companion raised you", GLOW);
        break;
    case SIM_EVENT_SIGIL:
        popup_banner(POPUP_WAITS, "Lord Sigil recovered", TextFormat("%d of 3", ev->amount), NULL, GREAT);
        break;
    case SIM_EVENT_VICTORY:
        popup_banner(POPUP_URGENT, NULL, ev->amount == MOB_WATER_SNAKE ? "THE DROWNED WYRM IS SLAIN"
                                       : ev->amount == MOB_ELDER_TROLL ? "THE ELDER TROLL FALLS" : "THE HOLLOW KING FALLS",
                     ev->amount == MOB_ELDER_TROLL ? "The wood is yours" : NULL, GREAT);
        break;
    case SIM_EVENT_WORLD_STAGE: {
        char head[32];
        const u32 stage = (u32)PG_CLAMP(ev->amount, 0, (i32)WORLD_STAGE_MAX);
        snprintf(head, sizeof head, "World stage %u", (unsigned)stage);
        popup_banner(POPUP_WAITS, head, world_stage_name(stage), ladder_stage_omen(stage), GREAT);
        break;
    }
    case SIM_EVENT_SCAR:
        popup_toast(NULL, scar_banner((u32)ev->amount), scar_color((u32)ev->amount, true));
        break;
    case SIM_EVENT_BOUNTY:   /* the new one shows itself (draw_hud) */
        if (ev->flags) popup_toast("bounty", TextFormat("Bounty complete: +%u gold", (unsigned)ev->flags), UI_GOLD);
        break;
    case SIM_EVENT_PERK:
        popup_toast(NULL, TextFormat("Perk gained: %s", perk_name((PerkId)ev->amount)), GLOW);
        break;
    case SIM_EVENT_SPELL_LEARNED:
        spell_learned(s, ev);
        break;
    case SIM_EVENT_CAMP:
        popup_toast(NULL, TextFormat("Camp upgraded: %s", camp_upgrade_name((u32)(ev->amount & 0xFF))), GLOW);
        break;
    case SIM_EVENT_FORGE:
        popup_toast(NULL, TextFormat("Forged %s", sim_spell_name(s, (SpellId)ev->amount)), GREAT);
        break;
    case SIM_EVENT_WORLD_EVENT:
        popup_toast(NULL, ev->amount == 0 ? "A wandering elite pack approaches"
                        : ev->amount == 1 ? "Cultists raid the altar" : "Corruption surges through the land", WARN);
        break;
    case SIM_EVENT_BOSS_PHASE:
        boss_phase(ev);
        break;
    default:
        break;
    }
}

void hud_notices(const SimState *s, const char *status)
{
    static EventCursor cursor;
    for (const SimEvent *ev; (ev = popup_next_event(s, &cursor)) != NULL;) notice(s, ev);

    static char told[160];
    if (!status) status = "";
    if (strncmp(told, status, sizeof told - 1) == 0) return;
    snprintf(told, sizeof told, "%s", status);
    if (told[0]) popup_toast("status", told, PLAIN);
}
