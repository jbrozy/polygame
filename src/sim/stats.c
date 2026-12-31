#include "stats.h"

#include <string.h>

static const StatDef STATS[STAT_COUNT] = {
    [STAT_MAX_HEALTH]       = { "Max Health",       FX_INT(100),       FX_INT(1),          FX_INT(30000), false },
    [STAT_MOVE_SPEED]       = { "Move Speed",       FX_ONE,            FX_RATIO(2, 10),    FX_INT(3),     true  },
    [STAT_DAMAGE]           = { "Damage",           0,                 0,                  FX_INT(30000), false },
    [STAT_CAST_SPEED]       = { "Cast Speed",       FX_ONE,            FX_RATIO(1, 10),    FX_INT(10),    true  },
    [STAT_CRIT_CHANCE]      = { "Crit Chance",      FX_RATIO(5, 100),  0,                  FX_RATIO(95, 100), true },
    [STAT_CRIT_MULTIPLIER]  = { "Crit Multiplier",  FX_RATIO(15, 10),  FX_ONE,             FX_INT(100),   true  },
    [STAT_PROJECTILE_SPEED] = { "Projectile Speed", FX_ONE,            FX_RATIO(2, 10),    FX_INT(4),     true  },
    [STAT_AREA]             = { "Area",             FX_ONE,            FX_RATIO(2, 10),    FX_INT(5),     true  },
    [STAT_ITEM_RARITY]      = { "Item Rarity",      FX_ONE,            FX_RATIO(1, 10),    FX_INT(50),    true  },
    [STAT_RES_PHYSICAL]     = { "Physical Res.",    0,                 -FX_ONE,            FX_RATIO(75, 100), true },
    [STAT_RES_NECROTIC]     = { "Necrotic Res.",    0,                 -FX_ONE,            FX_RATIO(75, 100), true },
    [STAT_RES_LIGHTNING]    = { "Lightning Res.",   0,                 -FX_ONE,            FX_RATIO(75, 100), true },
    [STAT_RES_FIRE]         = { "Fire Res.",        0,                 -FX_ONE,            FX_RATIO(75, 100), true },
    [STAT_RES_COLD]         = { "Cold Res.",        0,                 -FX_ONE,            FX_RATIO(75, 100), true },
    [STAT_PENETRATION]      = { "Penetration",      0,                 0,                  FX_RATIO(75, 100), true },
};

const char *damage_type_name(DamageType t)
{
    static const char *NAMES[DAMAGE_TYPE_COUNT] = { "Physical", "Necrotic", "Lightning", "Fire", "Cold" };
    return (u32)t < DAMAGE_TYPE_COUNT ? NAMES[t] : "?";
}

const StatDef *stat_def(StatId id)
{
    assert((u32)id < STAT_COUNT);
    return &STATS[id];
}

void modlist_clear(ModifierList *list) { list->count = 0; }

void modlist_add(ModifierList *list, StatId stat, ModOp op, fx value, u16 required_tags,
                 ModSource source, u32 source_index)
{
    if (list->count >= MODIFIER_LIST_MAX) { assert(!"modifier list full"); return; }
    Modifier *m = &list->mods[list->count++];
    memset(m, 0, sizeof *m);
    m->stat          = (u8)stat;
    m->op            = (u8)op;
    m->source        = (u8)source;
    m->source_index  = (u8)source_index;
    m->required_tags = required_tags;
    m->value         = value;
}

fx stat_compute_with_base(const ModifierList *list, StatId stat, u16 tags, fx base, StatBreakdown *out)
{
    StatBreakdown b = { .base = base, .flat = 0, .increased = 0, .more = FX_ONE };

    /* Array order is fixed, so the "more" product rounds the same way every time. */
    for (u32 i = 0; i < list->count; ++i) {
        const Modifier *m = &list->mods[i];
        if (!modifier_applies(m, stat, tags)) continue;
        switch ((ModOp)m->op) {
        case MOD_FLAT:      b.flat += m->value; break;
        case MOD_INCREASED: b.increased += m->value; break;
        case MOD_MORE:      b.more = fx_mul(b.more, FX_ONE + m->value); break;
        }
    }

    fx inc_factor = PG_MAX(FX_ONE + b.increased, 0);  /* -150% increased cannot go negative */
    fx v = fx_mul(fx_mul(b.base + b.flat, inc_factor), b.more);
    const StatDef *def = stat_def(stat);
    b.final = PG_CLAMP(v, def->min, def->max);

    if (out) *out = b;
    return b.final;
}

fx stat_compute(const ModifierList *list, StatId stat, u16 tags, StatBreakdown *out)
{
    return stat_compute_with_base(list, stat, tags, stat_def(stat)->base, out);
}
