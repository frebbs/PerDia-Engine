/* =============================================================================
 * ui/perf_overlay.h: the performance overlay (F12, or SETTINGS: PERFORMANCE)
 *
 * A small panel in the top-left corner, over everything, in every build:
 *   FPS, the frame's average and 99th-percentile time over the last second;
 *   the CPU's own time a frame (update + draw + submit, less the waits), the
 *   wait for a swapchain image and the pacer's sleep (core/pacing.h);
 *   the GPU's own time a frame, when PERDIA_PERF_GPU=1 asks for it (below);
 *   the cap and how it is kept (present mode, timer), the display's rate;
 *   the lit depth pass's vertices, mesh instances and lights, when one ran
 *   (RendererStats, render/renderer.h);
 *   two lines from the GPU ledger (render/gpu_ledger.h): the memory the
 *   live GPU objects asked for and its peak, then how many objects are
 *   alive and how many were created in the last frame (a steady game loop
 *   shows 0 there; perf_overlay_gpu_lines writes both);
 *   up to PERF_GAME_LINES lines of the game's own (the optional hook below);
 *   and a graph of the last PERF_GRAPH_FRAMES frame times, with 16.7 ms and
 *   the cap's period marked.
 *
 * COST: recording a frame is a few stores into a ring; the numbers and the
 * text are worked out twice a second, not every frame; drawing is the text
 * and one bar a frame through the 2D batch. Nothing is allocated: the
 * PerfOverlay is a plain struct inside the App.
 *
 * THE GAME'S LINES (optional hook, game/game_info.h):
 *     #define GAME_PERF_LINES my_perf_lines
 *     int my_perf_lines(const World *w, char lines[][PERF_LINE_LEN], int max);
 * writes up to 'max' lines ('lines' is the overlay's own array, BORROWED for
 * the call; each line at most PERF_LINE_LEN - 1 characters: snprintf cuts)
 * and returns how many; PERF_PANEL_CHARS characters fit the panel's width
 * (a longer line runs out of the panel). Called twice a second while the
 * overlay shows, never otherwise. The lines are drawn in the display face
 * (render/font.h): every printable ASCII character has a glyph, and lower
 * case is drawn as lower case.
 *
 * Environment: PERDIA_PERF=1 shows the overlay from the start (any build, a
 * snapshot run too: to look at it in a saved frame); PERDIA_PERF_LOG=1 also
 * writes the summary line and the ledger's long GPU memory line
 * (gpu_ledger_format) to the log once a second; PERDIA_PERF_GPU=1 times
 * the GPU: each frame waits for its GPU work to finish right after it is
 * submitted (a fence: render/renderer.h, RendererTiming, "serial"), because
 * SDL3's GPU API has no timestamp queries. CPU and GPU then no longer
 * overlap, so the fps is lower than in normal play: a measuring mode, not
 * the default. Without it the GPU line says it is not timed, and the
 * swapchain wait is the hint (a long wait: the GPU or the display is the
 * slower one).
 *
 * Example (from src/core/app.c):
 *     perf_overlay_record(&app->perf, f->frame_ms, cpu_ms, wait, app->pacer.wait_ms, app->renderer.timing.gpu_ms);
 *     ...
 *     if (app->perf.shown) perf_overlay_draw(&app->perf, &app->renderer, &app->pacer, &app->world);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/pacing.h"
#include "render/gpu_ledger.h"   /* GpuLedgerTotals: what perf_overlay_gpu_lines reads */
#include "render/renderer.h"
#include "game/world.h"   /* World: handed to the game's GAME_PERF_LINES */

/* The overlay's fixed sizes: its arrays are inside the PerfOverlay, so
 * these are known when the program is built. */
enum {
    PERF_HISTORY      = 1024,   /* frames kept: a second of them up to 1024 fps */
    PERF_GRAPH_FRAMES = 240,    /* frames drawn in the graph */
    PERF_LINE_LEN     = 96,     /* one line of text, with its '\0' (room to spare: see PERF_PANEL_CHARS) */
    PERF_PANEL_CHARS  = 46,     /* the characters of a line that fit the panel's width */
    PERF_GPU_LINES    = 3,      /* the GPU ledger's lines (perf_overlay_gpu_lines) */
    PERF_GAME_LINES   = 3,      /* lines a game may add */
    PERF_LINES        = 6 + PERF_GPU_LINES + PERF_GAME_LINES,   /* the engine's six at most, the ledger's, the game's */
};

/* One frame, as the App measured it (milliseconds). */
typedef struct PerfSample {
    float frame_ms;   /* start of the frame before to the start of this one */
    float cpu_ms;     /* update + draw + submit, less the swapchain wait */
    float wait_ms;    /* waiting for a swapchain image (the GPU or the display) */
    float pace_ms;    /* the pacer's sleep for the cap */
    float gpu_ms;     /* the GPU's time, submit to done (PERDIA_PERF_GPU); below 0: not measured */
} PerfSample;

/* What the last second came to. */
typedef struct PerfSummary {
    int   frames;     /* frames in the window (at most PERF_HISTORY) */
    float fps;
    float avg_ms, p99_ms, max_ms;
    float cpu_ms, wait_ms, pace_ms;   /* averages */
    float gpu_ms;     /* average of the frames whose GPU time was measured; -1: none was */
} PerfSummary;

/* The overlay's whole state: the settings read from the environment, the
 * ring of frames, the last summary and the text made from it. One lives
 * inside the App (it is about 22 KB, mostly the ring); it owns nothing
 * outside itself, so there is nothing to free. */
typedef struct PerfOverlay {
    bool        shown;        /* drawn this frame (the setting, F12, or PERDIA_PERF) */
    bool        forced;       /* PERDIA_PERF: shown whatever the setting says */
    bool        log;          /* PERDIA_PERF_LOG: the summary in the log every second */
    bool        gpu_timed;    /* PERDIA_PERF_GPU: the App times the GPU (serial fences) */
    PerfSample  ring[PERF_HISTORY];   /* a RING: 'head' is where the next one goes */
    int         head, count;
    double      since_summary_ms;     /* time since the numbers were last worked out */
    double      since_log_ms;
    bool        text_stale;           /* the summary changed: the lines are formatted again when drawn */
    PerfSummary summary;
    char        lines[PERF_LINES][PERF_LINE_LEN];
    int         line_count;
} PerfOverlay;

/* Starts an empty overlay (hidden unless PERDIA_PERF is set). */
void perf_overlay_init(PerfOverlay *p);

/* Records one frame; works the summary out again twice a second. 'gpu_ms'
 * below 0: the GPU was not timed this frame. */
void perf_overlay_record(PerfOverlay *p, double frame_ms, double cpu_ms, double wait_ms, double pace_ms, double gpu_ms);

/* The summary of the newest frames covering 'window_ms' (or all 'count'
 * of them if they cover less), from a ring of 'capacity' samples whose next
 * free place is 'head'. Pure (the tests call it). p99 is the frame time
 * that 99 % of those frames were at or under. */
PerfSummary perf_overlay_summarise(const PerfSample *ring, int capacity, int head, int count, double window_ms);

/* The panel's GPU lines from the ledger's numbers 't' (gpu_ledger_totals):
 * the memory alive and its peak ("GPU MEM 412.3 MB  PEAK 530.1 MB"), then
 * the objects alive and those created in the last frame ("GPU OBJECTS 63
 * CREATED LAST FRAME 0"), and when the budget (render/gpu_budget.h) refused
 * anything, a third: how many makes and their bytes ("GPU REFUSED 2  ASKED
 * 1.5 GB"). Writes at most 'max' lines (PERF_GPU_LINES has room for all)
 * into 'lines', the caller's array, and returns how many.
 * Each is at most PERF_PANEL_CHARS characters whatever the numbers: memory
 * is given in GB from 1024 MB up, and a count past 99999 is shown as 99999.
 * Pure (the tests call it). */
int perf_overlay_gpu_lines(const GpuLedgerTotals *t, char lines[][PERF_LINE_LEN], int max);

/* Draws the panel over everything drawn so far this frame (call it last,
 * after the screens and the toast). 'pacer' and 'world' are only read. */
void perf_overlay_draw(PerfOverlay *p, Renderer *r, const Pacer *pacer, const World *world);
