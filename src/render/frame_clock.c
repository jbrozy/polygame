/* frame_clock.c - see frame_clock.h. The card's times are read a few frames
 * late, so that asking for them does not make the processor wait. */
#include "frame_clock.h"

#ifndef __EMSCRIPTEN__

#include <raylib.h>
#include <rlgl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#define GL_CALL __stdcall
#else
#define GL_CALL
#endif

/* Raylib's loaded OpenGL functions (external/glad.h). */
extern void (GL_CALL *glad_glGenQueries)(int n, unsigned *ids);
extern void (GL_CALL *glad_glQueryCounter)(unsigned id, unsigned target);
extern void (GL_CALL *glad_glGetQueryObjectui64v)(unsigned id, unsigned name, unsigned long long *out);

#define GL_TIMESTAMP_    0x8E28
#define GL_QUERY_RESULT_ 0x8866

enum { LATE = 4, STAMPS = FRAME_PART_COUNT + 1 };

static const char *const NAMES[FRAME_PART_COUNT] = {
    "simulation", "sound", "mirror", "world", "figures", "effects", "post effects", "hud", "present",
};

static struct {
    bool     on;
    unsigned query[LATE][STAMPS];
    unsigned frame;               /* since the start */
    int      frames, gpu_frames;  /* since the last print */
    double   first, last;
    double   cpu[FRAME_PART_COUNT], gpu[FRAME_PART_COUNT];
} tally;

void frame_clock_start(void)
{
    memset(&tally, 0, sizeof tally);
    glad_glGenQueries(LATE * STAMPS, &tally.query[0][0]);
    tally.on = true;
}

void frame_clock_begin(void)
{
    if (!tally.on) return;
    const unsigned *q = tally.query[tally.frame % LATE];
    if (tally.frame >= LATE) {   /* what the card did LATE frames ago */
        unsigned long long before = 0, now = 0;
        glad_glGetQueryObjectui64v(q[0], GL_QUERY_RESULT_, &before);
        for (int i = 0; i < FRAME_PART_COUNT; ++i, before = now) {
            glad_glGetQueryObjectui64v(q[i + 1], GL_QUERY_RESULT_, &now);
            tally.gpu[i] += (double)(now - before) / 1e6;
        }
        tally.gpu_frames++;
    }
    glad_glQueryCounter(q[0], GL_TIMESTAMP_);
    tally.last = GetTime();
    if (tally.frames == 0) tally.first = tally.last;
}

void frame_clock_end_of(FramePart part)
{
    if (!tally.on) return;
    rlDrawRenderBatchActive();   /* else the next part would pay for it */
    glad_glQueryCounter(tally.query[tally.frame % LATE][part + 1], GL_TIMESTAMP_);
    double now = GetTime();
    tally.cpu[part] += (now - tally.last) * 1000.0;
    tally.last = now;
    if (part + 1 == FRAME_PART_COUNT) {
        tally.frame++;
        tally.frames++;
    }
}

void frame_clock_restart(void)
{
    tally.frames = tally.gpu_frames = 0;
    memset(tally.cpu, 0, sizeof tally.cpu);
    memset(tally.gpu, 0, sizeof tally.gpu);
}

void frame_clock_print(const char *place)
{
    if (!tally.on || tally.frames == 0 || tally.gpu_frames == 0) return;
    double cpu = 0.0, gpu = 0.0;
    printf("%s: %.0f fps\n  %-14s %8s %8s\n", place, tally.frames / (tally.last - tally.first), "part", "cpu ms", "gpu ms");
    for (int i = 0; i < FRAME_PART_COUNT; ++i) {
        double c = tally.cpu[i] / tally.frames, g = tally.gpu[i] / tally.gpu_frames;
        printf("  %-14s %8.2f %8.2f\n", NAMES[i], c, g);
        if (i != FRAME_PRESENT) { cpu += c; gpu += g; }
    }
    printf("  %-14s %8.2f %8.2f\n", "without present", cpu, gpu);
    fflush(stdout);
}

#else   /* a browser has no such clocks */

void frame_clock_start(void) { }
void frame_clock_begin(void) { }
void frame_clock_end_of(FramePart part) { (void)part; }
void frame_clock_restart(void) { }
void frame_clock_print(const char *place) { (void)place; }

#endif
