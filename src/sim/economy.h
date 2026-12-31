/* economy.h - what a settlement makes, buys and sells (sim/village.h).
 *
 * Nine goods. Farmers grow grain, woodcutters fell wood, herbalists gather
 * herbs, weavers weave cloth; the carpenter makes planks of wood, the smith
 * tools, the innkeeper brews ale of grain. Iron and pelts nobody here makes: the
 * merchants bring them, and the mages sell what the monsters leave behind.
 * The smith needs iron for a tool, the weaver lines cloth with pelts. A household eats grain, burns wood,
 * wears out cloth, mends its roof with planks, needs herbs when somebody old
 * or small lives there, and a worker wears out their tool.
 *
 * The market is the common store of a settlement: makers sell to it, at four
 * fifths of the price, households buy from it at the full price. The
 * difference stays in the common chest, which pays those who make nothing to
 * sell: the watch, the priest, the librarian. When the chest is empty, makers
 * are paid less; when a good runs short its price climbs, when it piles up
 * the price falls. Merchants buy from the world outside what is dear here and
 * sell out what is cheap, and carry goods between settlements.
 *
 * Integers only, and all of it hashed: sim rules (sim.h). Who walks where to
 * buy and sell is village.c; this file only keeps the books. */
#ifndef PG_ECONOMY_H
#define PG_ECONOMY_H

#include "../core/base.h"
#include "../core/hash.h"

typedef enum Good { GOOD_GRAIN = 0, GOOD_WOOD, GOOD_PLANKS, GOOD_TOOLS, GOOD_HERBS, GOOD_CLOTH, GOOD_ALE, GOOD_IRON, GOOD_PELTS, GOOD_COUNT } Good;
#define GOOD_NONE 0xFFu

#define MEALS_PER_SACK 3   /* one unit of grain feeds a household of one three times */

typedef struct Market {
    i16 stock[GOOD_COUNT];    /* units on offer */
    i16 price[GOOD_COUNT];    /* Heller a unit, to a buyer */
    i32 chest;                /* the common chest */
    u16 sold[GOOD_COUNT];     /* units bought by households today */
    u16 made[GOOD_COUNT];     /* units brought in today */
    u16 short_of[GOOD_COUNT]; /* buyers sent away today: sold out or too dear */
    u32 imported, exported;   /* units, by merchants, this run */
} Market;

/* What a settlement needs of each good a day, from who lives there. */
typedef struct Demand { i32 per_day[GOOD_COUNT]; } Demand;

extern const i16 GOOD_BASE[GOOD_COUNT];   /* the price in the world outside */

void market_open(Market *m, u32 people, bool town);
/* Prices move a third of the way towards what supply and demand say. */
void market_hour(Market *m, const Demand *d);
void market_new_day(Market *m);

static inline i32 market_price(const Market *m, Good g) { return m->price[g]; }
/* What the market pays a maker for one unit: four fifths, or what is left in the chest. */
i32  market_pays(const Market *m, Good g);

/* A household buys `n` units, as many as there are and it can pay for.
 * Returns how many; the purse pays. */
i32  market_buy(Market *m, Good g, i32 n, i32 *purse);
/* A maker brings `n` units; the purse is paid. Returns the pay. */
i32  market_sell(Market *m, Good g, i32 n, i32 *purse);
/* The chest pays a wage; returns what it could. */
i32  market_wage(Market *m, i32 wage, i32 *purse);

/* A merchant trades once with the world outside: buys in what is dearest
 * against its outside price, or sells out what is cheapest. Returns the good
 * moved (GOOD_NONE: nothing worth it); `in` says which way. */
u32  market_trade_outside(Market *m, i32 *purse, bool *in);
/* Merchants carry up to `most` units of the good whose prices differ most
 * from the cheaper market to the dearer. Returns the good, GOOD_NONE: none. */
u32  market_trade_between(Market *a, Market *b, i32 most, i32 *units);

void market_hash(Hasher *h, const Market *m);

#endif
