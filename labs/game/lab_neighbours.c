/* =============================================================================
 * game/lab_neighbours.c: the NEIGHBOURS lab, a quarter of a million soft
 * spheres in a box, their neighbour grid built on the GPU before every step
 *
 * What it shows: render/gpu_neighbours.h (and render/gpu_scan.h under it).
 * 262,144 spheres start as a block in one end of a box (a dam) and fall,
 * spread and slosh. Before EVERY step (eight a frame) the GPU sorts them into
 * a grid of 65 x 39 x 33 cells (a counting sort: counts by atomics, a prefix
 * sum, a scatter), and the step's shader (labs/shaders/lab_neighbours_step.comp)
 * meets each sphere's neighbours through engine_neighbours.glsl: spheres that
 * overlap push apart (a spring and a damper: the soft-sphere contact), and
 * each is coloured by how many others are within the grid's cell, blue alone,
 * red crowded. Nothing goes through the CPU: the spheres are a buffer of
 * Depth3Points the step writes and the lit pass draws (render3d/depth3d_points.h).
 *
 * FIRE: a splash (every sphere kicked up). MOVE left and right: tilt the
 * gravity (the heap runs to one side). MOVE up: the dam again. ALT: time the
 * grid's build and a search at 256 thousand, 1 million and 4 million
 * particles, uniform and hashed (the frame waits, a second or two).
 * The first frame with a GPU CHECKS the GPU against the CPU (core/neighbours.h):
 * three scans (one, two and three levels), and a uniform and a hashed grid of
 * 100,000 particles, clumped and partly outside the box (every count, every
 * start, every cell's particles, every particle's neighbours).
 *
 * The rules (start, update) only count and steer: the clock, the tilt, the
 * presses. The spheres live on the GPU: DRAWING state (file-scope statics,
 * made by the first frame with a GPU, released through lab_gpu_on_release),
 * stepped by the draw to keep up with the rules' clock. With no GPU (the
 * tests) the draw shows the text; the check runs the CPU half.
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
#include "core/neighbours.h"
#include "render/font.h"
#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"
#include "render/gpu_neighbours.h"
#include "render/gpu_scan.h"
#include "render3d/depth3d_points.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabNeighbours {
    float  clock;              /* seconds since the start: the spheres are stepped to keep up with it */
    float  tilt, prev_tilt;    /* gravity's lean, radians, positive to +x (prev_: last tick's) */
    float  turn, prev_turn;    /* the camera's place round the box, radians */
    Uint32 splashes;           /* FIRE presses: the draw kicks the spheres once for each */
    Uint32 restarts;           /* MOVE up presses: the draw starts the dam again */
    Uint32 timings;            /* ALT presses: the draw times the grids */
    bool   up_held;            /* MOVE up was held last tick (a restart is its press) */
} LabNeighbours;

/* Starts the lab: level gravity, the camera at its first place. */
static void lab_neighbours_start(LabNeighbours *s, Uint64 seed);

/* One tick: the clock, the tilt towards MOVE, the presses. */
static void lab_neighbours_update(LabNeighbours *s, const LabTick *t);

/* Steps the spheres on the GPU to the rules' clock, then the box and the spheres, then the text. */
static void lab_neighbours_draw(const LabNeighbours *s, Renderer *r, float alpha, float time);

/* Splashes now and then, tilts, starts again, times once. */
static void lab_neighbours_bot(const LabNeighbours *s, Input *in, Uint64 tick);

/* ---- The numbers. Lengths in box units (the box is 2 x 1.2 x 1), seconds,
 * mass 1 a sphere. Physical laws, numbers tuned for the screen: a real sand
 * grain is far stiffer (it would need a thousand times the steps). ---------- */
enum {
    SIDE      = 64,                  /* the starting block: SIDE^3 spheres */
    PARTICLES = SIDE * SIDE * SIDE,  /* 262,144 */
    STEP_RATE = 480,                 /* steps a second of the lab's clock: 8 a frame at 60 */
    MOST_STEPS = 24,                 /* a frame catches up at most this many (then lets the clock go) */
    TIMED     = 3,                   /* sizes timed by ALT */
    TIME_REPEATS = 10,
    SCANS     = 3,                   /* scans checked */
    BOT_SPLASH_AT = GAME_TICK_RATE * 3, BOT_SPLASH_EVERY = GAME_TICK_RATE * 5,
    BOT_ALT_AT = GAME_TICK_RATE * 6,
};
static const float BOX[3]     = { 2.0f, 1.2f, 1.0f };
static const float SPACING    = 0.0145f;   /* the block's lattice */
static const float JITTER     = 0.01f;     /* each sphere off its lattice place by up to this share of the spacing */
static const float RADIUS     = 0.007f;    /* a sphere's: two radii are a little under the spacing */
static const float CELL       = 0.031f;    /* the grid's cell, and the colour's reach: 2.14 spacings (33 in the block) */
static const float STIFFNESS  = 20000.0f;  /* the contact's spring: sqrt(2 k) / STEP_RATE = 0.42, stable */
static const float DAMPING    = 40.0f;     /* the contact's damper (a fifth of critical for two spheres) */
static const float GRAVITY    = 1.2f;      /* box units a second squared */
static const float DRAG       = 0.05f;     /* the air's, 1 / s */
static const float KICK       = 1.6f;      /* a splash's upward speed */
static const float MOST_TILT  = 0.45f;     /* radians, at full MOVE */
static const float TILT_RATE  = 1.5f;      /* how fast the tilt follows MOVE, 1 / s */
static const float TURN_RATE  = 0.08f;     /* the camera's turn, radians a second */
static const float FULL_COUNT = 40.0f;     /* neighbours at full colour */
static const float LIGHT      = 0.12f;     /* each sphere's light (they add up: hundreds overlap on the screen) */
static const float SHOW_SCALE = 4.0f;      /* metres a box unit, on the screen */
static const NeighbourGrid GRID = { .cell = 0.031f, .dims = { 65, 39, 33 } };   /* covers BOX in cells of CELL */
static const Uint32 TIME_N[TIMED] = { 1u << 18, 1u << 20, 1u << 22 };
static const Uint32 TIME_DIMS[TIMED][3] = { { 32, 32, 32 }, { 64, 64, 32 }, { 64, 64, 128 } };   /* 8 a cell */
static const Uint32 SCAN_N[SCANS] = { 1000, 1u << 20, 3000000 };
static const float HUD_X = 40.0f, HUD_Y = 900.0f, HUD_SIZE = 18.0f, HUD_STEP = 32.0f;
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM  = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color GOOD     = { 0.5f, 0.95f, 0.6f, 1.0f };
static const Color BAD      = { 1.0f, 0.45f, 0.35f, 1.0f };
static const Color EDGE     = { 0.32f, 0.36f, 0.44f, 1.0f };
static const Color FLOOR    = { 0.07f, 0.075f, 0.09f, 1.0f };

/* ---- The rules ------------------------------------------------------------- */

static void lab_neighbours_start(LabNeighbours *s, Uint64 seed)
{
    (void)seed;   /* nothing random in the rules */
    s->turn = s->prev_turn = 0.6f;
}

static void lab_neighbours_update(LabNeighbours *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_tilt = s->tilt;
    s->prev_turn = s->turn;
    s->clock += t->dt;
    s->turn += TURN_RATE * t->dt;
    const float want = in->axis[AXIS_MOVE_X] * MOST_TILT;
    s->tilt += (want - s->tilt) * SDL_min(1.0f, TILT_RATE * t->dt);
    if (input_pressed(in, ACTION_FIRE)) {
        s->splashes++;
        lab_emit(t, EVT_LAB_PING, (int)s->splashes, (float)GAME_WIDTH * 0.5f);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->timings++;
        lab_emit(t, EVT_LAB_CHANGED, (int)s->timings, (float)GAME_WIDTH * 0.5f);
    }
    const bool up = in->axis[AXIS_MOVE_Y] < -0.5f;   /* up is negative */
    if (up && !s->up_held) {
        s->restarts++;
        lab_emit(t, EVT_LAB_CHANGED, (int)s->restarts, (float)GAME_WIDTH * 0.5f);
    }
    s->up_held = up;
}

/* ---- The starting block (pure: lab_neighbours_step.comp's START, in C, for the check) ---- */

/* A number in 0..1 from 'n': the shader's hash01. */
static float hash01(Uint32 n)
{
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 16;
    return (float)(n >> 8) / 16777216.0f;
}

/* Sphere i's starting place, out[3]. */
static void start_place(Uint32 i, float out[3])
{
    const Uint32 at[3] = { i % SIDE, (i / SIDE) % SIDE, i / (SIDE * SIDE) };
    for (int a = 0; a < 3; a++) {
        const float jitter = hash01(3u * i + (Uint32)a) - 0.5f;
        out[a] = SPACING * 2.0f + ((float)at[a] + jitter * 2.0f * JITTER) * SPACING;
    }
}

/* ---- The GPU side: drawing state, not the lab's state ----------------------------
 * Made by the first frame with a GPU and a lit pass, released by
 * release_gpu (handed to lab_gpu_on_release), which zeroes it all so a new
 * device makes it again. The check runs once after it is made; 'timed' is
 * the last LabNeighbours.timings served. */

/* lab_neighbours_step.comp's uniform block 'Step' (std140). */
typedef struct StepUniforms {
    GpuNeighbourUniforms grid;
    float  body[4];   /* dt, radius, stiffness, damping */
    float  pull[4];   /* gravity x, y, z, drag */
    float  box[4];    /* size x, y, z, the kick this step */
    float  look[4];   /* neighbours at full colour, light, spacing, jitter */
    Uint32 job[4];    /* 0 start / 1 step, particles, groups along x, the block's side */
} StepUniforms;

/* What the step binds (its GLSL's layout). */
static const GpuComputeDesc STEP_DESC = { .readonly_buffers = 4, .readwrite_buffers = 2, .uniform_buffers = 1,
                                          .threads_x = GPU_NEIGHBOURS_THREADS, .threads_y = 1, .threads_z = 1 };

static struct {
    bool               made, failed, checked;
    SDL_GPUDevice     *gpu;            /* BORROWED: the renderer's */
    Depth3            *pass;           /* BORROWED: the labs' lit pass the points buffer was made on */
    GpuNeighbours      nb;             /* OWNED: the grid, rebuilt before every step */
    GpuCompute         step;           /* OWNED */
    SDL_GPUBuffer     *points;         /* OWNED: PARTICLES Depth3Points (place and radius, colour and light) */
    SDL_GPUBuffer     *velocity[2];    /* OWNED: PARTICLES vec4 each; 'now' is read, the other written */
    int                now;
    bool               started;
    Uint64             steps_done;     /* steps of the lab's clock done */
    Uint32             splashes, restarts, timed;   /* the rules' counts served */
    GpuScanCheck       scan_check[SCANS];
    GpuNeighboursCheck grid_check[2];  /* uniform, hashed */
    bool               ran[SCANS + 2];
    GpuNeighboursTiming timing[TIMED][2];
} g;

static void release_gpu(void)
{
    if (g.gpu != NULL) {
        gpu_neighbours_release(&g.nb, g.gpu);
        gpu_compute_release(&g.step, g.gpu);
        gpu_release_buffer(g.gpu, g.velocity[0]);
        gpu_release_buffer(g.gpu, g.velocity[1]);
    }
    if (g.pass != NULL) depth3_points_buffer_release(g.pass, g.points);
    SDL_zero(g);   /* made = false, failed = false: a new device makes them again */
}

/* The grid, the step's pipeline and the buffers; false (logged once, then
 * the lab shows its text only) if any could not be made. */
static bool make_gpu(SDL_GPUDevice *gpu, Depth3 *d)
{
    if (g.made || g.failed) return g.made;
    g.gpu = gpu;
    g.pass = d;
    (void)lab_gpu_on_release(release_gpu);
    const Uint32 vec4s = PARTICLES * 4u * (Uint32)sizeof(float);
    g.made = gpu_neighbours_init(&g.nb, gpu, PARTICLES, neighbour_grid_slots(&GRID)) &&
             gpu_compute_load(&g.step, gpu, "lab_neighbours_step.comp.spv", &STEP_DESC, "lab.neighbours") &&
             (g.points = depth3_points_buffer_create(d, PARTICLES)) != NULL &&
             (g.velocity[0] = gpu_compute_buffer(gpu, vec4s, "lab.neighbours")) != NULL &&
             (g.velocity[1] = gpu_compute_buffer(gpu, vec4s, "lab.neighbours")) != NULL;
    if (!g.made) {
        SDL_Log("lab neighbours: the GPU side could not be made; the lab shows its text only");
        release_gpu();
        g.failed = true;
    }
    return g.made;
}

/* A check's trial: 100,000 particles in the lab's box, in its grid or a
 * hashed one of 8192 slots (about ten cells a slot: collisions everywhere). */
static GpuNeighboursTrial check_trial(bool hashed)
{
    GpuNeighboursTrial t = { .grid = GRID, .particles = 100000, .seed = hashed ? 31u : 17u };
    if (hashed) {
        t.grid.hash_bits = 13;
        t.grid.origin[0] = -0.4f;   /* an origin of its own: the cells are not the uniform grid's */
    }
    t.radius = neighbour_grid_reach(&t.grid);   /* the most the 27 cells are sure to hold: a hair under the cell */
    for (int a = 0; a < 3; a++) t.hi[a] = BOX[a];
    return t;
}

/* The GPU against the CPU, once (the frame waits: a second or so). */
static void run_checks(void)
{
    GpuScan scan;   /* a scan of its own, long enough for the longest (the grid's is as long as its slots) */
    const bool scan_made = gpu_scan_init(&scan, g.gpu, SCAN_N[SCANS - 1]);
    for (int i = 0; i < SCANS; i++) {
        g.ran[i] = scan_made && gpu_scan_check(&scan, g.gpu, SCAN_N[i], 5u + (Uint64)i, &g.scan_check[i]);
        SDL_Log("lab neighbours: GPU vs CPU, a scan of %u: %u wrong: %s", SCAN_N[i], g.scan_check[i].wrong,
                g.ran[i] && g.scan_check[i].passed ? "PASS" : "FAIL");
    }
    gpu_scan_release(&scan, g.gpu);   /* safe when it was not made */
    for (int h = 0; h < 2; h++) {
        const GpuNeighboursTrial t = check_trial(h == 1);
        GpuNeighboursCheck *c = &g.grid_check[h];
        g.ran[SCANS + h] = gpu_neighbours_check(g.gpu, &t, c);
        SDL_Log("lab neighbours: GPU vs CPU, %s grid, %u particles, %u slots: counts %u, starts %u, cells %u, sorted %u, "
                "lists %u wrong; %llu pairs, at most %u a particle: %s", h ? "hashed" : "uniform", t.particles, c->slots,
                c->bad_counts, c->bad_starts, c->bad_slots, c->bad_sorted, c->bad_lists, (unsigned long long)c->pairs,
                c->most, g.ran[SCANS + h] && c->passed ? "PASS" : "FAIL");
    }
    g.checked = true;
}

/* The builds and the searches timed at each size, uniform and hashed. */
static void run_timing(Uint32 asked)
{
    for (int i = 0; i < TIMED; i++) {
        for (int h = 0; h < 2; h++) {
            GpuNeighboursTrial t = { .grid = { .cell = 1.0f }, .particles = TIME_N[i], .seed = 3 };
            Uint32 cells = 1;
            for (int a = 0; a < 3; a++) {
                t.grid.dims[a] = TIME_DIMS[i][a];
                t.hi[a] = (float)TIME_DIMS[i][a];
                cells *= TIME_DIMS[i][a];
            }
            if (h == 1) t.grid.hash_bits = (Uint32)SDL_MostSignificantBitIndex32(cells) + 1u;   /* twice the cells */
            t.radius = neighbour_grid_reach(&t.grid);
            (void)gpu_neighbours_time(g.gpu, &t, TIME_REPEATS, &g.timing[i][h]);
            SDL_Log("lab neighbours: %u particles, %s grid of %u slots: build %.3f ms, a search %.3f ms", t.particles,
                    h ? "hashed" : "uniform", neighbour_grid_slots(&t.grid), g.timing[i][h].build_ms,
                    g.timing[i][h].search_ms);
        }
    }
    GpuScan scan;   /* and a scan alone, of a million numbers */
    if (gpu_scan_init(&scan, g.gpu, 1u << 20)) {
        SDL_Log("lab neighbours: a scan of %u numbers %.3f ms", 1u << 20, gpu_scan_time(&scan, g.gpu, 1u << 20, TIME_REPEATS));
    }
    gpu_scan_release(&scan, g.gpu);
    g.timed = asked;
}

/* One dispatch of the step shader: START (mode 0) or a STEP with 'kick'. */
static void dispatch_step(SDL_GPUCommandBuffer *cmd, const LabNeighbours *s, Uint32 mode, float kick)
{
    StepUniforms u;
    SDL_zero(u);
    gpu_neighbours_uniforms(&GRID, PARTICLES, &u.grid);
    const float tilt = s->tilt;
    const float body[4] = { 1.0f / (float)STEP_RATE, RADIUS, STIFFNESS, DAMPING };
    const float pull[4] = { SDL_sinf(tilt) * GRAVITY, -SDL_cosf(tilt) * GRAVITY, 0.0f, DRAG };
    const float box[4] = { BOX[0], BOX[1], BOX[2], kick };
    const float look[4] = { FULL_COUNT, LIGHT, SPACING, JITTER };
    SDL_memcpy(u.body, body, sizeof body);
    SDL_memcpy(u.pull, pull, sizeof pull);
    SDL_memcpy(u.box, box, sizeof box);
    SDL_memcpy(u.look, look, sizeof look);
    Uint32 gx, gy;
    gpu_compute_split_groups(gpu_compute_groups(PARTICLES, GPU_NEIGHBOURS_THREADS), &gx, &gy);
    const Uint32 job[4] = { mode, PARTICLES, gx, SIDE };
    SDL_memcpy(u.job, job, sizeof job);
    SDL_GPUBuffer *read[4] = { g.nb.sorted, g.nb.start, g.nb.order, g.velocity[g.now] };
    SDL_GPUBuffer *written[2] = { g.points, g.velocity[1 - g.now] };
    const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_buffers = written,
                                    .uniforms = { &u }, .uniform_sizes = { sizeof u } };
    if (gpu_compute_dispatch(cmd, &g.step, &binds, gx, gy, 1)) g.now = 1 - g.now;
}

/* Steps the spheres to the rules' clock: the dam first (or again), then a
 * grid and a step for each step due, at most MOST_STEPS a frame. */
static void advance(const LabNeighbours *s, SDL_GPUCommandBuffer *cmd)
{
    const Uint64 due = (Uint64)((double)s->clock * (double)STEP_RATE);
    if (!g.started || g.restarts != s->restarts) {
        dispatch_step(cmd, s, 0, 0.0f);
        g.started = true;
        g.restarts = s->restarts;
        g.splashes = s->splashes;
        g.steps_done = due;
        return;
    }
    if (due > g.steps_done + MOST_STEPS) g.steps_done = due - MOST_STEPS;   /* a slow frame: let the clock go */
    for (; g.steps_done < due; g.steps_done++) {
        const float kick = g.splashes != s->splashes ? KICK : 0.0f;
        g.splashes = s->splashes;
        if (!gpu_neighbours_build(&g.nb, cmd, &GRID, g.points, 0, 2, PARTICLES)) return;   /* Depth3Points: 2 vec4s */
        dispatch_step(cmd, s, 1, kick);
    }
}

/* ---- The draw side: the world ------------------------------------------------- */

/* One edge of the box, a thin bar from a to b (box units). */
static void edge(Depth3 *d, Vec3 at, const float a[3], const float b[3])
{
    const float t = 0.006f;
    const Vec3 mid = vec3(at.x + (a[0] + b[0]) * 0.5f * SHOW_SCALE, at.y + (a[1] + b[1]) * 0.5f * SHOW_SCALE,
                          at.z + (a[2] + b[2]) * 0.5f * SHOW_SCALE);
    const Vec3 half = vec3(SDL_max(t, (b[0] - a[0]) * 0.5f) * SHOW_SCALE, SDL_max(t, (b[1] - a[1]) * 0.5f) * SHOW_SCALE,
                           SDL_max(t, (b[2] - a[2]) * 0.5f) * SHOW_SCALE);
    shape_box(d, mid, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), half, (Paint){ EDGE, 0.0f });
}

/* The box's twelve edges and a floor under it. */
static void draw_box(Depth3 *d, Vec3 at)
{
    for (int axis = 0; axis < 3; axis++) {
        for (int corner = 0; corner < 4; corner++) {
            float a[3], b[3];
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            a[axis] = 0.0f;
            b[axis] = BOX[axis];
            a[u] = b[u] = (corner & 1) ? BOX[u] : 0.0f;
            a[v] = b[v] = (corner & 2) ? BOX[v] : 0.0f;
            edge(d, at, a, b);
        }
    }
    const Vec3 floor_mid = vec3(at.x + BOX[0] * 0.5f * SHOW_SCALE, at.y - 0.05f, at.z + BOX[2] * 0.5f * SHOW_SCALE);
    shape_box(d, floor_mid, vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1),
              vec3(BOX[0] * 0.7f * SHOW_SCALE, 0.04f, BOX[2] * 0.9f * SHOW_SCALE), (Paint){ FLOOR, 0.0f });
}

/* The box and the spheres, between depth3_begin and depth3_end. */
static void draw_world(const LabNeighbours *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const Vec3 at = vec3(-BOX[0] * 0.5f * SHOW_SCALE, 0.0f, -BOX[2] * 0.5f * SHOW_SCALE);   /* the box's corner */
    const Vec3 middle = vec3(0.0f, BOX[1] * 0.3f * SHOW_SCALE, 0.0f);
    const float turn = s->prev_turn + (s->turn - s->prev_turn) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float dist = 11.0f;
    depth3_look_at(&scene, vec3(SDL_sinf(turn) * dist, 4.2f, -SDL_cosf(turn) * dist), middle, vec3(0, 1, 0));
    scene.time = time;
    scene.sky_box = 400.0f;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.fog_density = 0.0f;
    scene.sun = (Color){ 0.6f, 0.58f, 0.55f, 1.0f };
    scene.ambient = (Color){ 0.12f, 0.13f, 0.16f, 1.0f };
    draw_box(d, at);
    const Depth3Points set = { .buffer = g.points, .count = PARTICLES, .offset = at, .scale = SHOW_SCALE,
                               .brightness = 1.0f, .min_pixels = 0.9f, .max_pixels = 12.0f };
    (void)depth3_points(d, &set);
    depth3_end(d, r, &scene);
}

/* ---- The draw side: the text --------------------------------------------------- */

/* The check's line: PASS when every scan and both grids agree with the CPU. */
static void draw_check_line(Renderer *r, float y)
{
    char text[160];   /* SDL_snprintf never writes past its size */
    bool all = true;
    for (int i = 0; i < SCANS; i++) all = all && g.ran[i] && g.scan_check[i].passed;
    for (int h = 0; h < 2; h++) all = all && g.ran[SCANS + h] && g.grid_check[h].passed;
    SDL_snprintf(text, sizeof text, "GPU VS CPU: 3 SCANS, A UNIFORM AND A HASHED GRID OF 100,000 (%llu PAIRS): %s",
                 (unsigned long long)(g.grid_check[0].pairs + g.grid_check[1].pairs), all ? "ALL THE SAME" : "DIFFERENT");
    font_draw_text(r, text, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, all ? GOOD : BAD);
}

/* The timings' line (after ALT). */
static void draw_timing_line(const LabNeighbours *s, Renderer *r, float y)
{
    if (s->timings == 0 || g.timed == 0) {
        font_draw_text(r, "ALT: TIME 256K, 1M AND 4M PARTICLES (THE FRAME WAITS)", vec2(HUD_X, y), HUD_SIZE,
                       FONT_ALIGN_LEFT, HUD_DIM);
        return;
    }
    char text[200];
    int used = SDL_snprintf(text, sizeof text, "BUILD / SEARCH MS:");
    static const char *const NAMES[TIMED] = { "256K", "1M", "4M" };
    for (int i = 0; i < TIMED && used > 0 && (size_t)used < sizeof text; i++) {
        used += SDL_snprintf(text + used, sizeof text - (size_t)used, "  %s %.2f/%.2f (HASH %.2f/%.2f)", NAMES[i],
                             g.timing[i][0].build_ms, g.timing[i][0].search_ms, g.timing[i][1].build_ms,
                             g.timing[i][1].search_ms);
    }
    font_draw_text(r, text, vec2(HUD_X, y), HUD_SIZE * 0.8f, FONT_ALIGN_LEFT, HUD_TEXT);
}

static void draw_hud(const LabNeighbours *s, Renderer *r, bool live)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 1.4f), (float)GAME_WIDTH, HUD_STEP * 4.2f,
                  (Color){ 0, 0, 0, 0.55f });
    char first[200];
    SDL_snprintf(first, sizeof first, "%d SPHERES. A %u X %u X %u GRID BUILT ON THE GPU %d TIMES A SECOND. "
                 "BLUE ALONE, RED CROWDED", PARTICLES, GRID.dims[0], GRID.dims[1], GRID.dims[2], STEP_RATE);
    font_draw_text(r, first, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    if (live) {
        draw_check_line(r, HUD_Y + HUD_STEP);
        draw_timing_line(s, r, HUD_Y + 2.0f * HUD_STEP);
    } else {
        font_draw_text(r, "NO GPU HERE: NOTHING TO STEP, CHECK OR TIME", vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE,
                       FONT_ALIGN_LEFT, HUD_DIM);
    }
    font_draw_text(r, "FIRE: SPLASH   LEFT/RIGHT: TILT   UP: THE DAM AGAIN   ALT: TIME", vec2(HUD_X, HUD_Y + 3.0f * HUD_STEP),
                   HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_neighbours_draw(const LabNeighbours *s, Renderer *r, float alpha, float time)
{
    /* The compute work goes on the frame's command buffer before the lit
     * pass opens its render passes (depth3_begin). NULL with no GPU: the tests. */
    SDL_GPUCommandBuffer *cmd = renderer_frame_commands(r);
    Depth3 *d = cmd != NULL ? lab_depth3(r) : NULL;
    const bool live = d != NULL && make_gpu(renderer_gpu(r), d);    if (live) {
        if (!g.checked) run_checks();
        if (s->timings != g.timed) run_timing(s->timings);
        advance(s, cmd);
        draw_world(s, d, r, alpha, time);
    }
    draw_hud(s, r, live);   /* after depth3_end: the 3D picture is under it */
}

static void lab_neighbours_bot(const LabNeighbours *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % (GAME_TICK_RATE * 20);   /* every 20 s */
    in->down[ACTION_FIRE] = t >= BOT_SPLASH_AT && (t - BOT_SPLASH_AT) % BOT_SPLASH_EVERY == 0;   /* a one-tick tap */
    in->down[ACTION_ALT] = tick == BOT_ALT_AT;
    in->axis[AXIS_MOVE_X] = (t >= GAME_TICK_RATE * 9 && t < GAME_TICK_RATE * 12) ? 1.0f
                          : (t >= GAME_TICK_RATE * 12 && t < GAME_TICK_RATE * 14) ? -1.0f : 0.0f;
    in->axis[AXIS_MOVE_Y] = (t >= GAME_TICK_RATE * 17 && t < GAME_TICK_RATE * 17 + 6) ? -1.0f : 0.0f;
}

/* NEIGHBOURS' own checks, run by the labs.lit test with no GPU: the rules
 * after the bot's twenty seconds; the numbers (the grid covers the box, the
 * step is stable, the block fits and its spheres do not overlap); and on the
 * CPU (core/neighbours.h) the starting block the shader makes: a sphere
 * inside it has 33 within the colour's reach (the lattice's shells at 1,
 * sqrt 2, sqrt 3 and 2 spacings), a corner one 11, and a sample against
 * every pair. */
static void lab_neighbours_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("neighbours"), 1, GAME_TICK_RATE * 20);
    const LabNeighbours *s = LAB_AS(LabNeighbours, &run.state);
    CHECK(s->splashes == 4 && s->restarts == 1 && s->timings == 1);
    CHECK(s->tilt < 0.0f && s->tilt > -MOST_TILT);   /* leaning back after MOVE left, easing to level */
    CHECK(gpu_compute_desc_ok(&STEP_DESC) && sizeof(StepUniforms) == 128);
    CHECK(neighbour_grid_ok(&GRID) && GRID.cell == CELL && neighbour_grid_slots(&GRID) == 65u * 39u * 33u);
    for (int a = 0; a < 3; a++) CHECK((float)GRID.dims[a] * CELL >= BOX[a]);
    CHECK(SDL_sqrtf(2.0f * STIFFNESS) / (float)STEP_RATE < 0.5f && 2.0f * RADIUS < SPACING * (1.0f - 2.0f * JITTER));
    CHECK(CELL >= 2.0f * RADIUS);
    static float pos[4 * PARTICLES];
    static Uint32 count[65 * 39 * 33], start[65 * 39 * 33 + 1], order[PARTICLES], slot[PARTICLES], list[64];
    for (Uint32 i = 0; i < PARTICLES; i++) {
        start_place(i, &pos[4 * i]);
        pos[4 * i + 3] = 0.0f;
    }
    float last[3];
    start_place(PARTICLES - 1, last);
    CHECK(last[0] + RADIUS < BOX[0] && last[1] + RADIUS < BOX[1] && last[2] + RADIUS < BOX[2]);
    const NeighbourSort sort = { count, start, order, slot };
    REQUIRE(neighbour_sort_cpu(&GRID, pos, 4, PARTICLES, &sort));
    const float reach = neighbour_grid_reach(&GRID);   /* a hair under CELL: no lattice shell lies between */
    CHECK(reach < CELL && reach > CELL * 0.999f);
    const Uint32 inside = 32u + SIDE * (32u + SIDE * 32u);
    CHECK(neighbour_find_cpu(&GRID, &sort, pos, 4, &pos[4 * inside], reach, list, 64) == 33);
    CHECK(neighbour_find_cpu(&GRID, &sort, pos, 4, &pos[0], reach, list, 64) == 11);
    Uint32 wrong = 0;
    for (Uint32 i = 0; i < PARTICLES; i += 1361) {   /* 193 of them against every pair */
        Uint32 every = 0;
        for (Uint32 j = 0; j < PARTICLES; j++) {
            const float dx = pos[4 * j] - pos[4 * i], dy = pos[4 * j + 1] - pos[4 * i + 1], dz = pos[4 * j + 2] - pos[4 * i + 2];
            every += (dx * dx + dy * dy) + dz * dz < reach * reach ? 1u : 0u;
        }
        wrong += every != neighbour_find_cpu(&GRID, &sort, pos, 4, &pos[4 * i], reach, list, 64) ? 1u : 0u;
    }
    CHECK(wrong == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(neighbours, LabNeighbours, "NEIGHBOURS", "A NEIGHBOUR GRID BUILT ON THE GPU: 262,144 SOFT SPHERES IN A BOX",
           "lit", lab_neighbours_check);
