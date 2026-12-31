/* spell_pages.c - torn pages, whole pages and the choice of three (spell_pages.h). */
#include "sim_internal.h"
#include "ladder.h"
#include "spell_pages.h"
#include "tuning.h"

#include <string.h>

/* Scraps for each page bound from scraps. Early elites are few and late ones
 * come in packs, so the steps grow faster than the time between pages does. */
static const u8 PAGE_COST[] = { 2, 7, 12, 20, 30, 42, 56, 72, 90 };

static u32 unknown_spells(const PlayerState *ps, u8 out[SPELL_COUNT])
{
    u32 n = 0;
    for (u32 id = SPELL_NONE + 1; id < SPELL_COUNT; ++id)
        if (!(ps->known_spells & SPELL_KNOWN_BIT(id))) out[n++] = (u8)id;
    return n;
}

/* Is there a spell left that no page in hand will teach? */
static bool more_to_learn(const PlayerState *ps)
{
    u8 unknown[SPELL_COUNT];
    return unknown_spells(ps, unknown) > ps->pages_waiting;
}

u32 spell_page_cost(const PlayerState *ps)
{
    return more_to_learn(ps) ? PAGE_COST[PG_MIN(ps->pages_bound, ARRAY_COUNT(PAGE_COST) - 1u)] : 0;
}

bool spell_offer_open(const PlayerState *ps) { return ps->spell_options[0] != SPELL_NONE; }

static void open_offer(SimState *sim)
{
    PlayerState *ps = &sim->player;
    if (ps->pages_waiting == 0 || spell_offer_open(ps)) return;
    u8 unknown[SPELL_COUNT];
    u32 n = unknown_spells(ps, unknown);
    Rng r;
    rng_seed(&r, rng_derive_seed(sim->seed, "spell-pages") ^ ((u64)ps->known_spells * 0x9E3779B97F4A7C15ull), sim->active_player + 17u);
    for (u32 i = 0; i < SPELL_OFFER && n > 0; ++i) {
        u32 pick = (u32)rng_range(&r, 0, (i32)n - 1);
        ps->spell_options[i] = unknown[pick];
        unknown[pick] = unknown[--n];
    }
}

void sim_find_page(SimState *sim, Vec3fx at)
{
    PlayerState *ps = &sim->player;
    if (!more_to_learn(ps)) return;
    ps->pages_waiting++;
    ps->spell_pages++;
    if (!more_to_learn(ps)) ps->page_scraps = 0;
    open_offer(sim);
    sim_push_event_flags(sim, SIM_EVENT_SPELL_PAGE, at, (i32)ps->pages_waiting, 0);
}

void sim_find_scraps(SimState *sim, Vec3fx at, u32 scraps)
{
    PlayerState *ps = &sim->player;
    u32 cost = spell_page_cost(ps);
    if (cost == 0 || scraps == 0) return;
    ps->page_scraps = (u16)(ps->page_scraps + scraps);
    if (ps->page_scraps < cost) {
        sim_push_event_flags(sim, SIM_EVENT_SPELL_PAGE, at, ps->page_scraps, (u16)cost);
        return;
    }
    ps->page_scraps = (u16)(ps->page_scraps - cost);
    ps->pages_bound++;
    sim_find_page(sim, at);
}

void sim_pages_on_kill(SimState *sim, const Entity *mob)
{
    const MobKind kind = (MobKind)mob->mob_kind;
    if (mob_def(kind)->boss) {
        if (ladder_tier_of(kind) == (int)sim->world_stage) sim_find_page(sim, mob->pos);
        else sim_find_scraps(sim, mob->pos, SCRAPS_BOSS);
    } else if (mob->elite) {
        sim_find_scraps(sim, mob->pos, mob->elite == ELITE_RARE ? SCRAPS_RARE : SCRAPS_CHAMPION);
    } else if (kind == MOB_TROLL && rng_range(&sim->rng, 0, 99) < (i32)TUNE_TROLL_PAGE_PERCENT) {
        sim_find_scraps(sim, mob->pos, SCRAPS_TROLL);
    }
}

/* CMD_CHOOSE_SPELL. The spell goes into the first empty loadout slot, if any;
 * otherwise the altar can swap it in (CMD_ALTAR_LEARN). */
void sim_choose_spell(SimState *sim, u32 choice)
{
    PlayerState *ps = &sim->player;
    if (choice >= SPELL_OFFER || ps->spell_options[choice] == SPELL_NONE) return;
    const SpellId pick = (SpellId)ps->spell_options[choice];
    ps->known_spells |= SPELL_KNOWN_BIT(pick);
    ps->pages_waiting--;
    memset(ps->spell_options, 0, sizeof ps->spell_options);
    for (u32 s = 0; s < PLAYER_SPELL_SLOTS; ++s) {
        if (ps->slot_spell[s] != SPELL_NONE) continue;
        ps->slot_spell[s] = (u16)pick;
        break;
    }
    sim_push_event(sim, SIM_EVENT_SPELL_LEARNED, sim_player(sim)->pos, (i32)pick);
    open_offer(sim);
}
