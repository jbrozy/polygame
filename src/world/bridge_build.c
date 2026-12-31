/* bridge_build.c - the bridges themselves: stone arches, a roofed timber
 * bridge, trestles, stone slabs, felled trunks. Where they stand: bridges.h.
 *
 * Local z runs along the bridge, x across it. y = 0 is the first block that
 * stands clear of the water; what stands in the river goes down to -BED. The
 * deck lies as bridge_deck says; everything else hangs from it.
 *
 * Nothing here is new: decks give between their supports, parapets have lost
 * stones to the river, planks were replaced by others. Whatever is missing,
 * a way as wide as a cart's track (WAY) down the middle always holds. */
#include "building_cut.h"
#include "bridges.h"
#include "world.h"
#include "world_noise.h"

#define BED    BUILD_CELLAR
#define SHORE  (fx_to_int(BRIDGE_BANK) * WORLD_BLOCKS_PER_METRE)   /* blocks of deck over dry land at either end */
#define WAY    3    /* blocks to each side of the middle */
#define MARGIN 4    /* room beside the deck, for cutwaters, eaves and leaning piles */

Size bridge_size(BuildingKind kind, i32 along)
{
    switch (kind) {
    case BUILD_BRIDGE_COVERED: return (Size){ 18 + 2 * MARGIN, 30, along };
    case BUILD_BRIDGE_TIMBER:  return (Size){ 15 + 2 * MARGIN, 14, along };
    case BUILD_BRIDGE_SLABS:   return (Size){ 9 + 2 * MARGIN, 4, along };
    case BUILD_BRIDGE_LOGS:    return (Size){ 9 + 2 * MARGIN, 8, along };
    default:                   return (Size){ 19 + 2 * MARGIN, 16, along };
    }
}

/* -------------------------------------------------------------------- deck */

i32 bridge_deck(const Building *b, i32 along)
{
    const i64 last = PG_MAX(b->depth - 1, 1), z = PG_CLAMP(along, 0, (i32)last);
    const i64 window = 4 * z * (last - z) * FX_ONE / (last * last);   /* 0 at the ends, 1 in the middle */
    i32 hump = 0, give = 0;   /* blocks; how far old timbers and tired piers have sunk, in quarters */
    switch (b->kind) {
    case BUILD_BRIDGE_STONE:  hump = PG_CLAMP(b->depth / 12, 3, 10) - (i32)(b->seed >> 7 & 1u); give = 3; break;
    case BUILD_BRIDGE_TIMBER: hump = 1 + (i32)(b->seed >> 7 & 1u);                             give = 5; break;
    case BUILD_BRIDGE_LOGS:   give = 4; break;
    case BUILD_BRIDGE_SLABS:  give = 4; break;
    default: break;
    }
    const fx sunk = fx_mul(value_noise(b->seed ^ 0x5A6u, FX_INT((i32)z), 0, 4), (fx)window);
    const fx rise = b->climb * (fx)(z * FX_ONE / last) + hump * (fx)window - sunk * give / 4;
    return b->deck + ((rise + FX_HALF) >> FX_SHIFT);
}

/* ----------------------------------------------------------------- shared */

typedef struct Bridge {
    const Cut *c;
    const Building *b;
    i32 w, d;           /* local size */
    i32 x0, x1;         /* the deck, up to but not including x1 */
    i32 mid;
    i32 decay;
    u32 seed;
} Bridge;

static Bridge bridge_of(const Cut *c)
{
    const Building *b = c->shop->of;
    return (Bridge){ .c = c, .b = b, .w = c->w, .d = c->d, .x0 = MARGIN, .x1 = c->w - MARGIN, .mid = c->w / 2, .decay = b->decay, .seed = b->seed };
}

/* 0 .. 255, the same for the same spot and purpose. */
static i32 luck(const Bridge *b, u32 purpose, i32 p, i32 q) { return (i32)(lattice_hash(b->seed + purpose * 7919u, p, q) & 255u); }
/* The same, broad and smooth: damage comes in stretches. */
static i32 drift(const Bridge *b, u32 purpose, i32 p, i32 q, int bits) { return fx_to_int(value_noise(b->seed + purpose * 7919u, FX_INT(p), FX_INT(q), bits) * 256); }

static bool on_way(const Bridge *b, i32 x) { return x >= b->mid - WAY && x <= b->mid + WAY; }

/* Rough masonry: long stones, a dark or pale one now and then. */
static u8 rubble_stone(const Bridge *b, i32 x, i32 y, i32 z)
{
    const i32 h = luck(b, 1u + (u32)(y + BED) * 31u, (x + (y & 1)) >> 1, (z + 2 * (y & 1)) >> 2);
    return h < 70 ? BLOCK_STONE_DARK : h < 90 ? BLOCK_STONE_PALE : h < 130 ? BLOCK_COBBLE : BLOCK_STONE;
}

static void rubble_box(const Bridge *b, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1)
{
    for (i32 y = y0; y < y1; ++y)
        for (i32 z = z0; z < z1; ++z)
            for (i32 x = x0; x < x1; ++x) put(b->c, x, y, z, rubble_stone(b, x, y, z));
}

/* What carts, frost and grass have made of a paved surface. */
static u8 paving(const Bridge *b, i32 x, i32 z)
{
    const i32 worn = drift(b, 2, x, z, 3), grain = luck(b, 3, x, z), off = x > b->mid ? x - b->mid : b->mid - x;
    if (off == WAY + 1 && grain < 170) return BLOCK_STONE_DARK;               /* the ruts of two centuries */
    if (worn + (off > WAY + 2 ? 60 : 0) + b->decay / 5 > 225) return grain < 110 ? BLOCK_SOIL : BLOCK_STONE_MOSSY;
    return grain < 40 ? BLOCK_STONE_DARK : BLOCK_COBBLE;
}

/* The end of a bridge on dry land: a ramp between low walls of heaped stone. */
static void causeway(const Bridge *b, i32 z0, i32 z1, i32 x0, i32 x1, bool paved)
{
    for (i32 z = z0; z < z1; ++z) {
        const i32 top = bridge_deck(b->b, z);
        rubble_box(b, x0, -BED, z, x1, top - 1, z + 1);
        for (i32 x = x0; x < x1; ++x) {
            const bool edge = x == x0 || x == x1 - 1;
            put(b->c, x, top - 1, z, edge ? rubble_stone(b, x, top, z) : paved ? paving(b, x, z) : drift(b, 4, x, z, 2) < 150 ? BLOCK_SOIL : BLOCK_COBBLE);
        }
    }
}

/* A light at a bridge that somebody still looks after, else its bare post. */
static void lamp_post(const Bridge *b, i32 x, i32 y, i32 z, int inward)
{
    const i32 tall = 8;
    box(b->c, x, y, z, x + 1, y + tall, z + 1, BLOCK_TIMBER_DARK);
    put(b->c, x + inward, y + tall - 1, z, BLOCK_TIMBER_DARK);
    if (b->b->lit) put(b->c, x + inward, y + tall - 2, z, BLOCK_LANTERN);
    else if (luck(b, 5, x, z) < 120) put(b->c, x + inward, y + tall - 2, z, BLOCK_COBWEB);
}

/* ------------------------------------------------------------- stone arches */

static i32 whole_root(i32 v) { return fx_to_int(fx_sqrt(FX_INT(PG_CLAMP(v, 0, 32000)))); }

/* Cutwaters: the piers run out into the stream in a wedge on both sides and
 * end in a sloping cap below the deck. */
static void cutwater(const Bridge *b, i32 z0, i32 z1, i32 x0, i32 x1, i32 top)
{
    const i32 thick = z1 - z0;
    for (i32 k = 1; k <= 3; ++k) {
        const i32 in = (k * thick) / 7, cap = top - 2 * k + (luck(b, 6, z0, k) < 60 ? 1 : 0);
        if (thick - 2 * in < 1) break;
        rubble_box(b, x0 - k, -BED, z0 + in, x0 - k + 1, cap, z1 - in);
        rubble_box(b, x1 + k - 1, -BED, z0 + in, x1 + k, cap, z1 - in);
    }
}

typedef struct Span { i32 z0, z1; } Span;   /* between two supports */

/* Supports in the water, set out by eye: their spans, first to last. */
static u32 set_out(const Bridge *b, i32 want, i32 thick, i32 most, Span *span)
{
    const i32 a = SHORE - 3, e = b->d - SHORE + 3;
    const u32 n = (u32)PG_CLAMP((e - a + want / 2) / want, 1, most);
    i32 at = a;
    for (u32 i = 0; i < n; ++i) {
        i32 end = e;
        if (i + 1 < n) end = a + (e - a) * (i32)(i + 1) / (i32)n - thick / 2 + dice(b->c, -2, 2);
        span[i] = (Span){ at, end };
        at = end + thick;
    }
    return n;
}

/* Under the arch of a span: the first block of stone above z. */
static i32 arch_at(const Bridge *b, Span s, i32 z)
{
    const i32 wide = s.z1 - s.z0, off = 2 * (z - s.z0) - (wide - 1), spring = 0;
    const i32 crown = bridge_deck(b->b, (s.z0 + s.z1) / 2) - 3, rise = PG_MAX(crown - spring, 1);
    return spring + rise * whole_root(PG_MAX(wide * wide - off * off, 0)) / wide;
}

/* How much of the parapet stands at z on one side, in blocks. */
static i32 parapet_left(const Bridge *b, i32 z, int side, i32 whole)
{
    const i32 harm = drift(b, 10u + (u32)side, z, 0, 4) + b->decay * 2 / 3 - 150;
    if (harm <= 0) return whole;
    return PG_CLAMP(whole - harm / 14 - (luck(b, 12, z >> 1, side) < 70), 0, whole);
}

/* The crown has come down. Somebody laid beams over the hole, and boards on
 * them, and that was long ago too. */
static void broken_crown(const Bridge *b, Span s)
{
    const Cut *c = b->c;
    const i32 centre = (s.z0 + s.z1) / 2 + dice(c, -2, 2), half = PG_CLAMP((s.z1 - s.z0) / 4 + dice(c, -1, 1), 3, 8);
    for (i32 z = centre - half - 2; z <= centre + half + 2; ++z)
        for (i32 x = 0; x < b->w; ++x)
            for (i32 y = 0; y < bridge_deck(b->b, z) + 8; ++y) {
                const i32 ragged = luck(b, 20, x >> 1, y >> 1) % 3 + (y < bridge_deck(b->b, z) - 2 ? 1 : 0);
                if (z >= centre - half - ragged + 1 && z <= centre + half + ragged - 1 && look(c, x, y, z) > BLOCK_AIR) put(c, x, y, z, BLOCK_AIR);
            }
    const i32 from = centre - half - 4, to = centre + half + 4;
    for (i32 k = -1; k <= 1; ++k)
        for (i32 z = from; z <= to; ++z) box(c, b->mid + k * 5, bridge_deck(b->b, z) - 2, z, b->mid + k * 5 + 1, bridge_deck(b->b, z) - 1, z + 1, BLOCK_TIMBER_DARK);
    for (i32 z = from + 1; z < to; ++z) {
        const i32 y = bridge_deck(b->b, z) - 1, short_by = luck(b, 21, z, 0) % 3, shift = luck(b, 22, z, 0) % 3 - 1;
        for (i32 x = b->mid - 7 + short_by + shift; x <= b->mid + 7 - short_by + shift; ++x)
            if (on_way(b, x) || luck(b, 23, x >> 2, z) > 40) put(c, x, y, z, luck(b, 24, z, 1) < 90 ? BLOCK_PLANK : BLOCK_PLANK_DARK);
    }
    for (int side = 0; side < 2; ++side) {   /* a pole to hold on to */
        const i32 x = side ? b->mid + 8 : b->mid - 8;
        if (luck(b, 25, side, 0) < 80) continue;
        for (i32 z = from; z <= to; ++z) {
            const i32 y = bridge_deck(b->b, z);
            const bool post = z == from || z == to || z == centre;
            if (post) box(c, x, y - 2, z, x + 1, y + 4, z + 1, BLOCK_TIMBER_DARK);
            else put(c, x, y + 3 - (z > centre && luck(b, 26, side, 0) < 90), z, BLOCK_TIMBER);
        }
    }
}

/* A wayside shrine over a pier: a pillar, and on it a little stone house for
 * a candle. (x, z) is the middle of its foot. */
static void shrine(const Bridge *b, i32 x, i32 y, i32 z)
{
    const Cut *c = b->c;
    const int open = x > b->mid ? -1 : 1;   /* towards the road */
    box(c, x - 1, y, z - 1, x + 2, y + 1, z + 2, BLOCK_STONE_DARK);
    box(c, x, y + 1, z, x + 1, y + 5, z + 1, BLOCK_STONE);
    if (luck(b, 30, 0, 0) < b->decay - 40) return;   /* broken off */
    box(c, x - 1, y + 5, z - 1, x + 2, y + 6, z + 2, BLOCK_STONE_PALE);
    box(c, x - 1, y + 6, z - 1, x + 2, y + 8, z + 2, BLOCK_STONE_DARK);
    box(c, PG_MIN(x, x + open), y + 6, z, PG_MAX(x, x + open) + 1, y + 8, z + 1, BLOCK_AIR);
    box(c, x - 1, y + 8, z - 1, x + 2, y + 9, z + 2, BLOCK_SLATE_WORN);
    put(c, x, y + 9, z, BLOCK_SLATE_WORN);
    if (b->decay < 130) put(c, x, y + 6, z, BLOCK_CANDLE);   /* somebody still comes */
}

void build_bridge_stone(const Cut *c)
{
    const Bridge b = bridge_of(c);
    enum { PIER = 7, MOST = 4, WALL = 4 };
    Span span[MOST];
    const u32 spans = set_out(&b, 34, PIER, MOST, span);

    causeway(&b, 0, span[0].z0, b.x0, b.x1, true);
    causeway(&b, span[spans - 1].z1, b.d, b.x0, b.x1, true);
    for (u32 i = 0; i < spans; ++i) {
        const Span s = span[i];
        for (i32 z = s.z0; z < s.z1; ++z) {
            const i32 top = bridge_deck(b.b, z), from = arch_at(&b, s, z);
            rubble_box(&b, b.x0, from, z, b.x1, top - 1, z + 1);
            for (int side = 0; side < 2; ++side)   /* the ring of the arch, long stones and short ones */
                for (i32 k = 0; k < 2 + ((z - s.z0) / 2 & 1) && from + k < top - 1; ++k)
                    put(c, side ? b.x1 - 1 : b.x0, from + k, z, (z - s.z0) / 2 % 3 ? BLOCK_STONE_PALE : BLOCK_STONE_DARK);
            for (i32 x = b.x0; x < b.x1; ++x) put(c, x, top - 1, z, paving(&b, x, z));
        }
        if (i + 1 == spans) break;
        for (i32 z = s.z1; z < span[i + 1].z0; ++z) {
            rubble_box(&b, b.x0, -BED, z, b.x1, bridge_deck(b.b, z) - 1, z + 1);
            for (i32 x = b.x0; x < b.x1; ++x) put(c, x, bridge_deck(b.b, z) - 1, z, paving(&b, x, z));
        }
        cutwater(&b, s.z1, span[i + 1].z0, b.x0, b.x1, bridge_deck(b.b, s.z1 + PIER / 2) - 1);
    }

    /* parapets on a course of stone that stands out a little, posts at their ends */
    for (int side = 0; side < 2; ++side) {
        const i32 x = side ? b.x1 - 2 : b.x0, out = side ? b.x1 : b.x0 - 1;
        for (i32 z = 0; z < b.d; ++z) {
            const i32 y = bridge_deck(b.b, z), stands = parapet_left(&b, z, side, WALL);
            if (luck(&b, 13, z >> 1, side) > b.decay / 5) put(c, out, y - 1, z, BLOCK_STONE_DARK);
            rubble_box(&b, x, y, z, x + 2, y + stands, z + 1);
            if (stands == WALL) box(c, x, y + WALL - 1, z, x + 2, y + WALL, z + 1, luck(&b, 14, z >> 2, side) < 200 ? BLOCK_STONE_PALE : BLOCK_STONE_DARK);
        }
        for (int end = 0; end < 2; ++end) {
            const i32 z = end ? b.d - 3 : 0, y = bridge_deck(b.b, z), px = side ? b.x1 - 2 : b.x0 - 1;
            const i32 tall = 7 - (luck(&b, 15, side, end) < b.decay ? 1 + luck(&b, 16, side, end) % 4 : 0);
            rubble_box(&b, px, -2, z, px + 3, y + tall, z + 3);
            if (tall == 7) {
                box(c, px, y + 6, z, px + 3, y + 7, z + 3, BLOCK_STONE_PALE);
                if (b.b->lit && side == end) put(c, px + 1, y + 7, z + 1, BLOCK_LANTERN);
            }
        }
    }

    /* over one pier the parapet steps out, so that a cart can pass whoever walks */
    if (spans > 1) {
        const u32 at = (u32)dice(c, 0, (i32)spans - 2);
        const int side = dice(c, 0, 1);
        const i32 z0 = span[at].z1, z1 = span[at + 1].z0, y = bridge_deck(b.b, (z0 + z1) / 2);
        const i32 in = side ? b.x1 - 2 : b.x0, far = side ? b.x1 + 2 : b.x0 - 3;
        const i32 lo = PG_MIN(in, far), hi = PG_MAX(in + 2, far + 1);
        for (i32 z = z0; z < z1; ++z) {
            rubble_box(&b, lo, -BED, z, hi, y - 1, z + 1);
            box(c, lo, y - 1, z, hi, y, z + 1, BLOCK_COBBLE);
            box(c, lo, y, z, hi, y + 6, z + 1, BLOCK_AIR);
            const bool end = z == z0 || z == z1 - 1;
            const i32 stands = parapet_left(&b, z, side, WALL);
            if (end) rubble_box(&b, lo, y, z, hi, y + stands, z + 1);
            else rubble_box(&b, far, y, z, far + 1, y + stands, z + 1);
        }
        if (chance(c, 70)) shrine(&b, side ? far - 2 : far + 2, y, (z0 + z1) / 2);
    }
    if (b.decay > 125) broken_crown(&b, span[spans / 2]);
}

/* ------------------------------------------------------------------ timber */

/* Planks laid across from x0 to x1 at one z, no two cut alike. */
static void plank_row(const Bridge *b, i32 x0, i32 x1, i32 z)
{
    const i32 y = bridge_deck(b->b, z) - 1, left = luck(b, 40, z, 0) % 5 == 0, right = luck(b, 41, z, 0) % 4 == 0;
    const u8 wood = luck(b, 42, z, 0) < 28 ? BLOCK_PLANK : luck(b, 42, z, 1) < 40 ? BLOCK_TIMBER : BLOCK_PLANK_DARK;
    box(b->c, x0 - left, y, z, x1 + right, y + 1, z + 1, wood);
    if (luck(b, 43, z, 0) >= b->decay * 2 / 5) return;
    /* one end has rotted off */
    const i32 gone = 1 + luck(b, 44, z, 0) % 4;
    if (luck(b, 45, z, 0) & 1) box(b->c, x0 - 1, y, z, PG_MIN(x0 + gone, b->mid - WAY), y + 1, z + 1, BLOCK_AIR);
    else box(b->c, PG_MAX(x1 - gone, b->mid + WAY + 1), y, z, x1 + 1, y + 1, z + 1, BLOCK_AIR);
}

/* A straight piece of timber between two points of one cross-section. */
static void brace_across(const Cut *c, i32 xa, i32 ya, i32 xb, i32 yb, i32 z, u8 wood)
{
    const i32 n = PG_MAX(PG_MAX(xb - xa, xa - xb), PG_MAX(yb - ya, ya - yb));
    for (i32 i = 0; i <= n; ++i) put(c, xa + (xb - xa) * i / PG_MAX(n, 1), ya + (yb - ya) * i / PG_MAX(n, 1), z, wood);
}

/* Piles rammed into the bed, a beam on their heads, braces between them. */
static void trestle(const Bridge *b, i32 z)
{
    const Cut *c = b->c;
    const i32 head = bridge_deck(b->b, z) - 3, left = b->x0 + 1, right = b->x1 - 3;
    for (i32 y = -BED; y < head; ++y) {
        const i32 lean = y < head - 5 ? (y < head - 11 ? 2 : 1) : 0;   /* the outer ones stand astride */
        box(c, left - lean, y, z, left - lean + 2, y + 1, z + 2, BLOCK_TIMBER_DARK);
        box(c, right + lean, y, z, right + lean + 2, y + 1, z + 2, BLOCK_TIMBER_DARK);
        put(c, b->mid, y, z, BLOCK_TIMBER_DARK);
    }
    box(c, b->x0 - 1, head, z, b->x1 + 1, head + 1, z + 2, BLOCK_TIMBER_DARK);
    if (head < 3) return;
    const bool turned = luck(b, 50, z, 0) & 1;
    brace_across(c, turned ? left : right + 1, 0, turned ? right + 1 : left, head - 1, z - 1, BLOCK_TIMBER);
    if (luck(b, 51, z, 0) > b->decay * 2 / 3) brace_across(c, turned ? right + 1 : left, 0, turned ? left : right + 1, head - 1, z + 2, BLOCK_TIMBER);
    if (luck(b, 52, z, 0) < 110)   /* a pile the old bridge left behind */
        box(c, b->x0 - 3 + (luck(b, 53, z, 0) % 2), -BED, z + 4, b->x0 - 2 + (luck(b, 53, z, 0) % 2), 1 + luck(b, 54, z, 0) % 3, z + 5, BLOCK_TIMBER_DARK);
}

/* Posts and a rail along one edge; what has gone, and what only hangs. */
static void railing(const Bridge *b, i32 x, int outward, i32 z0, i32 z1)
{
    enum { BAY = 7, HIGH = 4 };
    for (i32 from = z0; from < z1; from += BAY) {
        const i32 to = PG_MIN(from + BAY, z1 - 1), y = bridge_deck(b->b, from), state = luck(b, 60, from, outward);
        const bool leans = luck(b, 61, from, outward) < 40 + b->decay / 3;
        if (state >= b->decay / 6) {
            box(b->c, x, y - 3, from, x + 1, y + (leans ? 2 : HIGH), from + 1, BLOCK_TIMBER_DARK);
            if (leans) box(b->c, x + outward, y + 1, from, x + outward + 1, y + HIGH + 1, from + 1, BLOCK_TIMBER_DARK);
        }
        if (to <= from) break;
        const i32 end_y = bridge_deck(b->b, to), broken = luck(b, 62, from, outward);
        if (broken < b->decay / 4) continue;
        const i32 hang = broken < b->decay / 2 + 10 ? 2 : 0;   /* came loose at the far end */
        for (i32 z = from + 1; z < to; ++z) {
            const i32 along = z - from, all = to - from;
            put(b->c, x, y + HIGH - 1 + (end_y - y - hang) * along / all, z, BLOCK_TIMBER);
            if (broken > 150) put(b->c, x, y + 1 + (end_y - y) * along / all, z, BLOCK_TIMBER);
        }
    }
}

void build_bridge_timber(const Cut *c)
{
    const Bridge b = bridge_of(c);
    const i32 a = SHORE - 5, e = b.d - SHORE + 5;
    causeway(&b, 0, a, b.x0, b.x1, false);
    causeway(&b, e, b.d, b.x0, b.x1, false);
    for (int end = 0; end < 2; ++end) {   /* logs hold the bank where the timber begins */
        const i32 z = end ? e : a - 1;
        for (i32 y = -BED; y < bridge_deck(b.b, z) - 1; ++y) box(c, b.x0 - 1, y, z, b.x1 + 1, y + 1, z + 1, y & 1 ? BLOCK_TIMBER_DARK : BLOCK_TIMBER);
    }
    for (i32 z = a; z < e; ++z) {   /* three beams along, planks across */
        const i32 y = bridge_deck(b.b, z) - 2;
        put(c, b.x0 + 1, y, z, BLOCK_TIMBER);
        put(c, b.mid, y, z, BLOCK_TIMBER);
        put(c, b.x1 - 2, y, z, BLOCK_TIMBER);
        plank_row(&b, b.x0, b.x1, z);
    }
    for (i32 z = a + dice(c, 5, 8); z < e - 5;) {
        trestle(&b, z);
        z += dice(c, 11, 15);
    }
    railing(&b, b.x0, -1, 1, b.d - 1);
    railing(&b, b.x1 - 1, 1, 1, b.d - 1);
    const int side = dice(c, 0, 1);
    lamp_post(&b, side ? b.x1 : b.x0 - 1, bridge_deck(b.b, 2) - 2, 2, side ? -1 : 1);
    lamp_post(&b, side ? b.x0 - 1 : b.x1, bridge_deck(b.b, b.d - 3) - 2, b.d - 3, side ? 1 : -1);
}

/* ----------------------------------------------------------- with a roof on */

/* One bay of a wall, seen along the bridge: boards below, a cross of timbers
 * above them, or boards all the way up on the weather side. */
static void covered_bay(const Bridge *b, i32 x, i32 y, i32 z0, i32 z1, i32 high, int side)
{
    const Cut *c = b->c;
    const i32 kind = luck(b, 70, z0, side), boards = kind < 70 ? high - 1 : 5;
    for (i32 z = z0 + 1; z < z1; ++z) {
        const i32 torn = luck(b, 71, z, side) < b->decay / 4 ? 1 + luck(b, 72, z, side) % 4 : 0;
        const bool gone = luck(b, 73, z, side) < b->decay / 9;
        if (!gone) box(c, x, y, z, x + 1, y + boards - torn, z + 1, luck(b, 74, z, side) < 50 ? BLOCK_PLANK : BLOCK_PLANK_DARK);
    }
    box(c, x, y + 5, z0, x + 1, y + 6, z1, BLOCK_TIMBER_DARK);   /* a rail to lean on */
    if (boards > 5) return;
    for (i32 k = 0; k < high - 7; ++k) {
        const i32 along = (z1 - z0) * k / PG_MAX(high - 7, 1);
        put(c, x, y + 6 + k, z0 + along, BLOCK_TIMBER_DARK);
        if (kind > 120) put(c, x, y + 6 + k, z1 - along, BLOCK_TIMBER_DARK);
    }
}

/* Old rafters give between the ties: the ridge hangs through. */
static void let_roof_sag(const Bridge *b, i32 z0, i32 z1, i32 from)
{
    const i32 length = z1 - z0, most = 1 + b->decay / 90;
    for (i32 z = z0; z < z1; ++z) {
        const i32 t = PG_MIN(z - z0, z1 - 1 - z) * 5 / length + drift(b, 77, z, 0, 3) / 110 - 1, sag = PG_CLAMP(t, 0, most);
        for (i32 y = from; sag && y < b->b->height; ++y)   /* what stands at the very top is air */
            for (i32 x = 0; x < b->w; ++x) put(b->c, x, y - sag, z, look(b->c, x, y, z));
    }
}

void build_bridge_covered(const Cut *c)
{
    const Bridge b = bridge_of(c);
    enum { PIER = 7, MOST = 3, HIGH = 12, BAY = 9 };
    Span span[MOST];
    const u32 spans = set_out(&b, 46, PIER, MOST, span);
    const i32 a = SHORE - 7, e = b.d - SHORE + 7, y = b.b->deck, left = b.x0, right = b.x1 - 1;
    causeway(&b, 0, a, b.x0, b.x1, true);
    causeway(&b, e, b.d, b.x0, b.x1, true);
    rubble_box(&b, b.x0 - 1, -BED, a, b.x1 + 1, y - 3, span[0].z0);   /* the abutments */
    rubble_box(&b, b.x0 - 1, -BED, span[spans - 1].z1, b.x1 + 1, y - 3, e);
    for (u32 i = 0; i + 1 < spans; ++i) {
        rubble_box(&b, b.x0, -BED, span[i].z1, b.x1, y - 3, span[i + 1].z0);
        cutwater(&b, span[i].z1, span[i + 1].z0, b.x0, b.x1, y - 2);
    }
    box(c, left, y - 3, a, left + 2, y - 1, e, BLOCK_TIMBER_DARK);
    box(c, right - 1, y - 3, a, right + 1, y - 1, e, BLOCK_TIMBER_DARK);
    box(c, b.mid, y - 3, a, b.mid + 1, y - 1, e, BLOCK_TIMBER_DARK);
    for (i32 z = a; z < e; z += 5) box(c, left, y - 2, z, right + 1, y - 1, z + 1, BLOCK_TIMBER);
    for (i32 z = a; z < e; ++z) plank_row(&b, left + 1, right, z);

    /* the roof first: it clears the air below its rafters */
    const Style s = { BLOCK_STONE, BLOCK_TIMBER_DARK, BLOCK_PLANK_DARK, luck(&b, 75, 0, 0) < 150 ? BLOCK_SLATE_WORN : BLOCK_THATCH_OLD, BLOCK_PLANK, 1, 1, PART_WINDOW };
    const Cut top = cut_part(c, left, 0, a, e - a, right + 1 - left, 1);
    gable_roof(&top, y + HIGH, 3, &s, BLOCK_PLANK_DARK);
    box(c, left, y + HIGH - 1, a, left + 1, y + HIGH, e, BLOCK_TIMBER_DARK);
    box(c, right, y + HIGH - 1, a, right + 1, y + HIGH, e, BLOCK_TIMBER_DARK);

    let_roof_sag(&b, a, e, y + HIGH);

    const i32 bays = PG_MAX(1, (e - a) / BAY);
    for (i32 i = 0; i <= bays; ++i) {
        const i32 z = a + (e - a - 1) * i / bays, next = a + (e - a - 1) * PG_MIN(i + 1, bays) / bays;
        box(c, left, y - 1, z, left + 1, y + HIGH, z + 1, BLOCK_TIMBER_DARK);
        box(c, right, y - 1, z, right + 1, y + HIGH, z + 1, BLOCK_TIMBER_DARK);
        box(c, left, y + HIGH - 1, z, right + 1, y + HIGH, z + 1, BLOCK_TIMBER_DARK);   /* a tie from wall to wall */
        for (i32 k = 1; k < 4; ++k) {   /* and its knees */
            put(c, left + k, y + HIGH - 5 + k, z, BLOCK_TIMBER_DARK);
            put(c, right - k, y + HIGH - 5 + k, z, BLOCK_TIMBER_DARK);
        }
        if (next > z) {
            covered_bay(&b, left, y, z, next, HIGH, 0);
            covered_bay(&b, right, y, z, next, HIGH, 1);
        }
        const i32 hung = luck(&b, 76, i, 0);
        if (b.b->lit && i % 3 == 1) put(c, b.mid, y + HIGH - 2, z, BLOCK_LANTERN);
        else if (hung < 40 + b.decay / 2) put(c, left + 1 + hung % 3, y + HIGH - 2, z + (i < bays ? 1 : -1), BLOCK_COBWEB);
    }
    if (!b.b->lit) return;
    lamp_post(&b, b.x0 - 1, y - 2, 2, 1);
}

/* -------------------------------------------------------- the small bridges */

void build_bridge_slabs(const Cut *c)
{
    const Bridge b = bridge_of(c);
    const i32 a = SHORE - 7, e = b.d - SHORE + 7;
    causeway(&b, 0, a, b.x0, b.x1, true);
    causeway(&b, e, b.d, b.x0, b.x1, true);
    for (i32 z = a; z < e;) {
        const i32 length = PG_MIN(dice(c, 8, 11), e - z), end = z + length > e - 4 ? e : z + length;
        const i32 left = dice(c, 0, 2), right = dice(c, 0, 2), tone = dice(c, 0, 99);
        const u8 block = tone < 60 ? BLOCK_STONE_DARK : tone < 80 ? BLOCK_STONE_MOSSY : BLOCK_COBBLE;
        for (i32 at = z; at < end; ++at) {   /* one great stone, split off as it came */
            const i32 y = bridge_deck(b.b, at) - 1, chip = at == z || at == end - 1;
            box(c, b.x0 + left + chip, y, at, b.x1 - right - chip, y + 1, at + 1, block);
            for (i32 x = b.x0 + left + chip; x < b.x1 - right - chip; ++x)
                if (drift(&b, 90, x, at, 2) + (on_way(&b, x) ? 0 : 50) > 190) put(c, x, y, at, BLOCK_STONE_MOSSY);
        }
        if (end < e) {   /* on a heap of others */
            const i32 y = PG_MIN(bridge_deck(b.b, end), bridge_deck(b.b, end - 1)) - 1;
            rubble_box(&b, b.x0 + 1, -BED, end - 2, b.x1 - 1, y, end + 2);
            rubble_box(&b, b.x0, -BED, end - 1, b.x1, PG_MAX(y - 2, -2), end + 1);
        }
        z = end;
    }
    if (chance(c, 65)) {   /* a stone with a hole for the spirits, or a cross to keep them off */
        const i32 x = b.x0 - 2, y = bridge_deck(b.b, 1);
        rubble_box(&b, x, -2, 1, x + 1, y + 7, 4);
        put(c, x, y + 7, 2, BLOCK_STONE_DARK);
        put(c, x, y + 4, 2, BLOCK_AIR);
    }
}

void build_bridge_logs(const Cut *c)
{
    const Bridge b = bridge_of(c);
    const i32 a = SHORE - 9, e = b.d - SHORE + 9;
    causeway(&b, 0, a, b.x0, b.x1, false);
    causeway(&b, e, b.d, b.x0, b.x1, false);
    for (i32 k = 0, x = b.x0; x < b.x1; ++k) {   /* trunks side by side, their ends as the axe left them */
        const i32 thick = PG_MIN(k % 2 ? 2 : 1 + luck(&b, 80, k, 0) % 2, b.x1 - x);
        const i32 from = a - luck(&b, 81, k, 0) % 4, to = e + luck(&b, 82, k, 0) % 4;
        const u8 wood = k & 1 ? BLOCK_TIMBER : BLOCK_TIMBER_DARK;
        for (i32 z = from; z < to; ++z) {
            const i32 y = bridge_deck(b.b, z) - 1;
            box(c, x, y - (thick > 1), z, x + thick, y + 1, z + 1, wood);
            if (drift(&b, 83, x, z, 3) > 185) put(c, x, y, z, BLOCK_STONE_MOSSY);
        }
        x += thick;
    }
    for (i32 z = a + 3; z < e - 2; z += 9 + luck(&b, 84, z, 0) % 4) {   /* bound to a crossbeam from below */
        const i32 y = bridge_deck(b.b, z) - 3;
        box(c, b.x0 - 1, y, z, b.x1 + 1, y + 1, z + 1, BLOCK_TIMBER_DARK);
        box(c, b.x0 + 1, -BED, z, b.x0 + 2, y, z + 1, BLOCK_TIMBER_DARK);
        box(c, b.x1 - 2, -BED, z, b.x1 - 1, y, z + 1, BLOCK_TIMBER_DARK);
    }
    if (luck(&b, 85, 0, 0) < 200) {   /* a rail on one side is enough */
        const int side = dice(c, 0, 1);
        railing(&b, side ? b.x1 - 1 : b.x0, side ? 1 : -1, 2, b.d - 2);
    }
}
