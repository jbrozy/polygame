/* settlements.c - villages and towns: what stands where along their roads.
 *
 * Everything follows the land. A house stands at the height its door meets
 * the ground (add_building), the ground is levelled only under its own walls
 * (plots.c), and a town's wall climbs and falls with the hill it runs over.
 * Buildings are made of the land's own blocks (buildings.h), so they only
 * turn by quarters; the lanes between them bend with the roads. */
#include "sites_internal.h"
#include "world.h"
#include "world_noise.h"

#include <stdlib.h>

/* ------------------------------------------------------------------- names */

bool world_settlement_deserted(const Site *s)
{
    return site_is_settlement(s) && (s->layout_seed >> 24) < 70;
}

void world_settlement_name(const Site *s, char *out, u32 size)
{
    static const char *DE_HEAD[] = { "Grau", "Dunkel", "Schwarz", "Moor", "Nebel", "Eschen", "Raben", "Hagen",
                                     "Wolfs", "Kalt", "Tann", "Asch", "Bitter", "Erlen", "Eulen", "Toten" };
    static const char *DE_TAIL[] = { "weiler", "bach", "dorf", "heim", "au", "stein", "feld", "rode",
                                     "brunn", "hausen", "furt", "wald" };
    static const char *FR_HEAD[] = { "Mont", "Val", "Roche", "Bois", "Ombre", "Fosse", "Gris", "Font",
                                     "Clair", "Morne", "Saint-Morv", "Saint-Aub" };
    static const char *FR_TAIL[] = { "aux", "mont", "ville", "court", "fontaine", "noir", "-sur-Brume", "lieu",
                                     "ac", "erre" };
    if (!out || size == 0) return;
    u32 h = s->layout_seed * 0x9E3779B1u;
    h ^= h >> 15;
    const char *a, *b;
    if (h & 1u) { a = DE_HEAD[(h >> 1) % 16u]; b = DE_TAIL[(h >> 5) % 12u]; }
    else        { a = FR_HEAD[(h >> 1) % 12u]; b = FR_TAIL[(h >> 5) % 10u]; }
    u32 n = 0;
    for (const char *p = a; *p && n + 1 < size; ++p) out[n++] = *p;
    for (const char *p = b; *p && n + 1 < size; ++p) out[n++] = *p;
    out[n] = 0;
}

/* ------------------------------------------------------------------- plots */

/* A footprint already taken, for overlap tests. */
typedef struct Foot { fx x, z; Angle yaw; fx hl, hw; } Foot;

typedef struct Settler {
    Builder *b;
    bool     deserted;
    fx       limit;          /* nothing reaches past this from the centre: */
    bool     square;         /* measured to the walls of a town, or round about a village */
    Foot     feet[SITE_MAX_PIECES + 2 * SITE_MAX_BUILDINGS];
    u32      foot_count;
} Settler;

static fx projected(const Foot *f, fx ax, fx az)
{
    fx sn = fx_sin(f->yaw), cs = fx_cos(f->yaw);
    return fx_mul(f->hl, fx_abs(fx_mul(sn, ax) + fx_mul(cs, az))) + fx_mul(f->hw, fx_abs(fx_mul(cs, ax) - fx_mul(sn, az)));
}

/* Separating axis test of two turned boxes, with a gap kept between them. */
static bool feet_overlap(const Foot *a, const Foot *c, fx gap)
{
    fx dx = c->x - a->x, dz = c->z - a->z;
    fx reach = a->hl + a->hw + c->hl + c->hw + gap;
    if (fx_abs(dx) > reach || fx_abs(dz) > reach) return false;
    const Foot *both[2] = { a, c };
    for (int k = 0; k < 2; ++k) {
        fx sn = fx_sin(both[k]->yaw), cs = fx_cos(both[k]->yaw);
        fx axes[2][2] = { { sn, cs }, { cs, -sn } };
        for (int i = 0; i < 2; ++i) {
            fx d = fx_abs(fx_mul(dx, axes[i][0]) + fx_mul(dz, axes[i][1]));
            if (d > projected(a, axes[i][0], axes[i][1]) + projected(c, axes[i][0], axes[i][1]) + gap) return false;
        }
    }
    return true;
}

/* A box well clear of every road: sampled every metre, edges included. */
static bool box_clear_of_roads(const Builder *b, const Foot *f, fx margin)
{
    const fx sn = fx_sin(f->yaw), cs = fx_cos(f->yaw);
    const i32 na = fx_to_int(2 * f->hl) + 1, ns = fx_to_int(2 * f->hw) + 1;
    const fx need = ROAD_HALF_WIDTH + margin, far = need + f->hl + f->hw + M(1);   /* a metre for the road's bends */
    for (u32 r = 0; r < b->road_count; ++r) {
        if (road_segment_distance_within(&b->roads[r], f->x, f->z, far) >= far) continue;
        for (i32 i = 0; i <= na; ++i) {
            const fx along = -f->hl + (fx)((i64)2 * f->hl * i / na);
            for (i32 j = 0; j <= ns; ++j) {
                const fx side = -f->hw + (fx)((i64)2 * f->hw * j / ns);
                const fx x = f->x + fx_mul(along, sn) + fx_mul(side, cs), z = f->z + fx_mul(along, cs) - fx_mul(side, sn);
                if (road_segment_distance_within(&b->roads[r], x, z, need) < need) return false;
            }
        }
    }
    return true;
}

#define LANE        DM(23)    /* between two buildings: room for the ground to change its height */
#define ALLEY       DM(13)    /* in a town they stand closer */
#define TOO_STEEP   DM(42)    /* rise across one house */

/* Inside the settlement, off its roads, dry, and clear of what is there. */
static bool fits(const Settler *st, const Foot *f, fx gap)
{
    const Builder *b = st->b;
    const fx dx = fx_abs(f->x - b->site->x), dz = fx_abs(f->z - b->site->z), reach = PG_MAX(f->hl, f->hw);
    if (st->square ? PG_MAX(dx + f->hw, dz + f->hl) > st->limit : v3fx_length_xz(v3fx(dx, 0, dz)) + reach > st->limit) return false;
    for (u32 i = 0; i < st->foot_count; ++i)
        if (feet_overlap(&st->feet[i], f, gap)) return false;
    if (!box_clear_of_roads(b, f, FX_HALF)) return false;
    if (world_river_distance(b->seed, f->x, f->z) < WORLD_RIVER_HALF_WIDTH + M(2) + reach) return false;
    return world_brook_distance(b->seed, f->x, f->z) >= WORLD_BROOK_OUTER + reach;   /* the brook runs past, not under */
}

static void take(Settler *st, Foot f) { if (st->foot_count < ARRAY_COUNT(st->feet)) st->feet[st->foot_count++] = f; }

/* Something small: a cart, a stall, a fence. */
static bool place_model(Settler *st, PieceKind kind, SettleModel m, fx x, fx z, Angle yaw)
{
    SiteLayout *out = st->b->out;
    const SettleModelSize *sz = settle_model_size(m);
    const Foot f = { x, z, yaw, sz->depth / 2, sz->width / 2 };
    if (out->piece_count >= SITE_MAX_PIECES || !fits(st, &f, DM(6))) return false;
    take(st, f);
    out->pieces[out->piece_count++] = (SitePiece){ (u8)kind, yaw, x, z, f.hl, f.hw, 0, sz->height, (u8)m };
    return true;
}

static void place_grave(Settler *st, fx x, fx z, Angle yaw, fx height)
{
    SiteLayout *out = st->b->out;
    const Foot f = { x, z, yaw, DM(1), DM(4) };
    if (out->piece_count >= SITE_MAX_PIECES || !fits(st, &f, DM(3))) return;
    take(st, f);
    out->pieces[out->piece_count++] = (SitePiece){ (u8)PIECE_GRAVE, yaw, x, z, f.hl, f.hw, 0, height, 0 };
}

/* How a house of this settlement has fared. */
static Building house_plan(Settler *st, BuildingKind kind, u8 turn)
{
    Builder *b = st->b;
    Building p = { .kind = (u8)kind, .turn = turn };
    p.seed = rng_next(&b->rng);
    const i32 fate = rng_range(&b->rng, 0, 99), wear = rng_range(&b->rng, 0, 50);
    if (st->deserted) p.decay = (u8)(fate < 30 ? 120 + wear : 45 + wear);
    else if (kind == BUILD_COTTAGE && fate < 8) p.decay = (u8)(110 + wear);   /* burnt, and nobody came back */
    p.lit = p.decay == 0 && fate < 85;
    building_measure(&p, 0);
    return p;
}

static Foot foot_of(const Building *p, fx x, fx z)
{
    return (Foot){ x, z, 0, building_size_z(p) * WORLD_BLOCK / 2, building_size_x(p) * WORLD_BLOCK / 2 };
}

static void front_of(u8 turn, fx *x, fx *z)
{
    static const i8 X[4] = { 0, 1, 0, -1 }, Z[4] = { 1, 0, -1, 0 };
    *x = X[turn & 3];
    *z = Z[turn & 3];
}

/* The building p with its middle at (x, z), if the place will have it. */
/* The ground runs from a house back to the land: would that put a step into
 * the road beside it? */
static bool lifts_road(const Builder *b, const Foot *f, fx level)
{
    const fx hw = f->hw + M(2), hl = f->hl + M(2);
    for (i32 k = 0; k < 20; ++k) {
        const i32 along = 2 * (k / 4) - 4;   /* -4 .. 4 quarters of a side */
        const fx s = k & 1 ? FX_ONE : -FX_ONE;
        const fx x = f->x + (k & 2 ? fx_mul(hw, s) : hw * along / 4), z = f->z + (k & 2 ? hl * along / 4 : fx_mul(hl, s));
        fx road = M(4);
        for (u32 r = 0; r < b->road_count; ++r) road = PG_MIN(road, road_segment_distance_within(&b->roads[r], x, z, M(4)));
        if (road < ROAD_HALF_WIDTH + DM(5) && fx_abs(world_height_unbuilt(b->seed, x, z) - level) > DM(10)) return true;
    }
    return false;
}

static bool place_building(Settler *st, const Building *p, fx x, fx z)
{
    Builder *b = st->b;
    const Foot f = foot_of(p, x, z);
    fx ox, oz;
    front_of(p->turn, &ox, &oz);
    /* the doorstep stays free: whoever leaves the house gets away from it */
    const Foot step = { x + ox * (f.hw + DM(9)), z + oz * (f.hl + DM(9)), 0, DM(8), DM(8) };
    if (!fits(st, &f, st->square ? ALLEY : LANE)) return false;
    for (u32 i = 0; i < st->foot_count; ++i)
        if (feet_overlap(&st->feet[i], &step, 0)) return false;
    fx lo = M(1000), hi = -M(1000);
    for (int k = 0; k < 4; ++k) {
        fx h = world_height_unbuilt(b->seed, x + (k & 1 ? f.hw : -f.hw), z + (k & 2 ? f.hl : -f.hl));
        lo = PG_MIN(lo, h);
        hi = PG_MAX(hi, h);
    }
    if (hi - lo > TOO_STEEP) return false;
    if (lifts_road(b, &f, world_height_unbuilt(b->seed, x + ox * f.hw, z + oz * f.hl))) return false;
    if (!add_building(b, *p, x, z, x + ox * f.hw, z + oz * f.hl)) return false;
    take(st, f);
    take(st, step);
    return true;
}

/* ----------------------------------------------------------------- streets */

/* A street: a road leaving the crossroads, walked in metres from it. */
typedef struct Street { const RoadSegment *road; bool from_a; fx len; Angle out; } Street;

static void street_point(const Street *s, fx metres, fx *x, fx *z)
{
    metres = PG_CLAMP(metres, 0, s->len);
    road_segment_point(s->road, s->len, s->from_a ? metres : s->len - metres, x, z);
}

/* Where the street is at 'metres', which way it runs there (outward), and the
 * normal to one side (side = +1 or -1). */
static void street_frame(const Street *s, fx metres, int side, fx *x, fx *z, fx *tx, fx *tz, fx *nx, fx *nz)
{
    fx x2, z2;
    street_point(s, metres, x, z);
    street_point(s, metres + M(1), &x2, &z2);
    Vec3fx t = v3fx_normalize_xz(v3fx(x2 - *x, 0, z2 - *z));
    *tx = t.x;
    *tz = t.z;
    *nx = side * -t.z;
    *nz = side * t.x;
}

static u32 find_streets(const Builder *b, Street *out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < b->road_count && n < max; ++i) {
        const RoadSegment *r = &b->roads[i];
        bool a = r->ax == b->site->x && r->az == b->site->z, c = r->bx == b->site->x && r->bz == b->site->z;
        if (!a && !c) continue;
        fx len = fx_length(r->ax, r->az, r->bx, r->bz);
        if (len < M(8)) continue;
        out[n] = (Street){ r, a, len, 0 };
        fx x, z;
        street_point(&out[n], M(10), &x, &z);
        out[n].out = angle_from_xz(x - b->site->x, z - b->site->z);
        n++;
    }
    /* sort by direction, so the gaps between them can be found */
    for (u32 i = 1; i < n; ++i)
        for (u32 j = i; j > 0 && out[j].out < out[j - 1].out; --j) { Street t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
    return n;
}

/* Streets that go on beyond a bridge: walked from its far end, for houses only. */
static u32 find_far_streets(const Builder *b, fx limit, Street *out, u32 max)
{
    const fx sx = b->site->x, sz = b->site->z;
    u32 n = 0;
    for (u32 i = 0; i < b->road_count; ++i) {
        const RoadSegment *bridge = &b->roads[i];
        if (!bridge->bridge) continue;
        const bool a_is_far = fx_length(sx, sz, bridge->ax, bridge->az) > fx_length(sx, sz, bridge->bx, bridge->bz);
        const fx x = a_is_far ? bridge->ax : bridge->bx, z = a_is_far ? bridge->az : bridge->bz;
        if (fx_length(sx, sz, x, z) >= limit) continue;
        for (u32 k = 0; k < b->road_count && n < max; ++k) {
            const RoadSegment *r = &b->roads[k];
            const bool from_a = r->ax == x && r->az == z, from_b = r->bx == x && r->bz == z;
            const fx len = fx_length(r->ax, r->az, r->bx, r->bz);
            if (k != i && (from_a || from_b) && len >= M(8)) out[n++] = (Street){ r, from_a, len, 0 };
        }
    }
    return n;
}

/* The middle of the widest (rank 0) or second widest (rank 1) gap between streets. */
static Angle street_gap(const Street *st, u32 n, int rank)
{
    if (n == 0) return 0;
    u32 best = 0, second = 0, wb = 0, ws = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 w = (u16)(st[(i + 1) % n].out - st[i].out);
        if (n == 1) w = ANGLE_FULL_TURN;
        if (w > wb) { ws = wb; second = best; wb = w; best = i; }
        else if (w > ws) { ws = w; second = i; }
    }
    u32 i = rank == 0 || n == 1 ? best : second;
    u32 w = rank == 0 || n == 1 ? wb : ws;
    return (Angle)(st[i].out + w / 2);
}

static void at_angle(const Site *s, Angle a, fx dist, fx *x, fx *z)
{
    *x = s->x + fx_mul(dist, fx_sin(a));
    *z = s->z + fx_mul(dist, fx_cos(a));
}

/* Beside a street, 'metres' from the crossroads: where p stands with its
 * front to the road and 'setback' of ground before it. */
static void beside_street(const Street *s, fx metres, int side, fx setback, Building *p, fx *x, fx *z)
{
    fx px, pz, tx, tz, nx, nz;
    street_frame(s, metres, side, &px, &pz, &tx, &tz, &nx, &nz);
    p->turn = facing_turn(-nx, -nz);
    const Foot f = foot_of(p, 0, 0);
    const fx off = ROAD_HALF_WIDTH + setback + fx_mul(f.hw, fx_abs(nx)) + fx_mul(f.hl, fx_abs(nz));
    *x = px + fx_mul(nx, off);
    *z = pz + fx_mul(nz, off);
}

/* What everybody needs: the first free place by a street, near the middle. */
static bool settle(Settler *st, const Street *streets, u32 n, BuildingKind kind)
{
    if (n == 0) return false;
    Builder *b = st->b;
    Building p = house_plan(st, kind, 0);
    const u32 first = (u32)rng_range(&b->rng, 0, (i32)(2 * n) - 1);
    for (fx metres = M(9); metres < st->limit; metres += M(3))
        for (u32 k = 0; k < 2 * n; ++k) {
            const u32 at = (first + k) % (2 * n);
            const Street *s = &streets[at / 2];
            if (metres > s->len) continue;
            fx x, z;
            beside_street(s, metres, at & 1 ? 1 : -1, DM(12), &p, &x, &z);
            if (place_building(st, &p, x, z)) return true;
        }
    return false;
}

/* Something in front of a house: barrels, crates, hay or a cart. */
static void leave_about(Settler *st, const Building *p, fx x, fx z, i32 pick)
{
    static const SettleModel THINGS[4] = { SM_BARRELS, SM_CRATES, SM_HAY, SM_CART };
    const SettleModel m = THINGS[pick & 3];
    const PieceKind k = m == SM_HAY ? PIECE_CLUTTER : m == SM_BARRELS ? PIECE_POST : PIECE_BUILDING;
    const Foot f = foot_of(p, x, z);
    const SettleModelSize *sz = settle_model_size(m);
    fx ox, oz;
    front_of(p->turn, &ox, &oz);
    const fx out = (p->turn & 1 ? f.hw : f.hl) - DM(2), along = (p->turn & 1 ? f.hl : f.hw) + DM(8) + PG_MAX(sz->width, sz->depth) / 2;
    const fx side = pick & 4 ? along : -along;
    place_model(st, k, m, x + ox * out + oz * side, z + oz * out + ox * side, (Angle)(pick * 911));
}

/* Nothing is built onto a bridge or the ramps up to it. */
static void keep_bridges_clear(Settler *st)
{
    for (u32 i = 0; i < st->b->road_count; ++i) {
        const RoadSegment *r = &st->b->roads[i];
        const fx dx = fx_abs(r->bx - r->ax), dz = fx_abs(r->bz - r->az), ramp = M(5);
        if (r->bridge) take(st, (Foot){ r->ax / 2 + r->bx / 2, r->az / 2 + r->bz / 2, dx > dz ? ANGLE_QUARTER : 0, PG_MAX(dx, dz) / 2 + ramp, M(5) });
    }
}

/* Houses along one side of a street. */
static void street_houses(Settler *st, const Street *s, int side, bool town)
{
    Builder *b = st->b;
    fx metres = M(7) + roll(b, 0, M(3));
    while (metres < st->limit && metres < s->len) {
        const i32 pick = rng_range(&b->rng, 0, 99), extra = rng_range(&b->rng, 0, 99);
        const fx setback = roll(b, DM(8), DM(30)), gap = roll(b, DM(24), DM(60));
        const BuildingKind kind = town ? (pick < 78 ? BUILD_TOWNHOUSE : BUILD_COTTAGE)
                                       : (pick < 60 ? BUILD_COTTAGE : pick < 85 ? BUILD_FARMHOUSE : BUILD_BARN);
        Building p = house_plan(st, kind, 0);
        fx x, z;
        beside_street(s, metres, side, setback, &p, &x, &z);
        if (!place_building(st, &p, x, z)) {   /* a smaller one may still stand here */
            p = house_plan(st, BUILD_COTTAGE, 0);
            beside_street(s, metres, side, setback, &p, &x, &z);
            if (!place_building(st, &p, x, z)) { metres += M(3); continue; }
        }
        if (extra < 45) leave_about(st, &p, x, z, extra);
        metres += building_size_x(&p) * WORLD_BLOCK / 2 + building_size_z(&p) * WORLD_BLOCK / 2 + gap;
    }
}

/* A chapel facing the crossroads, its graveyard behind it. */
static void chapel(Settler *st, Angle dir, fx dist)
{
    Builder *b = st->b;
    const fx sn = fx_sin(dir), cs = fx_cos(dir);
    const Building p = house_plan(st, BUILD_CHAPEL, facing_turn(-sn, -cs));
    const i32 graves = rng_range(&b->rng, 4, 9);
    fx x, z, ox, oz;
    bool placed = false;
    for (int k = 0; k < 6 && !placed; ++k) {
        at_angle(b->site, (Angle)(dir + (k & 1 ? 2600 : -2600) * (k / 2)), dist + (k / 2) * M(3), &x, &z);
        placed = place_building(st, &p, x, z);
    }
    if (!placed) return;
    front_of(p.turn, &ox, &oz);
    for (i32 i = 0; i < graves; ++i) {
        const fx side = roll(b, -M(5), M(5)), behind = p.depth * WORLD_BLOCK / 2 + roll(b, DM(10), DM(40));
        const Angle lean = (Angle)(angle_from_xz(FX_INT(ox), FX_INT(oz)) + rng_range(&b->rng, -2000, 2000));
        const fx height = roll(b, DM(6), DM(12));
        place_grave(st, x - ox * behind + oz * side, z - oz * behind + ox * side, lean, height);
    }
}

static void lantern(Settler *st, fx x, fx z)
{
    place_model(st, PIECE_POST, SM_LANTERN, x, z, (Angle)(x ^ z));
}

/* ----------------------------------------------------------------- village */

static void build_village(Settler *st)
{
    Builder *b = st->b;
    Street streets[8];
    const u32 n = find_streets(b, streets, 8);
    st->limit = b->site->radius - M(1);

    /* the well on the green in the widest gap by the crossroads, lanterns beside it */
    const Angle gap = street_gap(streets, n, 0);
    const Building well = house_plan(st, BUILD_WELL, facing_turn(-fx_sin(gap), -fx_cos(gap)));
    fx x, z;
    for (fx d = M(6); d < M(12); d += M(1)) {
        at_angle(b->site, gap, d, &x, &z);
        if (place_building(st, &well, x, z)) break;
    }
    if (!st->deserted)
        for (int side = -1; side <= 1; side += 2) { at_angle(b->site, (Angle)(gap + side * 6000), M(8), &x, &z); lantern(st, x, z); }

    if (rng_range(&b->rng, 0, 99) < 60) chapel(st, street_gap(streets, n, 1), M(20));
    static const struct { BuildingKind kind; i32 percent; } TRADES[4] = {
        { BUILD_TAVERN, 75 }, { BUILD_LIBRARY, 45 }, { BUILD_SMITHY, 65 }, { BUILD_BARN, 60 },
    };
    for (int k = 0; k < 4; ++k) {
        const bool here = rng_range(&b->rng, 0, 99) < TRADES[k].percent;
        if (here) settle(st, streets, n, TRADES[k].kind);
    }
    for (u32 i = 0; i < n; ++i)
        for (int side = 1; side >= -1; side -= 2) street_houses(st, &streets[i], side, false);
    Street beyond[8];
    const u32 far_streets = find_far_streets(b, st->limit, beyond, 8);
    for (u32 i = 0; i < far_streets; ++i)
        for (int side = 1; side >= -1; side -= 2) street_houses(st, &beyond[i], side, false);
    /* no village lives without a field; the forest takes a deserted one back */
    const i32 fields = st->deserted ? 0 : rng_range(&b->rng, 1, 2);
    for (i32 k = 0, placed = 0; k < 120 && placed < fields; ++k) {
        const Angle a = (Angle)rng_range(&b->rng, 0, 65535);
        const fx d = roll(b, M(16), st->limit - M(5));
        at_angle(b->site, a, d, &x, &z);
        const Building field = house_plan(st, BUILD_FIELD, facing_turn(-fx_sin(a), -fx_cos(a)));
        if (place_building(st, &field, x, z)) ++placed;
    }

    /* a crooked fence round the village, scarecrows at its edge */
    const Angle fence = (Angle)rng_range(&b->rng, 0, 65535);
    for (i32 k = 0; k < 40; ++k) {
        const Angle a = (Angle)(fence + k * 700);
        const i32 fallen = rng_range(&b->rng, 0, 99);
        at_angle(b->site, a, b->site->radius - M(2), &x, &z);
        if (fallen >= (st->deserted ? 55 : 22)) place_model(st, PIECE_BUILDING, SM_FENCE, x, z, (Angle)(a + ANGLE_QUARTER));
    }
    const i32 crows = rng_range(&b->rng, 1, 3);
    for (i32 i = 0; i < crows; ++i) {
        const Angle a = (Angle)rng_range(&b->rng, 0, 65535);
        at_angle(b->site, a, b->site->radius - roll(b, M(4), M(8)), &x, &z);
        place_model(st, PIECE_CLUTTER, SM_SCARECROW, x, z, (Angle)(a + ANGLE_FULL_TURN / 2));
    }
}

/* -------------------------------------------------------------------- town */

/* The wall's middle line, and what stands on it, in blocks. */
#define TOWN_HALF_BLOCKS (fx_to_int(TOWN_HALF) * WORLD_BLOCKS_PER_METRE)
#define TOWER_REACH 13    /* a wall ends this far from the middle of a tower ... */
#define GATE_REACH  30    /* ... and of a gate */
#define WALL_LENGTH 40

static i32 land_blocks(const Builder *b, fx x, fx z)   /* the land's top at a point */
{
    return (world_height_unbuilt(b->seed, x, z) + WORLD_BLOCK / 2) >> (FX_SHIFT - 2);
}

/* A run of wall along one side, between two things that stand already. Its
 * joints lie on the land, as far as people can still walk up its top. */
static void wall_run(Settler *st, u8 turn, i32 from, i32 to, i32 from_y, i32 to_y)
{
    enum { MOST = 8 };
    Builder *b = st->b;
    if (to - from < 4) return;
    fx ox, oz;
    front_of(turn, &ox, &oz);
    const i32 n = PG_CLAMP((to - from + WALL_LENGTH - 1) / WALL_LENGTH, 1, MOST);
    i32 at[MOST + 1], y[MOST + 1];
    #define ALONG_X(s) (b->site->x + ox * TOWN_HALF + oz * (s) * WORLD_BLOCK)
    #define ALONG_Z(s) (b->site->z + oz * TOWN_HALF - ox * (s) * WORLD_BLOCK)
    for (i32 i = 0; i <= n; ++i) {
        at[i] = from + (to - from) * i / n;
        y[i] = land_blocks(b, ALONG_X(at[i]), ALONG_Z(at[i])) + 1;
    }
    y[0] = from_y;
    y[n] = to_y;
    for (i32 i = 1; i < n; ++i) { i32 most = (at[i] - at[i - 1]) / 2; y[i] = PG_CLAMP(y[i], y[i - 1] - most, y[i - 1] + most); }
    for (i32 i = n - 1; i > 0; --i) { i32 most = (at[i + 1] - at[i]) / 2; y[i] = PG_CLAMP(y[i], y[i + 1] - most, y[i + 1] + most); }
    for (i32 i = 0; i < n; ++i) {
        Building p = { .kind = BUILD_TOWN_WALL, .turn = turn, .climb = (i16)(y[i + 1] - y[i]) };
        p.seed = rng_next(&b->rng);
        const i32 fate = rng_range(&b->rng, 0, 99), wear = rng_range(&b->rng, 0, 50);
        p.decay = (u8)(st->deserted ? (fate < 25 ? 150 + wear : 40 + wear) : fate < 8 ? 70 + wear : 0);
        building_measure(&p, at[i + 1] - at[i]);
        /* the frame lies 5.5 blocks deep over the middle line, and starts at the left end */
        const i32 mid2 = at[i] + at[i + 1];
        const fx x = b->site->x + ox * TOWN_HALF + oz * mid2 * WORLD_BLOCK / 2, z = b->site->z + oz * TOWN_HALF - ox * mid2 * WORLD_BLOCK / 2;
        if (world_river_distance(b->seed, x, z) < WORLD_RIVER_HALF_WIDTH + M(5)) continue;
        if (world_brook_distance(b->seed, x, z) < WORLD_BROOK_OUTER + M(4)) continue;
        Building *w = add_building(b, p, x, z, x, z);
        if (w) w->y = PG_MIN(y[i], y[i + 1]);
    }
    #undef ALONG_X
    #undef ALONG_Z
}

static i32 stand_on_wall(Settler *st, BuildingKind kind, u8 turn, fx x, fx z)
{
    Building p = house_plan(st, kind, turn);
    p.lit = !st->deserted;
    if (!st->deserted) p.decay = 0;
    const Building *w = add_building(st->b, p, x, z, x, z);
    take(st, foot_of(&p, x, z));
    return w ? w->y : 0;
}

/* Towers on the corners, a gate in every side where its road comes in
 * (town_gate), and walls between them. */
static void town_walls(Settler *st)
{
    const Site *s = st->b->site;
    i32 tower_y[4], gate_y[4], gate_at[4];
    fx ox, oz;
    for (u8 k = 0; k < 4; ++k) {   /* the corner to the right of side k */
        front_of(k, &ox, &oz);
        tower_y[k] = stand_on_wall(st, BUILD_TOWN_TOWER, k, s->x + (ox + oz) * TOWN_HALF, s->z + (oz - ox) * TOWN_HALF);
    }
    for (u8 k = 0; k < 4; ++k) {
        fx x, z;
        town_gate(st->b->seed, s->cell_x, s->cell_z, k, 0, &x, &z);
        front_of(k, &ox, &oz);
        gate_at[k] = ((x - s->x) * oz - (z - s->z) * ox) / WORLD_BLOCK;
        gate_y[k] = stand_on_wall(st, BUILD_TOWN_GATE, k, x, z);
    }
    for (u8 k = 0; k < 4; ++k) {
        const i32 end = TOWN_HALF_BLOCKS - TOWER_REACH;
        wall_run(st, k, -end, gate_at[k] - GATE_REACH, tower_y[(k + 3) & 3], gate_y[k]);
        wall_run(st, k, gate_at[k] + GATE_REACH, end, gate_y[k], tower_y[k]);
    }
}

static void build_town(Settler *st)
{
    Builder *b = st->b;
    const Site *s = b->site;
    Street streets[8];
    const u32 n = find_streets(b, streets, 8);
    town_walls(st);
    st->square = true;
    st->limit = TOWN_HALF - DM(45);   /* a lane runs round behind the wall */

    /* the market in the widest gap: a well, stalls around it, a gallows */
    const Angle gap = street_gap(streets, n, 0);
    fx mx = s->x, mz = s->z;
    const Building well = house_plan(st, BUILD_WELL, facing_turn(-fx_sin(gap), -fx_cos(gap)));
    for (fx d = M(13); d < M(20); d += M(1)) {
        at_angle(s, gap, d, &mx, &mz);
        if (place_building(st, &well, mx, mz)) break;
    }
    for (int i = 0; i < 6; ++i) {
        const Angle a = (Angle)(gap + i * (ANGLE_FULL_TURN / 6) + ANGLE_FULL_TURN / 12);
        const bool keep = rng_range(&b->rng, 0, 99) < (st->deserted ? 35 : 80);
        if (keep) place_model(st, PIECE_BUILDING, SM_STALL, mx + fx_mul(DM(58), fx_sin(a)), mz + fx_mul(DM(58), fx_cos(a)), (Angle)(a + ANGLE_FULL_TURN / 2));
    }
    for (int i = 0; i < 4 && !st->deserted; ++i) {
        const Angle a = (Angle)(gap + i * ANGLE_QUARTER);
        lantern(st, mx + fx_mul(M(7), fx_sin(a)), mz + fx_mul(M(7), fx_cos(a)));
    }
    fx gx, gz;
    at_angle(s, (Angle)(gap + 3000), M(23), &gx, &gz);
    place_model(st, PIECE_BUILDING, SM_GALLOWS, gx, gz, (Angle)(gap + ANGLE_QUARTER));

    settle(st, streets, n, BUILD_LIBRARY);
    chapel(st, street_gap(streets, n, 1), M(20));
    settle(st, streets, n, BUILD_TAVERN);
    settle(st, streets, n, BUILD_SMITHY);

    take(st, (Foot){ mx, mz, 0, M(8), M(8) });   /* the market stays open */
    for (u32 i = 0; i < n; ++i)
        for (int side = 1; side >= -1; side -= 2) street_houses(st, &streets[i], side, true);
    Street beyond[8];
    const u32 far_streets = find_far_streets(b, st->limit, beyond, 8);
    for (u32 i = 0; i < far_streets; ++i)
        for (int side = 1; side >= -1; side -= 2) street_houses(st, &beyond[i], side, true);

    /* the lanes behind: wherever a house still fits, one stands */
    for (fx dz = -st->limit; dz < st->limit; dz += DM(25)) {
        fx along = -st->limit + roll(b, 0, M(3));
        while (along < st->limit) {
            const i32 pick = rng_range(&b->rng, 0, 99), way = rng_range(&b->rng, 0, 3);
            const u8 turn = way ? facing_turn(-along, -dz) : (u8)rng_range(&b->rng, 0, 3);
            const Building p = house_plan(st, pick < 80 ? BUILD_TOWNHOUSE : BUILD_COTTAGE, turn);
            along += place_building(st, &p, s->x + along, s->z + dz) ? building_size_x(&p) * WORLD_BLOCK : DM(25);
        }
    }
}

void build_settlement(Builder *b)
{
    Settler *st = calloc(1, sizeof *st);   /* too big for the stack of a worker */
    if (!st) return;
    st->b = b;
    st->deserted = world_settlement_deserted(b->site);
    keep_bridges_clear(st);
    if (b->site->kind == SITE_TOWN) build_town(st);
    else build_village(st);
    free(st);
}
