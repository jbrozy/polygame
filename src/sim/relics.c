#include "relics.h"

static const RelicDef RELICS[RELIC_COUNT] = {
    [RELIC_NONE] = { "", "", "", ITEM_SLOT_COUNT },
    [RELIC_FOURTH_BELL] = {
        "The Fourth Bell",
        "Every 4th cast of a spell deals 100% more damage and goes on no cooldown",
        "Three tolls for the living. The fourth is not for them.",
        ITEM_SLOT_STAFF },
    [RELIC_RIMECALL_ROD] = {
        "Rimecall Rod",
        "Lightning spells chill by 30% and freeze chilled foes",
        "Struck once by a winter storm, it never thawed.",
        ITEM_SLOT_STAFF },
    [RELIC_TOLLING_HOOD] = {
        "Hood of the Tolling Bell",
        "Every spell echoes for 40% of its hit; 20% less cast speed",
        "Each word spoken under it is spoken twice.",
        ITEM_SLOT_HOOD },
    [RELIC_CROWN_OF_SPLINTERS] = {
        "Crown of Splinters",
        "Bolts, strikes and zones split into 2 more for 55% of the hit",
        "A king of shards, broken into many kings.",
        ITEM_SLOT_HOOD },
    [RELIC_PYREKEEPER_SHROUD] = {
        "Pyrekeeper's Shroud",
        "Kills set foes around the dead ablaze for 40%; area spells ignite for 25%",
        "Smells of every village it has burned.",
        ITEM_SLOT_ROBE },
    [RELIC_GRAVEWARDEN_SHROUD] = {
        "Gravewarden's Shroud",
        "Necrotic kills raise a skeleton 30% of the time; necrotic hits leech 4%",
        "The dead it was woven for never stayed buried.",
        ITEM_SLOT_ROBE },
    [RELIC_SHADOWSTRIDE] = {
        "Shadowstride Boots",
        "Dashing casts the spell on the primary slot, if it is ready",
        "They leave footprints a step ahead of you.",
        ITEM_SLOT_BOOTS },
    [RELIC_STILLWATER] = {
        "Stillwater Treads",
        "Standing still: spells deal 40% more damage. Moving: 15% less",
        "The pond does not chase the moon.",
        ITEM_SLOT_BOOTS },
    [RELIC_THUNDERBOUND_COIL] = {
        "Thunderbound Coil",
        "Projectile spells arc to 2 more foes for 45% of the hit",
        "Wound from the wire of a hanged man's bell.",
        ITEM_SLOT_RING },
    [RELIC_SHATTERED_MIRROR] = {
        "Shattered Mirror",
        "Critical hits burst for 60% of the hit around the target",
        "It shows you hurting them. Then it shows it again.",
        ITEM_SLOT_RING },
    [RELIC_SANGUINE_COVENANT] = {
        "Sanguine Covenant",
        "Spells recharge twice as fast; every cast costs 3% of max health",
        "Signed in a hand that was not ink.",
        ITEM_SLOT_AMULET },
    [RELIC_CONVERGING_LENS] = {
        "Converging Lens",
        "Splinters melt into the main hit: 75% of their damage as more damage",
        "Many lights, one burn.",
        ITEM_SLOT_AMULET },
};

const RelicDef *relic_def(RelicId id)
{
    if ((u32)id >= RELIC_COUNT) id = RELIC_NONE;
    return &RELICS[id];
}

RelicId relic_roll(Rng *rng, ItemSlot slot)
{
    RelicId options[RELIC_COUNT];
    u32 n = 0;
    for (u32 r = 1; r < RELIC_COUNT; ++r)
        if (RELICS[r].slot == slot) options[n++] = (RelicId)r;
    if (n == 0) return RELIC_NONE;
    return options[rng_range(rng, 0, (i32)n - 1)];
}

bool relic_worn(const Item equipped[ITEM_SLOT_COUNT], RelicId id)
{
    if (id == RELIC_NONE || (u32)id >= RELIC_COUNT) return false;
    const Item *it = &equipped[RELICS[id].slot];
    return it->present && it->relic == id;
}

static u16 at_least(u16 have, u32 want) { return (u16)PG_MAX((u32)have, want); }

void relic_apply(const Item equipped[ITEM_SLOT_COUNT], u32 loadout_slot, const SpellDef *def,
                 bool still, SpellEffects *eff)
{
    DamageType type = eff->has_element ? (DamageType)eff->element : def->damage_type;
    bool projectile = (def->tags & TAG_PROJECTILE) != 0;
    bool area       = (def->tags & TAG_AREA) != 0;
    bool splits     = def->shape == SPELL_SHAPE_PROJECTILE || def->shape == SPELL_SHAPE_STRIKE ||
                      def->shape == SPELL_SHAPE_ZONE;

    if (relic_worn(equipped, RELIC_RIMECALL_ROD) && type == DAMAGE_LIGHTNING) {
        eff->chill        = at_least(eff->chill, RELIC_RIME_CHILL);
        eff->freeze_ticks = at_least(eff->freeze_ticks, RELIC_RIME_FREEZE_TICKS);
    }
    if (relic_worn(equipped, RELIC_TOLLING_HOOD)) {
        eff->echo_damage      = (u16)(eff->echo_damage + RELIC_TOLL_ECHO);
        eff->more_cast_speed  = (i16)(eff->more_cast_speed + RELIC_TOLL_CAST_SPEED);
    }
    if (relic_worn(equipped, RELIC_CROWN_OF_SPLINTERS) && splits) {
        eff->splinters       = (u8)(eff->splinters + RELIC_CROWN_SPLINTERS);
        eff->splinter_damage = at_least(eff->splinter_damage, RELIC_CROWN_DAMAGE);
    }
    if (relic_worn(equipped, RELIC_PYREKEEPER_SHROUD)) {
        eff->pyre_damage = (u16)(eff->pyre_damage + RELIC_PYRE_DAMAGE);
        if (area) eff->ignite = (u16)(eff->ignite + RELIC_PYRE_IGNITE);
    }
    if (relic_worn(equipped, RELIC_GRAVEWARDEN_SHROUD) && type == DAMAGE_NECROTIC) {
        eff->raise_chance = (u16)PG_MIN((u32)eff->raise_chance + RELIC_GRAVE_RAISE, 100u);
        eff->leech        = (u16)(eff->leech + RELIC_GRAVE_LEECH);
    }
    if (relic_worn(equipped, RELIC_SHADOWSTRIDE) && loadout_slot == 0)
        eff->on_dash = 1;
    if (relic_worn(equipped, RELIC_STILLWATER))
        eff->more_damage = (i16)(eff->more_damage + (still ? RELIC_STILL_MORE : RELIC_STILL_LESS));
    if (relic_worn(equipped, RELIC_THUNDERBOUND_COIL) && projectile) {
        eff->chain_targets = (u8)(eff->chain_targets + RELIC_COIL_ARCS);
        eff->chain_damage  = at_least(eff->chain_damage, RELIC_COIL_DAMAGE);
    }
    if (relic_worn(equipped, RELIC_SANGUINE_COVENANT))
        eff->more_cast_speed = (i16)(eff->more_cast_speed + RELIC_COVENANT_CAST_SPEED);
    /* last, so it sees every splinter the runes and the Crown added */
    if (relic_worn(equipped, RELIC_CONVERGING_LENS) && eff->splinters) {
        u32 folded = (u32)eff->splinters * eff->splinter_damage * RELIC_LENS_EFFICIENCY / 100u;
        eff->more_damage     = (i16)PG_MIN((i32)eff->more_damage + (i32)folded, 2000);
        eff->splinters       = 0;
        eff->splinter_damage = 0;
    }
    /* The Fourth Bell and the Shattered Mirror act on a cast and on a crit:
     * sim_spells.c and sim_craft.c ask relic_worn for them. */
}
