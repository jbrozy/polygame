#include "villager_render.h"
#include "figure_render.h"
#include "person_look.h"
#include "villager_props.h"
#include "voxel.h"
#include "world_render.h"
#include "../platform/jobs.h"
#include "../sim/party.h"
#include "../world/village_plan.h"

#include <math.h>
#include <raymath.h>
#include <stdlib.h>
#include <string.h>

#define SEEN_FROM 150.0f   /* further off nobody can make out a person */
#define NEAR      26.0f    /* so close feet find the ground and cloth swings */

typedef struct Figure {
    Person person;
    float  lie;          /* 0 on their feet .. 1 in bed */
} Figure;

static struct {
    Site   whose[VILLAGE_SLOTS];   /* the settlement the figures of a slot belong to */
    Figure who[VILLAGE_SLOTS][VILLAGE_MAX_PEOPLE];
} folk;

static void forget(Figure *f)
{
    person_undress(&f->person);
    memset(f, 0, sizeof *f);
}

void villager_render_unload(void)
{
    figure_render_wait();
    for (int s = 0; s < VILLAGE_SLOTS; ++s) for (int i = 0; i < VILLAGE_MAX_PEOPLE; ++i) forget(&folk.who[s][i]);
    villager_props_unload();
    memset(&folk, 0, sizeof folk);
}

/* ------------------------------------------------------------------- looks */

static void dress(Figure *f, const VillageState *v, u32 who, u32 age)
{
    const Villager *p = &v->who[who];
    const u32 seed = v->site.layout_seed ^ who * 7919u ^ (u32)p->look << 16 ^ (u32)p->name << 24;
    const PersonLook look = person_look_villager((VillageJob)p->job, p->female != 0, age / 4 * 4, seed);
    person_dress(&f->person, &look);
}

static float scale_of(const Villager *p, u32 age)
{
    float grown = age >= 18 ? 1.0f : 0.5f + 0.5f * (float)age / 18.0f;
    return grown * (p->female ? 0.95f : 1.0f) * (0.96f + 0.08f * (float)(p->look % 9) / 8.0f);
}

/* ------------------------------------------------------------------- deeds */

static float wrap_pi(float a)
{
    while (a > PI) a -= 2.0f * PI;
    while (a < -PI) a += 2.0f * PI;
    return a;
}

/* Work at the place itself, and with what. */
static const struct { u8 clip, tool, left; } TRADES[JOB_COUNT] = {
    [JOB_CHILD]      = { CLIP_IDLE, 0, 0 },
    [JOB_FARMER]     = { CLIP_HOE, PERSON_TOOL_HOE, 0 },
    [JOB_CARPENTER]  = { CLIP_HAMMER, PERSON_TOOL_HAMMER, 0 },
    [JOB_WOODCUTTER] = { CLIP_CHOP, PERSON_TOOL_AXE, 0 },
    [JOB_HERBALIST]  = { CLIP_GATHER, PERSON_TOOL_BASKET, 0 },
    [JOB_WATCH]      = { CLIP_IDLE, PERSON_TOOL_SPEAR, 0 },
    [JOB_PRIEST]     = { CLIP_BLESS, 0, 0 },
    [JOB_WASHER]     = { CLIP_SCRUB, 0, 0 },
    [JOB_ELDER]      = { CLIP_IDLE, PERSON_TOOL_STICK, 0 },
    [JOB_SMITH]      = { CLIP_HAMMER, PERSON_TOOL_HAMMER, PERSON_TOOL_TONGS },
    [JOB_INNKEEPER]  = { CLIP_STIR, PERSON_TOOL_LADLE, 0 },
    [JOB_LIBRARIAN]  = { CLIP_READ, 0, PERSON_TOOL_BOOK },
    [JOB_MERCHANT]   = { CLIP_CRY, 0, 0 },
    [JOB_WEAVER]     = { CLIP_WEAVE, 0, 0 },
};

static const u8 CARRIED[CARRY_COUNT] = {
    [CARRY_GRAIN]  = CLIP_CARRY_SHOULDER, [CARRY_PLANKS] = CLIP_CARRY_SHOULDER, [CARRY_WOOD]  = CLIP_CARRY_ARMS, [CARRY_CLOTH] = CLIP_CARRY_ARMS,
    [CARRY_BUNDLE] = CLIP_CARRY_PACK,     [CARRY_WATER]  = CLIP_CARRY_SIDE,     [CARRY_HERBS] = CLIP_CARRY_SIDE, [CARRY_TOOLS] = CLIP_CARRY_SIDE,
    [CARRY_MUG]    = CLIP_CARRY_FRONT,
};

/* They speak in turns of three seconds, as the words over them do. */
static PersonClip talk_of(const Villager *p, u32 who, float time)
{
    const bool speaks = ((u32)(time / 3.0f) & 1u) == (who < p->with ? 0u : 1u);
    switch ((TalkTone)p->tone) {
    case TALK_QUARREL: return speaks ? CLIP_QUARREL : CLIP_SCORN;
    case TALK_WARM:    return speaks ? CLIP_WARM : CLIP_LISTEN;
    case TALK_PEACE:   return CLIP_PEACE;
    default:           return speaks ? CLIP_TALK : CLIP_LISTEN;
    }
}

/* How somebody stands about: a habit, and now and then another one. */
static PersonClip stand_of(const Villager *p, float t)
{
    static const u8 WAYS[4] = { CLIP_IDLE, CLIP_AKIMBO, CLIP_IDLE, CLIP_FOLDED };
    if (p->job == JOB_CHILD) return CLIP_IDLE;
    return (PersonClip)WAYS[(p->look + (u32)(t / 13.0f)) & 3u];
}

static PersonAct act_of(const SimState *s, const VillageState *v, u32 who, float time)
{
    const Villager *p = &v->who[who];
    const float t = time + (float)who * 1.7f;
    PersonAct a = { .clip = stand_of(p, t), .hands = CLIP_IDLE, .tempo = 1.0f };
    const bool works = p->deed == DEED_WORK, there = p->there && !p->held;

    if (p->carry != CARRY_NONE && p->carry < CARRY_COUNT) {
        a.hands = (PersonClip)CARRIED[p->carry];
        a.tool = p->carry == CARRY_WATER ? PERSON_TOOL_BUCKET : p->carry == CARRY_HERBS ? PERSON_TOOL_BASKET : PERSON_TOOL_NONE;
    }
    if (p->held) a.clip = fmodf(t, 7.0f) < 4.5f ? CLIP_TALK : CLIP_LISTEN;
    else if (there) switch ((VillageDeed)p->deed) {
    case DEED_WORK:
        a.clip = p->job == JOB_WATCH || p->job == JOB_CHILD ? a.clip : (PersonClip)TRADES[p->job].clip;
        if (p->job == JOB_MERCHANT && fmodf(t, 12.0f) > 7.0f) a.clip = CLIP_BECKON;
        if (a.clip != CLIP_IDLE && p->job != JOB_WATCH) a.hands = CLIP_IDLE;
        break;
    case DEED_TALK:  if (v->who[p->with].there) a.clip = talk_of(p, who, time); break;
    case DEED_EAT:   a.clip = CLIP_EAT; a.hands = CLIP_IDLE; break;
    case DEED_SLEEP: a.clip = CLIP_SLEEP; a.hands = CLIP_IDLE; break;
    case DEED_HIDE:  a.clip = CLIP_COWER; a.hands = CLIP_IDLE; break;
    case DEED_PRAY:  a.clip = CLIP_PRAY; a.hands = CLIP_IDLE; break;
    case DEED_DRINK: a.clip = CLIP_DRINK; a.hands = CLIP_IDLE; break;
    case DEED_FEAST: a.clip = CLIP_DANCE; a.hands = CLIP_IDLE; break;
    default: break;
    }

    /* tools: at work and on the way there; the watch and the old never let go */
    const bool lies = a.clip == CLIP_SLEEP || a.clip == CLIP_EAT || a.clip == CLIP_COWER || a.clip == CLIP_PRAY;
    if ((p->job == JOB_WATCH || p->job == JOB_ELDER) && !lies && a.clip != CLIP_DANCE && p->carry == CARRY_NONE) {
        a.tool = (PersonTool)TRADES[p->job].tool;
        a.hands = p->job == JOB_WATCH ? CLIP_GUARD : CLIP_CARRY_STICK;
    } else if (works && p->carry == CARRY_NONE && p->job != JOB_WATCH) {
        a.tool = (PersonTool)TRADES[p->job].tool;
        if (there) a.left = (PersonTool)TRADES[p->job].left;
        else if (a.tool != PERSON_TOOL_NONE) a.hands = a.tool == PERSON_TOOL_HOE ? CLIP_CARRY_STICK : CLIP_CARRY_SIDE;
    }

    /* how they carry themselves */
    a.tempo = 1.0f + ((float)p->trait[TRAIT_DILIGENCE] - 128.0f) / 900.0f;   /* the busy step out */
    if (p->job == JOB_CHILD) a.tempo *= 1.15f;
    if (p->job == JOB_ELDER || p->age_at_start >= 66) { a.tempo *= 0.88f; a.stoop = 9.0f; }
    const u32 hour = village_hour(s->tick);
    if (p->quirk == QUIRK_DRINKER && !lies && (p->deed == DEED_DRINK || hour >= 21 || hour < 2)) a.reel = 0.8f;   /* one too many */
    return a;
}

/* --------------------------------------------------------------- foresight */

#define FORESIGHT 230.0f   /* metres to the edge: half a minute's walk before the sim wakes them */

/* A plan is a pure function of seed and site, so a worker may make it: early
 * or late changes nothing for the sim. */
typedef struct Foresight { u64 seed; Site site; PlanCache *plan; } Foresight;

static bool foreseeing;   /* one at a time is plenty */

static void foresee(void *data, int worker)
{
    (void)worker;
    Foresight *f = data;
    f->plan = village_plan_make(f->seed, &f->site);
}

static void foreseen(void *data)
{
    Foresight *f = data;
    village_plan_adopt(f->plan);
    free(f);
    foreseeing = false;
}

void villager_render_prepare(JobPool *jobs, const SimState *sim)
{
    if (!jobs || foreseeing || sim->dungeon.active) return;
    for (u32 s = 0; s < sim->player_count; ++s) {
        Vec3fx at = sim_seat_entity(sim, s)->pos;
        i32 cx = at.x >> (FX_SHIFT + SITE_CELL_SHIFT), cz = at.z >> (FX_SHIFT + SITE_CELL_SHIFT);
        Site site, next = { 0 };
        float best = FORESIGHT;
        for (i32 j = cz - 3; j <= cz + 3; ++j)
            for (i32 i = cx - 3; i <= cx + 3; ++i) {
                if (!village_in_cell(sim->world_seed, i, j, &site)) continue;
                float d = hypotf(fx_to_float(site.x - at.x), fx_to_float(site.z - at.z)) - fx_to_float(site.radius);
                if (d >= best || village_plan_known(sim->world_seed, &site)) continue;
                best = d;
                next = site;
            }
        if (next.kind == SITE_NONE) continue;
        Foresight *f = malloc(sizeof *f);
        if (!f) return;
        *f = (Foresight){ .seed = sim->world_seed, .site = next };
        foreseeing = jobs_submit(jobs, 0, foresee, foreseen, f);
        if (!foreseeing) free(f);
        return;
    }
}

/* ----------------------------------------------------------------- drawing */

static float ground_at(const void *ctx, float x, float y, float z, Vector3 *normal) { return world_render_ride(((const SimState *)ctx)->world_seed, x, y, z, normal); }
static float tread_at(const void *ctx, float x, float y, float z) { return world_render_tread(((const SimState *)ctx)->world_seed, x, y, z); }

/* The notice board by the well, standing on the ground. */
static Vector3 board_foot(const SimState *s, const VillageState *v, float *yaw)
{
    fx x, z;
    Angle a;
    village_board_at(s, v, &x, &z, &a);
    *yaw = angle_to_radians(a);
    return (Vector3){ fx_to_float(x), world_render_stand(s->world_seed, fx_to_float(x), fx_to_float(z)), fx_to_float(z) };
}

static void draw_board(const SimState *s, const VillageState *v, const Culler *culler)
{
    float yaw;
    Vector3 at = board_foot(s, v, &yaw);
    villager_props_draw_board(culler, MatrixMultiply(MatrixRotateY(yaw + PI), MatrixTranslate(at.x, at.y, at.z)));   /* its face towards whoever stands at the well */
}

bool villager_render_board_top(const SimState *s, Vector3 *out)
{
    const VillageState *v = village_here(s);
    if (!v || s->dungeon.active) return false;
    float yaw;
    *out = board_foot(s, v, &yaw);
    out->y += 2.1f;
    return true;
}

static void draw_villager(const SimState *s, const VillageState *v, const Villager *b, u32 who, Figure *f, float t, Camera3D cam, const Culler *culler, Vector3 player, float time, float dt)
{
    const Villager *p = &v->who[who];
    const u32 age = villager_age(s, p);
    PersonAct a = act_of(s, v, who, time);
    a.scale = scale_of(p, age);
    a.pos = (Vector3){ Lerp(fx_to_float(b->x), fx_to_float(p->x), t), Lerp(fx_to_float(b->y), fx_to_float(p->y), t), Lerp(fx_to_float(b->z), fx_to_float(p->z), t) };
    a.yaw = angle_to_radians(b->yaw) + wrap_pi(angle_to_radians((Angle)(p->yaw - b->yaw))) * t;
    const float dx = player.x - a.pos.x, dz = player.z - a.pos.z;
    if (p->held) a.yaw = atan2f(dx, dz);   /* the sim stands still behind an open panel */

    /* somebody idle looks up when the mage walks by, talkers look at each other */
    const bool busy = p->deed == DEED_TALK || p->deed == DEED_WORK || p->deed == DEED_HIDE || p->deed == DEED_PRAY || p->deed == DEED_SLEEP;
    a.look_at = (Vector3){ player.x, player.y + 1.6f, player.z };
    a.looks = p->held || (!busy && dx * dx + dz * dz < 30.0f);
    if (p->deed == DEED_TALK && p->there && !p->held && v->who[p->with].there) {
        const Person *other = &folk.who[v - s->villages.slot][p->with].person;
        a.looks = other->seen;
        a.look_at = Vector3Subtract(person_crown(other), (Vector3){ 0, 0.2f, 0 });
    }

    const Vector3 to = Vector3Subtract(a.pos, cam.position);
    const float far = Vector3Length(to);
    a.near = far < NEAR;
    a.hidden = far > SEEN_FROM || (far > 4.0f && Vector3DotProduct(to, Vector3Subtract(cam.target, cam.position)) < 0.0f);
    if (!villager_inside(p)) a.ground = (Ground){ .height = ground_at, .block_top = voxel_look() ? tread_at : NULL, .ctx = s };
    if (!villager_inside(p) && !a.near) a.pos.y = world_render_ride(s->world_seed, a.pos.x, a.pos.y, a.pos.z, NULL);

    /* into bed from beside it (buildings: a bed stands 1.25 m off its spot) */
    const bool sleeps = a.clip == CLIP_SLEEP;
    f->lie = Clamp(f->lie + (sleeps ? dt : -dt) * 1.4f, 0.0f, 1.0f);
    if (!f->person.seen) f->lie = sleeps ? 1.0f : 0.0f;
    if (sleeps) a.ground.height = NULL;
    if (f->lie > 0.0f && village_plan(s->world_seed, &v->site)->place[p->place].kind == PLACE_BED) {
        const float in = f->lie * f->lie * (3.0f - 2.0f * f->lie);
        a.pos.x += sinf(a.yaw) * 1.25f * in;
        a.pos.z += cosf(a.yaw) * 1.25f * in;
        a.pos.y += 0.5f * in;
        a.yaw -= 0.5f * PI * in;
    }

    person_move(&f->person, &a, time, dt);
    if (a.hidden) return;
    dress(f, v, who, age);
    person_draw(&f->person, &a, culler);
    if (p->carry != CARRY_NONE && p->carry < CARRY_COUNT && a.tool == PERSON_TOOL_NONE && a.clip != CLIP_SLEEP) villager_props_draw(&f->person, (Carry)p->carry, culler);
}

static void draw_settlement(const SimState *prev, const SimState *s, u32 slot, float t, Camera3D cam, const Culler *culler, Vector3 player, float time, float dt)
{
    const VillageState *v = &s->villages.slot[slot], *before = &prev->villages.slot[slot];
    float cx = fx_to_float(v->site.x) - cam.position.x, cz = fx_to_float(v->site.z) - cam.position.z;
    bool other = folk.whose[slot].cell_x != v->site.cell_x || folk.whose[slot].cell_z != v->site.cell_z || folk.whose[slot].layout_seed != v->site.layout_seed;
    bool far_off = !village_lives(v) || !v->awake || hypotf(cx, cz) > SEEN_FROM + 70.0f;
    if (other || far_off) {
        for (int i = 0; i < VILLAGE_MAX_PEOPLE; ++i) if (folk.who[slot][i].person.seen) forget(&folk.who[slot][i]);
        folk.whose[slot] = v->site;
    }
    if (far_off) return;
    draw_board(s, v, culler);

    bool same_run = before->count == v->count && prev->seed == s->seed && before->site.cell_x == v->site.cell_x && before->site.cell_z == v->site.cell_z;
    for (u32 i = 0; i < v->count; ++i) {
        Figure *f = &folk.who[slot][i];
        if (v->who[i].gone) { if (f->person.seen) forget(f); continue; }   /* left for good */
        draw_villager(s, v, same_run ? &before->who[i] : &v->who[i], i, f, t, cam, culler, player, time, dt);
    }
}

void villager_render_draw(const SimState *prev, const SimState *s, float t, Camera3D cam, const Culler *culler, Vector3 player, float time, float dt)
{
    if (s->dungeon.active) return;
    for (u32 slot = 0; slot < VILLAGE_SLOTS; ++slot) draw_settlement(prev, s, slot, t, cam, culler, player, time, dt);
}

bool villager_render_over_head(const SimState *s, u32 who, Vector3 *out)
{
    const VillageState *v = village_here(s);
    if (!v || who >= v->count) return false;
    const Person *p = &folk.who[v - s->villages.slot][who].person;
    if (!p->seen) return false;
    *out = Vector3Add(person_crown(p), (Vector3){ 0, 0.16f, 0 });
    return true;
}
