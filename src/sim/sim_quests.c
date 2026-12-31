/* sim_quests.c - moves the quests of the book (quest_book.h) along.
 *
 * Nothing in here knows a single quest. Most goals are counted from the
 * events the tick left behind, so nothing else in the sim has to know that
 * quests exist. Where the mage is and how old they are is looked at twice a
 * second. A quest works through its goals one after the other; only what
 * happens while a goal is the current one counts.
 */
#include "sim_internal.h"
#include "ladder.h"
#include "altar.h"
#include "tuning.h"
#include "village.h"
#include "../world/world.h"
#include "../world/sites.h"

#define LOOK_TICKS     30u
#define SITE_EDGE      FX_INT(6)     /* this close to a site's footprint is there */
#define NEAR_PUZZLE    FX_INT(26)
#define SPOT_SHIFT     (FX_SHIFT + 7)   /* lands without a cell of their own: every 128 m is a new spot */

void sim_init_quests(SimState *sim)
{
    sim->quests.book_hash = quest_book()->hash;
}

static void push(SimState *sim, u32 quest, QuestEvent what)
{
    sim_push_event_flags(sim, SIM_EVENT_QUEST, sim_player(sim)->pos, (i32)quest, (u16)what);
}

/* ----------------------------------------------------- starting, finishing */

static void start(SimState *sim, u32 quest)
{
    sim->quests.quest[quest] = (QuestProgress){ .status = QUEST_ACTIVE };
    push(sim, quest, QUEST_EVENT_STARTED);
}

bool sim_quest_start(SimState *sim, u32 quest)
{
    if (quest >= quest_book()->quest_count || sim->quests.quest[quest].status != QUEST_WAITING) return false;
    start(sim, quest);
    return true;
}

/* Rewards lie in a half ring around the mage. */
static Vec3fx reward_spot(const SimState *sim, u32 k)
{
    const Entity *mage = sim_player(sim);
    Vec3fx at = v3fx_add(mage->pos, v3fx_scale(sim_forward((Angle)(mage->yaw + k * (ANGLE_FULL_TURN / 7))), FX_INT(2)));
    at.y = sim_floor_at(sim, at);
    return at;
}

static void pay(SimState *sim, const QuestDef *q)
{
    u32 k = 0;
    if (q->gold) sim_share_gold(sim, sim_player(sim)->pos, q->gold);
    for (u32 i = 0; i < q->items; ++i)  sim_drop_loot_min(sim, reward_spot(sim, k++), 100, (Rarity)q->item_rarity);
    for (u32 i = 0; i < q->runes; ++i)  sim_drop_spell_rune(sim, reward_spot(sim, k++), 100);
    for (u32 i = 0; i < q->relics; ++i) sim_drop_relic(sim, reward_spot(sim, k++));
}

static void advance(SimState *sim, u32 quest, u32 by)
{
    const QuestDef *q = &quest_book()->quests[quest];
    QuestProgress *p = &sim->quests.quest[quest];
    u32 wanted = q->goals[p->step].count;
    p->count = (u16)PG_MIN((u32)p->count + by, wanted);
    if (p->count < wanted) return;

    if (q->goals[p->step].verb == QUEST_TALK) {   /* what they said is shown with the talk */
        sim->quests.said = (u16)((quest << 8) | p->step);
        sim->quests.said_tick = sim->tick;
    }
    if (p->step + 1u < q->goal_count) {
        *p = (QuestProgress){ .status = QUEST_ACTIVE, .step = (u8)(p->step + 1u) };
        push(sim, quest, QUEST_EVENT_STEP);
        return;
    }
    p->status = QUEST_DONE;
    push(sim, quest, QUEST_EVENT_DONE);
    pay(sim, q);
}

/* ------------------------------------------------------------------ events */

/* How much one event is worth to a goal. */
static u32 event_worth(const QuestGoal *g, const SimEvent *ev)
{
    switch ((QuestVerb)g->verb) {
    case QUEST_KILL:
        if (ev->type != SIM_EVENT_MOB_DEATH || ev->amount == MOB_SKELETON) return 0;   /* the mage's own dead */
        if (g->subject == QUEST_PREY_BOSS) return mob_def((MobKind)ev->amount)->boss ? 1 : 0;
        return g->subject == QUEST_PREY_ANY || g->subject == ev->amount;
    case QUEST_SOLVE:
        return ev->type == SIM_EVENT_PUZZLE && (ev->flags & 0xFFu) == PUZZLE_EVENT_SOLVED
            && (g->subject == PUZZLE_NONE || g->subject == ev->amount);
    case QUEST_CLEAR:
        return ev->type == SIM_EVENT_ENCOUNTER_CLEARED && (g->subject == 0 || g->subject == ev->amount);
    case QUEST_CRAFT:
        return ev->type == (g->subject == QUEST_CRAFT_SPELL ? SIM_EVENT_FORGE : SIM_EVENT_INSCRIBE);
    case QUEST_EARN:
        return ev->type == SIM_EVENT_GOLD && ev->amount > 0 ? (u32)ev->amount : 0;
    case QUEST_TALK:
        if (ev->type != SIM_EVENT_VILLAGE_SPEAK) return 0;
        return g->subject == QUEST_TALK_ANY || g->subject == ev->amount || (g->subject == VILLAGE_ELDEST && (ev->flags & 1u));
    case QUEST_VISIT:
    case QUEST_REACH:
    case QUEST_VERB_COUNT:
        break;
    }
    return 0;
}

/* -------------------------------------------------------- where and how old */

/* Is the mage in such a land now? The spot tells two of them apart. */
static bool in_site(const SimState *sim, Vec3fx at, u8 kind, i32 *spot_x, i32 *spot_z)
{
    i32 cx = world_site_cell(at.x), cz = world_site_cell(at.z);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site s = world_site(sim->world_seed, cx + dx, cz + dz);
            if (s.kind != kind || v3fx_length_xz(v3fx(at.x - s.x, 0, at.z - s.z)) > s.radius + SITE_EDGE) continue;
            *spot_x = cx + dx;
            *spot_z = cz + dz;
            return true;
        }
    return false;
}

static bool in_corruption(const SimState *sim, Vec3fx at, Corruption kind)
{
    CorruptionSample c = world_corruption(sim->world_seed, at.x, at.z);
    return c.kind == kind && c.strength >= TUNE_CORRUPT_PACK_STRENGTH;
}

/* Is the active mage there? */
static bool in_land(const SimState *sim, QuestLand land, i32 *spot_x, i32 *spot_z)
{
    Vec3fx at = sim_player(sim)->pos;
    if (sim->dungeon.active) {
        *spot_x = sim->dungeon.cell_x;
        *spot_z = sim->dungeon.cell_z;
        return land == QUEST_LAND_DUNGEON;
    }
    *spot_x = at.x >> SPOT_SHIFT;
    *spot_z = at.z >> SPOT_SHIFT;
    switch (land) {
    case QUEST_LAND_RUIN:     return in_site(sim, at, SITE_RUIN, spot_x, spot_z);
    case QUEST_LAND_CASTLE:   return in_site(sim, at, SITE_CASTLE, spot_x, spot_z);
    case QUEST_LAND_CRYPT:    return in_site(sim, at, SITE_CRYPT, spot_x, spot_z);
    case QUEST_LAND_VILLAGE:  return in_site(sim, at, SITE_VILLAGE, spot_x, spot_z);
    case QUEST_LAND_TOWN:     return in_site(sim, at, SITE_TOWN, spot_x, spot_z);
    case QUEST_LAND_MOOR:     return world_biome(sim->world_seed, at.x, at.z) == WORLD_BIOME_MOOR;
    case QUEST_LAND_GROVE:    return world_biome(sim->world_seed, at.x, at.z) == WORLD_BIOME_GROVE;
    case QUEST_LAND_THICKET:  return world_biome(sim->world_seed, at.x, at.z) == WORLD_BIOME_THICKET;
    case QUEST_LAND_WOODLAND: return world_biome(sim->world_seed, at.x, at.z) == WORLD_BIOME_WOODLAND;
    case QUEST_LAND_BLIGHT:   return in_corruption(sim, at, CORRUPTION_BLIGHT);
    case QUEST_LAND_HEX:      return in_corruption(sim, at, CORRUPTION_HEX);
    case QUEST_LAND_CAMP:     return sim_player_at_camp(sim);
    case QUEST_LAND_ALTAR: {
        Altar a;
        if (!altar_within(sim->world_seed, at.x, at.z, ALTAR_REACH, &a)) return false;
        *spot_x = a.x;
        *spot_z = a.z;
        return true;
    }
    case QUEST_LAND_DUNGEON:
    case QUEST_LAND_COUNT:    break;
    }
    return false;
}

/* Is any mage still standing there? Then that mage is the active one. */
static bool party_in_land(SimState *sim, QuestLand land, i32 *spot_x, i32 *spot_z)
{
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        sim_select_player(sim, seat);
        if (sim_player_alive(sim) && in_land(sim, land, spot_x, spot_z)) return true;
    }
    return false;
}

static void look_at_goal(SimState *sim, u32 quest)
{
    QuestProgress *p = &sim->quests.quest[quest];
    const QuestGoal *g = &quest_book()->quests[quest].goals[p->step];
    if (g->verb == QUEST_REACH) {
        u32 have = g->subject == QUEST_MARK_AGE ? age_from_ticks(sim->tick).years : sim->world_stage;
        if (have > p->count) advance(sim, quest, have - p->count);
    } else if (g->verb == QUEST_VISIT) {
        i32 x, z;
        if (!party_in_land(sim, (QuestLand)g->subject, &x, &z)) return;
        if (p->marked && p->mark_x == x && p->mark_z == z) return;   /* still the same one */
        p->marked = 1;
        p->mark_x = x;
        p->mark_z = z;
        advance(sim, quest, 1);
    }
}

/* Everything but who hands it out. */
static bool may_start(const SimState *sim, const QuestDef *q)
{
    for (u32 k = 0; k < q->after_count; ++k)
        if (sim->quests.quest[q->after[k]].status != QUEST_DONE) return false;
    if (age_from_ticks(sim->tick).years < q->min_age || sim->world_stage < q->min_stage) return false;
    if (q->near_puzzle == QUEST_NEAR_NONE) return true;
    const PuzzleState *z = &sim->puzzle;
    if (z->site.kind == PUZZLE_NONE || z->solved || (q->near_puzzle != PUZZLE_NONE && q->near_puzzle != z->site.kind)) return false;
    return sim_party_distance(sim, v3fx(z->site.x, 0, z->site.z)) <= NEAR_PUZZLE;
}

int sim_quest_offered(const SimState *sim)
{
    const QuestBook *book = quest_book();
    for (u32 i = 0; i < book->quest_count; ++i)
        if (book->quests[i].by_hand && sim->quests.quest[i].status == QUEST_WAITING && may_start(sim, &book->quests[i])) return (int)i;
    return -1;
}

int sim_quest_offered_by(const SimState *sim, u32 job, bool eldest)
{
    const QuestBook *book = quest_book();
    for (u32 i = 0; i < book->quest_count; ++i) {
        const QuestDef *q = &book->quests[i];
        if (q->by_villager == QUEST_BY_NOBODY || q->by_hand || sim->quests.quest[i].status != QUEST_WAITING) continue;
        if ((q->by_villager == VILLAGE_ELDEST ? eldest : q->by_villager == job) && may_start(sim, q)) return (int)i;
    }
    return -1;
}

/* -------------------------------------------------------------------- tick */

void sim_update_quests(SimState *sim, u32 first_event)
{
    const QuestBook *book = quest_book();
    QuestLog *log = &sim->quests;
    if (!sim_party_alive(sim)) return;
    u32 last_event = sim->event_count;   /* what quests push themselves is not counted */
    if (last_event - first_event > SIM_MAX_EVENTS / 2) first_event = last_event - SIM_MAX_EVENTS / 2;
    u32 elites = sim->player.elites_slain - log->elites_seen;
    log->elites_seen = sim->player.elites_slain;
    bool look = sim->tick % LOOK_TICKS == 0;

    for (u32 i = 0; i < book->quest_count; ++i) {
        QuestProgress *p = &log->quest[i];
        bool by_hand = book->quests[i].by_hand || book->quests[i].by_villager != QUEST_BY_NOBODY;
        if (p->status == QUEST_WAITING && look && !by_hand && may_start(sim, &book->quests[i])) { start(sim, i); continue; }
        if (p->status != QUEST_ACTIVE) continue;
        const QuestGoal *g = &book->quests[i].goals[p->step];
        u32 worth = g->verb == QUEST_KILL && g->subject == QUEST_PREY_ELITE ? elites : 0;
        for (u32 k = first_event; k != last_event; ++k) worth += event_worth(g, &sim->events[k % SIM_MAX_EVENTS]);
        if (worth) advance(sim, i, worth);
        else if (look) look_at_goal(sim, i);
    }
}
