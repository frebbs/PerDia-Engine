/* =============================================================================
 * game/lab_decals.c: the DECALS lab, marks laid on whatever the lit pass
 * draws: a floor, steps, a pillar, a ball and a walking figure
 *
 * What it shows: render3d/depth3d_decals.h. An open yard under the sun with
 * three steps, a pillar, a ball (a textured MODEL, turning slowly: the model
 * shader takes decals too) and a figure walking a loop. A mark is THROWN
 * along the line of sight from the eye: it lands where that line first meets
 * something (worked out here, by the lab's own rules, from its own shapes),
 * and is given to the pass at the tick it landed, for a few ticks while it is
 * recent: the pass makes it once and keeps it in its POOL (a ring of LIMIT
 * here, so it fills in seconds and the oldest marks then make way).
 * Thrown blood's box faces half way between the surface and the throw, so a
 * splat across a step's edge covers the top and the front it can see, one on
 * a pillar's corner wraps round both faces; every other mark lies on the face
 * it hit. A face a mark only grazes takes none of it. The marks stay IN THE WORLD: the figure walks out of the ones
 * that landed on it, and the ball turns under its own.
 *   FIRE: throw the next kind of mark where the cross is (blood, a bullet hole,
 *         a scorch, a pool that spreads, a glowing sign, cracks, a painted arrow).
 *   ALT:  spray on and off: a mark every SPRAY_EVERY ticks at the steps' edge,
 *         the pillar's corner, the ball, the figure, the floor and the back
 *         wall in turn, each the kinds of mark such a place would bear.
 *   MOVE: look round.
 * The readout counts the pool (alive of its size, shown, made, replaced).
 *
 * The state's rules (as every lab's): fixed size, no pointer it owns,
 * nothing from outside the LabTick in start or update. The ball's model and
 * material are made by the first draw and released through lab_gpu_on_release.
 * PERDIA_LAB_DECALS=<n> (the draw only, to measure what decals cost): n
 * blood marks in a grid on the floor in front of the eye, made at the first
 * frame, beside the lab's own.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_model.h"
#include "render3d/depth3d_decals.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"
#include "game/labs_run.h"

enum { THROWS = 32, KINDS = 7, TARGETS = 6, SHAPES = 10, LIMIT = 120, SPRAY_EVERY = 4, GIVE_TICKS = 12 };

/* One mark thrown: where it landed and when (the pass is given it while recent). */
typedef struct LabDecalThrow {
    Uint64 tick;     /* the tick it landed (0: none in this slot) */
    Vec3   at;       /* where */
    Vec3   normal;   /* its box's facing: the surface's (blood: half way between the surface and the throw) */
    Vec3   face;     /* the surface's own normal there */
    int    kind;     /* 0..KINDS-1: which mark (kind_decal) */
    Uint32 seed;
} LabDecalThrow;

typedef struct LabDecals {
    float         yaw, prev_yaw;       /* the view's turn, radians */
    float         pitch, prev_pitch;   /* ... and how far it looks down */
    float         clock, prev_clock;   /* seconds of motion (the figure, the ball) */
    Uint64        ticks;               /* ticks played */
    bool          spray;               /* ALT: a mark every SPRAY_EVERY ticks */
    int           kind;                /* the next kind FIRE throws */
    int           presses;             /* FIRE and ALT presses (the check reads it) */
    Uint32        thrown;              /* marks thrown since the start */
    Uint32        landed[SHAPES];      /* ... by what they landed on (SHAPE_ numbers) */
    LabDecalThrow throws[THROWS];      /* the last THROWS, a ring */
} LabDecals;

/* Starts the lab: looking across the yard, nothing thrown. */
static void lab_decals_start(LabDecals *s, Uint64 seed);

/* One tick: MOVE looks, FIRE throws, ALT sprays; the figure walks and the ball turns. */
static void lab_decals_update(LabDecals *s, const LabTick *t);

/* The yard through the lit pass, its marks given to the pass, then the readout. */
static void lab_decals_draw(const LabDecals *s, Renderer *r, float alpha, float time);

/* Sprays from 0.5 s to 25 s, throws with FIRE every 0.4 s while the view sweeps the yard. */
static void lab_decals_bot(const LabDecals *s, Input *in, Uint64 tick);

/* What a throw can land on (LabDecals.landed). */
enum { SHAPE_FLOOR, SHAPE_WALL, SHAPE_STEP, SHAPE_PILLAR, SHAPE_BALL, SHAPE_FIGURE, SHAPE_NONE };

static const float  EYE_HEIGHT   = 1.7f;
static const float  EYE_BACK     = -5.6f;     /* the eye stands near the south wall, looking north */
static const float  PITCH_START  = 0.3f;
static const float  TURN_RATE    = 0.9f;
static const float  YAW_MAX      = 1.1f;
static const float  PITCH_MIN    = -0.3f, PITCH_MAX = 1.0f;
static const float  YARD_HALF    = 7.0f;      /* the yard: 14 x 14 m, walls 3.5 m high, open to the sky */
static const float  WALL_HIGH    = 3.5f;
static const float  STEP_HIGH    = 0.22f;     /* each step's rise */
static const float  STEP_DEEP    = 0.7f;      /* ... and its tread */
static const float  PILLAR_HALF  = 0.35f;
static const Vec3   PILLAR_AT    = { 1.6f, 0.0f, 1.8f };
static const Vec3   BALL_AT      = { 3.7f, 0.9f, 0.0f };
static const float  BALL_RADIUS  = 0.9f;
static const Vec3   LOOP_AT      = { 0.9f, 0.0f, -2.0f };   /* the figure's loop */
static const float  LOOP_RADIUS  = 0.9f;
static const float  WALK_SPEED   = 0.4f;      /* radians a second round it */
static const float  BALL_SPIN    = 0.25f;     /* radians a second */
static const float  REACH        = 40.0f;     /* metres a throw flies at most */
static const Color  GROUND       = { 0.55f, 0.53f, 0.5f, 1.0f };
static const Color  WALL         = { 0.6f, 0.58f, 0.54f, 1.0f };
static const Color  STONE        = { 0.66f, 0.64f, 0.6f, 1.0f };
static const Color  FIGURE       = { 0.35f, 0.42f, 0.55f, 1.0f };
static const Color  HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color  HUD_PANEL    = { 0.0f, 0.0f, 0.0f, 0.55f };
static const Uint64 BOT_SPRAY_ON = 30, BOT_SPRAY_OFF = 1500;   /* ALT at 0.5 s and 25 s */
static const Uint64 BOT_FIRE_EVERY = 24;

static const char *const KIND_NAMES[KINDS] = { "BLOOD", "BULLET HOLE", "SCORCH", "POOL", "GLOWING SIGN", "CRACKS", "PAINTED ARROW" };

/* ---- The yard's shapes (pure: the update throws at them, the draw draws them) ---- */

/* An upright box: its middle and half sizes. */
typedef struct Box3 {
    Vec3 c, h;
} Box3;

/* Step k (0..2): the higher, the shallower, all ending at the same back. */
static Box3 step_box(int k)
{
    const float front = 0.5f + STEP_DEEP * (float)k, back = 3.5f;
    const float high = STEP_HIGH * (float)(k + 1);
    return (Box3){ { -1.8f, high * 0.5f, (front + back) * 0.5f }, { 1.4f, high * 0.5f, (back - front) * 0.5f } };
}

static Box3 pillar_box(void)
{
    return (Box3){ { PILLAR_AT.x, WALL_HIGH * 0.5f, PILLAR_AT.z }, { PILLAR_HALF, WALL_HIGH * 0.5f, PILLAR_HALF } };
}

/* The figure at 'clock': a body, a head and two legs that swing, walking its loop. */
static void figure_boxes(float clock, Box3 out[4])
{
    const float a = clock * WALK_SPEED;
    const Vec3 at = vec3(LOOP_AT.x + LOOP_RADIUS * SDL_cosf(a), 0.0f, LOOP_AT.z + LOOP_RADIUS * SDL_sinf(a));
    const Vec3 ahead = vec3(-SDL_sinf(a), 0.0f, SDL_cosf(a));
    const float swing = 0.18f * SDL_sinf(clock * 5.0f);
    out[0] = (Box3){ vec3_add(at, vec3(0.0f, 1.15f, 0.0f)), { 0.24f, 0.36f, 0.24f } };
    out[1] = (Box3){ vec3_add(at, vec3(0.0f, 1.68f, 0.0f)), { 0.14f, 0.15f, 0.14f } };
    for (int side = 0; side < 2; side++) {
        const float sgn = side == 0 ? -1.0f : 1.0f;
        const Vec3 leg = vec3_add(at, vec3_scale(ahead, swing * sgn));
        out[2 + side] = (Box3){ vec3_add(leg, vec3(0.11f * sgn * ahead.z, 0.4f, -0.11f * sgn * ahead.x)), { 0.09f, 0.4f, 0.09f } };
    }
}

/* Where a ray from 'o' along 'dir' (length 1) first enters box 'b' (> 0; else a huge number) and the face's normal. */
static float hit_box(Box3 b, Vec3 o, Vec3 dir, Vec3 *normal)
{
    const float lo[3] = { b.c.x - b.h.x, b.c.y - b.h.y, b.c.z - b.h.z }, hi[3] = { b.c.x + b.h.x, b.c.y + b.h.y, b.c.z + b.h.z };
    const float p[3] = { o.x, o.y, o.z }, d[3] = { dir.x, dir.y, dir.z };
    float t0 = 0.0f, t1 = REACH;
    int axis = -1;
    float sign = 0.0f;
    for (int i = 0; i < 3; i++) {
        if (SDL_fabsf(d[i]) < 1e-8f) {
            if (p[i] < lo[i] || p[i] > hi[i]) return 1e30f;
            continue;
        }
        float a = (lo[i] - p[i]) / d[i], c = (hi[i] - p[i]) / d[i];
        const float s = a < c ? -1.0f : 1.0f;   /* entering through the low face: its normal points down the axis */
        if (a > c) { const float x = a; a = c; c = x; }
        if (a > t0) { t0 = a; axis = i; sign = s; }
        t1 = SDL_min(t1, c);
        if (t0 > t1) return 1e30f;
    }
    if (axis < 0) return 1e30f;   /* starting inside: no entry */
    *normal = vec3(axis == 0 ? sign : 0.0f, axis == 1 ? sign : 0.0f, axis == 2 ? sign : 0.0f);
    return t0;
}

/* Where a ray first meets the ball (> 0; else a huge number) and its normal there. */
static float hit_ball(Vec3 o, Vec3 dir, Vec3 *normal)
{
    const Vec3 m = vec3_sub(o, BALL_AT);
    const float b = vec3_dot(m, dir), c = vec3_dot(m, m) - BALL_RADIUS * BALL_RADIUS;
    const float disc = b * b - c;
    if (disc < 0.0f) return 1e30f;
    const float t = -b - SDL_sqrtf(disc);
    if (t <= 0.0f) return 1e30f;
    *normal = vec3_scale(vec3_add(m, vec3_scale(dir, t)), 1.0f / BALL_RADIUS);
    return t;
}

/* The nearer of '*best' and a new hit 't' on 'shape' with 'normal'. */
static void keep_nearer(float t, Vec3 normal, int shape, float *best, Vec3 *best_n, int *best_shape)
{
    if (t < *best) {
        *best = t;
        *best_n = normal;
        *best_shape = shape;
    }
}

/* What a throw from 'o' along 'dir' (length 1) meets first at 'clock': its
 * shape (SHAPE_NONE: nothing within REACH), the point and the surface's normal. */
static int throw_hits(float clock, Vec3 o, Vec3 dir, Vec3 *at, Vec3 *normal)
{
    float best = REACH;
    int shape = SHAPE_NONE;
    Vec3 n = vec3(0.0f, 1.0f, 0.0f), face;
    if (dir.y < -1e-6f) keep_nearer(-o.y / dir.y, vec3(0.0f, 1.0f, 0.0f), SHAPE_FLOOR, &best, &n, &shape);
    for (int axis = 0; axis < 2; axis++) {   /* the walls, seen from inside: x = +-YARD_HALF, then z = +-YARD_HALF */
        const float dd = axis == 0 ? dir.x : dir.z, oo = axis == 0 ? o.x : o.z;
        if (SDL_fabsf(dd) < 1e-6f) continue;
        const float t = ((dd > 0.0f ? YARD_HALF : -YARD_HALF) - oo) / dd;
        const float facing = dd > 0.0f ? -1.0f : 1.0f;   /* a wall faces back into the yard */
        if (o.y + dir.y * t < WALL_HIGH) {
            keep_nearer(t, axis == 0 ? vec3(facing, 0.0f, 0.0f) : vec3(0.0f, 0.0f, facing), SHAPE_WALL, &best, &n, &shape);
        }
    }
    for (int k = 0; k < 3; k++) keep_nearer(hit_box(step_box(k), o, dir, &face), face, SHAPE_STEP, &best, &n, &shape);
    keep_nearer(hit_box(pillar_box(), o, dir, &face), face, SHAPE_PILLAR, &best, &n, &shape);
    keep_nearer(hit_ball(o, dir, &face), face, SHAPE_BALL, &best, &n, &shape);
    Box3 fig[4];
    figure_boxes(clock, fig);
    for (int k = 0; k < 4; k++) keep_nearer(hit_box(fig[k], o, dir, &face), face, SHAPE_FIGURE, &best, &n, &shape);
    *at = vec3_add(o, vec3_scale(dir, best));
    *normal = n;
    return shape;
}

/* The eye's place and its turn for 'yaw' and 'pitch' (looking down when above 0). */
static Basis3 view_at(float yaw, float pitch, Vec3 *eye)
{
    *eye = vec3(0.0f, EYE_HEIGHT, EYE_BACK);
    return basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
}

/* The spray's targets, in turn: the second step's front edge, the pillar's
 * corner, the ball, the figure's body, the floor, the back wall. */
static Vec3 spray_target(int i, float clock)
{
    Box3 fig[4];
    switch (i % TARGETS) {
    case 0: return vec3(-1.8f, STEP_HIGH * 2.0f, 0.5f + STEP_DEEP);
    case 1: return vec3(PILLAR_AT.x - PILLAR_HALF, 1.2f, PILLAR_AT.z - PILLAR_HALF);
    case 2: return BALL_AT;
    case 3: figure_boxes(clock, fig); return fig[0].c;
    case 4: return vec3(0.0f, 0.0f, -1.0f);
    default: return vec3(0.0f, 1.6f, YARD_HALF);
    }
}

/* The kinds the spray throws at each target in turn (KIND_NAMES): what such a place would bear. */
static const int SPRAY_KINDS[TARGETS][4] = {
    { 0, 2, 0, 5 },   /* the steps' edge: blood, a scorch, blood, cracks */
    { 0, 1, 5, 0 },   /* the pillar's corner: blood, a bullet hole, cracks, blood */
    { 0, 2, 4, 1 },   /* the ball: blood, a scorch, a glowing sign, a bullet hole */
    { 0, 0, 2, 6 },   /* the figure: blood, blood, a scorch, a painted arrow */
    { 3, 2, 6, 0 },   /* the floor: a pool, a scorch, a painted arrow, blood */
    { 1, 5, 4, 0 },   /* the back wall: a bullet hole, cracks, a glowing sign, blood */
};

/* ---- The rules ------------------------------------------------------------- */

static void lab_decals_start(LabDecals *s, Uint64 seed)
{
    (void)seed;   /* the spray's jitter comes from the tick's generator */
    s->pitch = s->prev_pitch = PITCH_START;
}

/* A mark thrown from the eye along 'dir' at this tick: where it lands, kept in the ring. */
static void throw_mark(LabDecals *s, Vec3 dir, int kind)
{
    Vec3 eye, at, face;
    (void)view_at(s->yaw, s->pitch, &eye);
    const int shape = throw_hits(s->clock, eye, dir, &at, &face);
    if (shape == SHAPE_NONE) return;
    LabDecalThrow *m = &s->throws[s->thrown % THROWS];
    const bool flat = kind != 0;   /* thrown blood faces half way to the throw (it wraps a corner); the rest lie on the face */
    m->tick = s->ticks;
    m->at = at;
    m->face = face;
    m->normal = flat ? face : vec3_normalise(vec3_sub(face, dir), face);
    m->kind = kind;
    m->seed = s->thrown * 2654435761u + 17u;
    s->landed[shape]++;
    s->thrown++;
}

static void lab_decals_update(LabDecals *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    s->prev_pitch = s->pitch;
    s->prev_clock = s->clock;
    s->ticks++;
    s->clock += t->dt;
    const float turn = in->axis[AXIS_MOVE_X] + in->axis[AXIS_LOOK_X], tip = in->axis[AXIS_MOVE_Y] + in->axis[AXIS_LOOK_Y];
    s->yaw = SDL_clamp(s->yaw + turn * TURN_RATE * t->dt, -YAW_MAX, YAW_MAX);
    s->pitch = SDL_clamp(s->pitch + tip * TURN_RATE * t->dt, PITCH_MIN, PITCH_MAX);
    Vec3 eye;
    const Basis3 view = view_at(s->yaw, s->pitch, &eye);
    if (input_pressed(in, ACTION_FIRE)) {
        throw_mark(s, view.forward, s->kind);
        s->kind = (s->kind + 1) % KINDS;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->kind, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->spray = !s->spray;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->spray ? 1 : 0, (float)GAME_WIDTH * 0.5f);
    }
    if (s->spray && s->ticks % SPRAY_EVERY == 0) {
        /* At the next target, a little to one side (the tick's generator: the same run, the same marks). */
        const int i = (int)(s->ticks / SPRAY_EVERY);
        const Vec3 jitter = vec3((float)rng_range(t->rng, -100, 101) * 0.004f, (float)rng_range(t->rng, -100, 101) * 0.003f,
                                 (float)rng_range(t->rng, -100, 101) * 0.004f);
        const Vec3 aim = vec3_normalise(vec3_sub(vec3_add(spray_target(i, s->clock), jitter), eye), view.forward);
        throw_mark(s, aim, SPRAY_KINDS[i % TARGETS][(i / TARGETS) % 4]);
    }
}

/* ---- The draw side ---------------------------------------------------------- */

enum { BALL_RINGS = 12, BALL_SEGMENTS = 24, BALL_VERTICES = (BALL_RINGS + 1) * (BALL_SEGMENTS + 1),
       BALL_INDICES = BALL_RINGS * BALL_SEGMENTS * 6, BALL_PICTURE = 4 };

static Depth3Model       g_ball;
static Depth3Material    g_plaster;
static bool              g_made;
static Depth3ModelVertex g_ball_vertices[BALL_VERTICES];
static Uint32            g_ball_indices[BALL_INDICES];
static Uint8             g_ball_colour[BALL_PICTURE * BALL_PICTURE * 4];

static void release_ball(void)
{
    depth3_material_release(&g_plaster);
    depth3_model_release(&g_ball);
    g_made = false;
}

/* The ball as a textured model (a sphere of BALL_RADIUS round its own middle, one plaster colour) on 'd'. */
static void make_ball(Depth3 *d)
{
    g_made = true;
    for (int r = 0; r <= BALL_RINGS; r++) {
        const float lat = SDL_PI_F * (float)r / (float)BALL_RINGS;
        for (int k = 0; k <= BALL_SEGMENTS; k++) {
            const float lon = 2.0f * SDL_PI_F * (float)k / (float)BALL_SEGMENTS;
            const Vec3 n = vec3(SDL_sinf(lat) * SDL_cosf(lon), SDL_cosf(lat), SDL_sinf(lat) * SDL_sinf(lon));
            Depth3ModelVertex *v = &g_ball_vertices[r * (BALL_SEGMENTS + 1) + k];
            SDL_memset(v, 0, sizeof *v);   /* the tangent: depth3_model_tangents fills it */
            v->x = n.x * BALL_RADIUS; v->y = n.y * BALL_RADIUS; v->z = n.z * BALL_RADIUS;
            v->nx = n.x; v->ny = n.y; v->nz = n.z;
            v->u = (float)k / (float)BALL_SEGMENTS;
            v->v = (float)r / (float)BALL_RINGS;
        }
    }
    int n = 0;
    for (int r = 0; r < BALL_RINGS; r++) {
        for (int k = 0; k < BALL_SEGMENTS; k++) {
            const Uint32 a = (Uint32)(r * (BALL_SEGMENTS + 1) + k), b = a + BALL_SEGMENTS + 1;
            const Uint32 quad[6] = { a, a + 1, b, a + 1, b + 1, b };
            for (int i = 0; i < 6; i++) g_ball_indices[n++] = quad[i];
        }
    }
    depth3_model_tangents(g_ball_vertices, BALL_VERTICES, g_ball_indices, BALL_INDICES);
    (void)depth3_model_init(&g_ball, d, g_ball_vertices, BALL_VERTICES, g_ball_indices, BALL_INDICES);
    for (int i = 0; i < BALL_PICTURE * BALL_PICTURE; i++) {
        g_ball_colour[i * 4 + 0] = 196; g_ball_colour[i * 4 + 1] = 186; g_ball_colour[i * 4 + 2] = 172; g_ball_colour[i * 4 + 3] = 255;
    }
    const Depth3ModelPictures px = { .size = BALL_PICTURE, .colour = g_ball_colour };   /* matt plaster: no finish picture */
    (void)depth3_material_init(&g_plaster, d, &px);
    (void)lab_gpu_on_release(release_ball);
}

/* An upright box: six faces, each turned out. */
static void draw_box(Depth3 *d, Box3 b, Color albedo, int pattern)
{
    static const Vec3 NORMALS[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const float SU[4] = { -1, 1, 1, -1 }, SV[4] = { -1, -1, 1, 1 };
    for (int f = 0; f < 6; f++) {
        const Vec3 n = NORMALS[f];
        const Vec3 u = n.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0);
        const Vec3 v = vec3_cross(n, u);
        Vec3 q[4];
        for (int k = 0; k < 4; k++) {
            const Vec3 o = vec3_add(n, vec3_add(vec3_scale(u, SU[k]), vec3_scale(v, SV[k])));
            q[k] = vec3_add(b.c, vec3(o.x * b.h.x, o.y * b.h.y, o.z * b.h.z));
        }
        depth3_polygon(d, q, 4, n, albedo, 0.0f, (Depth3Pattern)pattern);
    }
}

/* The yard: the floor and four walls turned inwards. */
static void draw_yard(Depth3 *d)
{
    const float h = YARD_HALF, y = WALL_HIGH;
    const Vec3 floor[4] = { { -h, 0, -h }, { h, 0, -h }, { h, 0, h }, { -h, 0, h } };
    depth3_polygon(d, floor, 4, vec3(0, 1, 0), GROUND, 0.0f, DEPTH3_PATTERN_PLAIN);
    const Vec3 north[4] = { { -h, 0, h }, { h, 0, h }, { h, y, h }, { -h, y, h } };
    depth3_polygon(d, north, 4, vec3(0, 0, -1), WALL, 0.0f, DEPTH3_PATTERN_PANELS);
    const Vec3 south[4] = { { -h, 0, -h }, { h, 0, -h }, { h, y, -h }, { -h, y, -h } };
    depth3_polygon(d, south, 4, vec3(0, 0, 1), WALL, 0.0f, DEPTH3_PATTERN_PANELS);
    const Vec3 west[4] = { { -h, 0, -h }, { -h, 0, h }, { -h, y, h }, { -h, y, -h } };
    depth3_polygon(d, west, 4, vec3(1, 0, 0), WALL, 0.0f, DEPTH3_PATTERN_PANELS);
    const Vec3 east[4] = { { h, 0, -h }, { h, 0, h }, { h, y, h }, { h, y, -h } };
    depth3_polygon(d, east, 4, vec3(-1, 0, 0), WALL, 0.0f, DEPTH3_PATTERN_PANELS);
}

/* Throw 'm' as a decal (each kind its own look). */
static Depth3Decal kind_decal(const LabDecalThrow *m)
{
    static const Depth3DecalPreset PRESET[KINDS] = { DEPTH3_DECALS_BLOOD, DEPTH3_DECALS_BULLET, DEPTH3_DECALS_SCORCH,
                                                     DEPTH3_DECALS_POOL, DEPTH3_DECALS_RUNE, DEPTH3_DECALS_BULLET,
                                                     DEPTH3_DECALS_BULLET };
    static const float SIZE[KINDS] = { 0.8f, 0.16f, 1.3f, 1.1f, 0.7f, 0.9f, 0.9f };
    Depth3Decal k = depth3_decal_preset(PRESET[m->kind], m->at, m->normal, SIZE[m->kind], m->seed);
    if (m->kind == 5) {   /* cracks: dark lines, matte */
        k.profile = DEPTH3_DECAL_CRACKS;
        k.color = (Color){ 0.08f, 0.075f, 0.07f, 1.0f };
    } else if (m->kind == 6) {   /* a painted arrow, its point away from the eye */
        k.profile = DEPTH3_DECAL_GLYPH;
        k.param = 0.0f;
        k.turn = 0.0f;
        k.color = (Color){ 0.85f, 0.68f, 0.08f, 0.95f };
    }
    return k;
}

/* The measuring grid's size (PERDIA_LAB_DECALS; 0 without it), read once. */
static int measure_grid(void)
{
    static int grid = -1;
    if (grid < 0) {
        const char *n = SDL_getenv("PERDIA_LAB_DECALS");
        grid = n != NULL ? SDL_clamp(SDL_atoi(n), 0, DEPTH3_DECALS_SHOWN) : 0;
    }
    return grid;
}

/* The marks: the lab's own while recent, and the measuring grid (PERDIA_LAB_DECALS). */
static void give_marks(const LabDecals *s, Depth3 *d)
{
    for (int i = 0; i < THROWS; i++) {
        const LabDecalThrow *m = &s->throws[i];
        if (m->tick == 0 || s->ticks - m->tick >= GIVE_TICKS) continue;   /* given while recent: made once */
        const Depth3Decal k = kind_decal(m);
        (void)depth3_decal(d, &k, m->tick);
    }
    const int grid = measure_grid();
    static bool grid_started;
    static Uint64 grid_tick;
    if (!grid_started) {
        grid_started = true;
        grid_tick = s->ticks;
    }
    const int side = (int)SDL_ceilf(SDL_sqrtf((float)grid));
    for (int i = 0; i < grid && s->ticks - grid_tick < GIVE_TICKS; i++) {
        const float step = 5.0f / (float)side;
        const Vec3 at = vec3(-2.5f + step * ((float)(i % side) + 0.5f), 0.0f, -4.0f + step * ((float)(i / side) + 0.5f));
        const Depth3Decal k = depth3_decal_preset(DEPTH3_DECALS_BLOOD, at, vec3(0, 1, 0), step * 0.95f, (Uint32)i);
        (void)depth3_decal(d, &k, grid_tick);
    }
}

static void draw_world(const LabDecals *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!g_made) make_ball(d);
    if (!depth3_begin(d, r)) return;
    const float clock = s->prev_clock + (s->clock - s->prev_clock) * alpha;
    for (int k = 0; k < 3; k++) draw_box(d, step_box(k), STONE, DEPTH3_PATTERN_PLAIN);
    draw_box(d, pillar_box(), STONE, DEPTH3_PATTERN_PLAIN);
    Box3 fig[4];
    figure_boxes(clock, fig);
    for (int k = 0; k < 4; k++) draw_box(d, fig[k], FIGURE, DEPTH3_PATTERN_PLAIN);
    const Depth3Instance ball = depth3_instance(BALL_AT, clock * BALL_SPIN, 1.0f);
    depth3_model_draw(d, &g_ball, &g_plaster, &ball);
    draw_yard(d);
    depth3_decals_clock(d, s->ticks, alpha);
    depth3_decals_limit(d, SDL_max(LIMIT, measure_grid()));   /* the measuring grid's marks all kept */
    give_marks(s, d);
    const Depth3Lamp lamp = { .light = { vec3(-2.6f, 1.6f, 0.0f), 5.0f, { 2.2f, 1.5f, 0.8f, 1.0f } } };
    depth3_add_light(d, &lamp);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float pitch = s->prev_pitch + (s->pitch - s->prev_pitch) * alpha;
    scene.view = view_at(yaw, pitch, &scene.eye);
    scene.time = time;
    scene.sun_dir = vec3(-0.45f, 0.75f, -0.5f);   /* low enough that the pillar's shadow falls across the marks */
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabDecals *s, Renderer *r, const Depth3 *d)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), 18.0f, 2.0f, HUD_TEXT);   /* the cross */
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), 2.0f, 18.0f, HUD_TEXT);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, 950.0f), (float)GAME_WIDTH, 150.0f, HUD_PANEL);
    char line[160];
    if (d == NULL) {
        SDL_snprintf(line, sizeof line, "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN  (%u MARKS THROWN)", (unsigned)s->thrown);
    } else {
        const Depth3DecalStats st = depth3_decals_stats(d);
        SDL_snprintf(line, sizeof line, "POOL %u ALIVE OF %u  SHOWN %u  MADE %llu  REPLACED %llu  BOX FULL %u", (unsigned)st.alive,
                     (unsigned)st.limit, (unsigned)st.shown, (unsigned long long)st.total, (unsigned long long)st.replaced,
                     (unsigned)st.cell_full);
    }
    lab_text(r, line, vec2(40.0f, 900.0f), 22.0f, FONT_ALIGN_LEFT, HUD_TEXT);
    char next[96];
    SDL_snprintf(next, sizeof next, "NEXT MARK: %s   %s", KIND_NAMES[s->kind], s->spray ? "SPRAYING: THE OLDEST MAKE WAY" : "");
    lab_text(r, next, vec2(40.0f, 936.0f), 20.0f, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "FIRE: THROW A MARK AT THE CROSS   ALT: SPRAY ON / OFF   MOVE: LOOK", vec2(40.0f, 970.0f), 20.0f,
                   FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_decals_draw(const LabDecals *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d);
}

static void lab_decals_bot(const LabDecals *s, Input *in, Uint64 tick)
{
    (void)s;
    const float t = (float)tick / (float)GAME_TICK_RATE;
    in->axis[AXIS_MOVE_X] = 0.25f * SDL_cosf(t * 0.45f);   /* the view sweeps the yard: yaw 0.5 sin(0.45 t) ... */
    in->axis[AXIS_MOVE_Y] = 0.15f * SDL_cosf(t * 0.7f);    /* ... and looks a little up and down round where it began */
    in->down[ACTION_FIRE] = tick % BOT_FIRE_EVERY < 2 && tick > BOT_FIRE_EVERY;
    in->down[ACTION_ALT] = (tick >= BOT_SPRAY_ON && tick < BOT_SPRAY_ON + 2) || (tick >= BOT_SPRAY_OFF && tick < BOT_SPRAY_OFF + 2);
}

/* ---- The self-check ------------------------------------------------------------- */

/* DECALS: the throws land where they should (a ray at the pillar, the ball,
 * a step's edge, the floor); the bot's run sprays every target and throws
 * with FIRE; and the pool, fed as the lab feeds it on a collecting pass (no
 * GPU), fills to its LIMIT and then replaces its oldest, one for one. */
static void lab_decals_check(void)
{
    Vec3 at, n = vec3(0.0f, 0.0f, 1.0f);
    const Vec3 eye = vec3(0.0f, EYE_HEIGHT, EYE_BACK);
    CHECK(throw_hits(0.0f, eye, vec3_normalise(vec3_sub(vec3(PILLAR_AT.x, 1.0f, PILLAR_AT.z), eye), n), &at, &n) == SHAPE_PILLAR);
    CHECK(n.z == -1.0f && SDL_fabsf(at.z - (PILLAR_AT.z - PILLAR_HALF)) < 1e-4f);
    CHECK(throw_hits(0.0f, eye, vec3_normalise(vec3_sub(BALL_AT, eye), n), &at, &n) == SHAPE_BALL);
    CHECK(SDL_fabsf(vec3_length(vec3_sub(at, BALL_AT)) - BALL_RADIUS) < 1e-3f);
    CHECK(throw_hits(0.0f, eye, vec3_normalise(vec3_sub(spray_target(0, 0.0f), eye), n), &at, &n) == SHAPE_STEP);
    CHECK(throw_hits(0.0f, eye, vec3(0.0f, -1.0f, 0.0f), &at, &n) == SHAPE_FLOOR && SDL_fabsf(at.y) < 1e-5f && n.y == 1.0f);
    static LabRun run;
    run_lab(&run, lab_find("decals"), 1, 1600);
    const LabDecals *s = LAB_AS(LabDecals, &run.state);
    CHECK(s->ticks == 1600 && !s->spray);   /* spray on at 0.5 s, off at 25 s */
    CHECK(s->thrown > 350);                 /* (1500 - 30) / 4 sprayed, and the FIRE throws */
    for (int k = SHAPE_FLOOR; k <= SHAPE_FIGURE; k++) CHECK(s->landed[k] > 0);
    /* The pool, fed one mark every SPRAY_EVERY ticks as the spray does. */
    static Depth3 pass;
    static Depth3Vertex verts[8];
    depth3_begin_collect(&pass, verts, 8);
    for (Uint64 t = 1; t <= 1000; t++) {
        if (!depth3_begin(&pass, NULL)) break;
        depth3_decals_clock(&pass, t, 0.0f);
        depth3_decals_limit(&pass, LIMIT);
        if (t % SPRAY_EVERY == 0) {
            const Depth3Decal k = depth3_decal_preset(DEPTH3_DECALS_BLOOD, vec3(0, 0, (float)t * 0.01f), vec3(0, 1, 0), 0.8f, (Uint32)t);
            (void)depth3_decal(&pass, &k, t);
        }
        depth3_end(&pass, NULL, NULL);
    }
    const Depth3DecalStats st = depth3_decals_stats(&pass);
    CHECK(st.total == 250 && st.alive == LIMIT && st.replaced == 250 - LIMIT);
    depth3_shutdown(&pass);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(decals, LabDecals, "DECALS", "MARKS LAID ON ANY SURFACE: BLOOD, SCORCH, HOLES. FIRE: THROW  ALT: SPRAY",
           "lit", lab_decals_check);
