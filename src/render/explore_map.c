#include "explore_map.h"
#include "../ui/coop_ui.h"
#include "../sim/party.h"
#include "ladder_render.h"
#include "scar_render.h"
#include "vfx.h"
#include "../world/world.h"
#include "../world/sites.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <raylib.h>
#include <raymath.h>

/* Seen cells live in square tiles of 64 x 64 cells (512 m), found by a
 * linear scan: a run that walks further than the tiles hold simply stops
 * adding to the map. */
#define TILE_CELLS  64
#define TILE_SHIFT  6
#define MAX_TILES   64
#define REVEAL_CELLS (EXPLORE_REVEAL_METRES / EXPLORE_CELL_METRES)

typedef struct MapTile {
    i32   tx, tz;
    u64   seen[TILE_CELLS];                    /* bit x of row z */
    Color color[TILE_CELLS * TILE_CELLS];
} MapTile;

struct ExploreMap {
    u64     seed;
    u32     last_tick;
    i32     last_cx, last_cz;
    bool    has_last;
    float   zoom;            /* screen pixels per cell, before the UI scale */
    u32     tile_count;
    MapTile tiles[MAX_TILES];
};

static const Color MAP_UNSEEN = { 22, 19, 17, 255 };
static const Color MAP_GLADE  = { 92, 86, 60, 255 };
static const Color MAP_WOODS  = { 36, 54, 34, 255 };
static const Color MAP_INK    = { 225, 210, 170, 255 };
static const Color MAP_ROAD   = { 150, 124, 86, 255 };
static const Color MAP_STONE  = { 170, 164, 150, 255 };
static const Color MAP_CRYPT  = { 160, 60, 50, 255 };
static const Color MAP_CAVE   = { 150, 120, 200, 255 };
static const Color MAP_ROCK   = { 104, 100, 98, 255 };
static const Color MAP_SNOW   = { 190, 196, 206, 255 };
static const Color MAP_SETTLE = { 150, 112, 72, 255 };
static const Color MAP_RIVER  = { 44, 64, 74, 255 };
static const Color MAP_BANK   = { 76, 74, 66, 255 };
static const Color MAP_HUNT   = { 190, 145, 65, 255 };
static const Color MAP_PUZZLE = { 235, 214, 150, 255 };
static const Color MAP_ELITE  = { 190, 65, 50, 255 };

ExploreMap *explore_map_create(void)
{
    ExploreMap *m = calloc(1, sizeof *m);
    if (m) m->zoom = 3.0f;
    return m;
}

void explore_map_destroy(ExploreMap *m) { free(m); }

static void clear(ExploreMap *m, u64 seed)
{
    m->seed       = seed;
    m->tile_count = 0;
    m->has_last   = false;
}

static i32 cell_of(float metres) { return (i32)floorf(metres / (float)EXPLORE_CELL_METRES); }

static MapTile *find_tile(const ExploreMap *m, i32 tx, i32 tz)
{
    for (u32 i = 0; i < m->tile_count; ++i)
        if (m->tiles[i].tx == tx && m->tiles[i].tz == tz) return (MapTile *)&m->tiles[i];
    return NULL;
}

static MapTile *get_tile(ExploreMap *m, i32 tx, i32 tz)
{
    MapTile *t = find_tile(m, tx, tz);
    if (t || m->tile_count >= MAX_TILES) return t;
    t = &m->tiles[m->tile_count++];
    memset(t, 0, sizeof *t);
    t->tx = tx;
    t->tz = tz;
    return t;
}

/* What a cell looks like from above: glade or woods, lit by its height, and
 * stained by corruption. Computed once, when the cell is first seen. */
static Color cell_color(u64 seed, i32 cx, i32 cz)
{
    fx x = FX_INT(cx * EXPLORE_CELL_METRES + EXPLORE_CELL_METRES / 2);
    fx z = FX_INT(cz * EXPLORE_CELL_METRES + EXPLORE_CELL_METRES / 2);
    float density = (fx_to_float(world_forest_density(seed, x, z)) - 0.12f) / 0.83f;
    Color c = ColorLerp(MAP_GLADE, MAP_WOODS, Clamp(density * 1.4f - 0.2f, 0.0f, 1.0f));
    /* mountains fade to grey stone and pale tops; slopes away from the light are darker */
    float y = fx_to_float(world_height(seed, x, z));
    float across = fx_to_float(world_height(seed, x + FX_INT(EXPLORE_CELL_METRES), z + FX_INT(EXPLORE_CELL_METRES))) - y;
    c = ColorLerp(c, MAP_ROCK, Clamp((y - 30.0f) / 60.0f, 0.0f, 0.85f));
    c = ColorLerp(c, MAP_SNOW, Clamp((y - 115.0f) / 30.0f, 0.0f, 0.7f));
    float light = Clamp(0.85f + fminf(y, 6.0f) * 0.05f - across * 0.05f, 0.45f, 1.35f);
    c = (Color){ (u8)fminf(c.r * light, 255.0f), (u8)fminf(c.g * light, 255.0f), (u8)fminf(c.b * light, 255.0f), 255 };

    CorruptionSample cs = world_corruption(seed, x, z);
    if (cs.kind != CORRUPTION_NONE) {
        Color stain = ColorLerp(corruption_color((Corruption)cs.kind, false), corruption_color((Corruption)cs.kind, true), 0.45f);
        c = ColorLerp(c, stain, 0.35f + 0.55f * fx_to_float(cs.strength));
    }

    /* roads as pale tracks, sites as stone: castles big, crypts blood red */
    WorldEncounter hunt = world_encounter(seed, world_encounter_coord(x), world_encounter_coord(z));
    if (hunt.kind != WORLD_ENCOUNTER_NONE && v3fx_length_xz(v3fx(x - hunt.x, 0, z - hunt.z)) < hunt.radius)
        c = ColorLerp(c, hunt.kind == WORLD_ENCOUNTER_ELITE ? MAP_ELITE : hunt.kind == WORLD_ENCOUNTER_PUZZLE ? MAP_PUZZLE : MAP_HUNT, 0.72f);
    fx rd = world_river_distance(seed, x, z);
    if (rd < WORLD_RIVER_HALF_WIDTH) c = ColorLerp(c, MAP_RIVER, 0.88f);
    else if (rd < WORLD_RIVER_HALF_WIDTH + WORLD_BANK_WIDTH) c = ColorLerp(c, MAP_BANK, 0.45f);
    if (world_road_distance(seed, x, z) < FX_INT(EXPLORE_CELL_METRES) * 6 / 10) c = ColorLerp(c, MAP_ROAD, 0.8f);
    Site site = world_site(seed, world_site_cell(x), world_site_cell(z));
    if (site.kind != SITE_NONE && v3fx_length_xz(v3fx(x - site.x, 0, z - site.z)) < site.radius * 3 / 4)
        c = ColorLerp(c, site.kind == SITE_CRYPT ? MAP_CRYPT : site.kind == SITE_CAVE ? MAP_CAVE : site_is_settlement(&site) ? MAP_SETTLE : MAP_STONE, 0.75f);
    return c;
}

static void reveal_cell(ExploreMap *m, i32 cx, i32 cz)
{
    MapTile *t = get_tile(m, cx >> TILE_SHIFT, cz >> TILE_SHIFT);
    if (!t) return;
    i32 lx = cx & (TILE_CELLS - 1), lz = cz & (TILE_CELLS - 1);
    u64 bit = 1ull << lx;
    if (t->seen[lz] & bit) return;
    t->seen[lz] |= bit;
    t->color[lz * TILE_CELLS + lx] = cell_color(m->seed, cx, cz);
}

void explore_map_update(ExploreMap *m, const SimState *sim)
{
    if (sim->seed != m->seed || sim->tick < m->last_tick) clear(m, sim->seed);
    m->last_tick = sim->tick;
    if (sim->dungeon.active) return;   /* underground: nothing of the forest is seen */

    const Entity *p = sim_player(sim);
    i32 pcx = cell_of(fx_to_float(p->pos.x)), pcz = cell_of(fx_to_float(p->pos.z));
    if (m->has_last && pcx == m->last_cx && pcz == m->last_cz) return;  /* same cell: nothing new */
    m->has_last = true;
    m->last_cx  = pcx;
    m->last_cz  = pcz;

    for (i32 dz = -REVEAL_CELLS; dz <= REVEAL_CELLS; ++dz)
        for (i32 dx = -REVEAL_CELLS; dx <= REVEAL_CELLS; ++dx)
            if (dx * dx + dz * dz <= REVEAL_CELLS * REVEAL_CELLS) reveal_cell(m, pcx + dx, pcz + dz);
}

static const Color *seen_color(const ExploreMap *m, i32 cx, i32 cz)
{
    const MapTile *t = find_tile(m, cx >> TILE_SHIFT, cz >> TILE_SHIFT);
    if (!t) return NULL;
    i32 lx = cx & (TILE_CELLS - 1), lz = cz & (TILE_CELLS - 1);
    return (t->seen[lz] >> lx) & 1 ? &t->color[lz * TILE_CELLS + lx] : NULL;
}

bool explore_map_seen(const ExploreMap *m, float x, float z)
{
    return seen_color(m, cell_of(x), cell_of(z)) != NULL;
}

/* ------------------------------------------------------------------- draw */

/* Seen from above with the camera's "forward" at yaw 0 pointing up the
 * screen: +z is up and +x is to the left. */
static Vector2 to_screen(Vector2 centre, float px, float pz, float wx, float wz, float scale)
{
    return (Vector2){ centre.x - (wx - px) * scale, centre.y - (wz - pz) * scale };
}

typedef struct MapView { const ExploreMap *map; Vector2 centre; float px, pz, scale; } MapView;

static Vector2 scar_point(void *ctx, float x, float z, bool *seen)
{
    const MapView *view = ctx;
    *seen = explore_map_seen(view->map, x, z);
    return to_screen(view->centre, view->px, view->pz, x, z, view->scale);
}

static void draw_swatch(const UiArt *art, int x, int y, Color c, const char *label)
{
    int s = ui_scale();
    DrawRectangle(x, y + 2 * s, 8 * s, 8 * s, c);
    DrawRectangleLines(x, y + 2 * s, 8 * s, 8 * s, ColorAlpha(MAP_INK, 0.6f));
    ui_text(art, label, x + 12 * s, y, 1, MAP_INK);
}

void explore_map_draw(ExploreMap *m, const UiArt *art, const SimState *sim)
{
    int s = ui_scale();
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    m->zoom = Clamp(m->zoom + GetMouseWheelMove() * 0.5f, 1.0f, 8.0f);

    DrawRectangle(0, 0, sw, sh, ColorAlpha(BLACK, 0.6f));
    int pw = sw - 80 * s, ph = sh - 40 * s;
    int px0 = (sw - pw) / 2, py0 = (sh - ph) / 2;
    ui_npatch(art, UI_PANEL, 20, (Rectangle){ (float)px0, (float)py0, (float)pw, (float)ph });

    /* the parchment: inside the panel's frame, below the title */
    Rectangle area = { (float)(px0 + 16 * s), (float)(py0 + 34 * s), (float)(pw - 32 * s), (float)(ph - 62 * s) };
    DrawRectangleRec(area, MAP_UNSEEN);

    const Entity *p = sim_player(sim);
    float px = fx_to_float(p->pos.x), pz = fx_to_float(p->pos.z);
    float cell_px = m->zoom * (float)s;
    float scale = cell_px / (float)EXPLORE_CELL_METRES;   /* screen pixels per metre */
    Vector2 centre = { area.x + area.width * 0.5f, area.y + area.height * 0.5f };

    /* every cell that can show in the area, as world cells */
    i32 half_x = (i32)(area.width / cell_px) / 2 + 2, half_z = (i32)(area.height / cell_px) / 2 + 2;
    i32 pcx = cell_of(px), pcz = cell_of(pz);
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    for (i32 cz = pcz - half_z; cz <= pcz + half_z; ++cz) {
        for (i32 cx = pcx - half_x; cx <= pcx + half_x; ++cx) {
            const Color *c = seen_color(m, cx, cz);
            if (!c) continue;
            /* the cell's far corner in world space is its near corner on screen (x and z flip) */
            Vector2 at = to_screen(centre, px, pz, (float)((cx + 1) * EXPLORE_CELL_METRES),
                                   (float)((cz + 1) * EXPLORE_CELL_METRES), scale);
            DrawRectangle((int)floorf(at.x), (int)floorf(at.y), (int)ceilf(cell_px), (int)ceilf(cell_px), *c);
        }
    }

    scar_render_map(sim, scar_point, &(MapView){ m, centre, px, pz, scale }, scale);

    /* where the run began: the clearing */
    Vector2 home = to_screen(centre, px, pz, 0.0f, 0.0f, scale);
    if (explore_map_seen(m, 0.0f, 0.0f)) {
        DrawCircleLinesV(home, WORLD_SPAWN_CLEARING / (float)FX_ONE * scale, ColorAlpha(MAP_INK, 0.5f));
        DrawCircleV(home, 2.0f * (float)s, ColorAlpha(MAP_INK, 0.8f));
    }

    /* the next boss of the ladder waits here: the map knows it even unseen */
    if (sim->ladder_lair)
        ladder_render_map_marker(sim, to_screen(centre, px, pz, fx_to_float(sim->ladder_lair_x), fx_to_float(sim->ladder_lair_z), scale), area, s);

    /* the settlement nearest to the start is known from the beginning, those
     * whose people the mages have met stay on the map */
    static Site nearest;
    static u64 nearest_of;
    if (nearest_of != sim->world_seed) {
        nearest_of = sim->world_seed;
        if (!village_nearest_to_start(sim->world_seed, &nearest)) nearest = (Site){ 0 };
    }
    for (u32 k = 0; k <= VILLAGE_SLOTS; ++k) {
        const Site *site = k == 0 ? &nearest : &sim->villages.slot[k - 1].site;
        if (site->kind == SITE_NONE || (k > 0 && site->cell_x == nearest.cell_x && site->cell_z == nearest.cell_z)) continue;
        Vector2 at = to_screen(centre, px, pz, fx_to_float(site->x), fx_to_float(site->z), scale);
        float edge = 12.0f * (float)s, r = 4.0f * (float)s;
        if (k > 0 && !CheckCollisionPointRec(at, area)) continue;   /* only the first one is pinned to the rim */
        at.x = Clamp(at.x, area.x + edge, area.x + area.width - edge);
        at.y = Clamp(at.y, area.y + edge, area.y + area.height - edge);
        char name[40];
        world_settlement_name(site, name, sizeof name);
        DrawRectangleV((Vector2){ at.x - r, at.y }, (Vector2){ r * 2.0f, r * 1.4f }, MAP_INK);
        DrawTriangle((Vector2){ at.x, at.y - r * 1.2f }, (Vector2){ at.x - r * 1.5f, at.y }, (Vector2){ at.x + r * 1.5f, at.y }, MAP_INK);
        ui_text(art, name, (int)at.x - ui_text_width(art, name, 1) / 2, (int)(at.y + r * 2.0f), 1, MAP_INK);
    }

    /* companions, in their colours */
    for (u32 seat = 0; seat < sim->player_count; ++seat) {
        if (seat == sim->active_player) continue;
        Vec3fx at = sim_seat_entity(sim, seat)->pos;
        Vector2 dot = to_screen(centre, px, pz, fx_to_float(at.x), fx_to_float(at.z), scale);
        DrawCircleV(dot, 4.0f * (float)s, BLACK);
        DrawCircleV(dot, 3.0f * (float)s, coop_seat_color(seat));
    }

    /* the mage: an arrow pointing where they face */
    float yaw = angle_to_radians(p->yaw);
    Vector2 fwd = { -sinf(yaw), -cosf(yaw) }, side = { fwd.y, -fwd.x };
    float len = 7.0f * (float)s, wide = 4.0f * (float)s;
    Vector2 tip   = { centre.x + fwd.x * len, centre.y + fwd.y * len };
    Vector2 left  = { centre.x - fwd.x * len * 0.6f + side.x * wide, centre.y - fwd.y * len * 0.6f + side.y * wide };
    Vector2 right = { centre.x - fwd.x * len * 0.6f - side.x * wide, centre.y - fwd.y * len * 0.6f - side.y * wide };
    DrawCircleV(centre, 9.0f * (float)s, ColorAlpha((Color){ 120, 255, 140, 255 }, 0.15f));
    DrawTriangle(tip, right, left, (Color){ 120, 255, 140, 255 });   /* raylib culls one winding: */
    DrawTriangle(tip, left, right, (Color){ 120, 255, 140, 255 });   /* draw both, one shows   */
    DrawTriangleLines(tip, right, left, BLACK);
    EndScissorMode();

    /* title and legend */
    const char *title = "Map";
    ui_text(art, title, px0 + pw / 2 - ui_text_width(art, title, 2) / 2, py0 + 10 * s, 2, MAP_INK);
    int ly = py0 + ph - 24 * s, lx = px0 + 20 * s;
    draw_swatch(art, lx, ly, MAP_WOODS, "Woods");
    draw_swatch(art, lx + 70 * s, ly, MAP_GLADE, "Glade");
    draw_swatch(art, lx + 70 * s, ly - 14 * s, MAP_HUNT, "Hunt");
    draw_swatch(art, lx, ly - 14 * s, MAP_PUZZLE, "Puzzle");
    draw_swatch(art, lx + 140 * s, ly, ColorLerp(corruption_color(CORRUPTION_BLIGHT, false), corruption_color(CORRUPTION_BLIGHT, true), 0.45f),
                "Blight: resists necrotic, weak to lightning");
    draw_swatch(art, lx + 140 * s, ly - 14 * s, ColorLerp(corruption_color(CORRUPTION_HEX, false), corruption_color(CORRUPTION_HEX, true), 0.45f),
                "Hex: resists lightning, weak to necrotic");
    const char *hint = "Wheel: zoom";
    ui_text(art, hint, px0 + pw - 20 * s - ui_text_width(art, hint, 1), ly, 1, ColorAlpha(MAP_INK, 0.7f));
}
