#include "economy.h"

const i16 GOOD_BASE[GOOD_COUNT] = {
    [GOOD_GRAIN] = 6, [GOOD_WOOD] = 4, [GOOD_PLANKS] = 12, [GOOD_TOOLS] = 36,
    [GOOD_HERBS] = 8, [GOOD_CLOTH] = 20, [GOOD_ALE] = 3, [GOOD_IRON] = 15, [GOOD_PELTS] = 10,
};

void market_open(Market *m, u32 people, bool town)
{
    *m = (Market){ 0 };
    i16 n = (i16)(people / 2u + 2u);
    static const i16 SHARE[GOOD_COUNT] = { 4, 3, 1, 1, 1, 1, 4, 1, 1 };   /* halves of n */
    for (int g = 0; g < GOOD_COUNT; ++g) {
        m->stock[g] = (i16)(n * SHARE[g] / 2);
        m->price[g] = GOOD_BASE[g];
    }
    m->chest = (i32)people * (town ? 30 : 20);
}

void market_new_day(Market *m)
{
    for (int g = 0; g < GOOD_COUNT; ++g) m->sold[g] = m->made[g] = m->short_of[g] = 0;
}

void market_hour(Market *m, const Demand *d)
{
    for (int g = 0; g < GOOD_COUNT; ++g) {
        i32 base = GOOD_BASE[g], want = d->per_day[g] + 2, have = m->stock[g];
        /* at a day's need on offer the price is the outside one; none at all doubles it */
        i32 target = base * (2 * want + 2) / (have + want + 2);
        target += base * PG_MIN((i32)m->short_of[g], 6) / 6;   /* sent buyers away */
        target = PG_CLAMP(target, PG_MAX(1, base / 3), base * 4);
        i32 p = m->price[g], step = (target - p) / 3;
        if (step == 0 && target != p) step = target > p ? 1 : -1;
        m->price[g] = (i16)(p + step);
    }
}

i32 market_pays(const Market *m, Good g)
{
    i32 fair = PG_MAX(1, m->price[g] * 4 / 5);
    return PG_MIN(fair, PG_MAX(m->chest, 0));
}

i32 market_buy(Market *m, Good g, i32 n, i32 *purse)
{
    i32 price = m->price[g];
    i32 can = PG_MIN(n, (i32)m->stock[g]);
    if (price > 0) can = PG_MIN(can, *purse / price);
    if (can <= 0) { m->short_of[g]++; return 0; }
    m->stock[g] = (i16)(m->stock[g] - can);
    *purse -= can * price;
    m->chest += can * price;
    m->sold[g] = (u16)(m->sold[g] + can);
    return can;
}

i32 market_sell(Market *m, Good g, i32 n, i32 *purse)
{
    i32 pay = 0;
    for (i32 k = 0; k < n; ++k) {
        i32 one = market_pays(m, g);
        pay += one;
        m->chest -= one;
    }
    m->stock[g] = (i16)PG_MIN(m->stock[g] + n, 999);
    m->made[g] = (u16)(m->made[g] + n);
    *purse += pay;
    return pay;
}

i32 market_wage(Market *m, i32 wage, i32 *purse)
{
    i32 paid = PG_CLAMP(m->chest, 0, wage);
    m->chest -= paid;
    *purse += paid;
    return paid;
}

u32 market_trade_outside(Market *m, i32 *purse, bool *in)
{
    /* outside, a merchant buys at five quarters of the base and sells at four fifths */
    i32 best = 0, choice = -1;
    bool buy_in = false;
    for (int g = 0; g < GOOD_COUNT; ++g) {
        i32 cost = GOOD_BASE[g] * 5 / 4, gets = GOOD_BASE[g] * 4 / 5;
        i32 bring = market_pays(m, (Good)g) - cost, take = gets - m->price[g];
        if (bring > best && *purse >= cost) { best = bring; choice = g; buy_in = true; }
        if (take > best && m->stock[g] > 2 && *purse >= m->price[g]) { best = take; choice = g; buy_in = false; }
    }
    if (choice < 0) return GOOD_NONE;
    Good g = (Good)choice;
    if (buy_in) {
        *purse -= GOOD_BASE[g] * 5 / 4;
        market_sell(m, g, 1, purse);
        m->imported++;
    } else {
        if (market_buy(m, g, 1, purse) == 0) return GOOD_NONE;
        *purse += GOOD_BASE[g] * 4 / 5;
        m->exported++;
    }
    *in = buy_in;
    return (u32)g;
}

u32 market_trade_between(Market *a, Market *b, i32 most, i32 *units)
{
    i32 gap = 1, choice = -1;
    for (int g = 0; g < GOOD_COUNT; ++g) {
        i32 d = (a->price[g] - b->price[g]) * 10 / GOOD_BASE[g];
        if (d < 0) d = -d;
        if (d > gap + 2) { gap = d; choice = g; }
    }
    *units = 0;
    if (choice < 0) return GOOD_NONE;
    Good g = (Good)choice;
    Market *cheap = a->price[g] < b->price[g] ? a : b, *dear = cheap == a ? b : a;
    i32 n = PG_MIN(most, cheap->stock[g] - 1);
    if (n <= 0) return GOOD_NONE;
    i32 purse = n * cheap->price[g];   /* the merchants' own money, in and out again */
    n = market_buy(cheap, g, n, &purse);
    market_sell(dear, g, n, &purse);
    *units = n;
    return (u32)g;
}

void market_hash(Hasher *h, const Market *m)
{
    for (int g = 0; g < GOOD_COUNT; ++g) {
        hasher_i32(h, m->stock[g]);
        hasher_i32(h, m->price[g]);
        hasher_u32(h, m->sold[g]);
        hasher_u32(h, m->made[g]);
        hasher_u32(h, m->short_of[g]);
    }
    hasher_i32(h, m->chest);
    hasher_u32(h, m->imported);
    hasher_u32(h, m->exported);
}
