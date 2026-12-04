/* =============================================================================
 * core/heapcount.c: counts the program's heap allocations (see heapcount.h)
 * ============================================================================= */
#include "core/heapcount.h"

#include <stdatomic.h>   /* C11 atomics: counters several threads add to */
#include <stdio.h>       /* fopen, fgets: the /proc and /sys files */
#include <stdlib.h>      /* strtoull: their numbers, with where the reading stopped */
#ifdef __linux__
#include <unistd.h>      /* sysconf: the size of a memory page */
#elif defined(__APPLE__)
#include <mach/mach.h>   /* task_info: the resident size on macOS */
#endif

/* SDL's own memory functions, kept to be called by ours. */
static SDL_malloc_func  real_malloc;
static SDL_calloc_func  real_calloc;
static SDL_realloc_func real_realloc;
static SDL_free_func    real_free;
static bool             installed;

/* 'atomic_uint_fast64_t': a counter whose additions from two threads at
 * once never lose one. 'relaxed' order: only the count matters, not what
 * other memory the adding thread wrote before. */
static atomic_uint_fast64_t n_allocs, n_reallocs, n_frees;
static uint_fast64_t        frame_start;   /* allocs + reallocs at the last frame_end (main thread only) */
static Uint32               last_frame;

static void *SDLCALL count_malloc(size_t size)
{
    atomic_fetch_add_explicit(&n_allocs, 1, memory_order_relaxed);
    return real_malloc(size);
}

static void *SDLCALL count_calloc(size_t count, size_t size)
{
    atomic_fetch_add_explicit(&n_allocs, 1, memory_order_relaxed);
    return real_calloc(count, size);
}

static void *SDLCALL count_realloc(void *block, size_t size)
{
    atomic_fetch_add_explicit(block == NULL ? &n_allocs : &n_reallocs, 1, memory_order_relaxed);
    return real_realloc(block, size);
}

static void SDLCALL count_free(void *block)
{
    if (block != NULL) atomic_fetch_add_explicit(&n_frees, 1, memory_order_relaxed);
    real_free(block);
}

void heapcount_install(void)
{
    if (installed) return;
    SDL_GetOriginalMemoryFunctions(&real_malloc, &real_calloc, &real_realloc, &real_free);
    installed = SDL_SetMemoryFunctions(count_malloc, count_calloc, count_realloc, count_free);
}

bool heapcount_installed(void)
{
    return installed;
}

Uint64 heapcount_allocs(void)
{
    return (Uint64)atomic_load_explicit(&n_allocs, memory_order_relaxed);
}

Uint64 heapcount_reallocs(void)
{
    return (Uint64)atomic_load_explicit(&n_reallocs, memory_order_relaxed);
}

Uint64 heapcount_frees(void)
{
    return (Uint64)atomic_load_explicit(&n_frees, memory_order_relaxed);
}

Sint64 heapcount_live(void)
{
    return (Sint64)heapcount_allocs() - (Sint64)heapcount_frees();
}

void heapcount_frame_end(void)
{
    const uint_fast64_t now = (uint_fast64_t)(heapcount_allocs() + heapcount_reallocs());
    last_frame = (Uint32)SDL_min(now - frame_start, (uint_fast64_t)SDL_MAX_UINT32);
    frame_start = now;
}

Uint32 heapcount_last_frame(void)
{
    return last_frame;
}

Uint64 heapcount_rss_bytes(void)
{
#ifdef __linux__
    /* statm: sizes in pages; the second number is the resident set. */
    FILE *f = fopen("/proc/self/statm", "r");
    if (f == NULL) return 0;
    char line[128];
    const bool read = fgets(line, sizeof line, f) != NULL;
    (void)fclose(f);
    if (!read) return 0;
    /* strtoull says where it stopped: 'end' moving on means a number was read. */
    char *end = NULL;
    (void)strtoull(line, &end, 10);                          /* the total size: skipped */
    const char *second = end;
    const unsigned long long resident = strtoull(second, &end, 10);
    const long page = sysconf(_SC_PAGESIZE);
    return end != second && page > 0 ? (Uint64)resident * (Uint64)page : 0;
#elif defined(__APPLE__)
    /* macOS: the Mach kernel reports the task's resident size in bytes.
     * 'count' says how many 32-bit words 'info' holds, in and out. */
    struct mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) return 0;
    return (Uint64)info.resident_size;
#else
    return 0;
#endif
}

Uint64 heapcount_vram_used_bytes(void)
{
    Uint64 best = 0;
#ifdef __linux__
    for (int card = 0; card < 8; card++) {
        char path[96];
        SDL_snprintf(path, sizeof path, "/sys/class/drm/card%d/device/mem_info_vram_used", card);
        FILE *f = fopen(path, "r");
        if (f == NULL) continue;
        char line[64];
        if (fgets(line, sizeof line, f) != NULL) {
            char *end = NULL;
            const unsigned long long used = strtoull(line, &end, 10);
            if (end != line) best = SDL_max(best, (Uint64)used);
        }
        (void)fclose(f);
    }
#endif
    return best;
}
