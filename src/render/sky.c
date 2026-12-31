#include "sky.h"
#include "shader.h"

#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define SKY_CUBE_SIZE 100.0f  /* well inside the far clip plane, any rotation */

static const char *SKY_VS =
    "#version 330\n"
    "in vec3 vertexPosition;\n"
    "uniform mat4 mvp;\n"
    "out vec3 dirRaw;\n"
    "void main() {\n"
    "    dirRaw = vertexPosition;\n"   /* cube centred on the camera: position = view direction */
    "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
    "}\n";

static const char *SKY_FS =
    "#version 330\n"
    "in vec3 dirRaw;\n"
    "out vec4 finalColor;\n"
    "uniform vec3 horizon;\n"
    "uniform vec3 zenith;\n"
    "uniform vec3 halo;\n"
    "uniform vec3 body;\n"             /* towards the moon or the hidden sun */
    "uniform float night;\n"
    "uniform float time;\n"
    "const vec3 MOON = vec3(0.72, 0.75, 0.76);\n"
    "float hash(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }\n"
    "float noise(vec3 p) {\n"
    "    vec3 i = floor(p), f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),\n"
    "               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);\n"
    "}\n"
    "float fbm(vec3 p) { float s = 0.0, a = 0.5; for (int i = 0; i < 4; ++i) { s += a * noise(p); p *= 2.07; a *= 0.5; } return s; }\n"
    "void main() {\n"
    "    vec3 dir = normalize(dirRaw);\n"
    "    float h = dir.y;\n"
    /* the horizon is exactly the fog colour, so fogged trees disappear into it */
    "    vec3 col = mix(horizon, zenith, smoothstep(0.0, 0.55, h));\n"
    "    float up = smoothstep(0.02, 0.25, h);\n"
    /* stars: one candidate per cell of a grid around the camera */
    "    vec3 p = dir * 180.0;\n"
    "    vec3 cell = floor(p);\n"
    "    float r = hash(cell);\n"
    "    if (r > 0.975) {\n"
    "        vec3 centre = cell + 0.5 + (vec3(hash(cell + 7.0), hash(cell + 13.0), hash(cell + 29.0)) - 0.5) * 0.6;\n"
    "        float star = smoothstep(0.35, 0.0, length(p - centre));\n"
    "        float twinkle = 0.7 + 0.3 * sin(time * (1.5 + 3.0 * hash(cell + 3.0)) + r * 50.0);\n"
    "        col += vec3(0.75, 0.78, 0.9) * star * twinkle * (0.4 + 0.6 * (r - 0.975) / 0.025) * up * night * night;\n"
    "    }\n"
    /* the moon: a disc with darker maria, and a wide faint halo */
    "    float m = dot(dir, body);\n"
    "    col += halo * (pow(max(m, 0.0), 12.0) * 0.5 + pow(max(m, 0.0), 300.0) * 0.8 * night);\n"
    "    float disc = smoothstep(0.99955, 0.99965, m) * smoothstep(0.3, 0.9, night);\n"
    "    if (disc > 0.0) {\n"
    "        float maria = fbm(dir * 400.0);\n"
    "        col = mix(col, MOON * (0.75 + 0.35 * smoothstep(0.35, 0.7, maria)), disc);\n"
    "    }\n"
    /* thin clouds drifting across, lit from behind near the moon */
    "    vec2 uv = dir.xz / max(h + 0.15, 0.05);\n"
    "    float c = fbm(vec3(uv * 0.9 + vec2(time * 0.006, time * 0.002), time * 0.01));\n"
    "    float cloud = smoothstep(mix(0.30, 0.48, night), 0.78, c) * smoothstep(0.0, 0.18, h) * 0.85;\n"
    "    vec3 cloudCol = mix(horizon * mix(1.12, 1.4, night), mix(horizon * 1.12 + halo, halo * 1.6, night), pow(max(m, 0.0), 12.0));\n"
    "    col = mix(col, cloudCol, cloud);\n"
    "    finalColor = vec4(col, 1.0);\n"
    "}\n";

struct Sky {
    Shader shader;
    Model  cube;
    int    loc_time, loc_horizon, loc_zenith, loc_halo, loc_body, loc_night;
};

Sky *sky_create(void)
{
    Sky *sky = calloc(1, sizeof *sky);
    if (!sky) return NULL;
    sky->shader = shader_load(SKY_VS, SKY_FS);
    sky->cube = LoadModelFromMesh(GenMeshCube(SKY_CUBE_SIZE, SKY_CUBE_SIZE, SKY_CUBE_SIZE));
    sky->cube.materials[0].shader = sky->shader;
    sky->loc_time = GetShaderLocation(sky->shader, "time");
    sky->loc_horizon = GetShaderLocation(sky->shader, "horizon");
    sky->loc_zenith  = GetShaderLocation(sky->shader, "zenith");
    sky->loc_halo    = GetShaderLocation(sky->shader, "halo");
    sky->loc_body    = GetShaderLocation(sky->shader, "body");
    sky->loc_night   = GetShaderLocation(sky->shader, "night");
    return sky;
}

void sky_destroy(Sky *sky)
{
    if (!sky) return;
    UnloadModel(sky->cube);       /* frees the mesh, not the shader */
    UnloadShader(sky->shader);
    free(sky);
}

void sky_draw(Sky *sky, Camera3D cam, const Daylight *light)
{
    float t = (float)GetTime();
    const float horizon[3] = { light->fog.r / 255.0f, light->fog.g / 255.0f, light->fog.b / 255.0f };
    SetShaderValue(sky->shader, sky->loc_time, &t, SHADER_UNIFORM_FLOAT);
    SetShaderValue(sky->shader, sky->loc_horizon, horizon, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky->shader, sky->loc_zenith, &light->zenith, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky->shader, sky->loc_halo, &light->halo, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky->shader, sky->loc_body, &light->body, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky->shader, sky->loc_night, &light->night, SHADER_UNIFORM_FLOAT);
    /* seen from inside: draw the back faces, write no depth */
    rlDisableBackfaceCulling();
    rlDisableDepthMask();
    DrawModel(sky->cube, cam.position, 1.0f, WHITE);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}
