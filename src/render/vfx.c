#include "vfx.h"
#include "boss_fx.h"
#include "spell_fx.h"
#include "scar_render.h"
#include "cull.h"
#include "world_render.h"
#include "voxel.h"
#include "../sim/accessories.h"
#include "../sim/mobs.h"
#include "../sim/party.h"
#include "../sim/spells.h"
#include "../sim/tuning.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <raymath.h>
#include <rlgl.h>

/* The game's palette for magic: grave-green for the mage's own power,
 * storm white-blue for lightning, sickly violet for what lives in the woods. */
static const Color GRAVE_GREEN       = { 120, 255, 140, 255 };
static const Color GRAVE_PALE  = { 220, 255, 223, 255 };
static const Color BARK        = { 62, 48, 34, 255 };
static const Color GRAVE_DEEP  = { 40, 140, 70, 255 };
static const Color STORM       = { 170, 210, 255, 255 };
static const Color STORM_CORE  = { 245, 250, 255, 255 };
static const Color WILD_VIOLET      = { 170, 90, 255, 255 };
static const Color WILD_VIOLET_DEEP = { 70, 30, 110, 255 };
static const Color BONE        = { 216, 205, 169, 255 };
static const Color DUST        = { 70, 60, 50, 255 };
static const Color EMBER_RED   = { 255, 70, 50, 255 };
static const Color BLIGHT_GLOW = { 150, 235, 60, 255 };
static const Color BLIGHT_DARK = { 34, 52, 20, 255 };
static const Color HEX_GLOW    = { 200, 90, 255, 255 };
static const Color HEX_DARK    = { 44, 26, 58, 255 };
static const Color FIRE        = { 255, 140, 50, 255 };
static const Color FIRE_DEEP   = { 120, 30, 10, 255 };
static const Color FROST       = { 160, 225, 255, 255 };
static const Color FROST_DEEP  = { 40, 90, 140, 255 };
static const Color COIN_GOLD   = { 240, 200, 90, 255 };
static const Color VOID_EDGE   = { 160, 96, 255, 255 };   /* the rim of the dark: rifts and maws */
static const Color VOID_DEEP   = { 26, 8, 40, 255 };
static const Color SOUL_TEAL   = { 120, 255, 215, 255 };  /* soul-light of the siphon */

Color corruption_color(Corruption kind, bool glow)
{
    switch (kind) {
    case CORRUPTION_BLIGHT: return glow ? BLIGHT_GLOW : BLIGHT_DARK;
    case CORRUPTION_HEX:    return glow ? HEX_GLOW : HEX_DARK;
    default:                return glow ? GRAVE_PALE : DUST;
    }
}

Color puzzle_piece_color(PuzzleKind kind, u32 piece, u8 element)
{
    static const Color VOICES[4] = {   /* the four singing stones */
        { 255, 116, 92, 255 }, { 250, 214, 96, 255 }, { 110, 226, 150, 255 }, { 116, 178, 255, 255 },
    };
    switch (kind) {
    case PUZZLE_BRAZIERS: return FIRE;
    case PUZZLE_CHANT:    return piece < 4 ? VOICES[piece] : (Color){ 214, 196, 255, 255 };
    case PUZZLE_MIRRORS:  return (Color){ 176, 224, 255, 255 };
    case PUZZLE_SEALS:    return ColorLerp(damage_type_color((DamageType)element), WHITE, 0.12f);
    default:              return PUZZLE_GOLD;
    }
}

Color damage_type_color(DamageType type)
{
    switch (type) {
    case DAMAGE_NECROTIC:  return GRAVE_GREEN;
    case DAMAGE_LIGHTNING: return STORM;
    case DAMAGE_FIRE:      return FIRE;
    case DAMAGE_COLD:      return FROST;
    default:               return BONE;
    }
}

#define MAX_PARTICLES 8192
#define SPOT_LIFE     1e-6f   /* a particle of one frame: vfx_draw takes it away again */
#define MAX_BOLTS     48
#define MAX_RINGS     48
#define BOLT_POINTS   22
#define MAX_BEAMS     8
#define MAX_SLASHES   16
#define MAX_CRACKS    24
#define MAX_LIGHTS    32
#define MAX_RIBBONS   6
#define MAX_BODIES    6
#define RIBBON_POINTS 40
#define RIBBON_LIFE   0.22f
#define MAX_STREAMS   64
#define STREAM_POINTS 28
#define MAX_SIGILS    12
#define CRACK_ARMS    9
#define CRACK_JOINTS  7
#define SOOT_RIM      14

typedef enum ParticleKind {
    PARTICLE_GLOW,    /* additive soft dot: embers, souls, sparks */
    PARTICLE_SMOKE,   /* alpha-blended soft dot: dust, mist       */
    PARTICLE_CHUNK,   /* a solid little cube: bone shards, earth  */
    PARTICLE_STREAK,  /* additive, stretched along its velocity: sparks */
} ParticleKind;

typedef struct Particle {
    Vector3 p, v;
    float   age, life;
    float   size0, size1;
    float   gravity;   /* m/s^2 downwards; negative floats up */
    float   drag;      /* fraction of velocity lost per second */
    float   floor_y;   /* chunks come to rest here */
    Color   c0, c1;
    u8      kind;
} Particle;

typedef struct Bolt {
    Vector3 from, to;
    float   age, life, width;
    Color   color;
    u32     seed;
} Bolt;

/* A straight beam of light that wavers: Soul Siphon. */
typedef struct Beam {
    Vector3 from, to;
    float   age, life, width;
    Color   color;
} Beam;

typedef struct Ring {
    Vector3 centre;
    float   r0, r1, width;
    float   age, life;
    Color   color;
    bool    soft;      /* light that fades to both sides, not a band */
} Ring;

/* The arc of a blow, as light: a crescent that runs from one side to the other. */
typedef struct Slash {
    Vector3 centre;
    float   yaw, half, reach, side, tilt;
    float   age, life;
    Color   color;
} Slash;

/* Broken ground. Its lines are laid once, on the land as it is, and only drawn after. */
typedef struct Crack {
    Vector3 arm[CRACK_ARMS][CRACK_JOINTS];
    Vector3 centre, rim[SOOT_RIM];
    int     arms;
    float   soot;
    float   age, life;
    Color   glow;
} Crack;

typedef struct Light {
    Vector3 at;
    Color   color;
    float   strength, reach;
    float   age, life;
    bool    on;
} Light;

/* Where an edge has been, newest last. */
typedef struct Ribbon {
    u32     key;
    int     count;
    Vector3 a[RIBBON_POINTS], b[RIBBON_POINTS];
    float   age[RIBBON_POINTS], heat[RIBBON_POINTS];
    Color   color;
} Ribbon;

/* Where a mote of magic has been, newest last. */
typedef struct Stream {
    u32     key;
    int     count;
    Vector3 p[STREAM_POINTS];
    float   age[STREAM_POINTS];
    float   width, life;
    Color   color;
} Stream;

typedef struct Sigil {
    Vector3 at, side, top;
    float   radius, age, life;
    int     star, marks;
    Color   color;
} Sigil;

/* A felled tree's crown hitting the ground, a moment after the trunk snapped. */
#define MAX_TREE_FALLS 12
typedef struct TreeFall {
    Vector3 base, dir;
    float   wait;          /* seconds until it lands, <= 0: free */
} TreeFall;

struct Vfx {
    TreeFall tree_falls[MAX_TREE_FALLS];
    Particle particles[MAX_PARTICLES];
    u32      particle_count;
    Bolt     bolts[MAX_BOLTS];
    Ring     rings[MAX_RINGS];
    Beam     beams[MAX_BEAMS];
    Slash    slashes[MAX_SLASHES];
    Crack    cracks[MAX_CRACKS];
    Light    lights[MAX_LIGHTS];
    Ribbon   ribbons[MAX_RIBBONS];
    Stream   streams[MAX_STREAMS];
    Sigil    sigils[MAX_SIGILS];
    BossBody bodies[MAX_BODIES];
    Texture2D dot;            /* soft radial gradient for every particle */

    u64   world_seed;
    u64   run_seed;
    bool  in_dungeon;
    float dungeon_floor;      /* valid when in_dungeon: ground rings sit here instead of the surface */
    u32   last_event_count;
    u32   last_tick;
    float frame_dt;           /* the latest vfx_update step, for emitters */
    float flash;              /* lightning, 0..1, decays */
    float hurt;               /* the player was hit, 0..1, decays */
    u32   rng;
};

/* ------------------------------------------------------------ randomness */

static float rnd(Vfx *v)  /* 0..1 */
{
    v->rng ^= v->rng << 13; v->rng ^= v->rng >> 17; v->rng ^= v->rng << 5;
    return (float)(v->rng & 0xFFFFFF) / (float)0x1000000;
}

static float rnd_range(Vfx *v, float lo, float hi) { return lo + (hi - lo) * rnd(v); }

static Vector3 rnd_dir(Vfx *v)  /* uniform on the sphere */
{
    float z = rnd_range(v, -1.0f, 1.0f), a = rnd_range(v, 0.0f, 2.0f * PI);
    float r = sqrtf(1.0f - z * z);
    return (Vector3){ r * cosf(a), z, r * sinf(a) };
}

static Vector3 rnd_up_dir(Vfx *v, float spread)  /* upward cone, spread 0..1 */
{
    Vector3 d = rnd_dir(v);
    d.y = fabsf(d.y) * (1.0f - spread) + spread * d.y;
    return Vector3Normalize((Vector3){ d.x * spread * 2.0f, fabsf(d.y) + 0.2f, d.z * spread * 2.0f });
}

/* --------------------------------------------------------------- spawning */

static Particle *emit(Vfx *v, ParticleKind kind, Vector3 p, Vector3 vel, float life, float size0, float size1,
                      Color c0, Color c1)
{
    if (v->particle_count >= MAX_PARTICLES) return NULL;  /* full: the effect is a little thinner */
    Particle *q = &v->particles[v->particle_count++];
    *q = (Particle){ .p = p, .v = vel, .life = life, .size0 = size0, .size1 = size1, .c0 = c0, .c1 = c1,
                     .kind = (u8)kind, .floor_y = -1e9f };
    return q;
}

static float ground(const Vfx *v, Vector3 p)
{
    if (v->in_dungeon) return v->dungeon_floor;
    float floor;   /* a bridge or a room, up to a metre above p: marks climb with a stair */
    return world_render_floor(v->world_seed, p.x, p.y + 1.0f, p.z, &floor) ? floor : world_render_land(v->world_seed, p.x, p.z);
}

/* Light and marks do not write depth. What is still in the batch does: it has
 * to be drawn before the mask changes, or solid blocks shine through each other. */
static void glow_begin(int blend) { rlDrawRenderBatchActive(); rlDisableDepthMask(); BeginBlendMode(blend); }
static void glow_end(void) { rlDrawRenderBatchActive(); EndBlendMode(); rlEnableDepthMask(); }

static void ground_ring_for(const Vfx *v, Vector3 centre, float radius, float width, Color color)
{
    if (radius <= 0.01f) return;
    int segments = (int)Clamp(radius * 14.0f, 16.0f, 72.0f);
    float inner = fmaxf(0.0f, radius - width * 0.5f), outer = radius + width * 0.5f;
    glow_begin(BLEND_ADDITIVE);
    for (int i = 0; i < segments; ++i) {
        float a0 = 2.0f * PI * (float)i / (float)segments, a1 = 2.0f * PI * (float)(i + 1) / (float)segments;
        Vector3 p[4] = {
            { centre.x + cosf(a0) * inner, 0, centre.z + sinf(a0) * inner },
            { centre.x + cosf(a0) * outer, 0, centre.z + sinf(a0) * outer },
            { centre.x + cosf(a1) * inner, 0, centre.z + sinf(a1) * inner },
            { centre.x + cosf(a1) * outer, 0, centre.z + sinf(a1) * outer },
        };
        for (int k = 0; k < 4; ++k) p[k].y = vfx_land(v, p[k].x, centre.y, p[k].z);
        DrawTriangle3D(p[0], p[1], p[3], color); DrawTriangle3D(p[0], p[3], p[1], color);
        DrawTriangle3D(p[0], p[3], p[2], color); DrawTriangle3D(p[0], p[2], p[3], color);
    }
    glow_end();
}

static void add_bolt(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c)
{
    for (int i = 0; i < MAX_BOLTS; ++i) {
        if (v->bolts[i].life > 0.0f) continue;
        v->bolts[i] = (Bolt){ from, to, 0.0f, life, width, c, (u32)(rnd(v) * 1e6f) + 1u };
        return;
    }
}

static void add_ring(Vfx *v, Vector3 centre, float r0, float r1, float width, float life, Color c)
{
    for (int i = 0; i < MAX_RINGS; ++i) {
        if (v->rings[i].life > 0.0f) continue;
        v->rings[i] = (Ring){ centre, r0, r1, width, 0.0f, life, c, false };
        return;
    }
}

static void add_beam(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c)
{
    int oldest = 0;
    for (int i = 0; i < MAX_BEAMS; ++i) {
        if (v->beams[i].life <= 0.0f) { oldest = i; break; }
        if (v->beams[i].age > v->beams[oldest].age) oldest = i;
    }
    v->beams[oldest] = (Beam){ from, to, 0.0f, life, width, c };
}

static void burst(Vfx *v, Vector3 at, int count, float speed, float life, float size, Color c0, Color c1)
{
    for (int i = 0; i < count; ++i) {
        Particle *q = emit(v, PARTICLE_GLOW, at, Vector3Scale(rnd_dir(v), speed * rnd_range(v, 0.3f, 1.0f)),
                           life * rnd_range(v, 0.6f, 1.2f), size, 0.0f, c0, c1);
        if (q) { q->drag = 2.5f; q->gravity = 2.0f; }
    }
}

static void dust(Vfx *v, Vector3 at, int count, float radius)
{
    for (int i = 0; i < count; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = radius * sqrtf(rnd(v));
        Vector3 p = { at.x + cosf(a) * r, at.y + 0.15f, at.z + sinf(a) * r };
        Vector3 vel = { cosf(a) * rnd_range(v, 0.5f, 2.0f), rnd_range(v, 0.3f, 1.2f), sinf(a) * rnd_range(v, 0.5f, 2.0f) };
        Particle *q = emit(v, PARTICLE_SMOKE, p, vel, rnd_range(v, 0.8f, 1.6f), 0.35f, 1.3f,
                           ColorAlpha(DUST, 0.55f), ColorAlpha(DUST, 0.0f));
        if (q) q->drag = 1.8f;
    }
}

static void chunks(Vfx *v, Vector3 at, int count, float speed, Color c)
{
    float floor_y = ground(v, at) + 0.04f;
    for (int i = 0; i < count; ++i) {
        Vector3 vel = Vector3Scale(rnd_up_dir(v, 0.6f), speed * rnd_range(v, 0.5f, 1.0f));
        Particle *q = emit(v, PARTICLE_CHUNK, at, vel, rnd_range(v, 1.4f, 2.4f), rnd_range(v, 0.05f, 0.11f), 0.05f, c, c);
        if (q) { q->gravity = 14.0f; q->floor_y = floor_y; q->drag = 0.3f; }
    }
}

static void souls(Vfx *v, Vector3 at, int count, Color c)
{
    for (int i = 0; i < count; ++i) {
        Vector3 p = Vector3Add(at, (Vector3){ rnd_range(v, -0.3f, 0.3f), rnd_range(v, 0.3f, 1.2f), rnd_range(v, -0.3f, 0.3f) });
        Vector3 vel = { rnd_range(v, -0.3f, 0.3f), rnd_range(v, 0.8f, 2.2f), rnd_range(v, -0.3f, 0.3f) };
        Particle *q = emit(v, PARTICLE_GLOW, p, vel, rnd_range(v, 1.0f, 2.0f), rnd_range(v, 0.15f, 0.35f), 0.0f,
                           c, ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        if (q) { q->drag = 0.8f; q->gravity = -0.6f; }
    }
}

/* ----------------------------------------------------------------- events */

/* The mage behind an event: whose cast it is, or where a hit came from. */
static const Entity *event_mage(const SimState *s, const SimEvent *ev)
{
    return ev->seat < s->player_count ? sim_seat_entity(s, ev->seat) : sim_player(s);
}

static Vector3 to_v3(Vec3fx p) { return (Vector3){ fx_to_float(p.x), fx_to_float(p.y), fx_to_float(p.z) }; }

static void on_cast(Vfx *v, const SimState *s, const SimEvent *ev, Vector3 at)
{
    const Entity *player = event_mage(s, ev);
    const SpellId spell = (SpellId)ev->amount;
    const u16 flags = ev->flags;
    const SpellLook look = spell_look_cast(s, ev->seat, spell);
    float yaw = angle_to_radians(player->yaw);
    Vector3 fwd = { sinf(yaw), 0.0f, cosf(yaw) };
    Vector3 hand = Vector3Add(at, Vector3Add((Vector3){ 0.0f, 1.6f, 0.0f }, Vector3Scale(fwd, 0.5f)));

    switch (spell) {
    case SPELL_HEX_SLAM: {
        /* grave-green by itself, a sigil in its core burns through */
        const Color own = look.element == DAMAGE_PHYSICAL ? GRAVE_GREEN : damage_type_color(look.element);
        const Color pale = ColorLerp(own, WHITE, 0.7f);
        const float wide = fmaxf(look.reach / fx_to_float(spell_def(SPELL_HEX_SLAM)->range), 0.5f);   /* longer reach, wider light */
        bool finisher = (flags & SIM_EVENT_FLAG_FINISHER) != 0;
        bool dash = (flags & SIM_EVENT_FLAG_DASH_SLASH) != 0;
        Vector3 hit = Vector3Add(at, Vector3Scale(fwd, finisher ? 0.4f : 1.1f));
        hit.y = ground(v, hit);
        if (finisher) {
            /* a full turn: two rings and sparks in every direction */
            add_ring(v, at, 0.25f, 4.4f * wide, 0.5f, 0.55f, COIN_GOLD);
            add_ring(v, at, 0.1f, 3.3f * wide, 0.7f, 0.35f, pale);
            burst(v, Vector3Add(at, (Vector3){ 0, 0.5f, 0 }), 46, 8.0f, 0.55f, 0.16f, COIN_GOLD, ColorAlpha(GRAVE_DEEP, 0.0f));
            dust(v, at, 24, 2.0f);
            chunks(v, at, 14, 6.0f, (Color){ 60, 48, 36, 255 });
            for (int i = 0; i < 40; ++i) {
                float a = (float)i * (2.0f * PI / 40.0f);
                Vector3 dir = { sinf(a), rnd_range(v, 0.1f, 0.5f), cosf(a) };
                Particle *q = emit(v, PARTICLE_GLOW, at, Vector3Scale(dir, rnd_range(v, 4.0f, 8.0f)),
                                   rnd_range(v, 0.3f, 0.6f), 0.15f, 0.0f, COIN_GOLD, ColorAlpha(GRAVE_DEEP, 0.0f));
                if (q) q->drag = 3.0f;
            }
        } else {
            float reach = (dash ? 3.8f : 2.6f) * wide;
            add_ring(v, hit, 0.3f, reach, 0.35f, 0.45f, dash ? pale : own);
            add_ring(v, hit, 0.1f, reach * 0.62f, 0.6f, 0.3f, pale);
            dust(v, hit, dash ? 22 : 14, 1.2f);
            chunks(v, hit, dash ? 12 : 8, 5.0f, (Color){ 60, 48, 36, 255 });
            for (int i = 0; i < (dash ? 40 : 26); ++i) {
                float a = yaw + rnd_range(v, dash ? -1.5f : -1.0f, dash ? 1.5f : 1.0f);
                Vector3 dir = { sinf(a), rnd_range(v, 0.1f, 0.6f), cosf(a) };
                Particle *q = emit(v, PARTICLE_GLOW, hit, Vector3Scale(dir, rnd_range(v, 3.0f, 7.0f)),
                                   rnd_range(v, 0.25f, 0.5f), 0.14f, 0.0f, own, ColorAlpha(GRAVE_DEEP, 0.0f));
                if (q) q->drag = 3.0f;
            }
        }
        if (dash) {
            add_ring(v, at, 0.5f, 3.0f, 0.18f, 0.28f, STORM);
            v->flash = fmaxf(v->flash, 0.22f);
        }
        break;
    }
    case SPELL_RAISE_SKELETON:
        burst(v, hand, 16, 1.5f, 0.6f, 0.14f, GRAVE_GREEN, ColorAlpha(GRAVE_DEEP, 0.0f));
        break;
    case SPELL_CORPSE_EXPLOSION:
        burst(v, hand, 12, 2.0f, 0.4f, 0.12f, WILD_VIOLET, ColorAlpha(GRAVE_GREEN, 0.0f));
        break;
    case SPELL_RIME_NOVA:
        burst(v, Vector3Add(at, (Vector3){ 0.0f, 2.0f, 0.0f }), 14, 2.0f, 0.4f, 0.12f, (Color){ 240, 250, 255, 255 }, ColorAlpha(FROST, 0.0f));
        break;
    case SPELL_HOLLOW_MAW:
        burst(v, hand, 14, 2.0f, 0.45f, 0.13f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
        break;
    case SPELL_STORM_TOTEM: {
        Vector3 tip = Vector3Add(at, (Vector3){ 0.0f, 2.0f, 0.0f });
        burst(v, tip, 12, 2.5f, 0.3f, 0.1f, STORM_CORE, ColorAlpha(STORM, 0.0f));
        break;
    }
    case SPELL_EMBER_MANTLE:
        burst(v, hand, 18, 2.5f, 0.45f, 0.14f, COIN_GOLD, ColorAlpha(FIRE_DEEP, 0.0f));
        break;
    default:   /* bolts, strikes and every forged spell */
        spell_fx_cast(v, &look, at, yaw, ev->tick);
        break;
    }
}

static void on_weave(Vfx *v, Vector3 at, i32 weave, i32 chain)
{
    Color c = GRAVE_PALE, inner = GRAVE_GREEN;
    switch ((SpellWeave)weave) {
    case SPELL_WEAVE_GRAVEFIRE:   c = COIN_GOLD; inner = GRAVE_GREEN; break;
    case SPELL_WEAVE_CONDUIT:     c = STORM; inner = GRAVE_PALE; break;
    case SPELL_WEAVE_THUNDERCLAP: c = COIN_GOLD; inner = STORM; break;
    case SPELL_WEAVE_BONEBLOOM:   c = WILD_VIOLET; inner = GRAVE_GREEN; break;
    case SPELL_WEAVE_SOULARMY:    c = GRAVE_GREEN; inner = COIN_GOLD; break;
    case SPELL_WEAVE_FLOW:        c = GRAVE_PALE; inner = WILD_VIOLET; break;
    default: break;
    }
    float scale = 1.0f + 0.12f * (float)(chain > 0 ? chain - 1 : 0);
    add_ring(v, at, 0.25f, 2.8f * scale, 0.22f, 0.55f, c);
    add_ring(v, at, 0.1f, 1.5f * scale, 0.35f, 0.32f, inner);
    burst(v, Vector3Add(at, (Vector3){ 0.0f, 1.0f, 0.0f }), 18 + chain * 3, 3.5f, 0.55f, 0.12f, c, ColorAlpha(inner, 0.0f));
    souls(v, at, 8 + chain * 2, inner);
    v->flash = fmaxf(v->flash, 0.18f + 0.04f * (float)chain);
}

static void on_strike(Vfx *v, Vector3 at, float radius)
{
    Vector3 sky = { at.x + rnd_range(v, -3.0f, 3.0f), at.y + 26.0f, at.z + rnd_range(v, -3.0f, 3.0f) };
    Vector3 hit = { at.x, at.y + 0.05f, at.z };
    add_bolt(v, sky, hit, 0.32f, 0.09f, STORM);
    add_bolt(v, Vector3Add(sky, (Vector3){ 1.5f, 0.0f, -1.0f }), hit, 0.2f, 0.05f, STORM);
    add_ring(v, at, 0.2f, radius * 1.15f, 0.4f, 0.4f, STORM);
    add_ring(v, at, radius * 0.9f, radius * 0.95f, 0.25f, 2.5f, (Color){ 20, 16, 22, 255 });  /* scorch */
    burst(v, Vector3Add(at, (Vector3){ 0, 0.3f, 0 }), 50, 9.0f, 0.5f, 0.12f, STORM_CORE, ColorAlpha(STORM, 0.0f));
    for (int i = 0; i < 18; ++i) {  /* crawling ground sparks */
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        Vector3 p = { at.x + cosf(a) * radius * rnd(v), at.y + 0.1f, at.z + sinf(a) * radius * rnd(v) };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ cosf(a) * 2.0f, rnd_range(v, 0.0f, 1.5f), sinf(a) * 2.0f },
                           rnd_range(v, 0.2f, 0.7f), 0.1f, 0.0f, STORM, ColorAlpha(WILD_VIOLET, 0.0f));
        if (q) q->drag = 1.0f;
    }
    dust(v, at, 16, radius);
    v->flash = fmaxf(v->flash, 1.0f);
}

static void on_summon(Vfx *v, Vector3 at)
{
    add_ring(v, at, 1.1f, 1.2f, 0.12f, 1.4f, GRAVE_GREEN);
    add_ring(v, at, 0.7f, 0.75f, 0.08f, 1.4f, GRAVE_DEEP);
    add_ring(v, at, 0.0f, 1.3f, 0.5f, 0.5f, GRAVE_PALE);
    for (int i = 0; i < 30; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.0f, 1.1f);
        Vector3 p = { at.x + cosf(a) * r, at.y + 0.1f, at.z + sinf(a) * r };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0.0f, rnd_range(v, 1.0f, 3.5f), 0.0f },
                           rnd_range(v, 0.6f, 1.3f), rnd_range(v, 0.08f, 0.18f), 0.0f, GRAVE_GREEN, ColorAlpha(GRAVE_DEEP, 0.0f));
        if (q) q->drag = 1.2f;
    }
    chunks(v, at, 10, 4.0f, (Color){ 58, 44, 32, 255 });
    dust(v, at, 10, 0.8f);
}

static void on_corpse_explosion(Vfx *v, Vector3 at, float radius, DamageType type)
{
    const Color own = type == DAMAGE_PHYSICAL ? GRAVE_GREEN : damage_type_color(type);
    Vector3 c = Vector3Add(at, (Vector3){ 0.0f, 0.4f, 0.0f });
    add_ring(v, at, 0.3f, radius, 0.22f, 0.45f, WILD_VIOLET);
    add_ring(v, at, 0.2f, radius * 0.7f, 0.35f, 0.3f, own);
    burst(v, c, 40, 8.0f, 0.6f, 0.2f, own, ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
    chunks(v, c, 22, 7.5f, BONE);
    chunks(v, c, 8, 5.0f, (Color){ 90, 40, 70, 255 });
    for (int i = 0; i < 24; ++i) {  /* a sour mist hangs for a moment */
        Vector3 p = Vector3Add(c, Vector3Scale(rnd_dir(v), rnd_range(v, 0.0f, radius * 0.5f)));
        Particle *q = emit(v, PARTICLE_SMOKE, p, Vector3Scale(rnd_dir(v), 1.5f), rnd_range(v, 0.9f, 1.8f),
                           0.6f, 1.8f, ColorAlpha((Color){ 60, 110, 60, 255 }, 0.45f), ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        if (q) q->drag = 2.0f;
    }
    v->flash = fmaxf(v->flash, 0.35f);
}

static void on_mob_attack(Vfx *v, const SimState *s, Vector3 at, MobKind kind)
{
    (void)s;
    switch (kind) {
    case MOB_WISP:
        burst(v, Vector3Add(at, (Vector3){ 0, 1.3f, 0 }), 16, 2.5f, 0.35f, 0.14f, WILD_VIOLET, ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        break;
    case MOB_TROLL: {
        add_ring(v, at, 0.5f, 2.4f, 0.4f, 0.4f, (Color){ 120, 100, 80, 255 });
        dust(v, at, 18, 1.6f);
        chunks(v, at, 10, 5.0f, (Color){ 60, 48, 36, 255 });
        break;
    }
    case MOB_SKELETON:
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 6, 2.0f, 0.25f, 0.08f, GRAVE_GREEN, ColorAlpha(GRAVE_DEEP, 0.0f));
        break;
    default:
        dust(v, at, 4, 0.4f);
        break;
    }
}

/* The creature a damage event was about, for where on its body to burst. */
static const Entity *struck_entity(const SimState *s, Vec3fx at)
{
    const Entity *best = NULL;
    fx best_d = FX_RATIO(6, 10);
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB && e->kind != ENTITY_TRAINING_DUMMY) continue;
        fx d = fx_abs(e->pos.x - at.x) + fx_abs(e->pos.z - at.z);
        if (d < best_d) { best_d = d; best = e; }
    }
    return best;
}

/* A flash where it struck: a hot core and a wider, softer halo. */
static void impact_star(Vfx *v, Vector3 at, float size, Color c)
{
    emit(v, PARTICLE_GLOW, at, (Vector3){ 0 }, 0.075f, size, size * 0.3f, ColorLerp(c, WHITE, 0.75f), ColorAlpha(c, 0.0f));
    emit(v, PARTICLE_GLOW, at, (Vector3){ 0 }, 0.16f, size * 1.7f, size * 0.4f, ColorAlpha(c, 0.45f), ColorAlpha(c, 0.0f));
}

/* Sparks thrown along `dir`, spread by `spread` (0 a needle, 1 a fan). */
static void sparks(Vfx *v, Vector3 at, Vector3 dir, int count, float spread, float speed, Color c)
{
    for (int i = 0; i < count; ++i) {
        Vector3 d = Vector3Normalize(Vector3Add(Vector3Add(dir, Vector3Scale(rnd_dir(v), spread)), (Vector3){ 0, 0.3f, 0 }));
        Particle *q = emit(v, PARTICLE_STREAK, at, Vector3Scale(d, speed * rnd_range(v, 0.5f, 1.0f)),
                           rnd_range(v, 0.12f, 0.28f), rnd_range(v, 0.035f, 0.06f), 0.0f,
                           ColorLerp(c, WHITE, 0.6f), ColorAlpha(c, 0.0f));
        if (q) { q->drag = 4.5f; q->gravity = 7.0f; }
    }
}

/* Embers that settle on the ground and glow a moment after the hit. */
static void afterglow(Vfx *v, Vector3 at, int count, float radius, Color c)
{
    for (int i = 0; i < count; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = radius * sqrtf(rnd(v));
        Vector3 p = { at.x + cosf(a) * r, 0.0f, at.z + sinf(a) * r };
        p.y = ground(v, p) + 0.05f;
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0.0f, rnd_range(v, 0.05f, 0.25f), 0.0f }, rnd_range(v, 0.8f, 1.5f),
                           rnd_range(v, 0.05f, 0.09f), 0.0f, ColorAlpha(c, 0.9f), ColorAlpha(ColorLerp(c, BLACK, 0.6f), 0.0f));
        if (q) q->drag = 1.0f;
    }
}

/* A spell lands on a creature. Every hit gets a flash, sparks thrown away
 * from the mage and a little afterglow; the damage type (the spell circle's
 * element) decides what else flies: grave souls, storm forks, embers, ice
 * shards, bone and grit. A crit doubles down and rings the ground gold. */
static void on_hit(Vfx *v, const SimState *s, const SimEvent *ev)
{
    bool crit = (ev->flags & SIM_EVENT_FLAG_CRIT) != 0;
    bool weak = (ev->flags & SIM_EVENT_FLAG_WEAK) != 0;
    bool resisted = (ev->flags & SIM_EVENT_FLAG_RESISTED) != 0;
    DamageType type = sim_event_damage_type(ev->flags);
    Color c = damage_type_color(type);
    float power = crit ? 1.6f : weak ? 1.25f : resisted ? 0.6f : 1.0f;

    Vector3 at = to_v3(ev->pos);
    const Entity *p = event_mage(s, ev);
    Vector3 dir = { at.x - fx_to_float(p->pos.x), 0.0f, at.z - fx_to_float(p->pos.z) };
    float len = Vector3Length(dir);
    dir = len > 0.001f ? Vector3Scale(dir, 1.0f / len) : (Vector3){ 0.0f, 0.0f, 1.0f };
    float height = 1.0f, radius = 0.3f;
    const Entity *t = struck_entity(s, ev->pos);
    if (t) {
        height = fx_to_float(t->height > 0 ? t->height : FX_ONE) * 0.6f;
        radius = fx_to_float(t->radius);
        if (t->kind == ENTITY_MOB && t->mob_kind == MOB_WATER_SNAKE) height = 2.2f;
    }
    /* on the side facing the mage, where the spell met the body */
    Vector3 hit = { at.x - dir.x * radius * 0.8f, at.y + height, at.z - dir.z * radius * 0.8f };

    impact_star(v, hit, 0.42f * power, c);
    sparks(v, hit, dir, (int)(7.0f * power) + (crit ? 6 : 0), 0.8f, 9.0f * power, c);
    switch (type) {
    case DAMAGE_NECROTIC:
        souls(v, Vector3Add(at, (Vector3){ 0.0f, height * 0.5f, 0.0f }), crit ? 5 : 2, c);
        burst(v, hit, crit ? 14 : 7, 3.0f, 0.3f, 0.09f, GRAVE_PALE, ColorAlpha(GRAVE_DEEP, 0.0f));
        break;
    case DAMAGE_LIGHTNING:
        for (int i = 0; i < (crit ? 4 : 2); ++i)
            add_bolt(v, hit, Vector3Add(hit, Vector3Scale(Vector3Add(rnd_dir(v), Vector3Scale(dir, 0.8f)), rnd_range(v, 0.7f, 1.5f))),
                     0.10f, 0.018f, STORM);
        burst(v, hit, crit ? 16 : 8, 5.0f, 0.18f, 0.06f, STORM_CORE, ColorAlpha(STORM, 0.0f));
        break;
    case DAMAGE_FIRE:
        for (int i = 0; i < (crit ? 14 : 7); ++i) {
            Vector3 vel = Vector3Add(Vector3Scale(dir, rnd_range(v, 0.5f, 2.5f)), (Vector3){ rnd_range(v, -1.0f, 1.0f), rnd_range(v, 1.0f, 3.5f), rnd_range(v, -1.0f, 1.0f) });
            Particle *q = emit(v, PARTICLE_GLOW, hit, vel, rnd_range(v, 0.4f, 0.9f), rnd_range(v, 0.06f, 0.12f), 0.0f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
            if (q) { q->drag = 1.6f; q->gravity = -1.2f; }
        }
        for (int i = 0; i < 2; ++i) {
            Particle *q = emit(v, PARTICLE_SMOKE, hit, (Vector3){ 0.0f, 0.8f, 0.0f }, rnd_range(v, 0.6f, 1.0f), 0.25f, 0.8f,
                               ColorAlpha(DUST, 0.45f), ColorAlpha(DUST, 0.0f));
            if (q) q->drag = 1.5f;
        }
        break;
    case DAMAGE_COLD: {
        float floor_y = ground(v, at) + 0.04f;
        for (int i = 0; i < (crit ? 10 : 5); ++i) {
            Vector3 vel = Vector3Scale(Vector3Normalize(Vector3Add(dir, Vector3Scale(rnd_up_dir(v, 0.7f), 0.9f))), rnd_range(v, 2.5f, 5.0f));
            Particle *q = emit(v, PARTICLE_CHUNK, hit, vel, rnd_range(v, 0.8f, 1.4f), rnd_range(v, 0.04f, 0.08f), 0.0f,
                               ColorLerp(FROST, WHITE, rnd_range(v, 0.2f, 0.6f)), FROST);
            if (q) { q->gravity = 12.0f; q->floor_y = floor_y; q->drag = 0.4f; }
        }
        Particle *q = emit(v, PARTICLE_SMOKE, hit, (Vector3){ 0 }, 0.7f, 0.3f, 0.9f, ColorAlpha(FROST, 0.35f), ColorAlpha(FROST_DEEP, 0.0f));
        if (q) q->drag = 2.0f;
        break;
    }
    default: {   /* grit, bone splinters, a spray of dark ichor */
        float floor_y = ground(v, at) + 0.04f;
        for (int i = 0; i < (crit ? 8 : 4); ++i) {
            Vector3 vel = Vector3Scale(Vector3Normalize(Vector3Add(dir, Vector3Scale(rnd_up_dir(v, 0.6f), 0.8f))), rnd_range(v, 2.0f, 4.5f));
            Particle *q = emit(v, PARTICLE_CHUNK, hit, vel, rnd_range(v, 0.8f, 1.6f), rnd_range(v, 0.04f, 0.07f), 0.0f,
                               i & 1 ? BONE : (Color){ 60, 26, 40, 255 }, BONE);
            if (q) { q->gravity = 14.0f; q->floor_y = floor_y; q->drag = 0.3f; }
        }
        break;
    }
    }
    if (crit) {
        add_ring(v, at, 0.2f, 1.5f + radius, 0.16f, 0.28f, COIN_GOLD);
        sparks(v, hit, dir, 6, 1.4f, 12.0f, COIN_GOLD);
    }
    afterglow(v, Vector3Add(at, Vector3Scale(dir, 0.3f)), crit ? 4 : 2, 0.6f, c);
}

/* The colour a creature bursts in: its flesh, bone or light. */
static Color body_color(MobKind kind)
{
    switch (kind) {
    case MOB_GHOUL:        return (Color){ 92, 104, 76, 255 };
    case MOB_WOLF:         return (Color){ 80, 74, 68, 255 };
    case MOB_WISP:         return WILD_VIOLET;
    case MOB_BOAR:         return (Color){ 104, 70, 48, 255 };
    case MOB_TROLL:        return (Color){ 78, 96, 62, 255 };
    case MOB_BARROW_WIGHT: return (Color){ 130, 140, 156, 255 };
    case MOB_STILLWALKER:  return BARK;
    default:               return BONE;
    }
}

/* A kill pops: a flash, a shockwave on the ground, a burst of sparks in
 * every direction, the body's own bits, and the soul streaking up. */
static void death_pop(Vfx *v, Vector3 at, MobKind kind)
{
    const MobDef *d = mob_def(kind);
    float big = d->boss ? 2.2f : kind == MOB_TROLL ? 1.5f : 1.0f;
    Vector3 chest = Vector3Add(at, (Vector3){ 0.0f, 0.9f * big, 0.0f });
    Color glow = (kind == MOB_SKELETON || kind == MOB_GRAVE_GUARD || kind == MOB_CRYPT_LORD) ? GRAVE_GREEN : WILD_VIOLET;
    impact_star(v, chest, 0.9f * big, glow);
    add_ring(v, at, 0.3f, 2.4f * big, 0.30f, 0.38f, ColorLerp(glow, WHITE, 0.3f));
    for (int i = 0; i < (int)(22.0f * big); ++i) {
        Vector3 dvec = rnd_up_dir(v, 0.9f);
        Particle *q = emit(v, PARTICLE_STREAK, chest, Vector3Scale(dvec, rnd_range(v, 5.0f, 11.0f) * sqrtf(big)),
                           rnd_range(v, 0.2f, 0.4f), rnd_range(v, 0.04f, 0.07f), 0.0f, ColorLerp(glow, WHITE, 0.5f), ColorAlpha(glow, 0.0f));
        if (q) { q->drag = 3.5f; q->gravity = 6.0f; }
    }
    chunks(v, chest, (int)(10.0f * big), 6.0f, body_color(kind));
    chunks(v, chest, (int)(5.0f * big), 4.5f, (Color){ 44, 22, 40, 255 });
    /* the soul leaves: one bright streak straight up and a wisp trail */
    Particle *q = emit(v, PARTICLE_STREAK, chest, (Vector3){ 0.0f, 9.0f, 0.0f }, 0.7f, 0.11f, 0.02f, GRAVE_PALE, ColorAlpha(glow, 0.0f));
    if (q) { q->drag = 1.2f; q->gravity = -2.0f; }
    afterglow(v, at, (int)(5.0f * big), 0.9f * big, glow);
}

static void on_mob_death(Vfx *v, Vector3 at, MobKind kind)
{
    if (kind > MOB_NONE && kind < MOB_KIND_COUNT) death_pop(v, at, kind);
    if (kind == MOB_SKELETON || kind == MOB_GRAVE_GUARD || kind == MOB_CRYPT_LORD) {  /* the binding fails and the bones drop */
        chunks(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), kind == MOB_CRYPT_LORD ? 40 : 16, 2.5f, BONE);
        souls(v, at, 6, GRAVE_GREEN);
        dust(v, at, 8, 0.5f);
        return;
    }
    if (kind == MOB_STILLWALKER) chunks(v, Vector3Add(at, (Vector3){ 0, 1.4f, 0 }), 36, 3.5f, BARK);
    souls(v, at, kind == MOB_TROLL ? 20 : 10, WILD_VIOLET);
    dust(v, at, kind == MOB_TROLL ? 18 : 8, 0.8f);
}

static void on_detonate(Vfx *v, Vector3 at, float radius)
{
    Vector3 c = Vector3Add(at, (Vector3){ 0.0f, 0.8f, 0.0f });
    add_ring(v, at, 0.2f, radius, 0.3f, 0.35f, FIRE);
    burst(v, c, 26, 6.0f, 0.45f, 0.16f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
    for (int i = 0; i < 10; ++i) {
        Particle *q = emit(v, PARTICLE_SMOKE, c, Vector3Scale(rnd_dir(v), 1.2f), rnd_range(v, 0.6f, 1.2f),
                           0.4f, 1.2f, ColorAlpha(DUST, 0.5f), ColorAlpha(DUST, 0.0f));
        if (q) { q->drag = 2.0f; q->gravity = -0.8f; }
    }
}

static void on_freeze(Vfx *v, Vector3 at)
{
    Vector3 c = Vector3Add(at, (Vector3){ 0.0f, 1.0f, 0.0f });
    burst(v, c, 22, 3.5f, 0.5f, 0.1f, (Color){ 240, 250, 255, 255 }, ColorAlpha(FROST, 0.0f));
    chunks(v, c, 10, 3.0f, FROST);
    add_ring(v, at, 0.1f, 1.3f, 0.2f, 0.4f, FROST);
}

static void on_inscribe(Vfx *v, Vector3 at)
{
    /* the carving takes: rings of rune-light climb from the altar */
    add_ring(v, at, 0.4f, 2.2f, 0.18f, 0.9f, HEX_GLOW);
    add_ring(v, at, 0.2f, 1.2f, 0.12f, 0.7f, GRAVE_PALE);
    souls(v, at, 18, HEX_GLOW);
}


/* ------------------------------------------------------------- new spells */

/* Sparks flying out flat along the ground from a centre, in a full ring. */
static void radial_streaks(Vfx *v, Vector3 at, int count, float speed, float life, Color c0, Color c1)
{
    for (int i = 0; i < count; ++i) {
        float a = (float)i * (2.0f * PI / (float)count) + rnd_range(v, -0.08f, 0.08f);
        Vector3 dir = { cosf(a), rnd_range(v, 0.05f, 0.35f), sinf(a) };
        Particle *q = emit(v, PARTICLE_STREAK, at, Vector3Scale(dir, speed * rnd_range(v, 0.7f, 1.1f)),
                           life * rnd_range(v, 0.7f, 1.2f), rnd_range(v, 0.12f, 0.2f), 0.0f, c0, c1);
        if (q) q->drag = 3.2f;
    }
}

/* Motes drawn in towards a point from all around it: something swallowing. */
static void implode(Vfx *v, Vector3 at, int count, float radius, float life, Color c0, Color c1)
{
    for (int i = 0; i < count; ++i) {
        Vector3 off = Vector3Scale(rnd_dir(v), radius * rnd_range(v, 0.6f, 1.0f));
        off.y = fabsf(off.y) * 0.6f;
        Vector3 p = Vector3Add(at, off);
        Particle *q = emit(v, PARTICLE_GLOW, p, Vector3Scale(off, -1.0f / life), life, rnd_range(v, 0.08f, 0.16f), 0.02f,
                           c0, c1);
        if (q) q->drag = 0.0f;
    }
}

static void on_blink(Vfx *v, Vector3 to, Vector3 from, float radius)
{
    Vector3 fc = Vector3Add(from, (Vector3){ 0.0f, 1.0f, 0.0f }), tc = Vector3Add(to, (Vector3){ 0.0f, 1.0f, 0.0f });
    /* where they left: the dark folds shut */
    implode(v, fc, 30, 1.6f, 0.22f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
    add_ring(v, from, radius, 0.2f, 0.35f, 0.3f, VOID_EDGE);
    for (int i = 0; i < 14; ++i) {
        Particle *q = emit(v, PARTICLE_SMOKE, Vector3Add(fc, Vector3Scale(rnd_dir(v), 0.5f)), Vector3Scale(rnd_dir(v), 0.6f),
                           rnd_range(v, 0.7f, 1.3f), 0.5f, 1.3f, ColorAlpha(VOID_DEEP, 0.8f), ColorAlpha(VOID_DEEP, 0.0f));
        if (q) { q->drag = 1.5f; q->gravity = -0.4f; }
    }
    /* the way between: a smear of shadow and violet sparks */
    float len = Vector3Distance(from, to);
    int steps = (int)fmaxf(4.0f, len * 4.0f);
    for (int i = 0; i <= steps; ++i) {
        Vector3 p = Vector3Lerp(fc, tc, (float)i / (float)steps);
        Particle *q = emit(v, PARTICLE_GLOW, Vector3Add(p, Vector3Scale(rnd_dir(v), 0.25f)), Vector3Scale(rnd_dir(v), 0.4f),
                           rnd_range(v, 0.25f, 0.5f), rnd_range(v, 0.12f, 0.22f), 0.0f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
        if (q) q->drag = 2.0f;
        if ((i & 1) == 0) {
            q = emit(v, PARTICLE_SMOKE, p, (Vector3){ 0 }, rnd_range(v, 0.4f, 0.7f), 0.45f, 0.8f,
                     ColorAlpha(VOID_DEEP, 0.6f), ColorAlpha(VOID_DEEP, 0.0f));
        }
    }
    /* where they land: the dark bursts open */
    add_ring(v, to, 0.2f, radius * 1.1f, 0.45f, 0.42f, VOID_EDGE);
    add_ring(v, to, 0.1f, radius * 0.7f, 0.6f, 0.28f, GRAVE_PALE);
    radial_streaks(v, Vector3Add(to, (Vector3){ 0.0f, 0.4f, 0.0f }), 26, 9.0f, 0.4f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
    burst(v, tc, 30, 5.5f, 0.45f, 0.15f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
    dust(v, to, 12, radius * 0.6f);
    v->flash = fmaxf(v->flash, 0.18f);
}

static void on_nova(Vfx *v, Vector3 at, float radius)
{
    Vector3 c = Vector3Add(at, (Vector3){ 0.0f, 0.3f, 0.0f });
    add_ring(v, at, 0.3f, radius, 0.7f, 0.5f, FROST);
    add_ring(v, at, 0.2f, radius * 0.92f, 0.25f, 0.65f, (Color){ 240, 250, 255, 255 });
    add_ring(v, at, radius * 0.95f, radius, 0.2f, 2.2f, FROST_DEEP);   /* rime left on the ground */
    radial_streaks(v, c, 48, radius * 3.2f, 0.45f, (Color){ 240, 250, 255, 255 }, ColorAlpha(FROST, 0.0f));
    for (int i = 0; i < 36; ++i) {   /* a rolling wall of frost mist */
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        Vector3 dir = { cosf(a), 0.0f, sinf(a) };
        Particle *q = emit(v, PARTICLE_SMOKE, Vector3Add(c, Vector3Scale(dir, 0.6f)), Vector3Scale(dir, radius * rnd_range(v, 1.6f, 2.6f)),
                           rnd_range(v, 0.7f, 1.2f), 0.5f, 1.6f, ColorAlpha(FROST, 0.45f), ColorAlpha(FROST_DEEP, 0.0f));
        if (q) q->drag = 2.4f;
    }
    for (int i = 0; i < 16; ++i) {   /* ice shards thrown up around the ring */
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = radius * rnd_range(v, 0.4f, 1.0f);
        Vector3 p = { at.x + cosf(a) * r, at.y + 0.1f, at.z + sinf(a) * r };
        p.y = ground(v, p) + 0.1f;
        chunks(v, p, 1, 4.0f, (i & 1) ? FROST : (Color){ 230, 245, 255, 255 });
    }
    burst(v, Vector3Add(at, (Vector3){ 0.0f, 1.1f, 0.0f }), 26, 4.0f, 0.4f, 0.12f, (Color){ 240, 250, 255, 255 }, ColorAlpha(FROST, 0.0f));
    v->flash = fmaxf(v->flash, 0.2f);
}

static void on_zone_open(Vfx *v, Vector3 at, SpellId spell, float radius)
{
    if (spell == SPELL_STORM_TOTEM) {
        Vector3 top = Vector3Add(at, (Vector3){ 0.0f, 1.8f, 0.0f });
        Vector3 sky = { at.x + rnd_range(v, -2.0f, 2.0f), at.y + 24.0f, at.z + rnd_range(v, -2.0f, 2.0f) };
        add_bolt(v, sky, top, 0.3f, 0.08f, STORM);
        add_ring(v, at, 0.2f, 2.4f, 0.4f, 0.4f, STORM);
        add_ring(v, at, radius * 0.98f, radius, 0.08f, 0.9f, ColorAlpha(STORM, 0.6f));   /* how far it reaches */
        chunks(v, at, 14, 5.0f, (Color){ 70, 66, 74, 255 });
        dust(v, at, 14, 1.0f);
        burst(v, top, 24, 4.0f, 0.4f, 0.12f, STORM_CORE, ColorAlpha(STORM, 0.0f));
        v->flash = fmaxf(v->flash, 0.6f);
    } else {
        add_ring(v, at, radius * 1.3f, 0.3f, 0.5f, 0.45f, VOID_EDGE);
        implode(v, Vector3Add(at, (Vector3){ 0.0f, 0.6f, 0.0f }), 40, radius * 1.2f, 0.4f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
        souls(v, at, 14, VOID_EDGE);
        chunks(v, at, 10, 4.0f, (Color){ 40, 32, 28, 255 });
    }
}

static void on_maw_collapse(Vfx *v, Vector3 at, float radius)
{
    Vector3 c = Vector3Add(at, (Vector3){ 0.0f, 0.6f, 0.0f });
    add_ring(v, at, 0.3f, radius * 1.35f, 0.6f, 0.5f, VOID_EDGE);
    add_ring(v, at, 0.2f, radius, 0.9f, 0.3f, GRAVE_PALE);
    add_ring(v, at, radius * 0.6f, radius * 0.65f, 0.3f, 2.4f, VOID_DEEP);   /* a scar on the ground */
    radial_streaks(v, c, 40, 11.0f, 0.5f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
    burst(v, c, 50, 8.5f, 0.6f, 0.2f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
    chunks(v, c, 18, 7.0f, (Color){ 46, 36, 30, 255 });
    for (int i = 0; i < 22; ++i) {
        Particle *q = emit(v, PARTICLE_SMOKE, c, Vector3Scale(rnd_dir(v), rnd_range(v, 2.0f, 4.0f)), rnd_range(v, 0.8f, 1.5f),
                           0.6f, 1.9f, ColorAlpha(VOID_DEEP, 0.75f), ColorAlpha(VOID_DEEP, 0.0f));
        if (q) q->drag = 2.2f;
    }
    v->flash = fmaxf(v->flash, 0.45f);
}

static void on_beam(Vfx *v, Vector3 to, Vector3 from, DamageType type)
{
    Color c = type == DAMAGE_NECROTIC ? SOUL_TEAL : damage_type_color(type);
    add_beam(v, from, to, 0.17f, 0.07f, c);
    for (int i = 0; i < 3; ++i) {   /* motes peel off and drift back to the staff */
        Vector3 p = Vector3Lerp(from, to, rnd(v));
        Vector3 back = Vector3Scale(Vector3Normalize(Vector3Subtract(from, p)), rnd_range(v, 1.5f, 3.0f));
        Particle *q = emit(v, PARTICLE_GLOW, p, back, rnd_range(v, 0.25f, 0.45f), rnd_range(v, 0.06f, 0.12f), 0.0f,
                           c, ColorAlpha(GRAVE_DEEP, 0.0f));
        if (q) { q->drag = 0.5f; q->gravity = -0.5f; }
    }
    burst(v, to, 3, 2.0f, 0.2f, 0.08f, c, ColorAlpha(c, 0.0f));
}

static void on_mantle(Vfx *v, Vector3 at, i32 phase, float radius)
{
    if (phase == 0) {          /* lit: a column of fire around the mage */
        add_ring(v, at, 0.3f, radius, 0.5f, 0.45f, FIRE);
        add_ring(v, at, 0.1f, radius * 0.6f, 0.6f, 0.3f, COIN_GOLD);
        radial_streaks(v, Vector3Add(at, (Vector3){ 0.0f, 0.5f, 0.0f }), 30, 7.0f, 0.4f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
        for (int i = 0; i < 40; ++i) {
            float a = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.2f, 0.8f);
            Vector3 p = { at.x + cosf(a) * r, at.y + rnd_range(v, 0.0f, 0.6f), at.z + sinf(a) * r };
            Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ cosf(a) * 0.6f, rnd_range(v, 3.0f, 6.0f), sinf(a) * 0.6f },
                               rnd_range(v, 0.4f, 0.8f), rnd_range(v, 0.12f, 0.25f), 0.0f, COIN_GOLD, ColorAlpha(FIRE_DEEP, 0.0f));
            if (q) q->drag = 1.4f;
        }
        v->flash = fmaxf(v->flash, 0.15f);
    } else if (phase == 1) {   /* a burn: the flames lick outwards */
        add_ring(v, at, radius * 0.5f, radius, 0.3f, 0.3f, ColorAlpha(FIRE, 0.8f));
        for (int i = 0; i < 18; ++i) {
            float a = rnd_range(v, 0.0f, 2.0f * PI);
            Vector3 p = { at.x + cosf(a) * radius * 0.4f, at.y + 0.2f, at.z + sinf(a) * radius * 0.4f };
            Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ cosf(a) * radius * 1.6f, rnd_range(v, 0.5f, 1.5f), sinf(a) * radius * 1.6f },
                               rnd_range(v, 0.3f, 0.5f), rnd_range(v, 0.12f, 0.2f), 0.0f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
            if (q) q->drag = 3.0f;
        }
    } else {                   /* it gutters out */
        for (int i = 0; i < 14; ++i) {
            Particle *q = emit(v, PARTICLE_SMOKE, Vector3Add(at, (Vector3){ rnd_range(v, -0.4f, 0.4f), rnd_range(v, 0.4f, 1.4f), rnd_range(v, -0.4f, 0.4f) }),
                               (Vector3){ 0.0f, rnd_range(v, 0.6f, 1.2f), 0.0f }, rnd_range(v, 0.8f, 1.4f), 0.3f, 1.0f,
                               ColorAlpha(DUST, 0.6f), ColorAlpha(DUST, 0.0f));
            if (q) q->drag = 1.0f;
        }
    }
}

static void on_totem_zap(Vfx *v, Vector3 at, Vector3 top, DamageType type)
{
    Color c = damage_type_color(type);
    Vector3 hit = Vector3Add(at, (Vector3){ 0.0f, 1.0f, 0.0f });
    add_bolt(v, top, hit, 0.2f, 0.045f, c);
    burst(v, hit, 16, 4.0f, 0.3f, 0.1f, STORM_CORE, ColorAlpha(c, 0.0f));
    burst(v, top, 8, 2.0f, 0.25f, 0.1f, STORM_CORE, ColorAlpha(c, 0.0f));
    v->flash = fmaxf(v->flash, 0.12f);
}

static void on_spell_learned(Vfx *v, Vector3 at)
{
    add_ring(v, at, 0.2f, 3.6f, 0.3f, 1.0f, COIN_GOLD);
    add_ring(v, at, 0.1f, 2.0f, 0.2f, 0.8f, HEX_GLOW);
    souls(v, at, 30, COIN_GOLD);
    burst(v, Vector3Add(at, (Vector3){ 0.0f, 1.2f, 0.0f }), 36, 4.5f, 0.8f, 0.14f, COIN_GOLD, ColorAlpha(HEX_GLOW, 0.0f));
}

/* An elite's modifier at work (elites.h): where it blinked to, its ward
 * shattering, a vampire's bite, the volatile fuse, a mending pulse. */
static void on_elite(Vfx *v, const SimEvent *ev)
{
    Vector3 at = to_v3(ev->pos), chest = Vector3Add(at, (Vector3){ 0.0f, 1.0f, 0.0f });
    const EliteAffixDef *d = elite_affix_def((EliteAffix)ev->amount);
    Color c = { d->r, d->g, d->b, 255 };
    switch ((EliteAffix)ev->amount) {
    case ELITE_AFFIX_BLINKING: {
        Vector3 from = Vector3Add(to_v3(ev->pos2), (Vector3){ 0.0f, 1.0f, 0.0f });
        implode(v, from, 18, 1.2f, 0.22f, c, ColorAlpha(VOID_DEEP, 0.0f));
        add_ring(v, at, 0.2f, 1.6f, 0.3f, 0.35f, c);
        burst(v, chest, 20, 4.0f, 0.4f, 0.12f, c, ColorAlpha(VOID_DEEP, 0.0f));
        dust(v, at, 8, 0.8f);
        break;
    }
    case ELITE_AFFIX_SHIELDED:   /* the ward shatters */
        burst(v, chest, 34, 6.0f, 0.5f, 0.11f, STORM_CORE, ColorAlpha(c, 0.0f));
        add_ring(v, at, 0.3f, 2.2f, 0.25f, 0.4f, c);
        v->flash = fmaxf(v->flash, 0.08f);
        break;
    case ELITE_AFFIX_VAMPIRIC:
        souls(v, at, 6, c);
        break;
    case ELITE_AFFIX_VOLATILE:   /* the fuse: the burst itself is a strike */
        souls(v, at, 18, FIRE);
        burst(v, chest, 16, 2.0f, 0.6f, 0.1f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
        break;
    case ELITE_AFFIX_MENDING:
        add_ring(v, at, 0.3f, fx_to_float(TUNE_ELITE_MEND_RADIUS), 0.2f, 0.7f, c);
        souls(v, at, 14, c);
        break;
    default:
        break;
    }
}

/* A stone answers in its own light. `at` is the stone, or the middle. */
static void on_puzzle(Vfx *v, const SimState *s, const SimEvent *ev)
{
    Vector3 at = to_v3(ev->pos);
    Vector3 top = Vector3Add(at, (Vector3){ 0.0f, 1.15f, 0.0f });
    PuzzleKind kind = (PuzzleKind)ev->amount;
    u32 piece = ev->flags >> 8;
    u8 element = 0;
    if (kind == PUZZLE_SEALS && s->puzzle.site.kind == PUZZLE_SEALS) {
        PuzzleLayout l;
        puzzle_layout(&s->puzzle.site, &l);
        element = l.piece[piece % PUZZLE_MAX_PIECES].element;
    }
    Color c = puzzle_piece_color(kind, piece, element);
    Color out = ColorAlpha(c, 0.0f);
    switch ((PuzzleEvent)(ev->flags & 0xFFu)) {
    case PUZZLE_EVENT_TOUCH:
        burst(v, top, 16, 3.0f, 0.4f, 0.1f, c, out);
        add_ring(v, at, 0.4f, 1.7f, 0.12f, 0.4f, c);
        break;
    case PUZZLE_EVENT_NOTE:
        add_ring(v, at, 0.4f, 2.6f, 0.16f, 0.6f, c);
        add_ring(v, at, 0.3f, 1.5f, 0.10f, 0.4f, c);
        souls(v, at, 8, c);
        break;
    case PUZZLE_EVENT_ROUND:
        add_ring(v, at, 0.5f, 6.5f, 0.2f, 0.8f, c);
        break;
    case PUZZLE_EVENT_FADE:
        dust(v, at, 6, 0.4f);
        break;
    case PUZZLE_EVENT_DEAF:
        chunks(v, top, 6, 2.0f, (Color){ 98, 94, 92, 255 });
        break;
    case PUZZLE_EVENT_WRONG:
        add_ring(v, at, 0.5f, 9.0f, 0.35f, 0.9f, EMBER_RED);
        souls(v, at, 20, EMBER_RED);
        dust(v, at, 14, 2.0f);
        break;
    case PUZZLE_EVENT_SOLVED:
        add_beam(v, at, Vector3Add(at, (Vector3){ 0.0f, 22.0f, 0.0f }), 1.6f, 0.45f, PUZZLE_GOLD);
        for (int i = 0; i < 3; ++i) add_ring(v, at, 0.3f, 4.0f + 2.5f * (float)i, 0.25f, 0.8f + 0.3f * (float)i, i == 1 ? c : PUZZLE_GOLD);
        radial_streaks(v, top, 28, 9.0f, 0.6f, PUZZLE_GOLD, ColorAlpha(PUZZLE_GOLD, 0.0f));
        souls(v, at, 40, PUZZLE_GOLD);
        break;
    }
}

static void handle_event(Vfx *v, const SimState *s, const SimEvent *ev)
{
    Vector3 at = to_v3(ev->pos);
    switch ((SimEventType)ev->type) {
    case SIM_EVENT_CAST:             on_cast(v, s, ev, at); break;
    case SIM_EVENT_STRIKE: {
        const SpellLook look = spell_look_event(s, ev);
        const bool mage = (ev->flags & SIM_EVENT_SLOT_MASK) != 0;   /* a monster's last breath stays as it was */
        if (!mage || look.element == DAMAGE_LIGHTNING) on_strike(v, at, fx_to_float(ev->amount));
        else                                  spell_fx_strike(v, &look, at, fx_to_float(ev->amount));
        break;
    }
    case SIM_EVENT_SUMMON:           on_summon(v, at); break;
    case SIM_EVENT_CORPSE_EXPLOSION: on_corpse_explosion(v, at, fx_to_float(ev->amount), sim_event_damage_type(ev->flags)); break;
    case SIM_EVENT_MOB_ATTACK:
        if (ev->flags != 0) boss_fx_event(v, s, ev);
        else on_mob_attack(v, s, at, (MobKind)ev->amount);
        break;
    case SIM_EVENT_BOSS:
    case SIM_EVENT_HAZARD:           boss_fx_event(v, s, ev); break;
    case SIM_EVENT_BOSS_PHASE: {
        bool ember = ev->flags == MOB_HOLLOW_KING && ev->amount >= 2;
        Color c = ember ? FIRE : boss_colors((MobKind)ev->flags).light;
        add_ring(v, at, 0.5f, 7.5f, 0.55f, 0.85f, c);
        add_ring(v, at, 0.3f, 5.0f, 0.35f, 0.65f, COIN_GOLD);
        souls(v, at, 36, c);
        burst(v, Vector3Add(at, (Vector3){ 0, 1.4f, 0 }), 40, 8.0f, 0.7f, 0.18f, c, ColorAlpha(EMBER_RED, 0.0f));
        v->flash = fmaxf(v->flash, 0.6f);
        break;
    }
    case SIM_EVENT_MOB_DEATH:        on_mob_death(v, at, (MobKind)ev->amount); break;
    case SIM_EVENT_GUARDS_RISE:      souls(v, at, 24, EMBER_RED); dust(v, at, 20, 1.2f); break;
    case SIM_EVENT_PORTAL_OPEN:      souls(v, at, 30, GRAVE_GREEN); break;
    case SIM_EVENT_PROJECTILE_POP: {
        if (ev->amount == TEAM_MONSTER) {
            burst(v, at, 18, 4.0f, 0.4f, 0.13f, WILD_VIOLET, ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        } else {
            const SpellLook look = spell_look_event(s, ev);
            spell_fx_pop(v, &look, at);
        }
        break;
    }
    case SIM_EVENT_PROJECTILE_BOUNCE: {
        const SpellLook look = spell_look_event(s, ev);
        spell_fx_bounce(v, &look, at);
        break;
    }
    case SIM_EVENT_DAMAGE:
        if (ev->flags & SIM_EVENT_FLAG_PLAYER) {
            if (sim_event_mine(s, ev)) v->hurt = fminf(1.0f, v->hurt + 0.55f);
            burst(v, Vector3Add(at, (Vector3){ 0, 1.1f, 0 }), 10, 2.5f, 0.3f, 0.09f, EMBER_RED, ColorAlpha(EMBER_RED, 0.0f));
        } else if (ev->amount > 0) {
            on_hit(v, s, ev);
        }
        break;
    case SIM_EVENT_KNOCKDOWN:
        dust(v, at, 10, 0.6f);
        break;
    case SIM_EVENT_TREE_FELLED: {   /* splinters where the trunk snapped, the crown lands later */
        Vector3 snap = Vector3Add(at, (Vector3){ 0.0f, 0.7f, 0.0f });
        chunks(v, snap, 22, 6.0f, (Color){ 168, 138, 96, 255 });
        chunks(v, snap, 12, 4.5f, (Color){ 74, 56, 40, 255 });
        dust(v, at, 12, 1.0f);
        float a = angle_to_radians((Angle)ev->flags);
        for (int i = 0; i < MAX_TREE_FALLS; ++i) {
            if (v->tree_falls[i].wait > 0.0f) continue;
            v->tree_falls[i] = (TreeFall){ at, { sinf(a), 0.0f, cosf(a) }, 1.6f };
            break;
        }
        break;
    }
    case SIM_EVENT_PLAYER_DEATH:
        souls(v, at, 30, GRAVE_GREEN);
        if (sim_event_mine(s, ev)) v->hurt = 1.0f;
        break;
    case SIM_EVENT_ARC: {
        Vector3 from = Vector3Add(to_v3(ev->pos2), (Vector3){ 0.0f, 1.0f, 0.0f });
        Vector3 to   = Vector3Add(at, (Vector3){ 0.0f, 1.0f, 0.0f });
        Color c = damage_type_color((DamageType)ev->amount);
        add_bolt(v, from, to, 0.22f, 0.04f, c);
        burst(v, to, 10, 3.0f, 0.25f, 0.08f, c, ColorAlpha(c, 0.0f));
        break;
    }
    case SIM_EVENT_DETONATE:   on_detonate(v, at, fx_to_float(ev->amount)); break;
    case SIM_EVENT_FREEZE:     on_freeze(v, at); break;
    case SIM_EVENT_INSCRIBE:   on_inscribe(v, at); break;
    case SIM_EVENT_WEAVE:      on_weave(v, at, ev->amount, (i32)ev->flags); break;
    case SIM_EVENT_SIGIL:
        add_ring(v, at, 0.2f, 3.2f, 0.3f, 0.8f, COIN_GOLD);
        souls(v, at, 24, COIN_GOLD);
        break;
    case SIM_EVENT_VICTORY:
        add_ring(v, at, 0.3f, 6.0f, 0.5f, 1.1f, COIN_GOLD);
        souls(v, at, 48, GRAVE_PALE);
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 60, 7.0f, 0.9f, 0.16f, COIN_GOLD, ColorAlpha(GRAVE_DEEP, 0.0f));
        v->flash = 1.0f;
        break;
    case SIM_EVENT_BOUNTY:
        if (ev->flags) burst(v, Vector3Add(at, (Vector3){ 0, 0.7f, 0 }), 22, 3.5f, 0.6f, 0.12f, COIN_GOLD, ColorAlpha(GRAVE_DEEP, 0.0f));
        else add_ring(v, at, 0.2f, 2.2f, 0.18f, 0.5f, COIN_GOLD);
        break;
    case SIM_EVENT_PERK:
    case SIM_EVENT_CAMP:
        add_ring(v, at, 0.2f, 2.4f, 0.2f, 0.6f, GRAVE_GREEN);
        souls(v, at, 14, GRAVE_GREEN);
        break;
    case SIM_EVENT_FORGE:
        add_ring(v, at, 0.2f, 3.0f, 0.25f, 0.8f, WILD_VIOLET);
        souls(v, at, 22, HEX_GLOW);
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 26, 4.0f, 0.7f, 0.13f, WILD_VIOLET, ColorAlpha(GRAVE_DEEP, 0.0f));
        break;
    case SIM_EVENT_WORLD_EVENT:
        if (ev->amount == 2) souls(v, at, 20, EMBER_RED);
        else { add_ring(v, at, 0.3f, 3.5f, 0.25f, 0.7f, EMBER_RED); dust(v, at, 18, 1.4f); }
        break;
    case SIM_EVENT_GOLD:
        burst(v, Vector3Add(at, (Vector3){ 0, 0.6f, 0 }), 6, 1.2f, 0.5f, 0.06f, COIN_GOLD, ColorAlpha(COIN_GOLD, 0.0f));
        break;
    case SIM_EVENT_RUNE_PICKUP:
        souls(v, at, 8, HEX_GLOW);
        break;
    case SIM_EVENT_CRAFT:            /* sparks off the bench */
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 30, 3.5f, 0.6f, 0.08f, COIN_GOLD, ColorAlpha(EMBER_RED, 0.0f));
        add_ring(v, at, 0.2f, 1.8f, 0.16f, 0.5f, COIN_GOLD);
        break;
    case SIM_EVENT_ACCESSORY:
        switch ((AccessoryId)ev->amount) {
        case ACCESSORY_BOTTLED_WISP:   /* a puff underfoot */
            add_ring(v, at, 0.2f, 1.3f, 0.14f, 0.35f, GRAVE_GREEN);
            souls(v, at, 6, GRAVE_PALE);
            break;
        case ACCESSORY_BRAMBLE_BAND:
            add_ring(v, at, 0.4f, 2.5f, 0.12f, 0.3f, EMBER_RED);
            break;
        case ACCESSORY_BOTTLED_STORM:
            add_ring(v, at, 0.4f, 5.0f, 0.2f, 0.4f, GRAVE_PALE);
            break;
        case ACCESSORY_RAMMING_TUSK:
            dust(v, at, 12, 1.2f);
            break;
        case ACCESSORY_LAST_BREATH:    /* death lets go once */
            add_ring(v, at, 0.3f, 4.0f, 0.3f, 0.9f, WILD_VIOLET);
            souls(v, at, 40, HEX_GLOW);
            break;
        default: break;
        }
        break;
    case SIM_EVENT_LOOT_DROP:
        burst(v, Vector3Add(at, (Vector3){ 0, 0.4f, 0 }), 10, 1.5f, 0.6f, 0.08f, GRAVE_PALE, ColorAlpha(GRAVE_PALE, 0.0f));
        if (ev->flags & SIM_EVENT_FLAG_RELIC) {   /* a relic falls: the ground answers */
            add_ring(v, at, 0.2f, 3.0f, 0.25f, 0.9f, COIN_GOLD);
            souls(v, at, 18, COIN_GOLD);
            burst(v, Vector3Add(at, (Vector3){ 0, 0.6f, 0 }), 24, 3.0f, 0.8f, 0.1f, COIN_GOLD, ColorAlpha(WILD_VIOLET, 0.0f));
        }
        break;
    case SIM_EVENT_RELIC:
        switch ((RelicId)ev->amount) {
        case RELIC_FOURTH_BELL:          /* the bell tolls: two rings, a gold shiver */
            add_ring(v, at, 0.3f, 2.6f, 0.18f, 0.45f, COIN_GOLD);
            add_ring(v, at, 0.1f, 1.6f, 0.12f, 0.6f, GRAVE_PALE);
            burst(v, Vector3Add(at, (Vector3){ 0, 1.5f, 0 }), 14, 2.2f, 0.45f, 0.08f, COIN_GOLD, ColorAlpha(COIN_GOLD, 0.0f));
            break;
        case RELIC_SANGUINE_COVENANT:    /* blood paid */
            burst(v, Vector3Add(at, (Vector3){ 0, 1.1f, 0 }), 8, 1.6f, 0.35f, 0.07f, EMBER_RED, ColorAlpha(EMBER_RED, 0.0f));
            break;
        case RELIC_SHATTERED_MIRROR:     /* glass shards fly from the crit */
            burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 18, 4.0f, 0.4f, 0.07f, GRAVE_PALE, ColorAlpha(WILD_VIOLET, 0.0f));
            break;
        default: break;
        }
        break;
    case SIM_EVENT_ENCOUNTER:
        add_ring(v, at, 0.4f, ev->amount == WORLD_ENCOUNTER_ELITE ? 5.0f : 3.5f, 0.25f, 0.8f,
                 ev->amount == WORLD_ENCOUNTER_ELITE ? EMBER_RED : COIN_GOLD);
        souls(v, at, ev->amount == WORLD_ENCOUNTER_ELITE ? 30 : 16, EMBER_RED);
        dust(v, at, 18, 1.5f);
        break;
    case SIM_EVENT_ENCOUNTER_CLEARED:
        add_ring(v, at, 0.3f, 4.0f, 0.2f, 0.9f, GRAVE_GREEN);
        souls(v, at, 28, COIN_GOLD);
        burst(v, Vector3Add(at, (Vector3){ 0, 0.8f, 0 }), 24, 4.0f, 0.7f, 0.12f, GRAVE_PALE, ColorAlpha(GRAVE_GREEN, 0.0f));
        break;
    case SIM_EVENT_FURY:
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 8 + ev->amount * 3, 3.0f, 0.45f, 0.1f,
              COIN_GOLD, ColorAlpha(EMBER_RED, 0.0f));
        break;
    case SIM_EVENT_HEAL:
        souls(v, at, 12, GRAVE_GREEN);
        break;
    case SIM_EVENT_BLINK:         on_blink(v, at, to_v3(ev->pos2), fx_to_float(ev->amount)); break;
    case SIM_EVENT_NOVA:          on_nova(v, at, fx_to_float(ev->amount)); break;
    case SIM_EVENT_ZONE_OPEN:     on_zone_open(v, at, (SpellId)ev->amount, (float)ev->flags / 10.0f); break;
    case SIM_EVENT_ZONE_PULSE: {
        float r = fx_to_float(ev->amount);
        add_ring(v, at, r, 0.2f, 0.3f, 0.35f, VOID_EDGE);
        implode(v, Vector3Add(at, (Vector3){ 0.0f, 0.5f, 0.0f }), 14, r, 0.35f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
        break;
    }
    case SIM_EVENT_MAW_COLLAPSE:  on_maw_collapse(v, at, fx_to_float(ev->amount)); break;
    case SIM_EVENT_BEAM:          on_beam(v, at, to_v3(ev->pos2), (DamageType)ev->amount); break;
    case SIM_EVENT_MANTLE:        on_mantle(v, at, ev->amount, (float)ev->flags / 10.0f); break;
    case SIM_EVENT_TOTEM_ZAP:     on_totem_zap(v, at, to_v3(ev->pos2), (DamageType)ev->amount); break;
    case SIM_EVENT_SPELL_LEARNED: on_spell_learned(v, at); break;
    case SIM_EVENT_SPELL_PAGE: add_ring(v, at, 0.2f, ev->flags ? 1.6f : 4.0f, 0.2f, 0.7f, COIN_GOLD); souls(v, at, ev->flags ? 8 : 30, COIN_GOLD); break;
    case SIM_EVENT_ELITE:         on_elite(v, ev); break;
    case SIM_EVENT_PUZZLE:        on_puzzle(v, s, ev); break;
    case SIM_EVENT_SCAR: {          /* the wound tears open */
        Color hot = scar_color((u32)ev->amount, true), rim = scar_color((u32)ev->amount, false);
        add_ring(v, at, 0.5f, 26.0f, 1.2f, 1.6f, hot);
        add_ring(v, at, 0.5f, 14.0f, 0.8f, 1.1f, rim);
        souls(v, at, 60, hot);
        dust(v, at, 60, 5.0f);
        burst(v, Vector3Add(at, (Vector3){ 0, 1.0f, 0 }), 70, 11.0f, 1.4f, 0.22f, hot, ColorAlpha(rim, 0.0f));
        break;
    }
    case SIM_EVENT_SCAR_PULSE:
        add_ring(v, at, 0.5f, 9.0f, 0.5f, 0.7f, scar_color((u32)ev->amount, true));
        break;
    case SIM_EVENT_QUEST:
        if (ev->flags == QUEST_EVENT_DONE) { add_ring(v, at, 0.3f, 3.0f, 0.2f, 0.9f, COIN_GOLD); souls(v, at, 20, COIN_GOLD); }
        break;
    default:
        break;
    }
}

void vfx_read_events(Vfx *v, const SimState *s)
{
    v->world_seed = s->world_seed;
    v->in_dungeon = s->dungeon.active != 0;
    v->dungeon_floor = fx_to_float(s->dungeon.map.floor_y);
    bool restarted = s->seed != v->run_seed || s->tick < v->last_tick || s->event_count < v->last_event_count;
    if (restarted) {
        v->particle_count = 0;
        memset(v->bolts, 0, sizeof v->bolts);
        memset(v->rings, 0, sizeof v->rings);
        memset(v->beams, 0, sizeof v->beams);
        memset(v->slashes, 0, sizeof v->slashes);
        memset(v->cracks, 0, sizeof v->cracks);
        memset(v->lights, 0, sizeof v->lights);
        memset(v->ribbons, 0, sizeof v->ribbons);
        memset(v->streams, 0, sizeof v->streams);
        memset(v->sigils, 0, sizeof v->sigils);
        memset(v->bodies, 0, sizeof v->bodies);
        v->flash = v->hurt = 0.0f;
        v->run_seed = s->seed;
        v->last_event_count = s->event_count;  /* what happened before is not shown again */
    }
    v->last_tick = s->tick;

    u32 first = v->last_event_count;
    if (s->event_count - first > SIM_MAX_EVENTS) first = s->event_count - SIM_MAX_EVENTS;
    for (u32 i = first; i < s->event_count; ++i) {
        const SimEvent *ev = &s->events[i % SIM_MAX_EVENTS];
        if (s->tick - ev->tick > 30) continue;  /* stale (a long pause or a fast-forward) */
        handle_event(v, s, ev);
    }
    v->last_event_count = s->event_count;
}

/* -------------------------------------------------------------- emitters */

/* Emits `rate` particles per second, carrying the fraction to a random roll. */
static int per_frame(Vfx *v, float rate)
{
    float n = rate * v->frame_dt;
    int whole = (int)n;
    return whole + (rnd(v) < n - (float)whole ? 1 : 0);
}

void vfx_trail(Vfx *v, Vector3 pos, Vector3 dir, bool hostile, Color color)
{
    Color c = hostile ? WILD_VIOLET : color;
    Color end = ColorAlpha(hostile ? WILD_VIOLET_DEEP : GRAVE_DEEP, 0.0f);
    int n = per_frame(v, 90.0f);
    for (int i = 0; i < n; ++i) {
        Vector3 p = Vector3Add(pos, Vector3Scale(rnd_dir(v), 0.08f));
        Vector3 vel = Vector3Add(Vector3Scale(dir, -0.8f), Vector3Scale(rnd_dir(v), 0.5f));
        Particle *q = emit(v, PARTICLE_GLOW, p, vel, rnd_range(v, 0.25f, 0.5f), rnd_range(v, 0.1f, 0.18f), 0.0f, c, end);
        if (q) q->gravity = -0.8f;
    }
}

void vfx_wisp_glow(Vfx *v, Vector3 pos)
{
    int n = per_frame(v, 24.0f);
    for (int i = 0; i < n; ++i) {
        Vector3 p = Vector3Add(pos, Vector3Scale(rnd_dir(v), 0.2f));
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 0.2f, 0.6f), 0 }, rnd_range(v, 0.4f, 0.8f),
                           rnd_range(v, 0.12f, 0.24f), 0.0f, ColorAlpha(WILD_VIOLET, 0.8f), ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        if (q) q->drag = 0.5f;
    }
}

void vfx_motes(Vfx *v, Vector3 around, Color glow, Color haze, float strength)
{
    int n = per_frame(v, 70.0f * strength);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = 2.0f + 14.0f * sqrtf(rnd(v));
        Vector3 p = { around.x + cosf(a) * r, 0.0f, around.z + sinf(a) * r };
        p.y = ground(v, p) + rnd_range(v, 0.1f, 2.5f);
        Vector3 drift = { rnd_range(v, -0.25f, 0.25f), rnd_range(v, 0.1f, 0.45f), rnd_range(v, -0.25f, 0.25f) };
        Particle *q = emit(v, PARTICLE_GLOW, p, drift, rnd_range(v, 2.0f, 4.0f), rnd_range(v, 0.04f, 0.09f), 0.0f,
                           ColorAlpha(glow, 0.75f), ColorAlpha(glow, 0.0f));
        if (q) q->drag = 0.1f;
    }
    /* low, thin haze rolling over the ground */
    n = per_frame(v, 10.0f * strength);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = 3.0f + 12.0f * rnd(v);
        Vector3 p = { around.x + cosf(a) * r, 0.0f, around.z + sinf(a) * r };
        p.y = ground(v, p) + 0.2f;
        emit(v, PARTICLE_SMOKE, p, (Vector3){ rnd_range(v, -0.2f, 0.2f), 0.05f, rnd_range(v, -0.2f, 0.2f) },
             rnd_range(v, 3.0f, 5.0f), 1.2f, 2.6f, ColorAlpha(haze, 0.22f), ColorAlpha(haze, 0.0f));
    }
}

void vfx_corruption_motes(Vfx *v, Vector3 around, Corruption kind, float strength)
{
    if (kind == CORRUPTION_NONE || strength <= 0.0f) return;
    vfx_motes(v, around, corruption_color(kind, true), corruption_color(kind, false), strength);
}

void vfx_surge(Vfx *v, Vector3 pos, float height, Color color)
{
    int n = per_frame(v, 26.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        Vector3 p = { pos.x + cosf(a) * 0.45f, pos.y + rnd(v) * height * 0.5f, pos.z + sinf(a) * 0.45f };
        emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 1.0f, 2.2f), 0 }, rnd_range(v, 0.3f, 0.6f), rnd_range(v, 0.07f, 0.14f), 0.0f,
             ColorAlpha(color, 0.9f), ColorAlpha(color, 0.0f));
    }
}

void vfx_corrupt_aura(Vfx *v, Vector3 pos, float height, Corruption kind)
{
    if (kind == CORRUPTION_NONE) return;
    Color glow = corruption_color(kind, true);
    int n = per_frame(v, 16.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.1f, 0.5f);
        Vector3 p = { pos.x + cosf(a) * r, pos.y + rnd_range(v, 0.0f, height * 0.8f), pos.z + sinf(a) * r };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 0.4f, 0.9f), 0 }, rnd_range(v, 0.5f, 0.9f),
                           rnd_range(v, 0.06f, 0.12f), 0.0f, ColorAlpha(glow, 0.8f), ColorAlpha(glow, 0.0f));
        if (q) q->drag = 0.6f;
    }
}

void vfx_strike_telegraph(Vfx *v, Vector3 centre, float radius, float progress, Color color)
{
    float pulse = 0.5f + 0.5f * sinf(progress * 40.0f);
    ground_ring_for(v, centre, radius, 0.08f + 0.05f * pulse, ColorAlpha(color, 0.35f + 0.5f * progress));
    ground_ring_for(v, centre, radius * (1.0f - progress), 0.1f, ColorAlpha(ColorLerp(color, WHITE, 0.7f), 0.6f * progress));
    int n = per_frame(v, 60.0f * progress + 10.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        Vector3 p = { centre.x + cosf(a) * radius, centre.y, centre.z + sinf(a) * radius };
        p.y = ground(v, p) + 0.05f;
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 1.0f, 3.0f), 0 }, 0.25f, 0.07f, 0.0f,
                           ColorLerp(color, WHITE, 0.7f), ColorAlpha(color, 0.0f));
        if (q) q->drag = 2.0f;
    }
}

void vfx_boss_strike_telegraph(Vfx *v, Vector3 centre, float radius, float progress)
{
    float pulse = 0.5f + 0.5f * sinf(progress * 46.0f);
    ground_ring_for(v, centre, radius, 0.11f + 0.07f * pulse, ColorAlpha(EMBER_RED, 0.45f + 0.5f * progress));
    ground_ring_for(v, centre, radius * (1.0f - progress), 0.14f, ColorAlpha(COIN_GOLD, 0.65f * progress));
    ground_ring_for(v, centre, radius * progress, 0.10f, ColorAlpha(WILD_VIOLET, 0.28f + 0.32f * progress));
    int n = per_frame(v, 70.0f * progress + 12.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        Vector3 p = { centre.x + cosf(a) * radius, centre.y, centre.z + sinf(a) * radius };
        p.y = ground(v, p) + 0.05f;
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 1.5f, 3.8f), 0 }, 0.28f, 0.09f, 0.0f,
                           EMBER_RED, ColorAlpha(WILD_VIOLET_DEEP, 0.0f));
        if (q) q->drag = 1.8f;
    }
}

void vfx_water_splash(Vfx *v, Vector3 pos, float power)
{
    Color spray = { 172, 188, 198, 165 };
    Color mist  = { 110, 128, 138, 0 };
    float y = fx_to_float(WORLD_WATER_LEVEL) + 0.04f;
    Vector3 at = { pos.x, y, pos.z };
    add_ring(v, at, 0.15f, 0.75f + 0.9f * power, 0.045f + 0.035f * power, 0.40f + 0.20f * power, ColorAlpha(spray, 0.42f));
    int n = (int)(3 + power * 8.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI);
        float sp = rnd_range(v, 0.8f, 2.6f) * (0.6f + 0.7f * power);
        Vector3 vel = { cosf(a) * sp, rnd_range(v, 1.8f, 4.2f) * (0.6f + 0.6f * power), sinf(a) * sp };
        Particle *q = emit(v, PARTICLE_GLOW, at, vel, rnd_range(v, 0.25f, 0.55f),
                           rnd_range(v, 0.05f, 0.11f) * (0.8f + 0.4f * power), 0.0f, spray, mist);
        if (q) { q->gravity = 9.5f; q->drag = 1.2f; q->floor_y = y; }
    }
}

void vfx_boss_aura(Vfx *v, Vector3 pos, float height, u8 phase, Color glow)
{
    if (phase == 0) return;
    int n = per_frame(v, phase >= 2 ? 36.0f : 22.0f);
    for (int i = 0; i < n; ++i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.2f, 0.9f);
        Vector3 p = { pos.x + cosf(a) * r, pos.y + rnd_range(v, 0.1f, height * 0.9f), pos.z + sinf(a) * r };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 0.8f, 2.2f), 0 }, rnd_range(v, 0.45f, 0.9f),
                           rnd_range(v, 0.08f, 0.16f), 0.0f, ColorAlpha(glow, 0.85f), ColorAlpha(glow, 0.0f));
        if (q) q->drag = 0.5f;
    }
}

void vfx_windup(Vfx *v, Vector3 pos, float yaw, float reach, float progress)
{
    /* a red claw-mark arc on the ground, filling up as the blow comes */
    const int segments = 10;
    const float half = 0.9f;
    Color c = ColorAlpha(EMBER_RED, 0.15f + 0.45f * progress);
    glow_begin(BLEND_ADDITIVE);
    for (int i = 0; i < segments; ++i) {
        float a0 = yaw - half + 2.0f * half * (float)i / (float)segments;
        float a1 = yaw - half + 2.0f * half * (float)(i + 1) / (float)segments;
        float r0 = reach * 0.35f, r1 = reach * (0.35f + 0.65f * progress);
        Vector3 p[4] = {
            { pos.x + sinf(a0) * r0, 0, pos.z + cosf(a0) * r0 }, { pos.x + sinf(a0) * r1, 0, pos.z + cosf(a0) * r1 },
            { pos.x + sinf(a1) * r0, 0, pos.z + cosf(a1) * r0 }, { pos.x + sinf(a1) * r1, 0, pos.z + cosf(a1) * r1 },
        };
        for (int k = 0; k < 4; ++k) p[k].y = ground(v, p[k]) + 0.06f;
        DrawTriangle3D(p[0], p[1], p[3], c); DrawTriangle3D(p[0], p[3], p[1], c);
        DrawTriangle3D(p[0], p[3], p[2], c); DrawTriangle3D(p[0], p[2], p[3], c);
    }
    glow_end();
}

/* ---------------------------------------------------------------- brushes */

float vfx_random(Vfx *v, float lo, float hi) { return rnd_range(v, lo, hi); }
int   vfx_rate(Vfx *v, float per_second) { return per_frame(v, per_second); }

void vfx_glow(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c, float gravity)
{
    Particle *q = emit(v, PARTICLE_GLOW, at, vel, life, size, 0.0f, c, ColorAlpha(c, 0.0f));
    if (q) { q->drag = 0.8f; q->gravity = gravity; }
}

void vfx_spot(Vfx *v, Vector3 at, float size, Color c) { emit(v, PARTICLE_GLOW, at, (Vector3){ 0 }, SPOT_LIFE, size, size, c, c); }

void vfx_smoke(Vfx *v, Vector3 at, Vector3 vel, float life, float size0, float size1, Color c)
{
    Particle *q = emit(v, PARTICLE_SMOKE, at, vel, life, size0, size1, c, ColorAlpha(c, 0.0f));
    if (q) q->drag = 1.2f;
}

void vfx_burst(Vfx *v, Vector3 at, int count, float speed, float life, float size, Color c) { burst(v, at, count, speed, life, size, c, ColorAlpha(c, 0.0f)); }
void vfx_dust(Vfx *v, Vector3 at, int count, float radius) { dust(v, at, count, radius); }
void vfx_chunks(Vfx *v, Vector3 at, int count, float speed, Color c) { chunks(v, at, count, speed, c); }
void vfx_souls(Vfx *v, Vector3 at, int count, Color c) { souls(v, at, count, c); }
void vfx_implode(Vfx *v, Vector3 at, int count, float radius, float life, Color c) { implode(v, at, count, radius, life, ColorAlpha(c, 0.0f), c); }
void vfx_wave(Vfx *v, Vector3 centre, float from, float to, float width, float life, Color c) { add_ring(v, centre, from, to, width, life, c); }
void vfx_ripple(Vfx *v, Vector3 centre, float from, float to, float width, float life, Color c)
{
    for (int i = 0; i < MAX_RINGS; ++i) {
        if (v->rings[i].life > 0.0f) continue;
        v->rings[i] = (Ring){ centre, from, to, width, 0.0f, life, c, true };
        return;
    }
}

void vfx_bolt(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c) { add_bolt(v, from, to, life, width, c); }
void vfx_beam(Vfx *v, Vector3 from, Vector3 to, float life, float width, Color c) { add_beam(v, from, to, life, width, c); }
void vfx_flash(Vfx *v, float strength) { v->flash = fmaxf(v->flash, strength); }

void vfx_spark(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c, float gravity)
{
    Particle *q = emit(v, PARTICLE_STREAK, at, vel, life, size, 0.0f, c, ColorAlpha(c, 0.0f));
    if (q) { q->drag = 0.6f; q->gravity = gravity; }
}

void vfx_rubble(Vfx *v, Vector3 at, Vector3 vel, float life, float size, Color c)
{
    c = ColorBrightness(c, -rnd_range(v, 0.2f, 0.55f));      /* no light falls on it: as dark as the night around it */
    Particle *q = emit(v, PARTICLE_CHUNK, at, vel, life, size, size, c, c);
    if (q) { q->gravity = 14.0f; q->floor_y = ground(v, at) + 0.4f * size; q->drag = 0.2f; }
}

void vfx_slash(Vfx *v, Vector3 centre, float yaw, float half_angle, float reach, float side, float tilt, float life, Color c)
{
    int slot = 0;
    for (int i = 0; i < MAX_SLASHES; ++i) {
        if (v->slashes[i].life <= 0.0f) { slot = i; break; }
        if (v->slashes[i].age > v->slashes[slot].age) slot = i;
    }
    v->slashes[slot] = (Slash){ centre, yaw, half_angle, reach, side, tilt, 0.0f, life, c };
}

void vfx_crack(Vfx *v, Vector3 at, float yaw, float half_angle, float reach, float soot, float life, Color glow)
{
    int slot = 0;      /* a free one, else the one that is nearest its end */
    for (int i = 1; i < MAX_CRACKS; ++i)
        if (v->cracks[i].life - v->cracks[i].age < v->cracks[slot].life - v->cracks[slot].age) slot = i;
    Crack *c = &v->cracks[slot];
    const bool star = half_angle > 3.0f;
    *c = (Crack){ .centre = at, .soot = soot, .life = life, .glow = glow, .arms = star ? CRACK_ARMS : (int)Clamp(half_angle * 6.0f, 1.0f, 5.0f) };
    c->centre.y = vfx_land(v, at.x, at.y, at.z);
    for (int i = 0; i < c->arms; ++i) {
        const float spread = c->arms > 1 ? 2.0f * (float)i / (float)(c->arms - (star ? 0 : 1)) - 1.0f : 0.0f;
        const float length = reach * rnd_range(v, 0.6f, 1.0f) / (float)(CRACK_JOINTS - 1);
        float a = yaw + half_angle * spread + rnd_range(v, -0.2f, 0.2f);
        Vector3 p = c->centre;
        for (int k = 0; k < CRACK_JOINTS; ++k) {
            c->arm[i][k] = p;
            const float bend = a + rnd_range(v, -0.65f, 0.65f);
            p.x += sinf(bend) * length;
            p.z += cosf(bend) * length;
            p.y = vfx_land(v, p.x, p.y, p.z);
        }
    }
    for (int i = 0; i < SOOT_RIM && soot > 0.0f; ++i) {
        const float a = 2.0f * PI * (float)i / (float)SOOT_RIM, r = soot * rnd_range(v, 0.8f, 1.15f);
        c->rim[i] = (Vector3){ at.x + sinf(a) * r, 0.0f, at.z + cosf(a) * r };
        c->rim[i].y = vfx_land(v, c->rim[i].x, at.y, c->rim[i].z);
    }
}

void vfx_light(Vfx *v, Vector3 at, Color c, float strength, float reach, float life)
{
    for (int i = 0; i < MAX_LIGHTS; ++i) {
        if (v->lights[i].on) continue;
        v->lights[i] = (Light){ at, c, strength, reach, 0.0f, life, true };
        return;
    }
}

static float light_now(const Light *l) { return l->life > 0.0f ? l->strength * (1.0f - l->age / l->life) * (1.0f - l->age / l->life) : l->strength; }

FxLights vfx_lights(const Vfx *v, Vector3 eye)
{
    FxLights out = { 0 };
    float worth[FX_LIGHTS] = { 0 };
    for (int i = 0; i < MAX_LIGHTS; ++i) {
        const Light *l = &v->lights[i];
        if (!l->on) continue;
        const float now = light_now(l), w = now * l->reach / (8.0f + Vector3Distance(l->at, eye));
        int at = out.count;
        while (at > 0 && worth[at - 1] < w) --at;
        if (at == FX_LIGHTS) continue;
        for (int k = PG_MIN(out.count, FX_LIGHTS - 1); k > at; --k) { worth[k] = worth[k - 1]; out.at[k] = out.at[k - 1]; out.color[k] = out.color[k - 1]; }
        worth[at] = w;
        out.at[at] = (Vector4){ l->at.x, l->at.y, l->at.z, l->reach };
        out.color[at] = (Vector3){ now * (float)l->color.r / 255.0f, now * (float)l->color.g / 255.0f, now * (float)l->color.b / 255.0f };
        if (out.count < FX_LIGHTS) ++out.count;
    }
    return out;
}

void vfx_keep_body(Vfx *v, const BossBody *body)
{
    int slot = 0;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (v->bodies[i].id == body->id || v->bodies[i].id == 0) { slot = i; break; }
        if (v->bodies[i].seen < v->bodies[slot].seen) slot = i;
    }
    v->bodies[slot] = *body;
}

const BossBody *vfx_body(const Vfx *v, MobKind boss, Vector3 near)
{
    const BossBody *best = NULL;
    for (int i = 0; i < MAX_BODIES; ++i) {
        const BossBody *b = &v->bodies[i];
        if (b->id && b->kind == boss && (!best || Vector3Distance(b->foot, near) < Vector3Distance(best->foot, near))) best = b;
    }
    return best;
}

void vfx_ribbon(Vfx *v, u32 key, Vector3 a, Vector3 b, float fastest, Color c)
{
    Ribbon *r = NULL;
    for (int i = 0; i < MAX_RIBBONS && !r; ++i) if (v->ribbons[i].count > 0 && v->ribbons[i].key == key) r = &v->ribbons[i];
    for (int i = 0; i < MAX_RIBBONS && !r; ++i) if (v->ribbons[i].count == 0) r = &v->ribbons[i];
    if (!r) return;
    float heat = 0.0f;
    if (r->count > 0 && v->frame_dt > 0.0f) {
        const float moved = Vector3Distance(b, r->b[r->count - 1]);
        if (moved > 6.0f) r->count = 0;      /* it was somewhere else: no trail between the two */
        else heat = Clamp((moved / v->frame_dt - 0.25f * fastest) / (0.75f * fastest), 0.0f, 1.0f);
    }
    if (r->count == RIBBON_POINTS) {
        --r->count;
        memmove(r->a, r->a + 1, sizeof r->a[0] * (RIBBON_POINTS - 1));
        memmove(r->b, r->b + 1, sizeof r->b[0] * (RIBBON_POINTS - 1));
        memmove(r->age, r->age + 1, sizeof r->age[0] * (RIBBON_POINTS - 1));
        memmove(r->heat, r->heat + 1, sizeof r->heat[0] * (RIBBON_POINTS - 1));
    }
    r->key = key;
    r->color = c;
    r->a[r->count] = a;
    r->b[r->count] = b;
    r->age[r->count] = 0.0f;
    r->heat[r->count++] = heat;
}

void vfx_stream(Vfx *v, u32 key, Vector3 at, float width, float life, Color c)
{
    Stream *s = NULL;
    for (int i = 0; i < MAX_STREAMS && !s; ++i) if (v->streams[i].count > 0 && v->streams[i].key == key) s = &v->streams[i];
    for (int i = 0; i < MAX_STREAMS && !s; ++i) if (v->streams[i].count == 0) s = &v->streams[i];
    if (!s) return;
    if (s->count > 0 && Vector3Distance(at, s->p[s->count - 1]) > 6.0f) s->count = 0;
    if (s->count == STREAM_POINTS) {
        --s->count;
        memmove(s->p, s->p + 1, sizeof s->p[0] * (STREAM_POINTS - 1));
        memmove(s->age, s->age + 1, sizeof s->age[0] * (STREAM_POINTS - 1));
    }
    s->key = key; s->width = width; s->life = life; s->color = c;
    s->p[s->count] = at;
    s->age[s->count++] = 0.0f;
}

void vfx_sigil(Vfx *v, Vector3 at, Vector3 normal, float radius, int star, int marks, float life, Color c)
{
    int slot = 0;
    for (int i = 0; i < MAX_SIGILS; ++i) {
        if (v->sigils[i].life <= 0.0f) { slot = i; break; }
        if (v->sigils[i].age > v->sigils[slot].age) slot = i;
    }
    const Vector3 side = Vector3Normalize(Vector3CrossProduct(normal, fabsf(normal.y) > 0.95f ? (Vector3){ 1, 0, 0 } : (Vector3){ 0, 1, 0 }));
    v->sigils[slot] = (Sigil){ at, side, Vector3CrossProduct(side, normal), radius, 0.0f, life, star, marks, c };
}

float vfx_land(const Vfx *v, float x, float y, float z)
{
    return ground(v, (Vector3){ x, y, z }) + 0.06f + (voxel_look() ? 0.5f * VOXEL_NEAR : 0.0f);
}

void vfx_mark_ring(const Vfx *v, Vector3 centre, float radius, float width, Color c) { ground_ring_for(v, centre, radius, width, c); }

/* One patch between four points on the ground around height y, seen from either side. */
static void mark_patch(const Vfx *v, float y, Vector2 a, Vector2 b, Vector2 c, Vector2 d, Color col)
{
    const Vector3 p[4] = { { a.x, vfx_land(v, a.x, y, a.y), a.y }, { b.x, vfx_land(v, b.x, y, b.y), b.y },
                           { c.x, vfx_land(v, c.x, y, c.y), c.y }, { d.x, vfx_land(v, d.x, y, d.y), d.y } };
    DrawTriangle3D(p[0], p[1], p[2], col); DrawTriangle3D(p[0], p[2], p[1], col);
    DrawTriangle3D(p[0], p[2], p[3], col); DrawTriangle3D(p[0], p[3], p[2], col);
}

#define MARK_STEP 1.0f      /* metres between two looks at the ground: marks follow its slope */

void vfx_mark_sector(const Vfx *v, Vector3 centre, float yaw, float half_angle, float from, float to, Color c, int blend)
{
    if (to <= from) return;
    const int rows = (int)Clamp((to - from) / MARK_STEP, 1.0f, 16.0f);
    const int cols = (int)Clamp(half_angle * 2.0f * to / MARK_STEP, 8.0f, 40.0f);
    glow_begin(blend);
    for (int i = 0; i < cols; ++i) {
        const float a0 = yaw - half_angle + 2.0f * half_angle * (float)i / (float)cols;
        const float a1 = yaw - half_angle + 2.0f * half_angle * (float)(i + 1) / (float)cols;
        const Vector2 d0 = { sinf(a0), cosf(a0) }, d1 = { sinf(a1), cosf(a1) };
        for (int k = 0; k < rows; ++k) {
            const float r0 = Lerp(from, to, (float)k / (float)rows), r1 = Lerp(from, to, (float)(k + 1) / (float)rows);
            mark_patch(v, centre.y, (Vector2){ centre.x + d0.x * r0, centre.z + d0.y * r0 }, (Vector2){ centre.x + d0.x * r1, centre.z + d0.y * r1 },
                          (Vector2){ centre.x + d1.x * r1, centre.z + d1.y * r1 }, (Vector2){ centre.x + d1.x * r0, centre.z + d1.y * r0 }, c);
        }
    }
    glow_end();
}

void vfx_mark_lane(const Vfx *v, Vector3 from, Vector3 to, float half_width, Color c, int blend)
{
    const Vector2 a = { from.x, from.z }, way = { to.x - from.x, to.z - from.z };
    const float length = Vector2Length(way);
    if (length < 0.01f) return;
    const Vector2 side = Vector2Scale((Vector2){ way.y, -way.x }, half_width / length);
    const int rows = (int)Clamp(length / MARK_STEP, 1.0f, 32.0f);
    glow_begin(blend);
    for (int k = 0; k < rows; ++k) {
        const Vector2 p0 = Vector2Add(a, Vector2Scale(way, (float)k / (float)rows)), p1 = Vector2Add(a, Vector2Scale(way, (float)(k + 1) / (float)rows));
        mark_patch(v, Lerp(from.y, to.y, (float)k / (float)rows), Vector2Subtract(p0, side), Vector2Subtract(p1, side), Vector2Add(p1, side), Vector2Add(p0, side), c);
    }
    glow_end();
}

/* ---------------------------------------------------------------- update */

void vfx_update(Vfx *v, float dt)
{
    v->frame_dt = dt;
    for (int i = 0; i < MAX_TREE_FALLS; ++i) {
        TreeFall *f = &v->tree_falls[i];
        if (f->wait <= 0.0f || (f->wait -= dt) > 0.0f) continue;
        for (float d = 2.0f; d <= 9.0f; d += 1.4f) {   /* dust along the trunk, leaves from the crown */
            Vector3 p = Vector3Add(f->base, Vector3Scale(f->dir, d));
            p.y = ground(v, p);
            dust(v, p, 5, 0.9f);
        }
        Vector3 crown = Vector3Add(f->base, Vector3Scale(f->dir, 7.0f));
        crown.y = ground(v, crown) + 0.6f;
        chunks(v, crown, 16, 3.5f, (Color){ 52, 66, 38, 255 });
    }
    u32 write = 0;
    for (u32 i = 0; i < v->particle_count; ++i) {
        Particle q = v->particles[i];
        q.age += dt;
        if (q.age >= q.life) continue;
        q.v.y -= q.gravity * dt;
        q.v = Vector3Scale(q.v, fmaxf(0.0f, 1.0f - q.drag * dt));
        q.p = Vector3Add(q.p, Vector3Scale(q.v, dt));
        if (q.p.y < q.floor_y) {  /* chunks land and tumble to a stop */
            q.p.y = q.floor_y;
            q.v = (Vector3){ q.v.x * 0.4f, -q.v.y * 0.25f, q.v.z * 0.4f };
        }
        v->particles[write++] = q;
    }
    v->particle_count = write;

    for (int i = 0; i < MAX_BOLTS; ++i)
        if (v->bolts[i].life > 0.0f && (v->bolts[i].age += dt) >= v->bolts[i].life) v->bolts[i].life = 0.0f;
    for (int i = 0; i < MAX_RINGS; ++i)
        if (v->rings[i].life > 0.0f && (v->rings[i].age += dt) >= v->rings[i].life) v->rings[i].life = 0.0f;
    for (int i = 0; i < MAX_BEAMS; ++i)
        if (v->beams[i].life > 0.0f && (v->beams[i].age += dt) >= v->beams[i].life) v->beams[i].life = 0.0f;

    for (int i = 0; i < MAX_SLASHES; ++i)
        if (v->slashes[i].life > 0.0f && (v->slashes[i].age += dt) >= v->slashes[i].life) v->slashes[i].life = 0.0f;
    for (int i = 0; i < MAX_CRACKS; ++i)
        if (v->cracks[i].life > 0.0f && (v->cracks[i].age += dt) >= v->cracks[i].life) v->cracks[i].life = v->cracks[i].age = 0.0f;
    for (int i = 0; i < MAX_LIGHTS; ++i) {      /* one that lasts a frame is still to be seen in this one */
        Light *l = &v->lights[i];
        if (l->on && l->age > 0.0f && l->age + dt >= l->life) l->on = false;
        l->age += dt;
    }
    for (int i = 0; i < MAX_RIBBONS; ++i) {
        Ribbon *r = &v->ribbons[i];
        int gone = 0;
        for (int k = 0; k < r->count; ++k) if ((r->age[k] += dt) >= RIBBON_LIFE) gone = k + 1;
        if (!gone) continue;
        r->count -= gone;
        memmove(r->a, r->a + gone, sizeof r->a[0] * (size_t)r->count);
        memmove(r->b, r->b + gone, sizeof r->b[0] * (size_t)r->count);
        memmove(r->age, r->age + gone, sizeof r->age[0] * (size_t)r->count);
        memmove(r->heat, r->heat + gone, sizeof r->heat[0] * (size_t)r->count);
    }

    for (int i = 0; i < MAX_SIGILS; ++i)
        if (v->sigils[i].life > 0.0f && (v->sigils[i].age += dt) >= v->sigils[i].life) v->sigils[i].life = 0.0f;
    for (int i = 0; i < MAX_STREAMS; ++i) {
        Stream *s = &v->streams[i];
        int gone = 0;
        for (int k = 0; k < s->count; ++k) if ((s->age[k] += dt) >= s->life) gone = k + 1;
        if (!gone) continue;
        s->count -= gone;
        memmove(s->p, s->p + gone, sizeof s->p[0] * (size_t)s->count);
        memmove(s->age, s->age + gone, sizeof s->age[0] * (size_t)s->count);
    }

    v->flash = fmaxf(0.0f, v->flash - dt * 5.0f);
    v->hurt  = fmaxf(0.0f, v->hurt - dt * 2.2f);
}

/* ------------------------------------------------------------------ draw */

void vfx_ground_ring(u64 world_seed, Vector3 centre, float radius, float width, Color color)
{
    if (radius <= 0.01f) return;
    float inner = fmaxf(0.0f, radius - width * 0.5f), outer = radius + width * 0.5f;
    if (!view_has_sphere(centre, outer * 2.0f)) return;   /* twice as wide: the ground under it may fall away */
    int segments = (int)Clamp(radius * 14.0f, 16.0f, 72.0f);
    float lift = 0.06f + (voxel_look() ? 0.5f * VOXEL_NEAR : 0.0f);   /* clear of the tops of the blocks */
    Vector3 p[4] = { 0 };
    glow_begin(BLEND_ADDITIVE);
    for (int i = 0; i <= segments; ++i) {
        float a = 2.0f * PI * (float)i / (float)segments, dx = cosf(a), dz = sinf(a);
        p[0] = p[2];
        p[1] = p[3];
        p[2] = (Vector3){ centre.x + dx * inner, 0.0f, centre.z + dz * inner };
        p[3] = (Vector3){ centre.x + dx * outer, 0.0f, centre.z + dz * outer };
        for (int k = 2; k < 4; ++k) p[k].y = world_render_land(world_seed, p[k].x, p[k].z) + lift;
        if (i == 0) continue;
        DrawTriangle3D(p[0], p[1], p[3], color); DrawTriangle3D(p[0], p[3], p[1], color);
        DrawTriangle3D(p[0], p[3], p[2], color); DrawTriangle3D(p[0], p[2], p[3], color);
    }
    glow_end();
}

/* A jagged path from `from` to `to`, re-rolled every few frames so the bolt
 * crackles. Midpoint displacement keeps the ends pinned. */
static void bolt_path(const Bolt *b, u32 flicker, Vector3 out[BOLT_POINTS + 1])
{
    u32 r = b->seed * 2654435761u + flicker * 40503u + 1u;
    float len = Vector3Distance(b->from, b->to);
    for (int i = 0; i <= BOLT_POINTS; ++i) {
        float t = (float)i / (float)BOLT_POINTS;
        out[i] = Vector3Lerp(b->from, b->to, t);
        if (i == 0 || i == BOLT_POINTS) continue;
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        float jx = ((float)(r & 0xFFFF) / 65535.0f - 0.5f);
        float jz = ((float)((r >> 16) & 0xFFFF) / 65535.0f - 0.5f);
        float amp = len * 0.09f * sqrtf(sinf(PI * t));  /* wild in the middle, pinned at the ends */
        out[i].x += jx * amp * 2.0f;
        out[i].z += jz * amp * 2.0f;
    }
}

static void draw_bolt(const Bolt *b)
{
    float k = b->age / b->life;
    /* bright at once, then a couple of re-strikes before it fades */
    float on = k < 0.25f ? 1.0f : (fmodf(b->age * 26.0f, 1.0f) < 0.55f ? 1.0f - k : 0.15f);
    u32 flicker = (u32)(b->age * 30.0f);
    Vector3 pts[BOLT_POINTS + 1];
    bolt_path(b, flicker, pts);

    for (int i = 0; i < BOLT_POINTS; ++i) {
        DrawCylinderEx(pts[i], pts[i + 1], b->width * 2.5f, b->width * 2.5f, 4, ColorAlpha(b->color, 0.12f * on));
        DrawCylinderEx(pts[i], pts[i + 1], b->width * 0.5f, b->width * 0.5f, 4, ColorAlpha(STORM_CORE, on));
    }
    /* two forks off the main path (not on the short sparks of a hit) */
    for (int f = 0; f < 2 && Vector3Distance(b->from, b->to) > 3.0f; ++f) {
        int start = 5 + f * 7;
        Vector3 p = pts[start];
        u32 r = b->seed + (u32)f * 7919u + flicker * 31u;
        for (int s = 0; s < 4; ++s) {
            r ^= r << 13; r ^= r >> 17; r ^= r << 5;
            Vector3 q = { p.x + ((float)(r & 0xFF) / 255.0f - 0.5f) * 3.0f, p.y - 1.6f,
                          p.z + ((float)((r >> 8) & 0xFF) / 255.0f - 0.5f) * 3.0f };
            DrawCylinderEx(p, q, b->width * 0.5f, b->width * 0.3f, 4, ColorAlpha(b->color, 0.7f * on));
            p = q;
        }
    }
}

/* A beam: a soft wide glow and a bright wavering core, in short segments. */
static void draw_beam(const Beam *b)
{
    float k = b->age / b->life;
    float on = 1.0f - k * k;
    float t = (float)GetTime();
    Vector3 d = Vector3Subtract(b->to, b->from);
    Vector3 side = Vector3Normalize((Vector3){ -d.z, 0.0f, d.x });
    const int segs = 12;
    Vector3 prev = b->from;
    for (int i = 1; i <= segs; ++i) {
        float u = (float)i / (float)segs;
        Vector3 p = Vector3Lerp(b->from, b->to, u);
        float wob = sinf(u * 18.0f - t * 30.0f) * 0.06f * sinf(PI * u);
        p = Vector3Add(p, Vector3Add(Vector3Scale(side, wob), (Vector3){ 0.0f, cosf(u * 13.0f + t * 24.0f) * 0.04f * sinf(PI * u), 0.0f }));
        DrawCylinderEx(prev, p, b->width * 3.2f, b->width * 3.2f, 5, ColorAlpha(b->color, 0.10f * on));
        DrawCylinderEx(prev, p, b->width * 1.3f, b->width * 1.3f, 5, ColorAlpha(b->color, 0.35f * on));
        DrawCylinderEx(prev, p, b->width * 0.4f, b->width * 0.4f, 4, ColorAlpha(WHITE, 0.9f * on));
        prev = p;
    }
}

static void draw_ring(const Vfx *v, const Ring *ring)
{
    float k = ring->age / ring->life;
    float ease = 1.0f - (1.0f - k) * (1.0f - k);  /* fast out, slow settle */
    float r = Lerp(ring->r0, ring->r1, ease);
    ground_ring_for(v, ring->centre, r, ring->width * (1.0f - 0.5f * k), ColorAlpha(ring->color, (1.0f - k) * 0.7f));
}

static void corner(Vector3 p, Color c) { rlColor4ub(c.r, c.g, c.b, c.a); rlVertex3f(p.x, p.y, p.z); }

/* Four corners, each with its own colour, seen from both sides. */
static void glow_quad(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Color ca, Color cb, Color cc, Color cd)
{
    rlBegin(RL_TRIANGLES);
    corner(a, ca); corner(b, cb); corner(c, cc);   corner(a, ca); corner(c, cc); corner(b, cb);
    corner(a, ca); corner(c, cc); corner(d, cd);   corner(a, ca); corner(d, cd); corner(c, cc);
    rlEnd();
}

/* A ring of light on the ground, brightest in its middle. */
static void draw_ripple(const Vfx *v, const Ring *ring)
{
    enum { STEPS = 56 };
    const float k = ring->age / ring->life, r = Lerp(ring->r0, ring->r1, 1.0f - (1.0f - k) * (1.0f - k));
    const float half = 0.5f * ring->width * (1.0f + k), in = fmaxf(r - 1.6f * half, 0.0f), out = r + half;
    const Color lit = ColorAlpha(ring->color, 0.6f * (1.0f - k) * (1.0f - k)), none = ColorAlpha(ring->color, 0.0f);
    Vector3 last[3] = { 0 };
    glow_begin(BLEND_ADDITIVE);
    for (int i = 0; i <= STEPS; ++i) {
        const float a = 2.0f * PI * (float)i / (float)STEPS, x = sinf(a), z = cosf(a);
        Vector3 p[3] = { { ring->centre.x + x * in, 0, ring->centre.z + z * in }, { ring->centre.x + x * r, 0, ring->centre.z + z * r },
                         { ring->centre.x + x * out, 0, ring->centre.z + z * out } };
        for (int j = 0; j < 3; ++j) p[j].y = vfx_land(v, p[j].x, ring->centre.y, p[j].z);
        if (i > 0) {
            glow_quad(last[0], p[0], p[1], last[1], none, none, lit, lit);
            glow_quad(last[1], p[1], p[2], last[2], lit, lit, none, none);
        }
        memcpy(last, p, sizeof last);
    }
    glow_end();
}

/* A soft band through the stream's points, turned to the eye. */
static void draw_stream(const Stream *s, Vector3 eye)
{
    if (s->count < 2) return;
    Vector3 l0 = { 0 }, r0 = { 0 };
    Color lit0 = { 0 };
    const Color none = ColorAlpha(s->color, 0.0f);
    for (int i = 0; i < s->count; ++i) {
        const Vector3 way = Vector3Subtract(s->p[i + 1 < s->count ? i + 1 : i], s->p[i > 0 ? i - 1 : i]);
        const Vector3 side = Vector3Normalize(Vector3CrossProduct(way, Vector3Subtract(eye, s->p[i])));
        const float fresh = 1.0f - s->age[i] / s->life, w = s->width * powf(fresh, 0.7f);
        const Vector3 l = Vector3Add(s->p[i], Vector3Scale(side, w)), r = Vector3Subtract(s->p[i], Vector3Scale(side, w));
        const Color lit = ColorAlpha(ColorLerp(s->color, WHITE, 0.35f * fresh * fresh), (float)s->color.a / 255.0f * fresh * fresh);
        if (i > 0) {
            glow_quad(l0, l, s->p[i], s->p[i - 1], none, none, lit, lit0);
            glow_quad(s->p[i - 1], s->p[i], r, r0, lit0, lit, none, none);
        }
        l0 = l; r0 = r; lit0 = lit;
    }
}

static Vector3 sigil_point(const Sigil *s, float r, float a)
{
    return Vector3Add(s->at, Vector3Add(Vector3Scale(s->side, cosf(a) * r), Vector3Scale(s->top, sinf(a) * r)));
}

/* A soft line between two points of the circle's plane. */
static void sigil_line(const Sigil *s, Vector3 a, Vector3 b, float w, Color c)
{
    const Vector3 across = Vector3Scale(Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b, a), Vector3CrossProduct(s->side, s->top))), w);
    const Color none = ColorAlpha(c, 0.0f);
    glow_quad(Vector3Add(a, across), Vector3Add(b, across), b, a, none, none, c, c);
    glow_quad(a, b, Vector3Subtract(b, across), Vector3Subtract(a, across), c, c, none, none);
}

static void sigil_ring(const Sigil *s, float r, float turn, float drawn, float w, Color c)
{
    const int steps = 40;
    for (int i = 0; i < (int)(drawn * (float)steps); ++i)
        sigil_line(s, sigil_point(s, r, turn + 2.0f * PI * (float)i / (float)steps), sigil_point(s, r, turn + 2.0f * PI * (float)(i + 1) / (float)steps), w, c);
}

static void draw_sigil(const Sigil *s)
{
    const float k = s->age / s->life, drawn = Clamp(k / 0.3f, 0.0f, 1.0f), fade = 1.0f - k * k, turn = 1.6f * k;
    const float r = s->radius * (0.75f + 0.25f * (1.0f - (1.0f - k) * (1.0f - k))), w = 0.035f * s->radius + 0.010f;
    const Color c = ColorAlpha(ColorLerp(s->color, WHITE, 0.2f * (1.0f - k)), (float)s->color.a / 255.0f * 0.75f * fade);
    sigil_ring(s, r, turn, drawn, w, c);
    sigil_ring(s, 0.8f * r, -turn, drawn, 0.6f * w, c);
    for (int i = 0; i < s->star && s->star > 2; ++i) {      /* every corner to the next but one: a star */
        const int skip = s->star > 4 ? 2 : 1;
        const float a = -turn + 2.0f * PI * (float)i / (float)s->star, b = a + 2.0f * PI * (float)skip / (float)s->star;
        const Vector3 from = sigil_point(s, 0.8f * r, a), to = sigil_point(s, 0.8f * r, b);
        sigil_line(s, from, Vector3Lerp(from, to, drawn), 0.6f * w, ColorAlpha(c, 0.6f * (float)c.a / 255.0f));
    }
    for (int i = 0; i < s->marks; ++i) {
        Sigil mark = *s;
        mark.at = sigil_point(s, r, turn + 2.0f * PI * (float)i / (float)s->marks);
        sigil_ring(&mark, 0.14f * r, 0.0f, drawn, 0.6f * w, c);
    }
}

static void draw_slash(const Slash *s)
{
    enum { STEPS = 26 };
    const float k = s->age / s->life, lead = 1.0f - powf(1.0f - fminf(k * 2.2f, 1.0f), 3.0f), fade = 1.0f - k * k;
    const Color hot = ColorAlpha(ColorLerp(s->color, WHITE, 0.65f), fade), none = ColorAlpha(s->color, 0.0f);
    Vector3 in0 = { 0 }, mid0 = { 0 }, out0 = { 0 };
    float w0 = 0.0f;
    for (int i = 0; i <= STEPS; ++i) {
        const float u = (float)i / (float)STEPS * lead, across = (2.0f * u - 1.0f) * s->side, a = s->yaw + s->half * across;
        const float w = powf(lead > 0.0f ? u / lead : 0.0f, 1.6f);      /* thin where it began, full at the edge that runs */
        const float r1 = s->reach * (1.0f + 0.08f * k), thick = s->reach * 0.42f * w * (1.0f - 0.6f * k), y = s->centre.y + s->tilt * across;
        const Vector3 d = { sinf(a), 0.0f, cosf(a) };
        const Vector3 out = { s->centre.x + d.x * r1, y, s->centre.z + d.z * r1 };
        const Vector3 mid = Vector3Subtract(out, Vector3Scale(d, 0.22f * thick)), in = Vector3Subtract(out, Vector3Scale(d, thick));
        if (i > 0) {
            glow_quad(out0, out, mid, mid0, ColorAlpha(s->color, 0.25f * fade * w0), ColorAlpha(s->color, 0.25f * fade * w), ColorAlpha(hot, 0.9f * fade * w), ColorAlpha(hot, 0.9f * fade * w0));
            glow_quad(mid0, mid, in, in0, ColorAlpha(s->color, 0.6f * fade * w0), ColorAlpha(s->color, 0.6f * fade * w), none, none);
        }
        in0 = in; mid0 = mid; out0 = out; w0 = w;
    }
}

static void draw_ribbon(const Ribbon *r)
{
    for (int i = 0; i + 1 < r->count; ++i) {
        const float s0 = (1.0f - r->age[i] / RIBBON_LIFE) * r->heat[i], s1 = (1.0f - r->age[i + 1] / RIBBON_LIFE) * r->heat[i + 1];
        if (s0 + s1 < 0.02f) continue;
        const Color hot = ColorLerp(r->color, WHITE, 0.45f), none = ColorAlpha(r->color, 0.0f);
        glow_quad(r->a[i], r->a[i + 1], r->b[i + 1], r->b[i], none, none, ColorAlpha(hot, 0.85f * s1), ColorAlpha(hot, 0.85f * s0));
    }
}

/* A line on the ground from p to q, r0 to r1 wide on either side. */
static void crack_line(Vector3 p, Vector3 q, float r0, float r1, Color c)
{
    const Vector2 side = Vector2Normalize((Vector2){ q.z - p.z, p.x - q.x });
    const Vector3 a = { p.x + side.x * r0, p.y, p.z + side.y * r0 }, b = { q.x + side.x * r1, q.y, q.z + side.y * r1 };
    const Vector3 d = { p.x - side.x * r0, p.y, p.z - side.y * r0 }, e = { q.x - side.x * r1, q.y, q.z - side.y * r1 };
    glow_quad(a, b, e, d, c, c, c, c);
}

static void draw_crack(const Crack *c, bool glowing)
{
    const float opened = Clamp(c->age / 0.12f, 0.0f, 1.0f), gone = Clamp((c->life - c->age) / (0.4f * c->life), 0.0f, 1.0f);
    const float heat = powf(1.0f - c->age / c->life, 2.0f);
    if (!glowing && c->soot > 0.0f) {
        const Color dark = { 6, 5, 6, (unsigned char)(170.0f * gone) }, none = { 6, 5, 6, 0 };
        rlBegin(RL_TRIANGLES);
        for (int i = 0; i < SOOT_RIM; ++i) { corner(c->centre, dark); corner(c->rim[i], none); corner(c->rim[(i + 1) % SOOT_RIM], none); }
        rlEnd();
    }
    const float wide = glowing ? 0.035f : 0.10f;
    const Color col = glowing ? ColorAlpha(ColorLerp(c->glow, WHITE, 0.4f * heat), heat) : (Color){ 8, 7, 7, (unsigned char)(225.0f * gone) };
    for (int i = 0; i < c->arms; ++i)
        for (int k = 0; k + 1 < CRACK_JOINTS; ++k) {
            const float u0 = (float)k / (float)(CRACK_JOINTS - 1), u1 = (float)(k + 1) / (float)(CRACK_JOINTS - 1);
            if (u0 > opened) break;
            crack_line(c->arm[i][k], c->arm[i][k + 1], wide * (1.0f - 0.8f * u0), wide * (1.0f - 0.8f * u1), col);
            if (glowing) crack_line(c->arm[i][k], c->arm[i][k + 1], 0.22f * (1.0f - u0), 0.22f * (1.0f - u1), ColorAlpha(c->glow, 0.30f * heat));
        }
}

static Color particle_color(const Particle *q)
{
    float k = q->age / q->life;
    return ColorLerp(q->c0, q->c1, k);
}

void vfx_draw(Vfx *v, Camera3D cam)
{
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    for (int i = 0; i < MAX_CRACKS; ++i) if (v->cracks[i].life > 0.0f) draw_crack(&v->cracks[i], false);
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();

    /* smoke first, blended normally ... */
    for (u32 i = 0; i < v->particle_count; ++i) {
        const Particle *q = &v->particles[i];
        if (q->kind != PARTICLE_SMOKE) continue;
        float k = q->age / q->life;
        DrawBillboard(cam, v->dot, q->p, Lerp(q->size0, q->size1, k), particle_color(q));
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();

    /* ... solid chunks ... */
    for (u32 i = 0; i < v->particle_count; ++i) {
        const Particle *q = &v->particles[i];
        if (q->kind != PARTICLE_CHUNK) continue;
        float k = q->age / q->life;
        float s = q->size0 * (k > 0.8f ? (1.0f - k) * 5.0f : 1.0f);
        DrawCube(q->p, s, s, s, q->c0);
    }

    /* ... then everything that glows, added on top */
    glow_begin(BLEND_ADDITIVE);
    for (u32 i = 0; i < v->particle_count; ++i) {
        const Particle *q = &v->particles[i];
        if (q->kind != PARTICLE_GLOW) continue;
        float k = q->age / q->life;
        DrawBillboard(cam, v->dot, q->p, Lerp(q->size0, q->size1, k) * 2.0f, particle_color(q));
    }
    for (u32 i = 0; i < v->particle_count; ++i) {   /* sparks: a hot head and a tail along the flight */
        const Particle *q = &v->particles[i];
        if (q->kind != PARTICLE_STREAK) continue;
        float k = q->age / q->life;
        float size = Lerp(q->size0, q->size1, k);
        Color col = particle_color(q);
        Vector3 tail = Vector3Subtract(q->p, Vector3Scale(q->v, 0.035f));
        if (Vector3Distance(tail, q->p) > 0.7f) tail = Vector3Add(q->p, Vector3Scale(Vector3Normalize(Vector3Subtract(tail, q->p)), 0.7f));
        DrawCylinderEx(tail, q->p, size * 0.15f, size * 0.6f, 4, col);
        DrawBillboard(cam, v->dot, q->p, size * 3.0f, ColorAlpha(col, col.a / 255.0f * 0.7f));
    }
    for (int i = 0; i < MAX_BOLTS; ++i) if (v->bolts[i].life > 0.0f) draw_bolt(&v->bolts[i]);
    for (int i = 0; i < MAX_BEAMS; ++i) if (v->beams[i].life > 0.0f) draw_beam(&v->beams[i]);
    for (int i = 0; i < MAX_CRACKS; ++i) if (v->cracks[i].life > 0.0f) draw_crack(&v->cracks[i], true);
    for (int i = 0; i < MAX_SLASHES; ++i) if (v->slashes[i].life > 0.0f) draw_slash(&v->slashes[i]);
    for (int i = 0; i < MAX_RIBBONS; ++i) draw_ribbon(&v->ribbons[i]);
    for (int i = 0; i < MAX_STREAMS; ++i) draw_stream(&v->streams[i], cam.position);
    for (int i = 0; i < MAX_SIGILS; ++i) if (v->sigils[i].life > 0.0f) draw_sigil(&v->sigils[i]);
    glow_end();

    for (int i = 0; i < MAX_RINGS; ++i) {
        if (v->rings[i].life <= 0.0f) continue;
        if (v->rings[i].soft) draw_ripple(v, &v->rings[i]);
        else                  draw_ring(v, &v->rings[i]);
    }

    u32 kept = 0;
    for (u32 i = 0; i < v->particle_count; ++i)
        if (v->particles[i].life > SPOT_LIFE) v->particles[kept++] = v->particles[i];
    v->particle_count = kept;
}

void vfx_draw_screen(const Vfx *v)
{
    int w = GetScreenWidth(), h = GetScreenHeight();
    if (v->flash > 0.0f) {
        BeginBlendMode(BLEND_ADDITIVE);
        DrawRectangle(0, 0, w, h, ColorAlpha((Color){ 160, 180, 220, 255 }, 0.22f * v->flash));
        EndBlendMode();
    }
    if (v->hurt > 0.0f) {
        Color edge = ColorAlpha((Color){ 140, 10, 10, 255 }, 0.55f * v->hurt);
        Color none = ColorAlpha(edge, 0.0f);
        int bw = w / 6, bh = h / 5;
        DrawRectangleGradientH(0, 0, bw, h, edge, none);
        DrawRectangleGradientH(w - bw, 0, bw, h, none, edge);
        DrawRectangleGradientV(0, 0, w, bh, edge, none);
        DrawRectangleGradientV(0, h - bh, w, bh, none, edge);
    }
}

/* -------------------------------------------------------------- lifetime */

Vfx *vfx_create(void)
{
    Vfx *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->rng = 0x9E3779B9u;
    Image img = GenImageGradientRadial(32, 32, 0.0f, WHITE, BLANK);
    v->dot = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(v->dot, TEXTURE_FILTER_BILINEAR);
    return v;
}

void vfx_destroy(Vfx *v)
{
    if (!v) return;
    UnloadTexture(v->dot);
    free(v);
}

/* -------------------------------------------------------- spell runes */

void vfx_conditions(Vfx *v, Vector3 pos, float height, const Entity *e)
{
    if (e->burn_ticks > 0) {   /* licking flames and rising embers */
        for (int i = per_frame(v, 40.0f); i > 0; --i) {
            Vector3 p = { pos.x + rnd_range(v, -0.3f, 0.3f), pos.y + rnd_range(v, 0.1f, height * 0.8f), pos.z + rnd_range(v, -0.3f, 0.3f) };
            Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ rnd_range(v, -0.2f, 0.2f), rnd_range(v, 1.0f, 2.2f), rnd_range(v, -0.2f, 0.2f) },
                               rnd_range(v, 0.3f, 0.6f), rnd_range(v, 0.08f, 0.16f), 0.0f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
            if (q) q->drag = 1.0f;
        }
    }
    if (e->freeze_ticks > 0) {  /* a crust of ice glittering */
        for (int i = per_frame(v, 20.0f); i > 0; --i) {
            Vector3 p = { pos.x + rnd_range(v, -0.35f, 0.35f), pos.y + rnd_range(v, 0.0f, height), pos.z + rnd_range(v, -0.35f, 0.35f) };
            emit(v, PARTICLE_GLOW, p, (Vector3){ 0 }, rnd_range(v, 0.2f, 0.4f), 0.07f, 0.0f, (Color){ 240, 250, 255, 255 }, ColorAlpha(FROST, 0.0f));
        }
    } else if (e->chill_ticks > 0) {  /* frost breath sinking off the body */
        for (int i = per_frame(v, 10.0f); i > 0; --i) {
            Vector3 p = { pos.x + rnd_range(v, -0.3f, 0.3f), pos.y + rnd_range(v, 0.3f, height), pos.z + rnd_range(v, -0.3f, 0.3f) };
            Particle *q = emit(v, PARTICLE_SMOKE, p, (Vector3){ 0.0f, -0.4f, 0.0f }, rnd_range(v, 0.5f, 0.9f), 0.15f, 0.4f,
                               ColorAlpha(FROST, 0.35f), ColorAlpha(FROST_DEEP, 0.0f));
            if (q) q->drag = 1.5f;
        }
    }
    if (e->shock_ticks > 0) {  /* sparks jumping over the skin */
        for (int i = per_frame(v, 14.0f); i > 0; --i) {
            Vector3 p = { pos.x + rnd_range(v, -0.3f, 0.3f), pos.y + rnd_range(v, 0.2f, height), pos.z + rnd_range(v, -0.3f, 0.3f) };
            Particle *q = emit(v, PARTICLE_GLOW, p, Vector3Scale(rnd_dir(v), 2.5f), 0.12f, 0.06f, 0.0f, STORM_CORE, ColorAlpha(STORM, 0.0f));
            if (q) q->drag = 4.0f;
        }
    }
}

void vfx_puzzle_fire(Vfx *v, Vector3 top)
{
    for (int i = per_frame(v, 9.0f); i > 0; --i) {
        Vector3 p = { top.x + rnd_range(v, -0.28f, 0.28f), top.y, top.z + rnd_range(v, -0.28f, 0.28f) };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ rnd_range(v, -0.2f, 0.2f), rnd_range(v, 0.9f, 2.0f), rnd_range(v, -0.2f, 0.2f) },
                           rnd_range(v, 0.5f, 1.1f), rnd_range(v, 0.05f, 0.11f), 0.0f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
        if (q) q->drag = 0.8f;
    }
    if (per_frame(v, 3.0f) > 0)   /* the light around it, breathing */
        emit(v, PARTICLE_GLOW, top, (Vector3){ 0.0f, 0.1f, 0.0f }, 0.8f, 1.5f, 1.9f, ColorAlpha(FIRE, 0.22f), ColorAlpha(FIRE_DEEP, 0.0f));
}

void vfx_altar(Vfx *v, Vector3 top, Color glow)
{
    for (int i = per_frame(v, 6.0f); i > 0; --i) {
        Vector3 p = { top.x + rnd_range(v, -0.35f, 0.35f), top.y, top.z + rnd_range(v, -0.35f, 0.35f) };
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ rnd_range(v, -0.1f, 0.1f), rnd_range(v, 0.4f, 0.9f), rnd_range(v, -0.1f, 0.1f) },
                           rnd_range(v, 1.2f, 2.2f), rnd_range(v, 0.05f, 0.1f), 0.0f, glow, ColorAlpha(glow, 0.0f));
        if (q) q->drag = 0.5f;
    }
}

/* ------------------------------------------------------- the newer spells */

void vfx_zone(Vfx *v, Vector3 at, float radius, SpellId spell, float life_left, float time)
{
    if (spell == SPELL_STORM_TOTEM) {
        Vector3 top = Vector3Add(at, (Vector3){ 0.0f, 1.85f, 0.0f });
        ground_ring_for(v, at, radius, 0.05f, ColorAlpha(STORM, 0.10f + 0.06f * sinf(time * 5.0f)));
        for (int i = per_frame(v, 26.0f); i > 0; --i) {   /* static crawling over the crown */
            Particle *q = emit(v, PARTICLE_GLOW, Vector3Add(top, Vector3Scale(rnd_dir(v), 0.25f)), Vector3Scale(rnd_dir(v), 1.4f),
                               0.14f, 0.07f, 0.0f, STORM_CORE, ColorAlpha(STORM, 0.0f));
            if (q) q->drag = 3.0f;
        }
        if (rnd(v) < v->frame_dt * 2.5f)   /* a short idle arc jumping off it */
            add_bolt(v, top, Vector3Add(top, (Vector3){ rnd_range(v, -0.8f, 0.8f), rnd_range(v, -0.6f, 0.4f), rnd_range(v, -0.8f, 0.8f) }),
                     0.08f, 0.015f, STORM);
        if (life_left < 0.15f && rnd(v) < 0.3f) dust(v, at, 1, 0.4f);   /* crumbling */
        return;
    }
    /* Hollow Maw: a dark pit with a violet rim; the world spirals into it */
    float open = fminf(1.0f, (1.0f - life_left) * 8.0f);
    float r = radius * open;
    ground_ring_for(v, at, r, 0.16f + 0.05f * sinf(time * 9.0f), ColorAlpha(VOID_EDGE, 0.55f));
    ground_ring_for(v, at, r * 0.55f, r * 0.9f, ColorAlpha(VOID_DEEP, 0.9f));
    ground_ring_for(v, at, r * (0.15f + 0.85f * fmodf(time * 1.6f, 1.0f)), 0.06f, ColorAlpha(VOID_EDGE, 0.3f));
    for (int i = per_frame(v, 90.0f); i > 0; --i) {
        float a = rnd_range(v, 0.0f, 2.0f * PI), rr = r * rnd_range(v, 0.7f, 1.15f);
        Vector3 p = { at.x + cosf(a) * rr, at.y + rnd_range(v, 0.05f, 0.9f), at.z + sinf(a) * rr };
        p.y = fmaxf(p.y, ground(v, p) + 0.05f);
        Vector3 in = { -cosf(a), -0.2f, -sinf(a) }, tan = { -sinf(a), 0.0f, cosf(a) };
        Vector3 vel = Vector3Add(Vector3Scale(tan, rr * 2.4f), Vector3Scale(in, rr * 1.6f));
        Particle *q = emit(v, (i & 3) ? PARTICLE_GLOW : PARTICLE_STREAK, p, vel, rnd_range(v, 0.35f, 0.55f),
                           rnd_range(v, 0.06f, 0.13f), 0.0f, VOID_EDGE, ColorAlpha(VOID_DEEP, 0.0f));
        if (q) q->drag = 0.6f;
    }
    for (int i = per_frame(v, 14.0f); i > 0; --i) {   /* black smoke welling up out of it */
        Vector3 p = { at.x + rnd_range(v, -r, r) * 0.4f, at.y + 0.1f, at.z + rnd_range(v, -r, r) * 0.4f };
        Particle *q = emit(v, PARTICLE_SMOKE, p, (Vector3){ 0.0f, rnd_range(v, 0.4f, 1.0f), 0.0f }, rnd_range(v, 0.6f, 1.0f),
                           0.5f, 1.2f, ColorAlpha(VOID_DEEP, 0.7f), ColorAlpha(VOID_DEEP, 0.0f));
        if (q) q->drag = 1.0f;
    }
}

void vfx_mantle(Vfx *v, Vector3 at, float radius, float life_left, float time)
{
    float fade = fminf(1.0f, life_left * 6.0f);
    ground_ring_for(v, at, radius, 0.12f + 0.05f * sinf(time * 11.0f), ColorAlpha(FIRE, 0.45f * fade));
    ground_ring_for(v, at, radius * 0.45f, radius * 0.6f, ColorAlpha(FIRE_DEEP, 0.25f * fade));
    for (int i = per_frame(v, 70.0f * fade); i > 0; --i) {   /* flames wreathing the mage */
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.35f, 0.7f);
        Vector3 p = { at.x + cosf(a) * r, at.y + rnd_range(v, 0.0f, 1.7f), at.z + sinf(a) * r };
        Vector3 vel = { -sinf(a + time) * 0.8f, rnd_range(v, 1.2f, 2.8f), cosf(a + time) * 0.8f };
        Particle *q = emit(v, PARTICLE_GLOW, p, vel, rnd_range(v, 0.3f, 0.6f), rnd_range(v, 0.1f, 0.2f), 0.0f,
                           (i & 1) ? FIRE : COIN_GOLD, ColorAlpha(FIRE_DEEP, 0.0f));
        if (q) q->drag = 1.2f;
    }
    for (int i = per_frame(v, 24.0f * fade); i > 0; --i) {   /* embers skittering over the burning ground */
        float a = rnd_range(v, 0.0f, 2.0f * PI), r = radius * sqrtf(rnd(v));
        Vector3 p = { at.x + cosf(a) * r, at.y, at.z + sinf(a) * r };
        p.y = ground(v, p) + 0.08f;
        Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0.0f, rnd_range(v, 0.5f, 1.6f), 0.0f }, rnd_range(v, 0.3f, 0.6f),
                           0.08f, 0.0f, FIRE, ColorAlpha(FIRE_DEEP, 0.0f));
        if (q) q->drag = 1.5f;
    }
}

void vfx_elite_aura(Vfx *v, Vector3 pos, float height, const Entity *e)
{
    /* a thin haze in the colour of each modifier it carries */
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) {
        if (!((e->affixes >> a) & 1u)) continue;
        const EliteAffixDef *d = elite_affix_def((EliteAffix)a);
        Color c = { d->r, d->g, d->b, 255 };
        for (int i = per_frame(v, 6.0f); i > 0; --i) {
            float ang = rnd_range(v, 0.0f, 2.0f * PI), r = rnd_range(v, 0.2f, 0.6f);
            Vector3 p = { pos.x + cosf(ang) * r, pos.y + rnd_range(v, 0.1f, height), pos.z + sinf(ang) * r };
            Particle *q = emit(v, PARTICLE_GLOW, p, (Vector3){ 0, rnd_range(v, 0.3f, 0.8f), 0 }, rnd_range(v, 0.5f, 0.9f),
                               rnd_range(v, 0.05f, 0.09f), 0.0f, ColorAlpha(c, 0.8f), ColorAlpha(c, 0.0f));
            if (q) q->drag = 0.8f;
        }
    }
}
