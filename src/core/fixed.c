#include "fixed.h"

static const i32 SIN_QUARTER[] = {
#include "sin_table.inc"
};
#define SIN_TABLE_ENTRIES 1024
STATIC_ASSERT(ARRAY_COUNT(SIN_QUARTER) == SIN_TABLE_ENTRIES + 1, "sin table size");

/* Integer square root of a 64-bit value, bit by bit. Exact and portable. */
static u64 isqrt_u64(u64 n)
{
    u64 result = 0;
    u64 bit = (u64)1 << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= result + bit) {
            n -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

fx fx_sqrt(fx a)
{
    if (a <= 0) return 0;
    /* sqrt(a / 2^16) * 2^16 == sqrt(a * 2^16) */
    return (fx)isqrt_u64((u64)a << FX_SHIFT);
}

/* Quarter-wave lookup with linear interpolation.
 * angle: 16 bits = 2 bits quadrant + 10 bits table index + 4 bits fraction. */
fx fx_sin(Angle a)
{
    u32 quadrant = (u32)a >> 14;
    u32 within   = (u32)a & 0x3FFF;
    if (quadrant & 1) within = 0x4000 - within;  /* mirror for 2nd and 4th quadrant */

    u32 index = within >> 4;
    u32 frac  = within & 0xF;
    i32 value;
    if (index >= SIN_TABLE_ENTRIES) {
        value = SIN_QUARTER[SIN_TABLE_ENTRIES];
    } else {
        i32 lo = SIN_QUARTER[index];
        i32 hi = SIN_QUARTER[index + 1];
        value = lo + (((hi - lo) * (i32)frac) >> 4);
    }
    return (quadrant & 2) ? -value : value;
}

fx fx_cos(Angle a) { return fx_sin((Angle)(a + ANGLE_QUARTER)); }

fx v3fx_length_xz(Vec3fx a)
{
    u64 sq = (u64)((i64)a.x * a.x) + (u64)((i64)a.z * a.z);  /* Q32.32 */
    return (fx)isqrt_u64(sq);                                   /* back to Q16.16 */
}

Vec3fx v3fx_normalize_xz(Vec3fx a)
{
    fx len = v3fx_length_xz(a);
    if (len == 0) return v3fx(0, 0, 0);
    return v3fx(fx_div(a.x, len), 0, fx_div(a.z, len));
}

fx v3fx_length(Vec3fx a)
{
    u64 sq = (u64)((i64)a.x * a.x) + (u64)((i64)a.y * a.y) + (u64)((i64)a.z * a.z);
    return (fx)isqrt_u64(sq);
}

Vec3fx v3fx_normalize(Vec3fx a)
{
    fx len = v3fx_length(a);
    if (len == 0) return v3fx(0, 0, 0);
    return v3fx(fx_div(a.x, len), fx_div(a.y, len), fx_div(a.z, len));
}

/* atan(t) for t in [0, 1], in binary angle units. Uses the rational fit
 * atan(t) ~ t * pi/4 + 0.273 * t * (1 - t), max error 0.0038 rad. */
static i32 atan_unit(fx t)
{
    const i32 eighth = ANGLE_FULL_TURN / 8;                    /* pi/4 */
    const fx  bend   = FX_RATIO(2847, 1);                      /* 0.273 rad in angle units */
    return fx_to_int(t * eighth + fx_mul(bend, fx_mul(t, FX_ONE - t)) + FX_HALF);
}

Angle angle_from_xz(fx x, fx z)
{
    if (x == 0 && z == 0) return 0;
    fx ax = fx_abs(x), az = fx_abs(z);
    /* fold into the first octant: the angle from +z towards +x */
    i32 a = ax <= az ? atan_unit(fx_div(ax, az)) : ANGLE_QUARTER - atan_unit(fx_div(az, ax));
    if (z < 0) a = ANGLE_FULL_TURN / 2 - a;
    if (x < 0) a = -a;
    return (Angle)a;
}
