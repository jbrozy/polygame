#include "rivers.h"
#include "world.h"
#include "world_noise.h"

typedef struct RiverFamily { i32 offset, period; u32 layer; } RiverFamily;
static const RiverFamily FAMILIES[RIVER_FAMILIES] = { { 32, 512, 31u }, { -150, 448, 35u } };

#define BEND_WIDE     FX_INT(190)   /* the sweep of the whole valley */
#define BEND_MIDDLE   FX_INT(70)
#define BEND_SMALL    FX_INT(17)
#define BEND_LIMIT    (BEND_WIDE + BEND_MIDDLE + BEND_SMALL)   /* twice the furthest swing: the anchor below may add as much */
#define ANCHOR_REACH  FX_INT(300)   /* near the spawn the main river keeps its place south of the camp */

#define HEADWATER_MIN FX_INT(120)   /* how far from its main river a tributary rises */
#define HEADWATER_VAR 90
#define HEADWATER_TAPER FX_INT(110)

/* Noise along a line in [-1/2, 1/2) and its slope per metre. */
static fx line_noise(u64 seed, u32 layer, i32 band, fx along, int bits, fx *slope)
{
    u64 s = LAYER_SEED(seed, layer);
    int shift = FX_SHIFT + bits;
    i32 i = along >> shift;
    fx f = (fx)(((i64)along - ((i64)i << shift)) >> bits);
    fx a = lattice_value(s, i, band * 131), b = lattice_value(s, i + 1, band * 131);
    *slope = fx_mul(b - a, 6 * fx_mul(f, FX_ONE - f)) >> bits;
    return lerp_fx(a, b, smoothstep01(f)) - FX_HALF;
}

static fx bends(u64 seed, u32 layer, i32 band, fx along, fx *slope)
{
    fx s0, s1, s2;
    fx n0 = line_noise(seed, layer, band, along, 8, &s0);
    fx n1 = line_noise(seed, layer + 1u, band, along, 7, &s1);
    fx n2 = line_noise(seed, layer + 2u, band, along, 5, &s2);
    *slope = fx_mul(s0, BEND_WIDE) + fx_mul(s1, BEND_MIDDLE) + fx_mul(s2, BEND_SMALL);
    return fx_mul(n0, BEND_WIDE) + fx_mul(n1, BEND_MIDDLE) + fx_mul(n2, BEND_SMALL);
}

i32 river_band(int family, fx across)
{
    i32 period = FAMILIES[family].period;
    i32 v = fx_to_int(across) - FAMILIES[family].offset + period / 2;
    return v >= 0 ? v / period : -((-v + period - 1) / period);
}

fx river_band_middle(int family, i32 band) { return FX_INT(FAMILIES[family].offset + band * FAMILIES[family].period); }

bool river_band_reaches(int family, i32 band, fx across, fx reach)
{
    return fx_abs(across - river_band_middle(family, band)) <= BEND_LIMIT + reach;
}

/* The main river of a band, without its width. */
static void main_course(u64 seed, i32 band, fx along, RiverPoint *p)
{
    p->across = FX_INT(FAMILIES[0].offset + band * FAMILIES[0].period) + bends(seed, FAMILIES[0].layer, band, along, &p->slope);
    if (band == 0 && fx_abs(along) < ANCHOR_REACH) {
        /* pulled over so that it passes the spawn where it should */
        fx unused;
        fx pull = -bends(seed, FAMILIES[0].layer, 0, 0, &unused);
        fx t = fx_div(fx_abs(along), ANCHOR_REACH);
        p->across += fx_mul(pull, FX_ONE - smoothstep01(t));
        fx fall = fx_div(fx_mul(pull, 6 * fx_mul(t, FX_ONE - t)), ANCHOR_REACH);
        p->slope += along < 0 ? fall : -fall;
    }
}

RiverPoint river_point(u64 seed, int family, i32 band, fx along)
{
    RiverPoint p;
    fx unused;
    if (family == 0) {
        main_course(seed, band, along, &p);
        p.half_width = FX_INT(7) + fx_mul(line_noise(seed, 34u, band, along, 7, &unused), FX_INT(5));
        return p;
    }
    p.across = FX_INT(FAMILIES[1].offset + band * FAMILIES[1].period) + bends(seed, FAMILIES[1].layer, band, along, &p.slope);

    /* which main river it belongs to: at each crossing it comes from one side only */
    p.half_width = -FX_INT(1000);
    i32 near = river_band(0, along);
    for (i32 k = near - 1; k <= near + 1; ++k) {
        u32 h = lattice_hash(LAYER_SEED(seed, 38u), band, k);
        RiverPoint mouth;
        main_course(seed, k, p.across, &mouth);
        fx up = along - mouth.across;                      /* metres up from the main river */
        if (!(h & 1u)) up = -up;
        fx length = HEADWATER_MIN + FX_INT((h >> 8) % HEADWATER_VAR);
        fx wide = FX_INT(4) + (fx)((h >> 16) & 0xFFFFu);
        fx w;
        if (up < 0)           w = wide + 4 * up;           /* ends in the main river */
        else if (up < length) w = PG_MIN(wide, fx_div(fx_mul(length - up, FX_INT(5)), HEADWATER_TAPER));
        else                  w = fx_mul(length - up, FX_RATIO(7, 10));   /* the hollow above the spring closes */
        p.half_width = PG_MAX(p.half_width, w);
    }
    return p;
}

RiverSample river_sample(u64 seed, fx x, fx z)
{
    RiverSample best = { FX_INT(4000), FX_ONE, 0 };
    for (int family = 0; family < RIVER_FAMILIES; ++family) {
        fx along = family ? z : x, across = family ? x : z;
        i32 near = river_band(family, across);
        for (i32 band = near - 1; band <= near + 1; ++band) {
            if (!river_band_reaches(family, band, across, FX_INT(140))) continue;
            RiverPoint p = river_point(seed, family, band, along);
            fx len = fx_sqrt(FX_ONE + fx_mul(p.slope, p.slope));
            /* measured across the slanted channel close by; far off, where every
             * small bend would show in the mountains, straight across the band */
            fx d = fx_abs(across - p.across);
            fx slant = FX_ONE - smoothstep01(PG_MIN(FX_ONE, d / 120));
            d = fx_div(d, FX_ONE + fx_mul(len - FX_ONE, slant));
            d += WORLD_RIVER_HALF_WIDTH - p.half_width;   /* a wide river's bank lies further out */
            if (d >= best.distance) continue;
            fx a = fx_div(FX_ONE, len), c = fx_div(p.slope, len);
            best.distance = d;
            best.flow_x = family ? c : a;
            best.flow_z = family ? a : c;
        }
    }
    best.distance = PG_MAX(best.distance, 0);
    return best;
}
