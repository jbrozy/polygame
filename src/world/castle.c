/* castle.c - curtain walls, towers, gatehouses, and the castle made of them. */
#include "building_cut.h"
#include "world_noise.h"

/* Every wall-walk of a castle lies at the same height, so that towers and
 * gatehouse can open their doors onto it. */
#define TOWER_STOREY  15
#define WALK          (2 * TOWER_STOREY)
#define CURTAIN       9             /* blocks thick: 2.25 m */
#define TOWN_WALK     TOWER_STOREY
#define TOWN_WALL     7

/* ------------------------------------------------------------------- walls */

/* Ashlar: now and then a darker stone, two blocks long. */
static u8 stone(i32 x, i32 y, i32 z)
{
    u32 h = lattice_hash(0x57013u + (u32)y, x, z);
    return (h & 255u) < 22 ? BLOCK_STONE_DARK : (h & 255u) < 30 ? BLOCK_STONE_PALE : BLOCK_STONE;
}

static void stone_box(const Cut *c, i32 x0, i32 y0, i32 z0, i32 x1, i32 y1, i32 z1)
{
    for (i32 y = y0; y < y1; ++y)
        for (i32 z = z0; z < z1; ++z)
            for (i32 x = x0; x < x1; ++x) put(c, x, y, z, stone((x + y % 2) >> 1, y, z >> 1));
}

/* Merlons along x, one block deep more than 'thick' where they stand. */
static void battlement(const Cut *f, i32 x0, i32 x1, i32 y, i32 z0, i32 z1)
{
    stone_box(f, x0, y, z0, x1, y + 3, z1);
    box(f, x0, y + 3, z0, x1, y + 4, z1, BLOCK_STONE_PALE);
    for (i32 x = x0; x < x1; ++x)
        if ((x - x0) % 9 < 5) {
            stone_box(f, x, y + 3, z0, x + 1, y + 7, z1);
            box(f, x, y + 7, z0, x + 1, y + 8, z1, BLOCK_STONE_PALE);
        }
}

/* A length of curtain wall whose outer face lies at z = f->d - 1. */
static void curtain(const Cut *f, i32 x0, i32 x1, i32 walk, i32 thick)
{
    const i32 out = f->d, in = f->d - thick;
    stone_box(f, x0, -1, in, x1, walk, out);
    for (i32 k = 0; k < 4; ++k) box(f, x0, -1, out + k / 2, x1, 5 - k, out + k / 2 + 1, BLOCK_STONE_DARK);   /* a sloping foot */
    box(f, x0, walk - 1, in, x1, walk, out, BLOCK_COBBLE);
    box(f, x0, walk - 3, out, x1, walk, out + 1, BLOCK_STONE_PALE);       /* the parapet leans out on corbels */
    for (i32 x = x0; x < x1; x += 3) box(f, x, walk - 5, out, x + 1, walk - 3, out + 1, BLOCK_STONE_PALE);
    battlement(f, x0, x1, walk, out - 1, out + 1);
    box(f, x0, walk, in, x1, walk + 2, in + 1, BLOCK_STONE);
}

/* ------------------------------------------------------------------ towers */

typedef enum TowerTop { TOP_BATTLEMENT, TOP_CONE } TowerTop;

/* A shed of boards hung out in front of the battlements, as in a siege. */
static void hoarding(const Cut *f, i32 x0, i32 x1, i32 walk, u8 roof)
{
    const i32 z = f->d + 1;
    box(f, x0, walk - 1, z, x1, walk, z + 3, BLOCK_PLANK_DARK);
    for (i32 x = x0; x < x1; ++x) {
        i32 loose = dice(f, 0, 9);
        box(f, x, walk, z + 3, x + 1, walk + (loose ? 6 : 3), z + 4, loose > 6 ? BLOCK_PLANK : BLOCK_PLANK_DARK);
        for (i32 k = 0; k < 6; ++k) if (loose != 1) put(f, x, walk + 11 - k / 2 - (x0 + x1 - 2 * x) / 40, z - 2 + k, roof);
    }
    for (i32 x = x0; x < x1; x += 6) {
        box(f, x, walk - 4, z, x + 1, walk - 1, z + 1, BLOCK_TIMBER_DARK);
        put(f, x, walk - 2, z + 1, BLOCK_TIMBER_DARK);
        box(f, x, walk, z + 3, x + 1, walk + 9, z + 4, BLOCK_TIMBER_DARK);
    }
}

typedef struct Tower {
    i32 x, z, radius, thick;
    i32 storeys;
    int inward_x, inward_z;      /* the yard lies this way; doors and landings too */
    TowerTop top;
    u8  roof;
} Tower;

static bool in_disc(i32 dx, i32 dz, i32 r) { return dx * dx + dz * dz <= r * r + r; }

/* A cone on a ring of wall, its eaves a little out. */
static void cone(const Cut *c, i32 x, i32 y, i32 z, i32 radius, u8 roof)
{
    /* no two alike, none quite straight */
    const i32 height = radius * dice(c, 13, 23) / 10 + 4, sway = dice(c, -3, 3), swing = dice(c, -3, 3), x0 = x, z0 = z;
    for (i32 h = 0; h <= height; ++h) {
        x = x0 + sway * h * h / (height * height);
        z = z0 + swing * h * h / (height * height);
        i32 r = radius * (height - h) / height, inner = radius * (height - h - 2) / height - 1;
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                if (!in_disc(dx, dz, r)) continue;
                bool shell = inner < 1 || !in_disc(dx, dz, inner);
                if (shell) put(c, x + dx, y + h, z + dz, roof);
                else if (h) put(c, x + dx, y + h, z + dz, BLOCK_AIR);
            }
    }
    box(c, x, y + height, z, x + 1, y + height + 9, z + 1, BLOCK_IRON);
    for (i32 k = 0; k < 6; ++k) box(c, x + 1 + k, y + height + 4 + k / 3, z, x + 2 + k, y + height + 9 - k / 3, z + 1, BLOCK_BANNER_RED);
}

/* Round storeys joined by steps that climb along the outer half of the wall;
 * the half towards the yard is level, so doors can open there at any storey. */
static void tower(const Cut *c, const Tower *t)
{
    enum { STEP_WIDE = 5 };
    const i32 R = t->radius, room = R - t->thick, steps_from = room - STEP_WIDE, top = t->storeys * TOWER_STOREY;
    const Angle inward = angle_from_xz(FX_INT(t->inward_x), FX_INT(t->inward_z));
    for (i32 dz = -R - 2; dz <= R + 2; ++dz)
        for (i32 dx = -R - 2; dx <= R + 2; ++dx) {
            const i32 x = t->x + dx, z = t->z + dz;
            if (!in_disc(dx, dz, R)) {
                if (in_disc(dx, dz, R + 1)) {
                    box(c, x, -1, z, x + 1, 4, z + 1, BLOCK_STONE_DARK);
                    box(c, x, top - 3, z, x + 1, top, z + 1, BLOCK_STONE_PALE);
                }
                if (t->top == TOP_BATTLEMENT && in_disc(dx, dz, R + 1)) stone_box(c, x, top, z, x + 1, top + 3, z + 1);
                continue;
            }
            if (!in_disc(dx, dz, room)) {
                stone_box(c, x, -1, z, x + 1, top, z + 1);
                for (i32 k = 1; k < t->storeys; ++k)
                    if (!in_disc(dx, dz, R - 1)) put(c, x, k * TOWER_STOREY - 1, z, BLOCK_STONE_PALE);
                if (t->top == TOP_BATTLEMENT) {
                    box(c, x, top - 1, z, x + 1, top, z + 1, BLOCK_COBBLE);
                    if (!in_disc(dx, dz, R - 2)) {
                        i32 merlon = ((i32)angle_from_xz(FX_INT(dx), FX_INT(dz)) * (R * 7 / 10)) >> 15 & 1;
                        stone_box(c, x, top, z, x + 1, top + (merlon ? 8 : 3), z + 1);
                    } else box(c, x, top, z, x + 1, top + 9, z + 1, BLOCK_AIR);
                } else box(c, x, top, z, x + 1, top + 3, z + 1, BLOCK_TIMBER_DARK);
                continue;
            }
            /* inside: the floors, and the flights in the outer half of the ring */
            box(c, x, -1, z, x + 1, 0, z + 1, BLOCK_COBBLE);
            box(c, x, 0, z, x + 1, top + 9, z + 1, BLOCK_AIR);
            const u16 turn = (u16)(angle_from_xz(FX_INT(dx), FX_INT(dz)) - inward - ANGLE_QUARTER);
            const bool flight = !in_disc(dx, dz, steps_from) && turn < 2 * ANGLE_QUARTER;
            for (i32 k = 0; k < t->storeys; ++k) {
                const i32 y = k * TOWER_STOREY;
                if (flight) {
                    i32 tread = y + 1 + turn * TOWER_STOREY / (2 * ANGLE_QUARTER);
                    box(c, x, k ? tread - 2 : 0, z, x + 1, PG_MIN(tread, y + TOWER_STOREY), z + 1, BLOCK_STONE_DARK);
                } else if (k + 1 < t->storeys || t->top == TOP_BATTLEMENT)
                    put(c, x, y + TOWER_STOREY - 1, z, BLOCK_PLANK_DARK);
            }
        }
    /* a flight needs a landing: under a cone the last one ends in the open top storey */
    if (t->top == TOP_CONE) {
        for (i32 dz = -room; dz <= room; ++dz)
            for (i32 dx = -room; dx <= room; ++dx)
                if (in_disc(dx, dz, room)) box(c, t->x + dx, top - TOWER_STOREY, t->z + dz, t->x + dx + 1, top + 3, t->z + dz + 1, BLOCK_AIR);
        cone(c, t->x, top + 3, t->z, R + 3, t->roof);
    }
    /* arrow slits away from the yard, one window towards it in the top storey */
    for (i32 k = 0; k < t->storeys; ++k) {
        const i32 y = k * TOWER_STOREY + 5;
        const bool last = t->top == TOP_CONE && k == t->storeys - 1;
        for (int side = 0; side < 4; ++side) {
            const i32 ax = side & 1 ? (side == 1 ? 1 : -1) : 0, az = side & 1 ? 0 : (side == 0 ? 1 : -1);
            if (!last && ax * t->inward_x + az * t->inward_z > 0) continue;
            for (i32 r = room; r <= R + 1; ++r) {
                i32 wide = last ? 2 : 0;
                box(c, t->x + ax * r - (az ? wide : 0), y, t->z + az * r - (ax ? wide : 0),
                    t->x + ax * r + (az ? wide : 0) + 1, y + (last ? 8 : 6), t->z + az * r + (ax ? wide : 0) + 1, BLOCK_AIR);
            }
        }
    }
    if (c->shop->lit) {
        for (i32 k = 0; k < t->storeys; ++k) put(c, t->x, k * TOWER_STOREY + 1, t->z, BLOCK_CANDLE);
        for (i32 k = 0; k < t->storeys; ++k) put(c, t->x, k * TOWER_STOREY, t->z, BLOCK_IRON);
    }
}

/* A passage from the middle of a tower outwards along one axis, 'off' blocks
 * to the side of it. */
static void tower_door(const Cut *c, const Tower *t, int ax, int az, i32 off, i32 y, i32 reach)
{
    const i32 from = t->radius - t->thick - 2;
    for (i32 r = from; r <= reach; ++r)
        for (i32 s = -3; s < 3; ++s) {
            i32 x = t->x + ax * r + (az ? off + s : 0), z = t->z + az * r + (ax ? off + s : 0);
            box(c, x, y, z, x + 1, y + (s == -3 || s == 2 ? 9 : 10), z + 1, BLOCK_AIR);
        }
}

/* --------------------------------------------------------------- gatehouse */

/* A block of building over a road that runs along z. Stairs in its left
 * flank go up to a room level with the wall-walk. */
static void gatehouse(const Cut *c, i32 passage, i32 walk, bool wide_doors)
{
    const i32 wall = 4, h = walk + TOWER_STOREY, x0 = (c->w - passage) / 2, x1 = x0 + passage, arch = PG_MIN(walk - 3, 19);
    stone_box(c, 0, -1, 0, c->w, h, c->d);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(c, side);
        box(&f, 0, walk - 1, f.d, f.w, walk, f.d + 1, BLOCK_STONE_PALE);
        box(&f, 0, h - 3, f.d, f.w, h, f.d + 1, BLOCK_STONE_PALE);
        battlement(&f, 0, f.w, h, f.d - 1, f.d + 1);
        for (i32 k = 0; k < h; ++k) box(&f, 0, k, f.d - 1, k & 2 ? 3 : 4, k + 1, f.d, BLOCK_STONE_PALE);
    }
    box(c, 0, h - 1, 0, c->w, h, c->d, BLOCK_COBBLE);
    box(c, 1, h, 1, c->w - 1, h + 8, c->d - 1, BLOCK_AIR);

    /* the way through: a pointed vault */
    for (i32 x = x0; x < x1; ++x) {
        i32 in = PG_MIN(x - x0, x1 - 1 - x), top = PG_MIN(arch, arch - 6 + in * 2);
        box(c, x, 0, 0, x + 1, top, c->d, BLOCK_AIR);
        box(c, x, -1, 0, x + 1, 0, c->d, BLOCK_COBBLE);
        for (int end = 0; end < 2; ++end) put(c, x, top, end ? c->d - 1 : 0, BLOCK_STONE_PALE);
    }
    for (int end = 0; end < 2; ++end) {
        i32 z = end ? c->d - 1 : 0;
        box(c, x0 - 1, 0, z, x0, arch - 5, z + 1, BLOCK_STONE_PALE);
        box(c, x1, 0, z, x1 + 1, arch - 5, z + 1, BLOCK_STONE_PALE);
    }
    for (i32 x = x0; x < x1; ++x)   /* the portcullis, drawn up */
        for (i32 y = arch - 5; y < arch; ++y)
            if ((x - x0) % 3 == 1 || (y - arch) % 3 == 0)
                if (look(c, x, y, c->d - 5) == BLOCK_AIR) put(c, x, y, c->d - 5, BLOCK_IRON);
    if (wide_doors)
        for (int k = 0; k < 2; ++k) {   /* both leaves folded against the walls */
            i32 x = k ? x1 - 1 : x0;
            box(c, x, 0, c->d - 7 - passage / 2, x + 1, arch - 6, c->d - 7, BLOCK_PLANK_DARK);
            for (i32 y = 2; y < arch - 6; y += 5) box(c, x, y, c->d - 7 - passage / 2, x + 1, y + 1, c->d - 7, BLOCK_IRON);
        }

    /* the left flank: a guardroom and the stairs */
    box(c, wall, 0, wall, x0 - wall, walk - 1, c->d - wall, BLOCK_AIR);
    box(c, wall, walk, wall, c->w - wall, h - 1, c->d - wall, BLOCK_AIR);
    box(c, wall, walk - 1, wall, c->w - wall, walk, c->d - wall, BLOCK_PLANK_DARK);
    Cut in = cut_part(c, wall, 0, wall, c->d - 2 * wall, x0 - 2 * wall, 3);   /* x runs along the passage's depth */
    if (walk == TOWN_WALK) stairs(&in, 0, 0, 0, walk, 5, BLOCK_STONE_DARK);
    box(c, wall + 5, 0, 0, wall + 11, 10, wall, BLOCK_AIR);
    for (int k = 0; k < 2; ++k)   /* onto the wall-walk on both sides */
        box(c, k ? c->w - wall : 0, walk, c->d / 2 - 3, k ? c->w : wall, walk + 10, c->d / 2 + 3, BLOCK_AIR);
    for (i32 x = 8; x < c->w - 8; x += 11) {
        const Cut back = cut_side(c, 2);
        box(c, x + 1, walk + 5, c->d - wall, x + 2, walk + 11, c->d, BLOCK_AIR);
        box(&back, x + 1, walk + 5, c->d - wall, x + 4, walk + 10, c->d - 1, BLOCK_AIR);
        part(&back, PART_WINDOW, x, walk + 4, c->d - 1);
    }
    part(c, PART_CANDLESTICK, c->w / 2, walk, c->d / 2);
    part_turned(c, PART_WEAPON_RACK, c->w / 2 - 14, walk, wall, 0);
    for (int k = 0; k < 2; ++k) part(c, PART_SCONCE, k ? x1 + 2 : x0 - 3, 8, c->d);
    for (int k = 0; k < 2; ++k) part(c, PART_BANNER_RED, k ? x1 + 4 : x0 - 9, walk - 13, c->d);
}

/* --------------------------------------------------------------- town walls */

void build_town_wall(const Cut *c)
{
    const i32 climb = c->shop->climb;
    for (i32 x = 0, x1; x < c->w; x = x1) {   /* one level stretch after another */
        #define LIFT(at) (climb >= 0 ? climb * (at) / c->w : -climb * (c->w - 1 - (at)) / c->w)
        const i32 lift = LIFT(x);
        for (x1 = x + 1; x1 < c->w && LIFT(x1) == lift; ) ++x1;
        #undef LIFT
        const Cut f = cut_part(c, x, lift, 2, x1 - x, TOWN_WALL, 0);
        stone_box(&f, 0, -1 - lift, 0, f.w, -1, TOWN_WALL);
        curtain(&f, 0, f.w, TOWN_WALK, TOWN_WALL);
    }
    spot(c, SPOT_DOORSTEP, c->w / 2, -1, 0, 0);
}

void build_town_gate(const Cut *c)
{
    const Cut g = cut_part(c, 2, 0, 2, c->w - 4, c->d - 4, 0);
    gatehouse(&g, 20, TOWN_WALK, true);
    spot(&g, SPOT_DOORSTEP, 11, -1, -2, 0);
    spot(&g, SPOT_GUARD, 11, 0, 7, 2);
    spot(&g, SPOT_GUARD, g.w / 2 - 6, -1, g.d, 0);
}

/* On a corner: walls come in from the left and from the back, the town lies between them. */
void build_town_tower(const Cut *c)
{
    const i32 mid = c->w / 2, off = -(TOWN_WALL / 2 + 5);
    Tower t = { mid, mid, 15, 4, chance(c, 40) ? 4 : 3, -1, -1, chance(c, 80) ? TOP_CONE : TOP_BATTLEMENT, chance(c, 50) ? BLOCK_SLATE : BLOCK_TILE };
    tower(c, &t);
    tower_door(c, &t, -1, 0, 0, TOWN_WALK, 17);
    tower_door(c, &t, 0, -1, 0, TOWN_WALK, 17);
    tower_door(c, &t, -1, 0, off, 0, 17);
    spot(c, SPOT_DOORSTEP, mid - 18, -1, mid + off, 1);
    spot(c, SPOT_GUARD, mid - 3, 0, mid - 3, 2);
}

/* ------------------------------------------------------------------ castle */

#define CASTLE_MARGIN 24    /* the corner towers stand out this far */
#define KEEP_WALL     5
#define HALL          21    /* floor to floor of the great hall */
#define CHAMBER       15

/* From its own dice, so that the size is known before anything is built. */
static i32 castle_side(u32 seed)
{
    Rng r;
    rng_seed(&r, seed, 11);
    return 228 + 12 * rng_range(&r, 0, 4);
}

Size castle_size(BuildingKind kind, u32 seed, i32 along)
{
    switch (kind) {
    case BUILD_TOWN_WALL:  return (Size){ along, TOWN_WALK + 9, TOWN_WALL + 5 };
    case BUILD_TOWN_GATE:  return (Size){ 64, TOWN_WALK + TOWER_STOREY + 9, 30 };
    case BUILD_TOWN_TOWER: return (Size){ 38, 4 * TOWER_STOREY + 54, 38 };
    default: return (Size){ castle_side(seed), 138, castle_side(seed) };
    }
}

static void deep_window(const Cut *f, PartId id, i32 x, i32 y, i32 thick)
{
    const Part *p = part_def(id);
    box(f, x + 1, y + 1, f->d - thick, x + p->w - 1, y + p->h - 2, f->d - 1, BLOCK_AIR);
    part(f, id, x, y, f->d - 1);
}

/* Slim towers on the keep's corners, higher than its roof. */
static void corner_turret(const Cut *k, i32 x, i32 z, i32 h, u8 roof)
{
    enum { SIDE = 15 };
    const Cut t = cut_part(k, x, 0, z, SIDE, SIDE, 0);
    stone_box(&t, 0, -1, 0, SIDE, h, SIDE);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(&t, side);
        for (i32 y = 0; y < h; ++y) box(&f, 0, y, SIDE - 1, y & 2 ? 2 : 3, y + 1, SIDE, BLOCK_STONE_PALE);
        for (i32 y = 12; y + 16 < h; y += 18) { part(&f, PART_SLIT, 6, y, SIDE - 1); box(&f, 7, y + 1, SIDE - 3, 8, y + 7, SIDE - 1, BLOCK_AIR); }
        box(&f, 0, h - 14, SIDE, SIDE, h - 13, SIDE + 1, BLOCK_STONE_PALE);
        box(&f, 0, h - 2, SIDE, SIDE, h, SIDE + 1, BLOCK_STONE_PALE);
        part(&f, PART_WINDOW_ARCHED, 5, h - 12, SIDE - 1);
    }
    if (roof == BLOCK_AIR) {   /* lost its roof long ago */
        box(&t, 2, h - 14, 2, SIDE - 2, h, SIDE - 2, BLOCK_AIR);
        for (int side = 0; side < 4; ++side) { Cut f = cut_side(&t, side); battlement(&f, 0, SIDE, h, SIDE - 1, SIDE); }
    } else hip_roof(&t, h, 2, 5, 2, roof);
}

/* Great hall, library, chambers, one above the other. */
static void keep(const Cut *c, u8 roof)
{
    const i32 W = c->w, D = c->d, T = KEEP_WALL, mid = W / 2, top = HALL + 2 * CHAMBER, second = HALL + CHAMBER;
    stone_box(c, 0, -1, 0, W, top, D);
    box(c, 0, -1, 0, W, 0, D, BLOCK_STONE_PALE);
    box(c, T, 0, T, W - T, HALL - 1, D - T, BLOCK_AIR);
    box(c, T, HALL - 1, T, W - T, HALL, D - T, BLOCK_PLANK_DARK);
    box(c, T, HALL, T, W - T, second - 1, D - T, BLOCK_AIR);
    box(c, T, second - 1, T, W - T, second, D - T, BLOCK_PLANK_DARK);
    box(c, T, second, T, W - T, top, D - T, BLOCK_AIR);
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(c, side);
        box(&f, 0, -1, f.d, f.w, 3, f.d + 1, BLOCK_STONE_DARK);
        box(&f, 0, HALL - 1, f.d, f.w, HALL, f.d + 1, BLOCK_STONE_PALE);
        box(&f, 0, second - 1, f.d, f.w, second, f.d + 1, BLOCK_STONE_PALE);
        box(&f, 0, top - 3, f.d, f.w, top, f.d + 1, BLOCK_STONE_PALE);
        battlement(&f, 0, f.w, top, f.d - 1, f.d + 1);
        for (i32 x = 18; x + 10 < f.w - 14; x += 13) {
            deep_window(&f, PART_WINDOW_ARCHED, x, HALL + 3, T);
            deep_window(&f, PART_WINDOW_ARCHED, x, second + 3, T);
            if (side == 2 && (x < mid - 14 || x > mid + 8)) deep_window(&f, PART_WINDOW_ARCHED, x, 9, T);
        }
    }
    box(c, 1, top, 1, W - 1, top + 1, D - 1, BLOCK_COBBLE);
    const Cut roofed = cut_part(c, 5, 0, 5, W - 10, D - 10, 0);
    hip_roof(&roofed, top + 1, 0, 5, 4, roof);
    for (int k = 0; k < 4; ++k) {
        const i32 h = top + dice(c, 0, 5) * 4;
        corner_turret(c, k & 1 ? W - 11 : -4, k & 2 ? D - 11 : -4, h, chance(c, 30) ? BLOCK_AIR : roof);
    }

    /* the door, up two steps */
    box(c, mid - 6, 0, D - T, mid + 6, 14, D + 2, BLOCK_AIR);
    part(c, PART_DOOR_DOUBLE, mid - 8, 0, D - 6);
    box(c, mid - 9, -1, D, mid + 9, 0, D + 4, BLOCK_STONE_PALE);
    for (int k = 0; k < 2; ++k) {
        deep_window(c, PART_WINDOW_TALL, k ? mid + 17 : mid - 26, 1, T);
        part(c, k ? PART_BANNER_BLUE : PART_BANNER_RED, k ? mid + 11 : mid - 16, 4, D);
        part(c, PART_SCONCE, k ? mid + 9 : mid - 10, 7, D);
    }

    /* the hall: pillars, long tables, the throne across from the door */
    for (i32 x = 20; x <= W - 20; x += 14)
        for (int k = 0; k < 2; ++k) {
            i32 z = k ? D - T - 14 : T + 13;
            if (x > mid - 7 && x < mid + 6) continue;
            box(c, x, 0, z, x + 3, HALL - 1, z + 3, BLOCK_STONE_PALE);
            box(c, x - 1, 0, z - 1, x + 4, 2, z + 4, BLOCK_STONE_DARK);
            box(c, x - 1, HALL - 4, z - 1, x + 4, HALL - 1, z + 4, BLOCK_STONE_PALE);
        }
    for (i32 x = 9; x < W - 6; x += 7) box(c, x, HALL - 3, T, x + 1, HALL - 1, D - T, BLOCK_TIMBER_DARK);
    box(c, mid - 3, -1, T, mid + 3, 0, D, BLOCK_CLOTH_RED);
    box(c, mid - 9, 0, T, mid + 9, 1, T + 10, BLOCK_STONE_PALE);
    box(c, mid - 3, 0, T + 5, mid + 3, 1, T + 10, BLOCK_CLOTH_RED);
    part(c, PART_THRONE, mid - 3, 1, T);
    spot(c, SPOT_THRONE, mid, 1, T + 8, 0);
    for (int k = 0; k < 2; ++k) {
        part(c, k ? PART_BANNER_RED : PART_BANNER_BLUE, k ? mid + 6 : mid - 11, 6, T);
        part(c, PART_CANDLESTICK, k ? mid + 5 : mid - 8, 1, T + 6);
        const i32 x = k ? mid + 10 : mid - 22;
        part(c, PART_BENCH_TABLE, x, 0, D / 2 - 5);
        spot(c, SPOT_TABLE, k ? x - 3 : x + 14, 0, D / 2 - 1, k ? 1 : 3);
        part(c, PART_CHANDELIER, k ? mid + 12 : mid - 20, HALL - 8, D / 2 - 5);
        spot(c, SPOT_GUARD, k ? mid + 9 : mid - 10, 0, D - T - 3, 2);
    }

    /* up along the right wall, then along the left one */
    const Cut ra = cut_part(c, W - T - 6, 0, T, D - 2 * T, 6, 1), la = cut_part(c, T, HALL, T, D - 2 * T, 6, 3);
    stairs(&ra, 9, 0, 0, HALL, 5, BLOCK_STONE_DARK);
    stairs(&la, 9, 0, 0, CHAMBER, 5, BLOCK_PLANK_DARK);

    /* the library */
    const Cut back = cut_side(c, 2);
    for (i32 x = 18; x + 13 < W - 14; x += 13) {
        if (x + 14 < W - 14) box(&back, x + 6, HALL, D - T - 2, x + 13, HALL + 11, D - T, BLOCK_TIMBER_DARK);
        part_turned(&back, PART_BOOKCASE, x + 5, HALL, D - T - 2, 2);
    }
    for (i32 x = 20; x + 10 < W - 22; x += 13) {
        part_turned(c, PART_BOOKCASE, x, HALL, D / 2 - 4, 0);
        part_turned(c, PART_BOOKCASE, x, HALL, D / 2 - 6, 2);
    }
    part_turned(c, PART_DESK, mid - 4, HALL, D - T - 9, 2);
    part_turned(c, PART_LECTERN, mid + 12, HALL, D - T - 8, 2);
    spot(c, SPOT_LECTERN, mid + 14, HALL, D - T - 11, 0);
    part(c, PART_GLOBE, mid - 14, HALL, D - T - 9);
    part(c, PART_CHANDELIER, mid - 4, second - 6, D / 2 + 3);

    /* the chambers */
    const i32 hallway = D / 2 + 4;
    box(c, T + 8, second, hallway, W - T, top, hallway + 1, BLOCK_PLANK);
    for (i32 k = 0; k < 3; ++k) {
        i32 x0 = T + 8 + k * (W - 2 * T - 8) / 3, x1 = T + 8 + (k + 1) * (W - 2 * T - 8) / 3;
        box(c, x0, second, hallway, x0 + 1, top, D - T, BLOCK_PLANK);
        box(c, x1 - 9, second, hallway, x1 - 3, second + 10, hallway + 1, BLOCK_AIR);
        part_turned(c, PART_BED, x0 + 3, second, D - T - 9, 2);
        spot(c, SPOT_BED, x0 + 10, second, D - T - 5, 3);
        part_turned(c, PART_CHEST, x0 + 10, second, D - T - 3, 2);
        part_turned(c, PART_WARDROBE, x0 + 1, second, hallway + 2, 1);
        part(c, PART_CANDLESTICK, x1 - 4, second, D - T - 4);
    }
    for (i32 x = 24; x + 9 < W - 16; x += 16) part_turned(c, PART_WEAPON_RACK, x, second, T, 0);
    part(c, PART_CHANDELIER, mid - 4, top - 6, T + 6);
}

/* Steps from the yard up to the wall-walk, along the inside of a curtain. */
static void wall_steps(const Cut *f, i32 x)
{
    const i32 z = f->d - CURTAIN - 6;
    for (i32 i = 0; i < WALK - 1; ++i) {
        stone_box(f, x + i, -1, z, x + i + 1, i, z + 6);
        box(f, x + i, i, z, x + i + 1, i + 1, z + 6, BLOCK_COBBLE);
    }
    stone_box(f, x + WALK - 1, -1, z, x + WALK + 6, WALK - 1, z + 6);
    box(f, x + WALK - 1, WALK - 1, z, x + WALK + 6, WALK, z + 6, BLOCK_COBBLE);
    box(f, x + WALK - 1, WALK, z + 6, x + WALK + 6, WALK + 2, z + 7, BLOCK_AIR);   /* through the inner rail */
}

typedef void (*YardBuilder)(const Cut *c);

/* A house in the yard, its back to the left (3) or right (1) curtain. */
static void yard_house(const Cut *yard, Size s, YardBuilder build, i32 along, int side)
{
    i32 x = side == 3 ? 0 : yard->w - s.d;
    const Cut h = cut_part(yard, x, 0, along, s.w, s.d, side == 3 ? 1 : 3);   /* the door looks into the yard */
    const u32 spots = yard->shop->spot_count;
    build(&h);
    if (yard->shop->spot_count > spots && spots) yard->shop->spots[spots].kind = SPOT_GUARD;   /* only the castle has a doorstep */
}

void build_castle(const Cut *c)
{
    const i32 S = c->w, m = CASTLE_MARGIN, in = S - 2 * m;
    const i32 keep_w = 84 + 4 * dice(c, 0, PG_MIN(3, (S - 228) / 12)), keep_d = 56 + 4 * dice(c, 0, 1);
    const u8 roof = chance(c, 60) ? BLOCK_SLATE : BLOCK_TILE;
    const Cut ward = cut_part(c, m, 0, m, in, in, 0);
    spot(&ward, SPOT_DOORSTEP, in / 2, -1, in + 22, 2);

    /* the yard */
    for (i32 z = 0; z < in; ++z)
        for (i32 x = 0; x < in; ++x) {
            u32 h = lattice_hash(0xC0BB1Eu, x >> 1, z >> 1);
            bool worn = value_noise(0x9A55u, FX_INT(x), FX_INT(z), 4) > FX_HALF;
            bool path = PG_MAX(x - in / 2, in / 2 - x) < 14;
            put(&ward, x, -1, z, path || (h & 255u) < (worn ? 40u : 225u) ? BLOCK_COBBLE : BLOCK_STONE_MOSSY);
        }
    for (int side = 0; side < 4; ++side) {
        Cut f = cut_side(&ward, side);
        curtain(&f, 0, in, WALK, CURTAIN);
        /* breaches mended with whatever lay about */
        for (i32 k = dice(c, 0, 2); k > 0; --k) {
            const i32 at = dice(c, 24, in - 60), wide = dice(c, 10, 26), low = dice(c, 0, 14);
            const u8 with = chance(c, 40) ? BLOCK_BRICK : BLOCK_COBBLE;
            for (i32 x = at; x < at + wide; ++x)
                for (i32 y = low + dice(c, 0, 4); y < WALK - 6 - dice(c, 0, 5); ++y) put(&f, x, y, f.d - 1, with);
        }
        if (side && chance(c, 60)) { const i32 at = dice(c, 30, in - 90); hoarding(&f, at, at + dice(c, 30, 55), WALK, roof); }
    }
    for (int side = 1; side < 4; side += 2) {
        Cut f = cut_side(&ward, side);
        wall_steps(&f, side == 1 ? 30 : in - 30 - WALK - 6);
    }

    /* what stands in the yard */
    const Cut yard = cut_part(&ward, CURTAIN, 0, CURTAIN, in - 2 * CURTAIN, in - 2 * CURTAIN, 0);
    const i32 free_from = 36, room = yard.d - 24;
    const i32 keep_x = (in - keep_w) / 2 + dice(c, -12, 12), keep_z = CURTAIN + 10;
    static const struct { BuildingKind kind; YardBuilder build; } TRADES[4] = {
        { BUILD_SMITHY, build_smithy }, { BUILD_BARN, build_barn }, { BUILD_COTTAGE, build_cottage }, { BUILD_FARMHOUSE, build_farmhouse },
    };
    i32 first = dice(c, 0, 3);
    for (int side = 0; side < 2; ++side) {
        i32 z = free_from + (side ? 0 : 6);
        for (int k = 0; k < 2; ++k) {
            const int which = (first + side * 2 + k) & 3;
            const Size s = house_size(TRADES[which].kind, (u32)dice(c, 0, 1 << 20));
            /* the way to its door is as wide as a cart, or it stands further down the yard */
            const i32 gap = side ? yard.w - s.d - (keep_x - CURTAIN + keep_w) : keep_x - CURTAIN - s.d;
            if (gap < 10) z = PG_MAX(z, keep_z - CURTAIN + keep_d + 4);
            if (z + s.w > room) continue;
            yard_house(&yard, s, TRADES[which].build, z, side ? 1 : 3);
            z += s.w + 10;
        }
    }
    const Cut well = cut_part(&yard, yard.w / 2 + 18, 0, yard.d - 52, 15, 15, 0);
    {
        const u32 spots = c->shop->spot_count;
        build_well(&well);
        if (c->shop->spot_count > spots) c->shop->spot_count--, c->shop->spots[spots] = c->shop->spots[spots + 1];
    }
    const Cut k = cut_part(&ward, keep_x, 0, keep_z, keep_w, keep_d, 0);
    keep(&k, roof);

    /* corner towers over the ends of the curtains */
    for (int n = 0; n < 4; ++n) {
        const int sx = n & 1 ? -1 : 1, sz = n & 2 ? -1 : 1;
        const bool tall = n == 0 || chance(c, 40);
        const i32 radius = dice(c, 17, 21);
        Tower t = { sx > 0 ? CURTAIN / 2 : in - 1 - CURTAIN / 2, sz > 0 ? CURTAIN / 2 : in - 1 - CURTAIN / 2, radius, 5,
                    tall ? dice(c, 4, 5) : 3, sx, sz, tall || chance(c, 30) ? TOP_CONE : TOP_BATTLEMENT,
                    chance(c, 25) ? BLOCK_THATCH_OLD : roof };
        tower(&ward, &t);
        tower_door(&ward, &t, sx, 0, 0, WALK, radius + 3);
        tower_door(&ward, &t, 0, sz, 0, WALK, radius + 3);
        tower_door(&ward, &t, sx, 0, sz * (CURTAIN / 2 + 5), 0, radius + 2);
        spot(&ward, SPOT_GUARD, t.x + sx * 4, WALK, t.z + sz * 4, sz > 0 ? 0 : 2);
    }

    /* the gate, between two round towers */
    const Cut gate = cut_part(&ward, in / 2 - 28, 0, in - 26, 56, 34, 0);
    gatehouse(&gate, 18, WALK, true);
    const int lopsided = dice(c, -1, 1);   /* one was built higher, or neither */
    for (int side = -1; side <= 1; side += 2) {
        Tower t = { in / 2 + side * 27, in + 6, 12, 4, 3 + (side == lopsided), -side, -1, TOP_CONE, roof };
        tower(&ward, &t);
        tower_door(&ward, &t, 0, -1, side * -2, WALK, 15);
    }
    spot(&ward, SPOT_GUARD, in / 2 - 7, -1, in + 10, 0);
    spot(&ward, SPOT_GUARD, in / 2 + 6, -1, in + 10, 0);
    box(&ward, in / 2 - 10, -1, in - 26, in / 2 + 10, 0, in + m - 2, BLOCK_COBBLE);
}
