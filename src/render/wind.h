/* wind.h - one wind for everything that grows.
 *
 * Gusts roll over the land as waves, so grass, reeds and trees bend one after
 * the other. All of it happens in the vertex shaders: no mesh is touched, the
 * simulation knows nothing of it, and what a plant collides with stands still.
 *
 * GLSL to paste behind #version; time in seconds, places in metres.
 */
#ifndef PG_WIND_H
#define PG_WIND_H

#define WIND_GLSL \
    "const vec2 WIND_DIR = vec2(0.83, 0.56);\n" \
    /* 0.2 (a breath) .. 1 (the crest of a gust), over the ground at 'at' */ \
    "float windGust(vec2 at, float t) {\n" \
    "    float wave = 0.5 + 0.5 * sin(t * 0.9 - dot(at, WIND_DIR) * 0.075);\n" \
    "    return 0.2 + 0.8 * wave * (0.65 + 0.35 * sin(t * 0.37 + at.x * 0.021 - at.y * 0.017));\n" \
    "}\n" \
    /* Where the wind moves a point of a plant rooted at 'root'. bend.x: how \
     * far the stem gives, metres per squared metre of height; bend.y: how far \
     * boughs and leaves swing on top of that, metres; bend.z: how far from \
     * the stem they swing fully. A function of the place alone, so that faces \
     * that touch stay together. */ \
    "vec3 windBend(vec3 at, vec3 root, vec3 bend, float t) {\n" \
    "    vec3 d = at - root;\n" \
    "    float h = max(d.y, 0.0);\n" \
    "    float gust = windGust(root.xz, t);\n" \
    "    float own = dot(root.xz, vec2(1.7, 2.3));\n"            /* no two in step */ \
    "    float stem = min(bend.x * h * h / (1.0 + 0.05 * h), 0.4);\n" \
    "    vec2 lean = WIND_DIR * (gust + 0.45 * gust * sin(t * 1.5 + own)) +\n" \
    "                vec2(-WIND_DIR.y, WIND_DIR.x) * 0.3 * sin(t * 1.1 + own * 1.3);\n" \
    "    float bough = bend.y * smoothstep(0.12, 1.0, length(d.xz) / bend.z) * min(h, 1.0) * (0.35 + 0.65 * gust);\n" \
    "    vec3 swing = vec3(sin(t * 2.3 + at.x * 0.9 + at.y * 0.7 + own), 0.8 * sin(t * 1.9 + at.z * 1.1 + at.x * 0.6), sin(t * 2.7 + at.z * 0.8 - at.y * 0.6 + own));\n" \
    "    vec3 rustle = 0.3 * vec3(sin(t * 6.1 + at.y * 3.1 + at.z * 2.3), sin(t * 7.3 + at.x * 2.9), sin(t * 6.7 + at.x * 2.5 + at.y * 2.7));\n" \
    "    return vec3(lean.x, 0.0, lean.y) * stem + (swing + rustle) * bough;\n" \
    "}\n"

#define WIND_REACH 0.75f   /* metres: no point of any plant is ever moved further */

#endif
