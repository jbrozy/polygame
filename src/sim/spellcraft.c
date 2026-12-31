#include "spellcraft.h"
#include "age.h"

#define SHAPE(s) (u16)(1u << (s))

#define CORE   CIRCLE_RING_BIT(CIRCLE_RING_CORE)
#define INNER  CIRCLE_RING_BIT(CIRCLE_RING_INNER)
#define MIDDLE CIRCLE_RING_BIT(CIRCLE_RING_MIDDLE)
#define OUTER  CIRCLE_RING_BIT(CIRCLE_RING_OUTER)
#define T EDGE_THORN
#define A EDGE_ARC
#define Z EDGE_TOOTH
#define W EDGE_WAVE

/* name, text, group, type, element, shapes, value at power 100, cast speed,
 * rings it fits, inner edges {left, right}, outer edges {left, right}.
 * Sigils sit in the core: their ports come from circle_core_ports. Ring III
 * pieces have nothing above them, so no outer edges. */
static const SpellRuneDef RUNES[SRUNE_KIND_COUNT] = {
    [SRUNE_NONE]         = { "Empty", "", GROUP_NONE, 0, 0, 0, 0, 0, 0, { 0, 0 }, { 0, 0 } },

    [SRUNE_STORM_SIGIL]  = { "Storm Sigil", "Damage becomes lightning. Hits shock: +%d%% damage taken for 2 s",
                             GROUP_STORM, SRUNE_TYPE_ELEMENT, DAMAGE_LIGHTNING, 0, 15, -5, CORE, { 0, 0 }, { 0, 0 } },
    [SRUNE_CHAIN]        = { "Chain", "Hits arc to 2 more foes within 6 m for %d%% damage",
                             GROUP_STORM, SRUNE_TYPE_FORM, 0, 0, 60, -10, INNER | MIDDLE, { T, W }, { T, A } },
    [SRUNE_STORMCALL]    = { "Stormcall", "Kills call lightning into the nearest foe within 8 m for %d%%",
                             GROUP_STORM, SRUNE_TYPE_TRIGGER, 0, 0, 80, -5, OUTER, { T, T }, { 0, 0 } },

    [SRUNE_GRAVE_SIGIL]  = { "Grave Sigil", "Damage becomes necrotic. %d%% of damage dealt heals you",
                             GROUP_NECROMANCY, SRUNE_TYPE_ELEMENT, DAMAGE_NECROTIC, 0, 5, -5, CORE, { 0, 0 }, { 0, 0 } },
    [SRUNE_RAISE_FALLEN] = { "Raise the Fallen", "Kills raise a skeleton %d%% of the time",
                             GROUP_NECROMANCY, SRUNE_TYPE_TRIGGER, 0, 0, 30, -5, OUTER, { A, A }, { 0, 0 } },

    [SRUNE_EMBER_SIGIL]  = { "Ember Sigil", "Damage becomes fire. Hits burn for %d%% of the hit over 2 s",
                             GROUP_EMBER, SRUNE_TYPE_ELEMENT, DAMAGE_FIRE, 0, 40, -5, CORE, { 0, 0 }, { 0, 0 } },
    [SRUNE_DETONATE]     = { "Detonate", "Hits explode for %d%% damage to other foes within 2 m",
                             GROUP_EMBER, SRUNE_TYPE_FORM, 0, 0, 50, -10, MIDDLE | OUTER, { Z, T }, { Z, W } },
    [SRUNE_PYRE]         = { "Pyre", "Kills set foes within 3 m alight: %d%% of the hit over 2 s",
                             GROUP_EMBER, SRUNE_TYPE_TRIGGER, 0, 0, 60, -5, OUTER, { Z, Z }, { 0, 0 } },

    [SRUNE_RIME_SIGIL]   = { "Rime Sigil", "Damage becomes cold. Hits slow by %d%% for 2 s",
                             GROUP_FROST, SRUNE_TYPE_ELEMENT, DAMAGE_COLD, 0, 30, -5, CORE, { 0, 0 }, { 0, 0 } },
    [SRUNE_SPLINTER]     = { "Splinter", "2 more bolts or strikes beside the first, %d%% damage each",
                             GROUP_FROST, SRUNE_TYPE_FORM, 0, SHAPE(SPELL_SHAPE_PROJECTILE) | SHAPE(SPELL_SHAPE_STRIKE), 60, -15,
                             INNER, { W, W }, { Z, T } },
    [SRUNE_DEEP_FREEZE]  = { "Deep Freeze", "Hits on slowed foes freeze them for %d ms (uses up the slow)",
                             GROUP_FROST, SRUNE_TYPE_TRIGGER, 0, 0, 600, -5, MIDDLE | OUTER, { W, A }, { A, T } },

    [SRUNE_SHADOWSTEP]   = { "Shadowstep", "Dashing casts this spell for free when it is ready",
                             GROUP_SHADOW, SRUNE_TYPE_TRIGGER, 0, 0, 0, -5, OUTER, { W, W }, { 0, 0 } },
    [SRUNE_HASTE]        = { "Umbral Haste", "Casting gives %d%% more move speed for 1.5 s",
                             GROUP_SHADOW, SRUNE_TYPE_FORM, 0, 0, 20, -5, MIDDLE | OUTER, { A, Z }, { T, W } },
    [SRUNE_AMBUSH]       = { "Ambush", "%d%% more damage against foes at full health",
                             GROUP_SHADOW, SRUNE_TYPE_FORM, 0, 0, 50, -5, INNER | MIDDLE | OUTER, { T, A }, { A, Z } },

    [SRUNE_FORCE_STONE]  = { "Force Stone", "%d%% more damage",
                             GROUP_NONE, SRUNE_TYPE_BRIDGE, 0, 0, 8, 0, INNER | MIDDLE | OUTER, { Z, Z }, { T, T } },
    [SRUNE_FOCUS_STONE]  = { "Focus Stone", "+%d%% critical strike chance",
                             GROUP_NONE, SRUNE_TYPE_BRIDGE, 0, 0, 3, 0, INNER | MIDDLE | OUTER, { A, T }, { W, Z } },
    [SRUNE_FLOW_STONE]   = { "Flow Stone", "%d%% more cast speed",
                             GROUP_NONE, SRUNE_TYPE_BRIDGE, 0, 0, 6, 0, INNER | MIDDLE | OUTER, { W, W }, { A, A } },
};

#undef T
#undef A
#undef Z
#undef W

static const SpellRuneGroupDef GROUPS[GROUP_COUNT] = {
    [GROUP_STORM]      = { "Storm",      "+5% crit chance",       "Chain arcs to 2 more foes and loses no damage", 3 },
    [GROUP_NECROMANCY] = { "Necromancy", "+3% life leech",        "The fallen always rise", 2 },
    [GROUP_EMBER]      = { "Ember",      "Hits burn for +25%",    "Detonate 50% wider, Pyre burns twice as hot", 3 },
    [GROUP_FROST]      = { "Frost",      "+15% slow",             "Freeze lasts twice as long, frozen foes take 50% more", 3 },
    [GROUP_SHADOW]     = { "Shadow",     "15% more cast speed",   "Shadowstep casts even while the spell recharges", 3 },
};

/* Per rarity: drop weight and the power range before age. */
static const struct { u16 weight; u16 power_min, power_max; } RARITY_POWER[RARITY_COUNT] = {
    [RARITY_GREEN]  = { 700,  80, 100 },
    [RARITY_BLUE]   = { 250, 100, 125 },
    [RARITY_VIOLET] = {  50, 125, 160 },
};

#define POWER_PERCENT_PER_YEAR 3

const SpellRuneDef *spell_rune_def(SpellRuneKind kind)
{
    if ((u32)kind >= SRUNE_KIND_COUNT) kind = SRUNE_NONE;
    return &RUNES[kind];
}

const SpellRuneGroupDef *spell_rune_group_def(SpellRuneGroup group)
{
    static const SpellRuneGroupDef NONE = { "Bridge", "", "", 3 };
    if ((u32)group >= GROUP_COUNT) return &NONE;
    return &GROUPS[group];
}

i32 spell_rune_value(const SpellRune *rune)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)rune->kind);
    return (i32)(((i64)d->value * rune->power + 50) / 100);
}

bool spell_rune_fits(SpellRuneKind kind, SpellId spell)
{
    if (kind == SRUNE_NONE || (u32)kind >= SRUNE_KIND_COUNT || spell == SPELL_NONE) return false;
    if (spell_id_is_generated(spell)) return true;
    return spell_rune_fits_def(kind, spell_def(spell));
}

bool spell_rune_fits_def(SpellRuneKind kind, const SpellDef *def)
{
    if (kind == SRUNE_NONE || (u32)kind >= SRUNE_KIND_COUNT || !def) return false;
    u16 mask = RUNES[kind].shape_mask;
    return mask == 0 || (mask & SHAPE(def->shape)) != 0;
}

/* ----------------------------------------------------------------- costs */

u32 spellcraft_rebuild_cost(u32 rebuilds)
{
    u32 n = PG_MIN(rebuilds, 1000u);   /* far beyond any run; keeps the product in range */
    return 50u * (1u + n * (n + 1u) / 2u);
}

/* ------------------------------------------------------------------- drops */

void spell_rune_generate(SpellRune *out, Rng *rng, u32 years_lived, fx rarity_bonus)
{
    u32 w[RARITY_COUNT], total = 0;
    for (int r = 0; r < RARITY_COUNT; ++r) {
        u32 base = RARITY_POWER[r].weight;   /* item rarity lifts blue and violet, never green */
        w[r] = r == RARITY_GREEN ? base : (u32)(((u64)base * (u32)rarity_bonus) >> FX_SHIFT);
        total += w[r];
    }
    i32 roll = rng_range(rng, 0, (i32)total - 1);
    Rarity rarity = RARITY_GREEN;
    for (int r = 0; r < RARITY_COUNT; ++r) {
        if (roll < (i32)w[r]) { rarity = (Rarity)r; break; }
        roll -= (i32)w[r];
    }

    *out = (SpellRune){ 0 };
    out->kind   = (u8)rng_range(rng, 1, SRUNE_KIND_COUNT - 1);
    out->rarity = (u8)rarity;
    u32 power = (u32)rng_range(rng, RARITY_POWER[rarity].power_min, RARITY_POWER[rarity].power_max);
    power = power * (100u + POWER_PERCENT_PER_YEAR * PG_MIN(years_lived, 2000u)) / 100u;
    out->power = (u16)PG_MIN(power, 60000u);
}

void spell_rune_promote(SpellRune *rune)
{
    if (rune->kind == SRUNE_NONE || rune->rarity + 1u >= RARITY_COUNT) return;
    u32 from = rune->rarity, to = from + 1u;
    u32 from_mid = (RARITY_POWER[from].power_min + RARITY_POWER[from].power_max) / 2u;
    u32 to_mid   = (RARITY_POWER[to].power_min + RARITY_POWER[to].power_max) / 2u;
    rune->rarity = (u8)to;
    rune->power  = (u16)PG_MIN((u32)rune->power * to_mid / from_mid, 60000u);
}


/* ------------------------------------------------------------------ circle */

static const u8 RING_FIRST[CIRCLE_RING_COUNT] = { 0, 1, 4, 7 };
static const u8 RING_SIZE[CIRCLE_RING_COUNT]  = { 1, 3, 3, 6 };
static const u32 RING_YEARS[CIRCLE_RING_COUNT] = { 0, 0, 6, 15 };

u32 circle_ring_of(u32 slot)
{
    if (slot == CIRCLE_CORE) return CIRCLE_RING_CORE;
    if (slot < 4) return CIRCLE_RING_INNER;
    if (slot < 7) return CIRCLE_RING_MIDDLE;
    return CIRCLE_RING_OUTER;
}

u32 circle_ring_first(u32 ring) { return ring < CIRCLE_RING_COUNT ? RING_FIRST[ring] : CIRCLE_SLOTS; }
u32 circle_ring_size(u32 ring)  { return ring < CIRCLE_RING_COUNT ? RING_SIZE[ring] : 0; }

void circle_slot_arc(u32 slot, i32 *start_deg, i32 *span_deg)
{
    u32 ring = circle_ring_of(slot), i = slot - RING_FIRST[ring];
    switch (ring) {
    case CIRCLE_RING_CORE:   *start_deg = 0;                *span_deg = 360; break;
    case CIRCLE_RING_INNER:  *start_deg = (i32)i * 120 - 60; *span_deg = 120; break;
    case CIRCLE_RING_MIDDLE: *start_deg = (i32)i * 120;      *span_deg = 120; break;
    default:                 *start_deg = (i32)i * 60;       *span_deg = 60;  break;
    }
}

/* What inner edge `w` of a slot rests on: the slot below and which of its
 * outer halves (or which core port). Ring I and Ring III use one inner edge. */
static bool rests_on(u32 slot, u32 w, u32 *below, u32 *half)
{
    u32 ring = circle_ring_of(slot), i = slot - RING_FIRST[ring];
    switch (ring) {
    case CIRCLE_RING_INNER:
        if (w) return false;
        *below = CIRCLE_CORE; *half = i; return true;
    case CIRCLE_RING_MIDDLE:
        *below = RING_FIRST[CIRCLE_RING_INNER] + (w ? (i + 1u) % 3u : i);
        *half = w ? 0u : 1u;
        return true;
    case CIRCLE_RING_OUTER:
        if (w) return false;
        *below = RING_FIRST[CIRCLE_RING_MIDDLE] + i / 2u; *half = i % 2u; return true;
    default:
        return false;
    }
}

u32 circle_below(u32 slot, u8 out[2])
{
    u32 n = 0, below, half;
    for (u32 w = 0; w < 2; ++w)
        if (rests_on(slot, w, &below, &half)) out[n++] = (u8)below;
    return n;
}

u32 circle_above(u32 slot, u8 out[3])
{
    u32 n = 0;
    for (u32 s = 1; s < CIRCLE_SLOTS; ++s) {
        u8 below[2];
        u32 nb = circle_below(s, below);
        for (u32 k = 0; k < nb; ++k)
            if (below[k] == slot) { out[n++] = (u8)s; break; }
    }
    return n;
}

u32 circle_open_rings(u32 tick)
{
    u32 years = age_years_lived(tick), open = 0;
    while (open < CIRCLE_RING_COUNT && years >= RING_YEARS[open]) open++;
    return open;
}

u32 circle_ticks_until_next_ring(u32 tick)
{
    u32 open = circle_open_rings(tick);
    if (open >= CIRCLE_RING_COUNT) return 0;
    return RING_YEARS[open] * AGE_TICKS_PER_YEAR - tick;
}

DamageType circle_element(const SpellRune *circle, const SpellDef *def)
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)circle[CIRCLE_CORE].kind);
    if (circle[CIRCLE_CORE].kind && d->type == SRUNE_TYPE_ELEMENT) return (DamageType)d->element;
    return def ? def->damage_type : DAMAGE_PHYSICAL;
}

void circle_core_ports(DamageType element, u8 out[3])
{
    static const u8 PORTS[DAMAGE_TYPE_COUNT][3] = {
        [DAMAGE_PHYSICAL]  = { EDGE_TOOTH, EDGE_ARC,   EDGE_THORN },
        [DAMAGE_NECROTIC]  = { EDGE_ARC,   EDGE_WAVE,  EDGE_ARC   },
        [DAMAGE_LIGHTNING] = { EDGE_THORN, EDGE_THORN, EDGE_WAVE  },
        [DAMAGE_FIRE]      = { EDGE_THORN, EDGE_TOOTH, EDGE_TOOTH },
        [DAMAGE_COLD]      = { EDGE_WAVE,  EDGE_ARC,   EDGE_TOOTH },
    };
    u32 e = (u32)element < DAMAGE_TYPE_COUNT ? (u32)element : DAMAGE_PHYSICAL;
    for (int i = 0; i < 3; ++i) out[i] = PORTS[e][i];
}

void circle_piece_edges(const SpellRune *piece, u8 in[2], u8 out[2])
{
    const SpellRuneDef *d = spell_rune_def((SpellRuneKind)piece->kind);
    u32 l = piece->flipped ? 1u : 0u, r = 1u - l;
    in[0] = d->edge_in[l];  in[1] = d->edge_in[r];
    out[0] = d->edge_out[l]; out[1] = d->edge_out[r];
    if (piece->rarity >= RARITY_BLUE) in[0] = EDGE_STAR;
    if (piece->rarity >= RARITY_VIOLET) in[1] = EDGE_STAR;
}

u8 circle_outer_edge(const SpellRune *circle, const SpellDef *def, u32 slot, u32 half)
{
    if (slot == CIRCLE_CORE) {
        u8 ports[3];
        circle_core_ports(circle_element(circle, def), ports);
        return half < 3 ? ports[half] : (u8)EDGE_NONE;
    }
    if (slot >= CIRCLE_SLOTS || !circle[slot].kind || half > 1) return EDGE_NONE;
    u8 in[2], out[2];
    circle_piece_edges(&circle[slot], in, out);
    return out[half];
}

bool circle_edges_match(u8 a, u8 b)
{
    if (a == EDGE_NONE || b == EDGE_NONE) return false;
    return a == b || a == EDGE_STAR || b == EDGE_STAR;
}

/* Does the piece in `slot` sit correctly on what is below it? */
static CircleCheck check_below(const SpellRune *circle, const SpellDef *def, u32 slot)
{
    CircleCheck c = { FIT_OK, 0, 0, 0 };
    u8 in[2], out[2];
    circle_piece_edges(&circle[slot], in, out);
    for (u32 w = 0; w < 2; ++w) {
        u32 below, half;
        if (!rests_on(slot, w, &below, &half)) continue;
        if (below != CIRCLE_CORE && !circle[below].kind)
            return (CircleCheck){ FIT_NOTHING_BELOW, (u8)below, 0, in[w] };
        u8 offered = circle_outer_edge(circle, def, below, half);
        if (!circle_edges_match(offered, in[w]))
            return (CircleCheck){ FIT_EDGE_BELOW, (u8)below, offered, in[w] };
    }
    return c;
}

CircleCheck circle_check_place(const SpellRune *circle, const SpellDef *def, u32 open_rings,
                               u32 slot, SpellRune piece)
{
    if (!piece.kind || piece.kind >= SRUNE_KIND_COUNT || slot >= CIRCLE_SLOTS)
        return (CircleCheck){ FIT_EMPTY_PIECE, 0, 0, 0 };
    const SpellRuneDef *d = &RUNES[piece.kind];
    u32 ring = circle_ring_of(slot);
    if (ring >= open_rings) return (CircleCheck){ FIT_LOCKED, 0, 0, 0 };
    if (!(d->ring_mask & CIRCLE_RING_BIT(ring))) return (CircleCheck){ FIT_WRONG_RING, 0, 0, 0 };
    if (!spell_rune_fits_def((SpellRuneKind)piece.kind, def)) return (CircleCheck){ FIT_WRONG_SHAPE, 0, 0, 0 };
    if (d->type != SRUNE_TYPE_BRIDGE)
        for (u32 i = 0; i < CIRCLE_SLOTS; ++i)
            if (i != slot && circle[i].kind == piece.kind) return (CircleCheck){ FIT_TWICE, (u8)i, 0, 0 };

    SpellRune next[CIRCLE_SLOTS];
    for (u32 i = 0; i < CIRCLE_SLOTS; ++i) next[i] = circle[i];
    next[slot] = piece;
    if (slot != CIRCLE_CORE) {
        CircleCheck below = check_below(next, def, slot);
        if (below.fit != FIT_OK) return below;
    }
    u8 above[3];
    u32 n = circle_above(slot, above);
    for (u32 k = 0; k < n; ++k) {
        if (!next[above[k]].kind) continue;
        CircleCheck up = check_below(next, def, above[k]);
        if (up.fit != FIT_OK) return (CircleCheck){ FIT_EDGE_ABOVE, above[k], up.needed, up.offered };
    }
    return (CircleCheck){ FIT_OK, 0, 0, 0 };
}

CircleCheck circle_check_remove(const SpellRune *circle, u32 slot)
{
    if (slot >= CIRCLE_SLOTS || !circle[slot].kind) return (CircleCheck){ FIT_EMPTY_PIECE, 0, 0, 0 };
    u8 above[3];
    u32 n = circle_above(slot, above);
    for (u32 k = 0; k < n; ++k)
        if (circle[above[k]].kind) return (CircleCheck){ FIT_HOLDS_PIECES, above[k], 0, 0 };
    return (CircleCheck){ FIT_OK, 0, 0, 0 };
}

void circle_powered(const SpellRune *circle, const SpellDef *def, bool out[CIRCLE_SLOTS])
{
    out[CIRCLE_CORE] = true;
    for (u32 s = 1; s < CIRCLE_SLOTS; ++s) {   /* slots are numbered from the core out */
        out[s] = false;
        if (!circle[s].kind) continue;
        u8 below[2];
        u32 n = circle_below(s, below);
        bool ok = check_below(circle, def, s).fit == FIT_OK;
        for (u32 k = 0; ok && k < n; ++k) ok = out[below[k]];
        out[s] = ok;
    }
}

bool circle_ring_closed(const SpellRune *circle, u32 ring)
{
    if (ring == CIRCLE_RING_CORE || ring >= CIRCLE_RING_COUNT) return false;
    for (u32 i = 0; i < RING_SIZE[ring]; ++i)
        if (!circle[RING_FIRST[ring] + i].kind) return false;
    return true;
}

static u8 slot_group(const SpellRune *circle, u32 slot)
{
    if (!circle[slot].kind) return GROUP_NONE;
    return RUNES[circle[slot].kind].group;
}

bool circle_resonant(const SpellRune *circle, u32 slot)
{
    if (slot == CIRCLE_CORE || slot >= CIRCLE_SLOTS || !circle[slot].kind) return false;
    u8 group = slot_group(circle, slot);
    if (group == GROUP_NONE) return false;
    u8 below[2];
    u32 n = circle_below(slot, below);
    for (u32 k = 0; k < n; ++k)
        if (slot_group(circle, below[k]) != group) return false;
    return n > 0;
}

const char *circle_edge_name(CircleEdge e)
{
    switch (e) {
    case EDGE_THORN: return "thorn";
    case EDGE_ARC:   return "arc";
    case EDGE_TOOTH: return "tooth";
    case EDGE_WAVE:  return "wave";
    case EDGE_STAR:  return "star";
    case EDGE_NONE: case EDGE_COUNT: break;
    }
    return "none";
}

const char *circle_fit_text(CircleFit fit)
{
    switch (fit) {
    case FIT_OK:            return "fits";
    case FIT_EMPTY_PIECE:   return "nothing there";
    case FIT_LOCKED:        return "this ring opens later in life";
    case FIT_WRONG_RING:    return "does not belong in this ring";
    case FIT_WRONG_SHAPE:   return "does not work with this spell";
    case FIT_TWICE:         return "already in this circle";
    case FIT_NOTHING_BELOW: return "needs a piece below it first";
    case FIT_EDGE_BELOW:    return "its edge does not match the piece below";
    case FIT_EDGE_ABOVE:    return "a piece above would lose its hold";
    case FIT_HOLDS_PIECES:  return "pieces rest on it: take those out first";
    }
    return "?";
}

/* ---------------------------------------------------------------- resolve */

#define RESONANCE_PERCENT 125   /* a piece resting only on its own group */
#define CLOSED_INNER_DAMAGE  115
#define CLOSED_MIDDLE_SPEED  115
#define CLOSED_OUTER_CRIT    10

static u16 add_capped(u32 a, u32 b, u32 cap) { return (u16)PG_MIN(a + b, cap); }

static void resolve_for_def(const SpellRune *circle, const SpellDef *def, SpellEffects *out)
{
    *out = (SpellEffects){ 0 };
    bool seen[SRUNE_KIND_COUNT] = { false };
    bool powered[CIRCLE_SLOTS];
    circle_powered(circle, def, powered);
    i32 cast_speed_product = 10000;   /* "more" multiplies: kept in hundredths of a percent */
    i32 damage_product = 10000;

    for (u32 i = 0; i < CIRCLE_SLOTS; ++i) {
        const SpellRune *r = &circle[i];
        SpellRuneKind kind = (SpellRuneKind)r->kind;
        if (kind == SRUNE_NONE || kind >= SRUNE_KIND_COUNT || !powered[i]) continue;
        const SpellRuneDef *d = &RUNES[kind];
        if (!spell_rune_fits_def(kind, def)) continue;
        if (!(d->ring_mask & CIRCLE_RING_BIT(circle_ring_of(i)))) continue;
        if (d->type != SRUNE_TYPE_BRIDGE && seen[kind]) continue;
        seen[kind] = true;
        u32 v = (u32)PG_MAX(spell_rune_value(r), 0);
        if (circle_resonant(circle, i)) v = v * RESONANCE_PERCENT / 100u;
        if (d->group < GROUP_COUNT) out->group_count[d->group]++;
        cast_speed_product = cast_speed_product * (100 + d->cast_speed) / 100;

        if (d->type == SRUNE_TYPE_ELEMENT && i == CIRCLE_CORE) {
            out->has_element = 1;
            out->element = d->element;
        }
        switch (kind) {
        case SRUNE_STORM_SIGIL:  if (out->element == DAMAGE_LIGHTNING) out->shock = add_capped(out->shock, v, 200); break;
        case SRUNE_GRAVE_SIGIL:  if (out->element == DAMAGE_NECROTIC) out->leech = add_capped(out->leech, v, 50); break;
        case SRUNE_EMBER_SIGIL:  if (out->element == DAMAGE_FIRE) out->ignite = add_capped(out->ignite, v, 1000); break;
        case SRUNE_RIME_SIGIL:   if (out->element == DAMAGE_COLD) out->chill = add_capped(out->chill, v, 80); break;
        case SRUNE_CHAIN:        out->chain_targets = 2; out->chain_damage = (u16)PG_MIN(v, 1000u); break;
        case SRUNE_STORMCALL:    out->stormcall_damage = (u16)PG_MIN(v, 1000u); break;
        case SRUNE_RAISE_FALLEN: out->raise_chance = (u16)PG_MIN(v, 100u); break;
        case SRUNE_DETONATE:     out->detonate_damage = (u16)PG_MIN(v, 1000u); out->detonate_radius = FX_INT(2); break;
        case SRUNE_PYRE:         out->pyre_damage = (u16)PG_MIN(v, 1000u); break;
        case SRUNE_SPLINTER:     out->splinters = 2; out->splinter_damage = (u16)PG_MIN(v, 1000u); break;
        case SRUNE_DEEP_FREEZE:  out->freeze_ticks = (u16)PG_MIN(v * 60u / 1000u, 600u); break;
        case SRUNE_SHADOWSTEP:   out->on_dash = 1; break;
        case SRUNE_HASTE:        out->haste = (u16)PG_MIN(v, 300u); break;
        case SRUNE_AMBUSH:       out->ambush = (u16)PG_MIN(v, 1000u); break;
        case SRUNE_FORCE_STONE:  damage_product = damage_product * (100 + (i32)PG_MIN(v, 200u)) / 100; break;
        case SRUNE_FOCUS_STONE:  out->crit_chance = (i16)(out->crit_chance + (i16)PG_MIN(v, 50u)); break;
        case SRUNE_FLOW_STONE:   cast_speed_product = cast_speed_product * (100 + (i32)PG_MIN(v, 200u)) / 100; break;
        case SRUNE_NONE: case SRUNE_KIND_COUNT: break;
        }
    }

    /* a ring with every segment filled closes and resonates */
    for (u32 ring = CIRCLE_RING_INNER; ring < CIRCLE_RING_COUNT; ++ring) {
        bool closed = true;
        for (u32 i = 0; i < RING_SIZE[ring]; ++i) closed = closed && powered[RING_FIRST[ring] + i];
        if (closed) out->rings_closed |= CIRCLE_RING_BIT(ring);
    }
    if (out->rings_closed & CIRCLE_RING_BIT(CIRCLE_RING_INNER))  damage_product = damage_product * CLOSED_INNER_DAMAGE / 100;
    if (out->rings_closed & CIRCLE_RING_BIT(CIRCLE_RING_MIDDLE)) cast_speed_product = cast_speed_product * CLOSED_MIDDLE_SPEED / 100;
    if (out->rings_closed & CIRCLE_RING_BIT(CIRCLE_RING_OUTER))  out->crit_chance = (i16)(out->crit_chance + CLOSED_OUTER_CRIT);

    /* synergy: two of a group give its bonus, milestone_at (all it has, mostly three) its milestone */
    const u8 *g = out->group_count;
    if (g[GROUP_STORM] >= SPELLCRAFT_BONUS_AT) out->crit_chance += 5;
    if (g[GROUP_STORM] >= GROUPS[GROUP_STORM].milestone_at && out->chain_targets) {
        out->chain_targets += 2;
        out->chain_damage = (u16)PG_MAX(out->chain_damage, 100);
    }
    if (g[GROUP_NECROMANCY] >= SPELLCRAFT_BONUS_AT) out->leech = add_capped(out->leech, 3, 50);
    if (g[GROUP_NECROMANCY] >= GROUPS[GROUP_NECROMANCY].milestone_at) {
        if (out->raise_chance) out->raise_chance = 100;
    }
    if (g[GROUP_EMBER] >= SPELLCRAFT_BONUS_AT) out->ignite = add_capped(out->ignite, 25, 1000);
    if (g[GROUP_EMBER] >= GROUPS[GROUP_EMBER].milestone_at) {
        out->detonate_radius = fx_mul(out->detonate_radius, FX_RATIO(3, 2));
        out->pyre_damage = (u16)PG_MIN(out->pyre_damage * 2u, 2000u);
    }
    if (g[GROUP_FROST] >= SPELLCRAFT_BONUS_AT) out->chill = add_capped(out->chill, 15, 80);
    if (g[GROUP_FROST] >= GROUPS[GROUP_FROST].milestone_at) {
        out->freeze_ticks = (u16)PG_MIN(out->freeze_ticks * 2u, 1200u);
        out->frozen_more_damage = 50;
    }
    if (g[GROUP_SHADOW] >= SPELLCRAFT_BONUS_AT) cast_speed_product = cast_speed_product * 115 / 100;
    if (g[GROUP_SHADOW] >= GROUPS[GROUP_SHADOW].milestone_at && out->on_dash) out->on_dash_ignores_cooldown = 1;

    out->more_cast_speed = (i16)((cast_speed_product - 10000) / 100);
    out->more_damage = (i16)((damage_product - 10000) / 100);
}

void spellcraft_resolve(const SpellRune *circle, SpellId spell, SpellEffects *out)
{
    resolve_for_def(circle, spell_def(spell), out);
}

void spellcraft_resolve_def(const SpellRune *circle, const SpellDef *def, SpellEffects *out)
{
    resolve_for_def(circle, def, out);
}
