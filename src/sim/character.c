#include "character.h"
#include "sim_internal.h"
#include "crafting.h"

static SpellStats stats_for_def(const ModifierList *base_mods, const SpellDef *def_in, const SpellEffects *eff);

void spell_def_for_sim(const SimState *sim, SpellId spell, SpellDef *out)
{
    int idx = generated_index_for_id(spell);
    if (idx >= 0 && sim && sim->player.crafted_spells[idx].present) {
        generated_to_def(&sim->player.crafted_spells[idx], out);
        return;
    }
    *out = *spell_def(spell);
}

const char *sim_spell_name(const SimState *sim, SpellId spell)
{
    int idx = generated_index_for_id(spell);
    if (idx >= 0 && sim && sim->player.crafted_spells[idx].present) return sim->player.crafted_spells[idx].name;
    return spell_def(spell)->name;
}

static void add_perk_modifiers(const SimState *sim, ModifierList *out)
{
    u32 mask = sim->player.perks_mask;
    if (mask & (1u << PERK_VITALITY)) modlist_add(out, STAT_MAX_HEALTH, MOD_FLAT, FX_INT(18), 0, SOURCE_PERK, PERK_VITALITY);
    if (mask & (1u << PERK_SWIFT)) modlist_add(out, STAT_MOVE_SPEED, MOD_MORE, FX_RATIO(8, 100), 0, SOURCE_PERK, PERK_SWIFT);
    if (mask & (1u << PERK_POTENCY)) modlist_add(out, STAT_DAMAGE, MOD_INCREASED, FX_RATIO(12, 100), 0, SOURCE_PERK, PERK_POTENCY);
    if (mask & (1u << PERK_HASTE)) modlist_add(out, STAT_CAST_SPEED, MOD_MORE, FX_RATIO(10, 100), 0, SOURCE_PERK, PERK_HASTE);
    if (mask & (1u << PERK_CRIT)) modlist_add(out, STAT_CRIT_CHANCE, MOD_FLAT, FX_RATIO(6, 100), 0, SOURCE_PERK, PERK_CRIT);
    if (mask & (1u << PERK_REACH)) modlist_add(out, STAT_AREA, MOD_MORE, FX_RATIO(12, 100), 0, SOURCE_PERK, PERK_REACH);
    if (mask & (1u << PERK_GREED)) modlist_add(out, STAT_ITEM_RARITY, MOD_MORE, FX_RATIO(15, 100), 0, SOURCE_PERK, PERK_GREED);
    if (mask & (1u << PERK_WARD)) {
        for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t)
            modlist_add(out, damage_type_res_stat((DamageType)t), MOD_FLAT, FX_RATIO(5, 100), 0, SOURCE_PERK, PERK_WARD);
    }
    u8 ward = sim->player.camp_level[CAMP_WARD];
    if (ward) {
        for (int t = 0; t < DAMAGE_TYPE_COUNT; ++t)
            modlist_add(out, damage_type_res_stat((DamageType)t), MOD_FLAT,
                        FX_RATIO((i32)ward * 2, 100), 0, SOURCE_PERK, PERK_WARD);
    }
}

void character_modifiers(const SimState *sim, ModifierList *out)
{
    modlist_clear(out);
    age_add_modifiers(sim->tick, out);
    add_perk_modifiers(sim, out);
    for (int s = 0; s < ITEM_SLOT_COUNT; ++s) item_add_modifiers(&sim->player.equipped[s], out);
    armor_add_modifiers(sim->player.equipped, out);
    for (int s = 0; s < ACCESSORY_SLOTS; ++s) accessory_add_modifiers(&sim->player.accessories[s], out);
    u32 open = sim_rune_sockets(sim);
    for (u32 i = 0; i < open; ++i) rune_add_modifiers((RuneId)sim->player.rune_sockets[i], out);
    if (sim->player.haste_ticks > 0)
        modlist_add(out, STAT_MOVE_SPEED, MOD_MORE, FX_RATIO(sim->player.haste, 100), 0, SOURCE_BUFF, SRUNE_HASTE);
    if (sim->player.mantle_ticks > 0 && sim->player.mantle_more)
        modlist_add(out, STAT_DAMAGE, MOD_MORE, FX_RATIO(sim->player.mantle_more, 100), 0, SOURCE_BUFF,
                    SOURCE_BUFF_SPELL_BASE + SPELL_EMBER_MANTLE);
}

fx character_stat(const ModifierList *mods, StatId stat)
{
    return stat_compute(mods, stat, 0, NULL);
}

SpellStats character_spell_stats(const ModifierList *mods, SpellId spell)
{
    return character_crafted_stats(mods, spell, NULL);
}

SpellStats character_spell_stats_for_def(const ModifierList *mods, const SpellDef *def)
{
    return stats_for_def(mods, def, NULL);
}

static SpellStats stats_for_def(const ModifierList *base_mods, const SpellDef *def_in, const SpellEffects *eff)
{
    const SpellDef *def = def_in;
    DamageType type = eff && eff->has_element ? (DamageType)eff->element : def->damage_type;
    u16 tags = (u16)(def->tags | damage_type_tag(type));

    /* The spell's runes join the character's modifiers for this spell only. */
    ModifierList local;
    const ModifierList *mods = base_mods;
    if (eff) {
        local = *base_mods;
        if (eff->more_cast_speed) modlist_add(&local, STAT_CAST_SPEED, MOD_MORE, FX_RATIO(eff->more_cast_speed, 100), 0, SOURCE_SPELL_RUNE, 0);
        if (eff->crit_chance)     modlist_add(&local, STAT_CRIT_CHANCE, MOD_FLAT, FX_RATIO(eff->crit_chance, 100), 0, SOURCE_SPELL_RUNE, 0);
        if (eff->more_damage)     modlist_add(&local, STAT_DAMAGE, MOD_MORE, FX_RATIO(eff->more_damage, 100), 0, SOURCE_SPELL_RUNE, 0);
        mods = &local;
    }

    SpellStats st = { 0 };
    st.damage_type = type;
    st.penetration = (u8)fx_to_int(fx_mul(stat_compute(mods, STAT_PENETRATION, tags, NULL), FX_INT(100)) + FX_HALF);

    fx dmg = stat_compute_with_base(mods, STAT_DAMAGE, tags, FX_INT(def->damage), NULL);
    st.hit_damage      = fx_to_int(dmg + FX_HALF);
    st.crit_chance     = stat_compute(mods, STAT_CRIT_CHANCE, tags, NULL);
    st.crit_multiplier = stat_compute(mods, STAT_CRIT_MULTIPLIER, tags, NULL);

    fx cast_speed = stat_compute(mods, STAT_CAST_SPEED, tags, NULL);
    fx cd = fx_div(FX_INT((i32)def->cooldown_ticks), cast_speed);
    st.cooldown_ticks = (u32)PG_MAX(fx_to_int(cd + FX_HALF), 1);

    st.projectile_speed = fx_mul(def->projectile_speed, stat_compute(mods, STAT_PROJECTILE_SPEED, tags, NULL));
    st.reach            = fx_mul(def->range, stat_compute(mods, STAT_AREA, tags, NULL));

    /* expected damage per hit = hit * (1 + chance * (multiplier - 1)) */
    fx crit_factor = FX_ONE + fx_mul(st.crit_chance, st.crit_multiplier - FX_ONE);
    fx per_hit = fx_mul(FX_INT(st.hit_damage), crit_factor);
    st.average_dps = (fx)(((i64)per_hit * SIM_TICK_RATE) / (i64)st.cooldown_ticks);
    return st;
}

SpellStats character_crafted_stats(const ModifierList *base_mods, SpellId spell, const SpellEffects *eff)
{
    return stats_for_def(base_mods, spell_def(spell), eff);
}

SpellStats character_crafted_stats_for_def(const ModifierList *base_mods, const SpellDef *def, const SpellEffects *eff)
{
    return stats_for_def(base_mods, def, eff);
}

SpellStats character_slot_stats(const SimState *sim, const ModifierList *mods, u32 slot)
{
    if (slot >= PLAYER_SPELL_SLOTS) return character_spell_stats(mods, SPELL_NONE);
    SpellId spell = (SpellId)sim->player.slot_spell[slot];
    SpellDef def;
    spell_def_for_sim(sim, spell, &def);
    SpellEffects eff;
    sim_slot_effects(sim, slot, &eff);   /* spell runes and worn relics */
    return stats_for_def(mods, &def, &eff);
}

const char *modifier_source_name(const Modifier *m)
{
    switch ((ModSource)m->source) {
    case SOURCE_BASE: return "Base";
    case SOURCE_AGE:  return "Age";
    case SOURCE_GEAR: return item_slot_name((ItemSlot)m->source_index);
    case SOURCE_RUNE: return rune_def((RuneId)m->source_index)->name;
    case SOURCE_SPELL_RUNE: return m->source_index ? spell_rune_def((SpellRuneKind)m->source_index)->name : "Spell runes";
    case SOURCE_BUFF:
        if (m->source_index >= SOURCE_BUFF_SPELL_BASE) return spell_def((SpellId)(m->source_index - SOURCE_BUFF_SPELL_BASE))->name;
        return spell_rune_def((SpellRuneKind)m->source_index)->name;
    case SOURCE_PERK: return "Perk";
    case SOURCE_ARMOR_SET: return armor_set_def((ArmorSet)m->source_index)->name;
    }
    return "?";
}
