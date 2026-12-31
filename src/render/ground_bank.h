/* ground_bank.h - the steps of the ground near the mage, worn down into banks
 * of small blocks.
 *
 * The simulation walks on columns of 25 cm (world_block_top). Near by such a
 * step is a wall as high as a knee and as sharp as a brick, so the lower
 * column gets a bank against it, made of blocks as small as the mage's
 * (FINE_PER_BLOCK to a column). Only single steps are filled: what has to be
 * climbed still looks like a wall. What is built gets a low bank as well, so
 * no house ends in a ruled line on the ground. Render only; feet ask ground_bank_top how
 * high the bank is where they come down. */
#ifndef PG_GROUND_BANK_H
#define PG_GROUND_BANK_H

#include "../world/world.h"
#include <raylib.h>

/* The banks of one square of ground, in CPU memory, any thread. `level` holds
 * the columns' heights in blocks, `side` to a row, with one more column all
 * round; the first one inside is column (cx, cz) of the world. `wall` says the
 * same way where something built stands on the ground (ground_bank_wall). `color` tells
 * the ground's colour at a place. An empty mesh where all is level. */
typedef Color (*BankColor)(const void *ctx, float x, float z);
Mesh ground_bank_mesh(const int *level, const bool *wall, int side, i32 cx, i32 cz, BankColor color, const void *ctx);

/* Is there a built block on column (cx, cz), whose top is `level`? Any thread. */
bool ground_bank_wall(u64 world_seed, i32 cx, i32 cz, int level);

/* The height of the ground at (x, z), banks and all, in metres. Any thread. */
float ground_bank_top(u64 world_seed, float x, float z);

#endif
