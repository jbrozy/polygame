/* character.h - turns the player's state into numbers.
 *
 * Collects every modifier the player has (age, gear, runes) into one list and
 * answers questions about it: how fast do I move, how hard does this spell
 * hit, what is my DPS. The sim uses these to play, the character panel uses
 * the very same functions to display, so the tooltip can never lie.
 */
#ifndef PG_CHARACTER_H
#define PG_CHARACTER_H

#include "sim.h"
#include "stats.h"

typedef struct SpellStats {
    i32 hit_damage;        /* before crit and resistances */
    DamageType damage_type;
    u8  penetration;       /* percent of the target's resistance ignored */
    fx  crit_chance;
    fx  crit_multiplier;
    u32 cooldown_ticks;
    fx  projectile_speed;  /* units per tick */
    fx  reach;             /* cone reach beyond the caster's edge */
    fx  average_dps;       /* hit * crit factor * casts per second */
} SpellStats;

void       character_modifiers(const SimState *sim, ModifierList *out);
SpellStats character_spell_stats(const ModifierList *mods, SpellId spell);
SpellStats character_spell_stats_for_def(const ModifierList *mods, const SpellDef *def);
void       spell_def_for_sim(const SimState *sim, SpellId spell, SpellDef *out);
const char *sim_spell_name(const SimState *sim, SpellId spell);
/* The same, with a spell's carved runes (element, cast speed, crit). */
SpellStats character_crafted_stats(const ModifierList *mods, SpellId spell, const SpellEffects *eff);
SpellStats character_crafted_stats_for_def(const ModifierList *mods, const SpellDef *def, const SpellEffects *eff);
/* A loadout slot's spell with its carved runes, as the sim casts it. */
SpellStats character_slot_stats(const SimState *sim, const ModifierList *mods, u32 slot);
fx         character_stat(const ModifierList *mods, StatId stat);
const char *modifier_source_name(const Modifier *m);

#endif
