/* spring.h - a second-order follower (t3ssel8r, "Giving Personality to
 * Procedural Animations using Math"): y follows x like a mass on a spring.
 * f is the natural frequency in Hz, z the damping (below 1 overshoots), r the
 * initial response (above 1 overshoots at the start, below 0 anticipates).
 * Render only: a body that moves with some weight. */
#ifndef PG_SPRING_H
#define PG_SPRING_H

#include <math.h>
#include <stdbool.h>

typedef struct Spring2 {
    float y, v, xp;
    bool  init;
} Spring2;

static inline void spring2_reset(Spring2 *s, float x, float v) { *s = (Spring2){ x, v, x, true }; }

static inline float spring2(Spring2 *s, float x, float dt, float f, float z, float r)
{
    if (!s->init) spring2_reset(s, x, 0.0f);
    if (dt <= 0.0f) return s->y;
    const float pi = 3.14159265f;
    float w  = 2.0f * pi * f;
    float k1 = z / (pi * f), k2 = 1.0f / (w * w), k3 = r * z / w;
    float xd = (x - s->xp) / dt;
    s->xp = x;
    float k2s = fmaxf(k2, fmaxf(dt * dt / 2.0f + dt * k1 / 2.0f, dt * k1));   /* stays stable on long frames */
    s->y += dt * s->v;
    s->v += dt * (x + k3 * xd - s->y - k1 * s->v) / k2s;
    return s->y;
}

#endif
