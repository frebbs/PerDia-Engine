/* =============================================================================
 * game/lab_swim.c: the SWIM lab: the walking body in a liquid
 *                  (physics/pmove3d.h's "Liquids", measured in a block world
 *                  by block3_liquid_depth, physics/block3d_sweep.h)
 *
 * What it shows: a pool six blocks deep in a plate of stone, its rim a
 * block above the water, and a tower beside it to jump from. The player
 * walks off the tower (an 11 m fall, braked by the water: no hard landing
 * on the bed), floats up and settles at the surface when left alone, dives
 * and swims along the view, rises with JUMP, and at the rim climbs out
 * with JUMP and forward, with the engine's default step (0.55 m). Each
 * tick the lab measures the water over the feet (block3_liquid_depth) and
 * hands it to the body in its command (PmoveCmd.liquid): the body itself
 * knows nothing of blocks.
 *
 * Controls: MOVE swims or walks, LOOK or the mouse turns and pitches the
 * view (swimming goes along it), FIRE is JUMP (swims up; at the rim with
 * forward, climbs out), ALT dives (CROUCH). The readout says how deep the
 * feet are, whether it swims, its speed and the counts the check reads.
 * The view goes blue when the eye is under the water.
 *
 * The drawing is no mesher: each face of a cell beside a cell that is not
 * opaque is one polygon of the lit pass, every frame, as in the BLOCK RAYS
 * lab; the water is drawn by its top faces only.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_sweep.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"
#include "game/labs_gpu.h"

/* The grid's shape and pools. */
enum {
    LAB_SIDE = 3,
    LAB_COLUMNS = LAB_SIDE * LAB_SIDE,
    LAB_SECTIONS = 2,     /* 32 cells tall: y -16 .. 15 */
    LAB_PAGES = 240,
    LAB_Y_MIN = -16,
};
#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)

enum { KIND_AIR, KIND_STONE, KIND_TILE, KIND_WATER, LAB_KIND_COUNT };

typedef struct LabSwim {
    Uint64    store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    PmoveBody body;
    float     liquid;        /* the water over the feet, measured before the last tick */
    int       stuck;         /* ticks the body's box was inside a solid cell (never, if all is well) */
    float     entry_speed;   /* the fastest it fell into the water, m/s */
    float     bed_speed;     /* the fastest it came down onto the pool's bed, m/s */
    float     deepest;       /* the lowest the feet went */
    int       floating;      /* ticks swimming, still, the surface float_depth over the feet */
    int       swim_ticks;
    int       climbs;        /* times it climbed out onto the rim */
    bool      from_water;    /* it has swum since it last landed */
} LabSwim;

static void lab_swim_start(LabSwim *s, Uint64 seed);
static void lab_swim_update(LabSwim *s, const LabTick *t);
static void lab_swim_draw(const LabSwim *s, Renderer *r, float alpha, float time);
static void lab_swim_bot(const LabSwim *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float LIQUID_REACH = 4.0f;    /* the depth measured: past the body's height, nothing it moves by is cut */
static const float TURN_RATE    = 2.4f;    /* LOOK at a full push, radians a second */
static const float MOUSE_TURN   = 0.003f;  /* radians a pixel of mouse motion */
static const float PITCH_MOST   = 1.45f;
static const float WATER_DROP   = 0.1f;    /* the water's top drawn this far below its cell's top */
static const float HUD_X        = 40.0f;
static const float HUD_Y        = 930.0f;
static const float HUD_SIZE     = 17.0f;
static const float HUD_STEP     = 30.0f;
static const Vec3  SPAWN        = { 9.5f, 11.0f, 19.5f };   /* on the tower, facing the pool (east) */
static const float RIM_X        = 28.0f;   /* the pool's east rim */

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.45f, 0.45f, 0.48f, 1.0f } } },
    [KIND_TILE] = { .name = "tile", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.75f, 0.82f, 0.85f, 1.0f } } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .look = { .colour = { 0.15f, 0.40f, 0.80f, 1.0f } } },
};

static const Color BODY       = { 0.9f, 0.5f, 0.9f, 1.0f };
static const Color UNDER      = { 0.05f, 0.25f, 0.55f, 0.45f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

static Block3Draft g_draft;   /* 512 KB of scratch for loading columns, used only inside start */

static Block3Grid *grid(LabSwim *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabSwim *s) { return (const Block3Grid *)(const void *)s->store; }

/* The grid as bodies see it: the floats measured from cell (0, 0, 0). */
static Block3Frame lab_frame(const LabSwim *s)
{
    return (Block3Frame){ cgrid(s), KINDS, LAB_KIND_COUNT, { 0, 0, 0 } };
}

static PmoveTuning lab_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();   /* the default step (0.55 m): climbing out is the swim's own */
    t.move_speed = 7.0f;
    return t;
}

/* A plate of stone (its top at y = 1), the pool (x and z 12 .. 27, water
 * y -6 .. -1: the surface at y = 0, a block under the rim) lined with
 * tiles, and the tower (x 8 .. 10, z 18 .. 20, its top at y = 11). */
static void build_world(Block3Grid *g)
{
    block3_fill(g, (Block3Pos){ 0, -16, 0 }, (Block3Pos){ 47, 0, 47 }, BLOCK3_CELL(KIND_STONE, 0));
    block3_fill(g, (Block3Pos){ 11, -7, 11 }, (Block3Pos){ 28, 0, 28 }, BLOCK3_CELL(KIND_TILE, 0));
    block3_fill(g, (Block3Pos){ 12, -6, 12 }, (Block3Pos){ 27, -1, 27 }, BLOCK3_CELL(KIND_WATER, 0));
    block3_fill(g, (Block3Pos){ 12, 0, 12 }, (Block3Pos){ 27, 0, 27 }, 0);
    block3_fill(g, (Block3Pos){ 8, 1, 18 }, (Block3Pos){ 10, 10, 20 }, BLOCK3_CELL(KIND_STONE, 0));
}

static void lab_swim_start(LabSwim *s, Uint64 seed)
{
    (void)seed;   /* one world */
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    cfg.below = BLOCK3_CELL(KIND_STONE, 0);
    if (!block3_init(grid(s), sizeof s->store, &cfg)) return;
    for (Sint32 i = 0; i < LAB_COLUMNS; i++) {
        block3_draft_begin(&g_draft, &cfg, i % LAB_SIDE, i / LAB_SIDE);   /* empty columns: the world is built below */
        block3_column_load_draft(grid(s), &g_draft, false);
    }
    build_world(grid(s));
    const PmoveTuning tuning = lab_tuning();
    pmove3_spawn(&s->body, &tuning, SPAWN, SDL_PI_F * 0.5f);
    s->deepest = SPAWN.y;
}

/* Keeps the numbers the check reads, after a tick. */
static void count(LabSwim *s, const PmoveTuning *tuning, bool was_on_ground, float fall)
{
    const PmoveBody *b = &s->body;
    if (s->liquid > 0.0f && s->liquid < tuning->swim_depth && b->vel.y < 0.0f) s->entry_speed = SDL_max(s->entry_speed, fall);
    if (b->on_ground && !was_on_ground && b->pos.y < -5.0f) s->bed_speed = SDL_max(s->bed_speed, fall);
    s->deepest = SDL_min(s->deepest, b->pos.y);
    if (b->swimming) s->swim_ticks++;
    if (b->swimming && vec3_length(b->vel) < 0.05f && SDL_fabsf(-b->pos.y - tuning->float_depth) < 0.05f) s->floating++;
    if (b->swimming) s->from_water = true;
    if (b->on_ground && !was_on_ground && s->from_water && b->pos.y > 0.9f) s->climbs++;   /* out onto the rim */
    if (b->on_ground) s->from_water = false;
}

static void lab_swim_update(LabSwim *s, const LabTick *t)
{
    if (cgrid(s)->magic != BLOCK3_MAGIC) return;
    if (t->mouse_look != NULL) *t->mouse_look = true;   /* the mouse turns the view */
    const Input *in = t->in;
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt + in->mouse_dx * MOUSE_TURN;
    b->pitch = SDL_clamp(b->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt + in->mouse_dy * MOUSE_TURN, -PITCH_MOST, PITCH_MOST);
    const PmoveTuning tuning = lab_tuning();
    const Block3Frame frame = lab_frame(s);
    const bool was_on_ground = b->on_ground;
    const float fall = -b->vel.y;
    s->liquid = block3_liquid_depth(&frame, b->pos, LIQUID_REACH);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = input_down(in, ACTION_FIRE),
                           .crouch = input_down(in, ACTION_ALT), .liquid = s->liquid };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
    if (block3_box_overlaps(&frame, pmove3_centre(&tuning, b->pos, b->crouched), pmove3_half(&tuning, b->crouched))) s->stuck++;
    count(s, &tuning, was_on_ground, fall);
}

/* ---- The draw side ---------------------------------------------------------------- */

/* The four corners of face 'f' (-x +x -y +y -z +z) of the cell at (x, y, z), and its normal. */
static Vec3 face_corners(int f, float x, float y, float z, Vec3 p[4])
{
    const int axis = f / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float lo[3] = { x, y, z }, hi[3] = { x + 1, y + 1, z + 1 };
    for (int k = 0; k < 4; k++) {
        float c[3];
        c[axis] = (f % 2) ? hi[axis] : lo[axis];
        c[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
        c[v] = (k >= 2) ? hi[v] : lo[v];
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);   /* the winding turned on the low faces: each faces out */
    }
    return block3_face_normal(f);
}

/* One section: every face beside a cell that is not opaque; water by its top under air. */
static void draw_section(Depth3 *d, const Block3Grid *g, const Block3Near *near, Uint32 sy)
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];   /* 11 KB: static, as draw runs on one thread */
    static const int STEP[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    block3_near_padded(g, near, sy, pad);
    const float y0 = (float)(LAB_Y_MIN + (Sint32)sy * 16);
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) {
                const Block3Cell c = pad[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)];
                const Uint32 k = block3_kind_of(c);
                if (k == KIND_AIR) continue;
                const Block3Kind *kind = block3_kind(KINDS, LAB_KIND_COUNT, c);
                for (int f = 0; f < 6; f++) {
                    const Block3Cell n = pad[((y + 1 + STEP[f][1]) * 18 + (z + 1 + STEP[f][2])) * 18 + (x + 1 + STEP[f][0])];
                    const bool shows = k == KIND_WATER ? (f == 3 && block3_kind_of(n) == KIND_AIR)
                                                       : block3_sight(KINDS, LAB_KIND_COUNT, n) != BLOCK3_SIGHT_OPAQUE;
                    if (!shows) continue;
                    Vec3 p[4];
                    const Vec3 nrm = face_corners(f, (float)(near->cx * 16 + x), y0 + (float)y, (float)(near->cz * 16 + z), p);
                    if (k == KIND_WATER) for (int q = 0; q < 4; q++) p[q].y -= WATER_DROP;
                    depth3_polygon(d, p, 4, nrm, kind->look.colour, kind->look.glow, DEPTH3_PATTERN_PLAIN);
                }
            }
        }
    }
}

/* The body's box, for the view from above (first person does not see it). */
static void draw_body(Depth3 *d, Vec3 feet, bool crouched)
{
    const PmoveTuning tuning = lab_tuning();
    const Vec3 mid = pmove3_centre(&tuning, feet, crouched), half = pmove3_half(&tuning, crouched);
    const Vec3 lo = vec3_sub(mid, half), hi = vec3_add(mid, half);
    for (int f = 0; f < 6; f++) {
        Vec3 p[4];
        const Vec3 n = face_corners(f, 0.0f, 0.0f, 0.0f, p);
        for (int q = 0; q < 4; q++) p[q] = vec3(p[q].x > 0.5f ? hi.x : lo.x, p[q].y > 0.5f ? hi.y : lo.y, p[q].z > 0.5f ? hi.z : lo.z);
        depth3_polygon(d, p, 4, n, BODY, 0.4f, DEPTH3_PATTERN_PLAIN);
    }
}

static void draw_world(const LabSwim *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const PmoveBody *b = &s->body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    const float yaw = b->prev_yaw + (b->yaw - b->prev_yaw) * alpha, pitch = b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
    const float eye = b->prev_eye + (b->eye - b->prev_eye) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.eye = vec3_add(feet, vec3(0.0f, eye, 0.0f));
    scene.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    scene.time = time;
    const bool over = snap_view_is("over");
    if (over) depth3_look_at(&scene, vec3(4.0f, 16.0f, 4.0f), vec3(20.0f, -2.0f, 20.0f), vec3(0, 1, 0));
    const Block3Grid *g = cgrid(s);
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(g, cx, cz);
            for (Uint32 sy = 0; sy < LAB_SECTIONS; sy++) draw_section(d, g, &near, sy);
        }
    }
    if (over) draw_body(d, feet, b->crouched);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabSwim *s, Renderer *r)
{
    const PmoveBody *b = &s->body;
    const PmoveTuning tuning = lab_tuning();
    if (s->liquid > b->eye && !snap_view_is("over"))   /* the eye under the water */
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), (float)GAME_WIDTH, (float)GAME_HEIGHT, UNDER);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.6f, (Color){ 0, 0, 0, 0.55f });
    const char *how = b->water_jump > 0.0f ? "CLIMBING OUT" : b->swimming ? "SWIMMING" : s->liquid > 0.0f ? "WADING" : "ON LAND";
    char line[240];
    SDL_snprintf(line, sizeof line, "%s  WATER OVER THE FEET %.2f M (SWIMS FROM %.1f, FLOATS AT %.1f)  SPEED %.1f M/S  UP %.1f M/S  %s",
                 how, (double)s->liquid, (double)tuning.swim_depth, (double)tuning.float_depth, (double)vec3_length(b->vel),
                 (double)b->vel.y, b->on_ground ? "ON THE GROUND" : "");
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "INTO THE WATER AT %.1f M/S  ONTO THE BED AT %.1f M/S  DEEPEST %.1f M  CLIMBED OUT %d  STILL AFLOAT %d TICKS",
                 (double)s->entry_speed, (double)s->bed_speed, (double)s->deepest, s->climbs, s->floating);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    font_draw_text(r, "MOVE: SWIM OR WALK   LOOK OR MOUSE: TURN, SWIM ALONG THE VIEW   FIRE: JUMP, SWIM UP, CLIMB OUT   ALT: DIVE",
                   vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_swim_draw(const LabSwim *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && cgrid(s)->magic == BLOCK3_MAGIC) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

/* The bot: off the tower into the pool, left alone to float, a dive along
 * the view, then up with JUMP across to the east rim and out. */
static void lab_swim_bot(const LabSwim *s, Input *in, Uint64 tick)
{
    float pitch = 0.0f;
    const float yaw = SDL_PI_F * 0.5f;   /* east throughout */
    if (tick < 40) in->axis[AXIS_MOVE_Y] = -1.0f;          /* off the tower */
    else if (tick < 300) {}                                /* falls in, floats up and settles */
    else if (tick < 390) {                                 /* dives along the view */
        in->axis[AXIS_MOVE_Y] = -1.0f;
        pitch = 1.2f;
    } else {
        in->axis[AXIS_MOVE_Y] = -1.0f;                     /* up, to the rim, and out over it */
        in->down[ACTION_FIRE] = s->body.pos.y < 0.5f;   /* not once it is out */
    }
    const float turn = SDL_atan2f(SDL_sinf(yaw - s->body.yaw), SDL_cosf(yaw - s->body.yaw));
    in->axis[AXIS_LOOK_X] = SDL_clamp(turn * 4.0f, -1.0f, 1.0f);
    in->axis[AXIS_LOOK_Y] = SDL_clamp((pitch - s->body.pitch) * 4.0f, -1.0f, 1.0f);
}

/* ---- The lab's own checks (labs.world runs them) ----------------------------------------- */

static void lab_swim_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("swim"), 1, LAB_TEST_TICKS);
    const LabSwim *s = LAB_CONST_AS(LabSwim, &run.state);
    REQUIRE(cgrid(s)->magic == BLOCK3_MAGIC);
    const PmoveTuning tuning = lab_tuning();
    CHECK(s->stuck == 0);                              /* the box was never inside a block */
    CHECK(s->entry_speed > 12.0f);                     /* it hit the water fast ... */
    CHECK(s->bed_speed > 0.0f && s->bed_speed < tuning.swim_speed + 1.0f);   /* ... and the dive met the bed slowly */
    CHECK(s->deepest < -5.9f);
    CHECK(s->floating > 20);                           /* left alone, it settled afloat */
    CHECK(s->climbs == 1);                             /* and climbed out onto the rim */
    CHECK(s->body.on_ground && !s->body.swimming && s->body.pos.x > RIM_X && SDL_fabsf(s->body.pos.y - 1.0f) < 0.01f);
    CHECK(cgrid(s)->refused_cells == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(swim, LabSwim, "SWIM", "THE WALKING BODY IN WATER: FLOAT, DIVE, SWIM ALONG THE VIEW, CLIMB OUT", "world", lab_swim_check);
