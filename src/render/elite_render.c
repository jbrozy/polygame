/* elite_render.c - sigil rings, wards and name plates for elite monsters. */
#include "elite_render.h"
#include "vfx.h"
#include "../ui/ui_art.h"
#include <raymath.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>

#define PLATE_RANGE 32.0f   /* metres: farther elites keep their ring but lose the plate */

Color elite_rank_color(EliteRank rank)
{
    return rank == ELITE_RARE ? (Color){ 255, 200, 80, 255 } : (Color){ 110, 160, 255, 255 };
}

Color elite_affix_color(EliteAffix affix)
{
    const EliteAffixDef *d = elite_affix_def(affix);
    return (Color){ d->r, d->g, d->b, 255 };
}

static u32 mix(u64 x)
{
    x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27; x *= 0x94D049BB133111EBull;
    return (u32)(x ^ (x >> 31));
}

const char *elite_render_rare_name(const SimState *s, const Entity *e)
{
    static const char *HEAD[] = { "Grim", "Rot", "Hollow", "Ash", "Murk", "Bone", "Gall", "Thorn",
                                  "Wither", "Sorrow", "Blight", "Cinder", "Gloam", "Mire", "Grave", "Soot" };
    static const char *TAIL[] = { "bite", "maw", "hide", "fang", "grip", "claw", "heart", "tooth",
                                  "born", "shank", "jaw", "skull" };
    static const char *EPITHET[] = { "the Pale", "the Hungry", "the Unquiet", "of the Mire", "the Gnawer",
                                     "Grave-Kin", "the Black", "the Forsworn", "the Weeping", "the Oathless",
                                     "of the Barrows", "the Lantern-Eater" };
    u32 h = mix(s->seed ^ ((u64)e->id * 0x9E3779B97F4A7C15ull));
    static char buf[64];
    snprintf(buf, sizeof buf, "%s%s %s", HEAD[h % ARRAY_COUNT(HEAD)], TAIL[(h >> 8) % ARRAY_COUNT(TAIL)],
             EPITHET[(h >> 16) % ARRAY_COUNT(EPITHET)]);
    return buf;
}

static void flat_ring(Vector3 c, float r, float width, Color col, int segments)
{
    for (int i = 0; i < segments; ++i) {
        float a0 = (float)i / (float)segments * 2.0f * PI, a1 = (float)(i + 1) / (float)segments * 2.0f * PI;
        Vector3 i0 = { c.x + cosf(a0) * r, c.y, c.z + sinf(a0) * r };
        Vector3 i1 = { c.x + cosf(a1) * r, c.y, c.z + sinf(a1) * r };
        Vector3 o0 = { c.x + cosf(a0) * (r + width), c.y, c.z + sinf(a0) * (r + width) };
        Vector3 o1 = { c.x + cosf(a1) * (r + width), c.y, c.z + sinf(a1) * (r + width) };
        DrawTriangle3D(i0, o1, o0, col);
        DrawTriangle3D(i0, i1, o1, col);
        DrawTriangle3D(i0, o0, o1, col);   /* both faces: seen from any side */
        DrawTriangle3D(i0, o1, i1, col);
    }
}

void elite_render_aura(Vfx *vfx, const Entity *e, Vector3 pos, float time)
{
    (void)vfx;
    if (!e->elite) return;
    EliteRank rank = (EliteRank)e->elite;
    Color rc = elite_rank_color(rank);
    float r = fx_to_float(e->radius) + 0.35f;
    float h = fx_to_float(e->height);

    rlDisableDepthMask();
    BeginBlendMode(BLEND_ADDITIVE);
    /* the sigil under its feet: a slow-turning broken ring in its rank's colour */
    Vector3 foot = { pos.x, pos.y + 0.06f, pos.z };
    float pulse = 0.55f + 0.2f * sinf(time * 2.3f + (float)e->id);
    flat_ring(foot, r, 0.07f, ColorAlpha(rc, 0.55f * pulse), 40);
    for (int k = 0; k < (rank == ELITE_RARE ? 6 : 4); ++k) {
        float a = time * 0.6f + (float)k * 2.0f * PI / (rank == ELITE_RARE ? 6.0f : 4.0f);
        Vector3 tick = { foot.x + cosf(a) * (r + 0.22f), foot.y, foot.z + sinf(a) * (r + 0.22f) };
        DrawSphereEx(tick, 0.05f, 3, 4, ColorAlpha(rc, 0.8f * pulse));
    }

    /* one mote per modifier, circling the chest in that modifier's colour */
    int n = 0, count = 0;
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) count += (e->affixes >> a) & 1u;
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) {
        if (!((e->affixes >> a) & 1u)) continue;
        float ang = time * 1.7f + (float)n * 2.0f * PI / (float)PG_MAX(count, 1);
        Vector3 m = { pos.x + cosf(ang) * (r + 0.1f), pos.y + h * 0.55f + 0.15f * sinf(time * 3.0f + (float)n), pos.z + sinf(ang) * (r + 0.1f) };
        Color c = elite_affix_color((EliteAffix)a);
        DrawSphereEx(m, 0.05f, 4, 5, ColorAlpha(c, 0.95f));
        DrawSphereEx(m, 0.12f, 4, 5, ColorAlpha(c, 0.2f));
        n++;
    }

    /* the ward: a faint cold shell, and three warding circles turning about
     * it like the rings of a sigil; they thin as the ward is beaten down */
    if (e->ward_max > 0 && e->ward > 0) {
        float k = (float)e->ward / (float)e->ward_max;
        Color wc = elite_affix_color(ELITE_AFFIX_SHIELDED);
        Vector3 c = { pos.x, pos.y + h * 0.5f, pos.z };
        float shell = fmaxf(h * 0.55f, r + 0.1f);
        float flick = e->hit_flash_ticks > 0 ? 2.0f : 1.0f;
        DrawSphereEx(c, shell, 6, 10, ColorAlpha(wc, (0.03f + 0.05f * k) * flick));
        for (int ring = 0; ring < 3; ++ring) {
            rlPushMatrix();
            rlTranslatef(c.x, c.y, c.z);
            rlRotatef(time * (30.0f + 12.0f * (float)ring) + (float)ring * 60.0f, 0, 1, 0);
            rlRotatef(55.0f + (float)ring * 35.0f, 1, 0, 0);
            DrawCircle3D((Vector3){ 0 }, shell * (1.0f - 0.04f * (float)ring), (Vector3){ 1, 0, 0 }, 90.0f,
                         ColorAlpha(wc, (0.15f + 0.45f * k) * flick));
            rlPopMatrix();
        }
    }
    EndBlendMode();
    rlEnableDepthMask();
    if (vfx) vfx_elite_aura(vfx, pos, h, e);
}

/* ----------------------------------------------------------------- plates */

static void text_rim(const char *t, int x, int y, int size, Color c)
{
    Color rim = ColorAlpha(BLACK, 0.75f * (float)c.a / 255.0f);
    ui_label(t, x - 1, y, size, rim); ui_label(t, x + 1, y, size, rim);
    ui_label(t, x, y - 1, size, rim); ui_label(t, x, y + 1, size, rim);
    ui_label(t, x, y, size, c);
}

static void draw_plate(const SimState *s, const Entity *e, Camera3D cam)
{
    Vector3 head = { fx_to_float(e->pos.x), fx_to_float(e->pos.y + e->height) + 0.55f, fx_to_float(e->pos.z) };
    Vector3 to = Vector3Subtract(head, cam.position);
    float dist = Vector3Length(to);
    if (dist > PLATE_RANGE || Vector3DotProduct(to, Vector3Subtract(cam.target, cam.position)) <= 0.0f) return;
    float fade = dist < PLATE_RANGE - 6.0f ? 1.0f : (PLATE_RANGE - dist) / 6.0f;
    Vector2 sp = GetWorldToScreen(head, cam);
    int scale = GetScreenHeight() >= 1000 ? 2 : 1;   /* text in 720p pixels, doubled from 1080p */

    EliteRank rank = (EliteRank)e->elite;
    const MobDef *d = mob_def((MobKind)e->mob_kind);
    char name[96];
    if (rank == ELITE_RARE) snprintf(name, sizeof name, "%s", elite_render_rare_name(s, e));
    else if (e->corruption) snprintf(name, sizeof name, "%s %s", corruption_def((Corruption)e->corruption)->prefix, d->name);
    else snprintf(name, sizeof name, "%s", d->name);

    /* health and ward under the name */
    int bw = 70 * scale, bh = 5 * scale;
    int bx = (int)sp.x - bw / 2, by = (int)sp.y;
    DrawRectangle(bx - 1, by - 1, bw + 2, bh + 2, ColorAlpha(BLACK, 0.7f * fade));
    float hk = e->max_health > 0 ? Clamp((float)e->health / (float)e->max_health, 0.0f, 1.0f) : 0.0f;
    DrawRectangle(bx, by, (int)((float)bw * hk), bh, ColorAlpha((Color){ 190, 40, 40, 255 }, fade));
    if (e->ward_max > 0 && e->ward > 0) {
        float wk = (float)e->ward / (float)e->ward_max;
        DrawRectangle(bx, by, (int)((float)bw * wk), bh / 2 + 1, ColorAlpha(elite_affix_color(ELITE_AFFIX_SHIELDED), 0.9f * fade));
    }

    int ns = 15 * scale;
    int nw = ui_label_width(name, ns);
    int ny = by - ns - 3 * scale;
    text_rim(name, (int)sp.x - nw / 2, ny, ns, ColorAlpha(elite_rank_color(rank), fade));

    /* the modifiers, each in its own colour, on the line above */
    int as = 12 * scale, gap = 7 * scale, total = 0, count = 0;
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a)
        if ((e->affixes >> a) & 1u) { total += ui_label_width(elite_affix_def((EliteAffix)a)->name, as); count++; }
    if (count == 0) return;
    total += gap * (count - 1);
    int x = (int)sp.x - total / 2, ay = ny - as - 2 * scale;
    for (u32 a = 0; a < ELITE_AFFIX_COUNT; ++a) {
        if (!((e->affixes >> a) & 1u)) continue;
        const char *t = elite_affix_def((EliteAffix)a)->name;
        text_rim(t, x, ay, as, ColorAlpha(elite_affix_color((EliteAffix)a), fade));
        x += ui_label_width(t, as) + gap;
    }
}

void elite_render_plates(const SimState *s, Camera3D cam)
{
    for (u32 i = 0; i < s->entity_count; ++i) {
        const Entity *e = &s->entities[i];
        if (e->kind != ENTITY_MOB || !e->elite || e->team != TEAM_MONSTER) continue;
        if (e->flags & ENTITY_FLAG_REMOVE || e->health <= 0) continue;
        draw_plate(s, e, cam);
    }
}
