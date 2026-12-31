#include "village.h"
#include "sim_internal.h"
#include "age.h"
#include "tuning.h"
#include "../world/world.h"

#include <stdlib.h>
#include <string.h>

/* ----------------------------------------------------------------- tuning */

#define SECONDS(s)        ((u32)((s) * SIM_TICK_RATE))
#define THINK_TICKS       30u                    /* an idle villager decides this often */
#define VILLAGERS         21u                    /* at most, if there are beds */
#define TOWNSPEOPLE       44u
#define ABSENCE_TICKS     SECONDS(60)            /* away longer than this: time has passed */
#define ADULT_AGE         15u

#define WALK_SPEED        (FX_RATIO(15, 10) / SIM_TICK_RATE)
#define CHILD_SPEED       (FX_RATIO(26, 10) / SIM_TICK_RATE)
#define FLIGHT_SPEED      (FX_RATIO(42, 10) / SIM_TICK_RATE)
#define TURN_SPEED        1100                   /* binary angle per tick: about 6 degrees */
#define ELBOW_ROOM        FX_RATIO(75, 100)
#define TALK_DISTANCE     FX_RATIO(55, 100)      /* each from the middle between the two */
#define WALK_PATIENCE     SECONDS(75)
#define POLITE_TICKS      SECONDS(30)            /* on the way longer than this they push through */

#define SIGHT             FX_INT(16)             /* monsters this close frighten */
#define CALM_TICKS        SECONDS(9)             /* after the last one was seen */
#define RESCUE_RADIUS     FX_INT(45)             /* kills this close to the village count for it */
#define SPELL_HEARD       FX_INT(22)             /* a spell cast this close is seen */
#define SCOLD_TICKS       SECONDS(12)            /* one telling-off in a while is enough */
#define BARK_TICKS        SECONDS(4)

#define PANTRY_MAX        40                     /* meals a household keeps */
#define TOOL_USES         10                     /* a new tool lasts this many working spells */
#define ROOF_DAYS         5                      /* a plank keeps the rain out this long */
#define CLOTH_DAYS        4
#define CURE_DAYS         3
#define WAGE              4                      /* the chest pays the watch, the priest, the librarian per spell */
#define WASHER_PAY        1                      /* per bucket */
#define TRADE_HOUR        12u                    /* merchants carry goods between settlements */
#define TRADE_RANGE       FX_INT(1400)           /* as far as a cart goes in a day */
#define WILD_RANGE        FX_INT(110)            /* monsters this close to the settlement make the woods wild */
#define WILD_KILL         7                      /* each one slain there tames them by this much */
#define WILD_SHY          55                     /* from here on woodcutters, herbalists and farmers stay home now and then */

#define FEAST_TICKS       SECONDS(70)
#define ERRAND_NEAR       FX_INT(150)            /* hunt errands: kills this close to the settlement */
#define ERRAND_REACH      FX_INT(6)              /* lost errands: this close to the site's footprint is there */

/* How fast needs grow, per half second, out of VILLAGE_NEED_MAX. */
static const i16 NEED_GROWTH[NEED_COUNT] = { 3, 2, 4, 5 };

/* ---------------------------------------------------------------- helpers */

static const VillagePlan *plan_of(const SimState *sim, const VillageState *v) { return village_plan(sim->world_seed, &v->site); }

Vec3fx villager_at(const SimState *sim, const Villager *p)
{
    fx y = p->y;
    if (!villager_inside(p) && plots_deck(sim->world_seed, p->x, p->z, &y) == BRIDGE_OFF) y = sim_ground_at(sim, p->x, p->z);
    return v3fx(p->x, y, p->z);
}

static i32 roll(VillageState *v, i32 lo, i32 hi) { return rng_range(&v->rng, lo, hi); }

static void remember(const SimState *sim, VillageState *v, u32 who, MemoryKind kind, u32 other)
{
    Villager *p = &v->who[who];
    if (p->memory[0].kind == kind && p->memory[0].who == other) { p->memory[0].tick = sim->tick; return; }
    for (u32 i = VILLAGE_MEMORIES - 1; i > 0; --i) p->memory[i] = p->memory[i - 1];
    p->memory[0] = (VillageMemory){ (u8)kind, (u8)other, sim->tick };
}

static void tell(const SimState *sim, VillageState *v, NewsKind kind, u32 a, u32 b)
{
    for (u32 i = VILLAGE_NEWS - 1; i > 0; --i) v->news[i] = v->news[i - 1];
    v->news[0] = (VillageNews){ .kind = (u8)kind, .a = (u8)a, .b = (u8)b, .tick = sim->tick, .cell_x = v->site.cell_x, .cell_z = v->site.cell_z };
}

static void bark(const SimState *sim, Villager *p, Bark what)
{
    p->bark = (u8)what;
    p->bark_tick = sim->tick;
}

static void like(VillageState *v, u32 a, u32 b, i32 change)
{
    v->likes[a][b] = (i8)PG_CLAMP(v->likes[a][b] + change, -100, 100);
}

static void think_of_mage(Villager *p, i32 change)
{
    p->regard = (i8)PG_CLAMP(p->regard + change, -100, 100);
}

static void ease(Villager *p, VillageNeed need, i32 by)
{
    p->need[need] = (i16)PG_CLAMP(p->need[need] - by, 0, VILLAGE_NEED_MAX);
}

static bool here(const Villager *p) { return !p->gone; }

bool village_related(const VillageState *v, u32 a, u32 b)
{
    const Villager *p = &v->who[a], *q = &v->who[b];
    if (p->partner == b) return true;
    if (p->parent != VILLAGE_NOBODY && (p->parent == b || v->who[p->parent].partner == b || p->parent == q->parent)) return true;
    return q->parent != VILLAGE_NOBODY && (q->parent == a || v->who[q->parent].partner == a);
}

int village_friend_of(const VillageState *v, u32 who)
{
    int best = -1;
    for (u32 i = 0; i < v->count; ++i)
        if (i != who && here(&v->who[i]) && v->likes[who][i] >= VILLAGE_FRIEND && (best < 0 || v->likes[who][i] > v->likes[who][best])) best = (int)i;
    return best;
}

int village_foe_of(const VillageState *v, u32 who)
{
    int worst = -1;
    for (u32 i = 0; i < v->count; ++i)
        if (i != who && here(&v->who[i]) && v->likes[who][i] <= VILLAGE_FOE && (worst < 0 || v->likes[who][i] < v->likes[who][worst])) worst = (int)i;
    return worst;
}

static u32 foes_of(const VillageState *v, u32 who)
{
    u32 n = 0;
    for (u32 i = 0; i < v->count; ++i) n += i != who && here(&v->who[i]) && v->likes[who][i] <= VILLAGE_FOE;
    return n;
}

u32 villager_age(const SimState *sim, const Villager *p)
{
    return p->age_at_start + age_years_lived(sim->tick);
}

bool village_is_eldest(const VillageState *v, u32 who)
{
    for (u32 i = 0; i < v->count; ++i)
        if (here(&v->who[i]) && (v->who[i].age_at_start > v->who[who].age_at_start || (v->who[i].age_at_start == v->who[who].age_at_start && i < who))) return false;
    return here(&v->who[who]);
}

static bool single(const Villager *p) { return p->partner == VILLAGE_NOBODY && p->age_at_start >= 18 && here(p); }

/* ---------------------------------------------------------------- economy
 *
 * A household keeps one purse, one pantry, one woodpile: the books are
 * kept by its head. Children belong to their parent's household, a couple
 * to the first of the two. */
u32 village_household(const VillageState *v, u32 who)
{
    for (int depth = 0; depth < 4; ++depth) {
        const Villager *p = &v->who[who];
        if (p->job == JOB_CHILD && p->parent != VILLAGE_NOBODY) { who = p->parent; continue; }
        if (p->partner != VILLAGE_NOBODY && p->partner < who && !v->who[p->partner].gone) { who = p->partner; continue; }
        break;
    }
    return who;
}

static Villager *books_of(VillageState *v, u32 who) { return &v->who[village_household(v, who)]; }

static u32 household_size(const VillageState *v, u32 head)
{
    u32 n = 0;
    for (u32 i = 0; i < v->count; ++i) n += !v->who[i].gone && village_household(v, i) == head;
    return n;
}

static bool household_frail(const VillageState *v, u32 head)
{
    for (u32 i = 0; i < v->count; ++i)
        if (!v->who[i].gone && village_household(v, i) == head && (v->who[i].age_at_start < 6 || v->who[i].age_at_start >= 60)) return true;
    return false;
}

/* What each trade brings to market, and what it takes from it. */
static Good made_by(VillageJob job)
{
    switch (job) {
    case JOB_FARMER:     return GOOD_GRAIN;
    case JOB_WOODCUTTER: return GOOD_WOOD;
    case JOB_HERBALIST:  return GOOD_HERBS;
    case JOB_CARPENTER:  return GOOD_PLANKS;
    case JOB_SMITH:      return GOOD_TOOLS;
    case JOB_WEAVER:     return GOOD_CLOTH;
    case JOB_INNKEEPER:  return GOOD_ALE;
    default:             return GOOD_COUNT;
    }
}

static bool needs_tool(VillageJob job) { return made_by(job) != GOOD_COUNT && job != JOB_INNKEEPER; }

static Carry carried(Good g)
{
    static const u8 CARRY_OF[GOOD_COUNT] = {
        [GOOD_GRAIN] = CARRY_GRAIN, [GOOD_WOOD] = CARRY_WOOD, [GOOD_PLANKS] = CARRY_PLANKS, [GOOD_TOOLS] = CARRY_TOOLS,
        [GOOD_HERBS] = CARRY_HERBS, [GOOD_CLOTH] = CARRY_CLOTH, [GOOD_ALE] = CARRY_MUG,
        [GOOD_IRON] = CARRY_TOOLS, [GOOD_PELTS] = CARRY_BUNDLE,
    };
    return (Carry)CARRY_OF[g];
}

/* Where a good is bought and sold: the stall, the yard, the anvil, the
 * counter; the green when the settlement has no such place. */
static u32 market_place_of(const VillagePlan *plan, Good g, u32 who)
{
    static const u8 WHERE[GOOD_COUNT][3] = {
        [GOOD_GRAIN]  = { PLACE_STALL, PLACE_COUNTER, PLACE_GREEN },
        [GOOD_WOOD]   = { PLACE_YARD, PLACE_STALL, PLACE_GREEN },
        [GOOD_PLANKS] = { PLACE_YARD, PLACE_STALL, PLACE_GREEN },
        [GOOD_TOOLS]  = { PLACE_ANVIL, PLACE_STALL, PLACE_GREEN },
        [GOOD_HERBS]  = { PLACE_STALL, PLACE_ALTAR, PLACE_GREEN },
        [GOOD_CLOTH]  = { PLACE_STALL, PLACE_GREEN, PLACE_WELL },
        [GOOD_ALE]    = { PLACE_COUNTER, PLACE_STALL, PLACE_GREEN },
        [GOOD_IRON]   = { PLACE_ANVIL, PLACE_STALL, PLACE_GREEN },
        [GOOD_PELTS]  = { PLACE_STALL, PLACE_GREEN, PLACE_WELL },
    };
    for (int k = 0; k < 3; ++k) {
        u32 n = village_places_of(plan, (PlaceKind)WHERE[g][k]);
        if (n) return (u32)village_place_of(plan, (PlaceKind)WHERE[g][k], who % n);
    }
    return 0;
}

/* What a settlement needs a day, from who lives there and how. */
static void demand_of(const VillageState *v, Demand *d)
{
    *d = (Demand){ 0 };
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *p = &v->who[i];
        if (p->gone) continue;
        d->per_day[GOOD_GRAIN] += 1;                    /* about three meals of four a sack */
        d->per_day[GOOD_ALE] += p->quirk == QUIRK_DRINKER ? 2 : p->job == JOB_CHILD ? 0 : 1;
        if (village_household(v, i) == i) {
            d->per_day[GOOD_WOOD] += 1 + (household_size(v, i) > 3);
            d->per_day[GOOD_CLOTH] += 1;
            d->per_day[GOOD_PLANKS] += 1;
            d->per_day[GOOD_HERBS] += household_frail(v, i);
        }
        if (needs_tool((VillageJob)p->job)) d->per_day[GOOD_TOOLS] += 1;
    }
    d->per_day[GOOD_GRAIN] += d->per_day[GOOD_ALE] / 4;   /* the innkeeper brews of it */
    d->per_day[GOOD_WOOD] += d->per_day[GOOD_PLANKS] + d->per_day[GOOD_TOOLS];
    d->per_day[GOOD_IRON] = d->per_day[GOOD_TOOLS] / 4;
    d->per_day[GOOD_PELTS] = d->per_day[GOOD_CLOTH] / 6;
    d->per_day[GOOD_CLOTH] /= 3;
    d->per_day[GOOD_PLANKS] /= 3;
    d->per_day[GOOD_TOOLS] /= 4;
}

/* What a household runs short of first, and how much of it to fetch.
 * GOOD_COUNT: nothing. */
static Good wanted(const VillageState *v, u32 who, i32 *n)
{
    u32 head = village_household(v, who);
    const Villager *h = &v->who[head], *p = &v->who[who];
    u32 size = household_size(v, head);
    *n = 1;
    if (h->pantry < size * 2) { *n = (i32)PG_CLAMP((size * 6 - h->pantry) / MEALS_PER_SACK, 1, 4); return GOOD_GRAIN; }
    if (h->fuel == 0) { *n = 2; return GOOD_WOOD; }
    if (needs_tool((VillageJob)p->job) && p->tool == 0) return GOOD_TOOLS;
    if (h->cure == 0 && household_frail(v, head)) return GOOD_HERBS;
    if (h->roof == 0) return GOOD_PLANKS;
    if (h->cloth == 0) return GOOD_CLOTH;
    return GOOD_COUNT;
}

static void say(const SimState *sim, Villager *p, Deal what, u32 n, i32 price)
{
    p->said = (u8)what;
    p->said_n = (u8)PG_MIN(n, 255u);
    p->said_price = (i16)PG_CLAMP(price, -32000, 32000);
    p->said_tick = sim->tick;
}

/* Whoever sells there answers the buyer. */
static void seller_answers(const SimState *sim, VillageState *v, u32 buyer, u32 n, i32 price)
{
    for (u32 i = 0; i < v->count; ++i) {
        Villager *q = &v->who[i];
        if (i == buyer || q->gone || q->deed != DEED_WORK || !q->there || q->place != v->who[buyer].place) continue;
        say(sim, q, DEAL_PRICE, n, price);
        return;
    }
}

/* What the household gets from what was carried home. */
static void store(VillageState *v, u32 who, Good g, u32 n)
{
    Villager *h = books_of(v, who);
    switch (g) {
    case GOOD_GRAIN:  h->pantry = (u8)PG_MIN(h->pantry + n * MEALS_PER_SACK, (u32)PANTRY_MAX); break;
    case GOOD_WOOD:   h->fuel = (u8)PG_MIN(h->fuel + n * 2u, 12u); break;
    case GOOD_PLANKS: h->roof = (u8)PG_MIN(h->roof + n * ROOF_DAYS, 30u); break;
    case GOOD_TOOLS:  v->who[who].tool = TOOL_USES; break;
    case GOOD_HERBS:  h->cure = (u8)PG_MIN(h->cure + n * CURE_DAYS, 20u); break;
    case GOOD_CLOTH:  h->cloth = (u8)PG_MIN(h->cloth + n * CLOTH_DAYS, 20u); break;
    default: break;
    }
}

/* A new morning: the fire burns, clothes wear, the roof leaks. */
static void household_day(VillageState *v)
{
    for (u32 i = 0; i < v->count; ++i) {
        Villager *h = &v->who[i];
        if (h->gone || village_household(v, i) != i) continue;
        if (h->fuel) h->fuel--;
        if (h->cloth && roll(v, 0, 1) == 0) h->cloth--;
        if (h->roof && roll(v, 0, 2) == 0) h->roof--;
        if (h->cure && household_frail(v, i)) h->cure--;
    }
    market_new_day(&v->market);
}

static void open_books(VillageState *v)
{
    bool town = v->site.kind == SITE_TOWN;
    market_open(&v->market, v->count, town);
    v->wild = (u8)roll(v, 25, 65);
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        p->trade = GOOD_NONE;
        if (needs_tool((VillageJob)p->job)) p->tool = (u8)roll(v, 2, TOOL_USES);
        if (village_household(v, i) != i) continue;
        i32 purse = roll(v, 15, 45);
        p->purse = purse + (town ? 20 : 0) + (p->quirk == QUIRK_MISER ? 30 : 0);
        p->pantry = (u8)(household_size(v, i) * 4u);
        p->fuel = (u8)roll(v, 1, 4);
        p->cloth = (u8)roll(v, 0, CLOTH_DAYS);
        p->roof = (u8)roll(v, 0, ROOF_DAYS);
        p->cure = (u8)roll(v, 0, CURE_DAYS);
    }
}

/* ------------------------------------------------------------------ renown */

static Renown *renown_entry(Villages *all, i32 cx, i32 cz, bool make)
{
    Renown *weakest = &all->renown[0];
    for (u32 i = 0; i < VILLAGE_RENOWNS; ++i) {
        Renown *r = &all->renown[i];
        if (r->used && r->cell_x == cx && r->cell_z == cz) return r;
        if (!r->used || (weakest->used && abs(r->value) < abs(weakest->value))) weakest = r;
    }
    if (!make) return NULL;
    *weakest = (Renown){ cx, cz, 0, 1 };
    return weakest;
}

i32 village_renown(const Villages *all, i32 cell_x, i32 cell_z)
{
    const Renown *r = renown_entry((Villages *)all, cell_x, cell_z, false);
    return PG_CLAMP((r ? r->value : 0) + all->fame, -100, 100);
}

/* What a mage did here is told here, and half of it everywhere. */
static void renown_add(Villages *all, const Site *site, i32 by)
{
    Renown *r = renown_entry(all, site->cell_x, site->cell_z, true);
    r->value = (i16)PG_CLAMP(r->value + by - by / 2, -100, 100);
    all->fame = (i16)PG_CLAMP(all->fame + by / 2, -60, 60);
}

/* ---------------------------------------------------------------- settling */

static u32 add_person(VillageState *v, u32 home, bool female, u32 age, u32 parent)
{
    u32 id = v->count++;
    Villager *p = &v->who[id];
    p->home = (u8)home;
    p->bed = VILLAGE_NOBODY;
    p->room = VILLAGE_NOBODY;
    p->female = female;
    p->age_at_start = (u8)age;
    p->partner = VILLAGE_NOBODY;
    p->parent = (u8)parent;
    p->with = VILLAGE_NOBODY;
    p->wish_who = VILLAGE_NOBODY;
    p->name = (u8)roll(v, 0, 255);
    p->look = (u8)roll(v, 0, 255);
    for (int t = 0; t < TRAIT_COUNT; ++t) p->trait[t] = (u8)roll(v, 0, 255);
    if (parent != VILLAGE_NOBODY)   /* children take after their parents, half and half */
        for (int t = 0; t < TRAIT_COUNT; ++t) p->trait[t] = (u8)((p->trait[t] + v->who[parent].trait[t]) / 2);
    for (int n = 0; n < NEED_COUNT; ++n) p->need[n] = (i16)roll(v, 0, 600);
    return id;
}

/* No two people of the village share a name: the next free one is taken. */
static void settle_names(VillageState *v)
{
    for (u32 i = 1; i < v->count; ++i)
        for (u32 k = 0; k < i; ++k)
            if (v->who[k].female == v->who[i].female && v->who[k].name % VILLAGE_NAMES == v->who[i].name % VILLAGE_NAMES) { v->who[i].name++; k = (u32)-1; }
}

/* The next bed of a home that nobody has yet, then the warm spot by the
 * hearth, or -1. */
static int free_bed(const VillageState *v, const VillagePlan *plan, u32 home)
{
    for (u32 k = 0; k < plan->place_count * 2; ++k) {
        u32 i = k % plan->place_count;
        PlaceKind kind = k < plan->place_count ? PLACE_BED : PLACE_HEARTH;
        if (plan->place[i].kind != kind || plan->place[i].door != home) continue;
        bool taken = false;
        for (u32 q = 0; q < v->count; ++q) taken |= v->who[q].bed == i && here(&v->who[q]);
        if (!taken) return (int)i;
    }
    return -1;
}

/* A family to every house, as many as there are beds. */
static void move_in(VillageState *v, const VillagePlan *plan)
{
    const u32 wanted = v->site.kind == SITE_TOWN ? TOWNSPEOPLE : VILLAGERS;
#define SETTLE(id) do { v->who[id].bed = (u8)bed; bed = free_bed(v, plan, home); } while (0)
    for (u32 round = 0; v->count < wanted && round < 2; ++round)
        for (u32 home = 0; home < plan->house_count && v->count < wanted; ++home) {
            int bed = free_bed(v, plan, home);
            if (bed < 0) continue;
            if (round == 1) {   /* room left: a lodger or a grandparent here and there */
                bool female = roll(v, 0, 1) != 0;   /* one roll per statement: arguments have no order */
                u32 lodger = add_person(v, home, female, (u32)roll(v, 20, 74), VILLAGE_NOBODY);
                SETTLE(lodger);
                continue;
            }
            u32 age = (u32)roll(v, 22, 62);
            bool woman = roll(v, 0, 1) != 0;
            u32 a = add_person(v, home, woman, age, VILLAGE_NOBODY);
            SETTLE(a);
            if (roll(v, 0, 99) >= 80 || v->count >= wanted || bed < 0) continue;
            u32 b = add_person(v, home, !woman, (u32)PG_MAX((i32)age + roll(v, -5, 5), 19), VILLAGE_NOBODY);
            SETTLE(b);
            v->who[a].partner = (u8)b;
            v->who[b].partner = (u8)a;
            i32 children = roll(v, 0, 3);
            for (i32 c = 0; c < children && v->count < wanted && bed >= 0; ++c) {
                i32 oldest = PG_MIN((i32)PG_MIN(v->who[a].age_at_start, v->who[b].age_at_start) - 18, 14);
                if (oldest < 5) break;
                bool girl = roll(v, 0, 1) != 0;
                u32 child = add_person(v, home, girl, (u32)roll(v, 5, oldest), a);
                SETTLE(child);
            }
        }
#undef SETTLE
    settle_names(v);
}

/* Where a trade is done. */
static PlaceKind work_of(VillageJob job)
{
    switch (job) {
    case JOB_FARMER:     return PLACE_FIELD;
    case JOB_CARPENTER:  return PLACE_YARD;
    case JOB_WOODCUTTER:
    case JOB_HERBALIST:  return PLACE_EDGE;
    case JOB_WATCH:      return PLACE_GATE;
    case JOB_PRIEST:     return PLACE_ALTAR;
    case JOB_SMITH:      return PLACE_ANVIL;
    case JOB_INNKEEPER:  return PLACE_COUNTER;
    case JOB_LIBRARIAN:  return PLACE_LECTERN;
    case JOB_MERCHANT:   return PLACE_STALL;
    case JOB_WEAVER:     return PLACE_TABLE;
    case JOB_WASHER:     return PLACE_WELL;
    default:             return PLACE_GREEN;
    }
}

static bool can_work(const Villager *p) { return p->age_at_start >= ADULT_AGE && p->age_at_start < 68; }

static void give_work(VillageState *v, const VillagePlan *plan)
{
    /* the trades that need a building of their own: one of those who live there, or anybody */
    static const u8 HOUSE_TRADE[] = { JOB_SMITH, JOB_INNKEEPER, JOB_LIBRARIAN, JOB_PRIEST };
    for (u32 i = 0; i < v->count; ++i) v->who[i].job = v->who[i].age_at_start < ADULT_AGE ? JOB_CHILD : JOB_ELDER;
    for (u32 k = 0; k < ARRAY_COUNT(HOUSE_TRADE); ++k) {
        int place = village_place_of(plan, work_of((VillageJob)HOUSE_TRADE[k]), 0);
        if (place < 0) continue;
        int best = -1;
        for (u32 i = v->count; i-- > 0;) {
            if (!can_work(&v->who[i]) || v->who[i].job != JOB_ELDER) continue;
            if (best < 0 || v->who[i].home == plan->place[place].door) best = (int)i;
        }
        if (best >= 0) v->who[best].job = HOUSE_TRADE[k];
    }
    static const u8 WANTED[] = { JOB_FARMER, JOB_MERCHANT, JOB_WATCH, JOB_CARPENTER, JOB_WEAVER, JOB_FARMER, JOB_WASHER, JOB_WOODCUTTER, JOB_HERBALIST, JOB_FARMER };
    u32 next = 0;
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        if (!can_work(p) || p->job != JOB_ELDER) continue;
        for (u32 tries = 0; tries < ARRAY_COUNT(WANTED) && p->job == JOB_ELDER; ++tries) {
            VillageJob job = (VillageJob)WANTED[next++ % ARRAY_COUNT(WANTED)];
            if (village_places_of(plan, work_of(job)) > 0) p->job = (u8)job;
        }
    }
}

/* What people who have lived side by side for years think of each other. */
static i32 likeness(const Villager *a, const Villager *b)
{
    i32 apart = 0;
    for (int t = 0; t < TRAIT_COUNT; ++t) apart += abs((i32)a->trait[t] - (i32)b->trait[t]);
    return (340 - apart) / 12;   /* -57 .. 28, about 0 for two strangers */
}

static void first_feelings(VillageState *v)
{
    for (u32 a = 0; a < v->count; ++a)
        for (u32 b = 0; b < v->count; ++b) {
            if (a == b) continue;
            i32 base = likeness(&v->who[a], &v->who[b]);
            i32 whim = roll(v, -18, 24);
            like(v, a, b, base + whim + (village_related(v, a, b) ? 45 : 0));
        }
}

/* Who they are beyond their trade: where from, a habit, a wish. */
static void give_lives(VillageState *v)
{
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        p->quirk = (u8)roll(v, 0, QUIRK_COUNT - 1);
        p->origin = p->parent != VILLAGE_NOBODY ? ORIGIN_BORN : (u8)roll(v, 0, ORIGIN_COUNT - 1);
        if (p->job == JOB_CHILD && (p->quirk == QUIRK_DRINKER || p->quirk == QUIRK_MISER || p->quirk == QUIRK_GRIEVING)) p->quirk = QUIRK_CURIOUS;
        if (p->job == JOB_PRIEST && p->quirk == QUIRK_DRINKER) p->quirk = QUIRK_PIOUS;
        if (p->origin == ORIGIN_WIDOW && p->partner != VILLAGE_NOBODY) p->origin = ORIGIN_BORN;
        p->wish = p->job == JOB_CHILD ? WISH_NONE : (u8)roll(v, 1, WISH_COUNT - 1);
    }
    /* a wish needs somebody to be about */
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        if (p->wish == WISH_LOVE) {
            i32 best = 0;
            for (u32 k = 0; k < v->count; ++k)
                if (k != i && single(&v->who[k]) && v->who[k].female != p->female && !village_related(v, i, k) && v->likes[i][k] + 60 > best) {
                    best = v->likes[i][k] + 60;
                    p->wish_who = (u8)k;
                }
            if (!single(p) || p->wish_who == VILLAGE_NOBODY) p->wish = WISH_WORD;   /* the married long for somebody far off */
        }
        if (p->wish == WISH_PEACE) {
            int foe = village_foe_of(v, i);
            if (foe < 0) p->wish = WISH_SAFE;
            else p->wish_who = (u8)foe;
        }
    }
}

/* The first mage comes near: who lives here? The same people every time. */
static void settle(const SimState *sim, VillageState *v, const Site *site)
{
    memset(v, 0, sizeof *v);
    memset(v->speaks_with, (int)VILLAGE_NOBODY, sizeof v->speaks_with);
    v->site = *site;
    v->hour = 24;
    rng_seed(&v->rng, rng_derive_seed(sim->seed, "village") ^ site->layout_seed, 17);
    const VillagePlan *plan = plan_of(sim, v);
    move_in(v, plan);
    give_work(v, plan);
    first_feelings(v);
    give_lives(v);
    open_books(v);
    i32 renown = village_renown(&sim->villages, site->cell_x, site->cell_z);
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        p->x = plan->place[p->home].x;
        p->z = plan->place[p->home].z;
        p->yaw = plan->place[p->home].yaw;
        p->place = p->home;
        p->regard = (i8)PG_CLAMP(renown * 2 / 3 + (p->quirk == QUIRK_CURIOUS ? 10 : 0) - (p->quirk == QUIRK_SUPERSTITIOUS ? 10 : 0), -100, 100);
    }
}

void village_init(SimState *sim) { memset(&sim->villages, 0, sizeof sim->villages); }

/* ------------------------------------------------------------------- day */

typedef enum DayPart { PART_SLEEP = 0, PART_RISE, PART_WORK, PART_NOON, PART_EVENING } DayPart;

static bool night_watch(const Villager *p, u32 who) { return p->job == JOB_WATCH && (who & 1u); }

/* The hour they get up and how many hours they are up. */
static void their_day(const Villager *p, u32 who, i32 *rise, i32 *length)
{
    *rise = 6;
    *length = 16;
    if (p->quirk == QUIRK_EARLY) *rise = 5;
    if (p->quirk == QUIRK_OWL) { *rise = 8; *length = 17; }
    if (p->quirk == QUIRK_DRINKER) *length = 17;
    if (p->job == JOB_CHILD) *length = 14;
    if (night_watch(p, who)) *rise = 18;
}

/* Breakfast, six hours of work, noon, five more, and the evening. */
static DayPart day_part(const Villager *p, u32 who, u32 hour)
{
    i32 rise, length;
    their_day(p, who, &rise, &length);
    i32 h = ((i32)hour - rise + 24) % 24;
    if (h >= length) return PART_SLEEP;
    if (h == 0) return PART_RISE;
    if (h == 6) return PART_NOON;
    return h < 12 ? PART_WORK : PART_EVENING;
}

static u32 until_rise(const SimState *sim, const Villager *p, u32 who)
{
    i32 rise, length;
    their_day(p, who, &rise, &length);
    u32 hours = (u32)((rise - (i32)village_hour(sim->tick) + 24) % 24);
    if (hours == 0) hours = 24;
    return hours * VILLAGE_HOUR_TICKS - sim->tick % VILLAGE_HOUR_TICKS + (who % 7u) * 23u;
}

/* ------------------------------------------------------------------ deeds */

static void begin(SimState *sim, Villager *p, VillageDeed deed, u32 place)
{
    p->deed = (u8)deed;
    p->place = (u8)place;
    p->there = 0;
    p->way = WAY_NONE;
    p->with = VILLAGE_NOBODY;
    p->tone = TALK_PLAIN;
    p->carry = CARRY_NONE;
    p->deal = DEAL_NONE;
    p->until_tick = sim->tick + WALK_PATIENCE;
}

static void stop(Villager *p)
{
    p->deed = DEED_NONE;
    p->there = 0;
    p->way = WAY_NONE;
    p->with = VILLAGE_NOBODY;
    p->tone = TALK_PLAIN;
    if (p->carry == CARRY_MUG) p->carry = CARRY_NONE;   /* what was carried is brought before they stop */
    if (p->carry == CARRY_NONE) p->deal = DEAL_NONE;
}

/* A talk that one side leaves is over for both. */
static void drop_talk(VillageState *v, u32 who)
{
    u32 other = v->who[who].with;
    if (v->who[who].deed == DEED_TALK && other != VILLAGE_NOBODY && v->who[other].deed == DEED_TALK && v->who[other].with == who)
        stop(&v->who[other]);
    stop(&v->who[who]);
}

static bool may_be_asked(const Villager *p)
{
    return here(p) && !p->held && (p->deed == DEED_STROLL || p->deed == DEED_DRINK || (p->deed == DEED_WORK && p->there));
}

/* Whom to look for: somebody they like, now and then somebody they do not
 * (the hot-tempered go and have it out), and whom they love most of all.
 * -1: nobody has time. */
static int pick_company(VillageState *v, u32 who)
{
    const Villager *p = &v->who[who];
    bool confront = roll(v, 0, 999) < 20 + p->trait[TRAIT_TEMPER] / 3;
    int best = -1;
    i32 best_score = 0;
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *q = &v->who[i];
        i32 whim = roll(v, 0, 60);
        if (i == who || !may_be_asked(q)) continue;
        if ((p->job == JOB_CHILD) != (q->job == JOB_CHILD) && !village_related(v, who, i)) whim -= 40;
        if (p->wish == WISH_LOVE && p->wish_who == i) whim += 50;
        i32 feeling = v->likes[who][i];
        if (feeling <= VILLAGE_FOE && !confront) continue;
        i32 score = (confront ? -feeling : feeling) + whim;
        if (best < 0 || score > best_score) { best = (int)i; best_score = score; }
    }
    return best;
}

/* Two are talking there already, or on their way to. */
static bool talk_at(const VillageState *v, u32 place)
{
    for (u32 i = 0; i < v->count; ++i) if (v->who[i].deed == DEED_TALK && v->who[i].place == place) return true;
    return false;
}

static bool seek_company(SimState *sim, VillageState *v, u32 who)
{
    int other = pick_company(v, who);
    if (other < 0) return false;
    Villager *p = &v->who[who], *q = &v->who[other];
    /* they come to where the other one works; strollers meet on the green */
    const VillagePlan *plan = plan_of(sim, v);
    u32 place = q->place;
    if ((q->deed != DEED_WORK && q->deed != DEED_DRINK) || !q->there || (villager_inside(q) && q->deed != DEED_DRINK) || talk_at(v, place)) {
        u32 greens = village_places_of(plan, PLACE_GREEN);
        u32 first = (u32)roll(v, 0, (i32)greens - 1), n = 0;
        do place = (u32)village_place_of(plan, PLACE_GREEN, (first + n) % greens);
        while (talk_at(v, place) && ++n < greens);
        if (n == greens) return false;   /* the village is full of talk */
    }
    begin(sim, p, DEED_TALK, place);
    begin(sim, q, DEED_TALK, place);
    p->with = (u8)other;
    q->with = (u8)who;
    return true;
}

/* Somebody else is there, or will be. */
static bool taken(const VillageState *v, u32 who, u32 place)
{
    for (u32 i = 0; i < v->count; ++i) if (i != who && here(&v->who[i]) && v->who[i].deed != DEED_NONE && v->who[i].place == place) return true;
    return false;
}

/* A seat at home: the table, the hearth, and when all are taken the doorstep. */
static u32 seat_at_home(const VillageState *v, const VillagePlan *plan, u32 who)
{
    u32 home = v->who[who].home;
    for (u32 i = 0; i < plan->place_count; ++i) {
        const VillagePlace *at = &plan->place[i];
        if (at->door == home && (at->kind == PLACE_TABLE || at->kind == PLACE_HEARTH) && !taken(v, who, i)) return i;
    }
    return home;
}

/* A free table in the tavern, or -1. */
static int tavern_seat(const VillageState *v, const VillagePlan *plan, u32 who)
{
    int counter = village_place_of(plan, PLACE_COUNTER, 0);
    if (counter < 0) return -1;
    u32 tavern = plan->place[counter].door, n = 0;
    int seats[16];
    for (u32 i = 0; i < plan->place_count && n < ARRAY_COUNT(seats); ++i)
        if (plan->place[i].kind == PLACE_TABLE && plan->place[i].door == tavern && !taken(v, who, i)) seats[n++] = (int)i;
    return n ? seats[who % n] : -1;
}

/* Somebody in the tavern who has nothing to drink, and nobody is bringing them anything. */
static int thirsty_guest(const VillageState *v)
{
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *g = &v->who[i];
        if (g->deed != DEED_DRINK || !g->there || g->carry != CARRY_NONE || g->held) continue;
        bool coming = false;
        for (u32 k = 0; k < v->count; ++k) coming |= v->who[k].deed == DEED_CARRY && v->who[k].carry == CARRY_MUG && v->who[k].round == i;
        if (!coming) return (int)i;
    }
    return -1;
}

static void carry_to(SimState *sim, Villager *p, u32 place, Carry what)
{
    begin(sim, p, DEED_CARRY, place);
    p->carry = (u8)what;
}

static void go_to_work(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    const VillagePlan *plan = plan_of(sim, v);
    if (p->job == JOB_WEAVER) { begin(sim, p, DEED_WORK, seat_at_home(v, plan, who)); return; }   /* at home, on their own cloth */
    if (p->job == JOB_INNKEEPER) {
        int guest = thirsty_guest(v);
        if (guest >= 0) { carry_to(sim, p, v->who[guest].place, CARRY_MUG); p->round = (u8)guest; return; }
    }
    PlaceKind kind = work_of((VillageJob)p->job);
    u32 n = village_places_of(plan, kind);
    if (p->job == JOB_WATCH && n) {   /* the round: gate after gate */
        p->round = (u8)((p->round + 1u) % n);
        begin(sim, p, DEED_WORK, (u32)village_place_of(plan, kind, p->round));
        return;
    }
    u32 first = who + (u32)roll(v, 0, 1), place = 0;
    for (u32 i = 0; i < n; ++i) {
        place = (u32)village_place_of(plan, kind, (first + i) % n);
        if (!taken(v, who, place)) break;
    }
    begin(sim, p, DEED_WORK, place);
}

/* Take the air. Children play at every door; the old sit at home now and then. */
static void stroll(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    const VillagePlan *plan = plan_of(sim, v);
    bool child = p->job == JOB_CHILD;
    if (p->age_at_start >= 60 && roll(v, 0, 2) == 0) { begin(sim, p, DEED_STROLL, seat_at_home(v, plan, who)); return; }
    for (int tries = 0; tries < 16; ++tries) {
        u32 place = (u32)roll(v, 0, (i32)plan->place_count - 1);
        const VillagePlace *at = &plan->place[place];
        if (at->route_count != 0 || (!child && at->kind == PLACE_HOME)) continue;
        if (p->quirk == QUIRK_SUPERSTITIOUS && at->kind == PLACE_EDGE) continue;   /* not near those trees */
        begin(sim, p, DEED_STROLL, place);
        return;
    }
}

/* Less in the pantry than a day's meals for the house. */
static bool pantry_low(const VillageState *v, u32 who)
{
    u32 head = village_household(v, who);
    return v->who[head].pantry < household_size(v, head) * 2u;
}

/* A household that runs short sends somebody to buy. */
static bool go_shopping(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    if (p->job == JOB_CHILD || p->age_at_start < 14) return false;
    i32 n;
    Good g = wanted(v, who, &n);
    if (g == GOOD_COUNT) return false;
    bool turned_away = (p->said == DEAL_DEAR || p->said == DEAL_GONE) && sim->tick - p->said_tick < VILLAGE_HOUR_TICKS * 2u;
    if (turned_away) return false;   /* not again so soon */
    for (u32 i = 0; i < v->count; ++i)   /* somebody of the house is on it already */
        if (i != who && v->who[i].deed == DEED_BUY && village_household(v, i) == village_household(v, who)) return false;
    begin(sim, p, DEED_BUY, market_place_of(plan_of(sim, v), g, who));
    p->trade = (u8)g;
    p->deal_n = (u8)n;
    return true;
}

static bool hungry(const Villager *p, i32 more_than) { return p->need[NEED_FOOD] > more_than; }

/* Work hours. */
static void working_hours(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    const VillagePlan *plan = plan_of(sim, v);
    if (pantry_low(v, who) && go_shopping(sim, v, who)) return;   /* nothing in the pot: to market first */
    if (hungry(p, 820)) { begin(sim, p, DEED_EAT, seat_at_home(v, plan, who)); return; }
    if (p->job == JOB_CHILD) {   /* plays, or watches father or mother at work */
        const Villager *parent = p->parent != VILLAGE_NOBODY ? &v->who[p->parent] : NULL;
        if (parent && here(parent) && parent->deed == DEED_WORK && parent->there && plan->place[parent->place].route_count == 0 && roll(v, 0, 1) == 0) {
            begin(sim, p, DEED_STROLL, parent->place);
            return;
        }
        stroll(sim, v, who);
        return;
    }
    if (p->job == JOB_ELDER) {
        if (roll(v, 0, 2) == 0 && go_shopping(sim, v, who)) return;
        if (roll(v, 0, 999) < 300 + p->trait[TRAIT_WARMTH] && seek_company(sim, v, who)) return;
        stroll(sim, v, who);
        return;
    }
    i32 idle = roll(v, 0, 99);
    if (p->quirk == QUIRK_LAZY) idle -= 30;
    if (p->quirk == QUIRK_GOSSIP && p->need[NEED_COMPANY] > 700) idle -= 25;
    idle += (p->trait[TRAIT_DILIGENCE] - 128) / 8;
    if (idle < 40 && roll(v, 0, 2) == 0 && go_shopping(sim, v, who)) return;
    if (idle < 16 && seek_company(sim, v, who)) return;   /* a word over the fence */
    if (idle < 20) { stroll(sim, v, who); return; }
    bool gatherer = p->job == JOB_FARMER || p->job == JOB_WOODCUTTER || p->job == JOB_HERBALIST;
    if (gatherer && v->wild >= WILD_SHY && roll(v, WILD_SHY, 120) < v->wild && p->quirk != QUIRK_FEARLESS) {   /* not out there today */
        begin(sim, p, DEED_STROLL, seat_at_home(v, plan, who));
        return;
    }
    go_to_work(sim, v, who);
}

/* After work: the tavern, the chapel, friends, or home. */
static void evening(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    const VillagePlan *plan = plan_of(sim, v);
    if (p->job == JOB_CHILD) {
        if (roll(v, 0, 1) == 0) stroll(sim, v, who);
        else begin(sim, p, DEED_EAT, seat_at_home(v, plan, who));
        return;
    }
    if (p->job == JOB_INNKEEPER) { go_to_work(sim, v, who); return; }   /* the busy hours */
    if ((pantry_low(v, who) || roll(v, 0, 3) == 0) && go_shopping(sim, v, who)) return;   /* on the way home */
    int seat = tavern_seat(v, plan, who), altar = village_place_of(plan, PLACE_ALTAR, 0);
    i32 tavern = roll(v, 0, 99);
    tavern += (p->quirk == QUIRK_DRINKER ? 80 : 0) + (p->trait[TRAIT_TEMPER] - 128) / 8 - (p->quirk == QUIRK_MISER ? 30 : 0);
    i32 chapel = roll(v, 0, 99);
    chapel += (p->quirk == QUIRK_PIOUS ? 70 : 0) + (p->quirk == QUIRK_GRIEVING ? 50 : 0) + (p->job == JOB_PRIEST ? 60 : 0) - 45;
    i32 friends = roll(v, 0, 99);
    friends += (p->trait[TRAIT_WARMTH] - 128) / 4 + p->need[NEED_COMPANY] / 25 + (p->quirk == QUIRK_GOSSIP ? 40 : 0) + (p->wish == WISH_LOVE ? 25 : 0);
    i32 home = roll(v, 0, 99);
    home += (p->partner != VILLAGE_NOBODY ? 25 : 0) + (hungry(p, 400) ? 30 : 0) + (p->age_at_start >= 60 ? 20 : 0);
    if (books_of(v, who)->purse < market_price(&v->market, GOOD_ALE) * 2) tavern -= 60;   /* no money for a mug */
    if (seat < 0) tavern = -1000;
    if (altar < 0) chapel = -1000;
    if (tavern >= chapel && tavern >= friends && tavern >= home) {
        if (roll(v, 0, 1) == 0 && seek_company(sim, v, who)) return;   /* somebody is already at a table: sit with them */
        begin(sim, p, DEED_DRINK, (u32)seat);
        return;
    }
    if (chapel >= friends && chapel >= home) {
        u32 at = taken(v, who, (u32)altar) ? plan->place[altar].door : (u32)altar;   /* before the chapel door, when the priest is at the altar */
        begin(sim, p, p->job == JOB_PRIEST ? DEED_WORK : DEED_PRAY, p->job == JOB_PRIEST ? (u32)altar : at);
        return;
    }
    if (friends >= home && seek_company(sim, v, who)) return;
    if (hungry(p, 300)) begin(sim, p, DEED_EAT, seat_at_home(v, plan, who));
    else begin(sim, p, DEED_STROLL, seat_at_home(v, plan, who));
}

static void decide(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    if (p->gone) return;
    const VillagePlan *plan = plan_of(sim, v);
    if (sim->tick < v->feast_until) { begin(sim, p, DEED_FEAST, v->feast_place); return; }
    switch (day_part(p, who, village_hour(sim->tick))) {
    case PART_SLEEP:   begin(sim, p, DEED_SLEEP, p->bed); return;
    case PART_RISE:
    case PART_NOON:
        if (hungry(p, 150)) { begin(sim, p, DEED_EAT, seat_at_home(v, plan, who)); return; }
        working_hours(sim, v, who);
        return;
    case PART_WORK:    working_hours(sim, v, who); return;
    case PART_EVENING: evening(sim, v, who); return;
    }
}

/* How a talk will go. Hunger and temper make it worse, warmth better. */
static TalkTone tone_between(VillageState *v, u32 a, u32 b)
{
    const Villager *p = &v->who[a], *q = &v->who[b];
    i32 feeling = (v->likes[a][b] + v->likes[b][a]) / 2;
    i32 mood = feeling / 4 + likeness(p, q) / 3;
    mood += ((i32)p->trait[TRAIT_WARMTH] + q->trait[TRAIT_WARMTH] - 256) / 32;
    mood -= ((i32)p->trait[TRAIT_TEMPER] + q->trait[TRAIT_TEMPER] - 256) / 32;
    if (v->who[village_household(v, a)].pantry == 0 || v->who[village_household(v, b)].pantry == 0) mood -= 8;   /* empty bellies */
    if (v->who[village_household(v, a)].purse < 5) mood -= 3;
    if (village_related(v, a, b)) mood += 6;
    if ((p->deed == DEED_DRINK || q->deed == DEED_DRINK) && (p->quirk == QUIRK_DRINKER || q->quirk == QUIRK_DRINKER)) mood -= 4;   /* one too many */
    mood += roll(v, -24, 24);
    if (mood < -14) return TALK_QUARREL;
    if (mood > 8) return feeling <= VILLAGE_FOE / 2 ? TALK_PEACE : TALK_WARM;
    return TALK_PLAIN;
}

static void talked(const SimState *sim, VillageState *v, u32 a, u32 b, TalkTone tone)
{
    static const struct { i8 lo, hi; u8 memory; } CHANGE[] = {
        [TALK_PLAIN]   = {   0,  2, MEMORY_NONE },
        [TALK_WARM]    = {   4,  9, MEMORY_WARM },
        [TALK_QUARREL] = { -22, -9, MEMORY_QUARREL },
        [TALK_PEACE]   = {  22, 40, MEMORY_PEACE },
    };
    u32 pair[2] = { a, b };
    for (int k = 0; k < 2; ++k) {
        u32 me = pair[k], other = pair[1 - k];
        i32 change = roll(v, CHANGE[tone].lo, CHANGE[tone].hi);
        if (tone == TALK_WARM && v->who[me].wish == WISH_LOVE && v->who[me].wish_who == other) change += 4;   /* love grows */
        like(v, me, other, change);
        if (CHANGE[tone].memory != MEMORY_NONE) remember(sim, v, me, (MemoryKind)CHANGE[tone].memory, other);
        ease(&v->who[me], NEED_COMPANY, tone == TALK_QUARREL ? 450 : 700);
    }
    if (tone == TALK_QUARREL) v->quarrels++;
    if (tone == TALK_WARM) v->warm_talks++;
    if (tone == TALK_PEACE) v->peaces++;
}

/* They have just arrived where the deed is done. */
static void arrive(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    p->there = 1;
    i32 seconds;
    switch ((VillageDeed)p->deed) {
    case DEED_EAT:
        seconds = roll(v, 6, 10);
        if (books_of(v, who)->pantry > 0) { books_of(v, who)->pantry--; ease(p, NEED_FOOD, VILLAGE_NEED_MAX); }
        else { ease(p, NEED_FOOD, 550); remember(sim, v, who, MEMORY_HUNGER, VILLAGE_NOBODY); }   /* bread from a neighbour, a turnip */
        break;
    case DEED_SLEEP:
        p->until_tick = sim->tick + until_rise(sim, p, who);
        return;
    case DEED_WORK:   seconds = p->job == JOB_WATCH ? roll(v, 8, 16) : roll(v, 22, 40); break;
    case DEED_STROLL: seconds = p->job == JOB_CHILD ? roll(v, 1, 3) : p->age_at_start >= 60 ? roll(v, 10, 20) : roll(v, 4, 9); break;
    case DEED_HIDE:   seconds = 2; break;
    case DEED_CARRY:  seconds = p->carry == CARRY_PLANKS ? 10 : p->carry == CARRY_MUG ? 1 : 2; break;   /* the carpenter mends what is broken */
    case DEED_PRAY:   seconds = roll(v, 12, 24); break;
    case DEED_DRINK:  seconds = p->quirk == QUIRK_DRINKER ? roll(v, 40, 70) : roll(v, 20, 40); break;
    case DEED_FEAST:  p->until_tick = PG_MAX(v->feast_until, sim->tick + 1u); return;
    case DEED_LEAVE:  seconds = 1; break;
    case DEED_BUY: {
        Good g = (Good)p->trade;
        i32 price = market_price(&v->market, g), stock = v->market.stock[g];
        Villager *h = books_of(v, who);
        i32 got = market_buy(&v->market, g, p->deal_n, &h->purse);
        p->deal_n = (u8)got;
        if (got > 0) { say(sim, p, DEAL_BOUGHT, (u32)got, price); seller_answers(sim, v, who, (u32)got, got * price); }
        else {
            say(sim, p, stock == 0 ? DEAL_GONE : DEAL_DEAR, 1, price);
            seller_answers(sim, v, who, 0, price);
            if (g == GOOD_GRAIN) remember(sim, v, who, MEMORY_HUNGER, VILLAGE_NOBODY);
        }
        seconds = 3;
        break;
    }
    case DEED_TALK: {
        Villager *q = &v->who[p->with];
        if (!q->there) { p->until_tick = sim->tick + WALK_PATIENCE; return; }   /* wait for the other */
        TalkTone tone = tone_between(v, who, p->with);
        seconds = tone == TALK_PLAIN ? roll(v, 5, 8) : roll(v, 9, 14);
        p->tone = q->tone = (u8)tone;
        q->until_tick = sim->tick + SECONDS(seconds) + 1u;   /* whoever came last ends it */
        sim_push_event_flags(sim, SIM_EVENT_VILLAGE_TALK, villager_at(sim, p), (i32)who, (u16)tone);
        break;
    }
    default: seconds = 1; break;
    }
    p->until_tick = sim->tick + SECONDS(seconds);
}

static void leave_for_good(SimState *sim, VillageState *v, u32 who);

/* What they make goes to market, and they are paid there. The carpenter
 * and the smith work wood, the innkeeper brews of grain: what is not to be
 * had stops them. A worn-out tool halves the work. */
static bool bring_what_was_made(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    const VillagePlan *plan = plan_of(sim, v);
    VillageJob job = (VillageJob)p->job;
    if (job == JOB_WASHER) {
        if (!plan->house_count) return false;
        market_wage(&v->market, WASHER_PAY, &books_of(v, who)->purse);
        p->round = (u8)((p->round + 1u + (u32)roll(v, 0, 2)) % plan->house_count);
        carry_to(sim, p, p->round, CARRY_WATER);
        return true;
    }
    if (job == JOB_WATCH || job == JOB_PRIEST || job == JOB_LIBRARIAN) {
        i32 paid = market_wage(&v->market, WAGE, &books_of(v, who)->purse);
        if (paid < WAGE) say(sim, p, DEAL_WAGE, 0, paid);   /* the chest is empty */
        return false;
    }
    if (job == JOB_MERCHANT) {
        bool in = false;
        u32 g = market_trade_outside(&v->market, &books_of(v, who)->purse, &in);
        if (g != GOOD_NONE) say(sim, p, in ? DEAL_SOLD : DEAL_BOUGHT, 1, market_price(&v->market, (Good)g));
        p->trade = (u8)g;
        return false;
    }
    Good g = made_by(job);
    if (g == GOOD_COUNT) return false;
    i32 n = 1;
    if (needs_tool(job)) {
        if (p->tool) p->tool--;
        else if (roll(v, 0, 1)) return false;   /* with a broken hoe */
    }
    if (job == JOB_FARMER) n = 2;
    bool gatherer = job == JOB_FARMER || job == JOB_WOODCUTTER || job == JOB_HERBALIST;
    if (gatherer && v->wild < 20) n++;                          /* quiet woods: a full load */
    if (gatherer && v->wild >= 80 && roll(v, 0, 1)) return false;   /* came back with nothing, looking over the shoulder */
    if (job == JOB_SMITH) {   /* a tool takes iron, or old scrap now and then */
        if (roll(v, 0, 1)) return false;   /* the iron needs two heats */
        if (market_buy(&v->market, GOOD_IRON, 1, &books_of(v, who)->purse) == 0) {
            say(sim, p, DEAL_GONE, 0, market_price(&v->market, GOOD_IRON));
            p->trade = GOOD_IRON;
            if (roll(v, 0, 2)) return false;
        }
    }
    if (job == JOB_WEAVER && v->market.stock[GOOD_PELTS] > 0 && market_buy(&v->market, GOOD_PELTS, 1, &books_of(v, who)->purse)) n = 2;   /* lined with fur */
    if (job == JOB_CARPENTER || job == JOB_SMITH || job == JOB_INNKEEPER) {
        Good from = job == JOB_INNKEEPER ? GOOD_GRAIN : GOOD_WOOD;
        if (market_buy(&v->market, from, 1, &books_of(v, who)->purse) == 0) { say(sim, p, DEAL_GONE, 0, market_price(&v->market, from)); p->trade = (u8)from; return false; }
        if (job == JOB_INNKEEPER) { market_sell(&v->market, GOOD_ALE, 4, &books_of(v, who)->purse); return false; }   /* brewed at the counter */
    }
    u32 at = market_place_of(plan, g, who);
    if (at == p->place) { market_sell(&v->market, g, n, &books_of(v, who)->purse); return false; }   /* sold where it was made */
    carry_to(sim, p, at, carried(g));
    p->trade = (u8)g;
    p->deal = DEAL_SELL;
    p->deal_n = (u8)n;
    return true;
}

static void finish(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    if (!p->there) { drop_talk(v, who); p->carry = CARRY_NONE; p->deal = DEAL_NONE; return; }   /* could not get there, or was kept waiting */
    switch ((VillageDeed)p->deed) {
    case DEED_SLEEP: ease(p, NEED_SLEEP, VILLAGE_NEED_MAX); break;
    case DEED_WORK:
        ease(p, NEED_WORK, 800);
        if (bring_what_was_made(sim, v, who)) return;
        break;
    case DEED_BUY:
        if (p->deal_n > 0) {   /* home with it */
            Good g = (Good)p->trade;
            u8 n = p->deal_n;
            carry_to(sim, p, v->who[village_household(v, who)].home, carried(g));
            p->trade = (u8)g;
            p->deal = DEAL_HOME;
            p->deal_n = n;
            return;
        }
        break;
    case DEED_CARRY:
        if (p->deal == DEAL_SELL && p->trade < GOOD_COUNT) {
            i32 pay = market_sell(&v->market, (Good)p->trade, p->deal_n, &books_of(v, who)->purse);
            say(sim, p, DEAL_SOLD, p->deal_n, pay);
        } else if (p->deal == DEAL_HOME && p->trade < GOOD_COUNT) store(v, who, (Good)p->trade, p->deal_n);
        if (p->carry == CARRY_MUG && p->round < v->count) {
            Villager *g = &v->who[p->round];
            Villager *h = books_of(v, p->round);
            i32 price = market_price(&v->market, GOOD_ALE);
            if (g->deed == DEED_DRINK && g->there && g->place == p->place) {
                if (market_buy(&v->market, GOOD_ALE, 1, &h->purse)) { g->carry = CARRY_MUG; bark(sim, g, BARK_SERVED); say(sim, p, DEAL_PRICE, 1, price); }
                else say(sim, g, v->market.stock[GOOD_ALE] ? DEAL_DEAR : DEAL_GONE, 1, price);
            }
        }
        p->carry = CARRY_NONE;
        p->deal = DEAL_NONE;
        break;
    case DEED_DRINK:
        ease(p, NEED_COMPANY, 250);
        ease(p, NEED_FOOD, 150);
        p->carry = CARRY_NONE;
        break;
    case DEED_PRAY:
        ease(p, NEED_COMPANY, 150);
        break;
    case DEED_FEAST:
        ease(p, NEED_COMPANY, VILLAGE_NEED_MAX);
        break;
    case DEED_LEAVE:
        leave_for_good(sim, v, who);
        return;
    case DEED_TALK:
        if (v->who[p->with].there) talked(sim, v, who, p->with, (TalkTone)p->tone);
        drop_talk(v, who);
        return;
    case DEED_HIDE:
        if (sim->tick - v->fright_tick < CALM_TICKS) { p->until_tick = sim->tick + SECONDS(1); return; }
        if (p->memory[0].kind == MEMORY_RESCUE && sim->tick - p->memory[0].tick < SECONDS(30)) bark(sim, p, BARK_THANKS);
        break;
    default: break;
    }
    stop(p);
}

/* ---------------------------------------------------------------- walking */

static void turn_to(Villager *p, Angle want)
{
    i32 d = (i16)(u16)(want - p->yaw);
    p->yaw = (Angle)(p->yaw + PG_CLAMP(d, -TURN_SPEED, TURN_SPEED));
}

/* Where exactly to stand: beside the place when there are two, so that they
 * face each other; round the couple at a wedding. */
static void standing_spot(const VillageState *v, const VillagePlan *plan, u32 who, fx *x, fx *z, Angle *yaw)
{
    const Villager *p = &v->who[who];
    const VillagePlace *at = &plan->place[p->place];
    *x = at->x;
    *z = at->z;
    *yaw = at->yaw;
    fx side = 0, back = 0;
    if (at->route_count > 0) return;
    if (p->deed == DEED_FEAST) {
        if (who == v->bride || who == v->groom) {
            side = who == v->bride ? -FX_RATIO(4, 10) : FX_RATIO(4, 10);
        } else {   /* a ring round the two, facing them */
            Angle round = (Angle)(who * 9973u);
            fx r = FX_RATIO(17, 10) + (fx)(who % 3u) * FX_RATIO(6, 10);
            fx sx = at->x + fx_mul(r, fx_sin(round)), sz = at->z + fx_mul(r, fx_cos(round));
            if (village_clear(plan, at->x, at->z, sx, sz)) { *x = sx; *z = sz; *yaw = (Angle)(round + ANGLE_FULL_TURN / 2); }
            return;
        }
    } else if (p->deed == DEED_TALK) {
        /* a step off, out of the way of those who work there */
        for (int k = -1; k <= 1 && !back; k += 2)
            if (village_open(plan, at->x + k * fx_sin(at->yaw), at->z + k * fx_cos(at->yaw))) back = k * FX_ONE;
        side = who < p->with ? -TALK_DISTANCE : TALK_DISTANCE;
        *yaw = (Angle)(at->yaw + (side < 0 ? ANGLE_QUARTER : -ANGLE_QUARTER));
    } else if (p->deed == DEED_WORK || p->deed == DEED_CARRY || p->deed == DEED_PRAY) {
        /* workmates stand side by side: 0, 1, -1, 2, -2 steps from the middle */
        i32 mates = 0;
        for (u32 i = 0; i < who; ++i) mates += v->who[i].deed == p->deed && v->who[i].place == p->place && here(&v->who[i]);
        side = (mates & 1 ? 1 : -1) * ((mates + 1) / 2) * FX_RATIO(8, 10);
    } else if (p->deed == DEED_STROLL) {
        side = ((fx)(who % 4u) * 2 - 3) * FX_RATIO(55, 100);   /* between them */
    }
    fx sx = at->x + fx_mul(side, fx_cos(at->yaw)) + fx_mul(back, fx_sin(at->yaw));
    fx sz = at->z - fx_mul(side, fx_sin(at->yaw)) + fx_mul(back, fx_cos(at->yaw));
    if (village_clear(plan, at->x, at->z, sx, sz)) { *x = sx; *z = sz; }
}

static fx pace(const Villager *p)
{
    if (p->deed == DEED_HIDE) return FLIGHT_SPEED;
    if (p->job == JOB_CHILD) return CHILD_SPEED;
    if (p->carry == CARRY_GRAIN || p->carry == CARRY_WOOD || p->carry == CARRY_WATER) return WALK_SPEED * 4 / 5;   /* heavy */
    if (p->job == JOB_ELDER || p->age_at_start >= 66) return WALK_SPEED * 2 / 3;
    return WALK_SPEED + (WALK_SPEED * p->trait[TRAIT_DILIGENCE] >> 10);
}

/* Steps to the right of whoever comes the other way. */
static Vec3fx give_way(const VillageState *v, u32 who, Vec3fx dir)
{
    const Villager *p = &v->who[who];
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *q = &v->who[i];
        if (i == who || q->gone || villager_inside(q) || !q->walking) continue;   /* the standing ones are walked past */
        fx dx = q->x - p->x, dz = q->z - p->z;
        if (fx_abs(dx) > ELBOW_ROOM || fx_abs(dz) > ELBOW_ROOM) continue;
        if (fx_mul(dx, dir.x) + fx_mul(dz, dir.z) <= 0) continue;
        return v3fx_normalize_xz(v3fx(dir.x - dir.z, 0, dir.z + dir.x));
    }
    return dir;
}

/* One step towards way_x, way_z in the open. True when it is reached. */
static bool walk_open(VillageState *v, const VillagePlan *plan, u32 who, u32 tick)
{
    Villager *p = &v->who[who];
    Vec3fx d = v3fx(p->way_x - p->x, 0, p->way_z - p->z);
    fx far = v3fx_length_xz(d), speed = pace(p);
    if (far <= speed) {
        p->x = p->way_x;
        p->z = p->way_z;
        p->walking = far > 0;
        return true;
    }
    Vec3fx dir = v3fx_normalize_xz(d), aside = dir;
    if (p->way == WAY_CORNER && p->until_tick > tick + WALK_PATIENCE - POLITE_TICKS) aside = give_way(v, who, dir);
    fx x = p->x + fx_mul(aside.x, speed), z = p->z + fx_mul(aside.z, speed);
    bool pushed = aside.x != dir.x || aside.z != dir.z;
    if (pushed && village_open(plan, x, z)) p->way = WAY_NONE;   /* off the line: look again */
    else if (pushed) { x = p->x + fx_mul(dir.x, speed); z = p->z + fx_mul(dir.z, speed); }
    turn_to(p, angle_from_xz(x - p->x, z - p->z));
    p->x = x;
    p->z = z;
    p->walking = 1;
    return false;
}

/* One step along the route of their room, in or out again. Returns true on
 * the tick they stand at its end and want to be there. */
static bool walk_inside(const VillagePlan *plan, Villager *p)
{
    const VillagePlace *room = &plan->place[p->room], *goal = &plan->place[p->place];
    if (p->room != p->place && goal->route_count > 0 && goal->door == room->door) {
        int join = village_join(plan, p->place, v3fx(p->x, p->y, p->z));   /* another room of this house */
        if (join >= 0) { p->room = p->place; p->step = (u16)join; room = goal; }
    }
    bool in = p->room == p->place;
    if (in && p->step >= room->route_count) return true;
    if (!in && p->step == 0) { p->room = VILLAGE_NOBODY; p->way = WAY_NONE; return false; }   /* out of the door */
    Vec3fx to = plan->route[room->route + (in ? p->step : p->step - 1)];
    Vec3fx d = v3fx(to.x - p->x, to.y - p->y, to.z - p->z);
    fx far = v3fx_length_xz(d), speed = pace(p);
    p->walking = 1;
    if (far <= speed) {
        p->x = to.x;
        p->y = to.y;
        p->z = to.z;
        p->step = (u16)(in ? p->step + 1 : p->step - 1);
        return false;
    }
    Vec3fx dir = v3fx_normalize_xz(d);
    p->x += fx_mul(dir.x, speed);
    p->y += fx_mul(d.y, fx_div(speed, far));
    p->z += fx_mul(dir.z, speed);
    turn_to(p, angle_from_xz(d.x, d.z));
    return false;
}

/* One step on the way. Returns true on the tick they arrive. */
static bool walk(SimState *sim, VillageState *v, const VillagePlan *plan, u32 who)
{
    Villager *p = &v->who[who];
    if (villager_inside(p)) return walk_inside(plan, p);

    const VillagePlace *goal = &plan->place[p->place], *at = &plan->place[goal->door];
    bool enters = goal->route_count > 0;
    if (p->way == WAY_NONE) {
        fx left = v3fx_length_xz(v3fx(at->x - p->x, 0, at->z - p->z));
        if (enters) {   /* a few steps from the open to the doorstep, whatever the map says */
            const Vec3fx step = plan->route[goal->route];
            if (left < FX_RATIO(5, 100)) { p->way = WAY_DOOR; p->way_x = step.x; p->way_z = step.z; }
        } else {
            Angle yaw;
            standing_spot(v, plan, who, &p->way_x, &p->way_z, &yaw);
            if (left < FX_RATIO(24, 10) && village_clear(plan, p->x, p->z, p->way_x, p->way_z)) p->way = WAY_GOAL;
            else if (left < FX_RATIO(5, 100)) return true;   /* no way on to the exact spot: the place itself will do */
        }
        if (p->way == WAY_NONE) { p->way = WAY_CORNER; village_way(plan, goal->door, p->x, p->z, &p->way_x, &p->way_z); }
    }
    u32 way = p->way;
    if (!walk_open(v, plan, who, sim->tick)) return false;
    p->way = WAY_NONE;
    if (way == WAY_DOOR) {
        p->room = p->place;
        p->step = 0;
        p->y = sim_ground_at(sim, p->x, p->z);
    }
    return way == WAY_GOAL;
}

/* --------------------------------------------------------- mages, monsters */

static bool monster_near(const SimState *sim, fx x, fx z)
{
    if (sim->dungeon.active) return false;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind != ENTITY_MOB || e->team != TEAM_MONSTER || !sim_is_alive_target(e)) continue;
        if (sim_distance_xz(e->pos, v3fx(x, 0, z)) < SIGHT) return true;
    }
    return false;
}

static void take_fright(SimState *sim, VillageState *v, u32 who, MemoryKind why)
{
    Villager *p = &v->who[who];
    v->fright_tick = sim->tick;
    if (p->deed == DEED_HIDE || p->deed == DEED_LEAVE) return;
    if (p->quirk == QUIRK_FEARLESS && why == MEMORY_FRIGHT) return;   /* stands and stares */
    drop_talk(v, who);
    begin(sim, p, DEED_HIDE, p->bed);
    remember(sim, v, who, why, VILLAGE_NOBODY);
}

/* Monsters slain at the village while its people hide: they saw it. */
static void see_kills(SimState *sim, VillageState *v, u32 first_event)
{
    if (sim->dungeon.active) return;
    if (sim->event_count - first_event > SIM_MAX_EVENTS) first_event = sim->event_count - SIM_MAX_EVENTS;
    for (u32 e = first_event; e < sim->event_count; ++e) {
        const SimEvent *ev = &sim->events[e % SIM_MAX_EVENTS];
        if (ev->type != SIM_EVENT_MOB_DEATH) continue;
        fx d = sim_distance_xz(ev->pos, v3fx(v->site.x, 0, v->site.z));
        if (d < v->site.radius + WILD_RANGE) v->wild = (u8)PG_MAX((i32)v->wild - WILD_KILL, 0);   /* the woods are safer: more wood, herbs, grain */
        if (d > RESCUE_RADIUS) continue;
        bool seen = false;
        for (u32 i = 0; i < v->count; ++i) {
            if (v->who[i].deed != DEED_HIDE || v->who[i].gone) continue;
            think_of_mage(&v->who[i], 6);
            remember(sim, v, i, MEMORY_RESCUE, VILLAGE_NOBODY);
            seen = true;
        }
        if (seen) renown_add(&sim->villages, &v->site, 1);
    }
}

/* A spell cast among them while no monster is about: children live here. */
static void see_spells(SimState *sim, VillageState *v, u32 first_event)
{
    if (sim->dungeon.active || sim->tick - v->fright_tick < CALM_TICKS * 2) return;
    if (sim->event_count - first_event > SIM_MAX_EVENTS) first_event = sim->event_count - SIM_MAX_EVENTS;
    for (u32 e = first_event; e < sim->event_count; ++e) {
        const SimEvent *ev = &sim->events[e % SIM_MAX_EVENTS];
        if (ev->type != SIM_EVENT_CAST || sim_distance_xz(ev->pos, v3fx(v->site.x, 0, v->site.z)) > v->site.radius + FX_INT(10)) continue;
        bool told = false;
        for (u32 i = 0; i < v->count; ++i) {
            Villager *p = &v->who[i];
            if (p->gone || (p->deed == DEED_SLEEP && p->there) || sim_distance_xz(ev->pos, v3fx(p->x, 0, p->z)) > SPELL_HEARD) continue;
            if (sim->tick - v->scold_tick < SCOLD_TICKS && p->bark == BARK_SPELL) continue;
            bark(sim, p, BARK_SPELL);
            think_of_mage(p, p->quirk == QUIRK_CURIOUS ? 1 : -3);
            if (p->trait[TRAIT_COURAGE] < 90 && p->quirk != QUIRK_FEARLESS && p->quirk != QUIRK_CURIOUS) take_fright(sim, v, i, MEMORY_SPELL);
            else remember(sim, v, i, MEMORY_SPELL, VILLAGE_NOBODY);
            told = true;
        }
        if (told && sim->tick - v->scold_tick >= SCOLD_TICKS) {
            v->scold_tick = sim->tick;
            renown_add(&sim->villages, &v->site, -2);
        }
    }
}

/* Close enough, and on the same floor. */
static bool within(const SimState *sim, const Villager *p, Vec3fx mage, fx reach)
{
    if (sim_distance_xz(mage, v3fx(p->x, 0, p->z)) > reach) return false;
    return fx_abs(villager_at(sim, p).y - mage.y) < FX_RATIO(18, 10);
}

/* A mage in a house: by day they ask what one wants, at night they shout. */
static void see_intruders(SimState *sim, VillageState *v, const VillagePlan *plan)
{
    for (u32 s = 0; s < sim->player_count; ++s) {
        Vec3fx at = sim_seat_entity(sim, s)->pos;
        if (plots_ceiling(sim->world_seed, at.x, at.y + FX_ONE, at.z) == PLOTS_OPEN_SKY) continue;
        for (u32 i = 0; i < v->count; ++i) {
            Villager *p = &v->who[i];
            if (p->gone || !villager_inside(p) || p->deed == DEED_HIDE || plan->place[p->room].door != p->home) continue;
            if (!within(sim, p, at, FX_INT(7)) || sim->tick - p->bark_tick < SECONDS(10)) continue;
            bool night = day_part(p, i, village_hour(sim->tick)) == PART_SLEEP;
            if (!night) { if (p->deed != DEED_SLEEP) bark(sim, p, BARK_VISITOR); continue; }
            bark(sim, p, BARK_INTRUDER);
            think_of_mage(p, -6);
            remember(sim, v, i, MEMORY_INTRUDER, VILLAGE_NOBODY);
            renown_add(&sim->villages, &v->site, -2);
        }
    }
}

static fx board_distance(const SimState *sim, const VillageState *v, Vec3fx mage);

/* Whoever walks off from the notice board is done reading. */
static void keep_readers(SimState *sim, VillageState *v)
{
    for (u32 s = 0; s < sim->player_count; ++s) {
        if (v->speaks_with[s] == VILLAGE_NOBODY) continue;
        const Entity *mage = sim_seat_entity(sim, s);
        if (sim->dungeon.active || mage->health <= 0 || board_distance(sim, v, mage->pos) > VILLAGE_LEAVE) v->speaks_with[s] = VILLAGE_NOBODY;
    }
}

/* ------------------------------------------------------------ life events */

static void errands_lose_giver(SimState *sim, const VillageState *v, u32 who);

static void leave_for_good(SimState *sim, VillageState *v, u32 who)
{
    Villager *p = &v->who[who];
    sim_push_event_flags(sim, SIM_EVENT_VILLAGE_LIFE, villager_at(sim, p), NEWS_LEFT, (u16)who);
    p->gone = 1;
    stop(p);
    p->carry = CARRY_NONE;
    v->departures++;
    tell(sim, v, NEWS_LEFT, who, VILLAGE_NOBODY);
    for (u32 i = 0; i < v->count; ++i) {
        Villager *q = &v->who[i];
        if (q->gone) continue;
        if (v->likes[i][who] >= VILLAGE_FRIEND || village_related(v, i, who)) remember(sim, v, i, MEMORY_LEFT, who);
        if (q->wish_who == who) { q->wish = q->wish == WISH_LOVE ? WISH_AWAY : WISH_NONE; q->wish_who = VILLAGE_NOBODY; }
        if (q->with == who) drop_talk(v, i);
    }
    errands_lose_giver(sim, v, who);
}

static void marry(SimState *sim, VillageState *v, u32 a, u32 b)
{
    Villager *p = &v->who[a], *q = &v->who[b];
    p->partner = (u8)b;
    q->partner = (u8)a;
    if (p->wish == WISH_LOVE) p->wish = WISH_NONE;
    if (q->wish == WISH_LOVE) q->wish = WISH_NONE;
    remember(sim, v, a, MEMORY_WEDDING, b);
    remember(sim, v, b, MEMORY_WEDDING, a);
    like(v, a, b, 20);
    like(v, b, a, 20);
    v->weddings++;
    tell(sim, v, NEWS_WEDDING, a, b);
    /* one of them moves in with the other, if there is a bed */
    const VillagePlan *plan = plan_of(sim, v);
    int bed = free_bed(v, plan, p->home);
    if (bed >= 0) { q->home = p->home; q->bed = (u8)bed; }
}

/* Two who love each other: a wedding, and everybody comes. The pair that
 * fits best, if there is one. */
static bool find_couple(const VillageState *v, u32 *a, u32 *b)
{
    i32 best = 0;
    for (u32 i = 0; i < v->count; ++i) {
        const Villager *p = &v->who[i];
        if (!single(p)) continue;
        for (u32 k = 0; k < v->count; ++k) {
            const Villager *q = &v->who[k];
            if (k == i || !single(q) || q->female == p->female || village_related(v, i, k)) continue;
            i32 both = PG_MIN(v->likes[i][k], v->likes[k][i]);
            bool longing = (p->wish == WISH_LOVE && p->wish_who == k) || (q->wish == WISH_LOVE && q->wish_who == i);
            if (both < (longing ? 55 : 80) || both <= best) continue;
            best = both;
            *a = i;
            *b = k;
        }
    }
    return best > 0;
}

static bool wants_away(const VillageState *v, u32 who)
{
    const Villager *p = &v->who[who];
    if (p->gone || p->job == JOB_CHILD || p->age_at_start < 18 || p->held) return false;
    for (u32 i = 0; i < v->count; ++i) if (v->who[i].parent == who && !v->who[i].gone) return false;   /* nobody leaves their children */
    if (p->wish == WISH_AWAY && p->partner == VILLAGE_NOBODY) return true;
    u32 hunger = 0;
    for (int m = 0; m < VILLAGE_MEMORIES; ++m) hunger += p->memory[m].kind == MEMORY_HUNGER;
    if (hunger >= 3 && v->who[village_household(v, who)].purse < 6) return true;   /* nothing to eat and nothing to buy it with */
    return foes_of(v, who) >= 3 && p->partner == VILLAGE_NOBODY;
}

/* The bell: every hour, a look at the village as a whole. */
static void ring(SimState *sim, VillageState *v, u32 hour)
{
    const VillagePlan *plan = plan_of(sim, v);
    Demand d;
    demand_of(v, &d);
    market_hour(&v->market, &d);
    u32 monsters = 0;
    for (u32 i = 0; i < sim->entity_count; ++i) {
        const Entity *e = &sim->entities[i];
        if (e->kind == ENTITY_MOB && e->team == TEAM_MONSTER && sim_is_alive_target(e) && sim_distance_xz(e->pos, v3fx(v->site.x, 0, v->site.z)) < v->site.radius + WILD_RANGE) monsters++;
    }
    v->wild = (u8)PG_CLAMP((i32)v->wild + (i32)PG_MIN(monsters, 4u) - 1 + (hour == 0 ? 6 : 0), 0, 100);   /* the woods grow back wild by night */
    if (hour == VILLAGE_DAWN - 1) household_day(v);
    if (hour == 18 && sim->tick >= v->feast_until && v->count >= 4) {
        u32 a = 0, b = 0;
        if (find_couple(v, &a, &b) && roll(v, 0, 1) == 0) {
            int altar = village_place_of(plan, PLACE_ALTAR, 0);
            v->feast_place = (u8)(altar >= 0 ? plan->place[altar].door : (u32)PG_MAX(village_place_of(plan, PLACE_GREEN, 0), 0));
            v->bride = (u8)(v->who[a].female ? a : b);
            v->groom = (u8)(v->who[a].female ? b : a);
            v->feast_until = sim->tick + FEAST_TICKS;
            marry(sim, v, a, b);
            sim_push_event_flags(sim, SIM_EVENT_VILLAGE_LIFE, villager_at(sim, &v->who[a]), NEWS_WEDDING, (u16)a);
            for (u32 i = 0; i < v->count; ++i) {
                Villager *p = &v->who[i];
                if (p->gone || p->held || p->deed == DEED_HIDE || p->deed == DEED_LEAVE || (night_watch(p, i) && p->deed == DEED_SLEEP)) continue;
                drop_talk(v, i);
                begin(sim, p, DEED_FEAST, v->feast_place);
            }
            bark(sim, &v->who[v->bride], BARK_WEDDING);
        }
    }
    if (hour == 20 && village_day(sim->tick) > 0) {
        u32 first = (u32)roll(v, 0, (i32)PG_MAX(v->count, 1u) - 1);
        for (u32 k = 0; k < v->count; ++k) {
            u32 i = (first + k) % v->count;
            if (!wants_away(v, i) || roll(v, 0, 3) != 0) continue;
            u32 gates = village_places_of(plan, PLACE_GATE);
            int gate = gates ? village_place_of(plan, PLACE_GATE, i % gates) : village_place_of(plan, PLACE_EDGE, 0);
            if (gate < 0) break;
            Villager *p = &v->who[i];
            drop_talk(v, i);
            begin(sim, p, DEED_LEAVE, (u32)gate);
            p->carry = CARRY_BUNDLE;
            p->until_tick = sim->tick + WALK_PATIENCE * 2;
            bark(sim, p, BARK_FAREWELL);
            break;   /* one a day is plenty */
        }
    }
}

/* ------------------------------------------------------------------- tick */

static void live(SimState *sim, VillageState *v, const VillagePlan *plan, u32 who)
{
    Villager *p = &v->who[who];
    p->walking = 0;
    if (p->gone) return;
    bool think = (sim->tick + who * 7u) % THINK_TICKS == 0;
    if (think) {
        for (int n = 0; n < NEED_COUNT; ++n) p->need[n] = (i16)PG_MIN(p->need[n] + NEED_GROWTH[n], VILLAGE_NEED_MAX);
        if (!villager_inside(p) && monster_near(sim, p->x, p->z)) take_fright(sim, v, who, MEMORY_FRIGHT);
        else if (p->deed == DEED_HIDE && p->there) {
            const VillagePlace *home = &plan->place[p->home];
            if (monster_near(sim, home->x, home->z)) v->fright_tick = sim->tick;
        }
        /* the bell for work wakes nobody, but bed time ends the evening */
        DayPart part = day_part(p, who, village_hour(sim->tick));
        bool idle_deed = p->deed == DEED_STROLL || p->deed == DEED_DRINK || p->deed == DEED_PRAY;
        if (part == PART_SLEEP && idle_deed && !p->held) stop(p);
    }
    if (p->held) { p->until_tick++; return; }   /* the deed waits */
    if (p->deed == DEED_NONE) { if (think) decide(sim, v, who); return; }
    if (!p->there) {
        if (sim->tick >= p->until_tick) {
            if (p->deed == DEED_LEAVE) { leave_for_good(sim, v, who); return; }   /* lost on the way out: gone all the same */
            finish(sim, v, who);
        } else if (walk(sim, v, plan, who)) arrive(sim, v, who);
        return;
    }
    fx x, z;
    Angle yaw;
    standing_spot(v, plan, who, &x, &z, &yaw);
    if (p->deed == DEED_FEAST && who != v->bride && who != v->groom) yaw = angle_from_xz(plan->place[p->place].x - p->x, plan->place[p->place].z - p->z);
    turn_to(p, yaw);
    if (sim->tick >= p->until_tick) finish(sim, v, who);
}

/* A day of trade in short, for while nobody was near: each maker brings a
 * day's work, each household buys what it lacks, and prices follow. */
static void market_day(VillageState *v)
{
    household_day(v);
    for (u32 i = 0; i < v->count; ++i) {
        Villager *p = &v->who[i];
        if (p->gone) continue;
        Villager *h = books_of(v, i);
        Good g = made_by((VillageJob)p->job);
        bool gatherer = p->job == JOB_FARMER || p->job == JOB_WOODCUTTER || p->job == JOB_HERBALIST;
        i32 made = p->job == JOB_FARMER ? 6 : gatherer ? 4 : 2;
        if (gatherer) made = made * (120 - v->wild) / 100;
        if (g != GOOD_COUNT && g != GOOD_ALE && made > 0) market_sell(&v->market, g, made, &h->purse);
        if (p->job == JOB_INNKEEPER && market_buy(&v->market, GOOD_GRAIN, 2, &h->purse)) market_sell(&v->market, GOOD_ALE, 8, &h->purse);
        if (p->job == JOB_WATCH || p->job == JOB_PRIEST || p->job == JOB_LIBRARIAN) market_wage(&v->market, WAGE * 4, &h->purse);
        if (p->job == JOB_MERCHANT) for (int k = 0; k < 4; ++k) { bool in; market_trade_outside(&v->market, &h->purse, &in); }
        if (p->tool) p->tool = (u8)PG_MAX(p->tool - 3, 0);
        h->pantry = (u8)PG_MAX((i32)h->pantry - 3, 0);
    }
    for (u32 i = 0; i < v->count; ++i) {
        if (v->who[i].gone) continue;
        i32 n;
        Good g = wanted(v, i, &n);
        if (g == GOOD_COUNT) continue;
        i32 got = market_buy(&v->market, g, n, &books_of(v, i)->purse);
        if (got) store(v, i, g, (u32)got);
    }
    Demand d;
    demand_of(v, &d);
    for (int h = 0; h < 8; ++h) market_hour(&v->market, &d);
}

/* What went on while nobody was near, in short: some talks, some meals, now
 * and then a wedding or somebody gone. */
static void pass_time(SimState *sim, VillageState *v, u32 ticks)
{
    for (u32 i = 0; i < v->count; ++i) {
        stop(&v->who[i]);
        v->who[i].carry = CARRY_NONE;
        v->who[i].deal = DEAL_NONE;
        if (ticks < ABSENCE_TICKS) continue;
        for (int n = 0; n < NEED_COUNT; ++n) v->who[i].need[n] = (i16)roll(v, 0, 600);
    }
    v->feast_until = 0;
    v->hour = 24;
    if (ticks < ABSENCE_TICKS || v->count < 2) return;
    for (u32 day = 0; day < PG_MIN(ticks / VILLAGE_DAY_TICKS + 1u, 3u); ++day) market_day(v);
    u32 talks = PG_MIN(ticks / ABSENCE_TICKS * v->count / 4, v->count * 3);
    for (u32 k = 0; k < talks; ++k) {
        u32 a = (u32)roll(v, 0, (i32)v->count - 1);
        u32 b = (u32)roll(v, 0, (i32)v->count - 2);
        b += b >= a;
        if (v->who[a].gone || v->who[b].gone) continue;
        talked(sim, v, a, b, tone_between(v, a, b));
    }
    for (u32 day = 0; day < PG_MIN(ticks / VILLAGE_DAY_TICKS, 3u); ++day) {
        u32 a = 0, b = 0;
        if (find_couple(v, &a, &b) && roll(v, 0, 1) == 0) marry(sim, v, a, b);
        for (u32 i = 0; i < v->count; ++i)
            if (wants_away(v, i) && roll(v, 0, 3) == 0) { leave_for_good(sim, v, i); break; }
    }
}

/* From the nearest mage to the edge of a settlement. */
static fx nearest_mage(const SimState *sim, const Site *site)
{
    fx best = FX_INT(10000);
    for (u32 s = 0; s < sim->player_count; ++s)
        best = PG_MIN(best, sim_distance_xz(sim_seat_entity(sim, s)->pos, v3fx(site->x, 0, site->z)) - site->radius);
    return best;
}

/* The slot of a settlement: its own, a free one, or that of the one left the
 * longest ago. NULL while people are awake in all of them. */
static VillageState *slot_for(Villages *all, const Site *site)
{
    VillageState *best = NULL;
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        VillageState *v = &all->slot[i];
        if (village_lives(v) && v->site.cell_x == site->cell_x && v->site.cell_z == site->cell_z) return v;
    }
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        VillageState *v = &all->slot[i];
        if (!village_lives(v)) return v;
        if (!v->awake && (!best || v->dozing_since < best->dozing_since)) best = v;
    }
    return best;
}

static void wake_and_doze(SimState *sim)
{
    Villages *all = &sim->villages;
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        VillageState *v = &all->slot[i];
        if (!village_lives(v) || !v->awake || nearest_mage(sim, &v->site) < VILLAGE_DOZE) continue;
        v->awake = 0;
        v->dozing_since = sim->tick;
    }
    for (u32 s = 0; s < sim->player_count; ++s) {
        Vec3fx at = sim_seat_entity(sim, s)->pos;
        i32 cx = at.x >> (FX_SHIFT + SITE_CELL_SHIFT), cz = at.z >> (FX_SHIFT + SITE_CELL_SHIFT);
        for (i32 j = cz - 2; j <= cz + 2; ++j)
            for (i32 i = cx - 2; i <= cx + 2; ++i) {
                Site site;
                if (!village_in_cell(sim->world_seed, i, j, &site) || nearest_mage(sim, &site) > VILLAGE_WAKE) continue;
                VillageState *v = slot_for(all, &site);
                if (!v || v->awake) continue;
                if (village_lives(v) && v->site.cell_x == site.cell_x && v->site.cell_z == site.cell_z) pass_time(sim, v, sim->tick - v->dozing_since);
                else settle(sim, v, &site);
                v->awake = 1;
            }
    }
}

static void errands_update(SimState *sim, u32 first_event);

/* At noon the merchants' carts go between settlements that are remembered
 * and not too far apart: what is cheap in one is sold in the other. */
static bool has_merchant(const VillageState *v)
{
    for (u32 i = 0; i < v->count; ++i) if (!v->who[i].gone && v->who[i].job == JOB_MERCHANT) return true;
    return false;
}

static void carts(SimState *sim)
{
    for (u32 a = 0; a < VILLAGE_SLOTS; ++a)
        for (u32 b = a + 1; b < VILLAGE_SLOTS; ++b) {
            VillageState *p = &sim->villages.slot[a], *q = &sim->villages.slot[b];
            if (!village_lives(p) || !village_lives(q) || (!has_merchant(p) && !has_merchant(q))) continue;
            if (sim_distance_xz(v3fx(p->site.x, 0, p->site.z), v3fx(q->site.x, 0, q->site.z)) > TRADE_RANGE) continue;
            i32 units = 0;
            u32 g = market_trade_between(&p->market, &q->market, 6, &units);
            if (g == GOOD_NONE || units == 0) continue;
            VillageState *pair[2] = { p, q };
            for (int k = 0; k < 2; ++k) {
                VillageState *v = pair[k];
                const VillageState *o = pair[1 - k];
                memmove(&v->news[1], &v->news[0], sizeof v->news[0] * (VILLAGE_NEWS - 1));
                v->news[0] = (VillageNews){ .kind = NEWS_TRADE, .a = VILLAGE_NOBODY, .b = (u8)g, .tick = sim->tick, .cell_x = o->site.cell_x, .cell_z = o->site.cell_z };
            }
        }
}

void village_update(SimState *sim, u32 first_event)
{
    if (sim->tick % VILLAGE_DAY_TICKS == ((TRADE_HOUR + 24u - VILLAGE_DAWN) % 24u) * VILLAGE_HOUR_TICKS) carts(sim);
    if (!sim->dungeon.active && sim->tick % THINK_TICKS == 0) wake_and_doze(sim);   /* down there the mages are nowhere near anything */
    for (u32 s = 0; s < VILLAGE_SLOTS; ++s) {
        VillageState *v = &sim->villages.slot[s];
        if (!village_lives(v) || !v->awake) continue;
        const VillagePlan *plan = plan_of(sim, v);
        u32 hour = village_hour(sim->tick);
        if (hour != v->hour) { if (v->hour != 24) ring(sim, v, hour); v->hour = (u8)hour; }
        see_kills(sim, v, first_event);
        see_spells(sim, v, first_event);
        if (sim->tick % THINK_TICKS == 15u) see_intruders(sim, v, plan);
        keep_readers(sim, v);
        for (u32 i = 0; i < v->count; ++i) live(sim, v, plan, i);
    }
    errands_update(sim, first_event);
}

/* --------------------------------------------------------------- commands */

const VillageState *village_here(const SimState *sim)
{
    if (sim->dungeon.active) return NULL;
    const Entity *mage = sim_player(sim);
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        const VillageState *v = &sim->villages.slot[i];
        if (village_lives(v) && v->awake && sim_distance_xz(mage->pos, v3fx(v->site.x, 0, v->site.z)) < v->site.radius + FX_INT(8)) return v;
    }
    return NULL;
}

const VillageState *village_of_cell(const SimState *sim, i32 cell_x, i32 cell_z)
{
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) {
        const VillageState *v = &sim->villages.slot[i];
        if (village_lives(v) && v->site.cell_x == cell_x && v->site.cell_z == cell_z) return v;
    }
    return NULL;
}

void village_board_at(const SimState *sim, const VillageState *v, fx *x, fx *z, Angle *yaw)
{
    const VillagePlan *plan = plan_of(sim, v);
    int at = village_place_of(plan, PLACE_WELL, 0);
    if (at < 0) at = village_place_of(plan, PLACE_GREEN, 0);
    if (at < 0) { *x = v->site.x; *z = v->site.z; *yaw = 0; return; }
    const VillagePlace *pl = &plan->place[at];
    /* a stride to the side of where one stands at the well, facing the same way */
    Angle side = (Angle)(pl->yaw + 16384);
    *x = pl->x + fx_mul(fx_sin(side), FX_RATIO(17, 10));
    *z = pl->z + fx_mul(fx_cos(side), FX_RATIO(17, 10));
    *yaw = pl->yaw;
}

static fx board_distance(const SimState *sim, const VillageState *v, Vec3fx mage)
{
    fx x, z;
    Angle yaw;
    village_board_at(sim, v, &x, &z, &yaw);
    return sim_distance_xz(mage, v3fx(x, 0, z));
}

bool village_board_in_reach(const SimState *sim)
{
    const VillageState *v = village_here(sim);
    const Entity *mage = sim_player(sim);
    return v && mage->health > 0 && board_distance(sim, v, mage->pos) < VILLAGE_REACH;
}

bool village_reads_board(const SimState *sim)
{
    const VillageState *v = village_here(sim);
    return v && v->speaks_with[sim->active_player] == VILLAGE_BOARD;
}

static VillageState *here_mut(SimState *sim);

i32 village_market_price(const SimState *sim, Good g)
{
    const VillageState *v = village_here(sim);
    return v && g < GOOD_COUNT ? market_price(&v->market, g) : -1;
}

i32 village_market_stock(const SimState *sim, Good g)
{
    const VillageState *v = village_here(sim);
    return v && g < GOOD_COUNT ? v->market.stock[g] : -1;
}

bool village_market_buy(SimState *sim, Good g, i32 n)
{
    VillageState *v = here_mut(sim);
    if (!v || g >= GOOD_COUNT || n <= 0) return false;
    u32 *gold = &sim->player.gold;
    i32 price = market_price(&v->market, g);
    if (*gold != UINT32_MAX && (u64)price * (u64)n > *gold) return false;
    if (v->market.stock[g] < n) return false;
    i32 purse = price * n;
    if (market_buy(&v->market, g, n, &purse) != n) return false;
    if (*gold != UINT32_MAX) *gold -= (u32)(price * n);
    return true;
}

bool village_market_sell(SimState *sim, Good g, i32 n)
{
    VillageState *v = here_mut(sim);
    if (!v || g >= GOOD_COUNT || n <= 0) return false;
    i32 pay = 0;
    market_sell(&v->market, g, n, &pay);
    if (sim->player.gold != UINT32_MAX) sim->player.gold += (u32)PG_MAX(pay, 0);
    return true;
}

bool village_mage_at(const SimState *sim, PlaceKind kind, fx reach)
{
    const VillageState *v = village_here(sim);
    if (!v) return false;
    const VillagePlan *plan = plan_of(sim, v);
    Vec3fx mage = sim_player(sim)->pos;
    for (u32 i = 0; i < village_places_of(plan, kind); ++i) {
        const VillagePlace *at = &plan->place[village_place_of(plan, kind, i)];
        if (sim_distance_xz(mage, v3fx(at->x, 0, at->z)) < reach && (at->route_count == 0 || abs(mage.y - at->y) < FX_INT(3))) return true;   /* y counts indoors only */
    }
    return false;
}

static VillageState *here_mut(SimState *sim)
{
    const VillageState *v = village_here(sim);
    return v ? &sim->villages.slot[v - sim->villages.slot] : NULL;
}

bool village_command(SimState *sim, u32 arg)
{
    VillageState *v = here_mut(sim);
    u32 op = arg >> 6, who = arg & 63u;
    if (!v) return false;
    switch ((VillageOp)op) {
    case VILLAGE_OP_BOARD:
        if (!village_board_in_reach(sim)) return false;
        v->speaks_with[sim->active_player] = VILLAGE_BOARD;
        return true;
    case VILLAGE_OP_LEAVE:
        v->speaks_with[sim->active_player] = VILLAGE_NOBODY;
        return true;
    case VILLAGE_OP_READ:   /* a note of theirs: what they have to say for a quest */
        if (!village_reads_board(sim) || who >= v->count || v->who[who].gone) return false;
        sim_push_event_flags(sim, SIM_EVENT_VILLAGE_SPEAK, villager_at(sim, &v->who[who]), v->who[who].job, village_is_eldest(v, who) ? 1u : 0u);
        return true;
    default:
        return false;
    }
}

/* ---------------------------------------------------------------- errands */

static bool errand_open(const Errand *e) { return e->kind != ERRAND_NONE && e->step < ERRAND_DONE; }
static bool same_cell(const Errand *e, const Site *s) { return e->cell_x == s->cell_x && e->cell_z == s->cell_z; }

static int free_errand(const Villages *all)
{
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) if (!errand_open(&all->errand[i])) return (int)i;
    return -1;
}

static bool gives_errand(const Villages *all, const VillageState *v, u32 who)
{
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i)
        if (errand_open(&all->errand[i]) && same_cell(&all->errand[i], &v->site) && all->errand[i].giver == who) return true;
    return false;
}

/* The one a letter for this settlement goes to: the watch knows everybody. */
static int recipient_of(const VillageState *v, u32 job)
{
    for (u32 i = 0; i < v->count; ++i) if (!v->who[i].gone && v->who[i].job == job) return (int)i;
    for (u32 i = 0; i < v->count; ++i) if (village_is_eldest(v, i)) return (int)i;
    return -1;
}

static bool errand_letter(const SimState *sim, const VillageState *v, Errand *e)
{
    fx best = FX_INT(30000);
    for (i32 dz = -4; dz <= 4; ++dz)
        for (i32 dx = -4; dx <= 4; ++dx) {
            Site s;
            if ((dx == 0 && dz == 0) || !village_in_cell(sim->world_seed, v->site.cell_x + dx, v->site.cell_z + dz, &s)) continue;
            fx d = sim_distance_xz(v3fx(s.x, 0, s.z), v3fx(v->site.x, 0, v->site.z));
            if (d >= best) continue;
            best = d;
            e->to_x = s.cell_x;
            e->to_z = s.cell_z;
            e->at_x = s.x;
            e->at_z = s.z;
        }
    if (best == FX_INT(30000)) return false;
    e->kind = ERRAND_LETTER;
    e->about = JOB_WATCH;
    e->secret = (u8)((e->giver + e->giver_name) % LETTER_COUNT);
    e->gold = 40 + (u32)(best >> FX_SHIFT) / 8;
    return true;
}

static bool errand_lost(const SimState *sim, const VillageState *v, u32 who, Errand *e)
{
    fx best = FX_INT(30000);
    for (i32 dz = -2; dz <= 2; ++dz)
        for (i32 dx = -2; dx <= 2; ++dx) {
            Site s = world_site(sim->world_seed, v->site.cell_x + dx, v->site.cell_z + dz);
            if (s.kind != SITE_RUIN && s.kind != SITE_CRYPT && s.kind != SITE_CAVE && s.kind != SITE_CASTLE) continue;
            fx d = sim_distance_xz(v3fx(s.x, 0, s.z), v3fx(v->site.x, 0, v->site.z));
            if (d >= best) continue;
            best = d;
            e->to_x = s.cell_x;
            e->to_z = s.cell_z;
            e->at_x = s.x;
            e->at_z = s.z;
        }
    if (best == FX_INT(30000)) return false;
    const Villager *p = &v->who[who];
    e->kind = ERRAND_LOST;
    e->about = p->age_at_start >= 38 ? KIN_CHILD : p->origin == ORIGIN_WIDOW ? KIN_PARTNER : KIN_SIBLING;
    e->about_female = (u8)((p->look >> 3) & 1u);
    if (e->about == KIN_PARTNER) e->about_female = !p->female;
    e->about_name = (u8)(p->name * 7u + 13u);
    e->secret = (u8)((v->site.layout_seed >> 3) + who) % FOUND_COUNT;
    e->gold = 60;
    return true;
}

static bool errand_ground(const SimState *sim, const VillageState *v, Errand *e)
{
    i32 cx = world_encounter_coord(v->site.x), cz = world_encounter_coord(v->site.z);
    fx best = FX_INT(30000);
    for (i32 dz = -3; dz <= 3; ++dz)
        for (i32 dx = -3; dx <= 3; ++dx) {
            WorldEncounter w = world_encounter(sim->world_seed, cx + dx, cz + dz);
            if (w.kind != WORLD_ENCOUNTER_PACK && w.kind != WORLD_ENCOUNTER_ELITE) continue;
            if (sim_encounter_state(sim, w.cell_x, w.cell_z) == ENCOUNTER_STATE_CLEARED) continue;
            fx d = sim_distance_xz(v3fx(w.x, 0, w.z), v3fx(v->site.x, 0, v->site.z));
            if (d >= best) continue;
            best = d;
            e->to_x = w.cell_x;
            e->to_z = w.cell_z;
            e->at_x = w.x;
            e->at_z = w.z;
            e->secret = w.kind;
        }
    if (best == FX_INT(30000)) return false;
    e->kind = ERRAND_GROUND;
    e->gold = e->secret == WORLD_ENCOUNTER_ELITE ? 110 : 70;
    return true;
}

bool village_errand_offer(const SimState *sim, u32 who, Errand *out)
{
    const VillageState *v = village_here(sim);
    if (!v || who >= v->count) return false;
    const Villager *p = &v->who[who];
    if (p->gone || p->job == JOB_CHILD || p->age_at_start < 16 || p->regard <= -30) return false;
    if (p->asked_day == village_day(sim->tick) + 1u || gives_errand(&sim->villages, v, who) || free_errand(&sim->villages) < 0) return false;
    Errand e = {
        .giver = (u8)who, .giver_name = p->name, .giver_female = p->female,
        .cell_x = v->site.cell_x, .cell_z = v->site.cell_z, .home_x = v->site.x, .home_z = v->site.z,
        .at_x = v->site.x, .at_z = v->site.z,
    };
    /* what they ask for comes from what they want, else from their trade */
    u8 order[5];
    u32 n = 0;
    if (p->wish == WISH_LOST)  order[n++] = ERRAND_LOST;
    if (p->wish == WISH_PEACE) order[n++] = ERRAND_PEACE;
    if (p->wish == WISH_WORD || p->wish == WISH_LOVE) order[n++] = ERRAND_LETTER;
    if (p->wish == WISH_SAFE)  order[n++] = ERRAND_HUNT;
    switch ((VillageJob)p->job) {
    case JOB_WATCH:      order[n++] = ERRAND_GROUND; break;
    case JOB_FARMER: case JOB_WOODCUTTER: case JOB_HERBALIST: order[n++] = ERRAND_HUNT; break;
    case JOB_MERCHANT: case JOB_INNKEEPER: case JOB_LIBRARIAN: case JOB_PRIEST: order[n++] = ERRAND_LETTER; break;
    default:             order[n++] = (who + village_day(sim->tick)) % 2 ? ERRAND_GROUND : ERRAND_HUNT; break;
    }
    if (n < ARRAY_COUNT(order)) order[n++] = ERRAND_HUNT;
    for (u32 k = 0; k < n; ++k) {
        Errand t = e;
        bool ok = false;
        switch ((ErrandKind)order[k]) {
        case ERRAND_HUNT:
            t.kind = ERRAND_HUNT;
            t.wanted = (u16)(4u + who % 4u);
            t.gold = 30u + 6u * t.wanted;
            ok = true;
            break;
        case ERRAND_LETTER: ok = errand_letter(sim, v, &t); break;
        case ERRAND_LOST:   ok = errand_lost(sim, v, who, &t); break;
        case ERRAND_GROUND: ok = errand_ground(sim, v, &t); break;
        case ERRAND_PEACE: {
            int foe = p->wish_who != VILLAGE_NOBODY && !v->who[p->wish_who].gone && v->likes[who][p->wish_who] < 0 ? (int)p->wish_who : village_foe_of(v, who);
            if (foe < 0) break;
            t.kind = ERRAND_PEACE;
            t.about = (u8)foe;
            t.about_name = v->who[foe].name;
            t.about_female = v->who[foe].female;
            t.gold = 25;
            ok = true;
            break;
        }
        default: break;
        }
        if (!ok) continue;
        t.gold += 10u * age_years_lived(sim->tick);
        *out = t;
        return true;
    }
    return false;
}

int village_errand_role(const SimState *sim, u32 who, ErrandRole *role)
{
    const VillageState *v = village_here(sim);
    *role = ERRAND_ROLE_NONE;
    if (!v || who >= v->count || v->who[who].gone) return -1;
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) {
        const Errand *e = &sim->villages.errand[i];
        if (!errand_open(e)) continue;
        if (same_cell(e, &v->site) && e->giver == who) { *role = e->step == ERRAND_BACK ? ERRAND_ROLE_REPORT : ERRAND_ROLE_WAITING; return (int)i; }
        if (same_cell(e, &v->site) && e->kind == ERRAND_PEACE && e->step == ERRAND_AWAY && e->about == who) { *role = ERRAND_ROLE_FOE; return (int)i; }
        if (e->kind == ERRAND_LETTER && e->step == ERRAND_AWAY && e->to_x == v->site.cell_x && e->to_z == v->site.cell_z && recipient_of(v, e->about) == (int)who) {
            *role = ERRAND_ROLE_RECIPIENT;
            return (int)i;
        }
    }
    return -1;
}

void village_errand_goal(const Errand *e, fx *x, fx *z)
{
    bool out = e->step == ERRAND_AWAY && (e->kind == ERRAND_LETTER || e->kind == ERRAND_LOST || e->kind == ERRAND_GROUND);
    *x = out ? e->at_x : e->home_x;
    *z = out ? e->at_z : e->home_z;
}

static void errand_step(SimState *sim, u32 index, ErrandStep step)
{
    Errand *e = &sim->villages.errand[index];
    e->step = (u8)step;
    sim_push_event_flags(sim, SIM_EVENT_ERRAND, sim_player(sim)->pos, (i32)index, (u16)step);
}

static void errands_lose_giver(SimState *sim, const VillageState *v, u32 who)
{
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) {
        Errand *e = &sim->villages.errand[i];
        if (errand_open(e) && same_cell(e, &v->site) && (e->giver == who || (e->kind == ERRAND_PEACE && e->about == who))) errand_step(sim, i, ERRAND_FAILED);
    }
}

static Vec3fx beside_mage(const SimState *sim)
{
    const Entity *mage = sim_player(sim);
    Vec3fx at = v3fx_add(mage->pos, v3fx_scale(sim_forward(mage->yaw), FX_RATIO(15, 10)));
    at.y = sim_ground_at(sim, at.x, at.z);
    return at;
}

/* The giver hears how it went. */
static void report(SimState *sim, VillageState *v, u32 index, bool other_way)
{
    Errand *e = &sim->villages.errand[index];
    Villager *p = &v->who[e->giver];
    bool kept = other_way && e->kind == ERRAND_LOST && e->secret == FOUND_DEAD;
    if (kept) {   /* the amulet stays in the mage's bag, and they never learn */
        e->outcome = ERRAND_OUTCOME_KEPT;
        sim_drop_loot_min(sim, beside_mage(sim), 100, RARITY_VIOLET);
        think_of_mage(p, 3);
    } else {
        if (e->kind == ERRAND_LOST) e->outcome = ERRAND_OUTCOME_TRUTH;
        u32 gold = e->outcome == ERRAND_OUTCOME_REFUSED ? e->gold / 2 : e->gold;
        sim_share_gold(sim, sim_player(sim)->pos, gold);
        if (e->kind == ERRAND_LOST || e->kind == ERRAND_GROUND) sim_drop_loot_min(sim, beside_mage(sim), 100, RARITY_BLUE);
        think_of_mage(p, e->outcome == ERRAND_OUTCOME_REFUSED ? 8 : 22);
        remember(sim, v, e->giver, MEMORY_HELPED, VILLAGE_NOBODY);
        tell(sim, v, NEWS_HELPED, e->giver, VILLAGE_NOBODY);
        renown_add(&sim->villages, &v->site, e->outcome == ERRAND_OUTCOME_THREAT ? 2 : 6);
        if (e->kind == ERRAND_LOST && e->secret == FOUND_DEAD) p->quirk = QUIRK_GRIEVING;
        if (p->wish == WISH_LOST || p->wish == WISH_SAFE || p->wish == WISH_WORD || p->wish == WISH_PEACE) p->wish = WISH_NONE;
    }
    p->asked_day = village_day(sim->tick) + 1u;
    sim->villages.errands_done++;
    errand_step(sim, index, ERRAND_DONE);
}

/* The one the giver wants to make up with: talked round, frightened, or not at all. */
static void plead(SimState *sim, VillageState *v, u32 index, bool threaten)
{
    Errand *e = &sim->villages.errand[index];
    Villager *q = &v->who[e->about];
    if (threaten) {
        e->outcome = ERRAND_OUTCOME_THREAT;
        like(v, e->about, e->giver, 25);
        think_of_mage(q, -30);
        renown_add(&sim->villages, &v->site, -4);
    } else {
        i32 chance = 40 + q->regard / 2 + (q->trait[TRAIT_WARMTH] - q->trait[TRAIT_TEMPER]) / 6 + (v->likes[e->about][e->giver] + 100) / 10;
        if (roll(v, 0, 99) < chance) {
            e->outcome = ERRAND_OUTCOME_KIND;
            like(v, e->about, e->giver, 45);
            like(v, e->giver, e->about, 35);
            remember(sim, v, e->about, MEMORY_PEACE, e->giver);
            remember(sim, v, e->giver, MEMORY_PEACE, e->about);
            think_of_mage(q, 6);
            v->peaces++;
        } else {
            e->outcome = ERRAND_OUTCOME_REFUSED;
            think_of_mage(q, -5);
        }
    }
    errand_step(sim, index, ERRAND_BACK);
}

bool village_errand_command(SimState *sim, u32 arg)
{
    VillageState *v = here_mut(sim);
    u32 op = arg >> 6, who = arg & 63u;
    if (!v || who >= v->count || v->who[who].gone || !village_reads_board(sim)) return false;
    Villager *p = &v->who[who];
    ErrandRole role;
    int index = village_errand_role(sim, who, &role);
    switch ((ErrandOp)op) {
    case ERRAND_OP_TAKE: {
        Errand e;
        int slot = free_errand(&sim->villages);
        if (slot < 0 || !village_errand_offer(sim, who, &e)) return false;
        e.tick = sim->tick;
        sim->villages.errand[slot] = e;
        p->asked_day = village_day(sim->tick) + 1u;
        errand_step(sim, (u32)slot, ERRAND_AWAY);
        return true;
    }
    case ERRAND_OP_SETTLE:
    case ERRAND_OP_OTHER: {
        bool other = op == ERRAND_OP_OTHER;
        if (index < 0) return false;
        Errand *e = &sim->villages.errand[index];
        if (role == ERRAND_ROLE_RECIPIENT && !other) {
            think_of_mage(p, 5);
            errand_step(sim, (u32)index, ERRAND_BACK);
            return true;
        }
        if (role == ERRAND_ROLE_FOE) { plead(sim, v, (u32)index, other); return true; }
        if (role == ERRAND_ROLE_REPORT && (!other || (e->kind == ERRAND_LOST && e->secret == FOUND_DEAD))) { report(sim, v, (u32)index, other); return true; }
        return false;
    }
    case ERRAND_OP_STORY: {
        int quest = sim_quest_offered_by(sim, p->job, village_is_eldest(v, who));
        return quest >= 0 && sim_quest_start(sim, (u32)quest);
    }
    default:
        return false;
    }
}

static void errands_update(SimState *sim, u32 first_event)
{
    Villages *all = &sim->villages;
    if (sim->event_count - first_event > SIM_MAX_EVENTS) first_event = sim->event_count - SIM_MAX_EVENTS;
    u32 last_event = sim->event_count;   /* what the errands push themselves is not counted */
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) {
        Errand *e = &all->errand[i];
        if (!errand_open(e) || e->step != ERRAND_AWAY) continue;
        if (e->kind == ERRAND_HUNT && !sim->dungeon.active) {
            for (u32 k = first_event; k != last_event && e->count < e->wanted; ++k) {
                const SimEvent *ev = &sim->events[k % SIM_MAX_EVENTS];
                if (ev->type == SIM_EVENT_MOB_DEATH && ev->amount != MOB_SKELETON && sim_distance_xz(ev->pos, v3fx(e->home_x, 0, e->home_z)) <= ERRAND_NEAR) e->count++;
            }
            if (e->count >= e->wanted) errand_step(sim, i, ERRAND_BACK);
        }
        if (sim->tick % THINK_TICKS != 0 || sim->dungeon.active) continue;
        if (e->kind == ERRAND_LOST) {
            Site s = world_site(sim->world_seed, e->to_x, e->to_z);
            if (sim_party_distance(sim, v3fx(s.x, 0, s.z)) <= s.radius + ERRAND_REACH) errand_step(sim, i, ERRAND_BACK);
        }
        if (e->kind == ERRAND_GROUND && sim_encounter_state(sim, e->to_x, e->to_z) == ENCOUNTER_STATE_CLEARED) errand_step(sim, i, ERRAND_BACK);
    }
}

/* ------------------------------------------------------------------- hash */

static void hash_villager(Hasher *h, const Villager *p)
{
    hasher_u8(h, p->home);
    hasher_u8(h, p->job);
    hasher_u8(h, p->female);
    hasher_u8(h, p->name);
    hasher_u8(h, p->look);
    hasher_u8(h, p->age_at_start);
    hasher_u8(h, p->partner);
    hasher_u8(h, p->parent);
    for (int t = 0; t < TRAIT_COUNT; ++t) hasher_u8(h, p->trait[t]);
    hasher_u8(h, p->quirk);
    hasher_u8(h, p->origin);
    hasher_u8(h, p->wish);
    hasher_u8(h, p->wish_who);
    hasher_u8(h, p->gone);
    for (int n = 0; n < NEED_COUNT; ++n) hasher_u16(h, (u16)p->need[n]);
    hasher_u8(h, p->deed);
    hasher_u8(h, p->place);
    hasher_u8(h, p->there);
    hasher_u8(h, p->bed);
    hasher_u8(h, p->room);
    hasher_u16(h, p->step);
    hasher_u8(h, p->with);
    hasher_u8(h, p->tone);
    hasher_u8(h, p->carry);
    hasher_u8(h, p->round);
    hasher_u8(h, p->bark);
    hasher_u32(h, p->bark_tick);
    hasher_u32(h, p->asked_day);
    hasher_u32(h, p->until_tick);
    hasher_i32(h, p->x);
    hasher_i32(h, p->y);
    hasher_i32(h, p->z);
    hasher_u16(h, p->yaw);
    hasher_u8(h, p->walking);
    hasher_u8(h, p->way);
    hasher_i32(h, p->way_x);
    hasher_i32(h, p->way_z);
    hasher_u8(h, (u8)p->regard);
    hasher_u32(h, p->next_gift_tick);
    hasher_u32(h, p->next_peace_tick);
    hasher_i32(h, p->purse);
    hasher_u8(h, p->pantry);
    hasher_u8(h, p->fuel);
    hasher_u8(h, p->cloth);
    hasher_u8(h, p->roof);
    hasher_u8(h, p->cure);
    hasher_u8(h, p->tool);
    hasher_u8(h, p->trade);
    hasher_u8(h, p->deal);
    hasher_u8(h, p->deal_n);
    hasher_u8(h, p->said);
    hasher_u8(h, p->said_n);
    hasher_u16(h, (u16)p->said_price);
    hasher_u32(h, p->said_tick);
    for (int m = 0; m < VILLAGE_MEMORIES; ++m) {
        hasher_u8(h, p->memory[m].kind);
        hasher_u8(h, p->memory[m].who);
        hasher_u32(h, p->memory[m].tick);
    }
}

static void hash_settlement(Hasher *h, const VillageState *v)
{
    hasher_u8(h, v->site.kind);   /* the rest of the site follows from its cell */
    if (!village_lives(v)) return;
    hasher_u8(h, v->awake);
    hasher_u32(h, v->dozing_since);
    hasher_i32(h, v->site.cell_x);
    hasher_i32(h, v->site.cell_z);
    hasher_u64(h, v->rng.state);
    hasher_u64(h, v->rng.inc);
    hasher_u32(h, v->count);
    market_hash(h, &v->market);
    hasher_u8(h, v->wild);
    hasher_u32(h, v->fright_tick);
    hasher_u32(h, v->quarrels);
    hasher_u32(h, v->warm_talks);
    hasher_u32(h, v->peaces);
    hasher_u32(h, v->weddings);
    hasher_u32(h, v->departures);
    hasher_u8(h, v->hour);
    hasher_u8(h, v->feast_place);
    hasher_u8(h, v->bride);
    hasher_u8(h, v->groom);
    hasher_u32(h, v->feast_until);
    hasher_u32(h, v->scold_tick);
    for (u32 n = 0; n < VILLAGE_NEWS; ++n) {
        hasher_u8(h, v->news[n].kind);
        hasher_u8(h, v->news[n].a);
        hasher_u8(h, v->news[n].b);
        hasher_u32(h, v->news[n].tick);
        hasher_i32(h, v->news[n].cell_x);
        hasher_i32(h, v->news[n].cell_z);
    }
    for (u32 s = 0; s < ARRAY_COUNT(v->speaks_with); ++s) hasher_u8(h, v->speaks_with[s]);
    for (u32 a = 0; a < v->count; ++a) {
        hash_villager(h, &v->who[a]);
        for (u32 b = 0; b < v->count; ++b) hasher_u8(h, (u8)v->likes[a][b]);
    }
}

void village_hash(Hasher *h, const Villages *all)
{
    for (u32 i = 0; i < VILLAGE_SLOTS; ++i) hash_settlement(h, &all->slot[i]);
    for (u32 i = 0; i < VILLAGE_RENOWNS; ++i) {
        const Renown *r = &all->renown[i];
        hasher_u8(h, r->used);
        if (!r->used) continue;
        hasher_i32(h, r->cell_x);
        hasher_i32(h, r->cell_z);
        hasher_u16(h, (u16)r->value);
    }
    hasher_u16(h, (u16)all->fame);
    hasher_u32(h, all->errands_done);
    for (u32 i = 0; i < VILLAGE_ERRANDS; ++i) {
        const Errand *e = &all->errand[i];
        hasher_u8(h, e->kind);
        if (e->kind == ERRAND_NONE) continue;
        hasher_u8(h, e->step);
        hasher_u8(h, e->giver);
        hasher_u8(h, e->giver_name);
        hasher_u8(h, e->giver_female);
        hasher_u8(h, e->about);
        hasher_u8(h, e->about_name);
        hasher_u8(h, e->about_female);
        hasher_u8(h, e->secret);
        hasher_u8(h, e->outcome);
        hasher_u16(h, e->count);
        hasher_u16(h, e->wanted);
        hasher_i32(h, e->cell_x);
        hasher_i32(h, e->cell_z);
        hasher_i32(h, e->home_x);
        hasher_i32(h, e->home_z);
        hasher_i32(h, e->to_x);
        hasher_i32(h, e->to_z);
        hasher_i32(h, e->at_x);
        hasher_i32(h, e->at_z);
        hasher_u32(h, e->gold);
        hasher_u32(h, e->tick);
    }
}
