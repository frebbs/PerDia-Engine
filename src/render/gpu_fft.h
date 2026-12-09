/* =============================================================================
 * render/gpu_fft.h: the fast Fourier transform on the GPU, in compute shaders
 * (1D, 2D and 3D grids of complex floats, forward and inverse)
 *
 * WHAT IT IS FOR. A Fourier transform turns a grid of numbers into the waves
 * it is made of (core/fft.h says the maths and the conventions, which are the
 * same here). On a grid it turns smoothing, differentiating and solving
 * Poisson's equation into multiplying each wave by a number
 * (render/gpu_poisson.h: gravity on a particle mesh), and it is how a
 * spectrum is shown. This one runs where the grid already is, in a GPU
 * storage buffer: nothing goes to the CPU and back.
 *
 * THE DATA. One storage buffer of complex floats, each cell a vec2 (real,
 * imaginary: 8 bytes), x fastest: cell (x, y, z) is element x + nx * (y + ny * z).
 * Every side a power of two from 1 to FFT_MAX_SIDE (4096), at most
 * FFT_MAX_CELLS (2^27) cells: gpu_fft_size_ok. A 2D grid has nz 1, a line ny
 * and nz 1. The transform is IN PLACE: the buffer holds the spectrum after a
 * forward run and the field again after an inverse one (divided by the cell
 * count: forward then inverse gives the field back). gpu_fft_buffer makes a
 * buffer of the right size.
 *
 * HOW BIG A GRID FITS. A cell is 8 bytes: 128^3 is 16 MiB, 256^3 128 MiB,
 * 512^3 1 GiB. The cap, FFT_MAX_CELLS (2^27 cells, 512^3), is this engine's
 * choice (it keeps every index and byte count in 32 bits), not the GPU's.
 * The transform needs no second buffer; a Poisson solve with the pull needs
 * two (2 GiB at 512^3). What the GPU allows decides the rest: Vulkan
 * guarantees a storage buffer binding of only 128 MiB (maxStorageBufferRange:
 * 256^3 fits exactly), so a bigger grid needs a device that allows more
 * (RADV on AMD allows 4 GiB; most desktop drivers do), and memory for it
 * (gpu_fft_buffer returns NULL, logged, when the buffer cannot be made). A
 * 20 GB card has room for 512^3 with the pull and particles beside it.
 *
 * THE GPU IT NEEDS. Groups of 256 threads (Vulkan guarantees only 128 a
 * group: maxComputeWorkGroupInvocations; every desktop GPU and Metal allow
 * 1024). 8 KB of shared memory a group for lines of up to 1024, 32 KB for
 * lines of 2048 and 4096 (Vulkan guarantees 16 KB: maxComputeSharedMemorySize;
 * desktop GPUs have 32 to 64 KB). The 32 KB shader is optional: when the
 * GPU refuses it, gpu_fft_init still succeeds and gpu_fft_supports refuses
 * sides above 1024.
 *
 * REAL DATA. Put it in the real parts with the imaginary parts 0 (its
 * spectrum is then Hermitian: X[-k] = conj(X[k])), or run gpu_fft_run_real,
 * which reads every imaginary part as 0 whatever the buffer holds, or put two real fields in
 * one buffer, one in each part, and separate their spectra afterwards
 * (core/fft.h, REAL DATA): half the work for two. The inverse of a Hermitian
 * spectrum is real up to rounding: read the real parts.
 *
 * THE METHOD. Each axis is ONE dispatch (assets/shaders/engine_fft_lines.comp):
 * a group of 256 threads loads a few whole lines into its shared memory
 * (n * lines = 1024 complex floats, 8 KB; 4096, 32 KB, for lines longer than
 * 1024), transforms them there with log2 n stages of butterflies, two
 * stages at a time (radix 4; the load puts each element at its bit-reversed
 * place, which is what the in-place "decimation in time" needs, and costs
 * nothing in a copy that happens anyway), and writes them back. So
 * the grid is read and written once per axis, however long its lines: the
 * cost of a transform is about 3 reads and writes of the buffer for a 3D
 * grid. A Stockham pass per stage in the buffer would read and write it
 * log2 n times per axis instead (27 times for 512^3, not 3); with the whole
 * line in shared memory no reordering pass is needed, which is what
 * Stockham's ordering exists to avoid. Twiddles come from a table made in
 * doubles on the CPU (so a float's error is made once, not compounded).
 * The shader's header (assets/shaders/engine_fft_lines.glsl) has what was
 * measured to choose radix 4 and the two tiles.
 *
 * COST (measured on a Radeon RX 7900 XT under Vulkan; gpu_fft_time, the FFT
 * lab's ALT): a 3D transform forward and back, 128^3 about 0.4 ms, 256^3
 * about 2.3 ms, 512^3 about 22 ms: about 500 GB/s of the buffer read and
 * written, most of what the memory gives (each axis reads and writes all of
 * it once).
 *
 * ACCURACY: float. Against a double transform the largest error is about
 * 1e-7 times log2 of the cell count times the largest value (the lab's
 * check measures it on this GPU).
 *
 * WHEN IN THE FRAME. Like any compute work (render/gpu_compute.h): on a
 * command buffer, before anything that reads the result draws, never inside
 * a render pass. Each axis is a compute pass of its own, so it sees the
 * axis before. With no GPU the calls return false and record nothing.
 *
 * OWNERSHIP. A GpuFft owns its pipeline and its twiddle table, made by
 * gpu_fft_init and given back by gpu_fft_release before the device goes. The
 * data buffer is the CALLER's; a run borrows it.
 *
 * Example (from labs/game/lab_fft.c: a 256 x 256 field to its spectrum each
 * frame, with the transform its Poisson solver owns; a GpuFft of its own is
 * made with gpu_fft_init and given back with gpu_fft_release the same way):
 *     g.made = gpu_poisson_init(&g.poisson, gpu) && ...
 *              (g.field = gpu_fft_buffer(gpu, SIDE, SIDE, 1, "lab.fft")) != NULL && ...
 *     ...   // each frame: a shader writes the field into g.field, then
 *     (void)gpu_fft_run(&g.poisson.fft, cmd, g.field, SIDE, SIDE, 1, FFT_FORWARD);
 *     ...   // at the GPU's shutdown
 *     gpu_poisson_release(&g.poisson, g.gpu);
 *     gpu_release_buffer(g.gpu, g.field);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/fft.h"            /* FftDirection, FFT_MAX_SIDE, FFT_MAX_CELLS */
#include "render/gpu_compute.h"  /* GpuCompute */

/* The shaders' numbers (engine_fft_lines.glsl and the two .comp files hold
 * the same; tests/test_fft.c reads them there and compares): threads in a
 * group, and the complex floats in its
 * shared memory, its TILE: n * lines of a group. Lines of up to
 * GPU_FFT_TILE_SHORT use the short tile (more groups fit on the GPU at
 * once: faster), longer ones the long tile (a line of FFT_MAX_SIDE alone). */
enum {
    GPU_FFT_THREADS    = 256,
    GPU_FFT_TILE_SHORT = 1024,           /* engine_fft_lines.comp: 8 KB */
    GPU_FFT_TILE_LONG  = FFT_MAX_SIDE,   /* engine_fft_lines_long.comp: 32 KB */
};

/* The transform's GPU objects. Zero it, then gpu_fft_init. */
typedef struct GpuFft {
    GpuCompute     lines;      /* engine_fft_lines.comp: one axis of lines of up to GPU_FFT_TILE_SHORT; OWNED */
    GpuCompute     long_lines; /* engine_fft_lines_long.comp: longer lines; OWNED */
    SDL_GPUBuffer *twiddles;   /* OWNED: exp(-2 pi i k / FFT_MAX_SIDE), k < FFT_MAX_SIDE / 2, as vec2 */
} GpuFft;

/* One axis's dispatch: what the shader is told and how many groups run.
 * gpu_fft_plan_axis works it out; the tests check it. */
typedef struct GpuFftPass {
    Uint32 n, log2_n;                /* the line's length and its log2 */
    Uint32 stride, log2_stride;      /* cells between a line's neighbours: 1, nx or nx * ny */
    Uint32 lines, log2_lines;        /* lines in a group's tile (n * lines <= its tile) */
    bool   long_tile;                /* the long tile's shader (n above GPU_FFT_TILE_SHORT) */
    Uint32 groups_x, groups_y;       /* the dispatch: groups_x * groups_y * lines = all the lines */
    Uint32 inverse;                  /* 1 for the inverse */
    float  factor;                   /* 1 forward, 1 / n inverse */
} GpuFftPass;

/* True if an nx x ny x nz grid can be transformed at all (fft_size_ok). Pure. */
bool gpu_fft_size_ok(Uint32 nx, Uint32 ny, Uint32 nz);

/* True if 'f' (made) can transform an nx x ny x nz grid on its GPU: the size
 * is gpu_fft_size_ok, and a side above GPU_FFT_TILE_SHORT needs the long
 * tile's shader, which a GPU with less than 32 KB of shared memory a group
 * may not have made (see THE GPU IT NEEDS). Pure. */
bool gpu_fft_supports(const GpuFft *f, Uint32 nx, Uint32 ny, Uint32 nz);

/* What the shader's uniform block 'Pass' holds (std140: two uvec4, a vec4;
 * the same fields as engine_fft_lines.glsl's, which the tests read). */
typedef struct GpuFftUniforms {
    Uint32 shape[4];    /* n, log2 n, stride, lines in a tile */
    Uint32 more[4];     /* 1 for the inverse, groups along x, log2 stride, log2 lines */
    float  factor[4];   /* x: the factor on the way out; y: 1 to read each cell as real (its imaginary part 0) */
} GpuFftUniforms;

/* The uniforms of pass 'p'; 'real_input' for the first axis of a transform
 * of real data (gpu_fft_run_real). Pure: what gpu_fft_run pushes, and what
 * the tests' copy of the shader reads. */
void gpu_fft_uniforms(const GpuFftPass *p, bool real_input, GpuFftUniforms *out);

/* The twiddle table gpu_fft_init sends: exp(-2 pi i k / FFT_MAX_SIDE) for
 * k < FFT_MAX_SIDE / 2, as (real, imaginary) float pairs, made in doubles
 * and rounded once. Pure. */
void gpu_fft_twiddles(float table[FFT_MAX_SIDE]);

/* The bytes of a grid's buffer (8 a cell), or 0 for a size it refuses. Pure. */
Uint32 gpu_fft_bytes(Uint32 nx, Uint32 ny, Uint32 nz);

/* The dispatch of axis 'axis' (0 x, 1 y, 2 z) of a grid: false (and '*out'
 * zeroed) for an axis of one cell (nothing to do) or a size it refuses.
 * Pure. */
bool gpu_fft_plan_axis(Uint32 nx, Uint32 ny, Uint32 nz, int axis, FftDirection dir, GpuFftPass *out);

/* Zeroes '*out', loads the shaders (engine_fft_lines.comp.spv, and
 * engine_fft_lines_long.comp.spv if the GPU takes it: logged if not, and
 * then lines above GPU_FFT_TILE_SHORT are refused, gpu_fft_supports) and
 * uploads the twiddle table (waiting for the upload: call it at load time).
 * False (logged; nothing kept) if 'gpu' is NULL or anything else failed. */
bool gpu_fft_init(GpuFft *out, SDL_GPUDevice *gpu);

/* Releases what gpu_fft_init made and zeroes '*f'. Safe on a zeroed one. */
void gpu_fft_release(GpuFft *f, SDL_GPUDevice *gpu);

/* A storage buffer for an nx x ny x nz grid (gpu_fft_bytes of them), tagged
 * 'tag'; its contents start undefined. NULL (logged) for a size it refuses
 * or a GPU that refused. The CALLER OWNS it: gpu_release_buffer. */
SDL_GPUBuffer *gpu_fft_buffer(SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, const char *tag);

/* Records the transform of the grid in 'data' (BORROWED; at least
 * gpu_fft_bytes) on 'cmd', in place: one compute pass per axis longer than
 * 1. False and nothing recorded if 'cmd' is NULL (quietly), or (logged) if
 * 'data' is NULL or gpu_fft_supports refuses 'f' and the size: all that is
 * checked before the first pass. False after recording some passes only if
 * SDL refuses a pass (logged): cancel 'cmd' then, its work is half done. */
bool gpu_fft_run(const GpuFft *f, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz,
                 FftDirection dir);

/* The same, forward, for REAL data: each cell's imaginary part is read as 0
 * whatever the buffer holds there (a deposit that writes only .x, or a
 * buffer that held another field). */
bool gpu_fft_run_real(const GpuFft *f, SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer *data, Uint32 nx, Uint32 ny, Uint32 nz);

/* ---- Checking and timing it on this GPU (render/gpu_fft_check.c) ------------
 * Both WAIT for the GPU (render/gpu_compute.h, "WAITING FOR THE GPU"): for a
 * host's self-check at start-up, a lab, a measurement; never every frame. */

/* The error a float transform is allowed against the CPU's double one, per
 * stage: the limit is this times log2 of the cell count, relative to the
 * largest value. Float rounding is 6e-8 a step and a stage of butterflies
 * adds a few such steps; measured on a Radeon RX 7900 XT, a 64^3 transform
 * there and back is 7e-7 out (0.4e-7 a stage), well inside 2e-7 a stage. */
#define GPU_FFT_CHECK_EPS 2e-7

/* What gpu_fft_check measured. */
typedef struct GpuFftCheck {
    double forward_error;      /* the largest |GPU - CPU| of the forward transform, over the largest |CPU| */
    double round_trip_error;   /* the largest |inverse(forward(x)) - x| on the GPU, over the largest |x| */
    double limit;              /* GPU_FFT_CHECK_EPS * log2(cells) */
    bool   passed;             /* both errors within the limit */
} GpuFftCheck;

/* Transforms a "random" nx x ny x nz grid (from 'seed', values in -1..1) on
 * the GPU, forward and then back, and compares it with fft_cpu in doubles.
 * False ('*out' zeroed) if gpu_fft_supports refuses 'f' and the size, or (logged)
 * a buffer, the memory or the GPU failed: no verdict. True: '*out' has it. */
bool gpu_fft_check(const GpuFft *f, SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, Uint64 seed,
                   GpuFftCheck *out);

/* The milliseconds one forward and one inverse transform of an nx x ny x nz
 * grid take on this GPU, the mean of 'repeats' pairs in one command buffer
 * after one pair to warm up (wall time from the submit to the fence: the
 * GPU's work and the submit, not the recording of the commands). The buffer is made and released for the call, its contents
 * left undefined (the cost does not depend on them). -1 if gpu_fft_supports
 * refuses 'f' and the size, or the buffer could not be made (too big for the GPU). */
double gpu_fft_time(const GpuFft *f, SDL_GPUDevice *gpu, Uint32 nx, Uint32 ny, Uint32 nz, int repeats);
