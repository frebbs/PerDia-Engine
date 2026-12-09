/* =============================================================================
 * render/gpu_ledger.h: an account of every GPU object the engine makes
 *
 * WHAT IT IS FOR. GPU memory is invisible: a buffer made every frame and
 * never released does not crash anything, it just eats video memory until
 * the driver gives up an hour later. So every GPU object the engine makes
 * (buffers, textures, transfer buffers, samplers, pipelines, compute
 * pipelines, shaders) is made
 * and released through the small wrappers below instead of SDL's own calls.
 * Each wrapper calls SDL and writes a line in the LEDGER: what kind of
 * object, how many bytes, and a short TAG saying whose it is ("depth3.mesh",
 * "terrain.height", "postfx.target"). From the ledger anyone can read:
 *   - what is alive now, by kind and by tag (count and bytes), and the peak;
 *   - what was created and released in the LAST FRAME (gpu_ledger_frame_end
 *     closes a frame; the main loop calls it): a steady game loop should
 *     create NOTHING, so a non-zero "created this frame" is CHURN, work and
 *     memory the driver has to find again every frame;
 *   - at shutdown, what is still alive: a LEAK (gpu_ledger_report_leaks).
 *     The engine checks this after the game's GAME_GPU_SHUTDOWN and its own
 *     releases; Debug builds and unattended runs (--check, PERDIA_BENCH,
 *     snapshots) then exit with GPU_LEDGER_EXIT_LEAK.
 *
 * THE BYTES are what the object asks for: a buffer's size, a texture's
 * texels over all its levels and layers times its samples (the driver may
 * round up and add a little). Samplers, pipelines (graphics and compute) and shaders count 0 bytes:
 * they are counted by number only.
 *
 * PURE ACCOUNTING, NO ALLOCATION. The ledger is a fixed table in static
 * memory: GPU_LEDGER_MAX_LIVE objects alive at once (a hash table from the
 * object's address to its line), GPU_LEDGER_MAX_TAGS tags. The core
 * (gpu_ledger_note_create / _release) never touches the GPU, so the tests
 * check it with made-up handles, headless. One ledger for the program (one
 * GPU device); a spin lock makes it safe from any thread.
 *
 * THE BUDGET. Before a buffer, a texture or a transfer buffer is asked of
 * SDL, its bytes are weighed against the program's budget and the card's
 * free memory (render/gpu_budget.h). One that does not fit is REFUSED: the
 * wrapper returns NULL and SDL is never called, as if the GPU had said no.
 * The ledger counts the refusals and their bytes, by tag
 * (GpuLedgerTotals.refused, gpu_ledger_refused), so a host can tell the
 * person what was not made.
 *
 * TAGS must be string literals (or other strings that live for the whole
 * program): the ledger keeps the pointer, not a copy.
 *
 * A GAME that makes GPU objects of its own (a pass of its own: see
 * GAME_GPU_SHUTDOWN) should make them through these wrappers too, with its
 * own tags, so they are counted and its leaks are caught.
 *
 * PAST THE TABLE. An object made while GPU_LEDGER_MAX_LIVE others are alive
 * has no line of its own: it is still counted (the totals, its kind, its
 * tag's 'created'), but its release cannot be matched to it. So its bytes
 * go into a pool for its kind, and a release the table does not know takes
 * the pool's average out again: the totals stay right to within that
 * average and return to exactly 0 when everything is released. Such an
 * object is in no tag's live numbers (GpuLedgerTotals.untracked says how
 * many there are).
 *
 * THE OVERLAY and the benchmark read it through gpu_ledger_totals, one
 * struct of numbers (ui/perf_overlay.h makes its two short lines from it);
 * gpu_ledger_format writes them as one long line for a log, such as
 *     gpu memory: 412.3 MB in 37 buffers / 21 textures / 5 transfer (12.0 MB), 4 samplers, 9 pipelines, 2 compute, 0 shaders (peak 530.1 MB) | created last frame 0
 *
 * Example (from src/render3d/depth3d_mesh.c, a mesh's buffer):
 *     m->buffer = gpu_create_buffer(d->gpu, &info, "depth3.mesh");
 *     ...
 *     gpu_release_buffer(m->gpu, m->buffer);   // safe on NULL
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL.h>

/* The fixed sizes of the ledger (static memory: about 400 KB of it, untouched pages cost nothing). */
enum {
    GPU_LEDGER_MAX_LIVE = 16384,   /* objects alive at once that can be told apart; more are counted, untagged */
    GPU_LEDGER_MAX_TAGS = 96,      /* different tags; past it, new tags share the last one ("other") */
    GPU_LEDGER_EXIT_LEAK = 3,      /* the program's exit code when a strict run ends with GPU objects alive */
    GPU_LEDGER_LINE_LEN = 352,     /* a char array this long holds gpu_ledger_format's line whatever the numbers */
};

/* The kinds of GPU object the ledger counts. */
typedef enum GpuKind {
    GPU_KIND_BUFFER,     /* vertex, index, storage buffers (GPU memory) */
    GPU_KIND_TEXTURE,    /* textures and render targets (GPU memory) */
    GPU_KIND_TRANSFER,   /* transfer buffers (memory the CPU and the GPU both see) */
    GPU_KIND_SAMPLER,    /* counted by number only */
    GPU_KIND_PIPELINE,   /* graphics pipelines, counted by number only */
    GPU_KIND_SHADER,     /* counted by number only (usually released as soon as a pipeline has them) */
    GPU_KIND_COMPUTE,    /* compute pipelines (render/gpu_compute.h), counted by number only */
    GPU_KIND_COUNT,
} GpuKind;

/* The whole ledger's numbers at one moment (gpu_ledger_totals). */
typedef struct GpuLedgerTotals {
    Uint32 live[GPU_KIND_COUNT];         /* objects alive now, by kind */
    Uint64 live_bytes[GPU_KIND_COUNT];   /* their bytes */
    Uint64 bytes;                        /* all kinds' bytes alive now */
    Uint64 peak_bytes;                   /* the most that was ever alive at once */
    Uint32 count;                        /* all objects alive now */
    Uint64 created, released;            /* objects since the start (or gpu_ledger_reset) */
    Uint32 frame_created, frame_released;   /* in the last finished frame (gpu_ledger_frame_end) */
    Uint64 frame_created_bytes;          /* the bytes made in that frame */
    Uint32 bad_releases;                 /* releases of something the ledger never saw made (or of another kind), and
                                            makes of an address already alive: each a missed wrapper somewhere */
    Uint32 untracked;                    /* alive but past GPU_LEDGER_MAX_LIVE (counted, not told apart: "PAST
                                            THE TABLE" at the top) */
    Uint32 refused;                      /* makes refused by the budget (render/gpu_budget.h), since the start */
    Uint64 refused_bytes;                /* the bytes they asked for */
} GpuLedgerTotals;

/* One tag's numbers (gpu_ledger_tag). An object past the table counts in
 * 'created' and 'frame_created' only: the tags' live numbers can add up to
 * less than the totals while GpuLedgerTotals.untracked is above 0. */
typedef struct GpuLedgerTag {
    const char *tag;            /* the string given at creation (borrowed: static) */
    Uint32 live;                /* objects of this tag alive now */
    Uint64 bytes, peak_bytes;   /* their bytes now, and the most at once */
    Uint64 created, released;   /* since the start */
    Uint32 frame_created;       /* in the last finished frame */
    Uint32 refused;             /* makes refused by the budget, since the start */
} GpuLedgerTag;

/* ---- The wrappers: SDL's create and release, written in the ledger -------------
 * Each create returns what SDL returned (NULL on failure, logged by the
 * caller as before; a failure is not written). A buffer, texture or transfer
 * buffer the budget refuses (render/gpu_budget.h) is NULL too, and SDL is
 * not called: every caller must handle NULL (skip the pass, keep the CPU's
 * answer, show nothing), never hand it on to SDL. Each release is safe on NULL
 * and does nothing then. 'tag': a string literal saying whose it is. */
SDL_GPUBuffer *gpu_create_buffer(SDL_GPUDevice *gpu, const SDL_GPUBufferCreateInfo *info, const char *tag);
void gpu_release_buffer(SDL_GPUDevice *gpu, SDL_GPUBuffer *buffer);
SDL_GPUTexture *gpu_create_texture(SDL_GPUDevice *gpu, const SDL_GPUTextureCreateInfo *info, const char *tag);
void gpu_release_texture(SDL_GPUDevice *gpu, SDL_GPUTexture *texture);
SDL_GPUTransferBuffer *gpu_create_transfer(SDL_GPUDevice *gpu, const SDL_GPUTransferBufferCreateInfo *info, const char *tag);
void gpu_release_transfer(SDL_GPUDevice *gpu, SDL_GPUTransferBuffer *transfer);
SDL_GPUSampler *gpu_create_sampler(SDL_GPUDevice *gpu, const SDL_GPUSamplerCreateInfo *info, const char *tag);
void gpu_release_sampler(SDL_GPUDevice *gpu, SDL_GPUSampler *sampler);
SDL_GPUGraphicsPipeline *gpu_create_pipeline(SDL_GPUDevice *gpu, const SDL_GPUGraphicsPipelineCreateInfo *info, const char *tag);
void gpu_release_pipeline(SDL_GPUDevice *gpu, SDL_GPUGraphicsPipeline *pipeline);
SDL_GPUComputePipeline *gpu_create_compute_pipeline(SDL_GPUDevice *gpu, const SDL_GPUComputePipelineCreateInfo *info, const char *tag);
void gpu_release_compute_pipeline(SDL_GPUDevice *gpu, SDL_GPUComputePipeline *pipeline);
SDL_GPUShader *gpu_create_shader(SDL_GPUDevice *gpu, const SDL_GPUShaderCreateInfo *info, const char *tag);
void gpu_release_shader(SDL_GPUDevice *gpu, SDL_GPUShader *shader);

/* ---- The core: pure accounting (no GPU; the tests call it directly) ----------- */

/* Writes that an object of 'kind' and 'bytes' was made, at address 'handle'
 * (never dereferenced: only its value is the key), owned by 'tag'. False if
 * 'handle' is NULL or already alive (the second note is counted in
 * bad_releases, logged, and ignored). */
bool gpu_ledger_note_create(GpuKind kind, const char *tag, Uint64 bytes, const void *handle);

/* Counts a make of 'bytes' for 'tag' that the budget refused (nothing was
 * made). True if it is the first refusal of that tag (the caller logs it
 * then, and only then). */
bool gpu_ledger_note_refused(const char *tag, Uint64 bytes);

/* Writes that 'handle' was released. True if it was a live object of this
 * kind in the table, or one of this kind past the table (then the kind's
 * pool gives up its average bytes: "PAST THE TABLE" at the top). False
 * (and counted in bad_releases, logged) if it is neither. */
bool gpu_ledger_note_release(GpuKind kind, const void *handle);

/* A texture's bytes from its create info: every level (each half the size,
 * at least 1) of every layer (or depth slice), times its samples. */
Uint64 gpu_ledger_texture_bytes(const SDL_GPUTextureCreateInfo *info);

/* Closes a frame: what was created and released since the last call becomes
 * "the last frame" (frame_created...), and the counting starts again. The
 * main loop calls it once a rendered frame. */
void gpu_ledger_frame_end(void);

/* Forgets everything (the tests; never while GPU objects are alive). */
void gpu_ledger_reset(void);

/* ---- Reading it ----------------------------------------------------------------- */

/* The whole ledger now, into '*out' (an OUT parameter). */
void gpu_ledger_totals(GpuLedgerTotals *out);

/* Live bytes and live objects of all kinds: the two numbers an overlay shows. */
Uint64 gpu_ledger_live_bytes(void);
Uint32 gpu_ledger_live_count(void);

/* The tags seen so far (in the order they were first used), and tag 'i'
 * into '*out'; false if 'i' is out of range. */
int  gpu_ledger_tag_count(void);
bool gpu_ledger_tag(int i, GpuLedgerTag *out);

/* The kind's name ("buffer", "texture"...): a static string. */
const char *gpu_kind_name(GpuKind kind);

/* One long line about GPU memory, every kind counted (see the top of this
 * file), into 'out' ('size' bytes, always ended with a 0; cut short if
 * 'size' is under GPU_LEDGER_LINE_LEN and the numbers are long). For a log:
 * it is about three times as wide as the performance overlay's panel. */
void gpu_ledger_format(char *out, size_t size);

/* How many makes the budget has refused since the start (0: none), and in
 * '*last_tag' (may be NULL) the tag of the latest one (NULL if none): what
 * a host names when it tells the person something was not made. */
Uint32 gpu_ledger_refused(const char **last_tag);

/* Logs every object still alive, by tag (count, bytes, kind), and the bad
 * releases; returns how many objects are alive (0: nothing leaked). The
 * engine calls it at shutdown just before it destroys the device. */
Uint32 gpu_ledger_report_leaks(void);

/* What gpu_ledger_report_leaks found the last time it ran (0 before). */
Uint32 gpu_ledger_leaked(void);
