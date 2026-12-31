#include "sim_fingerprint.h"

#include <stdlib.h>

#include "../core/hash.h"
#include "../sim/altar.h"
#include "../sim/ladder.h"
#include "../sim/party.h"
#include "../sim/puzzle.h"
#include "../world/bridges.h"
#include "../world/scar.h"
#include "../world/sites.h"
#include "../world/world.h"

#define FINGERPRINT_TICKS 180u

static void hash_building(Hasher *h, const Building *b, bool blocks)
{
    hasher_u8(h, b->kind);
    hasher_u8(h, b->turn);
    hasher_u8(h, b->decay);
    hasher_u32(h, b->seed);
    hasher_i32(h, b->x);
    hasher_i32(h, b->y);
    hasher_i32(h, b->z);
    hasher_i32(h, b->climb);
    hasher_i32(h, b->depth);
    hasher_i32(h, b->deck);
    BlockGrid grid;
    if (!blocks || !building_cut(b, &grid)) return;
    for (i32 i = 0; i < grid.w * grid.h * grid.d; ++i) hasher_u8(h, grid.cell[i]);
    block_grid_free(&grid);
}

/* The world around the start, further than anyone walks in those ticks. Two
 * compilers once built different ruins from the same source. */
static void hash_world(Hasher *h, u64 seed)
{
    static WorldProp props[WORLD_MAX_PROPS_PER_CHUNK];

    for (i32 z = -3; z <= 3; ++z) {
        for (i32 x = -3; x <= 3; ++x) {
            Site site = world_site(seed, x, z);
            hasher_u8(h, (u8)site.kind);
            Building bridge[CELL_MAX_BRIDGES];
            const u32 bridges = world_bridges(seed, x, z, bridge, CELL_MAX_BRIDGES);
            hasher_u32(h, bridges);
            for (u32 i = 0; i < bridges; ++i) hash_building(h, &bridge[i], true);
            if (site.kind == SITE_NONE) continue;
            const SiteLayout *layout = world_site_layout(seed, &site);
            const SitePiece *pieces = layout->pieces;
            hasher_u32(h, layout->building_count);
            for (u32 i = 0; i < layout->building_count; ++i) hash_building(h, &layout->buildings[i], i % 8 == 0);
            hasher_u32(h, layout->piece_count);
            for (u32 i = 0; i < layout->piece_count; ++i) {
                hasher_u8(h, pieces[i].kind);
                hasher_i32(h, pieces[i].x);
                hasher_i32(h, pieces[i].z);
                hasher_u16(h, pieces[i].yaw);
                hasher_i32(h, pieces[i].half_length);
                hasher_i32(h, pieces[i].half_width);
                hasher_i32(h, pieces[i].height);
            }
        }
    }
    for (i32 z = -2; z <= 1; ++z) {
        for (i32 x = -2; x <= 1; ++x) {
            u32 n = world_chunk_props(seed, x, z, props, WORLD_MAX_PROPS_PER_CHUNK);
            hasher_u32(h, n);
            for (u32 i = 0; i < n; ++i) {
                hasher_u16(h, props[i].kind);
                hasher_i32(h, props[i].x);
                hasher_i32(h, props[i].z);
                hasher_i32(h, props[i].radius);
            }
        }
    }
    for (i32 z = -300; z <= 300; z += 25)
        for (i32 x = -300; x <= 300; x += 25) {
            hasher_i32(h, world_height(seed, FX_INT(x), FX_INT(z)));
            hasher_i32(h, world_block_top(seed, FX_INT(x) + WORLD_BLOCK, FX_INT(z) - WORLD_BLOCK));
        }
    for (u8 tier = 0; tier < LADDER_TIERS; ++tier) {
        const WorldChange scar = { WORLD_CHANGE_SCAR, tier, FX_INT(130 + 40 * tier), FX_INT(-90 * tier), 0 };
        const ScarTree *tree = scar_tree(seed, &scar);
        hasher_u32(h, tree->count);
        for (u32 i = 0; i < tree->count; ++i) {
            hasher_i32(h, tree->vein[i].x1);
            hasher_i32(h, tree->vein[i].z1);
            hasher_i32(h, tree->vein[i].half_width);
        }
        hasher_i32(h, scar_area(seed, &scar, scar.x + FX_INT(70), scar.z));
    }
    for (i32 z = -240; z <= 240; z += 40) {
        for (i32 x = -240; x <= 240; x += 40) {
            PuzzleSite puzzle = { 0 };
            Altar altar = { 0 };
            if (puzzle_nearest(seed, FX_INT(x), FX_INT(z), FX_INT(48), &puzzle)) {
                hasher_u8(h, puzzle.kind);
                hasher_u64(h, puzzle.seed);
            }
            if (altar_within(seed, FX_INT(x), FX_INT(z), FX_INT(60), &altar)) {
                hasher_i32(h, altar.x);
                hasher_i32(h, altar.z);
            }
        }
    }
}

u64 sim_fingerprint(void)
{
    SimState *sim = malloc(sizeof *sim);
    if (!sim) return 0;

    Hasher h;
    hasher_init(&h);
    for (u32 run = 0; run < CAMPAIGN_STAGE_COUNT; ++run) {   /* the first one alone, then in company */
        sim_init_party(sim, 0x504F4C59u + run, (CampaignStage)run, 1u + run);
        for (u32 t = 0; t < FINGERPRINT_TICKS; ++t) {
            SimInput inputs[SIM_MAX_PLAYERS] = { 0 }, in = { 0 };
            in.move_z = SIM_INPUT_AXIS_MAX;
            in.move_x = (i8)(t % 90u < 45u ? 60 : -60);
            in.yaw_delta = (i16)(run ? 90 : -140);
            if (t % 30u < 10u) in.buttons |= BUTTON_PRIMARY;
            if (t % 47u == 0)  in.buttons |= BUTTON_SECONDARY;
            if (t % 70u == 5u) in.buttons |= BUTTON_DASH;
            if (t % 80u == 9u) in.buttons |= BUTTON_JUMP;
            for (u32 seat = 0; seat < sim->player_count; ++seat) inputs[seat] = in;
            sim_step(sim, inputs);
        }
        hasher_u64(&h, sim_hash(sim));
        hash_world(&h, sim->world_seed);
    }
    free(sim);
    return hasher_finish(&h);
}
