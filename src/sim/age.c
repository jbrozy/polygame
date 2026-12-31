#include "age.h"

#define YEARS_PER_SOCKET 3u

Age age_from_ticks(u32 tick)
{
    Age a;
    a.years  = AGE_START_YEARS + tick / AGE_TICKS_PER_YEAR;
    a.months = (tick % AGE_TICKS_PER_YEAR) * AGE_MONTHS_PER_YEAR / AGE_TICKS_PER_YEAR;
    return a;
}

u32 age_years_lived(u32 tick) { return tick / AGE_TICKS_PER_YEAR; }

u32 age_rune_sockets(u32 tick)
{
    return PG_MIN(1u + age_years_lived(tick) / YEARS_PER_SOCKET, AGE_MAX_RUNE_SOCKETS);
}

u32 age_ticks_until_next_socket(u32 tick)
{
    u32 open = age_rune_sockets(tick);
    if (open >= AGE_MAX_RUNE_SOCKETS) return 0;
    u32 unlock_tick = open * YEARS_PER_SOCKET * AGE_TICKS_PER_YEAR;
    return unlock_tick - tick;
}

void age_add_modifiers(u32 tick, ModifierList *list)
{
    i32 lived = (i32)age_years_lived(tick);

    /* Wisdom: +3% increased damage and +0.25% crit chance per year, forever. */
    if (lived > 0) {
        modlist_add(list, STAT_DAMAGE, MOD_INCREASED, FX_RATIO(3, 100) * lived, 0, SOURCE_AGE, 0);
        modlist_add(list, STAT_CRIT_CHANCE, MOD_FLAT, FX_RATIO(1, 400) * lived, 0, SOURCE_AGE, 0);
    }

    /* Youth: +10% increased move speed at 16, one point less each year. */
    i32 youth = 10 - lived;
    if (youth > 0) modlist_add(list, STAT_MOVE_SPEED, MOD_INCREASED, FX_RATIO(1, 100) * youth, 0, SOURCE_AGE, 0);

    /* Frailty: past 40, -1% increased max health and -0.5% move speed per
     * year, bottoming out at -60% / -30%. */
    i32 frail = (i32)(AGE_START_YEARS + (u32)lived) - (i32)AGE_FRAILTY_YEARS;
    if (frail > 0) {
        i32 years = PG_MIN(frail, 60);
        modlist_add(list, STAT_MAX_HEALTH, MOD_INCREASED, -FX_RATIO(1, 100) * years, 0, SOURCE_AGE, 0);
        modlist_add(list, STAT_MOVE_SPEED, MOD_INCREASED, -FX_RATIO(1, 200) * years, 0, SOURCE_AGE, 0);
    }
}
