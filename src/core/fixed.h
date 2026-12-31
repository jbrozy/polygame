/* fixed.h - Q16.16 fixed-point math for the simulation.
 *
 * Why fixed point: floating point results can differ between compilers,
 * optimisation levels and CPUs (x87 vs SSE, FMA contraction, libm versions).
 * Integer math gives bit-identical results everywhere, which is what replays,
 * leaderboard verification and lockstep multiplayer need.
 *
 * Rule: nothing under src/sim may use float or double. Rendering converts to
 * float at the boundary with fx_to_float().
 */
#ifndef PG_FIXED_H
#define PG_FIXED_H

#include "base.h"

typedef i32 fx;     /* Q16.16 */
typedef u16 Angle;  /* binary angle: 65536 units per full turn, wraps for free */

#define FX_SHIFT 16
#define FX_ONE   ((fx)1 << FX_SHIFT)
#define FX_HALF  (FX_ONE >> 1)

#define FX_INT(n)       ((fx)((n) * FX_ONE))
/* For compile-time constants only, e.g. FX_RATIO(3, 4) == 0.75. */
#define FX_RATIO(n, d)  ((fx)(((i64)(n) * FX_ONE) / (d)))

#define ANGLE_FULL_TURN 65536
#define ANGLE_QUARTER   16384
#define ANGLE_DEGREES(d) ((i32)(d) * ANGLE_FULL_TURN / 360)

static inline fx fx_mul(fx a, fx b) { return (fx)(((i64)a * (i64)b) >> FX_SHIFT); }
static inline fx fx_div(fx a, fx b) { return (fx)(((i64)a << FX_SHIFT) / b); }
static inline fx fx_abs(fx a)       { return a < 0 ? -a : a; }
static inline i32 fx_to_int(fx a)   { return a >> FX_SHIFT; }

/* Only for rendering and debug output. Never feed the result back into the sim. */
static inline float fx_to_float(fx a) { return (float)a / (float)FX_ONE; }
static inline float angle_to_radians(Angle a) { return (float)a * (6.28318530718f / 65536.0f); }

fx  fx_sqrt(fx a);
fx  fx_sin(Angle a);
fx  fx_cos(Angle a);

typedef struct Vec3fx { fx x, y, z; } Vec3fx;

static inline Vec3fx v3fx(fx x, fx y, fx z)            { Vec3fx v = { x, y, z }; return v; }
static inline Vec3fx v3fx_add(Vec3fx a, Vec3fx b)      { return v3fx(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline Vec3fx v3fx_sub(Vec3fx a, Vec3fx b)      { return v3fx(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline Vec3fx v3fx_scale(Vec3fx a, fx s)        { return v3fx(fx_mul(a.x, s), fx_mul(a.y, s), fx_mul(a.z, s)); }
static inline fx     v3fx_dot(Vec3fx a, Vec3fx b)      { return fx_mul(a.x, b.x) + fx_mul(a.y, b.y) + fx_mul(a.z, b.z); }

/* Length on the ground plane (x, z). Most gameplay distance checks are 2D. */
fx     v3fx_length_xz(Vec3fx a);
Vec3fx v3fx_normalize_xz(Vec3fx a);  /* returns zero vector for zero input */
fx     v3fx_length(Vec3fx a);
Vec3fx v3fx_normalize(Vec3fx a);     /* returns zero vector for zero input */

/* The yaw that faces along (x, z), the inverse of (sin yaw, cos yaw).
 * Integer atan2, within about 0.25 degrees. (0, 0) gives 0. */
Angle  angle_from_xz(fx x, fx z);

#endif
