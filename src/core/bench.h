/* =============================================================================
 * core/bench.h: the benchmark mode
 *
 * Start a game with the environment variable PERDIA_BENCH=1 and it measures
 * itself instead of waiting for a player: fullscreen at native resolution,
 * vsync OFF (so a frame takes as long as it really costs, not 1/60 s), and a
 * list of SCENES, each the title screen or a game the demo bot plays. Each
 * scene warms up for 3 seconds, then is measured for 12 (PERDIA_BENCH_SECONDS=n
 * measures n instead; PERDIA_BENCH_WINDOW=1 stays in a window); the report goes
 * to the log (stderr) and the game quits by itself. Like a snapshot run it is UNATTENDED: it reads no keyboard or
 * gamepad and writes no player files, so the settings it switches for itself
 * never become the player's.
 *
 * THE SCENES ARE THE GAME'S, if it names two functions of its own in
 * game/game_info.h:
 *     #define GAME_BENCH_SCENES my_bench_scenes   const BenchScene *(int *count)
 *     #define GAME_BENCH_FRAME  my_bench_frame    void (World *w, int scene, double seconds)
 * The first returns its table of scenes (its heaviest wave, its busiest
 * boss...). The second is optional and is called once a frame while a scene
 * runs, with the scene's index and the frame's length: for whatever keeps a
 * scene heavy (hold a boss in its last phase, fill the particle pool). A game
 * with neither gets a default list: the title, the demo, and the demo again
 * with glow off, CRT on, vector graphics and RENDER 1080P.
 *
 * Measured per scene:
 *   frame time   average, percentiles (50/95/99 %) and the worst frame
 *   update       the fixed ticks this frame (game rules, input, events)
 *   draw         building the vertex batch (all the *_draw functions)
 *   submit       renderer_end_frame: upload, wait for a swapchain image,
 *                record the GPU passes. A big "submit" with a small
 *                update + draw means the GPU (or the display) is the limit.
 *   cpu          update + draw + submit, less the waits below: what the CPU
 *                itself worked on in a frame
 *   wait         the part of submit spent waiting for a swapchain image:
 *                the CPU idle because the GPU (or, with vsync on, the
 *                display) has not caught up
 *   gpu          SDL3's GPU API has no timestamp queries, so the GPU's time
 *                comes from FENCES (render/renderer_timing.c), in one of
 *                two ways:
 *                PERDIA_BENCH=1 (pipelined, as the game runs): the share of
 *                frames the CPU had ready while the GPU was still on an
 *                earlier one ("gpu still busy at x % of frames ready"). No
 *                GPU time in milliseconds: a fence seen later only bounds it.
 *                PERDIA_BENCH_GPU=1 as well (serialised): the CPU waits for
 *                each frame's fence right after submitting it, and "gpu ~x
 *                ms (submit to done)" is that wait: the GPU's own time for
 *                the frame (its passes, the composite and the copy to the
 *                window; plus the driver's submit, microseconds). CPU and
 *                GPU then no longer overlap: the frame time is their sum,
 *                so read fps from a pipelined run.
 *   bound by     the CPU, the GPU, the display (vsync could not be turned
 *                off) or both, decided from the above (bench_bound_by)
 *   peaks        vertices and draw runs per frame (vs the renderer's fixed
 *                limits); with a lit depth pass (render3d/depth3d.h) also
 *                its vertices / capacity and the vertices it dropped, as
 *                depth3_end reports them (renderer_report_pass)
 *   memory       the GPU ledger at the scene's end (render/gpu_ledger.h:
 *                live bytes, buffers, textures, transfer buffers, peak),
 *                the GPU objects CREATED a frame (avg, max, and how many
 *                frames made any: a steady frame makes none) and the heap
 *                allocations a frame (core/heapcount.h; also 0 when steady)
 *   culling      with a lit depth pass that culls (render3d/depth3d_cull.h):
 *                mesh copies and ground blocks a frame, and how many were
 *                drawn in the main pass and into the shadow maps
 *                (renderer_report_cull)
 *
 * SOAK: PERDIA_BENCH_SOAK=<minutes> (with PERDIA_BENCH=1) runs ONE scene, the
 * first of the list that is not the title (the demo bot playing), for that
 * long instead of the list, and every 30 s (PERDIA_BENCH_SOAK_EVERY=<seconds>)
 * logs a line: the GPU ledger's live bytes and objects and those created in
 * the interval, the process's resident memory (RSS), the heap blocks alive
 * and the allocations a frame, the frame's p50 / p99 over the interval, and
 * the card's VRAM in use where the driver says (all programs: a
 * cross-check). At the end a VERDICT (bench_soak_verdict): STABLE, or
 * GROWING (which number grew, by how much, from the first sample to the
 * least of the last third), or CHURNING (GPU objects made in more than 1 %
 * of the frames after the first sample), and the program exits with
 * BENCH_EXIT_SOAK_FAILED on either. Measure it in a Release build: ASan's
 * quarantine makes a Debug build's RSS grow on purpose.
 *
 * WHERE THE TIME GOES: PERDIA_BENCH_SKIP=list leaves parts of the frame out
 * (a comma list of shadow, meshes, terrain, stream, cull, depth, bloom, lampcache;
 * RENDERER_SKIP_* in render/renderer.h), so a run with a part and a run
 * without it, back to back, give what that part costs. The picture is then
 * not the game's: for measuring only. PERDIA_BENCH_PARTS=1 does those runs
 * itself: each scene is measured whole, then once without each part (the
 * shadow maps, the meshes, the ground, the streamed vertices, the whole 3D
 * pass, bloom, and once with culling off), and one more line says what each
 * part costs a frame, the whole frame's time less the run's without it
 * (bench_format_parts). With PERDIA_BENCH_GPU=1 too these are the GPU's own
 * milliseconds: SDL3's GPU API has no timestamp queries, so this is how its
 * time is split by pass. Each scene then takes BENCH_PARTS times as long
 * (PERDIA_BENCH_SECONDS shortens it).
 *
 * No allocation: the frame times go into a fixed histogram (0.02 ms bins).
 * The Bench lives inside the App (App.bench), so it lasts as long as the
 * program; the scene table is static and never freed.
 *
 * Example (from src/core/app.c, the main loop):
 *     app->unattended = snap_requested() || bench_requested() || startup_check_requested();
 *     if (bench_requested()) bench_start(app);
 *     // ... once per rendered frame, after filling app->bench.now:
 *     app->bench.now.frame_ms = (double)(now_ns - last_frame_ns) / 1e6;
 *     bench_frame(app);
 * and from a shell, the ways to run it:
 *     PERDIA_BENCH=1 ./perdia_halls                    # pipelined: fps, cpu, wait, bound by
 *     PERDIA_BENCH=1 PERDIA_BENCH_GPU=1 ./perdia_halls   # serialised: the GPU's own ms a frame
 *     PERDIA_BENCH=1 PERDIA_BENCH_SOAK=3 ./perdia_halls  # a 3-minute soak: STABLE or GROWING
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/difficulty.h"
#include "core/game_mode.h"
#include "render/gpu_ledger.h"   /* GpuLedgerTotals: the report's memory line */

/* A forward declaration: says "struct App exists" without its fields, which
 * is enough for the 'struct App *' parameters below. */
struct App;   /* app.h includes this file, so only a forward declaration here */

/* One scene: what to show and with which picture options. */
typedef struct BenchScene {
    const char *name;         /* for the report */
    bool        title;        /* the title screen; false: a game the demo bot plays, as below */
    GameMode    mode;
    Difficulty  difficulty;
    int         wave;         /* skipped ahead to this wave (0 or 1: the start) */
    bool        no_bloom;     /* GLOW off */
    bool        crt;          /* the CRT filter on */
    bool        vectors;      /* GRAPHICS = VECTOR */
    bool        render_1080;  /* RENDER = 1080P (the others run NATIVE) */
} BenchScene;

/* The histogram's size: sizeof(BenchStats) grows with it (4 bytes a bin). */
enum {
    BENCH_BINS = 2500,   /* 0.02 ms each: 0 .. 50 ms; slower frames go in the last bin */
    BENCH_SOAK_MAX_SAMPLES = 1024,   /* a soak's samples kept for its verdict (8.5 hours at 30 s); later ones replace the last */
    BENCH_EXIT_SOAK_FAILED = 4,      /* the program's exit code after a soak that found memory growing or GPU churn */
    BENCH_PARTS = 8,     /* PERDIA_BENCH_PARTS: runs of a scene, the whole frame and then one part left out each */
};

/* What one frame cost, in milliseconds. */
typedef struct BenchFrame {
    double frame_ms;    /* start of this frame to the start of the next */
    double update_ms;
    double draw_ms;
    double submit_ms;
    int    ticks;       /* game ticks run in this frame (often 0 at high frame rates) */
    /* Filled by bench_frame from the renderer (RendererTiming, RendererStats): */
    double wait_ms;         /* part of submit_ms: waiting for a swapchain image */
    double gpu_ms;          /* part of submit_ms, if gpu_measured: submit to done (serialised) */
    bool   gpu_measured;    /* PERDIA_BENCH_GPU: gpu_ms is this frame's */
    bool   gpu_behind;      /* this frame was ready while the GPU was still on an earlier one */
    Uint32 pass_vertices, pass_capacity, pass_dropped;   /* the depth pass's (0 without one) */
    Uint32 gpu_created;     /* GPU objects made this frame (render/gpu_ledger.h): a steady frame makes 0 */
    Uint32 heap_allocs;     /* heap allocations this frame (core/heapcount.h): a steady frame makes 0 */
    Uint32 cull[6];         /* its culling (RendererCull's six counts, in that order) */
    Uint32 pass_lights, pass_lights_dropped;             /* ... its lights shaded and left out */
} BenchFrame;

/* One scene's numbers. Plain data with no pointers: SDL_zero resets it. */
typedef struct BenchStats {
    Uint32 hist[BENCH_BINS];
    Uint64 frames;
    double frame_sum, frame_max;
    double update_sum, draw_sum, submit_sum;
    double update_max, draw_max, submit_max;
    Uint64 ticks;           /* game ticks run while measuring (update_sum is their total) */
    Uint32 max_vertices, max_runs;
    double wait_sum, wait_max;
    double gpu_sum, gpu_max;
    Uint64 gpu_frames;      /* frames with gpu_measured (0 in a pipelined run) */
    Uint64 behind_frames;   /* frames ready while the GPU was still busy */
    Uint32 max_pass_vertices, pass_capacity;   /* the depth pass's fullest frame, and its capacity */
    Uint64 pass_dropped;    /* its refused vertices, summed over the frames */
    Uint64 gpu_created_sum; /* GPU objects made, summed over the frames */
    Uint32 gpu_created_max; /* ... in the worst frame */
    Uint64 gpu_churn_frames;   /* frames that made any */
    Uint64 heap_allocs_sum; /* heap allocations, summed over the frames */
    Uint32 heap_allocs_max; /* ... in the worst frame */
    Uint64 cull_sum[6];     /* BenchFrame.cull summed over the frames */
    Uint32 max_pass_lights;         /* the most lights it shaded in a frame */
    Uint64 pass_lights_dropped;     /* lights it left out, summed over the frames */
} BenchStats;

/* What holds a frame up (bench_bound_by). */
typedef enum BenchBound {
    BENCH_BOUND_UNKNOWN,    /* no frames measured */
    BENCH_BOUND_CPU,        /* the CPU's work is the frame; the GPU waits */
    BENCH_BOUND_GPU,        /* the CPU waits for the GPU */
    BENCH_BOUND_DISPLAY,    /* the CPU waits, with vsync on: the display's refresh is the limit */
    BENCH_BOUND_BOTH,       /* neither clearly: CPU and GPU take about as long */
} BenchBound;

/* The benchmark's state, embedded in the App (App.bench). All zero (active
 * false) unless bench_start ran. */
typedef struct Bench {
    bool       active;          /* PERDIA_BENCH was set */
    int        scene;           /* index into the scene table */
    double     scene_time;      /* real seconds spent in this scene */
    double     measure_seconds; /* how long each scene is measured */
    BenchFrame now;             /* the frame being timed: the main loop fills it in piece by piece */
    bool       gpu_serial;      /* PERDIA_BENCH_GPU: each frame's GPU work waited for (bench.h, "gpu") */
    bool       uncapped;        /* vsync could be turned off */
    BenchStats stats;           /* this scene's numbers (reset at each scene; a soak: at each sample) */
    bool       soak;            /* PERDIA_BENCH_SOAK: one scene for a long time, sampled (see "SOAK" above) */
    double     soak_every;      /* seconds between samples */
    double     soak_next;       /* measured seconds at which the next sample is taken */
    int        exit_code;       /* what the program returns: BENCH_EXIT_SOAK_FAILED after a failed soak, else 0 */
    bool       parts;           /* PERDIA_BENCH_PARTS: each scene run again without each part (bench.h) */
    int        part;            /* this scene's run: 0 the whole frame, then bench_part_skip(part) left out */
    Uint32     base_skip;       /* PERDIA_BENCH_SKIP's parts: left out of every run */
    double     part_ms[BENCH_PARTS];   /* this scene's ms a frame in each run (the GPU's when serialised) */
} Bench;

/* True if PERDIA_BENCH is set in the environment (to anything but 0). */
bool bench_requested(void);

/* True for a benchmark asked to stay in a window (PERDIA_BENCH_WINDOW): its
 * window, like a snapshot run's, should not take the keyboard. */
bool bench_in_window(void);

/* Switches the App to benchmark settings (fullscreen unless
 * PERDIA_BENCH_WINDOW, native resolution, full speed, vsync off when the window
 * allows), reads PERDIA_BENCH_SECONDS and sets up the first scene. Call at the
 * end of app_init; 'app' is borrowed. */
void bench_start(struct App *app);

/* Records the finished frame app->bench.now and moves through the scenes;
 * quits the game after the last one. Call once per rendered frame. Does
 * nothing when no benchmark runs. */
void bench_frame(struct App *app);

/* The scenes a benchmark of this game runs (the game's GAME_BENCH_SCENES, or
 * the default list), and how many through '*count' (an OUT parameter). A
 * static table: never free it. */
const BenchScene *bench_scenes(int *count);

/* The arithmetic, apart from the App so the tests can check it: add one
 * frame (and that frame's vertex and draw-run counts) to 's'; the time below
 * which 'pct' percent of the frames fell (the middle of its histogram bin). */
void   bench_stats_add(BenchStats *s, const BenchFrame *f, Uint32 vertices, Uint32 runs);
double bench_stats_percentile(const BenchStats *s, double pct);

/* True if PERDIA_BENCH_GPU is set (to anything but 0): a benchmark that times
 * the GPU by waiting for each frame (serialised, see "gpu" above). */
bool bench_gpu_serial(void);

/* The CPU's own work in an average frame of 's', in ms: update + draw +
 * submit, less the swapchain waits and the serialised GPU waits. */
double bench_cpu_ms(const BenchStats *s);

/* What held the frames of 's' up. Serialised ('s' has gpu_frames): the
 * larger of cpu and gpu, unless they are within 15 % of each other (BOTH).
 * Pipelined: waiting for the swapchain for 20 % of the frame or more is the
 * GPU (the DISPLAY when 'uncapped' is false: vsync stayed on); under 5 %,
 * with the GPU done before most frames are ready, the CPU; else BOTH. */
BenchBound  bench_bound_by(const BenchStats *s, bool uncapped);
const char *bench_bound_name(BenchBound b);   /* "the CPU"...: a static string */

/* The report's lines about the GPU and the depth pass, written into 'out'
 * ('size' bytes, always ended with a 0) without the "BENCH |" start. The
 * pass line is empty when no depth pass reported; it tells of the pass's
 * lights only when it had some (renderer_report_lights). Example output:
 *     cpu 6.12 ms a frame | swapchain wait avg 0.02 max 0.31 ms (0 % of the frame) | gpu still busy at 3 % of frames ready | bound by: the CPU
 *     depth pass: vertices 101234 / 262144, dropped 0 | lights shaded 500 (most in a frame), dropped 0 */
void bench_format_gpu(const BenchStats *s, bool uncapped, char *out, size_t size);
void bench_format_pass(const BenchStats *s, char *out, size_t size);

/* The report's line about memory (render/gpu_ledger.h, core/heapcount.h),
 * from the ledger's totals 't' at the scene's end and the scene's frames.
 * Example output:
 *     gpu memory: 412.3 MB in 37 buffers / 21 textures / 5 transfer (12.0 MB), peak 530.1 MB | gpu objects created a frame: avg 0.00 max 0 (0 frames) | heap allocations a frame: avg 0.00 max 0 */
void bench_format_memory(const BenchStats *s, const GpuLedgerTotals *t, char *out, size_t size);

/* The program's exit code the benchmark asks for (Bench.exit_code: 0, or
 * BENCH_EXIT_SOAK_FAILED after a failed soak). */
int bench_exit_code(const Bench *b);

/* ---- The soak (core/bench_soak.c) ---------------------------------------------------- */

/* One sample of a soak, over the interval since the one before. */
typedef struct BenchSoakSample {
    /* The 8-byte fields first, the two 4-byte ones last: no padding between. */
    double seconds;          /* measured seconds when taken */
    Uint64 gpu_bytes;        /* the GPU ledger's live bytes */
    Uint64 gpu_created;      /* GPU objects made in the interval */
    Uint64 frames;           /* frames in the interval */
    Uint64 churn_frames;     /* ... that made any GPU object */
    Uint64 rss_bytes;        /* the process's resident memory (0 if unknown) */
    Sint64 heap_live;        /* heap blocks alive */
    double heap_per_frame;   /* heap allocations a frame, on average over the interval */
    double p50_ms, p99_ms;   /* the interval's frame times */
    Uint64 vram_bytes;       /* the card's VRAM in use, all programs (0 if unknown) */
    Uint32 gpu_objects;      /* the GPU ledger's live objects */
    Uint32 heap_max;         /* heap allocations in the interval's worst frame */
} BenchSoakSample;

typedef enum BenchSoakVerdict {
    BENCH_SOAK_TOO_SHORT,    /* fewer than two samples: nothing to compare (not a failure) */
    BENCH_SOAK_STABLE,
    BENCH_SOAK_GROWING,      /* GPU bytes or objects, RSS or heap blocks grew past their limits */
    BENCH_SOAK_CHURNING,     /* GPU objects made in more than 1 % of the steady frames */
} BenchSoakVerdict;

/* The soak's length from PERDIA_BENCH_SOAK, in seconds (minutes x 60; 0: no soak). */
double bench_soak_seconds(void);

/* The verdict on 'count' samples (the first is the baseline), and why, in
 * words, into 'why' ('size' bytes, always ended with a 0). Pure: the tests
 * check it. Growth is the least of the last third of the samples less the
 * first, against these limits: GPU 1 MB or 8 objects, RSS 32 MB, heap 1000
 * blocks. */
BenchSoakVerdict bench_soak_verdict(const BenchSoakSample *samples, int count, char *why, size_t size);
const char      *bench_soak_verdict_name(BenchSoakVerdict v);   /* "STABLE"...: a static string */

/* One sample's log line (without the "SOAK |" start) into 'out'. */
void bench_soak_format(const BenchSoakSample *s, char *out, size_t size);

/* Called by bench.c: starts the soak (clears the samples), and once a
 * measured frame, with the seconds measured so far (takes a sample when one
 * is due; on the 'last' frame the verdict, and the game quits). */
void bench_soak_start(struct App *app);
void bench_soak_frame(struct App *app, double measured_seconds, bool last);
/* The culling line, as above (empty when nothing culled was drawn). Example:
 *     culling, a frame: mesh copies 700, drawn 231 main, 402 shadow | ground blocks 412, drawn 130 main, 260 shadow */
void bench_format_cull(const BenchStats *s, char *out, size_t size);

/* PERDIA_BENCH_PARTS: the RENDERER_SKIP_* bit run 'part' (0 .. BENCH_PARTS - 1)
 * leaves out (0 for run 0, the whole frame), and what the report calls it. */
Uint32 bench_part_skip(int part);
const char *bench_part_name(int part);

/* The "where the time goes" line from a scene's runs ('ms': BENCH_PARTS
 * times a frame, run 0 the whole frame): each part's cost is the whole
 * frame less the run without it; culling's is what it saves (the run with
 * it off less the whole frame). 'gpu': the times are the GPU's own. Example:
 *     where the time goes (gpu ms a frame): whole 2.90 | shadow maps 0.80 | meshes 0.41 | ... | culling saves 0.52 */
void bench_format_parts(const double ms[BENCH_PARTS], bool gpu, char *out, size_t size);

/* The RENDERER_SKIP_* bits (render/renderer.h) named by a PERDIA_BENCH_SKIP
 * list such as "shadow,bloom" (NULL or empty: 0; unknown names are logged
 * and left out). */
Uint32 bench_parse_skip(const char *list);
