#include "runes.h"

#define PCT(n) FX_RATIO(n, 100)

static const RuneDef RUNES[RUNE_COUNT] = {
    [RUNE_NONE]   = { .name = "Empty", .lore = "" },
    [RUNE_EMBER]  = { "Ember Rune",  "Coals that never cooled.",
                      { { STAT_DAMAGE, MOD_INCREASED, TAG_PROJECTILE, PCT(30) },
                        { STAT_CAST_SPEED, MOD_INCREASED, 0, -PCT(8) } }, 2 },
    [RUNE_BONE]   = { "Bone Rune",   "Carved from a knuckle of the old dead.",
                      { { STAT_DAMAGE, MOD_INCREASED, TAG_MELEE, PCT(30) },
                        { STAT_AREA, MOD_INCREASED, 0, PCT(15) } }, 2 },
    [RUNE_HOLLOW] = { "Hollow Rune", "It takes something back.",
                      { { STAT_CRIT_CHANCE, MOD_FLAT, 0, PCT(8) },
                        { STAT_MAX_HEALTH, MOD_INCREASED, 0, -PCT(15) } }, 2 },
    [RUNE_WOLF]   = { "Wolf Rune",   "Run with the pack, under the pines.",
                      { { STAT_MOVE_SPEED, MOD_INCREASED, 0, PCT(15) } }, 1 },
    [RUNE_RAVEN]  = { "Raven Rune",  "Swift as a carrion bird.",
                      { { STAT_PROJECTILE_SPEED, MOD_INCREASED, 0, PCT(40) },
                        { STAT_DAMAGE, MOD_INCREASED, TAG_PROJECTILE, PCT(10) } }, 2 },
    [RUNE_WITCH]  = { "Witch Rune",  "Power, paid for in time.",
                      { { STAT_DAMAGE, MOD_MORE, 0, PCT(25) },
                        { STAT_CAST_SPEED, MOD_MORE, 0, -PCT(20) } }, 2 },
    [RUNE_HEARTH] = { "Hearth Rune", "Warmth from a home long gone.",
                      { { STAT_MAX_HEALTH, MOD_FLAT, 0, FX_INT(40) } }, 1 },
    [RUNE_MOON]   = { "Moon Rune",   "Cold light, sharp edges.",
                      { { STAT_CRIT_MULTIPLIER, MOD_FLAT, 0, PCT(50) },
                        { STAT_AREA, MOD_INCREASED, 0, -PCT(15) } }, 2 },
};

const RuneDef *rune_def(RuneId id)
{
    if ((u32)id >= RUNE_COUNT) id = RUNE_NONE;
    return &RUNES[id];
}

void rune_add_modifiers(RuneId id, ModifierList *list)
{
    const RuneDef *d = rune_def(id);
    for (u32 i = 0; i < d->mod_count; ++i) {
        const RuneMod *m = &d->mods[i];
        modlist_add(list, (StatId)m->stat, (ModOp)m->op, m->value, m->required_tags, SOURCE_RUNE, (u32)id);
    }
}
