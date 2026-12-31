/* daylight.c - see daylight.h. */
#include "daylight.h"
#include "../sim/village.h"

#include <math.h>
#include <raymath.h>

typedef struct Key {
    float   hour;
    Vector3 light, zenith;
    Color   fog, mist;
    float   night;
} Key;

/* Colours in between are mixed. The last entry leads on to the first. */
static const Key KEYS[] = {
    {  0.0f, { 0.57f, 0.65f, 0.84f }, { 0.012f, 0.016f, 0.027f }, {  9, 12, 17, 255 }, { 19, 23, 30, 255 }, 1.0f },
    {  4.5f, { 0.57f, 0.65f, 0.84f }, { 0.012f, 0.016f, 0.027f }, {  9, 12, 17, 255 }, { 19, 23, 30, 255 }, 1.0f },
    {  6.0f, { 1.30f, 1.36f, 1.48f }, { 0.080f, 0.096f, 0.118f }, { 35, 41, 49, 255 }, { 49, 56, 64, 255 }, 0.25f },
    {  7.5f, { 2.35f, 2.42f, 2.48f }, { 0.215f, 0.235f, 0.252f }, { 76, 83, 88, 255 }, { 89, 96, 101, 255 }, 0.0f },
    { 10.0f, { 3.30f, 3.35f, 3.32f }, { 0.325f, 0.342f, 0.352f }, { 110, 116, 118, 255 }, { 121, 127, 128, 255 }, 0.0f },
    { 16.0f, { 3.30f, 3.30f, 3.20f }, { 0.315f, 0.330f, 0.338f }, { 109, 113, 114, 255 }, { 120, 124, 124, 255 }, 0.0f },
    { 18.0f, { 2.25f, 2.10f, 1.94f }, { 0.190f, 0.188f, 0.196f }, { 76, 73, 72, 255 }, { 89, 86, 84, 255 }, 0.0f },
    { 19.5f, { 1.22f, 1.17f, 1.23f }, { 0.070f, 0.072f, 0.090f }, { 33, 32, 38, 255 }, { 46, 45, 52, 255 }, 0.25f },
    { 21.0f, { 0.57f, 0.65f, 0.84f }, { 0.012f, 0.016f, 0.027f }, {  9, 12, 17, 255 }, { 19, 23, 30, 255 }, 1.0f },
};
#define KEY_COUNT ((int)(sizeof KEYS / sizeof KEYS[0]))

#define SUNRISE 5.0f    /* when moon and sun change places on their way */
#define SUNSET  20.5f
#define LANTERN 0.8f

static float smooth(float t) { t = Clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

/* Low over the south, so it shows between the trees. `way` 0 rising .. 1
 * setting; half way it stands where the baked light comes from (voxel.c). */
static Vector3 on_its_way(float way, float top)
{
    const float turn = atan2f(-0.45f, 0.85f) + (way - 0.5f) * 2.2f, up = 0.10f + (top - 0.10f) * sinf(PI * Clamp(way, 0.0f, 1.0f));
    return Vector3Normalize((Vector3){ sinf(turn), up, cosf(turn) });
}

float daylight_hour(const SimState *s, float alpha)
{
    const u32 day = s->tick % VILLAGE_DAY_TICKS;
    return fmodf(((float)day + alpha) / (float)VILLAGE_HOUR_TICKS + (float)VILLAGE_DAWN, 24.0f);
}

Daylight daylight_at(float hour)
{
    hour = fmodf(fmodf(hour, 24.0f) + 24.0f, 24.0f);
    int i = KEY_COUNT - 1;
    while (i > 0 && KEYS[i].hour > hour) --i;
    const Key *a = &KEYS[i], *b = &KEYS[(i + 1) % KEY_COUNT];
    const float end = i + 1 < KEY_COUNT ? b->hour : 24.0f, k = (hour - a->hour) / (end - a->hour);

    Daylight d = {
        .light = Vector3Lerp(a->light, b->light, k), .zenith = Vector3Lerp(a->zenith, b->zenith, k),
        .fog = ColorLerp(a->fog, b->fog, k), .mist = ColorLerp(a->mist, b->mist, k), .night = Lerp(a->night, b->night, k),
    };
    const bool sun = hour >= SUNRISE && hour < SUNSET;
    const float moon_way = (hour >= SUNSET ? hour - SUNSET : hour + 24.0f - SUNSET) / (24.0f - SUNSET + SUNRISE);
    const float way = sun ? (hour - SUNRISE) / (SUNSET - SUNRISE) : moon_way;
    d.body = on_its_way(way, sun ? 0.55f : 0.30f);
    /* neither shines while they change places */
    const float shine = smooth(fminf(way, 1.0f - way) * 7.0f);
    d.halo = Vector3Scale(sun ? (Vector3){ 0.13f, 0.13f, 0.12f } : (Vector3){ 0.13f, 0.15f, 0.18f }, shine);
    d.lantern = LANTERN * smooth(d.night);
    return d;
}

Daylight daylight_timeless(void)
{
    return (Daylight){
        .light = { 1.0f, 1.0f, 1.0f }, .fog = { 18, 21, 26, 255 }, .mist = { 34, 38, 42, 255 },
        .zenith = { 0.025f, 0.030f, 0.040f }, .halo = { 0.14f, 0.16f, 0.18f },
        .body = Vector3Normalize((Vector3){ -0.45f, 0.26f, 0.85f }), .night = 1.0f,
    };
}
