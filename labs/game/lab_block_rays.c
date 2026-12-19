/* =============================================================================
 * game/lab_block_rays.c: the BLOCK RAYS lab: rays and a walking body in a
 *                        block grid (physics/block3d_ray.h, block3d_sweep.h,
 *                        block3d_trace.h)
 *
 * What it shows: a patch of block world, 3 x 3 columns (48 x 48 m), made by
 * the engine's plain generator (rolling grass, a pond), with a course built
 * on a levelled plate: stairs of single blocks up to a platform four high
 * (and a drop off its end), and a long wall of separate blocks. The player
 * WALKS it in first person with the engine's own walking body
 * (physics/pmove3d.h, unchanged) through the grid's trace: up the stairs a
 * block at a time (the lab's step is 1.05 m), off the platform, along the
 * wall and over the seams between blocks without catching.
 *
 * A ray from the eye finds the cell looked at (up to REACH metres): its
 * shell glows, the face the ray entered by is lit. FIRE digs that cell; ALT
 * (on release) puts a block on that face, in the cell in front of it,
 * unless the body is in the way; FIRE pressed while ALT is held jumps (and
 * then ALT places nothing). The readout says what the feet stand on and are
 * in, what the eye is in, the cell and face looked at, the cells the ray
 * walked, and what a tick of the body costs (a copy of it walked one tick
 * more and timed while drawing: the rules never read the clock).
 *
 * The drawing is no mesher (B4 brings that): each face of a cell beside a
 * cell that is not opaque is one polygon of the lit pass, every frame, as
 * in the BLOCKS lab.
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
#include "physics/block3d_gen.h"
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
    LAB_SECTIONS = 4,     /* 64 cells tall: y -32 .. 31 */
    LAB_PAGES = 240,      /* 120 KB of cells: the patch takes about 120 pages, the rest is room to build */
    LAB_Y_MIN = -32,
};
#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)

enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_WATER, KIND_BRICK, KIND_PLACED, LAB_KIND_COUNT };

typedef struct LabBlockRays {
    Uint64      store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    PmoveBody   body;
    Block3Ray   look;          /* the ray from the eye, after this tick's edits */
    Block3Stand stand;         /* what the body stands on and is in */
    bool        alt_used;      /* FIRE went down while ALT was held: no block on ALT's release */
    bool        alt_was;       /* ALT was down last tick */
    int         dug, placed, refused;
    int         stuck;         /* ticks the body's box was inside a solid cell (never, if all is well) */
    int         jumps, steps;  /* jumps taken; ticks a step up was walked */
    int         slid;          /* ticks sliding along the wall */
    float       top;           /* the highest the feet have stood */
    float       ground_y;      /* the feet's height when last on the ground */
    float       drop;          /* the longest fall landed */
} LabBlockRays;

static void lab_block_rays_start(LabBlockRays *s, Uint64 seed);
static void lab_block_rays_update(LabBlockRays *s, const LabTick *t);
static void lab_block_rays_draw(const LabBlockRays *s, Renderer *r, float alpha, float time);
static void lab_block_rays_bot(const LabBlockRays *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float REACH       = 6.0f;     /* how far the eye's ray reaches */
static const float STEP_UP     = 1.05f;    /* the body walks up a whole block (pmove3's default is 0.55 m) */
static const float TURN_RATE   = 2.4f;     /* LOOK at a full push, radians a second */
static const float MOUSE_TURN  = 0.003f;   /* radians a pixel of mouse motion */
static const float PITCH_MOST  = 1.45f;
static const float WALL_Z      = 16.0f;    /* the wall's near side */
static const float HUD_X       = 40.0f;
static const float HUD_Y       = 900.0f;
static const float HUD_SIZE    = 17.0f;
static const float HUD_STEP    = 30.0f;
static const Vec3  SPAWN       = { 8.5f, 5.0f, 10.5f };

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.42f, 0.42f, 0.45f, 1.0f } } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.30f, 0.18f, 1.0f } } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.30f, 0.62f, 0.22f, 1.0f } } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .state_use = BLOCK3_STATE_LEVEL, .look = { .colour = { 0.15f, 0.35f, 0.75f, 1.0f } } },
    [KIND_BRICK] = { .name = "brick", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.62f, 0.28f, 0.22f, 1.0f } } },
    [KIND_PLACED] = { .name = "placed", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                      .look = { .colour = { 0.85f, 0.80f, 0.55f, 1.0f }, .glow = 0.15f } },
};

/* The land round the course: low hills round y = 4, a pond under y = 2. */
static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .water = KIND_WATER,
    .ground_y = 4, .water_y = 2, .under_depth = 3, .hills = 3.0f, .hill_size = 22.0f,
};

static const Color LOOK_SHELL = { 0.3f, 0.75f, 0.7f, 1.0f };
static const Color LOOK_FACE  = { 1.0f, 0.95f, 0.4f, 1.0f };
static const Color BODY       = { 0.9f, 0.5f, 0.9f, 1.0f };
static const Color HUD_TEXT   = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };

static Block3Draft g_draft;   /* 512 KB of scratch for generating, used only inside start */

static Block3Grid *grid(LabBlockRays *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabBlockRays *s) { return (const Block3Grid *)(const void *)s->store; }

/* The grid as rays and bodies see it: the floats measured from cell (0, 0, 0). */
static Block3Frame lab_frame(const LabBlockRays *s)
{
    return (Block3Frame){ cgrid(s), KINDS, LAB_KIND_COUNT, { 0, 0, 0 } };
}

static PmoveTuning lab_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = STEP_UP;
    t.move_speed = 7.0f;
    return t;
}

/* The course on a levelled plate (top cells at y = 4): stairs of single
 * blocks up to a platform four high, and a wall of separate blocks. */
static void build_course(Block3Grid *g)
{
    block3_fill(g, (Block3Pos){ 4, 0, 4 }, (Block3Pos){ 43, 3, 21 }, BLOCK3_CELL(KIND_DIRT, 0));
    block3_fill(g, (Block3Pos){ 4, 4, 4 }, (Block3Pos){ 43, 4, 21 }, BLOCK3_CELL(KIND_GRASS, 0));
    block3_fill(g, (Block3Pos){ 4, 5, 4 }, (Block3Pos){ 43, 31, 21 }, 0);
    for (Sint32 i = 0; i < 4; i++)   /* stairs: 1, 2, 3, 4 blocks */
        block3_fill(g, (Block3Pos){ 12 + i, 5, 8 }, (Block3Pos){ 12 + i, 5 + i, 12 }, BLOCK3_CELL(KIND_STONE, 0));
    block3_fill(g, (Block3Pos){ 16, 5, 8 }, (Block3Pos){ 19, 8, 12 }, BLOCK3_CELL(KIND_STONE, 0));
    for (Sint32 x = 6; x <= 43; x++)   /* the wall: bricks and stone in turn, so its seams show */
        for (Sint32 y = 5; y <= 7; y++)
            block3_set(g, x, y, (Sint32)WALL_Z, BLOCK3_CELL(((x + y) & 1) ? KIND_BRICK : KIND_STONE, 0));
}

static void lab_block_rays_start(LabBlockRays *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    cfg.below = BLOCK3_CELL(KIND_STONE, 0);   /* a floor under the world */
    if (!block3_init(grid(s), sizeof s->store, &cfg)) return;
    for (Sint32 i = 0; i < LAB_COLUMNS; i++) {
        block3_draft_begin(&g_draft, &cfg, i % LAB_SIDE, i / LAB_SIDE);
        block3_generate_layers(&LAYERS, seed, &g_draft);
        block3_column_load_draft(grid(s), &g_draft, false);
    }
    build_course(grid(s));
    const PmoveTuning tuning = lab_tuning();
    pmove3_spawn(&s->body, &tuning, SPAWN, SDL_PI_F * 0.5f);   /* facing east (+x), up the stairs */
    s->top = s->ground_y = SPAWN.y;
}

/* The way the eye looks: yaw 0 north (+z), pitch down from level. */
static Vec3 look_dir(float yaw, float pitch)
{
    return vec3(SDL_sinf(yaw) * SDL_cosf(pitch), -SDL_sinf(pitch), SDL_cosf(yaw) * SDL_cosf(pitch));
}

/* Steers and walks the body one tick, and keeps the numbers the check reads. */
static void walk(LabBlockRays *s, const LabTick *t, bool jump)
{
    const Input *in = t->in;
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt + in->mouse_dx * MOUSE_TURN;
    b->pitch = SDL_clamp(b->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt + in->mouse_dy * MOUSE_TURN, -PITCH_MOST, PITCH_MOST);
    const bool was_on_ground = b->on_ground;
    const PmoveTuning tuning = lab_tuning();
    const Block3Frame frame = lab_frame(s);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x, .jump = jump };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
    if (block3_box_overlaps(&frame, pmove3_centre(&tuning, s->body.pos, s->body.crouched), pmove3_half(&tuning, s->body.crouched))) s->stuck++;
    if (was_on_ground && !b->on_ground && b->vel.y > tuning.jump_speed * 0.5f) s->jumps++;
    if (was_on_ground && b->on_ground && b->pos.y - b->prev_pos.y > 0.5f) s->steps++;
    if (!was_on_ground && b->on_ground) s->drop = SDL_max(s->drop, s->ground_y - b->pos.y);
    if (b->on_ground) s->ground_y = b->pos.y;
    s->top = SDL_max(s->top, b->on_ground ? b->pos.y : s->top);
    if (b->pos.z > WALL_Z - tuning.half_width - 0.02f && SDL_fabsf(b->vel.x) > 2.0f) s->slid++;
}

/* Whether a cell is clear of the body's box (a block may go there). */
static bool clear_of_body(const LabBlockRays *s, Block3Pos c)
{
    const PmoveTuning tuning = lab_tuning();
    const Vec3 mid = pmove3_centre(&tuning, s->body.pos, s->body.crouched), half = pmove3_half(&tuning, s->body.crouched);
    return (float)c.x >= mid.x + half.x || (float)(c.x + 1) <= mid.x - half.x || (float)c.y >= mid.y + half.y ||
           (float)(c.y + 1) <= mid.y - half.y || (float)c.z >= mid.z + half.z || (float)(c.z + 1) <= mid.z - half.z;
}

/* FIRE digs the cell looked at; ALT's release places a block in front of its face. */
static void edit(LabBlockRays *s, const Input *in, bool fire, bool alt)
{
    Block3Grid *g = grid(s);
    if (input_pressed(in, ACTION_FIRE) && !alt && s->look.hit && !s->look.inside && s->look.cell.y >= LAB_Y_MIN) {
        if (block3_set(g, s->look.cell.x, s->look.cell.y, s->look.cell.z, 0)) s->dug++;
        else s->refused++;
    }
    if (alt && !s->alt_was) s->alt_used = false;
    if (alt && fire) s->alt_used = true;
    if (!alt && s->alt_was && !s->alt_used && s->look.hit && !s->look.inside) {
        const Block3Pos at = s->look.before;   /* empty, but for a ray slipping exactly between three solid cells */
        const bool empty = (block3_kind(KINDS, LAB_KIND_COUNT, block3_get(g, at.x, at.y, at.z))->flags & BLOCK3_REPLACEABLE) != 0;
        if (empty && clear_of_body(s, at) && block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(KIND_PLACED, 0))) s->placed++;
        else s->refused++;
    }
    s->alt_was = alt;
}

static void lab_block_rays_update(LabBlockRays *s, const LabTick *t)
{
    Block3Grid *g = grid(s);
    if (g->magic != BLOCK3_MAGIC) return;
    if (t->mouse_look != NULL) *t->mouse_look = true;   /* the mouse turns the view */
    const bool fire = input_down(t->in, ACTION_FIRE), alt = input_down(t->in, ACTION_ALT);
    walk(s, t, fire && alt);
    const Block3Frame frame = lab_frame(s);
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
    edit(s, t->in, fire, alt);
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);   /* after the edits */
    const PmoveTuning tuning = lab_tuning();
    s->stand = block3_stand(&frame, s->body.pos, tuning.half_width, s->body.eye);
}

/* ---- The draw side ---------------------------------------------------------------- */

/* The four corners of face 'f' (-x +x -y +y -z +z) of the cell at (x, y, z), grown by 'grow', and its normal. */
static Vec3 face_corners(int f, float x, float y, float z, float grow, Vec3 p[4])
{
    const int axis = f / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float lo[3] = { x - grow, y - grow, z - grow }, hi[3] = { x + 1 + grow, y + 1 + grow, z + 1 + grow };
    for (int k = 0; k < 4; k++) {
        float c[3];
        c[axis] = (f % 2) ? hi[axis] : lo[axis];
        c[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
        c[v] = (k >= 2) ? hi[v] : lo[v];
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);   /* the winding turned on the low faces: each faces out */
    }
    return block3_face_normal(f);
}

/* One section: every face beside a cell that is not opaque. */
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
                    const Vec3 nrm = face_corners(f, (float)(near->cx * 16 + x), y0 + (float)y, (float)(near->cz * 16 + z), 0.0f, p);
                    if (k == KIND_WATER) for (int q = 0; q < 4; q++) p[q].y -= 0.15f;
                    depth3_polygon(d, p, 4, nrm, kind->look.colour, kind->look.glow, DEPTH3_PATTERN_PLAIN);
                }
            }
        }
    }
}

/* The cell looked at: a glowing shell, and the face the ray came in by, lit. */
static void draw_look(Depth3 *d, const Block3Ray *look)
{
    if (!look->hit) return;
    const float x = (float)look->cell.x, y = (float)look->cell.y, z = (float)look->cell.z;
    for (int f = 0; f < 6; f++) {
        Vec3 p[4];
        const Vec3 n = face_corners(f, x, y, z, 0.01f, p);
        if (f == look->face) {
            const Vec3 out = vec3_scale(n, 0.02f);
            for (int q = 0; q < 4; q++) p[q] = vec3_add(p[q], out);
            depth3_polygon(d, p, 4, n, LOOK_FACE, 1.2f, DEPTH3_PATTERN_PLAIN);
        } else {
            depth3_polygon(d, p, 4, n, LOOK_SHELL, 0.1f, DEPTH3_PATTERN_PLAIN);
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
        const Vec3 n = face_corners(f, 0.0f, 0.0f, 0.0f, 0.0f, p);
        for (int q = 0; q < 4; q++) p[q] = vec3(p[q].x > 0.5f ? hi.x : lo.x, p[q].y > 0.5f ? hi.y : lo.y, p[q].z > 0.5f ? hi.z : lo.z);
        depth3_polygon(d, p, 4, n, BODY, 0.4f, DEPTH3_PATTERN_PLAIN);
    }
}

static void draw_world(const LabBlockRays *s, Depth3 *d, Renderer *r, float alpha, float time)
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
    if (over) depth3_look_at(&scene, vec3_add(feet, vec3(-9.0f, 11.0f, -10.0f)), vec3_add(feet, vec3(2.0f, 0.0f, 3.0f)), vec3(0, 1, 0));
    const Block3Grid *g = cgrid(s);
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(g, cx, cz);
            for (Uint32 sy = 1; sy <= 2; sy++) draw_section(d, g, &near, sy);   /* y -16 .. 15: the land and the course */
        }
    }
    draw_look(d, &s->look);
    if (over) draw_body(d, feet, b->crouched);
    depth3_end(d, r, &scene);
}

/* The frame with a count of the sweeps asked of it (the readout's). */
typedef struct CountedFrame {
    Block3Frame frame;
    Uint32      traces;
} CountedFrame;

static void counted_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    CountedFrame *c = user;
    c->traces++;
    block3_pmove_trace(&c->frame, start, end, half, out);
}

/* What a tick of the body costs here: a COPY of it walked one tick more,
 * timed (pmove3_tick is pure: the state is only read); the least of four
 * tries, so the first one's cold caches after drawing do not count. */
static double body_cost_us(const LabBlockRays *s, Uint32 *traces)
{
    const PmoveTuning tuning = lab_tuning();
    const PmoveCmd cmd = { .forward = 1.0f };
    double best = 1.0e9;
    for (int i = 0; i < 4; i++) {
        PmoveBody b = s->body;
        CountedFrame c = { lab_frame(s), 0 };
        const PmoveWorld pw = { counted_trace, &c };
        const Uint64 at = SDL_GetPerformanceCounter();
        pmove3_tick(&b, &tuning, &pw, &cmd, GAME_TICK_DT);
        best = SDL_min(best, (double)(SDL_GetPerformanceCounter() - at) * 1.0e6 / (double)SDL_GetPerformanceFrequency());
        *traces = c.traces;
    }
    return best;
}

static const char *kind_name(Block3Cell c)
{
    return block3_kind(KINDS, LAB_KIND_COUNT, c)->name;
}

static void draw_hud(const LabBlockRays *s, Renderer *r)
{
    static const char *const FACES[6] = { "-X", "+X", "-Y (BOTTOM)", "+Y (TOP)", "-Z", "+Z" };
    const PmoveBody *b = &s->body;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.5f), (float)GAME_WIDTH, HUD_STEP * 4.6f, (Color){ 0, 0, 0, 0.55f });
    char line[240];
    SDL_snprintf(line, sizeof line, "FEET %.2f %.2f %.2f  %s  STANDING ON %s  FEET IN %s  EYE IN %s", (double)b->pos.x, (double)b->pos.y,
                 (double)b->pos.z, b->on_ground ? "ON THE GROUND" : "IN THE AIR", s->stand.on ? kind_name(s->stand.under) : "NOTHING",
                 kind_name(s->stand.feet), kind_name(s->stand.eyes));
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    if (s->look.hit && !s->look.inside)
        SDL_snprintf(line, sizeof line, "LOOKING AT %s (%d %d %d), FACE %s, %.2f M; A BLOCK WOULD GO AT (%d %d %d); THE RAY WALKED %u CELLS",
                     kind_name(s->look.value), (int)s->look.cell.x, (int)s->look.cell.y, (int)s->look.cell.z, FACES[s->look.face],
                     (double)s->look.distance, (int)s->look.before.x, (int)s->look.before.y, (int)s->look.before.z, (unsigned)s->look.visited);
    else
        SDL_snprintf(line, sizeof line, "LOOKING AT NOTHING WITHIN %.0f M (THE RAY WALKED %u CELLS)", (double)REACH, (unsigned)s->look.visited);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    Uint32 traces = 0;
    const double us = body_cost_us(s, &traces);
    SDL_snprintf(line, sizeof line, "A BODY TICK HERE: %u SWEEPS, %.1f US  DUG %d  PLACED %d  REFUSED %d  JUMPS %d  STEPS UP %d  LONGEST FALL %.1f M",
                 (unsigned)traces, us, s->dug, s->placed, s->refused, s->jumps, s->steps, (double)s->drop);
    lab_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "MOVE: WALK   LOOK OR MOUSE: TURN   FIRE: DIG   ALT (LET GO): PLACE   FIRE WHILE ALT IS HELD: JUMP",
                   vec2(HUD_X, HUD_Y + 3.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_rays_draw(const LabBlockRays *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && cgrid(s)->magic == BLOCK3_MAGIC) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

/* The bot: up the stairs and off the platform, along the wall with a jump,
 * then digging and placing round about. */
static void lab_block_rays_bot(const LabBlockRays *s, Input *in, Uint64 tick)
{
    float yaw = SDL_PI_F * 0.5f, pitch = 0.15f;   /* east, up the stairs */
    in->axis[AXIS_MOVE_Y] = -1.0f;
    if (tick >= 100 && tick < 230) yaw = SDL_PI_F * 0.25f;   /* north-east: into the wall, then along it */
    if (tick >= 230 && tick < 330) yaw = SDL_PI_F * 1.5f;    /* back west, along the plate */
    if (tick >= 330) {                                       /* stand and work */
        in->axis[AXIS_MOVE_Y] = (tick % 120) < 20 ? -1.0f : 0.0f;
        yaw = SDL_PI_F * 0.25f + (float)((tick / 120) % 4) * 1.4f;
        pitch = 0.75f;
        in->down[ACTION_FIRE] = (tick % 60) == 30;
        in->down[ACTION_ALT] = (tick % 60) >= 45 && (tick % 60) < 48;
    }
    const bool jump = tick >= 200 && tick < 206;
    if (jump) in->down[ACTION_FIRE] = in->down[ACTION_ALT] = true;
    const float turn = SDL_atan2f(SDL_sinf(yaw - s->body.yaw), SDL_cosf(yaw - s->body.yaw));
    in->axis[AXIS_LOOK_X] = SDL_clamp(turn * 4.0f, -1.0f, 1.0f);
    in->axis[AXIS_LOOK_Y] = SDL_clamp((pitch - s->body.pitch) * 4.0f, -1.0f, 1.0f);
}

/* ---- The lab's own checks (labs.world runs them) ----------------------------------------- */

static void lab_block_rays_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("block_rays"), 1, LAB_TEST_TICKS);
    const LabBlockRays *s = LAB_CONST_AS(LabBlockRays, &run.state);
    REQUIRE(cgrid(s)->magic == BLOCK3_MAGIC);
    CHECK(s->stuck == 0);                                  /* the box was never inside a block */
    CHECK(s->steps >= 4 && s->top > SPAWN.y + 3.9f);       /* up the stairs a block at a time, onto the platform */
    CHECK(s->drop > 3.5f);                                 /* and off it */
    CHECK(s->slid > 30 && s->jumps > 0);                   /* along the wall's seams, with a jump */
    CHECK(s->dug > 0 && s->placed > 0);
    CHECK(cgrid(s)->refused_cells == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(block_rays, LabBlockRays, "BLOCK RAYS", "RAYS AND A WALKING BODY IN A BLOCK GRID: DIG, PLACE, WALK THE SEAMS", "world", lab_block_rays_check);
