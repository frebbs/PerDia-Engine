/* =============================================================================
 * game/lab_gpu_written.c: the GPU WRITTEN lab, a sea and its floating crates
 * whose every vertex and every copy a compute shader writes
 *
 * The lab of render3d/depth3d_mesh.h, "WRITTEN ON THE GPU". A SEA of 129 x 129
 * vertices is a mesh made with depth3_mesh_init_gpu_written: each frame a
 * compute shader (labs/shaders/lab_gpu_written_sea.comp) sums four
 * travelling waves at every vertex and writes the whole vertex (place,
 * normal, colour, a little shine) into the mesh's own buffer, which the lit
 * pass then draws, lit and shadowed, as any mesh. On it ride up to 200,000
 * small CRATES: a second shader (lab_gpu_written_floats.comp) works out each
 * one's place, height and tilt from the same waves and writes its 80-byte
 * instance (Depth3GpuInstance) into a buffer, and ONE call
 * (depth3_mesh_draw_gpu) draws them all, with their shadows. The CPU lists
 * no vertex and no crate: a retained mesh's copies listed by the CPU stop at
 * 32,768 a frame.
 *
 * FIRE: the next number of crates (2,000, 20,000, 200,000). MOVE left and
 * right: circle the sea. The camera circles by itself.
 *
 * Two parts, as every lab:
 *   the RULES (start, update): the clock, the camera's angle, the count.
 *     Pure: the state owns no pointer.
 *   the DRAW: the GPU objects (file-scope statics, made by the first frame
 *     with a GPU, released through lab_gpu_on_release), the two dispatches
 *     on the frame's command buffer before depth3_begin, then the mesh and
 *     the run. With no GPU the draw adds the same mesh and run to a
 *     collecting pass, which the self-check reads.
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
#include "render/font.h"
#include "render/gpu_compute.h"
#include "render3d/depth3d_mesh.h"
#include "render3d/shape3d.h"
#include "game/labs_gpu.h"

typedef struct LabGpuWritten {
    float clock;               /* seconds since the start: the waves move with it */
    float angle, prev_angle;   /* the camera's place round the sea, radians (prev_: last tick's) */
    int   level;               /* which of COUNTS the crates are */
    int   switches;            /* how many times FIRE changed it (the tests read it) */
} LabGpuWritten;

/* Starts the lab: the clock at 0, the fewest crates' next level. */
static void lab_gpu_written_start(LabGpuWritten *s, Uint64 seed);

/* One tick: the clock, the camera, FIRE the next count. */
static void lab_gpu_written_update(LabGpuWritten *s, const LabTick *t);

/* The two shaders on the frame's command buffer, then the sea and the crates through the labs' lit pass. */
static void lab_gpu_written_draw(const LabGpuWritten *s, Renderer *r, float alpha, float time);

/* Taps FIRE now and then and circles the camera a while. */
static void lab_gpu_written_bot(const LabGpuWritten *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
enum { SIDE = 129, CELLS = SIDE - 1, MOST = 200000, THREADS_2D = 16, THREADS_1D = 64 };
#define LEVELS 3
static const Uint32 COUNTS[LEVELS] = { 2000, 20000, MOST };
static const int    LEVEL_START = 1;
static const float  SEA_SIZE    = 60.0f;   /* the sea's side */
static const float  CRATE       = 0.35f;   /* a crate's half side */
static const float  ORBIT_RATE  = 0.08f;   /* radians a second by itself ... */
static const float  TURN_RATE   = 0.8f;    /* ... and added at a full push */
static const float  EYE_DIST    = 38.0f;
static const float  EYE_HIGH    = 16.0f;
static const float  HUD_X = 40.0f, HUD_Y = 960.0f, HUD_SIZE = 20.0f, HUD_STEP = 34.0f;
static const Color  SEA_COLOR   = { 0.05f, 0.22f, 0.30f, 1.0f };
static const Color  CRATE_COLOR = { 0.9f, 0.9f, 0.9f, 1.0f };
static const Color  HUD_TEXT    = { 0.55f, 0.85f, 1.0f, 1.0f };

static void lab_gpu_written_start(LabGpuWritten *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the waves and the spiral are fixed */
    s->clock = 0.0f;
    s->angle = s->prev_angle = 0.4f;
    s->level = LEVEL_START;
}

static void lab_gpu_written_update(LabGpuWritten *s, const LabTick *t)
{
    s->clock += t->dt;
    s->prev_angle = s->angle;
    s->angle += (ORBIT_RATE + t->in->axis[AXIS_MOVE_X] * TURN_RATE) * t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->level = (s->level + 1) % LEVELS;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->level, (float)GAME_WIDTH * 0.5f);
    }
}

/* ---- The GPU side: drawing state, not the lab's state ------------------------ */

static struct {
    bool           made, failed;
    Depth3        *pass;     /* BORROWED: the pass they were made on */
    Depth3Indices  ix;       /* OWNED: the sea's triangles */
    Depth3Mesh     sea;      /* OWNED: its vertices, written by the sea's shader */
    Depth3Mesh     crate;    /* OWNED: one crate (a box), drawn MOST times at most */
    SDL_GPUBuffer *crates;   /* OWNED: MOST instances, written by the floats' shader */
    GpuCompute     sea_step, float_step;
} g;

static void release_gpu(void)
{
    if (g.pass != NULL) {
        depth3_mesh_release(&g.sea);   /* the meshes before the numbers they draw through */
        depth3_mesh_release(&g.crate);
        depth3_indices_release(&g.ix);
        depth3_instances_buffer_release(g.pass, g.crates);
        gpu_compute_release(&g.sea_step, g.pass->gpu);
        gpu_compute_release(&g.float_step, g.pass->gpu);
    }
    SDL_zero(g);
}

/* The grid's triangles (CELLS^2 x 6 numbers, on the heap for the call) and
 * the sea's mesh through them. */
static bool make_sea(Depth3 *d)
{
    Uint16 *numbers = SDL_malloc((size_t)CELLS * CELLS * 6 * sizeof *numbers);
    if (numbers == NULL) return false;
    Uint32 n = 0;
    for (int j = 0; j < CELLS; j++) {
        for (int i = 0; i < CELLS; i++) {
            const Uint16 a = (Uint16)(i + SIDE * j), b = (Uint16)(a + 1), c = (Uint16)(a + SIDE), e = (Uint16)(c + 1);
            numbers[n++] = a; numbers[n++] = c; numbers[n++] = b;   /* counter-clockwise seen from above */
            numbers[n++] = b; numbers[n++] = c; numbers[n++] = e;
        }
    }
    const bool ok = depth3_indices_init(&g.ix, d, numbers, n) &&
                    depth3_mesh_init_gpu_written(&g.sea, d, SIDE * SIDE, &g.ix, vec3(0, 0, 0), SEA_SIZE * 0.75f);
    SDL_free(numbers);
    return ok;
}

/* A crate: a box of half side 1 round the origin, through a collecting pass. */
static bool make_crate(Depth3 *d)
{
    static Depth3Vertex shape[36];
    Depth3 collect;
    depth3_begin_collect(&collect, shape, 36);
    (void)depth3_begin(&collect, NULL);
    shape_box(&collect, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(1, 1, 1), (Paint){ CRATE_COLOR, 0.0f });
    depth3_end(&collect, NULL, NULL);
    return depth3_mesh_init(&g.crate, d, shape, collect.count);
}

static bool make_gpu(Depth3 *d)
{
    if (g.made || g.failed) return g.made;
    g.pass = d;
    (void)lab_gpu_on_release(release_gpu);
    const GpuComputeDesc sea = { .readwrite_buffers = 1, .uniform_buffers = 1, .threads_x = THREADS_2D,
                                 .threads_y = THREADS_2D, .threads_z = 1 };
    const GpuComputeDesc floats = { .readwrite_buffers = 1, .uniform_buffers = 1, .threads_x = THREADS_1D,
                                    .threads_y = 1, .threads_z = 1 };
    g.made = make_sea(d) && make_crate(d) && (g.crates = depth3_instances_buffer_create(d, MOST)) != NULL &&
             gpu_compute_load(&g.sea_step, d->gpu, "lab_gpu_written_sea.comp.spv", &sea, "lab.gpu_written") &&
             gpu_compute_load(&g.float_step, d->gpu, "lab_gpu_written_floats.comp.spv", &floats, "lab.gpu_written");
    if (!g.made) {
        SDL_Log("lab gpu_written: the GPU side could not be made; the lab draws nothing 3D");
        release_gpu();
        g.failed = true;
    }
    return g.made;
}

/* The two dispatches: the sea's vertices, then the crates' instances. */
static void write_on_gpu(const LabGpuWritten *s, SDL_GPUCommandBuffer *cmd, float t)
{
    const float code = depth3_material_shine(depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f), 0.5f, 0.7f);
    const float sea_params[8] = { (float)SIDE, SEA_SIZE, t, code, SEA_COLOR.r, SEA_COLOR.g, SEA_COLOR.b, 1.0f };
    SDL_GPUBuffer *sea_out[1] = { g.sea.buffer };
    const GpuComputeBinds sea = { .readwrite_buffers = sea_out, .uniforms = { sea_params }, .uniform_sizes = { sizeof sea_params } };
    const Uint32 groups = gpu_compute_groups(SIDE, THREADS_2D);
    (void)gpu_compute_dispatch(cmd, &g.sea_step, &sea, groups, groups, 1);
    /* A crate's size: at most CRATE, and no more than a third of the spiral's spacing, so many do not pile up. */
    const float spacing = 0.45f * SEA_SIZE * SDL_sqrtf(SDL_PI_F / (float)COUNTS[s->level]);
    const float float_params[4] = { (float)COUNTS[s->level], SEA_SIZE, t, SDL_min(CRATE, spacing / 3.0f) };
    SDL_GPUBuffer *crates_out[1] = { g.crates };
    const GpuComputeBinds floats = { .readwrite_buffers = crates_out, .uniforms = { float_params },
                                     .uniform_sizes = { sizeof float_params } };
    (void)gpu_compute_dispatch(cmd, &g.float_step, &floats, gpu_compute_groups(COUNTS[s->level], THREADS_1D), 1, 1);
}

/* The sea and the crates (on the labs' pass, or a collecting one in the self-check). */
static void draw_world(const LabGpuWritten *s, Depth3 *d, Renderer *r, const Depth3Mesh *sea, const Depth3Mesh *crate,
                       SDL_GPUBuffer *crates, float alpha)
{
    if (!depth3_begin(d, r)) return;
    const float angle = s->prev_angle + (s->angle - s->prev_angle) * alpha;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    depth3_look_at(&scene, vec3(SDL_sinf(angle) * EYE_DIST, EYE_HIGH, -SDL_cosf(angle) * EYE_DIST), vec3(0, 0, 0), vec3(0, 1, 0));
    scene.time = s->clock;
    const Depth3Instance here = depth3_instance(vec3(0, 0, 0), 0.0f, 1.0f);
    depth3_mesh_draw(d, sea, &here);
    (void)depth3_mesh_draw_gpu(d, crate, crates, 0, COUNTS[s->level], vec3(0, 0, 0), SEA_SIZE * 0.75f);
    depth3_end(d, r, &scene);
}

static void lab_gpu_written_draw(const LabGpuWritten *s, Renderer *r, float alpha, float time)
{
    (void)time;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    SDL_GPUCommandBuffer *cmd = renderer_frame_commands(r);
    if (d != NULL && cmd != NULL && make_gpu(d)) {
        write_on_gpu(s, cmd, s->clock);   /* before depth3_begin: the frame reads what they write */
        draw_world(s, d, r, &g.sea, &g.crate, g.crates, alpha);
    }
    char line[160];
    SDL_snprintf(line, sizeof line, "A SEA OF %d VERTICES AND %u CRATES, ALL WRITTEN BY COMPUTE SHADERS. FIRE: MORE CRATES",
                 SIDE * SIDE, (unsigned)COUNTS[s->level]);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, "LEFT/RIGHT: CIRCLE THE SEA", vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
}

static void lab_gpu_written_bot(const LabGpuWritten *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 t = tick % 1200;   /* every 20 s */
    in->down[ACTION_FIRE] = (t >= 300 && t < 303) || (t >= 900 && t < 903);
    in->axis[AXIS_MOVE_X] = (t >= 480 && t < 720) ? 0.6f : 0.0f;
}

/* GPU WRITTEN: the count from the start and after the bot's twenty seconds
 * (two FIREs: 20,000 -> 200,000 -> 2,000); and a frame drawn on a
 * collecting pass holding the sea's one copy (its zeroed vertices written
 * out) and one run of crates, casting, of the count shown. */
static void lab_gpu_written_check(void)
{
    LabGpuWritten fresh;
    SDL_memset(&fresh, 0, sizeof fresh);
    lab_gpu_written_start(&fresh, 1);
    CHECK(fresh.level == LEVEL_START && fresh.clock == 0.0f);
    static LabRun run;
    run_lab(&run, lab_find("gpu_written"), 1, 1200);
    const LabGpuWritten *s = LAB_AS(LabGpuWritten, &run.state);
    CHECK(s->switches == 2 && s->level == 0 && s->clock > 19.0f);
    static Depth3Vertex verts[CELLS * CELLS * 6 + 64];
    static Depth3 d;
    depth3_begin_collect(&d, verts, CELLS * CELLS * 6 + 64);
    Depth3Indices ix;
    Depth3Mesh sea, crate;
    const Uint16 tri[3] = { 0, 1, 2 };
    CHECK(depth3_indices_init(&ix, &d, tri, 3));
    CHECK(depth3_mesh_init_gpu_written(&sea, &d, 3, &ix, vec3(0, 0, 0), 1.0f));
    static Depth3Vertex box[3];
    box[1].x = 1.0f; box[2].z = 1.0f;
    CHECK(depth3_mesh_init(&crate, &d, box, 3));
    draw_world(s, &d, NULL, &sea, &crate, NULL, 1.0f);
    CHECK(d.count == 3 && d.gpu_run_count == 1);   /* the sea's one triangle written; the run kept, no vertices */
    CHECK(d.gpu_runs[0].count == COUNTS[s->level] && d.gpu_runs[0].casts && d.gpu_runs[0].mesh == &crate);
    depth3_mesh_release(&sea);
    depth3_mesh_release(&crate);
    depth3_indices_release(&ix);
    depth3_shutdown(&d);
}

LAB_DEFINE(gpu_written, LabGpuWritten, "GPU WRITTEN", "A SEA AND 200,000 CRATES WRITTEN BY COMPUTE SHADERS. FIRE: MORE CRATES",
           "lit", lab_gpu_written_check);
