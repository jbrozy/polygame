#include "cascade.h"
#include "rivers.h"
#include "world.h"
#include "world_noise.h"
#include "sites.h"
#include "../core/rng.h"

/* River banks are cut into slots this long; about one slot in four has a
 * cascade, on one bank or the other. */
#define SLOT_METRES     72
#define MOUTH           FX_INT(3)          /* the first riser starts this far up the bank */
#define BOWL            FX_RATIO(45, 100)  /* how far a pool dips below its rim */
#define MAX_CUT         FX_RATIO(24, 10)   /* deepest a channel cuts into its hill */
#define SAFE_RADIUS     FX_INT(80)         /* none this close to the spawn */

static fx clamp01(fx v) { return PG_CLAMP(v, 0, FX_ONE); }

void cascade_local(const Cascade *c, fx x, fx z, fx *s, fx *t)
{
    fx dx = x - c->x, dz = z - c->z;
    *s = fx_mul(dx, c->ux) + fx_mul(dz, c->uz);
    *t = fx_mul(dx, c->uz) - fx_mul(dz, c->ux);
}

void cascade_world(const Cascade *c, fx s, fx t, fx *x, fx *z)
{
    *x = c->x + fx_mul(s, c->ux) + fx_mul(t, c->uz);
    *z = c->z + fx_mul(s, c->uz) - fx_mul(t, c->ux);
}

/* Shape only: where the slot's cascade would be, before checking its ground. */
static bool cascade_candidate(u64 seed, int axis, i32 slot, i32 band, Cascade *c)
{
    u32 h = lattice_hash(LAYER_SEED(seed, 40 + axis), slot, band);
    if ((h & 0xFFu) >= 68u) return false;   /* about 27 % of slots */

    Rng r;
    rng_seed(&r, h, 7);
    fx along = FX_INT(slot * SLOT_METRES + 12) + rng_range(&r, 0, FX_INT(48));
    fx side  = (h >> 8) & 1u ? FX_ONE : -FX_ONE;
    RiverPoint p = river_point(seed, axis, band, along);
    if (p.half_width < FX_INT(3)) return false;   /* no river, or only its headwater */
    fx dm = p.slope;
    fx len = fx_sqrt(FX_ONE + fx_mul(dm, dm));
    fx across = p.across;
    /* the normal of the centre line, turned to the chosen bank */
    fx n_along = fx_mul(fx_div(-dm, len), side), n_across = fx_mul(fx_div(FX_ONE, len), side);
    fx foot = p.half_width - FX_HALF;

    *c = (Cascade){ 0 };
    c->axis = (u8)axis;
    c->slot = slot;
    c->band = band;
    c->seed = rng_next(&r);
    if (axis == 0) {
        c->x  = along + fx_mul(n_along, foot);
        c->z  = across + fx_mul(n_across, foot);
        c->ux = n_along;
        c->uz = n_across;
    } else {
        c->z  = along + fx_mul(n_along, foot);
        c->x  = across + fx_mul(n_across, foot);
        c->uz = n_along;
        c->ux = n_across;
    }
    c->half_width = FX_RATIO(16, 10) + rng_range(&r, 0, FX_RATIO(8, 10));
    c->steps = (u8)(3 + rng_range(&r, 0, 2));
    c->level[0] = WORLD_WATER_LEVEL;
    fx s = MOUTH;
    for (u32 k = 1; k <= c->steps; ++k) {
        fx drop = FX_RATIO(13, 10) + rng_range(&r, 0, FX_RATIO(7, 10));
        if (k == c->steps && (h >> 9) & 1u) drop += FX_RATIO(4, 10);   /* sometimes a taller last fall */
        c->rise_start[k] = s;
        s += fx_mul(drop, FX_RATIO(125, 100));                          /* risers no steeper than 4:5 */
        c->rise_end[k] = s;
        s += FX_RATIO(26, 10) + rng_range(&r, 0, FX_RATIO(16, 10));     /* the pool above it */
        c->level[k] = c->level[k - 1] + drop;
    }
    c->length = s;
    return true;
}

/* The water line at s: the risers and the pool levels, without the bowls. */
static fx water_line(const Cascade *c, fx s)
{
    if (s < c->rise_start[1]) return c->level[0];
    for (u32 k = 1; k <= c->steps; ++k) {
        if (s < c->rise_end[k]) {
            fx f = fx_div(s - c->rise_start[k], c->rise_end[k] - c->rise_start[k]);
            return c->level[k - 1] + fx_mul(c->level[k] - c->level[k - 1], f);
        }
        if (k == c->steps || s < c->rise_start[k + 1]) return c->level[k];
    }
    return c->level[c->steps];
}

/* The top of the banks: a steady climb, never less than a metre over the water beside it. */
static fx bank_top(const Cascade *c, fx s)
{
    fx top = c->level[c->steps] + FX_RATIO(14, 10);
    fx low = WORLD_WATER_LEVEL + FX_RATIO(9, 10);
    fx line = low + fx_mul(top - low, clamp01(fx_div(s, c->length)));
    return PG_MAX(line, water_line(c, PG_MIN(s, c->length)) + FX_RATIO(12, 10));
}

/* The land a cascade needs: dry, clear of the spawn, sites and roads, and
 * not already higher than the hill it raises. */
static bool cascade_ground_ok(u64 seed, const Cascade *c)
{
    if (v3fx_length_xz(v3fx(c->x, 0, c->z)) < SAFE_RADIUS + c->length) return false;
    fx mid_x, mid_z, top_x, top_z, back_x, back_z;
    cascade_world(c, c->length / 2, 0, &mid_x, &mid_z);
    cascade_world(c, c->length, 0, &top_x, &top_z);
    cascade_world(c, c->length + FX_INT(12), 0, &back_x, &back_z);
    /* another river behind it would be dammed by the hill */
    if (world_river_distance(seed, top_x, top_z) < WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH + FX_INT(12)) return false;
    if (world_river_distance(seed, back_x, back_z) < WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH + FX_INT(6)) return false;
    if (world_height_uncascaded(seed, mid_x, mid_z) > bank_top(c, c->length / 2) + FX_HALF) return false;
    if (world_height_uncascaded(seed, top_x, top_z) > bank_top(c, c->length) + FX_HALF) return false;
    /* nor squeezed in under a mountain wall */
    for (fx s = c->length / 4; s <= c->length; s += c->length / 4)
        for (i32 side = -1; side <= 1; side += 2) {
            fx x, z;
            cascade_world(c, s, side * c->half_width, &x, &z);
            if (world_height_uncascaded(seed, x, z) > bank_top(c, s) + FX_INT(1)) return false;
            cascade_world(c, s, side * (c->half_width + CASCADE_BANK + FX_INT(2)), &x, &z);
            if (world_height_uncascaded(seed, x, z) > bank_top(c, s) + FX_INT(3)) return false;
        }
    const fx road_clear = ROAD_HALF_WIDTH + FX_INT(10);
    if (world_road_distance(seed, mid_x, mid_z) < road_clear) return false;
    if (world_road_distance(seed, top_x, top_z) < road_clear) return false;
    if (world_road_distance(seed, back_x, back_z) < road_clear) return false;
    i32 scx = world_site_cell(mid_x), scz = world_site_cell(mid_z);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            Site site = world_site(seed, scx + dx, scz + dz);
            if (site.kind == SITE_NONE) continue;
            if (v3fx_length_xz(v3fx(site.x - mid_x, 0, site.z - mid_z)) < site.radius + c->length / 2 + FX_INT(28)) return false;
        }
    return true;
}

static bool cascade_touches(const Cascade *c, fx x, fx z, fx reach)
{
    fx s, t;
    cascade_local(c, x, z, &s, &t);
    return s > -FX_INT(3) - reach && s < c->length + CASCADE_HILL_BACK + reach &&
           fx_abs(t) < c->half_width + FX_INT(3) + CASCADE_HILL_SIDE + reach;
}

u32 world_cascades_near(u64 seed, fx x, fx z, fx reach, Cascade *out, u32 max)
{
    u32 n = 0;
    for (int axis = 0; axis < 2 && n < max; ++axis) {
        fx along  = axis == 0 ? x : z;
        fx across = axis == 0 ? z : x;
        i32 near = river_band(axis, across);
        fx span = FX_INT(80) + reach;   /* foot to farthest corner, plus the foot's jitter */
        i32 s0 = (i32)((along - span - FX_INT(60)) >> FX_SHIFT), s1 = (i32)((along + span) >> FX_SHIFT);
        s0 = s0 >= 0 ? s0 / SLOT_METRES : -((-s0 + SLOT_METRES - 1) / SLOT_METRES);
        s1 = s1 >= 0 ? s1 / SLOT_METRES : -((-s1 + SLOT_METRES - 1) / SLOT_METRES);
        /* a wide bend can bring the course of the next band nearer */
        for (i32 k = 0; k < 3 * (s1 - s0 + 1) && n < max; ++k) {
            i32 slot = s0 + k / 3, band = near - 1 + k % 3;
            Cascade c;
            if (!river_band_reaches(axis, band, across, FX_INT(80) + reach)) continue;
            if (!cascade_candidate(seed, axis, slot, band, &c)) continue;
            if (!cascade_touches(&c, x, z, reach)) continue;
            if (!cascade_ground_ok(seed, &c)) continue;
            out[n++] = c;
        }
    }
    return n;
}

fx cascade_floor(const Cascade *c, fx s)
{
    if (s < c->rise_start[1]) {   /* the mouth shelves down into the river bed */
        fx u = clamp01(fx_div(c->rise_start[1] - s, FX_INT(2)));
        return c->level[0] - fx_mul(FX_RATIO(55, 100), u);
    }
    for (u32 k = 1; k <= c->steps; ++k) {
        if (s < c->rise_end[k]) {
            fx f = fx_div(s - c->rise_start[k], c->rise_end[k] - c->rise_start[k]);
            return c->level[k - 1] + fx_mul(c->level[k] - c->level[k - 1], f);
        }
        fx next = k < c->steps ? c->rise_start[k + 1] : c->length;
        if (s < next) {
            fx u = fx_div(s - c->rise_end[k], next - c->rise_end[k]);
            return c->level[k] - fx_mul(BOWL, 4 * fx_mul(u, FX_ONE - u));
        }
    }
    return c->level[c->steps] + fx_mul(s - c->length, FX_RATIO(3, 10));   /* the spring's gully */
}

fx cascade_shape(const Cascade *c, fx h, fx s, fx t)
{
    fx at = fx_abs(t);
    fx inner = c->half_width + FX_INT(3);
    if (s < -FX_INT(2) || s > c->length + CASCADE_HILL_BACK || at > inner + CASCADE_HILL_SIDE) return h;

    /* the hill: banks that climb with the falls, fading into the land around */
    fx w = smoothstep01(clamp01(fx_div(s + FX_INT(2), FX_INT(6))));
    if (s > c->length) w = fx_mul(w, smoothstep01(FX_ONE - fx_div(s - c->length, CASCADE_HILL_BACK)));
    if (at > inner) w = fx_mul(w, smoothstep01(FX_ONE - fx_div(at - inner, CASCADE_HILL_SIDE)));
    fx top = bank_top(c, s);
    if (top > h) h += fx_mul(top - h, w);

    /* the channel: flat across its floor, walls sloping up to the hill */
    if (s < -FX_INT(2) || s > c->length + FX_INT(3) || at > c->half_width + CASCADE_BANK) return h;
    fx cut = FX_ONE;
    if (at > c->half_width) cut = smoothstep01(FX_ONE - fx_div(at - c->half_width, CASCADE_BANK));
    if (s < FX_INT(1)) cut = fx_mul(cut, smoothstep01(fx_div(s + FX_INT(2), FX_INT(3))));   /* the mouth opens into the river */
    if (s > c->length) cut = fx_mul(cut, FX_ONE - fx_div(s - c->length, FX_INT(3)));
    fx bed = cascade_floor(c, s);
    if (h > bed) h -= fx_mul(PG_MIN(h - bed, MAX_CUT), cut);
    return h;
}

bool world_in_cascade_channel(u64 seed, fx x, fx z, fx margin)
{
    Cascade near[CASCADE_MAX_NEAR];
    u32 n = world_cascades_near(seed, x, z, 0, near, CASCADE_MAX_NEAR);
    for (u32 i = 0; i < n; ++i) {
        fx s, t;
        cascade_local(&near[i], x, z, &s, &t);
        if (s > -FX_INT(1) - margin && s < near[i].length + FX_INT(3) + margin &&
            fx_abs(t) < near[i].half_width + CASCADE_BANK + margin) return true;
    }
    return false;
}
