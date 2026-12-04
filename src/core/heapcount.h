/* =============================================================================
 * core/heapcount.h: counts the program's heap allocations
 *
 * THE RULE "NO MALLOC IN THE GAME LOOP" is easy to break without noticing:
 * one SDL_strdup in a function called every frame, one SDL_realloc growing a
 * list. This module makes it measurable. heapcount_install (the first thing
 * main does, before any other SDL call) hands SDL a set of memory functions
 * that call SDL's own originals and COUNT: every SDL_malloc, SDL_calloc,
 * SDL_realloc and SDL_free in the program (the engine's, the game's, SDL's
 * own, and stb's, which allocate through SDL). heapcount_frame_end closes a
 * frame (the main loop calls it): heapcount_last_frame then says how many
 * allocations that frame made. A steady game loop should make 0; the
 * benchmark and the soak run report it (core/bench.h).
 *
 * NOT COUNTED: plain malloc (libc's, the GPU driver's, the sanitizers'), so
 * the soak run also watches the process's resident memory.
 *
 * COST: one relaxed atomic add per allocation (atomic: the audio and loader
 * threads allocate too). It is installed in every build: the counts are
 * as cheap as the allocations are rare. Under ASan (Debug builds) the
 * originals are ASan's malloc and free, so both tools see every block.
 *
 * Example (from src/main.c and src/core/app.c):
 *     heapcount_install();          // first: before SDL allocates anything
 *     ...
 *     heapcount_frame_end();        // once a rendered frame, in app_run
 *     Uint32 n = heapcount_last_frame();
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* Hands SDL the counting memory functions. Call once, before any other SDL
 * call (SDL refuses a change once it has allocated: then nothing is counted
 * and heapcount_installed stays false). */
void heapcount_install(void);
bool heapcount_installed(void);

/* Since the start: allocations (malloc, calloc, and a realloc of NULL),
 * reallocations of a block, and frees (of a block: free(NULL) is not one). */
Uint64 heapcount_allocs(void);
Uint64 heapcount_reallocs(void);
Uint64 heapcount_frees(void);

/* Blocks alive now: allocations less frees. Grows only if something leaks
 * (or keeps a cache). */
Sint64 heapcount_live(void);

/* Closes a frame: the allocations and reallocations made since the last call
 * become heapcount_last_frame. */
void   heapcount_frame_end(void);
Uint32 heapcount_last_frame(void);

/* The process's resident memory in bytes (Linux: /proc/self/statm; macOS:
 * the Mach task_info call; 0 elsewhere or if unreadable). Not for every frame. */
Uint64 heapcount_rss_bytes(void);

/* The video memory in use on the GPU, in bytes, from the AMD (amdgpu) and
 * Intel (xe) drivers' /sys/class/drm/card<N>/device/mem_info_vram_used, the
 * largest over the cards; 0 if none is readable. It counts EVERY program's
 * use of the card (the desktop too): a cross-check, not the game's own. */
Uint64 heapcount_vram_used_bytes(void);
