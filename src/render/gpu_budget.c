/* =============================================================================
 * render/gpu_budget.c: a ceiling on the GPU memory a program may ask for
 * (see gpu_budget.h)
 *
 * The pure half (the decision, the budget, the reserve) takes its numbers as
 * arguments. The live half keeps one small cache of the card's numbers,
 * read from the kernel's files at most every GPU_BUDGET_CARD_EVERY_MS, in
 * static memory guarded by a spin lock (a texture may be made on the art
 * stream's thread while the main thread makes a buffer).
 * ============================================================================= */
#include "render/gpu_budget.h"

#include "render/gpu_ledger.h"   /* the program's live bytes; a refusal counted */

#include <stdio.h>    /* fopen, fgets: the kernel's files */
#include <stdlib.h>   /* strtoull */

static const Uint64 MB = 1024u * 1024u;

/* ---- Pure ------------------------------------------------------------------------ */

GpuBudgetVerdict gpu_budget_decide(const GpuBudgetNumbers *n, Uint64 bytes)
{
    if (bytes == 0) return GPU_BUDGET_OK;
    /* "have + bytes > limit" written as "bytes > limit - have", with
     * "have >= limit" first: no sum, so no sum can wrap round past
     * SDL_MAX_UINT64 and look small. */
    if (n->program_bytes >= n->program_limit || bytes > n->program_limit - n->program_bytes) return GPU_BUDGET_OVER_PROGRAM;
    if (n->card_known) {
        if (n->card_total <= n->reserve) return GPU_BUDGET_OVER_CARD;
        const Uint64 usable = n->card_total - n->reserve;   /* what every program together may use */
        if (n->card_used >= usable || bytes > usable - n->card_used) return GPU_BUDGET_OVER_CARD;
    }
    return GPU_BUDGET_OK;
}

Uint64 gpu_budget_program_limit(Uint64 card_total, const char *env_mb)
{
    if (env_mb != NULL && env_mb[0] >= '0' && env_mb[0] <= '9') {
        char *end = NULL;
        const unsigned long long mb = strtoull(env_mb, &end, 10);
        /* A whole number and nothing after it; at most 2^40 MB, so
         * mb * MB stays inside a Uint64 (2^60 bytes). */
        if (end != NULL && *end == '\0' && mb > 0 && mb <= (1ull << 40)) return (Uint64)mb * MB;
    }
    const Uint64 most = (Uint64)GPU_BUDGET_PROGRAM_MAX_MB * MB;
    if (card_total == 0) return most;
    return SDL_min(most, card_total / 100 * GPU_BUDGET_PROGRAM_PERCENT);   /* divided first: no overflow */
}

Uint64 gpu_budget_reserve(Uint64 card_total)
{
    const Uint64 reserve = (Uint64)GPU_BUDGET_RESERVE_MB * MB;
    return card_total > 0 ? SDL_min(reserve, card_total / 4) : reserve;
}

const char *gpu_budget_verdict_name(GpuBudgetVerdict v)
{
    switch (v) {
    case GPU_BUDGET_OK:           return "fits";
    case GPU_BUDGET_OVER_PROGRAM: return "over the program's budget";
    case GPU_BUDGET_OVER_CARD:    return "over the card's reserve";
    }
    return "?";
}

/* ---- The card's numbers (Linux: amdgpu, xe) ---------------------------------------- */

/* One number from a kernel file; false if the file is missing or holds none. */
static bool read_number(const char *path, Uint64 *out)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) return false;
    char line[64];
    bool ok = false;
    if (fgets(line, sizeof line, f) != NULL) {
        char *end = NULL;
        const unsigned long long value = strtoull(line, &end, 10);
        ok = end != line;   /* 'end' moved: a number was read */
        if (ok) *out = (Uint64)value;
    }
    (void)fclose(f);
    return ok;
}

/* The card with the most memory (a machine with a built-in GPU and a
 * graphics card: the card), its total and its memory in use. False where
 * no driver writes the files. */
static bool read_card(Uint64 *total, Uint64 *used)
{
    bool found = false;
#ifdef __linux__
    for (int card = 0; card < 8; card++) {
        char path[96];
        Uint64 t = 0, u = 0;
        SDL_snprintf(path, sizeof path, "/sys/class/drm/card%d/device/mem_info_vram_total", card);
        if (!read_number(path, &t) || t == 0) continue;
        SDL_snprintf(path, sizeof path, "/sys/class/drm/card%d/device/mem_info_vram_used", card);
        if (!read_number(path, &u)) continue;
        if (!found || t > *total) {
            *total = t;
            *used = u;
            found = true;
        }
    }
#else
    (void)total;
    (void)used;
    (void)read_number;   /* used on Linux only */
#endif
    return found;
}

/* ---- The live budget --------------------------------------------------------------- */

/* The cache. 'static': zeroed before main(), so 'read_once' starts false. */
static struct {
    bool   read_once;         /* the card has been looked for at least once */
    Uint64 read_at_ms;        /* when (SDL_GetTicks) */
    bool   card_known;
    Uint64 card_total, card_used;
    Uint64 program_at_read;   /* the ledger's live bytes at that reading */
    Uint64 env_limit;         /* gpu_budget_program_limit at that reading (the environment read then) */
    Uint64 set_limit;         /* gpu_budget_set_program_limit's; 0: none */
} g_cache;
static SDL_SpinLock g_cache_lock;

void gpu_budget_numbers(GpuBudgetNumbers *out)
{
    const Uint64 now = SDL_GetTicks();
    SDL_LockSpinlock(&g_cache_lock);
    const bool stale = !g_cache.read_once || now - g_cache.read_at_ms >= GPU_BUDGET_CARD_EVERY_MS;
    SDL_UnlockSpinlock(&g_cache_lock);
    if (stale) {
        /* The files are read outside the lock (a spin lock is for a few
         * instructions, not a system call). Two threads may both read: the
         * later one's numbers stay, both right. */
        Uint64 total = 0, used = 0;
        const bool known = read_card(&total, &used);
        const Uint64 limit = gpu_budget_program_limit(known ? total : 0, SDL_getenv("PERDIA_GPU_BUDGET_MB"));
        const Uint64 program = gpu_ledger_live_bytes();
        SDL_LockSpinlock(&g_cache_lock);
        g_cache.read_once = true;
        g_cache.read_at_ms = now;
        g_cache.card_known = known;
        g_cache.card_total = total;
        g_cache.card_used = used;
        g_cache.program_at_read = program;
        g_cache.env_limit = limit;
        SDL_UnlockSpinlock(&g_cache_lock);
    }
    const Uint64 program = gpu_ledger_live_bytes();
    SDL_LockSpinlock(&g_cache_lock);
    *out = (GpuBudgetNumbers){
        .program_bytes = program,
        .program_limit = g_cache.set_limit > 0 ? g_cache.set_limit : g_cache.env_limit,
        .card_known = g_cache.card_known,
        .card_total = g_cache.card_total,
        /* What this program made since the reading is not in the kernel's
         * number yet: added, so a burst of makes is weighed whole. (What it
         * released since is not taken off: the error is on the safe side.) */
        .card_used = g_cache.card_used + (program > g_cache.program_at_read ? program - g_cache.program_at_read : 0),
        .reserve = gpu_budget_reserve(g_cache.card_total),
    };
    SDL_UnlockSpinlock(&g_cache_lock);
}

void gpu_budget_set_program_limit(Uint64 bytes)
{
    SDL_LockSpinlock(&g_cache_lock);
    g_cache.set_limit = bytes;
    SDL_UnlockSpinlock(&g_cache_lock);
}

bool gpu_budget_allow(const char *tag, Uint64 bytes)
{
    if (bytes == 0) return true;
    GpuBudgetNumbers n;
    gpu_budget_numbers(&n);
    const GpuBudgetVerdict v = gpu_budget_decide(&n, bytes);
    if (v == GPU_BUDGET_OK) return true;
    /* What a caller's own log reads (SDL_GetError) after the NULL. */
    SDL_SetError("refused by the GPU budget (render/gpu_budget.h): %s", gpu_budget_verdict_name(v));
    /* Counted always, logged once a tag: a pass that asks again every
     * frame would otherwise fill the log. */
    if (gpu_ledger_note_refused(tag, bytes)) {
        const double mb = (double)MB;
        if (n.card_known) {
            SDL_Log("GPU BUDGET | %s refused (%s): %.1f MB asked; this program has %.1f MB of its %.1f MB; "
                    "the card has %.1f of %.1f MB in use, %.1f MB kept free",
                    tag != NULL ? tag : "untagged", gpu_budget_verdict_name(v), (double)bytes / mb,
                    (double)n.program_bytes / mb, (double)n.program_limit / mb, (double)n.card_used / mb,
                    (double)n.card_total / mb, (double)n.reserve / mb);
        } else {
            SDL_Log("GPU BUDGET | %s refused (%s): %.1f MB asked; this program has %.1f MB of its %.1f MB "
                    "(the card's memory is not known here)",
                    tag != NULL ? tag : "untagged", gpu_budget_verdict_name(v), (double)bytes / mb,
                    (double)n.program_bytes / mb, (double)n.program_limit / mb);
        }
    }
    return false;
}
