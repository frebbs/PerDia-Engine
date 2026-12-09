/* =============================================================================
 * render/gpu_budget.h: a ceiling on the GPU memory a program may ask for
 *
 * WHY. Video memory is shared by every program on the machine, the desktop's
 * own compositor among them. A program that fills it does not just fail: the
 * driver moves memory out to system RAM, the desktop cannot find room for its
 * own pictures, and the whole session can be lost. A slider that asks for a
 * grid of 1024^3 cells, or a leak left running, is enough. So every buffer,
 * texture and transfer buffer the GPU ledger's wrappers make
 * (render/gpu_ledger.h: gpu_create_buffer, _texture, _transfer) is first
 * weighed here, BEFORE SDL is asked; one that does not fit is REFUSED: the
 * wrapper returns NULL as if the GPU had said no, SDL is never called, and
 * the ledger counts the refusal (gpu_ledger_refused).
 *
 * TWO LIMITS. A request of 'bytes' is refused when
 *   (a) THE PROGRAM'S BUDGET would be passed: the ledger's live bytes (all
 *       this program's GPU objects) + bytes > the budget. The budget is
 *       min(GPU_BUDGET_PROGRAM_MAX_MB, GPU_BUDGET_PROGRAM_PERCENT % of the
 *       card's memory), or GPU_BUDGET_PROGRAM_MAX_MB when the card's size is
 *       not known; the environment variable PERDIA_GPU_BUDGET_MB, a whole
 *       number of megabytes, replaces it (a small one makes refusals happen
 *       on purpose, to test a program's handling of them); or
 *   (b) THE CARD would be left with less than the RESERVE free: the card's
 *       memory in use (every program's) + bytes > its total - the reserve.
 *       The reserve is GPU_BUDGET_RESERVE_MB, but at most a quarter of the
 *       card (so a small card is not refused everything).
 * The card's numbers come from the Linux kernel's driver files
 * (/sys/class/drm/card<N>/device/mem_info_vram_total and _used, written by
 * amdgpu and xe; the card with the most memory is taken). Reading them costs
 * a system call, so they are read at most every GPU_BUDGET_CARD_EVERY_MS;
 * between readings the bytes this program made since are added to the "in
 * use" number, so a burst of allocations is not judged on stale numbers.
 * Where the files do not exist (another driver, macOS) only (a) applies.
 *
 * WHAT A REFUSAL IS NOT: a crash. Every caller of the wrappers handles a
 * NULL already (the GPU may refuse for its own reasons): it skips a pass,
 * keeps the CPU's answer, or shows nothing. The first refusal of each tag is
 * logged with the numbers that decided it; the later ones are only counted.
 *
 * PURE DECISION. gpu_budget_decide and gpu_budget_program_limit take every
 * number as an argument and touch nothing: the tests call them headless
 * with made-up cards, as they call the ledger's core.
 *
 * Example (from tests/test_perf.c):
 *     const GpuBudgetNumbers n = { .program_bytes = 900 * MB, .program_limit = 1024 * MB,
 *                                  .card_known = true, .card_total = 20480 * MB, .card_used = 4096 * MB,
 *                                  .reserve = 2560 * MB };
 *     CHECK(gpu_budget_decide(&n, 100 * MB) == GPU_BUDGET_OK);
 *     CHECK(gpu_budget_decide(&n, 200 * MB) == GPU_BUDGET_OVER_PROGRAM);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>

/* The defaults. Decided 2026-12-08, after a program filled a 20 GB card: a
 * watchdog outside the engine stops a program when less than 1.5 GB is free,
 * so the reserve is above that and the engine refuses first. */
enum {
    GPU_BUDGET_PROGRAM_MAX_MB  = 8192,   /* a program's budget at most: 8 GB */
    GPU_BUDGET_PROGRAM_PERCENT = 45,     /* ... and at most this share of the card */
    GPU_BUDGET_RESERVE_MB      = 2560,   /* what is always left free on the card: 2.5 GB */
    GPU_BUDGET_CARD_EVERY_MS   = 100,    /* the card's files are read at most this often */
};

/* What gpu_budget_decide says about one request. */
typedef enum GpuBudgetVerdict {
    GPU_BUDGET_OK,             /* it fits */
    GPU_BUDGET_OVER_PROGRAM,   /* it would pass the program's budget: (a) above */
    GPU_BUDGET_OVER_CARD,      /* it would leave the card less than the reserve: (b) above */
} GpuBudgetVerdict;

/* Every number a decision reads, in bytes. A plain value: the live numbers
 * come from gpu_budget_numbers, a test makes its own. */
typedef struct GpuBudgetNumbers {
    Uint64 program_bytes;   /* this program's live GPU bytes (the ledger's) */
    Uint64 program_limit;   /* its budget */
    bool   card_known;      /* the card's numbers were read (false: only the budget applies) */
    Uint64 card_total;      /* the card's memory */
    Uint64 card_used;       /* in use on it, by every program (with this one's since the last reading) */
    Uint64 reserve;         /* to be left free (gpu_budget_reserve) */
} GpuBudgetNumbers;

/* The verdict on a request of 'bytes' given the numbers 'n'. Never
 * overflows, whatever the numbers (a request of SDL_MAX_UINT64 is refused).
 * A request of 0 bytes always fits. Pure. */
GpuBudgetVerdict gpu_budget_decide(const GpuBudgetNumbers *n, Uint64 bytes);

/* The program's budget in bytes: 'env_mb' (the text of PERDIA_GPU_BUDGET_MB,
 * or NULL) when it is a whole number of megabytes above 0, else
 * min(GPU_BUDGET_PROGRAM_MAX_MB, GPU_BUDGET_PROGRAM_PERCENT % of
 * 'card_total'), or GPU_BUDGET_PROGRAM_MAX_MB when 'card_total' is 0 (not
 * known). Text that is not such a number is ignored. Pure. */
Uint64 gpu_budget_program_limit(Uint64 card_total, const char *env_mb);

/* The reserve for a card of 'card_total' bytes: GPU_BUDGET_RESERVE_MB, at
 * most a quarter of the card. Pure. */
Uint64 gpu_budget_reserve(Uint64 card_total);

/* A verdict's name for a log ("fits", "over the program's budget", "over
 * the card's reserve"): a static string. */
const char *gpu_budget_verdict_name(GpuBudgetVerdict v);

/* ---- The live budget (the ledger's wrappers call it) -------------------------- */

/* Weighs a request of 'bytes' for an object tagged 'tag' (the ledger's tag)
 * against the live numbers. True: go ahead. False: refused; the ledger has
 * counted it (gpu_ledger_note_refused) and the first refusal of the tag was
 * logged. Safe from any thread. */
bool gpu_budget_allow(const char *tag, Uint64 bytes);

/* The live numbers now, into '*out' (the card read again if its reading is
 * older than GPU_BUDGET_CARD_EVERY_MS). For a host's settings page, a log. */
void gpu_budget_numbers(GpuBudgetNumbers *out);

/* Replaces the program's budget with 'bytes' (a lab, a test; a host that
 * knows better); 0 goes back to gpu_budget_program_limit's. */
void gpu_budget_set_program_limit(Uint64 bytes);
