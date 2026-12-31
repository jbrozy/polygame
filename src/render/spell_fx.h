/* spell_fx.h - what the mage's spells look like: the throw, the thing in
 * flight and where it lands.
 *
 * One rule for every spell, forged ones included. It is all soft light in three
 * tones of the element's colour, and it flows: a spell circle opens at the
 * staff, threads wind about the bolt, what lands swirls outwards. The damage
 * decides how big it is, the tier how many threads and how many points the star
 * in the circle has, and every rune rides along as a small light.
 * Presentation only. */
#ifndef PG_SPELL_FX_H
#define PG_SPELL_FX_H

#include "vfx.h"

#define SPELL_LOOK_RUNES 6

typedef struct SpellLook {
    DamageType element;
    SpellShape shape;
    float power;                  /* 0 = as weak as on the first day, 1 = eleven times that and more */
    float reach, half_angle;      /* cone: metres from the mage's edge, radians */
    int   tier;                   /* forged spells: 0..3 */
    int   rune_count;
    u8    rune[SPELL_LOOK_RUNES]; /* SpellRuneGroup of the runes around the core */
} SpellLook;

/* The spell in a loadout slot (0-based) of a seat. */
SpellLook spell_look_slot(const SimState *s, u32 seat, u32 slot);
/* The one just cast, and the one a bolt or a strike in the world came from. */
SpellLook spell_look_cast(const SimState *s, u32 seat, SpellId spell);
SpellLook spell_look_entity(const SimState *s, const Entity *e);
/* The one behind a SIM_EVENT_STRIKE, _PROJECTILE_POP or _CORPSE_EXPLOSION. */
SpellLook spell_look_event(const SimState *s, const SimEvent *ev);

Color spell_color(DamageType element);
/* What a bolt looks like when it is as strong as this. */
float spell_bolt_radius(const SpellLook *look);

void spell_fx_cast(Vfx *v, const SpellLook *look, Vector3 feet, float yaw, u32 tick);
/* Every frame, inside BeginMode3D. */
void spell_fx_bolt(Vfx *v, const SpellLook *look, u32 id, Vector3 at, Vector3 dir, float time);
void spell_fx_pop(Vfx *v, const SpellLook *look, Vector3 at);
void spell_fx_bounce(Vfx *v, const SpellLook *look, Vector3 at);
/* A strike of any element but lightning (vfx.c has that one). */
void spell_fx_strike(Vfx *v, const SpellLook *look, Vector3 at, float radius);

#endif
