/* altar_preview.c - renders the altar panel (the spell circle) in a few
 * set states and saves screenshots, to check the puzzle UI without playing.
 *
 * Not part of the game. Built with the game (target altar_preview); run from
 * the build output folder so it finds assets/:
 *   build\Release\altar_preview.exe <output folder>
 * Writes altar_empty.png, altar_carry.png, altar_carry_bad.png, altar_full.png
 * altar_anim_NN.png (frames of the scrying mirror, for a GIF) and
 * altar_debug.png (a debug run: endless pouch, a fully filled circle).
 */
#include "../src/sim/sim.h"
#include "../src/sim/altar.h"
#include "../src/sim/age.h"
#include "../src/world/world.h"
#include "../src/ui/ui.h"
#include "../src/ui/altar_ui.h"

#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SpellRune rune(SpellRuneKind kind, Rarity rarity, u16 power) { return (SpellRune){ (u8)kind, (u8)rarity, power, 0 }; }

static void frame(const UiArt *art, const SimState *sim)
{
    BeginDrawing();
    ClearBackground((Color){ 14, 13, 17, 255 });
    ui_altar_panel(art, sim);
    ui_cursor(art);
    EndDrawing();
}

static void shot(const UiArt *art, const SimState *sim, const char *dir, const char *name, int frames)
{
    for (int i = 0; i < frames; ++i) frame(art, sim);
    TakeScreenshot(TextFormat("%s/%s", dir, name));
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(1280, 720, "altar preview");
    SetTargetFPS(60);
    UiArt art;
    ui_art_load(&art);

    SimState *sim = malloc(sizeof *sim);
    sim_init(sim, 7);
    Altar a;
    altar_in_cell(sim->world_seed, 0, 0, &a);
    Entity *p = &sim->entities[sim->player.entity_index];
    p->pos = v3fx(a.x + FX_INT(2), world_height(sim->world_seed, a.x + FX_INT(2), a.z), a.z);
    sim->tick = 16u * AGE_TICKS_PER_YEAR;   /* old enough for every ring */
    sim->player.gold = 4000;
    sim->player.slot_spell[2] = SPELL_LIGHTNING_STRIKE;

    PlayerState *ps = &sim->player;
    const SpellRuneKind pouch[] = {
        SRUNE_EMBER_SIGIL, SRUNE_CHAIN, SRUNE_FOCUS_STONE, SRUNE_DETONATE, SRUNE_PYRE, SRUNE_SPLINTER,
        SRUNE_FORCE_STONE, SRUNE_FLOW_STONE, SRUNE_RIME_SIGIL, SRUNE_AMBUSH, SRUNE_RAISE_FALLEN, SRUNE_HASTE,
        SRUNE_STORM_SIGIL, SRUNE_DEEP_FREEZE, SRUNE_STORMCALL, SRUNE_SHADOWSTEP,
    };
    for (int i = 0; i < SPELLCRAFT_POUCH_SIZE; ++i)
        ps->rune_pouch[i] = rune(pouch[i], i % 5 == 0 ? RARITY_VIOLET : i % 3 == 0 ? RARITY_BLUE : RARITY_GREEN, (u16)(90 + i * 4));

    /* 1: an empty circle on Grave Bolt */
    ps->altar_spell = 0;
    SetMousePosition(400, 650);
    shot(&art, sim, dir, "altar_empty.png", 20);

    /* 2: carrying a Focus Stone (green) over Ring I where it fits, then Splinter where it does not */
    ui_altar_debug_hold(2, false);
    Vector2 at = ui_altar_slot_point(1);
    SetMousePosition((int)at.x, (int)at.y);
    shot(&art, sim, dir, "altar_carry.png", 30);
    ps->rune_pouch[5].rarity = RARITY_GREEN;
    ui_altar_debug_hold(5, false);
    shot(&art, sim, dir, "altar_carry_bad.png", 30);
    ui_altar_debug_hold(-1, false);

    /* 3: a built circle: Ember core, Ring I closed, Ring II and III growing */
    SpellRune *c = ps->spell_runes[0];
    c[0] = rune(SRUNE_EMBER_SIGIL, RARITY_BLUE, 120);
    c[1] = rune(SRUNE_FORCE_STONE, RARITY_VIOLET, 110);
    c[2] = rune(SRUNE_SPLINTER, RARITY_BLUE, 100);
    c[3] = rune(SRUNE_FOCUS_STONE, RARITY_VIOLET, 100);
    c[4] = rune(SRUNE_DETONATE, RARITY_VIOLET, 130);
    c[5] = rune(SRUNE_CHAIN, RARITY_VIOLET, 100);
    c[7] = rune(SRUNE_PYRE, RARITY_BLUE, 100);
    c[8] = rune(SRUNE_AMBUSH, RARITY_VIOLET, 100);
    c[10] = rune(SRUNE_STORMCALL, RARITY_VIOLET, 100);
    SetMousePosition(1200, 700);
    shot(&art, sim, dir, "altar_full.png", 40);

    /* 4: the mirror over time */
    for (int i = 0; i < 48; ++i) {
        frame(&art, sim);
        frame(&art, sim);
        frame(&art, sim);
        frame(&art, sim);
        TakeScreenshot(TextFormat("%s/altar_anim_%02d.png", dir, i));
    }

    /* 4b: the spellbook, with some spells learned and some still unknown */
    ps->known_spells = SPELL_KNOWN_START | SPELL_KNOWN_BIT(SPELL_UMBRAL_RIFT) | SPELL_KNOWN_BIT(SPELL_HOLLOW_MAW)
                     | SPELL_KNOWN_BIT(SPELL_SOUL_SIPHON) | SPELL_KNOWN_BIT(SPELL_LIGHTNING_STRIKE);
    ui_altar_debug_book(true);
    SetMousePosition(1200, 700);
    shot(&art, sim, dir, "altar_book.png", 30);
    ui_altar_debug_book(false);

    /* 4c: the mirror for each new spell, three moments of its loop */
    {
        const SpellId fresh[] = { SPELL_UMBRAL_RIFT, SPELL_RIME_NOVA, SPELL_HOLLOW_MAW, SPELL_SOUL_SIPHON, SPELL_EMBER_MANTLE, SPELL_STORM_TOTEM };
        memset(ps->spell_runes[1], 0, sizeof ps->spell_runes[1]);
        for (int k = 0; k < 6; ++k) {
            ps->slot_spell[1] = fresh[k];
            ps->altar_spell = 1;
            for (int i = 0; i < 192; ++i) {   /* one loop of the mirror, 3.2 s */
                frame(&art, sim);
                if (i % 8 == 0) TakeScreenshot(TextFormat("%s/mirror_%d_%02d.png", dir, k, i / 8));
            }
        }
    }

    /* 5: a debug run: young, far from the altar, every circle fillable */
    sim_init(sim, 7);
    sim_enable_debug(sim);
    ps->altar_spell = 2;
    sim_step(sim, &(SimInput){ .command = CMD_ALTAR_SPELL, .command_arg = 2 });
    sim_step(sim, &(SimInput){ .command = CMD_DEBUG, .command_arg = cmd_debug_arg(DEBUG_OP_FILL, RARITY_GREEN << 1) });
    SetMousePosition(1200, 700);
    shot(&art, sim, dir, "altar_debug.png", 40);

    free(sim);
    ui_art_unload(&art);
    CloseWindow();
    return 0;
}
