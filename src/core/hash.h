/* hash.h - FNV-1a 64-bit, fed one value at a time.
 *
 * Values are hashed field by field in little-endian order, never as raw
 * struct memory, so padding bytes and host byte order cannot leak into the
 * result. Two machines that agree on the game state agree on its hash.
 */
#ifndef PG_HASH_H
#define PG_HASH_H

#include "base.h"

typedef struct Hasher { u64 value; } Hasher;

static inline void hasher_init(Hasher *h) { h->value = 14695981039346656037ULL; }
static inline void hasher_u8(Hasher *h, u8 v) { h->value = (h->value ^ v) * 1099511628211ULL; }
static inline void hasher_u16(Hasher *h, u16 v) { hasher_u8(h, (u8)v); hasher_u8(h, (u8)(v >> 8)); }
static inline void hasher_u32(Hasher *h, u32 v) { hasher_u16(h, (u16)v); hasher_u16(h, (u16)(v >> 16)); }
static inline void hasher_u64(Hasher *h, u64 v) { hasher_u32(h, (u32)v); hasher_u32(h, (u32)(v >> 32)); }
static inline void hasher_i32(Hasher *h, i32 v) { hasher_u32(h, (u32)v); }
static inline u64  hasher_finish(const Hasher *h) { return h->value; }

/* The part of a seed that comes from a cell of the world: the same value as
 *   ((u64)(u32)x * A) ^ ((u64)(u32)z * B)
 * but never written that way. In a loop over cells a Release build of MSVC
 * turns the product into a running sum and forgets that (u32)x wraps from -1
 * to 0, so Windows found other things near the axes of the world. */
static inline u64 cell_axis_bits(i32 c, u64 factor) { return (u64)(i64)c * factor + (c < 0 ? factor << 32 : 0u); }
static inline u64 cell_bits(i32 x, i32 z)
{
    return cell_axis_bits(x, 0x9E3779B97F4A7C15ull) ^ cell_axis_bits(z, 0xC2B2AE3D27D4EB4Full);
}

#endif
