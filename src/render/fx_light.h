/* fx_light.h - the light that effects throw on the world: a handful of point
 * lights in the shaders of ground, walls, creatures and plants. vfx.c picks
 * them, world_render.c hands them over. */
#ifndef PG_FX_LIGHT_H
#define PG_FX_LIGHT_H

#include <raylib.h>

#define FX_LIGHTS 4

typedef struct FxLights {
    Vector4 at[FX_LIGHTS];       /* xyz, w = reach in metres */
    Vector3 color[FX_LIGHTS];    /* times strength */
    int     count;
} FxLights;

/* GLSL: vec3 fxLight(world position) is what to multiply a lit colour by, on
 * top of 1. No normals: plants have none, and blocks look right without. */
#define FX_LIGHT_GLSL \
    "uniform vec4 fxLightAt[4];\n" \
    "uniform vec3 fxLightColor[4];\n" \
    "uniform float fxLightCount;\n" \
    "vec3 fxLight(vec3 pos) {\n" \
    "    vec3 sum = vec3(0.0);\n" \
    "    for (int i = 0; i < 4; i++) {\n" \
    "        if (float(i) >= fxLightCount) break;\n" \
    "        float k = max(1.0 - length(fxLightAt[i].xyz - pos) / fxLightAt[i].w, 0.0);\n" \
    "        sum += fxLightColor[i] * k * k;\n" \
    "    }\n" \
    "    return sum / (1.0 + 0.45 * max(sum.r, max(sum.g, sum.b)));\n" \
    "}\n"

#endif
