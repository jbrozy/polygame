/* view_bench.h - polygame --bench-view: what one frame of the world costs. */
#ifndef PG_VIEW_BENCH_H
#define PG_VIEW_BENCH_H

#include "../core/base.h"

#include <raylib.h>

/* Stands in the forest, on a mountain, at the foot of one and in a
 * settlement, turns once round in each place and prints triangles, draw
 * calls, CPU and GPU time a frame: everything drawn, then with culling. */
int view_bench_run(u64 seed, int threads);

/* The middle of the settlement nearest to the spawn. */
Vector2 view_bench_settlement(u64 seed);

#endif
