#include "spell_fx.h"

#include "../sim/character.h"
#include "../sim/party.h"

#include <math.h>
#include <raymath.h>

static Vector3 up(Vector3 p, float h) { return (Vector3){ p.x, p.y + h, p.z }; }
static Vector3 out(Vector3 p, float yaw, float dist) { return (Vector3){ p.x + sinf(yaw) * dist, p.y, p.z + cosf(yaw) * dist }; }
static Vector3 along(Vector3 p, Vector3 d, float dist) { return Vector3Add(p, Vector3Scale(d, dist)); }
static Vector3 scatter(Vfx *v, float r)
{
    return (Vector3){ vfx_random(v, -r, r), vfx_random(v, -r, r), vfx_random(v, -r, r) };
}

/* Storm and frost are nearly the same pale blue as numbers on the screen. As
 * light in the dark they have to be told apart: one leans to violet, one to cyan. */
Color spell_color(DamageType element)
{
    switch (element) {
    case DAMAGE_LIGHTNING: return (Color){ 132, 146, 255, 255 };
    case DAMAGE_COLD:      return (Color){ 70, 200, 255, 255 };
    default:               return damage_type_color(element);
    }
}

static Color group_color(u8 group)
{
    switch ((SpellRuneGroup)group) {
    case GROUP_STORM:      return spell_color(DAMAGE_LIGHTNING);
    case GROUP_NECROMANCY: return spell_color(DAMAGE_NECROTIC);
    case GROUP_EMBER:      return spell_color(DAMAGE_FIRE);
    case GROUP_FROST:      return spell_color(DAMAGE_COLD);
    case GROUP_SHADOW:     return (Color){ 160, 96, 255, 255 };
    default:               return (Color){ 240, 220, 170, 255 };
    }
}

/* ------------------------------------------------------------------- looks */

/* Damage doubles many times over in a long run: size follows the doublings. */
static float power_of(SpellShape shape, i32 damage)
{
    static const float FIRST_DAY[SPELL_SHAPE_COUNT] = {
        [SPELL_SHAPE_PROJECTILE] = 18.0f, [SPELL_SHAPE_CONE] = 34.0f, [SPELL_SHAPE_STRIKE] = 46.0f,
        [SPELL_SHAPE_SUMMON] = 12.0f, [SPELL_SHAPE_CORPSE] = 30.0f,
    };
    const float first = shape < SPELL_SHAPE_COUNT && FIRST_DAY[shape] > 0.0f ? FIRST_DAY[shape] : 30.0f;
    return Clamp(log2f(fmaxf((float)damage, 1.0f) / first) / 3.5f, -0.25f, 1.0f);   /* below 0: splinters */
}

SpellLook spell_look_slot(const SimState *s, u32 seat, u32 slot)
{
    SpellLook look = { .element = DAMAGE_NECROTIC };
    if (seat >= s->player_count || slot >= PLAYER_SPELL_SLOTS) return look;
    const PlayerState *ps = sim_seat(s, seat);
    const SpellId id = (SpellId)ps->slot_spell[slot];
    const int forged = generated_index_for_id(id);
    SpellDef def;
    if (forged >= 0) {
        generated_to_def(&ps->crafted_spells[forged], &def);
        look.tier = ps->crafted_spells[forged].tier;
    } else {
        def = *spell_def(id);
    }
    look.shape = def.shape;
    look.element = circle_element(ps->spell_runes[slot], &def);
    look.reach = fx_to_float(def.range);
    look.half_angle = def.shape == SPELL_SHAPE_CONE ? acosf(Clamp(fx_to_float(def.cone_cos), -1.0f, 1.0f)) : PI;
    i32 damage = def.damage;
    if (seat == s->active_player) {   /* gear, age and runes; a companion's are not worth a copy of the run */
        ModifierList mods;
        character_modifiers(s, &mods);
        const SpellStats st = character_slot_stats(s, &mods, slot);
        damage = st.hit_damage;
        look.reach = fx_to_float(st.reach);
    }
    look.power = power_of(def.shape, damage);
    for (int i = CIRCLE_CORE + 1; i < CIRCLE_SLOTS && look.rune_count < SPELL_LOOK_RUNES; ++i) {
        const u8 kind = ps->spell_runes[slot][i].kind;
        if (kind != SRUNE_NONE) look.rune[look.rune_count++] = spell_rune_def((SpellRuneKind)kind)->group;
    }
    return look;
}

SpellLook spell_look_cast(const SimState *s, u32 seat, SpellId spell)
{
    for (u32 i = 0; seat < s->player_count && i < PLAYER_SPELL_SLOTS; ++i)
        if (sim_seat(s, seat)->slot_spell[i] == spell) return spell_look_slot(s, seat, i);
    const SpellDef *def = spell_def(spell < SPELL_COUNT ? spell : SPELL_GRAVE_BOLT);
    return (SpellLook){ .element = def->damage_type, .shape = def->shape, .reach = fx_to_float(def->range), .half_angle = PI };
}

SpellLook spell_look_entity(const SimState *s, const Entity *e)
{
    SpellLook look = spell_look_slot(s, e->seat, (u32)e->cast_slot - 1u);   /* 0, no slot: out of range */
    look.element = (DamageType)e->damage_type;    /* as it was thrown, whatever the slot holds by now */
    look.power = power_of(e->kind == ENTITY_STRIKE ? SPELL_SHAPE_STRIKE : SPELL_SHAPE_PROJECTILE, e->damage);
    return look;
}

SpellLook spell_look_event(const SimState *s, const SimEvent *ev)
{
    SpellLook look = spell_look_slot(s, ev->seat, (u32)(ev->flags & SIM_EVENT_SLOT_MASK) - 1u);
    look.element = sim_event_damage_type(ev->flags);
    return look;
}

/* ------------------------------------------------------------------- light */

/* Everything a spell is made of is light, and all of it in one family of three
 * tones: nearly white where it is hottest, the element's own, and a deeper one
 * it cools to. Nothing hard, nothing grey, no colour from elsewhere. */
typedef struct Tones { Color core, own, deep; } Tones;

static Tones tones_of(DamageType element)
{
    const Color own = spell_color(element);
    switch (element) {
    case DAMAGE_FIRE:      return (Tones){ { 255, 232, 180, 255 }, own, { 210, 52, 20, 255 } };
    case DAMAGE_COLD:      return (Tones){ { 226, 248, 255, 255 }, own, { 40, 84, 220, 255 } };
    case DAMAGE_LIGHTNING: return (Tones){ { 236, 232, 255, 255 }, own, { 104, 50, 226, 255 } };
    case DAMAGE_PHYSICAL:  return (Tones){ { 255, 246, 220, 255 }, own, { 150, 104, 56, 255 } };
    default:               return (Tones){ { 226, 255, 228, 255 }, own, { 16, 140, 112, 255 } };
    }
}

/* How the element's motes move once they are loose: up, down or not at all. */
static float drift_of(DamageType element)
{
    switch (element) {
    case DAMAGE_FIRE:     return -2.2f;
    case DAMAGE_COLD:     return 0.9f;
    case DAMAGE_PHYSICAL: return 1.6f;
    default:              return -0.7f;
    }
}

static Color tone(Vfx *v, const Tones *t)
{
    const float r = vfx_random(v, 0.0f, 1.0f);
    return r < 0.12f ? t->core : r < 0.6f ? t->own : t->deep;
}

/* A soft light at one spot: hot in the middle, wide and deep around it. Life 0: this frame only. */
static void bloom(Vfx *v, const Tones *t, Vector3 at, float size, float life)
{
    const Vector3 still = { 0 };
    if (life <= 0.0f) {
        vfx_spot(v, at, 2.4f * size, ColorAlpha(t->deep, 0.30f));
        vfx_spot(v, at, 1.2f * size, ColorAlpha(t->own, 0.55f));
        vfx_spot(v, at, 0.55f * size, t->core);
        return;
    }
    vfx_glow(v, at, still, life, 2.4f * size, ColorAlpha(t->deep, 0.30f), 0.0f);
    vfx_glow(v, at, still, life, 1.2f * size, ColorAlpha(t->own, 0.45f), 0.0f);
    vfx_glow(v, at, still, life, 0.5f * size, ColorAlpha(t->core, 0.80f), 0.0f);
}

/* Motes that leave `at` in a swirl about the axis `dir`, not every which way. */
static void swirl(Vfx *v, DamageType element, Vector3 at, Vector3 dir, float force, float size, int count)
{
    const Tones t = tones_of(element);
    const Vector3 side = Vector3Normalize(Vector3CrossProduct(dir, fabsf(dir.y) > 0.95f ? (Vector3){ 1, 0, 0 } : (Vector3){ 0, 1, 0 }));
    const Vector3 top = Vector3CrossProduct(side, dir);
    const float start = vfx_random(v, 0.0f, 2.0f * PI);
    for (int i = 0; i < count; ++i) {
        const float a = start + 2.0f * PI * (float)i / (float)count, u = vfx_random(v, 0.6f, 1.0f);
        const Vector3 out_way = Vector3Add(Vector3Scale(side, cosf(a)), Vector3Scale(top, sinf(a)));
        const Vector3 round = Vector3Add(Vector3Scale(side, -sinf(a)), Vector3Scale(top, cosf(a)));
        const Vector3 vel = Vector3Scale(Vector3Add(Vector3Add(Vector3Scale(out_way, 0.55f), Vector3Scale(round, 0.65f)), Vector3Scale(dir, vfx_random(v, -0.35f, 0.75f))), force * u);
        const Vector3 from = Vector3Add(along(at, out_way, size * vfx_random(v, 0.2f, 0.8f)), Vector3Scale(dir, size * vfx_random(v, -0.4f, 0.4f)));
        vfx_glow(v, from, vel, vfx_random(v, 0.35f, 0.7f), size * vfx_random(v, 0.25f, 0.5f), ColorAlpha(tone(v, &t), 0.8f), drift_of(element));
    }
}

/* A veil of light that climbs from a circle on the ground, turning. */
static void veil(Vfx *v, DamageType element, Vector3 at, float radius, float climb, int count)
{
    const Tones t = tones_of(element);
    for (int i = 0; i < count; ++i) {
        const float a = 2.0f * PI * (float)i / (float)count, r = radius * vfx_random(v, 0.55f, 0.95f);
        const Vector3 vel = { -cosf(a) * 0.8f * radius, climb * vfx_random(v, 0.5f, 1.0f), sinf(a) * 0.8f * radius };
        vfx_glow(v, up(out(at, a, r), 0.15f), vel, vfx_random(v, 0.5f, 0.95f), vfx_random(v, 0.10f, 0.24f), ColorAlpha(tone(v, &t), 0.75f), drift_of(element));
    }
}

/* A fine arc of lightning, for storms only. */
static void crackle(Vfx *v, Vector3 at, float reach, float life)
{
    vfx_bolt(v, at, Vector3Add(at, scatter(v, reach)), life, 0.010f, spell_color(DAMAGE_LIGHTNING));
}

/* -------------------------------------------------------------------- throw */

void spell_fx_cast(Vfx *v, const SpellLook *look, Vector3 feet, float yaw, u32 tick)
{
    const Tones t = tones_of(look->element);
    const float p = fmaxf(look->power, 0.0f), big = 1.0f + 0.8f * p + 0.12f * (float)look->tier;
    const Vector3 fwd = { sinf(yaw), 0.0f, cosf(yaw) }, sky = { 0.0f, 1.0f, 0.0f };
    const Vector3 hand = along(up(feet, 1.55f), fwd, 0.9f), tip = up(feet, 2.5f);
    const int n = 10 + (int)(12.0f * p) + 3 * look->tier, star = 3 + look->tier;

    vfx_light(v, hand, t.own, 0.40f * big, 3.0f + 2.5f * p, 0.30f);
    switch (look->shape) {
    case SPELL_SHAPE_CONE: {   /* a blade of the element across the whole arc it hits */
        const float reach = look->reach + 0.4f, half = fminf(look->half_angle, PI), side = tick & 1u ? 1.0f : -1.0f;
        vfx_slash(v, up(feet, 1.0f), yaw, half, reach, side, 0.25f, 0.34f + 0.10f * p, t.own);
        if (look->tier > 0) vfx_slash(v, up(feet, 0.9f), yaw, half * 0.92f, reach * 0.78f, side, 0.2f, 0.42f, t.deep);
        for (int i = 0; i < 2 * n; ++i) {   /* what the blade leaves hanging, moving on the way it went */
            const float u = (float)i / (float)(2 * n - 1) * 2.0f - 1.0f, a = yaw + half * u * side;
            const Vector3 vel = { cosf(a) * 1.8f * side, 0.5f, -sinf(a) * 1.8f * side };
            vfx_glow(v, up(out(feet, a, reach * vfx_random(v, 0.7f, 1.0f)), 1.0f + 0.25f * u), vel, vfx_random(v, 0.3f, 0.65f), 0.13f * big, ColorAlpha(tone(v, &t), 0.7f), drift_of(look->element));
        }
        break;
    }
    case SPELL_SHAPE_STRIKE:   /* the circle opens over the staff, leaning to the eye, and the light goes up through it */
        vfx_sigil(v, tip, Vector3Normalize(along(sky, fwd, -0.7f)), 0.45f * big, star, look->rune_count, 0.55f, t.own);
        bloom(v, &t, tip, 0.30f * big, 0.3f);
        swirl(v, look->element, tip, sky, 3.2f, 0.32f, n);
        break;
    case SPELL_SHAPE_SUMMON:
    case SPELL_SHAPE_CORPSE:   /* drawn out of the ground around the mage */
        vfx_ripple(v, feet, 1.6f * big, 0.4f, 0.45f, 0.5f, t.own);
        veil(v, look->element, feet, 1.1f * big, 2.4f, 2 * n);
        break;
    case SPELL_SHAPE_BEAM:     /* many times a second: the light in the hand only */
        bloom(v, &t, hand, 0.18f, 0.12f);
        break;
    default:                   /* the circle stands before the staff and the bolt leaves through it */
        vfx_sigil(v, hand, fwd, 0.36f * big, star, look->rune_count, 0.36f, ColorAlpha(t.own, 0.75f));
        bloom(v, &t, hand, 0.17f * big, 0.16f);
        swirl(v, look->element, hand, fwd, 2.4f * big, 0.22f, n);
        break;
    }
}

/* ------------------------------------------------------------------- flight */

float spell_bolt_radius(const SpellLook *look) { return 0.15f + 0.17f * look->power + 0.02f * (float)look->tier; }

/* Two axes square to the flight. */
static void frame_of(Vector3 dir, Vector3 *side, Vector3 *top)
{
    *side = Vector3Normalize(Vector3CrossProduct(dir, fabsf(dir.y) > 0.95f ? (Vector3){ 1, 0, 0 } : (Vector3){ 0, 1, 0 }));
    *top = Vector3CrossProduct(*side, dir);
}

static Vector3 on_circle(Vector3 c, Vector3 side, Vector3 top, float r, float a)
{
    return Vector3Add(c, Vector3Add(Vector3Scale(side, cosf(a) * r), Vector3Scale(top, sinf(a) * r)));
}

/* A heart of light with threads that wind about its path: two for every spell
 * and one more for every tier. The runes are small lights that ride along. */
void spell_fx_bolt(Vfx *v, const SpellLook *look, u32 id, Vector3 at, Vector3 dir, float time)
{
    enum { KEYS = 16 };
    const Tones t = tones_of(look->element);
    const float r = spell_bolt_radius(look), p = fmaxf(look->power, 0.0f), phase = time * 15.0f + (float)(id % 64u);
    const float breath = 1.0f + 0.08f * sinf(time * 19.0f + (float)id), life = 0.16f + 0.14f * p + 0.02f * (float)look->tier;
    const u32 key = id * KEYS;
    Vector3 side, top;
    frame_of(dir, &side, &top);

    bloom(v, &t, at, 1.5f * r * breath, 0.0f);
    if (look->element == DAMAGE_COLD || look->element == DAMAGE_PHYSICAL)   /* a longer heart: a shard, a tooth */
        vfx_spot(v, along(at, dir, 0.9f * r), 0.45f * r, t.core);

    vfx_stream(v, key, at, 0.75f * r, life, ColorAlpha(t.own, 0.42f));
    const int threads = 2 + look->tier;
    for (int i = 0; i < threads; ++i) {
        const float a = phase + 2.0f * PI * (float)i / (float)threads, wide = 1.15f * r * (1.0f + 0.25f * sinf(0.37f * phase + (float)i));
        vfx_stream(v, key + 1u + (u32)i, on_circle(at, side, top, wide, a), 0.22f * r + 0.012f, 1.25f * life, ColorAlpha(i & 1 ? t.deep : t.own, 0.9f));
    }
    for (int i = 0; i < look->rune_count; ++i) {     /* its group's colour, tuned to the spell's */
        const Color c = ColorLerp(group_color(look->rune[i]), t.core, 0.35f);
        const Vector3 q = on_circle(at, side, top, 1.9f * r, -0.6f * phase + 2.0f * PI * (float)i / (float)look->rune_count);
        vfx_spot(v, q, 0.05f + 0.15f * r, c);
        vfx_stream(v, key + 8u + (u32)i, q, 0.10f * r + 0.008f, 0.8f * life, ColorAlpha(c, 0.6f));
    }

    vfx_light(v, at, t.own, 0.35f + 0.40f * p, 2.5f + 3.5f * p, 0.0f);
    for (int n = vfx_rate(v, 34.0f + 50.0f * p); n > 0; --n) {   /* dust of light that stays behind */
        const Vector3 q = Vector3Add(along(at, dir, -vfx_random(v, 0.0f, 0.5f)), scatter(v, 0.8f * r));
        vfx_glow(v, q, Vector3Add(Vector3Scale(dir, 1.2f), scatter(v, 0.35f)), vfx_random(v, 0.35f, 0.8f), 0.03f + 0.22f * r * vfx_random(v, 0.5f, 1.0f), ColorAlpha(tone(v, &t), 0.8f), drift_of(look->element));
    }
    if (look->element == DAMAGE_LIGHTNING && vfx_rate(v, 14.0f)) crackle(v, at, 2.6f * r + 0.15f, 0.09f);
}

/* ----------------------------------------------------------------- landing */

void spell_fx_pop(Vfx *v, const SpellLook *look, Vector3 at)
{
    const Tones t = tones_of(look->element);
    const float p = fmaxf(look->power, 0.0f), big = 1.0f + 0.9f * p + 0.12f * (float)look->tier;
    const float a = vfx_random(v, 0.0f, 2.0f * PI);
    const Vector3 lean = Vector3Normalize((Vector3){ sinf(a), 0.6f, cosf(a) }), other = Vector3Normalize((Vector3){ -sinf(a), 0.6f, -cosf(a) });
    const int n = 7 + (int)(7.0f * p) + 2 * look->tier;
    bloom(v, &t, at, 0.36f * big, 0.24f);
    swirl(v, look->element, at, lean, 3.4f * big, 0.45f * big, n);      /* two rings that cross: round from every side */
    swirl(v, look->element, at, other, 2.6f * big, 0.45f * big, n);
    vfx_ripple(v, at, 0.15f, 1.3f * big, 0.45f * big, 0.45f, t.own);
    if (look->element == DAMAGE_LIGHTNING) for (int i = 0; i < 2 + look->tier; ++i) crackle(v, at, 0.8f * big, 0.14f);
    vfx_light(v, at, t.own, 0.9f * big, 3.0f + 3.5f * p, 0.30f);
}

void spell_fx_bounce(Vfx *v, const SpellLook *look, Vector3 at)
{
    const Tones t = tones_of(look->element);
    bloom(v, &t, at, 0.22f, 0.15f);
    swirl(v, look->element, at, (Vector3){ 0.0f, 1.0f, 0.0f }, 2.0f, 0.24f, 7);
}

/* A circle on the ground where it falls, a column of light that breathes out
 * into it and a veil that climbs from its rim. */
void spell_fx_strike(Vfx *v, const SpellLook *look, Vector3 at, float radius)
{
    const Tones t = tones_of(look->element);
    const float p = fmaxf(look->power, 0.0f), big = 1.0f + 0.6f * p + 0.10f * (float)look->tier;
    const Vector3 low = up(at, 0.35f), sky = { 0.0f, 1.0f, 0.0f };
    const int n = 26 + (int)(20.0f * p) + 5 * look->tier;

    vfx_sigil(v, low, sky, 0.9f * radius, 3 + look->tier, look->rune_count, 0.8f, t.own);
    vfx_ripple(v, at, 0.3f, 1.35f * radius, 0.9f * big, 0.6f, t.own);
    for (int i = 0; i < 9; ++i) {     /* wide at the foot, thin where it comes from */
        const float h = (float)i / 8.0f;
        vfx_glow(v, up(at, 0.3f + 6.5f * h), (Vector3){ 0.0f, -2.5f, 0.0f }, 0.30f + 0.10f * (1.0f - h), (0.75f - 0.45f * h) * big, ColorAlpha(h < 0.3f ? t.core : t.own, 0.55f), 0.0f);
    }
    bloom(v, &t, low, 0.55f * big, 0.35f);
    veil(v, look->element, at, radius, 3.6f * big, n);
    swirl(v, look->element, low, sky, 4.0f * big, 0.6f, n / 2);
    if (look->element == DAMAGE_COLD || look->element == DAMAGE_PHYSICAL) vfx_crack(v, at, 0.0f, PI, 0.9f * radius, 0.0f, 1.8f, t.own);
    if (look->element == DAMAGE_FIRE) vfx_crack(v, at, 0.0f, PI, 0.9f * radius, 0.7f * radius, 2.6f, t.own);
    vfx_light(v, up(at, 1.0f), t.own, 1.7f * big, 5.0f + radius, 0.5f);
    vfx_flash(v, 0.08f + 0.10f * p);
}
