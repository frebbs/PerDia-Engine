/* =============================================================================
 * game/lab_fft.c: the FFT lab, the Fourier transform and Poisson's equation
 * on the GPU
 *
 * What it shows: render/gpu_fft.h and render/gpu_poisson.h. Three pictures,
 * each a 256 x 256 grid worked on the GPU every frame:
 *   left    a FIELD a compute shader writes (two waves, a turning square, a
 *           ring, a turning grating: FIRE picks the next);
 *   middle  its SPECTRUM, the field's forward transform: each point is one
 *           wave, the slow ones near the middle, the fast ones at the edges
 *           (a wave is two dots; a sharp edge a long streak across it);
 *   right   the gravitational POTENTIAL of four masses going round, solved
 *           from their density by Fourier transform (periodic: the plane
 *           wraps round at its edges), coloured from deep wells (purple) to
 *           high ground (yellow), with contour lines, brighter where the
 *           pull is strong. MOVE speeds the masses up or turns them back.
 * The first frame with a GPU also CHECKS the GPU against the CPU
 * (gpu_fft_check, gpu_poisson_check: the same transforms in doubles) and
 * shows the errors; ALT TIMES the 3D transforms and the 3D solve at 128^3,
 * 256^3 and 512^3 (the frame waits for it, about a second).
 *
 * The rules (start, update) only count: which field, the masses' phase, the
 * clock, how many times ALT asked for a timing. Everything on the GPU is
 * DRAWING state (file-scope statics below, made the first time a frame has
 * a GPU, released through lab_gpu_on_release). With no GPU (the tests) the
 * draw shows the frames and a line saying so; the check runs the CPU half.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/fft.h"
#include "core/poisson.h"
#include "render/font.h"
#include "render/gpu_compute.h"
#include "render/gpu_fft.h"
#include "render/gpu_ledger.h"
#include "render/gpu_poisson.h"
#include "render/neon.h"
#include "game/labs_gpu.h"

typedef struct LabFft {
    int    field;               /* which FIELDS entry the left picture shows */
    float  orbit, prev_orbit;   /* the masses' phase, radians (prev_: last tick's, for smooth drawing) */
    float  clock;               /* seconds since the lab started: the turning fields follow it */
    Uint32 timings;             /* how many times ALT asked for a timing: the draw times when it rises */
    int    presses;             /* how many times FIRE changed the field (the tests read it) */
} LabFft;

/* Starts the lab: the first field, the masses at their starting places. */
static void lab_fft_start(LabFft *s, Uint64 seed);

/* One tick: FIRE the next field, ALT a timing, MOVE the masses' speed. */
static void lab_fft_update(LabFft *s, const LabTick *t);

/* Works the three grids on the GPU (when there is one), draws the pictures and the text. */
static void lab_fft_draw(const LabFft *s, Renderer *r, float alpha, float time);

/* Taps FIRE every few seconds, ALT once, and pushes MOVE for a while. */
static void lab_fft_bot(const LabFft *s, Input *in, Uint64 tick);

/* The lab's numbers: cells, seconds, screen units. */
enum {
    SIDE         = 256,   /* each grid's side, cells (and each picture's, pixels) */
    THREADS_2D   = 16,    /* the lab's shaders' group: 16 x 16 */
    MASSES       = 4,     /* masses going round */
    FILL_MASSES  = 6,     /* room for masses in the fill shader's uniforms */
    TIME_SIDES   = 3,     /* the 3D grids timed: 128, 256, 512 */
    TIME_REPEATS = 10,
    CHECKS       = 4,     /* transforms checked against the CPU */
    BOT_FIRE_EVERY = GAME_TICK_RATE * 4,   /* the bot's FIRE: every 4 s */
    BOT_ALT_AT     = GAME_TICK_RATE * 6,   /* and its one ALT */
};
static const Uint32 TIME_SIDE[TIME_SIDES] = { 128, 256, 512 };
static const float ORBIT_RATE  = 0.35f;    /* the masses' phase, radians a second when MOVE is not held */
static const float PUSH_RATE   = 1.2f;     /* MOVE's push on it at full tilt */
static const float FIELD_SCALE = 0.7f;     /* the field's colour: 1 / the value shown at full colour (for the screen) */
static const float WELL_SCALE  = 0.06f;    /* the potential's colour: 1 / the depth from middle to full (for the screen) */
static const float CONTOUR     = 0.6f;     /* the potential between two contour lines */
static const float PANEL       = 560.0f;   /* each picture's side on the screen */
static const float PANEL_Y     = 470.0f;   /* the pictures' middles */
static const float PANEL_X[3]  = { 340.0f, 960.0f, 1580.0f };
static const float LABEL_Y     = 785.0f;   /* the names under the pictures */
static const float TEXT_Y      = 880.0f;   /* the lines of text under them */
static const float TEXT_SIZE   = 20.0f;
static const float LINE_GAP    = 32.0f;
static const Color TEXT        = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color GOOD        = { 0.5f, 0.95f, 0.6f, 1.0f };
static const Color BAD         = { 1.0f, 0.45f, 0.35f, 1.0f };
static const Color FRAME       = { 0.25f, 0.4f, 0.6f, 1.0f };
static const Color MARK        = { 1.0f, 1.0f, 1.0f, 0.8f };
static const Color WHITE       = { 1.0f, 1.0f, 1.0f, 1.0f };

/* The fields the left picture shows (lab_fft_fill.comp's 0..3; 4 is the masses). */
static const char *const FIELDS[] = { "TWO WAVES", "A TURNING SQUARE", "A RING", "A TURNING GRATING" };
enum { FIELD_COUNT = sizeof FIELDS / sizeof FIELDS[0], FILL_MASSES_MODE = 4 };

/* The masses: how heavy, how far from the middle (a share of the side),
 * how fast round (times the phase) and where they start (radians). */
static const float MASS[MASSES][4] = {
    { 3.0f, 0.06f, 1.0f, 0.0f },
    { 1.0f, 0.28f, 0.7f, 1.0f },
    { 1.2f, 0.20f, -1.1f, 2.5f },
    { 0.6f, 0.38f, 0.45f, 4.0f },
};
static const float MASS_WIDTH = 3.0f;   /* each ball of density's width, cells */
static const PoissonGrid PLANE = { .nx = SIDE, .ny = SIDE, .nz = 1, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };

/* What each lab shader binds (render/gpu_compute.h; the same as its GLSL). */
static const GpuComputeDesc FILL_DESC = { .readwrite_buffers = 1, .uniform_buffers = 1,
                                          .threads_x = THREADS_2D, .threads_y = THREADS_2D, .threads_z = 1 };
static const GpuComputeDesc SHOW_DESC = { .readonly_buffers = 2, .readwrite_textures = 1, .uniform_buffers = 1,
                                          .threads_x = THREADS_2D, .threads_y = THREADS_2D, .threads_z = 1 };

/* Mass i at phase 'orbit': x, y in cells, its mass, its width. Pure. */
static void mass_at(int i, float orbit, float out[4])
{
    const float angle = MASS[i][3] + MASS[i][2] * orbit;
    const float reach = MASS[i][1] * (float)SIDE;
    out[0] = (float)SIDE * 0.5f + reach * SDL_cosf(angle);
    out[1] = (float)SIDE * 0.5f + reach * 0.8f * SDL_sinf(angle);   /* a little flattened: ellipses */
    out[2] = MASS[i][0];
    out[3] = MASS_WIDTH;
}

static void lab_fft_start(LabFft *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the fields and the orbits are fixed */
    s->field = 0;
}

static void lab_fft_update(LabFft *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_orbit = s->orbit;
    s->clock += t->dt;
    if (input_pressed(in, ACTION_FIRE)) {
        s->field = (s->field + 1) % FIELD_COUNT;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->field, PANEL_X[0]);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->timings++;
        lab_emit(t, EVT_LAB_CHANGED, (int)s->timings, PANEL_X[1]);
    }
    s->orbit += (ORBIT_RATE + in->move_x * PUSH_RATE) * t->dt;
    const float whole = 2.0f * SDL_PI_F * 10.0f;   /* every mass's turn repeats by then: kept small, both moved together */
    if (s->orbit > whole)  { s->orbit -= whole; s->prev_orbit -= whole; }
    if (s->orbit < -whole) { s->orbit += whole; s->prev_orbit += whole; }
}

/* ---- The GPU side: drawing state, not the lab's state ----------------------------
 * Made the first time a frame has a GPU, released by release_gpu (handed
 * to lab_gpu_on_release), which zeroes it all so a new device makes it
 * again. The checks run once after it is made; 'timed' is the last
 * LabFft.timings served. */
static struct {
    bool              made, failed, checked;
    SDL_GPUDevice    *gpu;                    /* BORROWED: the renderer's */
    GpuPoisson        poisson;                /* OWNED: the solver, and in it the transform (poisson.fft) */
    GpuCompute        fill, show;
    SDL_GPUBuffer    *field, *masses, *pull;  /* OWNED: SIDE x SIDE complex floats each */
    GpuComputeTexture picture[3];
    GpuFftCheck       fft_check[CHECKS];
    bool              fft_ran[CHECKS], fft_skipped[CHECKS];   /* skipped: lines the GPU cannot take */
    GpuPoissonCheck   poisson_check;
    bool              poisson_ran;
    Uint32            timed;
    double            fft_ms[TIME_SIDES], poisson_ms[TIME_SIDES];
} g;

static void release_gpu(void)
{
    if (g.gpu != NULL) {
        gpu_poisson_release(&g.poisson, g.gpu);
        gpu_compute_release(&g.fill, g.gpu);
        gpu_compute_release(&g.show, g.gpu);
        gpu_release_buffer(g.gpu, g.field);
        gpu_release_buffer(g.gpu, g.masses);
        gpu_release_buffer(g.gpu, g.pull);
        for (int i = 0; i < 3; i++) gpu_compute_texture_release(&g.picture[i], g.gpu);
    }
    SDL_zero(g);   /* made = false, failed = false: a new device makes them again */
}

/* The solver, the pipelines, the grids and the pictures; false (logged
 * once, then the draw shows the GPU-less view) if any could not be made. */
static bool make_gpu(SDL_GPUDevice *gpu)
{
    if (g.made || g.failed) return g.made;
    g.gpu = gpu;
    (void)lab_gpu_on_release(release_gpu);
    g.made = gpu_poisson_init(&g.poisson, gpu) &&
             gpu_compute_load(&g.fill, gpu, "lab_fft_fill.comp.spv", &FILL_DESC, "lab.fft") &&
             gpu_compute_load(&g.show, gpu, "lab_fft_show.comp.spv", &SHOW_DESC, "lab.fft") &&
             (g.field = gpu_fft_buffer(gpu, SIDE, SIDE, 1, "lab.fft")) != NULL &&
             (g.masses = gpu_fft_buffer(gpu, SIDE, SIDE, 1, "lab.fft")) != NULL &&
             (g.pull = gpu_fft_buffer(gpu, SIDE, SIDE, 1, "lab.fft")) != NULL;
    for (int i = 0; i < 3 && g.made; i++) {
        g.made = gpu_compute_texture_2d(&g.picture[i], gpu, SIDE, SIDE, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, "lab.fft");
    }
    if (!g.made) {
        SDL_Log("lab fft: the GPU side could not be made; the lab shows its frames only");
        release_gpu();
        g.failed = true;
    }
    return g.made;
}

/* The GPU against the CPU, once: four transforms (long lines along x and
 * along y: the long tile's shader both ways; a plane; a volume) and a 3D
 * solve. The frame waits for them (a fraction of a second). */
static void run_checks(void)
{
    static const Uint32 size[CHECKS][3] = { { 4096, 4, 1 }, { 4, 2048, 1 }, { 256, 256, 1 }, { 64, 64, 64 } };
    for (int i = 0; i < CHECKS; i++) {
        g.fft_skipped[i] = !gpu_fft_supports(&g.poisson.fft, size[i][0], size[i][1], size[i][2]);
        if (g.fft_skipped[i]) {
            SDL_Log("lab fft: %ux%ux%u skipped: this GPU has no long-line shader", size[i][0], size[i][1], size[i][2]);
            continue;
        }
        g.fft_ran[i] = gpu_fft_check(&g.poisson.fft, g.gpu, size[i][0], size[i][1], size[i][2], 17u + (Uint64)i,
                                     &g.fft_check[i]);
        SDL_Log("lab fft: GPU vs CPU, %ux%ux%u: forward %.2e, there and back %.2e, limit %.2e: %s", size[i][0],
                size[i][1], size[i][2], g.fft_check[i].forward_error, g.fft_check[i].round_trip_error,
                g.fft_check[i].limit, g.fft_check[i].passed ? "PASS" : "FAIL");
    }
    const PoissonGrid cube = { .nx = 64, .ny = 64, .nz = 64, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };
    g.poisson_ran = gpu_poisson_check(&g.poisson, g.gpu, &cube, 5, &g.poisson_check);
    SDL_Log("lab fft: GPU vs CPU, Poisson 64^3: potential %.2e, pull %.2e, limit %.2e: %s",
            g.poisson_check.potential_error, g.poisson_check.pull_error, g.poisson_check.limit,
            g.poisson_check.passed ? "PASS" : "FAIL");
    g.checked = true;
}

/* The 3D transforms and solves timed (render/gpu_fft.h, gpu_fft_time). */
static void run_timing(Uint32 asked)
{
    for (int i = 0; i < TIME_SIDES; i++) {
        const Uint32 n = TIME_SIDE[i];
        const PoissonGrid cube = { .nx = n, .ny = n, .nz = n, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };
        g.fft_ms[i] = gpu_fft_time(&g.poisson.fft, g.gpu, n, n, n, TIME_REPEATS);
        g.poisson_ms[i] = gpu_poisson_time(&g.poisson, g.gpu, &cube, TIME_REPEATS);
        SDL_Log("lab fft: %u^3: forward and inverse %.3f ms, a Poisson solve with the pull %.3f ms", n, g.fft_ms[i],
                g.poisson_ms[i]);
    }
    g.timed = asked;
}

/* One fill of 'grid': field 'which' (FILL_MASSES_MODE: the masses at 'orbit'). */
static void fill(SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *grid, int which, float clock, float orbit)
{
    float u[4 + 4 * FILL_MASSES] = { (float)which, clock, (float)SIDE, (float)MASSES };
    for (int i = 0; i < MASSES; i++) mass_at(i, orbit, &u[4 + 4 * i]);
    SDL_GPUBuffer *written[1] = { grid };
    const GpuComputeBinds binds = { .readwrite_buffers = written, .uniforms = { u }, .uniform_sizes = { sizeof u } };
    const Uint32 groups = gpu_compute_groups(SIDE, THREADS_2D);
    (void)gpu_compute_dispatch(cmd, &g.fill, &binds, groups, groups, 1);
}

/* One picture from the grids 'a' and 'b': 'how' as lab_fft_show.comp says. */
static void show(SDL_GPUCommandBuffer *cmd, int picture, SDL_GPUBuffer *a, SDL_GPUBuffer *b, int how, float scale)
{
    const float view[4] = { (float)how, scale, CONTOUR, (float)SIDE };
    SDL_GPUBuffer *read[2] = { a, b };
    SDL_GPUTexture *written[1] = { g.picture[picture].texture };
    const GpuComputeBinds binds = { .readonly_buffers = read, .readwrite_textures = written,
                                    .uniforms = { view }, .uniform_sizes = { sizeof view } };
    const Uint32 groups = gpu_compute_groups(SIDE, THREADS_2D);
    (void)gpu_compute_dispatch(cmd, &g.show, &binds, groups, groups, 1);
}

/* The frame's GPU work: the field, its spectrum, the masses' potential. */
static void work_grids(const LabFft *s, SDL_GPUCommandBuffer *cmd, float orbit)
{
    fill(cmd, g.field, s->field, s->clock, orbit);
    show(cmd, 0, g.field, g.field, 0, FIELD_SCALE);
    (void)gpu_fft_run(&g.poisson.fft, cmd, g.field, SIDE, SIDE, 1, FFT_FORWARD);
    show(cmd, 1, g.field, g.field, 1, 1.0f);
    fill(cmd, g.masses, FILL_MASSES_MODE, s->clock, orbit);
    (void)gpu_poisson_solve(&g.poisson, cmd, &PLANE, g.masses, g.pull);   /* masses: (phi, g_x); pull: (g_y, g_z) */
    show(cmd, 2, g.masses, g.pull, 2, WELL_SCALE);
}

/* A thin square frame round a picture's place. */
static void draw_frame(Renderer *r, float x)
{
    const float h = PANEL * 0.5f + 6.0f;
    const Vec2 a = vec2(x - h, PANEL_Y - h), b = vec2(x + h, PANEL_Y - h), c = vec2(x + h, PANEL_Y + h), d = vec2(x - h, PANEL_Y + h);
    renderer_line(r, a, b, 2.0f, FRAME);
    renderer_line(r, b, c, 2.0f, FRAME);
    renderer_line(r, c, d, 2.0f, FRAME);
    renderer_line(r, d, a, 2.0f, FRAME);
}

/* The lines under the pictures: the controls and the checks on the left,
 * the timings on the right. */
static void draw_numbers(Renderer *r, const LabFft *s, bool live)
{
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    const float left = PANEL_X[0] - PANEL * 0.5f, right = PANEL_X[1] + 110.0f;   /* the right column clear of the left's longest line */
    font_draw_text(r, "FIRE: NEXT FIELD   MOVE: SPEED THE MASSES", vec2(left, TEXT_Y), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT);
    font_draw_text(r, "ALT: TIME 3D GRIDS (THE FRAME WAITS)", vec2(left, TEXT_Y + LINE_GAP), TEXT_SIZE, FONT_ALIGN_LEFT,
                   TEXT);
    if (!live) {
        font_draw_text(r, "NO GPU HERE: NOTHING TO CHECK OR TIME", vec2(left, TEXT_Y + 2.0f * LINE_GAP), TEXT_SIZE,
                       FONT_ALIGN_LEFT, TEXT);
        return;
    }
    bool all = g.poisson_ran && g.poisson_check.passed;
    double worst = 0.0;
    for (int i = 0; i < CHECKS; i++) {
        if (g.fft_skipped[i]) continue;
        all = all && g.fft_ran[i] && g.fft_check[i].passed;
        worst = SDL_max(worst, SDL_max(g.fft_check[i].forward_error, g.fft_check[i].round_trip_error));
    }
    snprintf(text, sizeof text, "GPU VS CPU: FFT %.1E POISSON %.1E %s", worst,
             SDL_max(g.poisson_check.potential_error, g.poisson_check.pull_error), all ? "PASS" : "FAIL");
    font_draw_text(r, text, vec2(left, TEXT_Y + 2.0f * LINE_GAP), TEXT_SIZE, FONT_ALIGN_LEFT, all ? GOOD : BAD);
    if (s->timings == 0 || g.timed == 0) {
        font_draw_text(r, "ALT TIMES 128^3, 256^3 AND 512^3", vec2(right, TEXT_Y), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT);
        return;
    }
    for (int i = 0; i < TIME_SIDES; i++) {
        if (g.fft_ms[i] < 0.0) {
            snprintf(text, sizeof text, "%u^3: NO ROOM ON THIS GPU", TIME_SIDE[i]);
        } else {
            snprintf(text, sizeof text, "%u^3  FFT %.2f MS  POISSON %.2f MS", TIME_SIDE[i], g.fft_ms[i], g.poisson_ms[i]);
        }
        font_draw_text(r, text, vec2(right, TEXT_Y + (float)i * LINE_GAP), TEXT_SIZE, FONT_ALIGN_LEFT, TEXT);
    }
    font_draw_text(r, "FFT: FORWARD AND BACK.  POISSON: A SOLVE WITH THE PULL", vec2(right, TEXT_Y + 3.0f * LINE_GAP),
                   TEXT_SIZE * 0.75f, FONT_ALIGN_LEFT, FRAME);
}

static void lab_fft_draw(const LabFft *s, Renderer *r, float alpha, float time)
{
    (void)time;
    const float orbit = s->prev_orbit + (s->orbit - s->prev_orbit) * alpha;
    /* The compute work goes on the frame's command buffer, before the 2D
     * batch records its passes. NULL with no GPU: the tests. */
    SDL_GPUCommandBuffer *cmd = renderer_frame_commands(r);
    const bool live = cmd != NULL && make_gpu(renderer_gpu(r));
    if (live) {
        if (!g.checked) run_checks();
        if (s->timings != g.timed) run_timing(s->timings);
        work_grids(s, cmd, orbit);
        for (int i = 0; i < 3; i++) {
            const Texture picture = gpu_compute_texture_sprite(&g.picture[i]);   /* a borrowed view */
            renderer_sprite(r, &picture, vec2(PANEL_X[i], PANEL_Y), PANEL, PANEL, 0.0f, WHITE);
        }
        for (int i = 0; i < MASSES; i++) {   /* a ring round each mass, where the shader put it */
            float m[4];
            mass_at(i, orbit, m);
            const Vec2 at = vec2(PANEL_X[2] - PANEL * 0.5f + m[0] / (float)SIDE * PANEL,
                                 PANEL_Y - PANEL * 0.5f + m[1] / (float)SIDE * PANEL);
            neon_ring(r, at, 6.0f + 4.0f * m[2], 24, 2.0f, MARK);
        }
    } else {
        for (int i = 0; i < 3; i++) {
            font_draw_text(r, "NO GPU COMPUTE HERE", vec2(PANEL_X[i], PANEL_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
        }
    }
    static const char *const LABELS[3] = { NULL, "ITS SPECTRUM", "THE POTENTIAL OF 4 MASSES" };
    static const char *const UNDER[3] = { "A FIELD (FIRE: THE NEXT)", "SLOW WAVES IN THE MIDDLE", "DEEP WELLS DARK" };
    for (int i = 0; i < 3; i++) {
        draw_frame(r, PANEL_X[i]);
        font_draw_text(r, i == 0 ? FIELDS[s->field] : LABELS[i], vec2(PANEL_X[i], LABEL_Y), TEXT_SIZE,
                       FONT_ALIGN_CENTER, TEXT);
        font_draw_text(r, UNDER[i], vec2(PANEL_X[i], LABEL_Y + LINE_GAP * 0.9f), TEXT_SIZE * 0.75f, FONT_ALIGN_CENTER,
                       FRAME);
    }
    draw_numbers(r, s, live);
}

static void lab_fft_bot(const LabFft *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = tick % BOT_FIRE_EVERY == BOT_FIRE_EVERY - 1;   /* a one-tick tap */
    in->down[ACTION_ALT] = tick == BOT_ALT_AT;
    in->axis[AXIS_MOVE_X] = ((tick / 180) % 3 == 1) ? 1.0f : 0.0f;
}

/* The FFT lab's own checks, run by the labs.lit test with no GPU: the rules
 * (FIRE, ALT and MOVE), the shaders' bindings and the plan of the grids,
 * and the physics the right picture
 * shows, on the CPU (core/poisson.h): the deepest point of the potential is
 * at the heaviest mass, and round it the pull points back at it. */
static void lab_fft_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("fft"), 1, LAB_TEST_TICKS);
    const LabFft *s = LAB_AS(LabFft, &run.state);
    const int fires = LAB_TEST_TICKS / BOT_FIRE_EVERY;
    CHECK(s->presses == fires && s->field == fires % FIELD_COUNT);
    CHECK(s->timings == ((int)LAB_TEST_TICKS > (int)BOT_ALT_AT ? 1u : 0u));
    CHECK(s->orbit > ORBIT_RATE * (float)LAB_TEST_TICKS / (float)GAME_TICK_RATE);   /* MOVE pushed it on */
    CHECK(gpu_compute_desc_ok(&FILL_DESC) && gpu_compute_desc_ok(&SHOW_DESC));
    GpuFftPass pass;
    CHECK(gpu_fft_plan_axis(SIDE, SIDE, 1, 1, FFT_FORWARD, &pass) && pass.stride == SIDE);
    CHECK(poisson_grid_ok(&PLANE) && gpu_fft_size_ok(TIME_SIDE[2], TIME_SIDE[2], TIME_SIDE[2]));

    /* The masses' density on the CPU, as lab_fft_fill.comp makes it (64 x 64
     * cells standing for the 256 x 256: each a 4 x 4 block), and its potential. */
    enum { N = 64, SHRINK = SIDE / N };
    static double rho[N * N], phi[N * N], gx[N * N], gy[N * N];
    const double shrink = SHRINK;   /* as a double, for the arithmetic below */
    float heavy[4];
    mass_at(0, 0.0f, heavy);
    for (int c = 0; c < N * N; c++) {
        rho[c] = 0.0;
        for (int i = 0; i < MASSES; i++) {
            float m[4];
            mass_at(i, 0.0f, m);
            const double w = m[3] / shrink, dx = (double)(c % N) - m[0] / shrink, dy = (double)(c / N) - m[1] / shrink;
            rho[c] += m[2] / (2.0 * SDL_PI_D * w * w) * SDL_exp(-(dx * dx + dy * dy) / (2.0 * w * w));
        }
    }
    const PoissonGrid small = { .nx = N, .ny = N, .nz = 1, .cell = 1.0, .G = 1.0, .scheme = POISSON_FINITE };
    CHECK(poisson_cpu(&small, rho, phi, gx, gy, NULL));
    int deepest = 0;
    for (int c = 1; c < N * N; c++) {
        if (phi[c] < phi[deepest]) deepest = c;
    }
    const double off_x = (double)(deepest % N) - heavy[0] / shrink, off_y = (double)(deepest / N) - heavy[1] / shrink;
    CHECK(off_x * off_x + off_y * off_y <= 2.0);   /* within a cell or so of the heaviest mass */
    /* A few cells either side of it, the pull points back at it. */
    const int row = (int)(heavy[1] / shrink + 0.5) * N, col = (int)(heavy[0] / shrink + 0.5);
    CHECK(gx[row + col + 4] < 0.0 && gx[row + col - 4] > 0.0);
    CHECK(gy[row + col + 4 * N] < 0.0 && gy[row + col - 4 * N] > 0.0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(fft, LabFft, "FFT", "THE FOURIER TRANSFORM ON THE GPU: A SPECTRUM, AND GRAVITY FROM POISSON'S EQUATION", "lit",
           lab_fft_check);
