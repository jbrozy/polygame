#include "postfx.h"
#include "shader.h"

#include <raymath.h>
#include <rlgl.h>
#include <stdlib.h>

#define CLIP_NEAR 0.1
#define CLIP_FAR  900.0

/* ---------------------------------------------------------------- shaders */

/* Horizon-based ambient occlusion (HBAO, after Bavoil and Sainz; the
 * per-sample falloff is the one HBAO+ uses). Every pixel is rebuilt as a
 * view-space position from depth. We march 8 directions in screen space
 * and, along each, measure how far the surrounding surface rises above the
 * pixel's tangent plane: a high horizon means the sky is hidden, so the
 * pixel is occluded. Samples fade out with distance, so a trunk 3 m in
 * front of the ground does not darken it.
 * The 4x4 interleaved rotation gives noise that the composite pass removes
 * with a short depth-aware blur. */
static const char *HBAO_FS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D depthTex;\n"
    "uniform vec2 resolution;\n"
    "uniform float nearPlane;\n"
    "uniform float farPlane;\n"
    "uniform vec2 tanHalfFov;\n"          /* x and y, from the projection */
    "uniform float pixelsPerMetre;\n"     /* at 1 m distance */
    "const float RADIUS = 1.2;\n"         /* metres */
    "const float BIAS = 0.15;\n"          /* ignores shallow slopes of a flat-shaded mesh */
    "const float STRENGTH = 1.6;\n"
    "const int DIRECTIONS = 8;\n"
    "const int STEPS = 5;\n"
    "const float FADE_END = 75.0;\n"     /* metres; fog hides it out there anyway */
    "float linearDepth(float d) {\n"
    "    float z = d * 2.0 - 1.0;\n"
    "    return 2.0 * nearPlane * farPlane / (farPlane + nearPlane - z * (farPlane - nearPlane));\n"
    "}\n"
    /* view space: x right, y up, z = distance in front of the camera */
    "vec3 viewPos(vec2 uv) {\n"
    "    float z = linearDepth(texture(depthTex, uv).r);\n"
    "    return vec3((uv * 2.0 - 1.0) * tanHalfFov * z, z);\n"
    "}\n"
    /* of the two neighbours on an axis, take the closer one: no false normals on silhouettes */
    "vec3 minDiff(vec3 p, vec3 a, vec3 b) {\n"
    "    vec3 da = a - p, db = p - b;\n"
    "    return dot(da, da) < dot(db, db) ? da : db;\n"
    "}\n"
    "const float BAYER[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,\n"
    "                                  3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);\n"
    "void main() {\n"
    "    vec2 uv = fragTexCoord;\n"
    "    float d = texture(depthTex, uv).r;\n"
    "    if (d >= 0.99999) { finalColor = vec4(1.0); return; }\n"
    "    vec2 texel = 1.0 / resolution;\n"
    "    vec3 p = viewPos(uv);\n"
    "    if (p.z >= FADE_END) { finalColor = vec4(1.0, p.z / farPlane, 0.0, 1.0); return; }\n"   /* nothing would be left of it */
    "    vec3 dx = minDiff(p, viewPos(uv + vec2(texel.x, 0.0)), viewPos(uv - vec2(texel.x, 0.0)));\n"
    "    vec3 dy = minDiff(p, viewPos(uv + vec2(0.0, texel.y)), viewPos(uv - vec2(0.0, texel.y)));\n"
    "    vec3 n = normalize(cross(dx, dy));\n"
    "    if (dot(n, p) > 0.0) n = -n;\n"   /* face the camera */
    "    float radiusPx = min(RADIUS * pixelsPerMetre / p.z, 96.0);\n"
    "    if (radiusPx < 2.0) { finalColor = vec4(1.0); return; }\n"
    "    ivec2 c = ivec2(gl_FragCoord.xy) & 3;\n"
    "    float noise = BAYER[c.y * 4 + c.x] / 16.0;\n"
    "    float stepPx = radiusPx / float(STEPS + 1);\n"
    "    float invR2 = 1.0 / (RADIUS * RADIUS);\n"
    "    float occlusion = 0.0;\n"
    "    float turn = 6.2831853 / float(DIRECTIONS), cosTurn = cos(turn), sinTurn = sin(turn);\n"
    "    vec2 ray = vec2(cos(noise * turn), sin(noise * turn));\n"
    "    for (int i = 0; i < DIRECTIONS; ++i) {\n"
    "        vec2 dir = ray * texel;\n"
    "        float rayPx = stepPx * (0.5 + fract(noise * 7.0) * 0.5) + 1.0;\n"
    "        for (int j = 0; j < STEPS; ++j) {\n"
    "            vec3 v = viewPos(uv + dir * rayPx) - p;\n"
    "            float vv = dot(v, v);\n"
    "            float ndotv = dot(n, v) * inversesqrt(vv);\n"
    "            occlusion += clamp(ndotv - BIAS, 0.0, 1.0) * clamp(1.0 - vv * invR2, 0.0, 1.0);\n"
    "            rayPx += stepPx;\n"
    "        }\n"
    "        ray = vec2(ray.x * cosTurn - ray.y * sinTurn, ray.x * sinTurn + ray.y * cosTurn);\n"
    "    }\n"
    "    float ao = clamp(1.0 - STRENGTH * occlusion / float(DIRECTIONS * STEPS), 0.0, 1.0);\n"
    "    ao = mix(ao, 1.0, smoothstep(45.0, FADE_END, p.z));\n"
    "    finalColor = vec4(ao, p.z / farPlane, 0.0, 1.0);\n"  /* g: depth for the blur */
    "}\n";

/* Combines colour with blurred AO and adds a low mist that hugs the ground.
 * The world position of each pixel is rebuilt from depth. */
static const char *COMPOSITE_FS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D aoTex;\n"
    "uniform sampler2D depthTex;\n"
    "uniform vec2 resolution;\n"
    "uniform mat4 invViewProj;\n"
    "uniform vec3 cameraPos;\n"
    "uniform float mistBase;\n"
    "uniform vec3 mistColor;\n"
    "uniform int useAo;\n"
    "uniform int useMist;\n"
    "uniform float time;\n"
    "uniform float gloom;\n"
    "uniform float dread;\n"
    "const float MIST_HEIGHT = 2.6;\n"
    "float hash12(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise(vec2 p) {\n"
    "    vec2 i = floor(p), f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x), mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);\n"
    "}\n"
    "const float MIST_DENSITY = 0.026;\n"
    "uniform int tone;\n"             /* ToneMap */
    "uniform float exposure;\n"
    "vec3 hable(vec3 x) { return (x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.50) + 0.06) - 0.02 / 0.30; }\n"
    /* AgX: into its own primaries, a film curve over 16.5 stops, back out */
    "vec3 agx(vec3 x) {\n"
    "    x = mat3(0.842479062, 0.042328242, 0.042375655, 0.078433600, 0.878468636, 0.078433600,\n"
    "             0.079223745, 0.079166127, 0.879142974) * x;\n"
    "    x = clamp((log2(max(x, 1e-10)) + 12.47393) / 16.5, 0.0, 1.0);\n"
    "    vec3 x2 = x * x, x4 = x2 * x2;\n"
    "    x = 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;\n"
    "    x = mat3(1.196879005, -0.052896852, -0.052971636, -0.098020881, 1.151903130, -0.098043450,\n"
    "             -0.099029744, -0.098961177, 1.151073673) * x;\n"
    "    return pow(max(x, 0.0), vec3(2.2));\n"
    "}\n"
    /* Khronos PBR Neutral without its toe, which is made for product shots and would swallow the night */
    "vec3 neutral(vec3 x) {\n"
    "    const float START = 0.76;\n"
    "    float peak = max(x.r, max(x.g, x.b));\n"
    "    if (peak < START) return x;\n"
    "    float d = 1.0 - START, top = 1.0 - d * d / (peak + d - START);\n"
    "    return mix(vec3(top), x * top / peak, 1.0 / (0.15 * (peak - top) + 1.0));\n"
    "}\n"
    /* the curves want linear light, the game draws display colours */
    "vec3 toneMap(vec3 col) {\n"
    "    vec3 x = pow(clamp(col, 0.0, 16.0), vec3(2.2)) * exposure;\n"
    "    if      (tone == 1) x = x / (1.0 + x);\n"
    "    else if (tone == 2) x = x * (1.0 + x / 16.0) / (1.0 + x);\n"
    "    else if (tone == 3) x = hable(x) / hable(vec3(11.2));\n"
    "    else if (tone == 4) x = x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14);\n"
    "    else if (tone == 5) x = agx(x);\n"
    "    else                x = neutral(x);\n"
    "    return pow(clamp(x, 0.0, 1.0), vec3(1.0 / 2.2));\n"
    "}\n"
    "void main() {\n"
    "    vec2 uv = fragTexCoord;\n"
    "    vec3 col = texture(texture0, uv).rgb;\n"
    /* 4x4 depth-aware blur: exactly one period of the HBAO noise, and taps
     * from a different surface (a 2 % depth jump) do not count, so the
     * occlusion stays tight against the edges that cause it */
    "    if (useAo == 1) {\n"
    "        float z = texture(aoTex, uv).g;\n"
    "        float sum = 0.0, weight = 0.0;\n"
    "        for (int y = -2; y < 2; ++y)\n"
    "            for (int x = -2; x < 2; ++x) {\n"
    "                vec2 s = texture(aoTex, uv + vec2(x, y) / resolution).rg;\n"
    "                float dz = (s.g - z) / max(z, 1e-5);\n"
    "                float w = exp(-dz * dz * 2500.0);\n"
    "                sum += s.r * w;\n"
    "                weight += w;\n"
    "            }\n"
    "        col *= sum / weight;\n"
    "    }\n"
    "    if (useMist == 1) {\n"
    "        float d = texture(depthTex, uv).r;\n"
    "        vec4 ndc = vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);\n"
    "        vec4 w = invViewProj * ndc;\n"
    "        vec3 world = w.xyz / w.w;\n"
    "        float dist = d >= 0.99999 ? 400.0 : length(world - cameraPos);\n"
    "        float y = d >= 0.99999 ? mistBase + 10.0 : world.y;\n"
    /* banks of fog that drift slowly through the trees: thick in places, thin in others */
    "        vec2 q = world.xz;\n"
    "        float bank = vnoise(q * 0.045 + vec2(time * 0.05, time * 0.03)) * 0.65\n"
    "                   + vnoise(q * 0.13 - vec2(time * 0.08, -time * 0.05)) * 0.35;\n"
    "        float drift = 0.35 + 1.25 * smoothstep(0.25, 0.8, bank);\n"
    "        float height = exp(-max(y - mistBase, 0.0) / (MIST_HEIGHT * (1.0 + 1.6 * dread)));\n"
    "        float density = MIST_DENSITY * (mix(0.7, 2.1, gloom) + 1.3 * dread);\n"
    "        float amount = (1.0 - exp(-dist * density)) * height * drift * smoothstep(mix(3.0, 1.5, gloom), 18.0, dist);\n"
    "        vec3 mc = mix(mistColor, mistColor * vec3(0.55, 0.62, 0.58), gloom);\n"
    /* what hunts you stands out against it: the mist of a forest that is awake is pale, not black */
    "        mc += vec3(0.150, 0.182, 0.176) * dread;\n"
    "        col = mix(col, mc, clamp(amount, 0.0, mix(0.72, 0.88, gloom)));\n"
    "    }\n"
    "    float luma = dot(col, vec3(0.299, 0.587, 0.114));\n"
    "    col = mix(col, vec3(luma) * vec3(0.92, 0.96, 1.03), 0.22 + 0.2 * gloom);\n"
    /* friendly woods: a touch of warm light; the black woods: dark, cold, a heavier vignette */
    "    col *= mix(vec3(1.06, 1.04, 0.96), vec3(0.66, 0.70, 0.74), gloom);\n"
    "    col *= 1.0 + 0.35 * dread * gloom;\n"      /* the mist carries what light there is: a hunt must be seen coming */
    "    vec2 vig = uv - 0.5;\n"
    "    col *= clamp(1.0 - dot(vig, vig) * (0.42 + 0.9 * gloom), 0.45, 1.0);\n"
    "    if (tone != 0) col = toneMap(col);\n"
    "    finalColor = vec4(col, 1.0);\n"
    "}\n";

/* FXAA (after Timothy Lottes' console version): blurs only along detected
 * edges, so the low-poly silhouettes stop shimmering. */
static const char *FXAA_FS =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform vec2 resolution;\n"
    "const float SPAN_MAX = 8.0;\n"
    "const float REDUCE_MUL = 1.0 / 8.0;\n"
    "const float REDUCE_MIN = 1.0 / 128.0;\n"
    "void main() {\n"
    "    vec2 inv = 1.0 / resolution;\n"
    "    vec2 uv = fragTexCoord;\n"
    "    vec3 luma = vec3(0.299, 0.587, 0.114);\n"
    "    vec3 rgbM = texture(texture0, uv).rgb;\n"
    "    float lNW = dot(texture(texture0, uv + vec2(-1.0, -1.0) * inv).rgb, luma);\n"
    "    float lNE = dot(texture(texture0, uv + vec2( 1.0, -1.0) * inv).rgb, luma);\n"
    "    float lSW = dot(texture(texture0, uv + vec2(-1.0,  1.0) * inv).rgb, luma);\n"
    "    float lSE = dot(texture(texture0, uv + vec2( 1.0,  1.0) * inv).rgb, luma);\n"
    "    float lM  = dot(rgbM, luma);\n"
    "    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));\n"
    "    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));\n"
    "    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));\n"
    "    float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * REDUCE_MUL, REDUCE_MIN);\n"
    "    float rcp = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);\n"
    "    dir = clamp(dir * rcp, vec2(-SPAN_MAX), vec2(SPAN_MAX)) * inv;\n"
    "    vec3 a = 0.5 * (texture(texture0, uv + dir * (1.0 / 3.0 - 0.5)).rgb +\n"
    "                    texture(texture0, uv + dir * (2.0 / 3.0 - 0.5)).rgb);\n"
    "    vec3 b = a * 0.5 + 0.25 * (texture(texture0, uv - dir * 0.5).rgb +\n"
    "                               texture(texture0, uv + dir * 0.5).rgb);\n"
    "    float lB = dot(b, luma);\n"
    "    finalColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);\n"
    "}\n";

/* Film grain: fresh noise 24 times a second like film stock, as black and
 * white specks blended over the finished frame. Two octaves keep it from
 * looking like a regular pattern. */
static const char *GRAIN_FS =
    "#version 330\n"
    "out vec4 finalColor;\n"
    "uniform float frame;\n"
    "uniform float strength;\n"
    "float hash(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yxz + 33.33); return fract((p.x + p.y) * p.z); }\n"
    "void main() {\n"
    "    vec2 px = floor(gl_FragCoord.xy);\n"
    "    float n = hash(vec3(px, frame)) + 0.5 * hash(vec3(floor(px * 0.5), frame + 17.0)) - 0.75;\n"
    "    float a = clamp(abs(n) * 1.6, 0.0, 1.0) * strength;\n"
    "    finalColor = vec4(vec3(step(0.0, n)), a);\n"
    "}\n";

/* Light in front of each curve. The two Reinhards and Filmic lift the shadows
 * a little, which is what they are picked for; ACES and AgX deepen them and
 * are set so that a dark grey (0.18 on screen, about the forest by day)
 * stays where it is; Neutral changes nothing below its highlights. */
static const float TONE_EXPOSURE[TONE_COUNT] = {
    [TONE_OFF] = 1.0f, [TONE_REINHARD] = 1.5f, [TONE_REINHARD_WHITE] = 1.8f, [TONE_FILMIC] = 3.4f,
    [TONE_ACES] = 1.44f, [TONE_AGX] = 1.15f, [TONE_NEUTRAL] = 1.0f,
};

/* ------------------------------------------------------------------ state */

typedef struct Pass {
    Shader shader;
    int    loc_resolution;
} Pass;

struct PostFx {
    int width, height;
    int scene_format;           /* half floats when a colour correction wants them */
    bool no_float;              /* the graphics card cannot draw into half floats */
    RenderTexture2D scene;      /* colour + depth texture */
    RenderTexture2D refract;    /* opaque scene copy for water refraction/reflection */
    RenderTexture2D ao;
    RenderTexture2D composite;

    Pass hbao, comp, fxaa;
    Shader grain;
    int  grain_frame, grain_strength;
    int  hbao_depth, hbao_near, hbao_far, hbao_fov, hbao_ppm;
    int  comp_ao, comp_depth, comp_inv, comp_cam, comp_mist_base, comp_mist_color, comp_use_ao, comp_use_mist, comp_time, comp_gloom, comp_dread, comp_tone, comp_exposure;

    Matrix  inv_view_proj;
    Vector3 camera_pos;
    float   ground;
    float   fovy;               /* camera vertical fov, degrees (capture_camera) */
    bool    active;             /* begin_scene redirected drawing */
};

/* A render texture whose depth is a sampleable texture, not a renderbuffer. */
static RenderTexture2D load_target(int w, int h, int format, bool with_depth, bool *complete)
{
    RenderTexture2D t = { 0 };
    t.id = rlLoadFramebuffer();
    rlEnableFramebuffer(t.id);
    t.texture = (Texture2D){ rlLoadTexture(NULL, w, h, format, 1), w, h, 1, format };
    rlFramebufferAttach(t.id, t.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (with_depth) {
        t.depth = (Texture2D){ rlLoadTextureDepth(w, h, false), w, h, 1, 19 };
        rlFramebufferAttach(t.id, t.depth.id, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
    }
    *complete = rlFramebufferComplete(t.id);
    if (!*complete) TraceLog(LOG_WARNING, "postfx: framebuffer incomplete");
    rlDisableFramebuffer();
    SetTextureFilter(t.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(t.texture, TEXTURE_WRAP_CLAMP);
    return t;
}

static void unload_target(RenderTexture2D *t)
{
    if (!t->id) return;
    if (t->depth.id) rlUnloadTexture(t->depth.id);
    rlUnloadTexture(t->texture.id);
    rlUnloadFramebuffer(t->id);
    *t = (RenderTexture2D){ 0 };
}

static void load_scene(PostFx *p, int w, int h, int format)
{
    bool complete;
    unload_target(&p->scene);
    p->scene = load_target(w, h, format, true, &complete);
    if (!complete && format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
        p->no_float = true;   /* the curves still work, on colours cut off at white */
        format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
        unload_target(&p->scene);
        p->scene = load_target(w, h, format, true, &complete);
    }
    p->scene_format = format;
}

static void resize(PostFx *p, int w, int h, int scene_format)
{
    bool complete;
    load_scene(p, w, h, scene_format);
    unload_target(&p->refract);
    unload_target(&p->ao);
    unload_target(&p->composite);
    p->refract   = load_target(w, h, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, false, &complete);
    p->ao        = load_target(w, h, PIXELFORMAT_UNCOMPRESSED_R16G16B16A16, false, &complete);  /* AO + linear depth */
    p->composite = load_target(w, h, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, false, &complete);
    p->width = w;
    p->height = h;
}

static Pass load_pass(const char *fs)
{
    Pass pass = { shader_load(NULL, fs), 0 };
    pass.loc_resolution = GetShaderLocation(pass.shader, "resolution");
    return pass;
}

PostFx *postfx_create(void)
{
    PostFx *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    rlSetClipPlanes(CLIP_NEAR, CLIP_FAR);  /* tighter planes: better depth precision for AO and mist */

    p->hbao = load_pass(HBAO_FS);
    p->hbao_depth = GetShaderLocation(p->hbao.shader, "depthTex");
    p->hbao_near  = GetShaderLocation(p->hbao.shader, "nearPlane");
    p->hbao_far   = GetShaderLocation(p->hbao.shader, "farPlane");
    p->hbao_fov   = GetShaderLocation(p->hbao.shader, "tanHalfFov");
    p->hbao_ppm   = GetShaderLocation(p->hbao.shader, "pixelsPerMetre");

    p->comp = load_pass(COMPOSITE_FS);
    p->comp_ao         = GetShaderLocation(p->comp.shader, "aoTex");
    p->comp_depth      = GetShaderLocation(p->comp.shader, "depthTex");
    p->comp_inv        = GetShaderLocation(p->comp.shader, "invViewProj");
    p->comp_cam        = GetShaderLocation(p->comp.shader, "cameraPos");
    p->comp_mist_base  = GetShaderLocation(p->comp.shader, "mistBase");
    p->comp_mist_color = GetShaderLocation(p->comp.shader, "mistColor");
    p->comp_use_ao     = GetShaderLocation(p->comp.shader, "useAo");
    p->comp_use_mist   = GetShaderLocation(p->comp.shader, "useMist");
    p->comp_gloom      = GetShaderLocation(p->comp.shader, "gloom");
    p->comp_dread      = GetShaderLocation(p->comp.shader, "dread");
    p->comp_time       = GetShaderLocation(p->comp.shader, "time");
    p->comp_tone       = GetShaderLocation(p->comp.shader, "tone");
    p->comp_exposure   = GetShaderLocation(p->comp.shader, "exposure");

    p->fxaa = load_pass(FXAA_FS);
    p->grain = shader_load(NULL, GRAIN_FS);
    p->grain_frame    = GetShaderLocation(p->grain, "frame");
    p->grain_strength = GetShaderLocation(p->grain, "strength");
    return p;
}

void postfx_destroy(PostFx *p)
{
    if (!p) return;
    unload_target(&p->scene);
    unload_target(&p->refract);
    unload_target(&p->ao);
    unload_target(&p->composite);
    UnloadShader(p->hbao.shader);
    UnloadShader(p->comp.shader);
    UnloadShader(p->fxaa.shader);
    UnloadShader(p->grain);
    free(p);
}

/* ------------------------------------------------------------------ frame */

bool postfx_wanted(const PostFxSettings *s)
{
    return s->ambient_occlusion || s->mist || s->fxaa || s->tone != TONE_OFF;
}

void postfx_begin_scene(PostFx *p, const PostFxSettings *s, Color clear)
{
    int w = GetRenderWidth(), h = GetRenderHeight();
    int format = s->tone != TONE_OFF && !p->no_float ? PIXELFORMAT_UNCOMPRESSED_R16G16B16A16 : PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    if (w != p->width || h != p->height) resize(p, w, h, format);
    else if (format != p->scene_format)  load_scene(p, w, h, format);
    BeginTextureMode(p->scene);
    ClearBackground(clear);
    p->active = true;
}

void postfx_capture_camera(PostFx *p, Vector3 camera_pos, float ground_height, float fovy_deg)
{
    Matrix view = rlGetMatrixModelview();
    Matrix proj = rlGetMatrixProjection();
    p->inv_view_proj = MatrixInvert(MatrixMultiply(view, proj));
    p->camera_pos = camera_pos;
    p->ground = ground_height;
    p->fovy = fovy_deg;
}

void postfx_grab_refract(PostFx *p)
{
    if (!p || !p->active) return;
    int w = p->width, h = p->height;
    EndTextureMode();
    BeginTextureMode(p->refract);
    DrawTextureRec(p->scene.texture, (Rectangle){ 0, 0, (float)w, -(float)h }, (Vector2){ 0, 0 }, WHITE);
    EndTextureMode();
    BeginTextureMode(p->scene);
}

Texture2D postfx_refract_texture(const PostFx *p)
{
    return p ? p->refract.texture : (Texture2D){ 0 };
}

/* A full-screen pass: begin, set its uniforms, then draw. Every pass uses the
 * same flipped source rect, so all intermediate textures keep OpenGL's
 * orientation and line up with the depth texture. */
static void pass_begin(const Pass *pass, int w, int h)
{
    float res[2] = { (float)w, (float)h };
    BeginShaderMode(pass->shader);
    SetShaderValue(pass->shader, pass->loc_resolution, res, SHADER_UNIFORM_VEC2);
}

static void pass_draw(Texture2D src, int w, int h)
{
    DrawTextureRec(src, (Rectangle){ 0, 0, (float)w, -(float)h }, (Vector2){ 0, 0 }, WHITE);
    EndShaderMode();
}

void postfx_end_scene(PostFx *p, const PostFxSettings *s)
{
    if (!p->active) return;
    EndTextureMode();
    p->active = false;
    int w = p->width, h = p->height;

    if (s->ambient_occlusion) {
        float near_plane = (float)CLIP_NEAR, far_plane = (float)CLIP_FAR;
        /* the camera's vertical fov, as the projection uses it (it widens a
         * little on a dash; capture_camera carries the live value) */
        float tan_half_y = tanf(0.5f * p->fovy * DEG2RAD);
        float tan_half[2] = { tan_half_y * (float)w / (float)h, tan_half_y };
        float ppm = 0.5f * (float)h / tan_half_y;
        BeginTextureMode(p->ao);
        pass_begin(&p->hbao, w, h);
        SetShaderValueTexture(p->hbao.shader, p->hbao_depth, p->scene.depth);
        SetShaderValue(p->hbao.shader, p->hbao_near, &near_plane, SHADER_UNIFORM_FLOAT);
        SetShaderValue(p->hbao.shader, p->hbao_far, &far_plane, SHADER_UNIFORM_FLOAT);
        SetShaderValue(p->hbao.shader, p->hbao_fov, tan_half, SHADER_UNIFORM_VEC2);
        SetShaderValue(p->hbao.shader, p->hbao_ppm, &ppm, SHADER_UNIFORM_FLOAT);
        pass_draw(p->scene.texture, w, h);
        EndTextureMode();
    }

    int use_ao = s->ambient_occlusion, use_mist = s->mist, tone = (int)s->tone;
    float mist_base = p->ground + 0.3f, t = (float)GetTime();
    float mist_color[3] = { s->mist_color.r / 255.0f, s->mist_color.g / 255.0f, s->mist_color.b / 255.0f };
    BeginTextureMode(p->composite);
    pass_begin(&p->comp, w, h);
    SetShaderValueTexture(p->comp.shader, p->comp_ao, p->ao.texture);
    SetShaderValueTexture(p->comp.shader, p->comp_depth, p->scene.depth);
    SetShaderValueMatrix(p->comp.shader, p->comp_inv, p->inv_view_proj);
    SetShaderValue(p->comp.shader, p->comp_cam, &p->camera_pos, SHADER_UNIFORM_VEC3);
    SetShaderValue(p->comp.shader, p->comp_mist_base, &mist_base, SHADER_UNIFORM_FLOAT);
    SetShaderValue(p->comp.shader, p->comp_mist_color, mist_color, SHADER_UNIFORM_VEC3);
    SetShaderValue(p->comp.shader, p->comp_use_ao, &use_ao, SHADER_UNIFORM_INT);
    SetShaderValue(p->comp.shader, p->comp_use_mist, &use_mist, SHADER_UNIFORM_INT);
    SetShaderValue(p->comp.shader, p->comp_gloom, &s->gloom, SHADER_UNIFORM_FLOAT);
    SetShaderValue(p->comp.shader, p->comp_dread, &s->dread, SHADER_UNIFORM_FLOAT);
    SetShaderValue(p->comp.shader, p->comp_time, &t, SHADER_UNIFORM_FLOAT);
    SetShaderValue(p->comp.shader, p->comp_tone, &tone, SHADER_UNIFORM_INT);
    SetShaderValue(p->comp.shader, p->comp_exposure, &TONE_EXPOSURE[tone], SHADER_UNIFORM_FLOAT);
    pass_draw(p->scene.texture, w, h);
    EndTextureMode();

    if (s->fxaa) {
        pass_begin(&p->fxaa, w, h);
        pass_draw(p->composite.texture, w, h);
    } else {
        DrawTextureRec(p->composite.texture, (Rectangle){ 0, 0, (float)w, -(float)h }, (Vector2){ 0, 0 }, WHITE);
    }
}

void postfx_grain(PostFx *p, float strength)
{
    if (!p || strength <= 0.0f) return;
    float frame = floorf((float)GetTime() * 24.0f);
    frame = fmodf(frame, 997.0f);   /* keep it small: precision in the hash */
    BeginShaderMode(p->grain);
    SetShaderValue(p->grain, p->grain_frame, &frame, SHADER_UNIFORM_FLOAT);
    SetShaderValue(p->grain, p->grain_strength, &strength, SHADER_UNIFORM_FLOAT);
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), WHITE);
    EndShaderMode();
}
