/* houses.c - where people live and work: cottages, townhouses, the tavern,
 * the smithy, the library, the chapel. Frames, sides and parts: building_cut.h. */
#include "building_cut.h"

#define EAVES  4     /* blocks around the walls for roofs, sills and steps */
#define STOREY 13    /* floor to floor: 12 blocks clear, 3 m */
#define KNEE   4     /* the walls go on this far above the loft's floor */

/* The walls inside the eaves. */
typedef struct Plan { i32 w, d, storeys; } Plan;

static i32 pick(Rng *r, i32 lo, i32 hi) { return rng_range(r, lo, hi); }

/* From its own dice, so that the size is known before anything is built. */
static Plan plan_of(BuildingKind kind, u32 seed)
{
    Rng r;
    rng_seed(&r, seed, 11);
    i32 a = pick(&r, 0, 3), b = pick(&r, 0, 2), s = pick(&r, 0, 99);
    switch (kind) {
    case BUILD_FARMHOUSE: return (Plan){ 46 + 2 * a, 28 + 2 * b, 1 };
    case BUILD_TOWNHOUSE: return (Plan){ 28 + 2 * a, 34 + 2 * b, s < 45 ? 2 : 3 };
    case BUILD_TAVERN:    return (Plan){ 54 + 2 * a, 38 + 2 * b, 2 };
    case BUILD_SMITHY:    return (Plan){ 46 + 2 * a, 28, 1 };
    case BUILD_LIBRARY:   return (Plan){ 58, 72 + 16 * (s < 50), 2 };
    case BUILD_CHAPEL:    return (Plan){ 38, 74, 1 };
    case BUILD_BARN:      return (Plan){ 34, 42 + 2 * a, 1 };
    case BUILD_WELL:      return (Plan){ 13, 13, 1 };
    case BUILD_FIELD:     return (Plan){ 34 + 2 * a, 30 + 2 * b, 1 };
    default:              return (Plan){ 32 + 2 * a, 26 + 2 * b, 1 };
    }
}

#define HALL_WALL    32     /* the library's walls */
#define NAVE_WALL    28     /* the chapel's */
#define BELFRY       18
#define BELFRY_WALL  54

i32 roof_height(i32 depth, i32 eaves, i32 rise, i32 run) { (void)eaves; return (depth / 2 + 2) * rise / run + 3; }

Size house_size(BuildingKind kind, u32 seed)
{
    Plan p = plan_of(kind, seed);
    Size s = { p.w + 2 * EAVES, 0, p.d + 2 * EAVES };
    switch (kind) {
    case BUILD_LIBRARY: s.h = HALL_WALL + roof_height(p.w, EAVES, 3, 2) + 26; break;
    case BUILD_CHAPEL:  s.h = BELFRY_WALL + 40; break;
    case BUILD_WELL:    s.w = s.d = 15; s.h = 20; break;
    case BUILD_FIELD:   s.w = p.w; s.d = p.d; s.h = 10; break;
    case BUILD_TOWNHOUSE: s.d += p.storeys; s.h = p.storeys * STOREY + KNEE + roof_height(p.w, EAVES, 3, 2) + 6; break;
    case BUILD_BARN:    s.h = 20 + roof_height(p.w, EAVES, 3, 2) + 4; break;
    default:            s.h = p.storeys * STOREY + KNEE + roof_height(p.d, EAVES, 3, 2) + 6; break;
    }
    return s;
}

static Plan plan_here(const Cut *c, i32 storeys) { return (Plan){ c->w - 2 * EAVES, c->d - 2 * EAVES, storeys }; }

/* ------------------------------------------------------------------ styles */

static u8 plaster(const Cut *c)
{
    static const u8 KINDS[5] = { BLOCK_PLASTER, BLOCK_PLASTER, BLOCK_PLASTER_OCHRE, BLOCK_PLASTER_OCHRE, BLOCK_PLASTER_GREY };
    return KINDS[dice(c, 0, 4)];
}

Style style_village(const Cut *c)
{
    u8 infill = plaster(c);
    bool thatch = chance(c, 65);
    static const PartId WINDOWS[3] = { PART_WINDOW, PART_WINDOW_SHUTTERS, PART_WINDOW_SHUTTERS };
    PartId window = WINDOWS[dice(c, 0, 2)];
    return (Style){ BLOCK_COBBLE, BLOCK_TIMBER_DARK, infill, thatch ? BLOCK_THATCH : BLOCK_SLATE, BLOCK_PLANK, 5, 4, window };
}

Style style_town(const Cut *c)
{
    u8 infill = plaster(c);
    bool tile = chance(c, 55);
    static const PartId WINDOWS[3] = { PART_WINDOW, PART_WINDOW_BOX, PART_WINDOW_SHUTTERS };
    PartId window = WINDOWS[dice(c, 0, 2)];
    return (Style){ BLOCK_STONE, BLOCK_TIMBER_DARK, infill, tile ? BLOCK_TILE : BLOCK_SLATE, BLOCK_PLANK, 3, 2, window };
}

Style style_stone(const Cut *c)
{
    (void)c;
    return (Style){ BLOCK_STONE, BLOCK_STONE_PALE, BLOCK_STONE, BLOCK_SLATE, BLOCK_PLANK_DARK, 3, 2, PART_WINDOW_ARCHED };
}

/* ------------------------------------------------------------------- roofs */

static i32 pitch(i32 in, i32 rise, i32 run) { return in >= 0 ? in * rise / run : -((-in * rise + run - 1) / run); }

void gable_roof(const Cut *c, i32 y, i32 eaves, const Style *s, u8 gable)
{
    const i32 verge = PG_MIN(eaves, 3), sag = dice(c, 1, 3), lowest = c->w / 2 + dice(c, -c->w / 6, c->w / 6);
    for (i32 z = -eaves; z < c->d + eaves; ++z) {
        i32 in = PG_MIN(z, c->d - 1 - z), lo = y + pitch(in, s->rise, s->run), hi = y + pitch(in + 1, s->rise, s->run);
        bool ridge = in >= (c->d - 1) / 2;
        for (i32 x = -verge; x < c->w + verge; ++x) {
            bool edge = x == -verge || x == c->w + verge - 1;
            /* old rafters give: deepest at the ridge, away from the gables */
            i32 off = x < lowest ? lowest - x : x - lowest, half = PG_MAX(1, c->w / 2);
            i32 dip = in > 2 && off < half ? sag * PG_MIN(in * 2, c->d) * (half - off) / (c->d * half) + (sag > 1 && off < half / 3 && in > 6) : 0;
            box(c, x, lo - dip, z, x + 1, hi + 1 - dip, z + 1, edge || ridge ? s->frame : s->roof);
            if (in >= 0 && x > 0 && x < c->w - 1) box(c, x, y, z, x + 1, lo - dip, z + 1, BLOCK_AIR);
        }
        if (in < 0) continue;
        for (int end = 0; end < 2; ++end) {   /* the gables, framed like the walls */
            i32 x = end ? c->w - 1 : 0;
            bool post = in == (c->d - 1) / 2 || z % 7 == 0;
            for (i32 h = y; h < lo; ++h) put(c, x, h, z, post || (h - y) % 9 == 8 ? s->frame : gable);
        }
    }
    if (pitch(c->d / 2, s->rise, s->run) < 13) return;
    for (int end = 0; end < 2; ++end) {
        Cut f = cut_side(c, end ? 1 : 3);
        part(&f, PART_WINDOW, f.w / 2 - 2, y + 3, f.d - 1);
    }
}

void hip_roof(const Cut *c, i32 y, i32 eaves, i32 rise, i32 run, u8 block)
{
    if (rise >= 2 * run) {   /* a spire: drawn in rings, each a little out of true */
        const i32 tall = pitch(PG_MIN(c->w, c->d) / 2 + eaves, rise, run), sway = dice(c, -2, 2), swing = dice(c, -2, 2);
        for (i32 h = 0; h < tall; ++h) {
            i32 in = h * run / rise - eaves, ox = sway * h * h / (tall * tall), oz = swing * h * h / (tall * tall);
            i32 deep = PG_MAX(1, 2 * run / rise + 1);
            box(c, in + ox, y + h, in + oz, c->w - in + ox, y + h + 1, c->d - in + oz, block);
            if (c->w - 2 * (in + deep) > 0 && c->d - 2 * (in + deep) > 0)
                box(c, in + deep + ox, y + h, in + deep + oz, c->w - in - deep + ox, y + h + 1, c->d - in - deep + oz, BLOCK_AIR);
        }
        return;
    }
    for (i32 z = -eaves; z < c->d + eaves; ++z)
        for (i32 x = -eaves; x < c->w + eaves; ++x) {
            i32 in = PG_MIN(PG_MIN(z, c->d - 1 - z), PG_MIN(x, c->w - 1 - x));
            box(c, x, y + pitch(in, rise, run), z, x + 1, y + pitch(in + 1, rise, run) + 1, z + 1, block);
            if (in >= 0) box(c, x, y, z, x + 1, y + pitch(in, rise, run), z + 1, BLOCK_AIR);
        }
}

/* ------------------------------------------------------------------- walls */

/* One side of a storey in timber framing, seen from outside. */
static void timber_side(const Cut *f, i32 y, i32 h, const Style *s)
{
    const i32 z = f->d - 1, bays = PG_MAX(2, (f->w + 2) / 8);
    box(f, 0, y, z, f->w, y + h, z + 1, s->infill);
    box(f, 0, y, z, f->w, y + 1, z + 1, s->frame);
    box(f, 0, y + h - 1, z, f->w, y + h, z + 1, s->frame);
    for (i32 i = 0; i <= bays; ++i) {
        i32 x = i * (f->w - 1) / bays, lean = i > 0 && i < bays && h > KNEE ? dice(f, -1, 1) : 0;   /* hewn by eye */
        box(f, x, y, z, x + 1, y + h / 2, z + 1, s->frame);
        box(f, x + lean, y + h / 2, z, x + lean + 1, y + h, z + 1, s->frame);
    }
    for (int end = 0; end < 2; ++end) {   /* braces in the corners, no two alike */
        const i32 from = dice(f, 0, 3), steep = dice(f, 2, 4);
        if (chance(f, 15)) continue;
        for (i32 i = 1; i < h - 1 - from; ++i) {
            i32 x = 1 + (h - 2 - from - i) * 2 / steep;
            put(f, end ? f->w - 1 - x : x, y + i, z, s->frame);
        }
    }
}

static void windows_in(const Cut *f, i32 y, PartId window, i32 clear_from, i32 clear_to)
{
    const Part *p = part_def(window);
    const i32 bays = PG_MAX(2, (f->w + 2) / 8);
    for (i32 i = 1; i < bays - 1 || (bays <= 2 && i < 2); ++i) {
        i32 mid = (2 * i + 1) * (f->w - 1) / (2 * bays) + 1, x = mid - p->w / 2;
        if (x + p->w > clear_from && x < clear_to) continue;
        if (chance(f, 12)) continue;
        part(f, window, x, y, f->d - 1);
    }
}

/* Four walls, the floor under them and the air between: one storey. */
static void storey(const Cut *b, i32 y, i32 h, const Style *s, bool stone)
{
    box(b, 0, y - 1, 0, b->w, y, b->d, y ? s->floor : BLOCK_PLANK_DARK);
    box(b, 1, y, 1, b->w - 1, y + h, b->d - 1, BLOCK_AIR);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(b, side);
        if (stone) box(&f, 0, y, f.d - 1, f.w, y + h, f.d, s->stone);
        else timber_side(&f, y, h, s);
        if (y == 0) {   /* a stone foot all round */
            box(&f, 0, -1, f.d - 1, f.w, 2, f.d, s->stone);
            if (stone) for (i32 k = 0; k < h; ++k) box(&f, 0, k, f.d - 1, k & 2 ? 2 : 3, k + 1, f.d, BLOCK_STONE_PALE);
        }
    }
    if (h > KNEE) for (i32 x = 6; x < b->w - 4; x += 8) box(b, x, y + h - 2, 1, x + 1, y + h - 1, b->d - 1, s->frame);   /* joists */
}

/* Firewood under the eaves, or barrels and crates nobody has put away. */
static void clutter(const Cut *f)
{
    const i32 from = dice(f, 2, f->w / 3), to = from + dice(f, 7, PG_MAX(8, f->w / 2)), high = dice(f, 3, 6);
    if (chance(f, 25)) {
        part(f, chance(f, 50) ? PART_CRATES : PART_BARREL, from, -1, f->d);
        return;
    }
    for (i32 x = from; x < PG_MIN(to, f->w - 2); ++x) {
        i32 h = high - (x - from < 2) - (to - x < 3) - dice(f, 0, 1);
        for (i32 y = -1; y < h; ++y) box(f, x, y, f->d, x + 1, y + 1, f->d + 2, (x + y) % 3 ? BLOCK_TIMBER : BLOCK_TIMBER_DARK);
    }
}

static void front_door(const Cut *b, i32 x, bool sign)
{
    part(b, PART_DOOR, x, 0, b->d - 6);
    box(b, x, -1, b->d, x + 8, 0, b->d + 1, BLOCK_COBBLE);
    if (sign) part(b, PART_SIGN, x + 9, 8, b->d);
    spot(b, SPOT_DOORSTEP, x + 4, -1, b->d + 2, 2);
}

/* ------------------------------------------------------------------ inside */

void stairs(const Cut *c, i32 x, i32 y, i32 z, i32 rise, i32 wide, u8 block)
{
    const i32 hole = PG_MAX(1, rise - 11);
    box(c, x + hole, y, z, x + rise - 1, y + rise + 8, z + wide, BLOCK_AIR);
    for (i32 i = 0; i < rise - 1; ++i) box(c, x + i, y > 0 ? y + i - 1 : y, z, x + i + 1, y + i + 1, z + wide, block);
    /* a rail around the hole */
    for (i32 i = hole - 1; i < rise - 1; ++i) {
        box(c, x + i, y + rise + 2, z + wide, x + i + 1, y + rise + 3, z + wide + 1, BLOCK_TIMBER_DARK);
        if ((i - hole) % 3 == 0) box(c, x + i, y + rise, z + wide, x + i + 1, y + rise + 2, z + wide + 1, BLOCK_TIMBER_DARK);
    }
}

/* A hearth against the left wall and its chimney up through the roof. */
static void fireplace(const Cut *b, i32 z, i32 top)
{
    part_turned(b, PART_HEARTH, 1, 0, z, 1);
    const i32 kink = top - dice(b, 3, 6), lean = dice(b, -1, 1);   /* never quite straight at the top */
    box(b, 0, 9, z + 2, 4, kink, z + 8, BLOCK_STONE);
    box(b, 0, kink, z + 2 + lean, 4, top, z + 8 + lean, BLOCK_BRICK);
    box(b, 0, top, z + 1 + lean, 5, top + 1, z + 9 + lean, BLOCK_STONE_DARK);
    box(b, 1, top - 1, z + 4, 3, top + 1, z + 6, BLOCK_AIR);   /* only the mouth: nobody falls down a chimney */
    spot(b, SPOT_HEARTH, 8, 0, z + 5, 3);
}

/* Beds with their heads to the front wall. */
static void bedroom(const Cut *b, i32 y, i32 x0, i32 x1, i32 back, i32 most)
{
    i32 beds = 0;
    for (i32 x = x0; x + 6 <= x1 && beds < most; x += 10, ++beds) {
        part_turned(b, PART_BED, x, y, back, 2);
        spot(b, SPOT_BED, x + 7, y, back + 4, 3);
    }
}

static void dining(const Cut *b, i32 x, i32 z)
{
    part(b, PART_TABLE, x, 0, z);
    part_turned(b, PART_CHAIR, x + 2, 0, z + 5, 2);
    part(b, PART_CHAIR, x + 2, 0, z - 3);
    spot(b, SPOT_TABLE, x - 3, 0, z + 2, 1);
}

static i32 ridge_of(i32 depth, const Style *s) { return pitch(depth / 2 + 1, s->rise, s->run); }

/* Up at the back of the house, from the middle to the right. */
static i32 stair_x(const Cut *b) { return b->w - 7 - STOREY; }

/* ------------------------------------------------------------------ houses */

void build_cottage(const Cut *c)
{
    const Plan p = plan_here(c, 1);
    const Style s = style_village(c);
    const Cut b = cut_part(c, EAVES, 0, EAVES, p.w, p.d, 0);
    const i32 top = STOREY + KNEE, door = p.w / 2 - 6;
    storey(&b, 0, STOREY - 1, &s, chance(c, 30));
    storey(&b, STOREY, KNEE, &s, false);
    gable_roof(&b, top, EAVES, &s, s.infill);
    front_door(&b, door, false);
    for (int side = 0; side < 3; ++side) {
        Cut f = cut_side(&b, side);
        windows_in(&f, 3, s.window, side ? 0 : door - 1, side ? 0 : door + 9);
    }
    stairs(&b, stair_x(&b), 0, 1, STOREY, 5, BLOCK_PLANK_DARK);
    fireplace(&b, p.d / 2 - 6, top + ridge_of(p.d, &s) + 4);
    { Cut f = cut_side(&b, 1 + dice(c, 0, 1)); clutter(&f); }
    dining(&b, p.w - 9, p.d - 11);
    part_turned(&b, PART_CHEST, 1, 0, p.d - 7, 1);
    part_turned(&b, PART_BARREL, p.w - 5, 0, 8, 0);
    bedroom(&b, STOREY, 8, p.w - 4, p.d - 14, 2);
    part_turned(&b, PART_CHEST, 6, STOREY, 5, 0);
}

void build_farmhouse(const Cut *c)
{
    const Plan p = plan_here(c, 1);
    const Style s = style_village(c);
    const Cut b = cut_part(c, EAVES, 0, EAVES, p.w, p.d, 0);
    const i32 top = STOREY + KNEE, door = p.w / 2 - 8;
    storey(&b, 0, STOREY - 1, &s, false);
    storey(&b, STOREY, KNEE, &s, false);
    gable_roof(&b, top, EAVES, &s, s.infill);
    front_door(&b, door, false);
    for (int side = 0; side < 3; ++side) {
        Cut f = cut_side(&b, side);
        windows_in(&f, 3, s.window, side ? 0 : door - 1, side ? 0 : door + 9);
    }
    stairs(&b, stair_x(&b), 0, 1, STOREY, 5, BLOCK_PLANK_DARK);
    fireplace(&b, p.d / 2 - 6, top + ridge_of(p.d, &s) + 4);
    for (int side = 1; side < 3; ++side) { Cut f = cut_side(&b, side); clutter(&f); }
    part_turned(&b, PART_BENCH_TABLE, p.w - 24, 0, p.d - 12, 0);
    spot(&b, SPOT_TABLE, p.w - 9, 0, p.d - 8, 3);
    part_turned(&b, PART_WASHTUB, 12, 0, 1, 0);
    part_turned(&b, PART_SHELF, 5, 0, 1, 0);
    part_turned(&b, PART_BARREL, p.w - 5, 0, p.d - 6, 0);
    part_turned(&b, PART_CRATES, 1, 0, p.d - 9, 1);
    bedroom(&b, STOREY, 8, p.w - 4, p.d - 14, 4);
}

/* Narrow and tall, its gable to the street, every floor a little further out. */
void build_townhouse(const Cut *c)
{
    const i32 storeys = c->d & 1 ? 3 : 2;   /* every storey made the depth one longer (house_size), and walls are even */
    const Style s = style_town(c);
    const i32 w = c->w - 2 * EAVES, d = c->d - 2 * EAVES - storeys;
    const bool stone = chance(c, 60);
    Cut b = cut_part(c, EAVES, 0, EAVES, w, d, 0);
    const i32 door = w / 2 - 7;
    for (i32 k = 0; k < storeys; ++k) {
        b = cut_part(c, EAVES, 0, EAVES, w, d + k, 0);
        storey(&b, k * STOREY, STOREY - 1, &s, stone && k == 0);
        if (k) for (i32 x = 0; x < w; x += 4) box(&b, x, k * STOREY - 2, b.d - 2, x + 1, k * STOREY - 1, b.d, s.frame);
    }
    const i32 top = storeys * STOREY + KNEE;
    b = cut_part(c, EAVES, 0, EAVES, w, d + storeys - 1, 0);
    storey(&b, storeys * STOREY, KNEE, &s, false);
    const Cut across = cut_side(&b, 1);
    gable_roof(&across, top, EAVES - 1, &s, s.infill);

    for (i32 k = 0; k < storeys; ++k) {
        b = cut_part(c, EAVES, 0, EAVES, w, d + k, 0);
        for (int side = 0; side < 3; side += 2) {
            Cut f = cut_side(&b, side);
            bool street = side == 0 && k == 0;
            windows_in(&f, k * STOREY + 3, k ? s.window : PART_WINDOW, street ? door - 1 : 0, street ? door + 9 : 0);
        }
    }
    b = cut_part(c, EAVES, 0, EAVES, w, d, 0);
    front_door(&b, door, chance(c, 40));
    for (i32 k = 0; k < storeys; ++k) stairs(&b, stair_x(&b), k * STOREY, 1, STOREY, 5, BLOCK_PLANK_DARK);
    fireplace(&b, d / 2 - 3, top + ridge_of(w, &s) + 2);
    dining(&b, w - 9, d - 12);
    part_turned(&b, PART_SHELF, w - 3, 0, d / 2 - 5, 3);
    part_turned(&b, PART_CHEST, 1, 0, d - 7, 1);
    for (i32 k = 1; k < storeys; ++k) {
        bedroom(&b, k * STOREY, 6, w - 2, d - 11, 2);
        part_turned(&b, PART_WARDROBE, w - 4, k * STOREY, d / 2 - 5, 3);
        if (d > 36) part_turned(&b, PART_DESK, 5, k * STOREY, d / 2 - 8, 1);   /* else it bars the way to the stairs */
    }
    part_turned(&b, PART_CRATES, 6, storeys * STOREY, d - 10, 0);
}

void build_tavern(const Cut *c)
{
    const Plan p = plan_here(c, 2);
    const Style s = style_town(c);
    const Cut b = cut_part(c, EAVES, 0, EAVES, p.w, p.d, 0);
    const i32 top = 2 * STOREY + KNEE, door = p.w / 2 - 4;
    storey(&b, 0, STOREY - 1, &s, true);
    storey(&b, STOREY, STOREY - 1, &s, false);
    storey(&b, 2 * STOREY, KNEE, &s, false);
    gable_roof(&b, top, EAVES, &s, s.infill);
    front_door(&b, door, true);
    for (int side = 0; side < 3; ++side) {
        Cut f = cut_side(&b, side);
        windows_in(&f, 3, PART_WINDOW, side ? 0 : door - 1, side ? 0 : door + 9);
        windows_in(&f, STOREY + 3, s.window, 0, 0);
    }
    for (int k = 0; k < 2; ++k) stairs(&b, stair_x(&b), k * STOREY, 1, STOREY, 5, BLOCK_PLANK_DARK);
    fireplace(&b, p.d / 2 - 5, top + ridge_of(p.d, &s) + 4);

    /* the taproom: the bar at the back, long tables by the windows */
    part(&b, PART_COUNTER, 9, 0, 7);
    part(&b, PART_BARREL, 9, 0, 1);
    part(&b, PART_BARREL, 14, 0, 1);
    part(&b, PART_SHELF, 20, 0, 1);
    spot(&b, SPOT_COUNTER, 17, 0, 5, 0);
    for (i32 x = 8; x + 12 < p.w - 4; x += 15) {
        if (x < door + 9 && x + 12 > door - 1) continue;
        part(&b, PART_BENCH_TABLE, x, 0, p.d - 11);
        spot(&b, SPOT_TABLE, x + 14, 0, p.d - 7, 3);
    }
    part(&b, PART_BENCH_TABLE, p.w - 15, 0, 12);
    spot(&b, SPOT_TABLE, p.w - 17, 0, 16, 1);
    part(&b, PART_CHANDELIER, p.w / 2 - 4, STOREY - 6, p.d / 2 - 4);

    /* guest rooms upstairs, off a passage */
    const i32 wall = p.d - 16;
    box(&b, 1, STOREY, wall, p.w - 1, 2 * STOREY - 1, wall + 1, BLOCK_PLANK);
    for (i32 k = 0; k < 3; ++k) {
        i32 x0 = 1 + k * (p.w - 2) / 3, x1 = 1 + (k + 1) * (p.w - 2) / 3;
        if (k) box(&b, x0, STOREY, wall, x0 + 1, 2 * STOREY - 1, p.d - 1, BLOCK_PLANK);
        box(&b, x1 - 8, STOREY, wall, x1 - 2, STOREY + 10, wall + 1, BLOCK_AIR);
        bedroom(&b, STOREY, x0 + 3, x0 + 10, p.d - 10, 1);
        part_turned(&b, PART_CHEST, x1 - 5, STOREY, p.d - 4, 2);
    }
}

void build_smithy(const Cut *c)
{
    const Plan p = plan_here(c, 1);
    Style s = style_village(c);
    s.roof = BLOCK_SLATE;
    const Cut b = cut_part(c, EAVES, 0, EAVES, p.w, p.d, 0);
    const i32 top = STOREY + KNEE, shop = 20, door = shop + 8;
    storey(&b, 0, STOREY - 1, &s, true);
    storey(&b, STOREY, KNEE, &s, false);
    gable_roof(&b, top, EAVES, &s, s.infill);

    /* the workshop is open to the street */
    box(&b, 1, -1, 1, shop, 0, p.d, BLOCK_COBBLE);
    box(&b, 2, 0, p.d - 1, shop - 1, STOREY - 3, p.d, BLOCK_AIR);
    box(&b, shop, 0, 1, shop + 1, STOREY - 1, p.d - 1, BLOCK_STONE);
    box(&b, shop, 0, p.d - 14, shop + 1, 10, p.d - 8, BLOCK_AIR);
    part(&b, PART_FORGE, 5, 0, 1);
    box(&b, 6, 10, 2, 12, top + ridge_of(p.d, &s) + 3, 6, BLOCK_STONE);
    box(&b, 8, top + ridge_of(p.d, &s) + 1, 3, 10, top + ridge_of(p.d, &s) + 3, 5, BLOCK_AIR);
    part(&b, PART_ANVIL, 7, 0, 13);
    part_turned(&b, PART_WASHTUB, 1, 0, 14, 1);
    part_turned(&b, PART_WEAPON_RACK, shop - 2, 0, 3, 3);
    front_door(&b, door, true);
    spot(&b, SPOT_ANVIL, 10, 0, 11, 0);   /* after the doorstep, which comes first */
    Cut f = cut_side(&b, 1);
    windows_in(&f, 3, s.window, 0, 0);
    stairs(&b, stair_x(&b), 0, 1, STOREY, 5, BLOCK_PLANK_DARK);
    dining(&b, p.w - 9, p.d - 11);
    bedroom(&b, STOREY, 14, p.w - 4, p.d - 14, 2);
}

void build_barn(const Cut *c)
{
    const Cut b = cut_part(c, EAVES, 0, EAVES, c->w - 2 * EAVES, c->d - 2 * EAVES, 0);
    Style s = style_village(c);
    s.infill = BLOCK_PLANK_DARK;
    s.roof = BLOCK_THATCH;
    s.rise = 3; s.run = 2;
    storey(&b, 0, 20, &s, false);
    box(&b, 1, -1, 1, b.w - 1, 0, b.d - 1, BLOCK_STRAW);
    const Cut across = cut_side(&b, 1);
    gable_roof(&across, 20, EAVES - 1, &s, s.infill);
    part(&b, PART_DOOR_DOUBLE, b.w / 2 - 8, 0, b.d - 6);
    spot(&b, SPOT_DOORSTEP, b.w / 2, -1, b.d + 2, 2);
    for (i32 z = 3; z + 12 < b.d - 8; z += 11) {
        part_turned(&b, PART_HAY, 1, 0, z, 1);
        if (chance(c, 60)) part_turned(&b, PART_HAY, 2, 4, z + 1, 1);
        part_turned(&b, chance(c, 50) ? PART_CRATES : PART_HAY, b.w - 7, 0, z, 3);
        box(&b, 1, 0, z + 9, 10, 5, z + 10, BLOCK_PLANK);
    }
    spot(&b, SPOT_TABLE, b.w / 2, 0, b.d / 2, 0);
}

void build_well(const Cut *c)
{
    const i32 m = c->w / 2, r = 5;
    for (i32 z = -r - 1; z <= r + 1; ++z)
        for (i32 x = -r - 1; x <= r + 1; ++x) {
            i32 d2 = x * x + z * z;
            if (d2 > (r + 1) * (r + 2)) continue;
            put(c, m + x, -1, m + z, BLOCK_COBBLE);
            if (d2 > r * (r + 1)) continue;
            if (d2 > (r - 1) * r) box(c, m + x, 0, m + z, m + x + 1, 4, m + z + 1, dice(c, 0, 2) ? BLOCK_STONE : BLOCK_STONE_MOSSY);
            else put(c, m + x, 0, m + z, BLOCK_WATER);
        }
    box(c, m - 5, 4, m, m - 4, 13, m + 1, BLOCK_TIMBER_DARK);
    box(c, m + 5, 4, m, m + 6, 13, m + 1, BLOCK_TIMBER_DARK);
    box(c, m - 4, 9, m, m + 5, 10, m + 1, BLOCK_TIMBER);      /* the windlass, rope and bucket */
    box(c, m, 5, m, m + 1, 9, m + 1, BLOCK_LINEN);
    box(c, m - 1, 3, m - 1, m + 2, 5, m + 2, BLOCK_PLANK);
    const Style s = { BLOCK_STONE, BLOCK_TIMBER_DARK, BLOCK_PLANK, BLOCK_SLATE, BLOCK_PLANK, 1, 1, PART_WINDOW };
    const Cut roof = cut_part(c, m - 5, 0, m - 4, 11, 9, 0);
    gable_roof(&roof, 13, 2, &s, BLOCK_PLANK);
    spot(c, SPOT_DOORSTEP, m, -1, c->d - 1, 2);
    spot(c, SPOT_WELL, m, 0, c->d - 2, 2);
}

/* Rows of cabbage or corn behind a crooked fence, a way in at the front. */
void build_field(const Cut *c)
{
    const i32 w = c->w, d = c->d, gate = w / 2 - 4;
    const bool corn = chance(c, 50);
    box(c, 1, -1, 1, w - 1, 0, d - 1, BLOCK_SOIL);
    for (i32 z = 3; z < d - 3; ++z)
        for (i32 x = 3; x < w - 3; ++x) {
            const i32 grown = dice(c, 0, 99);
            if (z % 4 < 2 || grown < 14) continue;
            if (corn) box(c, x, 0, z, x + 1, 3 + grown % 3, z + 1, grown < 60 ? BLOCK_CROP_RIPE : BLOCK_CROP);
            else if (x % 4 < 2) put(c, x, 0, z, BLOCK_CROP);
        }
    for (int side = 0; side < 4; ++side) {
        const Cut f = cut_side(c, side);
        for (i32 x = 0; x < f.w; ++x) {
            if (side == 0 && x > gate && x < gate + 8) continue;
            const bool post = x % 6 == 0 || x == f.w - 1;
            if (post) box(&f, x, -1, f.d - 1, x + 1, dice(c, 3, 5), f.d, BLOCK_TIMBER_DARK);
            else if (chance(c, 88)) put(&f, x, 2, f.d - 1, BLOCK_TIMBER);
        }
    }
    const i32 sx = w / 2 + dice(c, -5, 5), sz = d / 3;   /* a scarecrow, arms out */
    box(c, sx, 0, sz, sx + 1, 7, sz + 1, BLOCK_TIMBER_DARK);
    box(c, sx - 2, 5, sz, sx + 3, 6, sz + 1, BLOCK_CLOTH_RED);
    put(c, sx, 7, sz, BLOCK_LINEN);
    put(c, sx, 8, sz, BLOCK_THATCH_OLD);
    spot(c, SPOT_DOORSTEP, w / 2, -1, d - 1, 2);
    for (i32 k = 0; k < 4; ++k) spot(c, SPOT_FIELD, w / 4 + k % 2 * (w / 2), 0, (k < 2 ? d * 2 / 3 : d / 2) / 4 * 4, k % 2 ? 3 : 1);
}

/* ------------------------------------------------------------------- halls */

/* A window through a wall 'thick' blocks deep. */
static void deep_window(const Cut *f, PartId id, i32 x, i32 y, i32 thick)
{
    const Part *p = part_def(id);
    box(f, x + 1, y + 1, f->d - thick, x + p->w - 1, y + p->h - 2, f->d - 1, BLOCK_AIR);
    part(f, id, x, y, f->d - 1);
}

static void buttress(const Cut *f, i32 x, i32 h)
{
    for (i32 k = 0; k < 3; ++k) box(f, x, -1, f->d + k, x + 4, h - 7 * k, f->d + k + 1, k == 2 ? BLOCK_STONE_PALE : BLOCK_STONE);
}

/* A small spire astride a ridge that runs along x at height y. */
static void ridge_turret(const Cut *c, i32 x, i32 y, i32 z)
{
    const Cut t = cut_part(c, x - 4, 0, z - 4, 9, 9, 0);
    walls(&t, 0, y - 6, 0, 9, y + 9, 9, 1, BLOCK_TIMBER_DARK);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(&t, side);
        box(&f, 2, y + 3, 8, 7, y + 8, 9, BLOCK_LANTERN);
        box(&f, 4, y + 3, 8, 5, y + 8, 9, BLOCK_TIMBER_DARK);
    }
    hip_roof(&t, y + 9, 1, 2, 1, BLOCK_SLATE);
    box(&t, 4, y + 17, 4, 5, y + 23, 5, BLOCK_IRON);
}

/* Two floors of books around an open hall. */
void build_library(const Cut *c)
{
    enum { WALL = 3, GALLERY = 15, WIDE = 12, BAY = 16 };
    const Plan p = plan_here(c, 2);
    const Style s = style_stone(c);
    const Cut b = cut_part(c, EAVES, 0, EAVES, p.w, p.d, 0);

    box(&b, 0, -1, 0, p.w, 0, p.d, BLOCK_PLANK_DARK);
    box(&b, WALL, 0, WALL, p.w - WALL, HALL_WALL, p.d - WALL, BLOCK_AIR);
    walls(&b, 0, -1, 0, p.w, HALL_WALL, p.d, WALL, BLOCK_STONE);
    walls(&b, 0, -1, 0, p.w, 2, p.d, 1, BLOCK_STONE_DARK);
    walls(&b, 0, HALL_WALL - 1, 0, p.w, HALL_WALL, p.d, WALL, BLOCK_STONE_PALE);
    const Cut across = cut_side(&b, 1);
    gable_roof(&across, HALL_WALL, EAVES - 1, &s, BLOCK_STONE);
    for (i32 z = 10; z < p.d - 6; z += BAY / 2) {   /* the open roof truss */
        box(&b, WALL, HALL_WALL, z, p.w - WALL, HALL_WALL + 1, z + 1, BLOCK_TIMBER_DARK);
        box(&b, p.w / 2, HALL_WALL, z, p.w / 2 + 1, HALL_WALL + p.w * 3 / 4, z + 1, BLOCK_TIMBER_DARK);
    }
    ridge_turret(&across, p.d / 2, HALL_WALL + ridge_of(p.w, &s), p.w / 2);

    /* the gallery */
    box(&b, WALL, GALLERY - 1, WALL, p.w - WALL, GALLERY, p.d - WALL, BLOCK_PLANK);
    box(&b, WALL + WIDE, GALLERY - 1, WALL + WIDE, p.w - WALL - WIDE, GALLERY, p.d - WALL - WIDE, BLOCK_AIR);
    walls(&b, WALL + WIDE - 1, GALLERY + 3, WALL + WIDE - 1, p.w - WALL - WIDE + 1, GALLERY + 4, p.d - WALL - WIDE + 1, 1, BLOCK_TIMBER_DARK);
    for (i32 z = WALL + WIDE - 1; z <= p.d - WALL - WIDE; z += 10)   /* posts carry it and its rail */
        for (int side = 0; side < 2; ++side) {
            i32 x = side ? p.w - WALL - WIDE : WALL + WIDE - 1;
            box(&b, x, 0, z, x + 1, HALL_WALL, z + 1, BLOCK_TIMBER);
        }

    /* bays: a window, then books, on both floors */
    for (int side = 1; side < 4; side += 2) {
        Cut f = cut_side(&b, side);
        for (i32 x = 5; x + 14 < f.w - 2; x += BAY) {
            deep_window(&f, PART_WINDOW_ARCHED, x + 9, 4, WALL);
            deep_window(&f, PART_WINDOW_ARCHED, x + 9, GALLERY + 4, WALL);
            part_turned(&f, PART_BOOKCASE, x, 0, f.d - WALL - 2, 2);
            part_turned(&f, PART_BOOKCASE, x, GALLERY, f.d - WALL - 2, 2);
            buttress(&f, x + 2, 27);
        }
    }
    const Cut back = cut_side(&b, 2);
    for (i32 x = 6; x + 8 < p.w - 6; x += 9) {
        if (x < p.w / 2 + 6 && x + 8 > p.w / 2 - 6) continue;
        part_turned(&back, PART_BOOKCASE, x, GALLERY, back.d - WALL - 2, 2);
    }
    deep_window(&back, PART_WINDOW_STAINED, p.w / 2 - 3, GALLERY, WALL);

    /* the way up, along the back wall */
    stairs(&b, 14, 0, WALL, GALLERY, 6, BLOCK_PLANK_DARK);
    box(&b, 14, GALLERY - 1, WALL + 7, 14 + GALLERY, GALLERY, WALL + WIDE, BLOCK_PLANK);

    /* the doors, a window over them */
    box(&b, p.w / 2 - 6, 0, p.d - WALL, p.w / 2 + 6, 14, p.d, BLOCK_AIR);
    part(&b, PART_DOOR_DOUBLE, p.w / 2 - 8, 0, p.d - 6);
    box(&b, p.w / 2 - 8, -1, p.d, p.w / 2 + 8, 0, p.d + 2, BLOCK_STONE_PALE);
    deep_window(&b, PART_WINDOW_STAINED, p.w / 2 - 3, GALLERY + 1, WALL);
    for (int k = 0; k < 2; ++k) deep_window(&b, PART_WINDOW_ARCHED, k ? p.w - 15 : 9, GALLERY + 4, WALL);
    for (int k = 0; k < 2; ++k) buttress(&b, k ? p.w - 4 : 0, 27);
    spot(&b, SPOT_DOORSTEP, p.w / 2, -1, p.d + 3, 2);

    /* the hall: a carpet, the keeper's desk, tables to read at */
    box(&b, p.w / 2 - 3, -1, WALL + WIDE, p.w / 2 + 3, 0, p.d - WALL - 2, BLOCK_CLOTH_RED);
    part(&b, PART_DESK, p.w / 2 - 4, 0, WALL + WIDE + 2);
    spot(&b, SPOT_COUNTER, p.w / 2, 0, WALL + WIDE, 0);
    for (i32 z = WALL + WIDE + 12; z + 12 < p.d - WALL - 10; z += 17) {
        part_turned(&b, PART_BENCH_TABLE, p.w / 2 - 14, 0, z, 1);
        part_turned(&b, PART_BENCH_TABLE, p.w / 2 + 5, 0, z, 3);
        spot(&b, SPOT_TABLE, p.w / 2 - 10, 0, z + 14, 2);
        part(&b, PART_CHANDELIER, p.w / 2 - 4, HALL_WALL - 9, z + 1);
        box(&b, p.w / 2, HALL_WALL - 5, z + 5, p.w / 2 + 1, HALL_WALL, z + 6, BLOCK_IRON);
    }
    part(&b, PART_LECTERN, p.w / 2 - 14, 0, WALL + WIDE + 3);
    spot(&b, SPOT_LECTERN, p.w / 2 - 12, 0, WALL + WIDE + 8, 2);
    part(&b, PART_GLOBE, p.w / 2 + 9, 0, WALL + WIDE + 3);
    /* shelves standing free under the gallery */
    for (i32 z = 10; z + 6 < p.d - 12; z += BAY)
        for (int side = 0; side < 2; ++side) part_turned(&b, PART_CANDLESTICK, side ? p.w - WALL - WIDE - 2 : WALL + WIDE - 1, 0, z + 8, 0);
}

/* A nave with stained glass and a belfry over the door. */
void build_chapel(const Cut *c)
{
    enum { WALL = 3 };
    const Cut b = cut_part(c, EAVES, 0, EAVES, c->w - 2 * EAVES, c->d - 2 * EAVES, 0);
    const Style s = style_stone(c);
    const i32 mid = b.w / 2, front = b.d - BELFRY;   /* the belfry stands in the last blocks */
    const Cut nave = cut_part(&b, 0, 0, 0, b.w, front + 2, 0);
    box(&nave, 0, -1, 0, nave.w, 0, nave.d, BLOCK_STONE_PALE);
    box(&nave, WALL, 0, WALL, nave.w - WALL, NAVE_WALL, nave.d - WALL, BLOCK_AIR);
    walls(&nave, 0, -1, 0, nave.w, NAVE_WALL, nave.d, WALL, BLOCK_STONE);
    walls(&nave, 0, NAVE_WALL - 1, 0, nave.w, NAVE_WALL, nave.d, WALL, BLOCK_STONE_PALE);
    const Cut across = cut_side(&nave, 1);
    gable_roof(&across, NAVE_WALL, EAVES - 1, &s, BLOCK_STONE);
    for (i32 z = 9; z < nave.d - 4; z += 14) box(&nave, WALL, NAVE_WALL, z, nave.w - WALL, NAVE_WALL + 1, z + 1, BLOCK_TIMBER_DARK);
    for (int side = 1; side < 4; side += 2) {
        Cut f = cut_side(&nave, side);
        for (i32 x = 6; x + 8 < f.w - 4; x += 14) {
            deep_window(&f, PART_WINDOW_STAINED, x, 6, WALL);
            buttress(&f, x + 9, 24);
        }
    }
    const Cut apse = cut_side(&nave, 2);
    deep_window(&apse, PART_WINDOW_TALL, mid - 4, 9, WALL);

    /* the belfry */
    const Cut t = cut_part(&b, mid - BELFRY / 2, 0, front, BELFRY, BELFRY, 0);
    box(&t, 0, -1, 0, BELFRY, 0, BELFRY, BLOCK_STONE_PALE);
    walls(&t, 0, -1, 0, BELFRY, BELFRY_WALL, BELFRY, WALL, BLOCK_STONE);
    box(&t, WALL, 0, WALL, BELFRY - WALL, 20, BELFRY - WALL, BLOCK_AIR);
    box(&t, WALL, 20, WALL, BELFRY - WALL, 21, BELFRY - WALL, BLOCK_PLANK_DARK);
    box(&t, WALL, 21, WALL, BELFRY - WALL, BELFRY_WALL, BELFRY - WALL, BLOCK_AIR);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(&t, side);
        for (i32 h = 22; h < BELFRY_WALL; h += 15) box(&f, 0, h, f.d, f.w, h + 1, f.d + 1, BLOCK_STONE_PALE);
        for (i32 k = 0; k < BELFRY_WALL; ++k) box(&f, 0, k, f.d - 1, k & 2 ? 2 : 3, k + 1, f.d, BLOCK_STONE_PALE);
        for (int k = 0; k < 2; ++k) box(&f, 4 + 6 * k, BELFRY_WALL - 13, f.d - WALL, 8 + 6 * k, BELFRY_WALL - 3, f.d, BLOCK_AIR);
    }
    box(&t, 6, BELFRY_WALL - 10, 6, 12, BELFRY_WALL - 6, 12, BLOCK_GOLD);          /* the bell */
    box(&t, 7, BELFRY_WALL - 6, 7, 11, BELFRY_WALL - 5, 11, BLOCK_GOLD);
    box(&t, WALL, BELFRY_WALL - 5, 8, BELFRY - WALL, BELFRY_WALL - 4, 10, BLOCK_TIMBER_DARK);
    hip_roof(&t, BELFRY_WALL, 1, 3, 1, BLOCK_SLATE);
    box(&t, 8, BELFRY_WALL + 26, 8, 10, BELFRY_WALL + 38, 9, BLOCK_GOLD);
    box(&t, 6, BELFRY_WALL + 33, 8, 12, BELFRY_WALL + 35, 9, BLOCK_GOLD);
    box(&t, 4, 0, 0, BELFRY - 4, 14, WALL, BLOCK_AIR);                               /* through to the nave */
    box(&nave, mid - 5, 0, nave.d - WALL - 1, mid + 5, 14, nave.d, BLOCK_AIR);
    box(&t, 4, 0, BELFRY - WALL, BELFRY - 4, 11, BELFRY, BLOCK_AIR);
    part(&t, PART_DOOR_STONE, 4, 0, BELFRY - 5);
    box(&t, 3, -1, BELFRY, BELFRY - 3, 0, BELFRY + 2, BLOCK_STONE_PALE);
    spot(&t, SPOT_DOORSTEP, BELFRY / 2, -1, BELFRY + 3, 2);

    /* pews, and the altar on its step */
    box(&nave, WALL, 0, WALL, nave.w - WALL, 1, 14, BLOCK_STONE_PALE);
    part(&nave, PART_ALTAR, mid - 6, 1, WALL + 1);
    spot(&nave, SPOT_ALTAR, mid, 1, 11, 2);
    part(&nave, PART_CANDLESTICK, 5, 1, 9);
    part(&nave, PART_CANDLESTICK, nave.w - 8, 1, 9);
    for (i32 z = 19; z + 6 < nave.d - 8; z += 7) {
        part_turned(&nave, PART_PEW, WALL + 1, 0, z, 2);
        part_turned(&nave, PART_PEW, nave.w - WALL - 12, 0, z, 2);
    }
    box(&nave, mid - 2, -1, 14, mid + 2, 0, nave.d, BLOCK_CLOTH_RED);
    part(&nave, PART_CHANDELIER, mid - 4, NAVE_WALL - 9, 24);
    box(&nave, mid, NAVE_WALL - 5, 28, mid + 1, NAVE_WALL + 12, 29, BLOCK_IRON);
}
