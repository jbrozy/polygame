/* stream_bench.h - polygame --bench: times chunk streaming (render only). */
#ifndef PG_STREAM_BENCH_H
#define PG_STREAM_BENCH_H

#include "../core/base.h"

/* Opens a small window, flies a camera from the spawn and prints timings.
 * threads: chunk building threads, 0 = one per core. */
int stream_bench_run(u64 seed, int threads);

#endif
