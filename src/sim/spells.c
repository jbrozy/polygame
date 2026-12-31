#include "spells.h"

#include <string.h>

static const SpellDef SPELLS[SPELL_COUNT] = {
    [SPELL_NONE] = { .name = "None" },

    [SPELL_GRAVE_BOLT] = {
        .name                  = "Grave Bolt",
        .text = "A heavy bolt of grave-light that bounces off the ground and trees",
        .shape                 = SPELL_SHAPE_PROJECTILE,
        .tags                  = TAG_PROJECTILE,
        .damage_type           = DAMAGE_NECROTIC,
        .damage                = 18,
        .cooldown_ticks        = 18,              /* 3.3 casts per second */
        .cast_anim_ticks       = 8,
        .projectile_speed      = FX_RATIO(34, 60), /* 34 units per second */
        .projectile_radius     = FX_RATIO(2, 10),
        .projectile_life_ticks = 60,               /* about 34 units of range */
    },

    [SPELL_HEX_SLAM] = {
        .name            = "Hex Slam",
        .text = "Slams the staff down: hits all in front, chains into a spinning finisher",
        .shape           = SPELL_SHAPE_CONE,
        .tags            = TAG_MELEE | TAG_AREA,
        .damage_type     = DAMAGE_PHYSICAL,
        .damage          = 34,
        .cooldown_ticks  = 32,
        .cast_anim_ticks = 10,
        .range           = FX_RATIO(22, 10),
        .cone_cos        = FX_HALF,                /* 60 degree half angle */
    },

    [SPELL_LIGHTNING_STRIKE] = {
        .name            = "Lightning Strike",
        .text = "Calls lightning down on the crosshair after a short warning",
        .shape           = SPELL_SHAPE_STRIKE,
        .tags            = TAG_AREA,
        .damage_type     = DAMAGE_LIGHTNING,
        .damage          = 46,
        .cooldown_ticks  = 54,
        .cast_anim_ticks = 10,
        .range           = FX_RATIO(18, 10),       /* blast radius */
        .cast_range      = FX_INT(14),
        .cone_cos        = FX_RATIO(80, 100),      /* auto-aim within ~37 degrees */
        .delay_ticks     = 18,                     /* 0.3 s: enough to see it coming */
    },

    [SPELL_RAISE_SKELETON] = {
        .name              = "Raise Skeleton",
        .text = "A skeleton claws its way up and fights for 20 s (3 at most)",
        .shape             = SPELL_SHAPE_SUMMON,
        .tags              = TAG_MINION,
        .damage_type       = DAMAGE_PHYSICAL,
        .damage            = 12,                   /* per skeleton swing */
        .cooldown_ticks    = 72,
        .cast_anim_ticks   = 10,
        .summon_life_ticks = 60u * 20u,
        .summon_limit      = 3,
        .summon_kind       = MOB_SKELETON,
    },

    [SPELL_CORPSE_EXPLOSION] = {
        .name                  = "Corpse Explosion",
        .text = "A corpse bursts: the bigger the dead, the bigger the blast",
        .shape                 = SPELL_SHAPE_CORPSE,
        .tags                  = TAG_AREA,
        .damage_type           = DAMAGE_PHYSICAL,
        .damage                = 30,
        .cooldown_ticks        = 30,
        .cast_anim_ticks       = 8,
        .range                 = FX_INT(3),        /* blast radius */
        .cast_range            = FX_INT(16),
        .corpse_health_percent = 15,
    },

    /* Steps through the dark to the crosshair (up to 9 m) and bursts with
     * shadow where it left and where it lands: a gap closer for close-range
     * builds and an escape for casters. */
    [SPELL_UMBRAL_RIFT] = {
        .name            = "Umbral Rift",
        .text = "Step through the dark to the crosshair (9 m); shadow bursts at both ends",
        .shape           = SPELL_SHAPE_BLINK,
        .tags            = TAG_MELEE | TAG_AREA,
        .damage_type     = DAMAGE_PHYSICAL,
        .damage          = 30,
        .cooldown_ticks  = 150,
        .cast_anim_ticks = 10,
        .range           = FX_RATIO(25, 10),       /* burst radius at both ends */
        .cast_range      = FX_INT(9),
    },

    /* A ring of frost bursts out of the mage. It chills everything it
     * touches; whatever was already chilled freezes solid. */
    [SPELL_RIME_NOVA] = {
        .name            = "Rime Nova",
        .text = "A ring of frost around you slows foes; chilled foes freeze solid",
        .shape           = SPELL_SHAPE_NOVA,
        .tags            = TAG_MELEE | TAG_AREA,
        .damage_type     = DAMAGE_COLD,
        .damage          = 26,
        .cooldown_ticks  = 90,
        .cast_anim_ticks = 12,
        .range           = FX_RATIO(45, 10),       /* ring radius from the mage's edge */
        .effect_percent  = 40,                     /* chill */
        .freeze_ticks    = 48,                     /* 0.8 s */
    },

    /* A hole in the world opens at the crosshair. It drags foes towards its
     * centre and gnaws at them, then collapses on whatever it gathered. */
    [SPELL_HOLLOW_MAW] = {
        .name            = "Hollow Maw",
        .text = "A maw drags foes in for 2.5 s, gnaws at them, then collapses for 250%",
        .shape           = SPELL_SHAPE_ZONE,
        .tags            = TAG_AREA,
        .damage_type     = DAMAGE_NECROTIC,
        .damage          = 14,                     /* per pulse */
        .cooldown_ticks  = 300,
        .cast_anim_ticks = 12,
        .range           = FX_INT(4),              /* pull and pulse radius */
        .cast_range      = FX_INT(16),
        .effect_ticks    = 150,                    /* 2.5 s */
        .pulse_ticks     = 30,
        .effect_percent  = 250,                    /* the collapse: 250 % of a pulse */
        .pull            = FX_RATIO(6, 60),        /* 6 units per second */
        .zone_kind       = SPELL_ZONE_MAW,
    },

    /* Held, a beam of soul-light bores through every foe in a line and
     * drinks a little of what it takes. */
    [SPELL_SOUL_SIPHON] = {
        .name            = "Soul Siphon",
        .text = "Hold: a beam bores through every foe in a line and heals you for 6%",
        .shape           = SPELL_SHAPE_BEAM,
        .tags            = TAG_PROJECTILE,
        .damage_type     = DAMAGE_NECROTIC,
        .damage          = 7,
        .cooldown_ticks  = 8,                      /* 7.5 pulses per second while held */
        .cast_anim_ticks = 12,
        .range           = FX_INT(11),             /* beam length */
        .width           = FX_RATIO(4, 10),
        .effect_percent  = 6,                      /* leech */
    },

    /* A cloak of fire: for 6 s it burns everything near the mage and every
     * spell deals more damage. Made for mages who fight up close. */
    [SPELL_EMBER_MANTLE] = {
        .name            = "Ember Mantle",
        .text = "For 6 s you burn all within 3 m and every spell deals 20% more damage",
        .shape           = SPELL_SHAPE_AURA,
        .tags            = TAG_MELEE | TAG_AREA,
        .damage_type     = DAMAGE_FIRE,
        .damage          = 10,                     /* per pulse */
        .cooldown_ticks  = 600,
        .cast_anim_ticks = 14,
        .range           = FX_INT(3),              /* burn radius */
        .effect_ticks    = 360,
        .pulse_ticks     = 30,
        .effect_percent  = 20,                     /* more damage for every spell */
    },

    /* A standing stone crackling with storm, planted at the crosshair. Every
     * 0.6 s it hurls lightning at the nearest foe within 8 m. Two at most. */
    [SPELL_STORM_TOTEM] = {
        .name              = "Storm Totem",
        .text = "Plants a totem that hurls lightning at foes within 8 m for 8 s (2 at most)",
        .shape             = SPELL_SHAPE_ZONE,
        .tags              = TAG_MINION,
        .damage_type       = DAMAGE_LIGHTNING,
        .damage            = 20,                   /* per bolt */
        .cooldown_ticks    = 240,
        .cast_anim_ticks   = 10,
        .range             = FX_INT(8),            /* how far it reaches */
        .cast_range        = FX_INT(12),
        .effect_ticks      = 480,
        .pulse_ticks       = 36,
        .summon_limit      = 2,
        .zone_kind         = SPELL_ZONE_TOTEM,
    },
};

const SpellDef *spell_def(SpellId id)
{
    if ((u32)id >= SPELL_COUNT) id = SPELL_NONE;
    return &SPELLS[id];
}

bool spell_id_is_generated(SpellId id)
{
    return (u32)id >= (u32)SPELL_GENERATED_BASE && (u32)id < (u32)(SPELL_GENERATED_BASE + SPELL_GENERATED_COUNT);
}

int generated_index_for_id(SpellId id)
{
    return spell_id_is_generated(id) ? (int)id - SPELL_GENERATED_BASE : -1;
}

void generated_to_def(const GeneratedSpell *g, SpellDef *out)
{
    memset(out, 0, sizeof *out);
    out->name = g->name;
    out->shape = (SpellShape)g->shape;
    switch (out->shape) {
    case SPELL_SHAPE_PROJECTILE: out->tags = TAG_PROJECTILE; break;
    case SPELL_SHAPE_CONE:       out->tags = TAG_MELEE | TAG_AREA; break;
    case SPELL_SHAPE_SUMMON:     out->tags = TAG_MINION; break;
    case SPELL_SHAPE_BEAM:       out->tags = TAG_PROJECTILE; break;
    default:                     out->tags = TAG_AREA; break;
    }
    out->damage_type = (DamageType)g->damage_type;
    out->damage = g->damage;
    out->cooldown_ticks = g->cooldown_ticks;
    out->cast_anim_ticks = g->cast_anim_ticks;
    out->range = g->range;
    out->cast_range = g->cast_range;
    out->cone_cos = g->cone_cos;
    out->projectile_speed = g->projectile_speed;
    out->projectile_radius = g->projectile_radius;
    out->projectile_life_ticks = g->projectile_life_ticks;
    out->delay_ticks = g->delay_ticks;
    out->summon_life_ticks = g->summon_life_ticks;
    out->summon_limit = g->summon_limit;
    out->summon_kind = g->summon_kind;
    out->corpse_health_percent = g->corpse_health_percent;
}

SpellWeave spell_weave_between(SpellId first, SpellId second)
{
    if (first == SPELL_NONE || second == SPELL_NONE || first == second) return SPELL_WEAVE_NONE;
    if (first == SPELL_GRAVE_BOLT && second == SPELL_HEX_SLAM) return SPELL_WEAVE_GRAVEFIRE;
    if (first == SPELL_HEX_SLAM && second == SPELL_LIGHTNING_STRIKE) return SPELL_WEAVE_CONDUIT;
    if (first == SPELL_LIGHTNING_STRIKE && second == SPELL_HEX_SLAM) return SPELL_WEAVE_THUNDERCLAP;
    if (first == SPELL_RAISE_SKELETON && second == SPELL_CORPSE_EXPLOSION) return SPELL_WEAVE_BONEBLOOM;
    if (first == SPELL_CORPSE_EXPLOSION && second == SPELL_RAISE_SKELETON) return SPELL_WEAVE_SOULARMY;
    return SPELL_WEAVE_FLOW;
}

const char *spell_weave_name(SpellWeave weave)
{
    switch (weave) {
    case SPELL_WEAVE_FLOW:       return "Arcane Weave";
    case SPELL_WEAVE_GRAVEFIRE:  return "Gravefire";
    case SPELL_WEAVE_CONDUIT:    return "Storm Conduit";
    case SPELL_WEAVE_THUNDERCLAP:return "Thunderclap";
    case SPELL_WEAVE_BONEBLOOM:  return "Bone Bloom";
    case SPELL_WEAVE_SOULARMY:   return "Soul Harvest";
    default:                     return "None";
    }
}
