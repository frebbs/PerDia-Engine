/* =============================================================================
 * game/lab_gpu_budget.c: the GPU BUDGET lab, GPU memory asked for in steps
 * until the budget says no
 *
 * What it shows: render/gpu_budget.h. Every half second the lab asks for
 * one more storage buffer of BLOCK_MB megabytes (render/gpu_compute.h), each
 * made through the GPU ledger's wrappers. The lab gives ITSELF a budget of
 * LAB_BUDGET_MB above what the rest of the program has, for its own asks
 * only (gpu_budget_set_program_limit around each make, put back at
 * once), so the ninth block is REFUSED long before the card is anywhere
 * near full: the wrapper returns NULL, SDL is never asked, the ledger counts
 * the refusal, and the lab simply stops asking and says so. Nothing
 * crashes: that is the point. FIRE gives every block back and starts again.
 * The card's own numbers (its memory in use and its total, from the
 * kernel's files where the driver writes them) and the reserve are shown
 * under the bars.
 *
 * The rules (start, update) only count ticks and restarts. The blocks are
 * DRAWING state (file-scope statics, made in the draw with a GPU, released
 * through lab_gpu_on_release). With no GPU (the tests' collecting renderer)
 * the draw shows the bars empty and a line saying so; the self-check runs
 * the budget's decision on the lab's own numbers instead.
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
#include "render/font.h"
#include "render/gpu_budget.h"
#include "render/gpu_compute.h"
#include "render/gpu_ledger.h"
#include "game/labs_gpu.h"

typedef struct LabGpuBudget {
    Uint32 generation;   /* rises at every start again: the draw gives its blocks back when it changes */
    Uint64 ticks;        /* ticks since the last start: the blocks asked for follow them */
    int    restarts;     /* how many times FIRE started again (the tests read it) */
} LabGpuBudget;

/* Starts the lab: no blocks asked for yet. */
static void lab_gpu_budget_start(LabGpuBudget *s, Uint64 seed);

/* One tick: counts; FIRE starts again. */
static void lab_gpu_budget_update(LabGpuBudget *s, const LabTick *t);

/* Asks for the blocks the ticks call for (with a GPU), then draws a bar a block and the numbers. */
static void lab_gpu_budget_draw(const LabGpuBudget *s, Renderer *r, float alpha, float time);

/* Taps FIRE every few seconds, after the refusal has been seen. */
static void lab_gpu_budget_bot(const LabGpuBudget *s, Input *in, Uint64 tick);

/* The lab's numbers: megabytes, ticks, screen units. */
enum {
    BLOCK_MB       = 8,                       /* one block's size */
    LAB_BUDGET_MB  = 64,                      /* the lab's own budget: 8 blocks fit, the ninth is refused */
    MAX_BLOCKS     = 12,                      /* bars on the screen (more than fit, so a refusal is always reached) */
    ASK_EVERY      = GAME_TICK_RATE / 2,      /* a new block every half second */
    BOT_FIRE_EVERY = GAME_TICK_RATE * 8,      /* the bot starts again every 8 s (after 12 asks have had their turn) */
};
static const float BAR_X0    = 330.0f;   /* the first bar's middle */
static const float BAR_STEP  = 115.0f;   /* from one bar to the next */
static const float BAR_W     = 90.0f;
static const float BAR_H     = 360.0f;
static const float BAR_Y     = 470.0f;   /* the bars' middle */
static const float TEXT_Y    = 730.0f;   /* the numbers' top */
static const float TEXT_SIZE = 24.0f;
static const float LINE_GAP  = 40.0f;
static const Color MADE      = { 0.3f, 0.85f, 1.0f, 1.0f };
static const Color REFUSED   = { 1.0f, 0.35f, 0.3f, 1.0f };
static const Color EMPTY     = { 0.15f, 0.2f, 0.3f, 1.0f };
static const Color TEXT      = { 0.55f, 0.7f, 0.85f, 1.0f };

static void lab_gpu_budget_start(LabGpuBudget *s, Uint64 seed)
{
    (void)seed;
    s->generation = 1;
}

static void lab_gpu_budget_update(LabGpuBudget *s, const LabTick *t)
{
    s->ticks++;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->generation++;
        s->ticks = 0;
        s->restarts++;
        lab_emit(t, EVT_LAB_CHANGED, s->restarts, BAR_X0);
    }
}

/* How many blocks the lab has asked for after 'ticks' ticks (at most MAX_BLOCKS). Pure. */
static int blocks_wanted(Uint64 ticks)
{
    return (int)SDL_min(ticks / ASK_EVERY + 1, (Uint64)MAX_BLOCKS);
}

/* ---- The GPU side: drawing state, not the lab's state ----------------------------
 * 'blocks[i]' for i < 'made' are OWNED; 'refused' is true once an ask was
 * refused (the lab asks no more until FIRE). */
static struct {
    SDL_GPUDevice *gpu;   /* BORROWED: the renderer's */
    bool           registered;
    SDL_GPUBuffer *blocks[MAX_BLOCKS];
    int            made, asked;
    bool           refused;
    Uint32         generation;
} g;

static void give_back(void)
{
    for (int i = 0; i < g.made; i++) gpu_release_buffer(g.gpu, g.blocks[i]);
    SDL_zeroa(g.blocks);
    g.made = g.asked = 0;
    g.refused = false;
}

static void release_gpu(void)
{
    if (g.gpu != NULL) give_back();
    SDL_zero(g);   /* registered = false: a new device registers again */
}

/* One block asked for, under the lab's own budget. The budget is set for
 * this one make and put back at once (0: the program's own again), so no
 * other make in the program is judged by it. */
static void ask(void)
{
    const Uint64 mb = 1024u * 1024u, own = (Uint64)g.made * BLOCK_MB * mb, live = gpu_ledger_live_bytes();
    const Uint64 others = live > own ? live - own : 0;   /* the rest of the program, whatever it made meanwhile */
    gpu_budget_set_program_limit(others + (Uint64)LAB_BUDGET_MB * mb);
    SDL_GPUBuffer *b = gpu_compute_buffer(g.gpu, (Uint32)BLOCK_MB * 1024u * 1024u, "lab.gpu_budget");
    gpu_budget_set_program_limit(0);
    g.asked++;
    if (b == NULL) {
        g.refused = true;   /* refused (or the GPU said no): ask no more */
        return;
    }
    g.blocks[g.made++] = b;
}

static void ask_blocks(const LabGpuBudget *s, SDL_GPUDevice *gpu)
{
    if (!g.registered) {
        g.gpu = gpu;
        g.registered = lab_gpu_on_release(release_gpu);
    }
    if (g.generation != s->generation) {
        give_back();
        g.generation = s->generation;
    }
    const int wanted = blocks_wanted(s->ticks);
    while (!g.refused && g.asked < wanted) ask();
}

static void lab_gpu_budget_draw(const LabGpuBudget *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    SDL_GPUDevice *gpu = renderer_gpu(r);
    const bool live = renderer_frame_commands(r) != NULL && gpu != NULL;
    if (live) ask_blocks(s, gpu);
    for (int i = 0; i < MAX_BLOCKS; i++) {
        const float x = BAR_X0 + BAR_STEP * (float)i;
        const bool made = live && i < g.made, refused = live && g.refused && i == g.made;
        renderer_rect(r, vec2(x, BAR_Y), BAR_W, BAR_H, made ? MADE : refused ? REFUSED : EMPTY);
    }
    char text[160];   /* snprintf never writes past 'sizeof text' bytes */
    if (!live) {
        font_draw_text(r, "NO GPU HERE: NOTHING IS ASKED FOR", vec2(960.0f, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    } else {
        snprintf(text, sizeof text, "%d BLOCKS OF %d MB MADE OF A BUDGET OF %d MB", g.made, BLOCK_MB, LAB_BUDGET_MB);
        font_draw_text(r, text, vec2(960.0f, TEXT_Y), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
        font_draw_text(r, g.refused ? "THE NEXT WAS REFUSED: NOTHING WAS MADE, NOTHING BROKE" : "ASKING FOR MORE...",
                       vec2(960.0f, TEXT_Y + 4.0f * LINE_GAP), TEXT_SIZE, FONT_ALIGN_CENTER, g.refused ? REFUSED : TEXT);
        GpuBudgetNumbers n;
        gpu_budget_numbers(&n);
        const double mb = 1024.0 * 1024.0;
        if (n.card_known) {
            snprintf(text, sizeof text, "THE CARD: %.0f OF %.0f MB IN USE, %.0f MB ALWAYS KEPT FREE", (double)n.card_used / mb,
                     (double)n.card_total / mb, (double)n.reserve / mb);
        } else {
            snprintf(text, sizeof text, "THE CARD'S MEMORY IS NOT KNOWN HERE: ONLY THE PROGRAM'S BUDGET APPLIES");
        }
        font_draw_text(r, text, vec2(960.0f, TEXT_Y + LINE_GAP), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
        snprintf(text, sizeof text, "THIS PROGRAM: %.0f MB OF ITS %.0f MB   REFUSED SO FAR: %u", (double)n.program_bytes / mb,
                 (double)n.program_limit / mb, (unsigned)gpu_ledger_refused(NULL));
        font_draw_text(r, text, vec2(960.0f, TEXT_Y + 2.0f * LINE_GAP), TEXT_SIZE, FONT_ALIGN_CENTER, TEXT);
    }
    font_draw_text(r, "FIRE: GIVE EVERY BLOCK BACK AND START AGAIN", vec2(960.0f, TEXT_Y + 3.0f * LINE_GAP), TEXT_SIZE,
                   FONT_ALIGN_CENTER, TEXT);
}

static void lab_gpu_budget_bot(const LabGpuBudget *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = tick % BOT_FIRE_EVERY == BOT_FIRE_EVERY - 1;   /* a one-tick tap */
}

/* The GPU BUDGET lab's own checks, run by its group's test with no GPU:
 * the rules (FIRE starts again, the asks follow the ticks), and the budget's
 * decision on the lab's numbers: from any base, eight blocks fit and the
 * ninth is refused. */
static void lab_gpu_budget_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("gpu_budget"), 1, LAB_TEST_TICKS);
    const LabGpuBudget *s = LAB_AS(LabGpuBudget, &run.state);
    const int fires = LAB_TEST_TICKS / BOT_FIRE_EVERY;
    CHECK(s->restarts == fires && s->generation == (Uint32)fires + 1 && s->ticks < (Uint64)BOT_FIRE_EVERY);
    CHECK(blocks_wanted(0) == 1 && blocks_wanted(ASK_EVERY * 100) == MAX_BLOCKS);
    const Uint64 mb = 1024u * 1024u;
    for (Uint64 base = 0; base <= 2048 * mb; base += 1024 * mb) {
        GpuBudgetNumbers n = { .program_bytes = base, .program_limit = base + LAB_BUDGET_MB * mb };
        int fit = 0;
        while (fit < MAX_BLOCKS && gpu_budget_decide(&n, BLOCK_MB * mb) == GPU_BUDGET_OK) {
            n.program_bytes += BLOCK_MB * mb;
            fit++;
        }
        CHECK(fit == LAB_BUDGET_MB / BLOCK_MB && fit < MAX_BLOCKS);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(gpu_budget, LabGpuBudget, "GPU BUDGET", "GPU MEMORY ASKED FOR IN STEPS UNTIL THE BUDGET SAYS NO", "lit",
           lab_gpu_budget_check);
