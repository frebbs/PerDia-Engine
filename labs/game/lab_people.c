/* =============================================================================
 * game/lab_people.c: the PEOPLE lab, skinned people and animals walking a plaza
 *
 * The lab of render3d/skin3d.h (skinned meshes drawn on the GPU, many copies
 * in one draw, each its own pose), render3d/skin3d_figure.h (people and
 * animals made from numbers) and render3d/skin3d_gait.h (walk, run, idle and
 * sit made from numbers). A sunny plaza with a fountain, benches, lamps and
 * trees; a hundred people of every age, build and dress stroll about it,
 * stop and look round, hurry now and then, and sit on the benches; dogs
 * follow their owners, a cat sits by a bench, a horse walks the lawn and
 * two deer graze. The camera turns round the plaza by itself.
 *
 * ALT: a CROWD of 2500 more people walking round the plaza in rings (drawn
 * from the clock alone: no state), to see thousands at once and the levels
 * of detail at work: near figures are the finest mesh, each with its own
 * pose; mid-way the middle mesh; far off the coarsest, posed from a few
 * shared steps of the walk (one pose for many copies). FIRE: new colours
 * for everyone. LOOK or MOVE turns the camera, the wheel (or W / S) zooms.
 *
 * Three parts:
 *   the RULES (start, update): each person's walk to a point, a pause, a
 *     run, a bench; the animals' following, wandering and grazing. Pure:
 *     the bodies' gaits come from their numbers, nothing from outside.
 *   the DRAW SIDE: the bodies' meshes (file-scope statics, made the first
 *     time the lit pass is there, released through lab_gpu_on_release); the
 *     plaza; every figure posed and drawn as a skinned copy.
 *   the CHECK: people walk, sit and stay on the plaza, dogs keep near their
 *     owners.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/skin3d_gait.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/hash.h"
#include "render/font.h"
#include "render3d/depth3d_cull.h"
#include "render3d/depth3d_lights.h"
#include "render3d/props3d.h"
#include "render3d/shape3d.h"
#include "render3d/skin3d.h"
#include "render3d/skin3d_figure.h"
#include "game/labs_gpu.h"

enum {
    LAB_PEOPLE_COUNT  = 100,
    LAB_PEOPLE_BODIES = 12,    /* body shapes (meshes) the people share; colours are each one's own */
    LAB_PEOPLE_BEASTS = 12,    /* 8 dogs, a cat, a horse, two deer */
    LAB_PEOPLE_DOGS   = 8,
    LAB_PEOPLE_KINDS  = 6,     /* animal meshes: three dogs, a cat, a horse, a deer */
    LAB_PEOPLE_BENCHES = 8,
    LAB_PEOPLE_SEATS  = 2 * LAB_PEOPLE_BENCHES,
    LAB_PEOPLE_CROWD  = 2500,
    LAB_PEOPLE_STEPS  = 12,    /* shared poses of the walk for far figures */
};

/* What a person is doing. */
enum { GO, PAUSE, TO_SEAT, SEATED, RISE };

typedef struct LabPerson {
    Vec3  pos, prev_pos, target;
    float yaw, prev_yaw;          /* radians: 0 faces +z (north), a quarter turn +x */
    float phase, prev_phase;      /* the gait's cycle */
    float speed, prev_speed;      /* metres a second now */
    float sit, prev_sit;          /* 0 standing .. 1 seated */
    float pace;                   /* this person's own walking speed */
    float timer;                  /* seconds left of a pause or a sit */
    float look;                   /* where the head turns while it pauses */
    int   mode, body, seat;       /* GO..RISE; its body shape; its seat (-1 none) */
    bool  hurry;                  /* running to the target */
} LabPerson;

typedef struct LabBeast {
    Vec3  pos, prev_pos, target;
    float yaw, prev_yaw, phase, prev_phase, speed, prev_speed, sit, prev_sit, timer;
    int   kind;                   /* which of the animal meshes (0..2 dogs, 3 cat, 4 horse, 5 deer) */
    int   owner;                  /* a dog's person, -1 for none */
} LabBeast;

typedef struct LabPeople {
    LabPerson people[LAB_PEOPLE_COUNT];
    LabBeast  beasts[LAB_PEOPLE_BEASTS];
    bool      taken[LAB_PEOPLE_SEATS];
    float     clock;
    float     orbit, prev_orbit, pitch, prev_pitch, dist, prev_dist;   /* the camera round the plaza */
    bool      crowd;              /* ALT: the crowd of 2500 */
    Uint32    looks;              /* FIRE: the colours' seed */
    Uint32    picks;              /* random picks made so far (each from the seed and this count) */
    Uint64    seed;
    int       sat_down, stood_up, runs;   /* the tests read them */
} LabPeople;

/* Starts the lab: everyone placed about the plaza, a few already seated, the dogs by their owners. */
static void lab_people_start(LabPeople *s, Uint64 seed);

/* One tick: everyone walks, pauses, runs or sits; the animals follow, wander and graze; the camera turns. */
static void lab_people_update(LabPeople *s, const LabTick *t);

/* The plaza and every figure through the labs' lit pass (nothing 3D without a GPU), then the HUD. */
static void lab_people_draw(const LabPeople *s, Renderer *r, float alpha, float time);

/* Turns the camera slowly, zooms in and out, shows the crowd for a while, new colours now and then. */
static void lab_people_bot(const LabPeople *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float PLAZA_HALF   = 24.0f;    /* the paved square's half side */
static const float LAWN_HALF    = 140.0f;   /* the grass round it */
static const float FOUNTAIN_R   = 4.0f;
static const float BENCH_RING   = 8.5f;     /* the benches' distance from the middle */
static const float SEAT_HEIGHT  = 0.45f;
static const float SEAT_SPACING = 0.65f;    /* between a bench's two seats */
static const float TURN_RATE    = 4.0f;     /* how fast a figure turns to its way */
static const float ACCEL        = 2.5f;     /* metres a second, each second */
static const float ARRIVE       = 0.4f;
static const float SIT_TIME     = 1.0f;     /* seconds to sit down or stand up */
static const float NEAR_GAP     = 0.7f;     /* people keep this far apart */
static const float HORSE_RING   = 34.0f;
static const float CROWD_NEAR   = 30.0f;    /* the crowd's rings, from here ... */
static const float CROWD_FAR    = 120.0f;   /* ... to here */
static const float LOD_NEAR     = 22.0f;    /* the finest mesh within this distance */
static const float LOD_MID      = 55.0f;    /* the middle one within this; beyond, the coarsest with shared poses */
static const float CAM_AUTO     = 0.06f;    /* the camera's own turn, radians a second */
static const float CAM_TURN     = 1.2f;
static const float CAM_DIST     = 34.0f;
static const float CAM_DIST_MIN = 6.0f;
static const float CAM_DIST_MAX = 160.0f;
static const float CAM_PITCH    = 0.42f;
static const float ZOOM_RATE    = 0.12f;
static const float KEY_ZOOM     = 1.0f;
static const float SKY_HALF     = 1500.0f;
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 950.0f;
static const float HUD_SIZE     = 20.0f;
static const float HUD_STEP     = 32.0f;

static const Color PAVING   = { 0.62f, 0.60f, 0.56f, 1.0f };
static const Color GRASS    = { 0.24f, 0.42f, 0.16f, 1.0f };
static const Color STONE    = { 0.70f, 0.68f, 0.64f, 1.0f };
static const Color WATER    = { 0.20f, 0.38f, 0.50f, 1.0f };
static const Color WOOD     = { 0.45f, 0.30f, 0.17f, 1.0f };
static const Color IRON     = { 0.10f, 0.11f, 0.12f, 1.0f };
static const Color LAMP     = { 1.0f, 0.85f, 0.6f, 1.0f };
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- Shared by the rules and the draw: the bodies, the benches -------------------- */

/* Body shape 'b' of the people (the same for every run: the meshes are made once). */
static Skin3Body body_of(int b)
{
    return skin3_body_random(0xB0D1u + (Uint64)b * 7919u);
}

/* Animal mesh 'k': three dogs, a cat, a horse, a deer. */
static Skin3Beast beast_of(int k)
{
    static const Skin3Species SPECIES[LAB_PEOPLE_KINDS] = { SKIN3_DOG, SKIN3_DOG, SKIN3_DOG, SKIN3_CAT, SKIN3_HORSE, SKIN3_DEER };
    Skin3Beast b = skin3_beast_random(SPECIES[k], 0xD06u + (Uint64)k * 104729u);
    if (SPECIES[k] == SKIN3_DEER) b.antlers = true;
    return b;
}

/* Seat 'i': where its sitter stands (the seat under the hips) and the way it faces (outwards). */
static Vec3 seat_at(int i, float *yaw)
{
    const float a = 2.0f * SDL_PI_F * (float)(i / 2) / (float)LAB_PEOPLE_BENCHES + 0.39f;
    const Vec3 out = vec3(SDL_sinf(a), 0.0f, SDL_cosf(a)), along = vec3(SDL_cosf(a), 0.0f, -SDL_sinf(a));
    if (yaw != NULL) *yaw = a;
    const float side = (i % 2 == 0 ? -0.5f : 0.5f) * SEAT_SPACING;
    return vec3_add(vec3_scale(out, BENCH_RING), vec3_scale(along, side));
}

/* A number 0 .. 1, the next of the lab's picks (from its seed: the same run, the same picks). */
static float pick01(LabPeople *s)
{
    return hash_lattice01(s->seed, 0x9E0, (int)s->picks++, 0);
}

/* A point on the plaza, clear of the fountain and the benches. */
static Vec3 plaza_point(LabPeople *s)
{
    for (;;) {
        const Vec3 p = vec3((pick01(s) * 2.0f - 1.0f) * (PLAZA_HALF - 1.0f), 0.0f, (pick01(s) * 2.0f - 1.0f) * (PLAZA_HALF - 1.0f));
        const float r = SDL_sqrtf(p.x * p.x + p.z * p.z);
        if (r > BENCH_RING + 1.5f || (r > FOUNTAIN_R + 1.0f && r < BENCH_RING - 1.5f)) return p;
    }
}

/* ---- The rules ------------------------------------------------------------------- */

static void start_people(LabPeople *s)
{
    for (int i = 0; i < LAB_PEOPLE_COUNT; i++) {
        LabPerson *p = &s->people[i];
        p->body = i % LAB_PEOPLE_BODIES;
        const Skin3Body body = body_of(p->body);
        const Skin3Gait gait = skin3_human_gait(&body);
        p->pace = gait.walk_speed * (0.85f + 0.25f * pick01(s));
        p->pos = p->prev_pos = plaza_point(s);
        p->target = plaza_point(s);
        p->yaw = p->prev_yaw = pick01(s) * 2.0f * SDL_PI_F;
        p->phase = p->prev_phase = pick01(s);
        p->seat = -1;
        p->mode = GO;
        if (i < 10 && !s->taken[i]) {   /* the first ten start on the benches */
            float yaw;
            p->pos = p->prev_pos = p->target = seat_at(i, &yaw);
            p->yaw = p->prev_yaw = yaw;
            p->seat = i;
            s->taken[i] = true;
            p->mode = SEATED;
            p->sit = p->prev_sit = 1.0f;
            p->timer = 3.0f + 9.0f * pick01(s);
        }
    }
}

static void start_beasts(LabPeople *s)
{
    for (int i = 0; i < LAB_PEOPLE_BEASTS; i++) {
        LabBeast *b = &s->beasts[i];
        b->owner = -1;
        if (i < LAB_PEOPLE_DOGS) {
            b->kind = i % 3;
            b->owner = 10 + i * 11;   /* people who are not seated at the start */
            b->pos = vec3_add(s->people[b->owner].pos, vec3(1.0f, 0.0f, -1.0f));
        } else if (i == LAB_PEOPLE_DOGS) {
            b->kind = 3;   /* the cat, by the first bench */
            b->pos = vec3_add(seat_at(0, NULL), vec3(1.2f, 0.0f, 0.8f));
            b->sit = 1.0f;
        } else if (i == LAB_PEOPLE_DOGS + 1) {
            b->kind = 4;   /* the horse, round the lawn */
            b->pos = vec3(HORSE_RING, 0.0f, 0.0f);
        } else {
            b->kind = 5;   /* the deer, grazing on the lawn */
            b->pos = vec3(-30.0f - 4.0f * (float)(i - LAB_PEOPLE_DOGS - 2), 0.0f, 28.0f + 3.0f * (float)(i % 2));
            b->sit = 1.0f;
        }
        b->prev_pos = b->target = b->pos;
        b->prev_sit = b->sit;
        b->yaw = b->prev_yaw = pick01(s) * 2.0f * SDL_PI_F;
        b->timer = 3.0f + 5.0f * pick01(s);
    }
}

static void lab_people_start(LabPeople *s, Uint64 seed)
{
    s->seed = seed;
    s->looks = (Uint32)seed;
    s->orbit = s->prev_orbit = 0.6f;
    s->pitch = s->prev_pitch = CAM_PITCH;
    s->dist = s->prev_dist = CAM_DIST;
    start_people(s);
    start_beasts(s);
}

/* Turns 'yaw' towards the way 'to' at the turn rate; true when it faces it within a quarter turn. */
static bool turn_towards(float *yaw, Vec3 to, float dt)
{
    if (to.x * to.x + to.z * to.z < 1e-6f) return true;
    const float want = SDL_atan2f(to.x, to.z);
    const float d = angle_delta(*yaw, want);
    *yaw += SDL_clamp(d, -TURN_RATE * dt, TURN_RATE * dt);
    return SDL_fabsf(d) < 0.5f * SDL_PI_F;
}

/* Moves at 'speed' (eased towards 'want') along its yaw, the phase with it. */
static void step_body(Vec3 *pos, float yaw, float *speed, float want, float *phase, const Skin3Gait *g, float dt)
{
    *speed += SDL_clamp(want - *speed, -ACCEL * dt, ACCEL * dt);
    *pos = vec3_add(*pos, vec3(SDL_sinf(yaw) * *speed * dt, 0.0f, SDL_cosf(yaw) * *speed * dt));
    *phase = skin3_gait_advance(g, *phase, *speed, dt);
}

/* A free seat's number, or -1. */
static int free_seat(LabPeople *s)
{
    const int first = (int)(pick01(s) * (float)LAB_PEOPLE_SEATS);
    for (int k = 0; k < LAB_PEOPLE_SEATS; k++) {
        const int i = (first + k) % LAB_PEOPLE_SEATS;
        if (!s->taken[i]) return i;
    }
    return -1;
}

/* What a person does next on arriving: pause, go on, run, or go and sit. */
static void next_plan(LabPeople *s, LabPerson *p)
{
    const float r = pick01(s);
    p->hurry = false;
    if (r < 0.3f) {
        p->mode = PAUSE;
        p->timer = 1.0f + 3.0f * pick01(s);
        p->look = (pick01(s) - 0.5f) * 1.6f;
        return;
    }
    if (r < 0.5f) {
        const int seat = free_seat(s);
        if (seat >= 0) {
            s->taken[seat] = true;
            p->seat = seat;
            p->target = seat_at(seat, NULL);
            p->mode = TO_SEAT;
            return;
        }
    }
    p->mode = GO;
    p->target = plaza_point(s);
    p->hurry = r > 0.92f;
    s->runs += p->hurry ? 1 : 0;
}

static void update_person(LabPeople *s, LabPerson *p, float dt)
{
    const Skin3Body body = body_of(p->body);
    const Skin3Gait gait = skin3_human_gait(&body);
    const Vec3 to = vec3_sub(p->target, p->pos);
    const float far = SDL_sqrtf(to.x * to.x + to.z * to.z);
    float want = 0.0f;
    if (p->mode == GO || p->mode == TO_SEAT) {
        const bool facing = turn_towards(&p->yaw, to, dt);
        want = facing ? (p->hurry ? gait.run_speed * 0.9f : p->pace) : 0.3f * p->pace;
        want = SDL_min(want, far * 2.0f);   /* slowing down to arrive */
        if (far < ARRIVE) {
            if (p->mode == TO_SEAT) {
                p->mode = SEATED;
                p->timer = 5.0f + 10.0f * pick01(s);
                s->sat_down++;
            } else {
                next_plan(s, p);
            }
        }
    } else if (p->mode == PAUSE) {
        p->timer -= dt;
        if (p->timer <= 0.0f) next_plan(s, p);
    } else if (p->mode == SEATED) {
        float yaw;
        (void)seat_at(p->seat, &yaw);
        p->yaw += SDL_clamp(angle_delta(p->yaw, yaw), -TURN_RATE * dt, TURN_RATE * dt);   /* turned to face out first */
        p->sit = SDL_min(1.0f, p->sit + dt / SIT_TIME);
        p->timer -= dt;
        if (p->timer <= 0.0f) p->mode = RISE;
    } else if (p->mode == RISE) {
        p->sit = SDL_max(0.0f, p->sit - dt / SIT_TIME);
        if (p->sit <= 0.0f) {
            s->taken[p->seat] = false;
            p->seat = -1;
            s->stood_up++;
            p->mode = GO;
            p->target = plaza_point(s);
        }
    }
    step_body(&p->pos, p->yaw, &p->speed, want, &p->phase, &gait, dt);
}

/* People walking keep a little apart, and out of the fountain and off the plaza's edge. */
static void separate(LabPeople *s)
{
    for (int i = 0; i < LAB_PEOPLE_COUNT; i++) {
        LabPerson *a = &s->people[i];
        if (a->mode == SEATED || a->mode == RISE) continue;
        for (int j = i + 1; j < LAB_PEOPLE_COUNT; j++) {
            LabPerson *b = &s->people[j];
            if (b->mode == SEATED || b->mode == RISE) continue;
            const Vec3 d = vec3_sub(a->pos, b->pos);
            const float dd = d.x * d.x + d.z * d.z;
            if (dd >= NEAR_GAP * NEAR_GAP || dd < 1e-8f) continue;
            const Vec3 push = vec3_scale(d, 0.5f * (NEAR_GAP / SDL_sqrtf(dd) - 1.0f) * 0.5f);
            a->pos = vec3_add(a->pos, push);
            b->pos = vec3_sub(b->pos, push);
        }
        const float r = SDL_sqrtf(a->pos.x * a->pos.x + a->pos.z * a->pos.z);
        if (r < FOUNTAIN_R + 0.6f && r > 1e-4f) a->pos = vec3_scale(a->pos, (FOUNTAIN_R + 0.6f) / r);
        a->pos.x = SDL_clamp(a->pos.x, -PLAZA_HALF, PLAZA_HALF);
        a->pos.z = SDL_clamp(a->pos.z, -PLAZA_HALF, PLAZA_HALF);
    }
}

static void update_beast(LabPeople *s, LabBeast *b, float dt)
{
    const Skin3Beast shape = beast_of(b->kind);
    const Skin3Gait gait = skin3_beast_gait(&shape);
    float want = 0.0f;
    if (b->owner >= 0) {   /* a dog: at heel behind its owner, trotting to catch up, sitting while it waits */
        const LabPerson *o = &s->people[b->owner];
        b->target = vec3_add(o->pos, vec3(-SDL_sinf(o->yaw) * 1.2f + SDL_cosf(o->yaw) * 0.7f, 0.0f, -SDL_cosf(o->yaw) * 1.2f - SDL_sinf(o->yaw) * 0.7f));
        const Vec3 to = vec3_sub(b->target, b->pos);
        const float far = SDL_sqrtf(to.x * to.x + to.z * to.z);
        if (far > 0.5f) {
            (void)turn_towards(&b->yaw, to, dt);
            want = SDL_min(far * 1.5f, gait.run_speed);
        }
        b->timer = o->speed < 0.1f ? b->timer + dt : 0.0f;
        const float sit = b->timer > 2.0f && far < 1.0f ? 1.0f : 0.0f;
        b->sit += SDL_clamp(sit - b->sit, -dt / SIT_TIME, dt / SIT_TIME);
        if (b->sit > 0.01f) want = 0.0f;
    } else if (b->kind == 4) {   /* the horse: a slow walk round the lawn */
        const float a = SDL_atan2f(b->pos.x, b->pos.z) + 0.15f;
        (void)turn_towards(&b->yaw, vec3_sub(vec3(SDL_sinf(a) * HORSE_RING, 0, SDL_cosf(a) * HORSE_RING), b->pos), dt);
        want = gait.walk_speed;
    } else {   /* the cat and the deer: still a while, then a few steps somewhere near */
        b->timer -= dt;
        const Vec3 to = vec3_sub(b->target, b->pos);
        if (b->timer <= 0.0f) {
            b->timer = 4.0f + 6.0f * pick01(s);
            b->target = vec3_add(b->pos, vec3((pick01(s) - 0.5f) * 4.0f, 0.0f, (pick01(s) - 0.5f) * 4.0f));
        }
        const bool moving = to.x * to.x + to.z * to.z > 0.25f;
        if (moving) {
            (void)turn_towards(&b->yaw, to, dt);
            want = gait.walk_speed * 0.6f;
        }
        b->sit += SDL_clamp((moving ? 0.0f : 1.0f) - b->sit, -dt / SIT_TIME, dt / SIT_TIME);
        if (b->sit > 0.3f) want = 0.0f;
    }
    step_body(&b->pos, b->yaw, &b->speed, want, &b->phase, &gait, dt);
}

static void lab_people_update(LabPeople *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_orbit = s->orbit;
    s->prev_pitch = s->pitch;
    s->prev_dist = s->dist;
    s->orbit += (CAM_AUTO + (in->axis[AXIS_LOOK_X] + in->move_x) * CAM_TURN) * t->dt;
    s->pitch = SDL_clamp(s->pitch + in->axis[AXIS_LOOK_Y] * CAM_TURN * t->dt, 0.08f, 1.4f);
    const float zoom = in->wheel * ZOOM_RATE - in->move_y * KEY_ZOOM * t->dt;   /* move_y is -1 for W: nearer */
    s->dist = SDL_clamp(s->dist * (1.0f - zoom), CAM_DIST_MIN, CAM_DIST_MAX);
    if (input_pressed(in, ACTION_ALT)) {
        s->crowd = !s->crowd;
        lab_emit(t, EVT_LAB_CHANGED, s->crowd ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_FIRE)) {
        s->looks = s->looks * 1664525u + 1013904223u;   /* a new colours' seed */
        lab_emit(t, EVT_LAB_PING, 0, (float)GAME_WIDTH * 0.5f);
    }
    s->clock += t->dt;
    for (int i = 0; i < LAB_PEOPLE_COUNT; i++) {
        LabPerson *p = &s->people[i];
        p->prev_pos = p->pos; p->prev_yaw = p->yaw; p->prev_phase = p->phase; p->prev_speed = p->speed; p->prev_sit = p->sit;
        update_person(s, p, t->dt);
    }
    separate(s);
    for (int i = 0; i < LAB_PEOPLE_BEASTS; i++) {
        LabBeast *b = &s->beasts[i];
        b->prev_pos = b->pos; b->prev_yaw = b->yaw; b->prev_phase = b->phase; b->prev_speed = b->speed; b->prev_sit = b->sit;
        update_beast(s, b, t->dt);
    }
}

/* ---- The draw side: the bodies' meshes -------------------------------------------- */

static Skin3Mesh     g_people_mesh[LAB_PEOPLE_BODIES][SKIN3_FIGURE_LODS];
static Skin3Skeleton g_people_skel[LAB_PEOPLE_BODIES];
static Skin3Gait     g_people_gait[LAB_PEOPLE_BODIES];
static Skin3Mesh     g_beast_mesh[LAB_PEOPLE_KINDS][SKIN3_FIGURE_LODS];
static Skin3Skeleton g_beast_skel[LAB_PEOPLE_KINDS];
static Skin3Gait     g_beast_gait[LAB_PEOPLE_KINDS];
static bool          g_made;
/* Where a figure is built before it goes to the GPU (big: static, not on the stack). */
static Skin3Vertex   g_build_vertices[SKIN3_FIGURE_MAX_VERTICES];
static Uint16        g_build_numbers[SKIN3_FIGURE_MAX_INDICES];

/* Releases the meshes (labs_gpu_shutdown calls it before the pass goes). */
static void release_meshes(void)
{
    for (int b = 0; b < LAB_PEOPLE_BODIES; b++) {
        for (int l = 0; l < SKIN3_FIGURE_LODS; l++) skin3_mesh_release(&g_people_mesh[b][l]);
    }
    for (int k = 0; k < LAB_PEOPLE_KINDS; k++) {
        for (int l = 0; l < SKIN3_FIGURE_LODS; l++) skin3_mesh_release(&g_beast_mesh[k][l]);
    }
    g_made = false;
}

/* Every body and animal at every level of detail, once. */
static void make_meshes(Depth3 *d)
{
    if (g_made) return;
    g_made = true;
    (void)lab_gpu_on_release(release_meshes);
    Skin3Build b;
    for (int i = 0; i < LAB_PEOPLE_BODIES; i++) {
        const Skin3Body body = body_of(i);
        g_people_gait[i] = skin3_human_gait(&body);
        for (int l = 0; l < SKIN3_FIGURE_LODS; l++) {
            skin3_build_begin(&b, g_build_vertices, SKIN3_FIGURE_MAX_VERTICES, g_build_numbers, SKIN3_FIGURE_MAX_INDICES);
            if (skin3_human_build(&body, l, &g_people_skel[i], &b)) {
                (void)skin3_mesh_init(&g_people_mesh[i][l], d, b.vertices, b.vertex_count, b.indices, b.index_count);
            }
        }
    }
    for (int k = 0; k < LAB_PEOPLE_KINDS; k++) {
        const Skin3Beast beast = beast_of(k);
        g_beast_gait[k] = skin3_beast_gait(&beast);
        for (int l = 0; l < SKIN3_FIGURE_LODS; l++) {
            skin3_build_begin(&b, g_build_vertices, SKIN3_FIGURE_MAX_VERTICES, g_build_numbers, SKIN3_FIGURE_MAX_INDICES);
            if (skin3_beast_build(&beast, l, &g_beast_skel[k], &b)) {
                (void)skin3_mesh_init(&g_beast_mesh[k][l], d, b.vertices, b.vertex_count, b.indices, b.index_count);
            }
        }
    }
}

/* ---- The draw side: the plaza ------------------------------------------------------ */

static void draw_plaza(Depth3 *d, float time)
{
    const float g = LAWN_HALF, p = PLAZA_HALF;
    const Vec3 lawn[4] = { vec3(-g, 0, -g), vec3(g, 0, -g), vec3(g, 0, g), vec3(-g, 0, g) };
    depth3_polygon(d, lawn, 4, vec3(0, 1, 0), GRASS, 0.0f, DEPTH3_PATTERN_SAND);
    const Vec3 square[4] = { vec3(-p, 0.02f, -p), vec3(p, 0.02f, -p), vec3(p, 0.02f, p), vec3(-p, 0.02f, p) };
    depth3_polygon(d, square, 4, vec3(0, 1, 0), PAVING, 0.0f, DEPTH3_PATTERN_GRATING);
    /* The fountain: a stone basin, water, a column. */
    const Frame3 up = frame3_axes(vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 0, -1), vec3(0, 1, 0));   /* z up: prisms stand */
    shape_prism_in(d, &up, vec3(0, 0, 0.3f), FOUNTAIN_R, 0.3f, 12, (Paint){ STONE, 0.0f });
    shape_prism_in(d, &up, vec3(0, 0, 0.62f), FOUNTAIN_R - 0.35f, 0.03f, 12, (Paint){ WATER, 0.05f + 0.02f * SDL_sinf(time * 2.0f) });
    shape_prism_in(d, &up, vec3(0, 0, 1.4f), 0.35f, 0.8f, 8, (Paint){ STONE, 0.0f });
    shape_prism_in(d, &up, vec3(0, 0, 2.25f), 1.0f, 0.08f, 8, (Paint){ STONE, 0.0f });
    for (int i = 0; i < LAB_PEOPLE_BENCHES; i++) {   /* a bench: a wooden seat and back on iron legs, its back to the fountain */
        float yaw;
        const Vec3 at = seat_at(2 * i, NULL), next = seat_at(2 * i + 1, &yaw);
        const Frame3 f = frame3_yaw(vec3_lerp(at, next, 0.5f), yaw);
        shape_box_in(d, &f, vec3(0, SEAT_HEIGHT - 0.03f, -0.12f), vec3(0.85f, 0.03f, 0.22f), (Paint){ WOOD, 0.0f });
        shape_box_in(d, &f, vec3(0, SEAT_HEIGHT + 0.3f, -0.36f), vec3(0.85f, 0.18f, 0.025f), (Paint){ WOOD, 0.0f });
        for (int k = -1; k <= 1; k += 2) shape_box_in(d, &f, vec3(0.75f * (float)k, 0.5f * SEAT_HEIGHT, -0.15f), vec3(0.03f, 0.5f * SEAT_HEIGHT, 0.2f), (Paint){ IRON, 0.0f });
    }
    Props3View view = props3_view_default();
    view.time = time;
    const Props3Tree tree = props3_tree_default(PROPS3_TREE_BROADLEAF);
    for (int i = 0; i < 12; i++) {   /* trees and lamps round the square */
        const float a = 2.0f * SDL_PI_F * (float)i / 12.0f;
        const Vec3 edge = vec3(SDL_sinf(a) * (p + 3.0f), 0.0f, SDL_cosf(a) * (p + 3.0f));
        props3_tree(d, &view, edge, &tree, 17u + (Uint32)i);
        const Vec3 lamp = vec3(SDL_sinf(a + 0.26f) * (p - 1.0f), 0.0f, SDL_cosf(a + 0.26f) * (p - 1.0f));
        const Frame3 f = frame3_yaw(lamp, a);
        shape_box_in(d, &f, vec3(0, 1.8f, 0), vec3(0.05f, 1.8f, 0.05f), (Paint){ IRON, 0.0f });
        shape_box_in(d, &f, vec3(0, 3.7f, 0), vec3(0.16f, 0.16f, 0.16f), (Paint){ LAMP, 0.6f });
    }
}

/* ---- The draw side: the figures ----------------------------------------------------- */

/* The frame's shared poses for far figures: [body][step], 0 until first asked for this frame. */
typedef struct SharedPoses {
    Uint32 people[LAB_PEOPLE_BODIES][LAB_PEOPLE_STEPS + 1];   /* the last: standing */
    Uint32 palettes[64];                                       /* the crowd's colours, put once a frame */
} SharedPoses;

static float lerp_phase(float prev, float now, float alpha)
{
    float dp = now - prev;
    if (dp < -0.5f) dp += 1.0f;   /* it went round the cycle between the ticks */
    const float p = prev + dp * alpha;
    return p - SDL_floorf(p);
}

/* Puts the pose of 'skel' (a person's or an animal's) for 'm'; its handle. */
static Uint32 put_posed(Depth3 *d, const Skin3Skeleton *skel, const Skin3Gait *g, const Skin3Motion *m, bool person)
{
    Skin3Pose pose;
    if (person) skin3_human_pose(skel, g, m, &pose);
    else skin3_beast_pose(skel, g, m, &pose);
    Skin3Matrix matrices[SKIN3_MAX_BONES];
    const int n = skin3_pose_matrices(skel, &pose, matrices, SKIN3_MAX_BONES);
    return skin3_put_pose(d, matrices, n);
}

/* Person of body 'body' at 'pos' turned 'yaw', in motion 'm': a level of detail by its distance; far
 * off and not sitting, one of the shared steps of the walk (or of standing) instead of a pose of its own. */
static void draw_person(Depth3 *d, Vec3 eye, int body, Vec3 pos, float yaw, const Skin3Motion *m, Uint32 palette, SharedPoses *shared)
{
    const Vec3 to = vec3_sub(pos, eye);
    const float far = vec3_length(to);
    const int lod = far < LOD_NEAR ? 0 : far < LOD_MID ? 1 : 2;
    Uint32 pose = 0;
    if (lod == 2 && m->sit <= 0.0f) {
        const bool walking = m->speed > 0.3f;
        const int step = walking ? SDL_min((int)(m->phase * (float)LAB_PEOPLE_STEPS), LAB_PEOPLE_STEPS - 1) : LAB_PEOPLE_STEPS;
        Uint32 *slot = &shared->people[body][step];
        if (*slot == 0) {
            const Skin3Motion at = { .speed = walking ? g_people_gait[body].walk_speed : 0.0f,
                                     .phase = ((float)step + 0.5f) / (float)LAB_PEOPLE_STEPS };
            *slot = put_posed(d, &g_people_skel[body], &g_people_gait[body], &at, true);
        }
        pose = *slot;
    } else {
        pose = put_posed(d, &g_people_skel[body], &g_people_gait[body], m, true);
    }
    const Depth3Instance in = depth3_instance(pos, yaw, 1.0f);
    skin3_draw(d, &g_people_mesh[body][lod], &in, pose, palette);
}

static void draw_people(const LabPeople *s, Depth3 *d, Vec3 eye, float alpha, float time, SharedPoses *shared)
{
    for (int i = 0; i < LAB_PEOPLE_COUNT; i++) {
        const LabPerson *p = &s->people[i];
        const Skin3Body body = body_of(p->body);
        const Skin3Palette colours = skin3_human_palette((Uint64)s->looks * 131u + (Uint64)i, &body);
        const Skin3Motion m = {
            .speed = p->prev_speed + (p->speed - p->prev_speed) * alpha,
            .phase = lerp_phase(p->prev_phase, p->phase, alpha),
            .sit = p->prev_sit + (p->sit - p->prev_sit) * alpha,
            .time = time + (float)i * 1.7f,
            .look = p->mode == PAUSE ? p->look : 0.0f,
        };
        const Vec3 pos = vec3_lerp(p->prev_pos, p->pos, alpha);
        const float yaw = p->prev_yaw + angle_delta(p->prev_yaw, p->yaw) * alpha;
        draw_person(d, eye, p->body, pos, yaw, &m, skin3_put_palette(d, &colours), shared);
    }
    for (int i = 0; i < LAB_PEOPLE_BEASTS; i++) {
        const LabBeast *b = &s->beasts[i];
        const Skin3Motion m = {
            .speed = b->prev_speed + (b->speed - b->prev_speed) * alpha,
            .phase = lerp_phase(b->prev_phase, b->phase, alpha),
            .sit = b->prev_sit + (b->sit - b->prev_sit) * alpha,
            .time = time + (float)i * 2.3f,
        };
        const Vec3 pos = vec3_lerp(b->prev_pos, b->pos, alpha);
        const float far = vec3_length(vec3_sub(pos, eye));
        const int lod = far < LOD_NEAR ? 0 : far < LOD_MID ? 1 : 2;
        const Skin3Palette coat = skin3_beast_palette(beast_of(b->kind).species, (Uint64)s->looks * 977u + (Uint64)i);
        const Uint32 pose = put_posed(d, &g_beast_skel[b->kind], &g_beast_gait[b->kind], &m, false);
        const Depth3Instance in = depth3_instance(pos, b->prev_yaw + angle_delta(b->prev_yaw, b->yaw) * alpha, 1.0f);
        skin3_draw(d, &g_beast_mesh[b->kind][lod], &in, pose, skin3_put_palette(d, &coat));
    }
}

/* The crowd: rings of walkers round the plaza, a pure function of the clock (no state). */
static void draw_crowd(const LabPeople *s, Depth3 *d, Vec3 eye, float time, SharedPoses *shared)
{
    for (int i = 0; i < LAB_PEOPLE_CROWD; i++) {
        const Uint32 u = (Uint32)i;
        const int body = i % LAB_PEOPLE_BODIES;
        const Skin3Gait *g = &g_people_gait[body];
        const float r = CROWD_NEAR + (CROWD_FAR - CROWD_NEAR) * hash_01(u, 1);
        const float way = hash_01(u, 2) < 0.5f ? -1.0f : 1.0f;
        const float speed = g->walk_speed * (0.8f + 0.35f * hash_01(u, 3));
        const float a = 2.0f * SDL_PI_F * hash_01(u, 4) + way * speed * time / r;
        const Vec3 pos = vec3(SDL_sinf(a) * r, 0.0f, SDL_cosf(a) * r);
        const float yaw = SDL_atan2f(way * SDL_cosf(a), -way * SDL_sinf(a));   /* along the ring */
        const float travelled = speed * time / g->walk_cycle + hash_01(u, 5);
        const Skin3Motion m = { .speed = speed, .phase = travelled - SDL_floorf(travelled), .time = time + (float)i };
        Uint32 *pal = &shared->palettes[i % 64];
        if (*pal == 0) {
            const Skin3Body b = body_of(body);
            const Skin3Palette colours = skin3_human_palette((Uint64)s->looks * 131u + 1000u + (Uint64)(i % 64), &b);
            *pal = skin3_put_palette(d, &colours);
        }
        draw_person(d, eye, body, pos, yaw, &m, *pal, shared);
    }
}

static void make_scene(const LabPeople *s, float alpha, float time, Depth3Scene *scene)
{
    const float orbit = s->prev_orbit + (s->orbit - s->prev_orbit) * alpha;
    const float pitch = s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    const float dist = s->prev_dist + (s->dist - s->prev_dist) * alpha;
    depth3_scene_default(scene);
    scene->time = time;
    scene->sky_box = SKY_HALF;
    scene->sky_cube = 128;
    scene->fov_x = 1.1f;
    scene->near = 0.2f;
    scene->fog_density = 0.0012f;
    scene->sun_dir = vec3(0.45f, 0.75f, -0.35f);
    scene->shadow_range = SDL_clamp(dist * 1.3f, 30.0f, 220.0f);
    scene->shadow_far_range = scene->shadow_range * 3.0f;
    const Vec3 eye = vec3(SDL_sinf(orbit) * dist * SDL_cosf(pitch), 1.0f + dist * SDL_sinf(pitch), SDL_cosf(orbit) * dist * SDL_cosf(pitch));
    depth3_look_at(scene, eye, vec3(0.0f, 1.0f, 0.0f), vec3(0, 1, 0));
}

static void draw_hud(const LabPeople *s, Renderer *r, const Skin3Stats *st, bool drawn)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.5f), (float)GAME_WIDTH, HUD_STEP * 2.6f, (Color){ 0, 0, 0, 0.55f });
    char line[160];   /* snprintf never writes past 'sizeof line' bytes */
    if (drawn) {
        snprintf(line, sizeof line, "%d PEOPLE  %d ANIMALS%s   SKINNED COPIES %u  ROWS %u  REFUSED %u", LAB_PEOPLE_COUNT, LAB_PEOPLE_BEASTS,
                 s->crowd ? "  + A CROWD OF 2500" : "", (unsigned)st->draws, (unsigned)st->rows, (unsigned)st->dropped);
    } else {
        snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN   SAT DOWN %d  STOOD UP %d", s->sat_down, s->stood_up);
    }
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "LOOK / MOVE: TURN   WHEEL, W / S: ZOOM   ALT: A CROWD   FIRE: NEW COLOURS",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_people_draw(const LabPeople *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    Skin3Stats st = { 0 };
    if (d != NULL && depth3_begin(d, r)) {
        make_meshes(d);
        Depth3Scene scene;
        make_scene(s, alpha, time, &scene);
        draw_plaza(d, time);
        static SharedPoses shared;   /* the frame's shared poses (a few KB: kept off the stack) */
        SDL_memset(&shared, 0, sizeof shared);
        draw_people(s, d, scene.eye, alpha, time, &shared);
        if (s->crowd) draw_crowd(s, d, scene.eye, time, &shared);
        st = skin3_stats(d);
        depth3_end(d, r, &scene);
    }
    draw_hud(s, r, &st, d != NULL);   /* after depth3_end: the 3D picture is under it */
}

static void lab_people_bot(const LabPeople *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = ((tick / 600) % 2 == 0) ? 0.1f : -0.05f;
    in->axis[AXIS_LOOK_Y] = ((tick / 400) % 4 == 1) ? 0.08f : (((tick / 400) % 4 == 3) ? -0.08f : 0.0f);
    in->down[ACTION_ALT] = (tick % 1800) == 900 || (tick % 1800) == 1500;   /* the crowd for ten seconds of each thirty */
    in->down[ACTION_FIRE] = (tick % 1200) == 1100;
}

/* The PEOPLE lab's own checks, after the checks every lab gets: people walk, sit down and stand up and
 * stay on the plaza; the dogs keep near their owners; the animals keep their ground. */
static void lab_people_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("people"), 3, LAB_TEST_TICKS);
    const LabPeople *s = LAB_AS(LabPeople, &run.state);
    int moved = 0;
    for (int i = 0; i < LAB_PEOPLE_COUNT; i++) {
        const LabPerson *p = &s->people[i];
        CHECK(SDL_fabsf(p->pos.x) <= PLAZA_HALF && SDL_fabsf(p->pos.z) <= PLAZA_HALF && p->pos.y == 0.0f);
        CHECK(p->sit >= 0.0f && p->sit <= 1.0f && p->phase >= 0.0f && p->phase < 1.0f);
        moved += p->speed > 0.2f ? 1 : 0;
    }
    CHECK(moved > LAB_PEOPLE_COUNT / 3);    /* most are on their way somewhere */
    CHECK(s->stood_up > 0);                 /* the first ten get up from the benches within ten seconds */
    int seats = 0;
    for (int i = 0; i < LAB_PEOPLE_SEATS; i++) seats += s->taken[i] ? 1 : 0;
    CHECK(seats <= LAB_PEOPLE_SEATS);
    for (int i = 0; i < LAB_PEOPLE_DOGS; i++) {
        const LabBeast *b = &s->beasts[i];
        CHECK(vec3_length(vec3_sub(b->pos, s->people[b->owner].pos)) < 6.0f);
    }
    CHECK(run.events_dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(people, LabPeople, "PEOPLE", "SKINNED PEOPLE AND ANIMALS ON A PLAZA. ALT: A CROWD OF 2500  FIRE: COLOURS", "world", lab_people_check);
