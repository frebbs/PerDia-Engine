/* =============================================================================
 * game/lab_compute.c: the COMPUTE lab, GPU compute shaders writing textures
 * that are then drawn
 *
 * What it shows: render/gpu_compute.h. On the left a GRAY-SCOTT REACTION-
 * DIFFUSION grid (two chemicals that feed, react and spread) stepped on
 * the GPU: a compute shader reads the grid as a sampled texture and writes
 * the next one into a read-write storage texture, and the two swap every
 * step ("ping-pong"), about ten steps a tick; a second shader turns the grid
 * into colours, drawn as a sprite through the 2D batch. FIRE: the next
 * pattern (coral, worms, a maze, spots: only the feed and kill
 * rates differ); ALT: the same pattern from new spots. On the right a
 * GLOWING CLOUD in a 64 x 64 x 64 3D TEXTURE: a shader moves points in a
 * storage buffer, a second fills the volume (a read-write storage 3D
 * texture) from that buffer, a third walks a ray a pixel through it
 * (sampled as a sampler3D) into a picture drawn as a sprite. MOVE turns
 * the camera round it; left alone it drifts.
 *
 * The rules (start, update) only count: which pattern, when it started
 * again, the ticks since, the camera's turn. Everything on the GPU is
 * DRAWING state (file-scope statics below, made the first time a frame has
 * a GPU, released through lab_gpu_on_release): the draw takes as many steps
 * as the ticks since the start ask for. With no GPU (the tests draw into a
 * collecting renderer) the draw shows the two frames and a line saying so.
 *
 * The shaders are the labs' own (labs/shaders/, PERDIA_GAME_SHADERS in
 * labs/game.cmake), compiled by the build like the engine's.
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
#include "core/rng.h"
#include "render/font.h"
#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"
#include "game/labs_gpu.h"

typedef struct LabCompute {
    int    pattern;            /* which PATTERNS entry the grid grows */
    Uint32 generation;         /* rises at every start again: the draw seeds its grid when it changes */
    Uint32 seed;               /* where this start's spots are */
    Uint64 ticks;              /* ticks since the grid's last start: the steps it should have taken follow them */
    float  turn, prev_turn;    /* the cloud's camera, radians round it (prev_: last tick's, for smooth drawing) */
    float  clock;              /* seconds since the lab started: the cloud's points move with it */
    int    restarts;           /* how many times FIRE or ALT started the grid again (the tests read it) */
} LabCompute;

/* Starts the lab: the first pattern from the seed's spots, the camera a little round. */
static void lab_compute_start(LabCompute *s, Uint64 seed);

/* One tick: FIRE, ALT start the grid again; MOVE turns the cloud's camera. */
static void lab_compute_update(LabCompute *s, const LabTick *t);

/* Steps the GPU's grid and cloud (when there is a GPU), then draws both pictures and the help. */
static void lab_compute_draw(const LabCompute *s, Renderer *r, float alpha, float time);

/* Taps FIRE every few seconds, ALT once, and sweeps the camera. */
static void lab_compute_bot(const LabCompute *s, Input *in, Uint64 tick);

/* The lab's numbers: texels, steps, seconds, screen units. */
enum {
    GRID         = 512,   /* the reaction-diffusion grid's side, texels */
    VOLUME       = 64,    /* the cloud's volume's side, texels */
    PICTURE      = 512,   /* the cloud's picture's side, pixels */
    POINTS       = 9,     /* glowing points in the cloud */
    THREADS_2D   = 16,    /* a 2D shader's group: 16 x 16 threads */
    THREADS_3D   = 4,     /* the volume's group: 4 x 4 x 4 */
    THREADS_1D   = 64,    /* the points' group */
    STEPS_PER_SECOND = 600,   /* grid steps a second of ticks */
    MAX_STEPS_FRAME  = 40,    /* at most this many in one frame; a slow frame skips the rest */
    BOT_FIRE_EVERY   = GAME_TICK_RATE * 4,   /* the bot's FIRE: every 4 s */
    BOT_ALT_AT       = GAME_TICK_RATE * 6,   /* and its one ALT */
};
static const float TURN_RATE   = 1.6f;     /* the camera's turn at a full push, radians a second */
static const float DRIFT_RATE  = 0.25f;    /* its turn when no key is held */
static const float CAMERA_HIGH = 0.35f;    /* its height angle, radians */
static const float SPOT_SHARE  = 0.22f;    /* the share of the grid's cells that start with a spot */
static const float GLOW        = 3.2f;     /* the cloud's brightness */
static const float THICKNESS   = 1.6f;     /* how much its density dims what is behind */
static const float PANEL       = 660.0f;   /* each picture's side on the screen */
static const float GRID_X      = 520.0f;   /* the pictures' middles */
static const float CLOUD_X     = 1400.0f;
static const float PANEL_Y     = 520.0f;
static const float TEXT_Y      = 885.0f;   /* the help lines' top */
static const float TEXT_SIZE   = 22.0f;
static const float LINE_GAP    = 36.0f;    /* from one help line to the next */
static const Color TEXT        = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color FRAME       = { 0.25f, 0.4f, 0.6f, 1.0f };
static const Color WHITE       = { 1.0f, 1.0f, 1.0f, 1.0f };

/* The patterns: the feed and kill rates (all a Gray-Scott grid needs to
 * grow something else) and the colour it is shown in. */
typedef struct Pattern {
    const char *name;
    float feed, kill;
    float r, g, b;
} Pattern;
static const Pattern PATTERNS[] = {
    { "CORAL",    0.0545f, 0.062f,  0.2f, 0.85f, 1.0f },
    { "WORMS",    0.046f,  0.063f,  1.0f, 0.45f, 0.8f },
    { "MAZE",     0.029f,  0.057f,  0.4f, 1.0f,  0.5f },
    { "SPOTS",    0.03f,   0.062f,  1.0f, 0.8f,  0.3f },
};
enum { PATTERN_COUNT = sizeof PATTERNS / sizeof PATTERNS[0] };
static const float SPREAD_A = 1.0f, SPREAD_B = 0.5f;   /* how fast each chemical spreads (B half as fast) */

/* What each shader binds (render/gpu_compute.h; the same numbers as its
 * GLSL in labs/shaders/). 'static const': tables for the whole run. */
static const GpuComputeDesc STEP_DESC   = { .samplers = 1, .readwrite_textures = 1, .uniform_buffers = 1,
                                            .threads_x = THREADS_2D, .threads_y = THREADS_2D, .threads_z = 1 };
static const GpuComputeDesc POINTS_DESC = { .readwrite_buffers = 1, .uniform_buffers = 1,
                                            .threads_x = THREADS_1D, .threads_y = 1, .threads_z = 1 };
static const GpuComputeDesc FILL_DESC   = { .readonly_buffers = 1, .readwrite_textures = 1, .uniform_buffers = 1,
                                            .threads_x = THREADS_3D, .threads_y = THREADS_3D, .threads_z = THREADS_3D };

static void restart(LabCompute *s, Uint32 seed)
{
    s->generation++;
    s->seed = seed;
    s->ticks = 0;
}

static void lab_compute_start(LabCompute *s, Uint64 seed)
{
    restart(s, (Uint32)(seed & 0xffffu));   /* the shader hashes it as a whole number: kept small and exact as a float */
    s->turn = s->prev_turn = 0.5f;
}

static void lab_compute_update(LabCompute *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_turn = s->turn;
    s->ticks++;
    s->clock += t->dt;
    if (input_pressed(in, ACTION_FIRE)) {
        s->pattern = (s->pattern + 1) % PATTERN_COUNT;
        restart(s, s->seed);
        s->restarts++;
        lab_emit(t, EVT_LAB_PING, s->pattern, GRID_X);
    } else if (input_pressed(in, ACTION_ALT)) {
        restart(s, rng_u32(t->rng) & 0xffffu);
        s->restarts++;
        lab_emit(t, EVT_LAB_CHANGED, s->pattern, GRID_X);
    }
    const bool held = in->move_x != 0.0f;
    s->turn += (held ? in->move_x * TURN_RATE : DRIFT_RATE) * t->dt;
    const float whole = 2.0f * SDL_PI_F;   /* kept within a turn, both moved together so the blend never jumps */
    if (s->turn > whole)  { s->turn -= whole; s->prev_turn -= whole; }
    if (s->turn < -whole) { s->turn += whole; s->prev_turn += whole; }
}

/* ---- The GPU side: drawing state, not the lab's state ----------------------------
 * Made the first time a frame has a GPU, released by release_gpu (handed
 * to lab_gpu_on_release), which zeroes it all so a new device makes it
 * again. 'grid[current]' holds the grid now; 'steps' is how many it has
 * taken since 'generation' started it. */
static struct {
    bool              made, failed;
    SDL_GPUDevice    *gpu;               /* BORROWED: the renderer's */
    GpuCompute        step, show, points, fill, march;
    GpuComputeTexture grid[2], grid_picture, volume, cloud_picture;
    SDL_GPUBuffer    *point_buffer;      /* OWNED: POINTS x two vec4s */
    SDL_GPUSampler   *nearest, *linear;  /* OWNED */
    int               current;
    bool              seeded;
    Uint32            generation;
    Uint64            steps;
} g;

static void release_gpu(void)
{
    if (g.gpu != NULL) {
        GpuCompute *pipes[] = { &g.step, &g.show, &g.points, &g.fill, &g.march };
        for (size_t i = 0; i < sizeof pipes / sizeof pipes[0]; i++) gpu_compute_release(pipes[i], g.gpu);
        GpuComputeTexture *texs[] = { &g.grid[0], &g.grid[1], &g.grid_picture, &g.volume, &g.cloud_picture };
        for (size_t i = 0; i < sizeof texs / sizeof texs[0]; i++) gpu_compute_texture_release(texs[i], g.gpu);
        gpu_release_buffer(g.gpu, g.point_buffer);
        gpu_release_sampler(g.gpu, g.nearest);
        gpu_release_sampler(g.gpu, g.linear);
    }
    SDL_zero(g);   /* made = false, failed = false: a new device makes them again */
}

/* The pipelines, the textures, the buffer and the samplers; false (logged
 * once, then the draw shows the GPU-less view) if any could not be made. */
static bool make_gpu(SDL_GPUDevice *gpu)
{
    if (g.made || g.failed) return g.made;
    g.gpu = gpu;
    (void)lab_gpu_on_release(release_gpu);
    const GpuComputeDesc show_desc = STEP_DESC, march_desc = STEP_DESC;   /* the same shape: sample one, write one */
    const SDL_GPUSamplerCreateInfo nearest = { .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST };
    const SDL_GPUSamplerCreateInfo linear = {
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    const SDL_GPUTextureFormat grid_format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;   /* full floats: the rates are small */
    const SDL_GPUTextureFormat picture_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    g.made = gpu_compute_load(&g.step, gpu, "lab_gray_scott.comp.spv", &STEP_DESC, "lab.compute") &&
             gpu_compute_load(&g.show, gpu, "lab_gray_scott_show.comp.spv", &show_desc, "lab.compute") &&
             gpu_compute_load(&g.points, gpu, "lab_cloud_points.comp.spv", &POINTS_DESC, "lab.compute") &&
             gpu_compute_load(&g.fill, gpu, "lab_cloud_fill.comp.spv", &FILL_DESC, "lab.compute") &&
             gpu_compute_load(&g.march, gpu, "lab_cloud_march.comp.spv", &march_desc, "lab.compute") &&
             gpu_compute_texture_2d(&g.grid[0], gpu, GRID, GRID, grid_format, "lab.compute") &&
             gpu_compute_texture_2d(&g.grid[1], gpu, GRID, GRID, grid_format, "lab.compute") &&
             gpu_compute_texture_2d(&g.grid_picture, gpu, GRID, GRID, picture_format, "lab.compute") &&
             gpu_compute_texture_3d(&g.volume, gpu, VOLUME, VOLUME, VOLUME, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                    "lab.compute") &&
             gpu_compute_texture_2d(&g.cloud_picture, gpu, PICTURE, PICTURE, picture_format, "lab.compute") &&
             (g.point_buffer = gpu_compute_buffer(gpu, POINTS * 2 * 4 * (Uint32)sizeof(float), "lab.compute")) != NULL &&
             (g.nearest = gpu_create_sampler(gpu, &nearest, "lab.compute")) != NULL &&
             (g.linear = gpu_create_sampler(gpu, &linear, "lab.compute")) != NULL;
    if (!g.made) {
        SDL_Log("lab compute: the GPU side could not be made; the lab shows its frames only");
        release_gpu();
        g.failed = true;
    }
    return g.made;
}

/* One dispatch that samples 'from' and writes 'to', with 'params' (a few
 * vec4s) as its uniform block. */
static void sample_and_write(SDL_GPUCommandBuffer *cmd, const GpuCompute *c, SDL_GPUTexture *from,
                             SDL_GPUSampler *sampler, SDL_GPUTexture *to, const float *params, Uint32 bytes, Uint32 side)
{
    const SDL_GPUTextureSamplerBinding read = { .texture = from, .sampler = sampler };
    SDL_GPUTexture *written[1] = { to };
    const GpuComputeBinds binds = { .samplers = &read, .readwrite_textures = written,
                                    .uniforms = { params }, .uniform_sizes = { bytes } };
    const Uint32 groups = gpu_compute_groups(side, THREADS_2D);
    (void)gpu_compute_dispatch(cmd, c, &binds, groups, groups, 1);
}

/* The grid: seeded when the lab's generation changed, then as many steps
 * as the ticks since ask for (at most MAX_STEPS_FRAME), then its colours. */
static void step_grid(const LabCompute *s, SDL_GPUCommandBuffer *cmd)
{
    const Pattern *p = &PATTERNS[s->pattern];
    float params[8] = { p->feed, p->kill, SPREAD_A, SPREAD_B, 0.0f, (float)s->seed, SPOT_SHARE, 0.0f };
    if (!g.seeded || g.generation != s->generation) {
        params[4] = 1.0f;   /* start.x: write the starting grid */
        sample_and_write(cmd, &g.step, g.grid[1].texture, g.nearest, g.grid[0].texture, params, sizeof params, GRID);
        params[4] = 0.0f;
        g.current = 0;
        g.steps = 0;
        g.seeded = true;
        g.generation = s->generation;
    }
    const Uint64 wanted = s->ticks * STEPS_PER_SECOND / GAME_TICK_RATE;
    for (int i = 0; i < MAX_STEPS_FRAME && g.steps < wanted; i++, g.steps++) {
        sample_and_write(cmd, &g.step, g.grid[g.current].texture, g.nearest, g.grid[1 - g.current].texture, params,
                         sizeof params, GRID);
        g.current = 1 - g.current;   /* the new grid is the one just written */
    }
    if (g.steps < wanted) g.steps = wanted;   /* a slow frame: the rest is skipped, not owed */
    const float colour[4] = { p->r, p->g, p->b, 1.0f };
    sample_and_write(cmd, &g.show, g.grid[g.current].texture, g.nearest, g.grid_picture.texture, colour,
                     sizeof colour, GRID);
}

/* The cloud: the points move (a storage buffer written), the volume is
 * filled from them (the buffer read, the 3D texture written), and a ray a
 * pixel walks through it (the 3D texture sampled). */
static void draw_cloud(const LabCompute *s, SDL_GPUCommandBuffer *cmd, float alpha, float time)
{
    const float clock[4] = { time, (float)POINTS, 0.0f, 0.0f };
    SDL_GPUBuffer *buffers[1] = { g.point_buffer };
    const GpuComputeBinds move = { .readwrite_buffers = buffers, .uniforms = { clock }, .uniform_sizes = { sizeof clock } };
    (void)gpu_compute_dispatch(cmd, &g.points, &move, gpu_compute_groups(POINTS, THREADS_1D), 1, 1);
    SDL_GPUTexture *volume[1] = { g.volume.texture };
    const GpuComputeBinds fill = { .readonly_buffers = buffers, .readwrite_textures = volume,
                                   .uniforms = { clock }, .uniform_sizes = { sizeof clock } };
    const Uint32 groups = gpu_compute_groups(VOLUME, THREADS_3D);
    (void)gpu_compute_dispatch(cmd, &g.fill, &fill, groups, groups, groups);
    const float view[4] = { s->prev_turn + (s->turn - s->prev_turn) * alpha, CAMERA_HIGH, GLOW, THICKNESS };
    sample_and_write(cmd, &g.march, g.volume.texture, g.linear, g.cloud_picture.texture, view, sizeof view, PICTURE);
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

static void lab_compute_draw(const LabCompute *s, Renderer *r, float alpha, float time)
{
    /* The compute work goes on the frame's command buffer now, before the
     * 2D batch records its passes (at the end of the frame). NULL with no
     * GPU: the tests' collecting renderer. */
    SDL_GPUCommandBuffer *cmd = renderer_frame_commands(r);
    const bool live = cmd != NULL && make_gpu(renderer_gpu(r));
    if (live) {
        step_grid(s, cmd);
        draw_cloud(s, cmd, alpha, time);
        const Texture grid = gpu_compute_texture_sprite(&g.grid_picture);     /* borrowed views */
        const Texture cloud = gpu_compute_texture_sprite(&g.cloud_picture);
        renderer_sprite(r, &grid, vec2(GRID_X, PANEL_Y), PANEL, PANEL, 0.0f, WHITE);
        renderer_sprite(r, &cloud, vec2(CLOUD_X, PANEL_Y), PANEL, PANEL, 0.0f, WHITE);
    } else {
        font_draw_text(r, "NO GPU COMPUTE HERE", vec2(GRID_X, PANEL_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
        font_draw_text(r, "NO GPU COMPUTE HERE", vec2(CLOUD_X, PANEL_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    }
    draw_frame(r, GRID_X);
    draw_frame(r, CLOUD_X);
    char text[96];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "%s  %u STEPS", PATTERNS[s->pattern].name,
             (unsigned)(s->ticks * STEPS_PER_SECOND / GAME_TICK_RATE));
    font_draw_text(r, text, vec2(GRID_X, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    font_draw_text(r, "FIRE: NEXT PATTERN   ALT: NEW SPOTS", vec2(GRID_X, TEXT_Y + LINE_GAP), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    snprintf(text, sizeof text, "A %dX%dX%d VOLUME", VOLUME, VOLUME, VOLUME);
    font_draw_text(r, text, vec2(CLOUD_X, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    font_draw_text(r, "MOVE: TURN ROUND IT", vec2(CLOUD_X, TEXT_Y + LINE_GAP), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
}

static void lab_compute_bot(const LabCompute *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = tick % BOT_FIRE_EVERY == BOT_FIRE_EVERY - 1;   /* a one-tick tap */
    in->down[ACTION_ALT] = tick == BOT_ALT_AT;
    in->axis[AXIS_MOVE_X] = ((tick / 200) % 3 == 1) ? 0.8f : 0.0f;
}

/* The COMPUTE lab's own checks, run by the labs.lit test with no GPU: the
 * rules (FIRE and ALT start the grid again, the count of ticks follows),
 * the shaders' bindings are ones a pipeline can be made with, the groups
 * cover the textures, and a dispatch with no GPU is refused quietly. */
static void lab_compute_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("compute"), 1, LAB_TEST_TICKS);
    const LabCompute *s = LAB_AS(LabCompute, &run.state);
    const int fires = LAB_TEST_TICKS / BOT_FIRE_EVERY;
    CHECK(s->restarts == fires + 1 && s->pattern == fires % PATTERN_COUNT);
    CHECK(s->generation == (Uint32)s->restarts + 1 && s->ticks < (Uint64)BOT_FIRE_EVERY);
    CHECK(gpu_compute_desc_ok(&STEP_DESC) && gpu_compute_desc_ok(&POINTS_DESC) && gpu_compute_desc_ok(&FILL_DESC));
    CHECK(gpu_compute_groups(GRID, THREADS_2D) * THREADS_2D >= GRID && gpu_compute_groups(POINTS, THREADS_1D) == 1);
    CHECK(gpu_compute_texture_size_ok(VOLUME, VOLUME, VOLUME, true) && gpu_compute_texture_size_ok(GRID, GRID, 1, false));
    CHECK(!gpu_compute_dispatch(NULL, &g.step, NULL, 1, 1, 1));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(compute, LabCompute, "COMPUTE", "GPU COMPUTE: A REACTION-DIFFUSION GRID AND A CLOUD IN A 3D TEXTURE", "lit",
           lab_compute_check);
