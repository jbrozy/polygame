/* scar.c - how the veins of a slain boss grow (scar.h). */
#include "scar.h"
#include "sites.h"
#include "world.h"
#include "world_noise.h"
#include "../core/rng.h"

#define TRUNKS            7
#define TRUNK_START       FX_INT(5)              /* metres from the heart */
#define VEIN_STEP         FX_RATIO(22, 10)
#define VEIN_WANDER       ANGLE_DEGREES(27)      /* a turn per step, either way */
#define VEIN_THIN         FX_RATIO(968, 1000)    /* width kept per step */
#define VEIN_HAIR         FX_RATIO(14, 100)      /* thinner than this it ends */
#define VEIN_REACH        FX_RATIO(112, 100)     /* they wind: longer than the radius */
#define BRANCH_PERMILLE   125
#define BRANCH_DEPTH      3
#define MAX_SPROUTS       192

#define ROAD_CLEAR        (ROAD_HALF_WIDTH + FX_RATIO(6, 10))
#define CAMP_REFUGE       FX_INT(70)             /* as WORLD_CORRUPTION_SAFE_RADIUS */
#define REFUGE_FADE       FX_INT(10)
#define AREA_FADE         FX_INT(22)

/* A vein that still has to be grown. They wait in a queue, so that when the
 * pieces run out only the last, thinnest twigs are missing. */
typedef struct Sprout {
    fx    x, z, half_width, path;
    Angle yaw;
    u8    depth;
} Sprout;

static fx length_xz(fx x, fx z) { return v3fx_length_xz(v3fx(x, 0, z)); }

static bool in_refuge(const ScarTree *t, fx x, fx z)
{
    for (u32 i = 0; i < t->refuge_count; ++i)
        if (length_xz(x - t->refuge[i].x, z - t->refuge[i].z) < t->refuge[i].radius) return true;
    return false;
}

static void add_refuge(ScarTree *t, const WorldChange *scar, fx x, fx z, fx radius)
{
    ScarRefuge r = { x - scar->x, z - scar->z, radius };
    if (t->refuge_count == SCAR_MAX_REFUGES || length_xz(r.x, r.z) > SCAR_RADIUS + radius + REFUGE_FADE) return;
    t->refuge[t->refuge_count++] = r;
}

static void find_refuges(ScarTree *t, u64 seed, const WorldChange *scar)
{
    add_refuge(t, scar, 0, 0, CAMP_REFUGE);
    i32 cx = world_site_cell(scar->x), cz = world_site_cell(scar->z);
    for (i32 dz = -2; dz <= 2; ++dz)
        for (i32 dx = -2; dx <= 2; ++dx) {
            Site site = world_site(seed, cx + dx, cz + dz);
            if (site_is_settlement(&site)) add_refuge(t, scar, site.x, site.z, site.radius);
        }
}

static void grow_vein(ScarTree *t, u64 seed, const WorldChange *scar, Rng *rng, Sprout v, Sprout *queue, u32 *queued)
{
    const fx path_step = fx_div(VEIN_STEP, fx_mul(SCAR_RADIUS, VEIN_REACH));
    const Angle home = v.yaw;
    bool wet = world_river_distance(seed, scar->x + v.x, scar->z + v.z) < WORLD_RIVER_HALF_WIDTH;
    bool safe = in_refuge(t, v.x, v.z);
    while (v.half_width > VEIN_HAIR && v.path < FX_ONE && t->count < SCAR_MAX_VEINS) {
        v.yaw = (Angle)(v.yaw + rng_range(rng, -VEIN_WANDER, VEIN_WANDER));
        v.yaw = (Angle)(v.yaw + (i16)(u16)(home - v.yaw) / 4);
        fx x = v.x + fx_mul(fx_sin(v.yaw), VEIN_STEP), z = v.z + fx_mul(fx_cos(v.yaw), VEIN_STEP);
        fx wx = scar->x + x, wz = scar->z + z;

        /* out of the water or a refuge it may grow, but never into one */
        bool was_wet = wet, was_safe = safe;
        wet  = world_river_distance(seed, wx, wz) < WORLD_RIVER_HALF_WIDTH;
        safe = in_refuge(t, x, z);
        if ((wet && !was_wet) || (safe && !was_safe)) return;

        fx path = PG_MIN(v.path + path_step, FX_ONE);
        if (!safe && !was_safe && world_road_distance(seed, wx, wz) > ROAD_CLEAR)
            t->vein[t->count++] = (ScarVein){ v.x, v.z, x, z, v.half_width, v.path, path };
        v.x = x;
        v.z = z;
        v.path = path;
        v.half_width = fx_mul(v.half_width, VEIN_THIN);

        if (v.depth >= BRANCH_DEPTH || rng_range(rng, 0, 999) >= BRANCH_PERMILLE) continue;
        i32 side = rng_range(rng, 0, 1) ? 1 : -1;
        i32 turn = rng_range(rng, ANGLE_DEGREES(29), ANGLE_DEGREES(63));
        fx thinner = rng_range(rng, FX_RATIO(50, 100), FX_RATIO(75, 100));
        if (*queued == MAX_SPROUTS) continue;
        queue[(*queued)++] = (Sprout){ v.x, v.z, fx_mul(v.half_width, thinner), v.path, (Angle)(v.yaw + side * turn), (u8)(v.depth + 1) };
    }
}

static void grow_tree(ScarTree *t, u64 seed, const WorldChange *scar)
{
    t->count = t->refuge_count = 0;
    find_refuges(t, seed, scar);

    Rng rng;
    rng_seed(&rng, LAYER_SEED(seed, 80) ^ cell_bits(scar->x, scar->z), scar->subtype);
    Sprout queue[MAX_SPROUTS];
    u32 queued = 0;
    for (i32 k = 0; k < TRUNKS; ++k) {
        Angle yaw = (Angle)(k * ANGLE_FULL_TURN / TRUNKS + rng_range(&rng, 0, ANGLE_FULL_TURN * 6 / 10 / TRUNKS));
        fx half_width = rng_range(&rng, FX_RATIO(115, 100), FX_RATIO(190, 100));
        queue[queued++] = (Sprout){ fx_mul(fx_sin(yaw), TRUNK_START), fx_mul(fx_cos(yaw), TRUNK_START),
                                    half_width, FX_RATIO(5, 100), yaw, 0 };
    }
    for (u32 i = 0; i < queued; ++i) grow_vein(t, seed, scar, &rng, queue[i], queue, &queued);
}

const ScarTree *scar_tree(u64 world_seed, const WorldChange *scar)
{
    enum { SLOTS = 6 };   /* one per ladder tier */
    static PG_TLS struct { bool known; u64 seed; fx x, z; u8 subtype; ScarTree tree; } cache[SLOTS];
    u32 i = scar->subtype % SLOTS;
    if (!cache[i].known || cache[i].seed != world_seed || cache[i].x != scar->x || cache[i].z != scar->z
        || cache[i].subtype != scar->subtype) {
        grow_tree(&cache[i].tree, world_seed, scar);
        cache[i].seed = world_seed;
        cache[i].x = scar->x;
        cache[i].z = scar->z;
        cache[i].subtype = scar->subtype;
        cache[i].known = true;
    }
    return &cache[i].tree;
}

fx scar_area(u64 world_seed, const WorldChange *scar, fx x, fx z)
{
    fx dx = x - scar->x, dz = z - scar->z;
    if (fx_abs(dx) > SCAR_RADIUS + FX_INT(8) || fx_abs(dz) > SCAR_RADIUS + FX_INT(8)) return 0;
    fx ragged = fx_mul(value_noise(LAYER_SEED(world_seed, 81), x, z, 4) - FX_HALF, FX_INT(14));
    fx area = PG_CLAMP(fx_div(SCAR_RADIUS + ragged - length_xz(dx, dz), AREA_FADE), 0, FX_ONE);
    if (area == 0) return 0;
    const ScarTree *t = scar_tree(world_seed, scar);
    for (u32 i = 0; i < t->refuge_count; ++i) {
        fx out = length_xz(dx - t->refuge[i].x, dz - t->refuge[i].z) - t->refuge[i].radius;
        area = PG_MIN(area, PG_CLAMP(fx_div(out, REFUGE_FADE), 0, FX_ONE));
    }
    return area;
}

fx scar_growth(const WorldChange *scar, u32 tick)
{
    if (scar->since == WORLD_CHANGE_PENDING || tick < scar->since) return 0;
    return FX_INT(PG_MIN(tick - scar->since, SCAR_GROW_TICKS)) / (i32)SCAR_GROW_TICKS;
}

fx scar_pulse(const WorldChange *scar, u32 tick)
{
    if (scar_growth(scar, tick) < FX_ONE) return -1;
    u32 t = (tick - scar->since - SCAR_GROW_TICKS) % SCAR_PULSE_PERIOD;
    return t <= SCAR_PULSE_TRAVEL ? FX_INT(t) / (i32)SCAR_PULSE_TRAVEL : -1;
}

bool scar_vein_at(u64 world_seed, const WorldChange *scar, fx x, fx z, fx reach, fx *path)
{
    fx px = x - scar->x, pz = z - scar->z;
    const fx far = fx_mul(SCAR_RADIUS, VEIN_REACH) + TRUNK_START;
    if (fx_abs(px) > far || fx_abs(pz) > far) return false;
    const ScarTree *t = scar_tree(world_seed, scar);
    fx best = reach + 1;
    for (u32 i = 0; i < t->count; ++i) {
        const ScarVein *v = &t->vein[i];
        fx ax = px - v->x0, az = pz - v->z0;
        if (fx_abs(ax) > FX_INT(6) || fx_abs(az) > FX_INT(6)) continue;
        fx dx = v->x1 - v->x0, dz = v->z1 - v->z0;
        fx along = PG_CLAMP(fx_div(fx_mul(ax, dx) + fx_mul(az, dz), fx_mul(dx, dx) + fx_mul(dz, dz)), 0, FX_ONE);
        fx gap = length_xz(ax - fx_mul(dx, along), az - fx_mul(dz, along)) - v->half_width;
        if (gap >= best) continue;
        best = gap;
        *path = v->path0 + fx_mul(v->path1 - v->path0, along);
    }
    return best <= reach;
}
