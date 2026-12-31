/* decor_internal.h - shared by decor.c (scatter, cache, drawing),
 * decor_pieces.c (geometry) and glades.c (places in the woods). */
#ifndef PG_DECOR_INTERNAL_H
#define PG_DECOR_INTERNAL_H

#include "decor.h"
#include "mesh_build.h"

/* ------------------------------------------------------------ randomness */

/* Render-side hashing: integer only, so a seed looks the same everywhere,
 * but separate from the sim's generators so it can change freely. */
static inline u32 decor_hash(u64 seed, i32 x, i32 z, u32 layer)
{
    u64 h = seed ^ ((u64)(u32)x * 0x9E3779B97F4A7C15ULL) ^ ((u64)(u32)z * 0xC2B2AE3D27D4EB4FULL)
                 ^ ((u64)layer * 0xD6E8FEB86659FD93ULL);
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 29; h *= 0x94D049BB133111EBULL;
    h ^= h >> 32;
    return (u32)h;
}

typedef struct DRng { u32 state; } DRng;

static inline u32 drng_u32(DRng *r)
{
    r->state = r->state * 747796405u + 2891336453u;
    u32 w = ((r->state >> ((r->state >> 28u) + 4u)) ^ r->state) * 277803737u;
    return (w >> 22u) ^ w;
}
static inline float drng_f(DRng *r)                    { return (float)(drng_u32(r) >> 8) * (1.0f / 16777216.0f); }
static inline float drng_range(DRng *r, float a, float b) { return a + (b - a) * drng_f(r); }
static inline int   drng_int(DRng *r, int n)           { return (int)(drng_u32(r) % (u32)n); }
static inline bool  drng_chance(DRng *r, float p)      { return drng_f(r) < p; }

/* ------------------------------------------------------------ lights */

typedef enum DecorLightKind {
    LIGHT_FIRE,     /* a camp fire: flames, embers, a warm pool on the ground */
    LIGHT_CANDLE,   /* a small steady flame */
    LIGHT_GLOW,     /* a glowing cap or rune: a faint cold halo */
    LIGHT_SPIRIT,   /* something that should not be there: a pale drifting light */
    LIGHT_FIREFLY,  /* wanders around its spot, blinking */
} DecorLightKind;

typedef struct DecorLight {
    Vector3 pos;
    Color   color;
    float   size;
    u8      kind;     /* DecorLightKind */
    float   phase;    /* so neighbours do not flicker in step */
} DecorLight;

#define DECOR_MAX_LIGHTS 32

/* ------------------------------------------------------------ chunk build */

#define DECOR_GRID_STEP   1                       /* the terrain's grid spacing where it is finest */
#define DECOR_GRID_MARGIN 8                       /* glade pieces may reach this far out of their chunk */
#define DECOR_GRID_SIDE   ((WORLD_CHUNK_METRES + 2 * DECOR_GRID_MARGIN) / DECOR_GRID_STEP + 1)

/* A glade: one per 64 m cell at most, in a natural gap between the trees. */
typedef enum GladeKind {
    GLADE_NONE, GLADE_CAMP, GLADE_SHRINE, GLADE_STONES, GLADE_GRAVES, GLADE_GIBBET, GLADE_KIND_COUNT
} GladeKind;

#define GLADE_CELL_SHIFT 6   /* 64 m: two by two chunks */

typedef struct Glade {
    i32   gx, gz;
    u8    kind;     /* GladeKind */
    float x, z;     /* centre */
    float radius;   /* free ground around the centre */
    float yaw;
    u32   seed;
} Glade;

#define GLADE_CACHE_SLOTS 16

typedef struct GladeCache {
    u64   world_seed;
    bool  used[GLADE_CACHE_SLOTS];
    Glade slots[GLADE_CACHE_SLOTS];
    u32   next;
} GladeCache;

typedef struct DecorBuild {
    u64        seed;
    GladeCache *glades;
    i32        cx, cz;
    float      x0, z0;                      /* chunk origin */
    MeshBuild  fine, coarse;
    DecorLight lights[DECOR_MAX_LIGHTS];
    u32        light_count;
    const Model *models;                    /* PROP_COUNT forest models */
    const bool  *loaded;
    float      height[DECOR_GRID_SIDE * DECOR_GRID_SIDE];   /* the terrain mesh's corners */
} DecorBuild;

/* Ground height exactly on the drawn terrain triangles, so nothing floats. */
float decor_ground(const DecorBuild *b, float x, float z);

void  decor_add_light(DecorBuild *b, Vector3 pos, Color color, float size, DecorLightKind kind);

/* ------------------------------------------------------------ pieces */

/* Every piece is turned by yaw (radians) about its base and may lean:
 * tilt_x pitches it forward along its own z, tilt_z rolls it sideways. */
typedef struct Place {
    Vector3 base;
    float   yaw, tilt_x, tilt_z;
} Place;

static inline Place place_at(Vector3 base, float yaw) { Place p = { base, yaw, 0.0f, 0.0f }; return p; }

/* A forest model baked in with its vertex colours times 'tint'. 'sway' 0..1
 * lets its upper parts move in the wind. */
void piece_model(MeshBuild *mb, const DecorBuild *b, PropKind kind, Place p, float scale, Color tint, float sway);

/* A box from y = 0 to height, size 2*half_x by 2*half_z, its top shrunk by
 * 'taper' (1 = straight), lit by the low sun. */
void piece_box(MeshBuild *mb, Place p, Vector3 offset, float half_x, float half_z, float height, float taper, Color c);

/* A tuft of grass blades, coloured from base to tip. */
void piece_tuft(MeshBuild *mb, DRng *r, Vector3 base, int blades, float height, Color root, Color tip);

/* A leaf (or a scrap of bark) lying flat on the ground. */
void piece_leaf(MeshBuild *mb, DRng *r, Vector3 at, float size, Color c);

/* Old bones: a skull, a long bone, a rib cage. */
void piece_skull(MeshBuild *mb, Place p, float scale, Color bone);
void piece_long_bone(MeshBuild *mb, Place p, float length, Color bone);
void piece_ribs(MeshBuild *mb, Place p, float scale, Color bone);

/* A few bones strewn around a point. */
void piece_bone_scatter(MeshBuild *mb, const DecorBuild *b, DRng *r, float x, float z, float spread, int count);

/* Builds whatever glade lies in this chunk (glades.c). */
void glades_build(DecorBuild *b);

/* A quad lit by the sun, facing away from 'inside'; both sides if asked. */
void piece_panel(MeshBuild *mb, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 inside, Color col, bool two_sided);

/* mb_cylinder that stays still in the wind. */
void piece_cylinder(MeshBuild *mb, Vector3 bottom, float r0, float r1, float height, int sides, Color c);

/* A point given in a piece's own frame, in the world. */
Vector3 place_point(Place p, Vector3 local);

#endif
