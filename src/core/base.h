/* base.h - fixed-width types and small helpers shared by every module. */
#ifndef PG_BASE_H
#define PG_BASE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <assert.h>

typedef int8_t   i8;
typedef int16_t  i16;
typedef int32_t  i32;
typedef int64_t  i64;
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)

#define PG_MIN(a, b) ((a) < (b) ? (a) : (b))
#define PG_MAX(a, b) ((a) > (b) ? (a) : (b))
#define PG_CLAMP(x, lo, hi) PG_MIN(PG_MAX((x), (lo)), (hi))

/* One copy per thread, for small caches of pure functions. */
#if defined(_MSC_VER)
#define PG_TLS __declspec(thread)
#else
#define PG_TLS _Thread_local
#endif

/* The simulation relies on two's complement and arithmetic right shift of
 * signed values. Every compiler we target does this; fail loudly if not. */
STATIC_ASSERT((-1 >> 1) == -1, "arithmetic right shift required");
STATIC_ASSERT((i32)0xFFFFFFFFu == -1, "two's complement required");

#endif
