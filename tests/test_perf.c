/* =============================================================================
 * tests/test_perf.c: the performance tools, with no window and no GPU
 *
 * The frame pacing's arithmetic (core/pacing.h: the plan, the deadline
 * schedule, the spin, the snap to whole ticks), the FRAME RATE, VSYNC and
 * PERFORMANCE settings through the save file (systems/save.h), the
 * performance overlay's summary and its GPU lines (ui/perf_overlay.h), the
 * GPU ledger (render/gpu_ledger.h: counting, churn, objects past its
 * table), the heap counter
 * (core/heapcount.h), the sort that never allocates (core/sort.h), the
 * staging buffer's sizes (render/gpu_staging.h), an array texture's upload
 * size (render/texture_array.h) and the benchmark's memory
 * line and soak verdicts (core/bench.h). Moved out of test_helpers.c, which
 * had reached its size limit.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/bench.h"
#include "core/hash.h"
#include "core/heapcount.h"
#include "core/pacing.h"
#include "core/sort.h"
#include "render/gpu_budget.h"
#include "render/gpu_ledger.h"
#include "render/gpu_staging.h"
#include "render/texture_array.h"
#include "render/vecfont.h"
#include "systems/save.h"
#include "ui/perf_overlay.h"

/* The deadline schedule (core/pacing.h): early frames sleep to the next
 * deadline, which is always the last one plus the period (no drift); a
 * frame a little late keeps the schedule, one more than a period late starts
 * it again from now; no period, or the first frame, starts at once. */
static void test_pacing_schedule(void)
{
    const Uint64 ms = 1000000, period = 16666667;   /* 60 a second, in ns */
    PaceStep s = pacing_step(5 * ms, 0, period);     /* the first frame */
    CHECK(s.sleep_ns == 0 && s.deadline_ns == 5 * ms && !s.resynced);
    s = pacing_step(10 * ms, 5 * ms, period);        /* 5 ms of work: sleep the rest */
    CHECK(s.sleep_ns == 5 * ms + period - 10 * ms && s.deadline_ns == 5 * ms + period);
    /* A hundred frames of uneven work land exactly on the schedule. */
    Uint64 deadline = 1000 * ms;
    for (int i = 0; i < 100; i++) {
        const Uint64 now = deadline + (Uint64)(i % 7) * ms;   /* 0 .. 6 ms of work after the last start */
        s = pacing_step(now, deadline, period);
        CHECK(s.deadline_ns == deadline + period && now + s.sleep_ns == s.deadline_ns);
        deadline = s.deadline_ns;
    }
    CHECK(deadline == 1000 * ms + 100 * period);
    /* 3 ms late: no sleep, but the deadline stays on the schedule. */
    s = pacing_step(deadline + period + 3 * ms, deadline, period);
    CHECK(s.sleep_ns == 0 && s.deadline_ns == deadline + period && !s.resynced);
    /* Two periods late (a window drag): start again from now. */
    s = pacing_step(deadline + 3 * period, deadline, period);
    CHECK(s.sleep_ns == 0 && s.deadline_ns == deadline + 3 * period && s.resynced);
    s = pacing_step(deadline + ms, deadline, 0);     /* no timer */
    CHECK(s.sleep_ns == 0 && s.deadline_ns == deadline + ms);
    /* The spin before a deadline: twice the OS sleep's lateness and 50 us, within its limits. */
    CHECK(pacing_spin_margin(60000) == 170000 && pacing_spin_margin(0) == PACE_SPIN_MIN_NS);
    CHECK(pacing_spin_margin(10 * ms) == PACE_SPIN_MAX_NS);
    /* A real sleep of 2 ms lands on its deadline (never before it). */
    const Uint64 due = SDL_GetTicksNS() + 2 * ms;
    (void)pacing_sleep_until(due, pacing_spin_margin(PACE_LATE_START_NS));
    CHECK(SDL_GetTicksNS() >= due);
}

/* The plan: which present mode and which timer for each cap, display and
 * window state; the snap that keeps one tick a frame. */
static void test_pacing_plan(void)
{
    const Uint64 p60 = SDL_NS_PER_SECOND / 60;
    PaceInput in = { .cap = PACE_CAP_60, .vsync = true, .refresh_hz = 144.0f, .unfocused_hz = 30, .hidden_hz = 10,
                     .mailbox_ok = true, .immediate_ok = true };
    PacePlan p = pacing_plan(&in);   /* 60 on 144 Hz: MAILBOX and the timer */
    CHECK(p.present == SDL_GPU_PRESENTMODE_MAILBOX && p.period_ns == p60 && p.draw && p.target_hz == 60.0f && !p.backstop);
    in.mailbox_ok = false;           /* no MAILBOX: VSYNC and the timer */
    p = pacing_plan(&in);
    CHECK(p.present == SDL_GPU_PRESENTMODE_VSYNC && p.period_ns == p60);
    in.refresh_hz = 59.95f;          /* at the refresh: vsync alone */
    p = pacing_plan(&in);
    CHECK(p.present == SDL_GPU_PRESENTMODE_VSYNC && p.backstop && SDL_fabs(p.snap_seconds - 1.0 / 59.95) < 1e-6);
    CHECK(p.period_ns < SDL_NS_PER_SECOND * 100 / 5995 && p.period_ns > SDL_NS_PER_SECOND * 100 / 6300);   /* the backstop: a little faster */
    in.cap = PACE_CAP_DISPLAY;  in.refresh_hz = 144.0f;
    p = pacing_plan(&in);
    CHECK(p.present == SDL_GPU_PRESENTMODE_VSYNC && p.backstop && p.target_hz == 144.0f);
    in.refresh_hz = 0.0f;            /* the display does not say: 60 is assumed */
    CHECK(pacing_plan(&in).target_hz == 60.0f);
    in.refresh_hz = 144.0f;  in.mailbox_ok = true;  in.cap = PACE_CAP_UNLIMITED;
    p = pacing_plan(&in);            /* unlimited with vsync: MAILBOX, no timer, no snap */
    CHECK(p.present == SDL_GPU_PRESENTMODE_MAILBOX && p.period_ns == 0 && p.snap_seconds == 0.0);
    in.vsync = false;                /* vsync off: IMMEDIATE */
    CHECK(pacing_plan(&in).present == SDL_GPU_PRESENTMODE_IMMEDIATE);
    in.cap = PACE_CAP_240;  in.immediate_ok = false;
    p = pacing_plan(&in);            /* over the refresh, vsync off: MAILBOX and the timer */
    CHECK(p.present == SDL_GPU_PRESENTMODE_MAILBOX && p.period_ns == SDL_NS_PER_SECOND / 240);
    in.unfocused = true;             /* unfocused: the lower cap */
    CHECK(pacing_plan(&in).period_ns == SDL_NS_PER_SECOND / 30);
    in.hidden = true;                /* hidden: no drawing, ten wakes a second */
    p = pacing_plan(&in);
    CHECK(!p.draw && p.period_ns == SDL_NS_PER_SECOND / 10 && p.snap_seconds == 0.0 && !p.backstop);
    CHECK(pacing_cap_hz(PACE_CAP_144) == 144 && pacing_cap_hz(PACE_CAP_UNLIMITED) == 0 && pacing_cap_hz(99) == 0);
    CHECK(SDL_strcmp(pacing_cap_word(PACE_CAP_DEFAULT), "60") == 0 && SDL_strcmp(pacing_cap_word(-1), "?") == 0);

    /* The snap: near 1/60 is 1/60 exactly, near 1/30 two ticks; a 59.95 Hz
     * display counts as one tick; 144 is left alone unless near its own. */
    const double tick = 1.0 / 60.0;
    CHECK(pacing_snap(0.0168, 1.0 / 60.0, tick) == tick);
    CHECK(pacing_snap(0.0331, 1.0 / 30.0, tick) == 2.0 * tick);
    CHECK(pacing_snap(0.01668, 1.0 / 59.95, tick) == tick);
    CHECK(pacing_snap(0.0335, 1.0 / 60.0, tick) == 2.0 * tick);   /* a refresh missed: two */
    CHECK(pacing_snap(0.0069, 1.0 / 144.0, tick) == 1.0 / 144.0);
    CHECK(pacing_snap(0.0120, 1.0 / 144.0, tick) == 0.0120);      /* between: as measured */
    CHECK(pacing_snap(0.0083, 1.0 / 120.0, tick) == tick / 2.0);
    CHECK(pacing_snap(0.0123, 0.0, tick) == 0.0123);              /* no nominal length */
    /* A 30 cap gives exactly two ticks a frame, frame after frame. */
    double acc = 0.0;
    int ticks = 0;
    for (int f = 0; f < 300; f++) {
        acc += pacing_snap(f % 2 ? 0.0329 : 0.0338, 1.0 / 30.0, tick);
        int n = 0;
        while (acc >= tick) { acc -= tick; n++; }
        ticks += n;
        CHECK(n == 2);
    }
    CHECK(ticks == 600);
}

/* The FRAME RATE, VSYNC and PERFORMANCE settings: 60, on and off for a new
 * player; through the save text and back; out-of-range numbers clamped. */
static void test_pacing_settings(void)
{
    static SaveData a, b;   /* static: a SaveData holds every binding (a few KB) */
    save_defaults(&a);
    CHECK(a.settings.frame_cap == PACE_CAP_60 && a.settings.vsync && !a.settings.show_perf);
    a.settings.frame_cap = PACE_CAP_144;
    a.settings.vsync = false;
    a.settings.show_perf = true;
    static char text[SAVE_TEXT_MAX];
    CHECK(save_format(&a, text, sizeof text) > 0);
    CHECK(SDL_strstr(text, "frame_cap = 6\n") != NULL && SDL_strstr(text, "vsync = 0\n") != NULL);
    save_defaults(&b);
    save_parse(&b, text);
    CHECK(b.settings.frame_cap == PACE_CAP_144 && !b.settings.vsync && b.settings.show_perf);
    save_parse(&b, "frame_cap = 99\n");
    CHECK(b.settings.frame_cap == PACE_CAP_UNLIMITED);
    save_parse(&b, "frame_cap = -4\n");
    CHECK(b.settings.frame_cap == PACE_CAP_DISPLAY);
}

/* The overlay's summary: the frames of the last second, their average and
 * p99, from a ring that has wrapped. */
static void test_perf_summary(void)
{
    static PerfSample ring[PERF_HISTORY];
    int head = 0, count = 0;
    for (int i = 0; i < 1500; i++) {   /* more than the ring holds: it wraps */
        ring[head] = (PerfSample){ .frame_ms = (i % 100 == 0) ? 40.0f : 10.0f, .cpu_ms = 2.0f, .wait_ms = 1.0f, .pace_ms = 5.0f };
        head = (head + 1) % PERF_HISTORY;
        count = SDL_min(count + 1, (int)PERF_HISTORY);
    }
    const PerfSummary s = perf_overlay_summarise(ring, PERF_HISTORY, head, count, 1000.0);
    /* Newest first: 99 frames of 10 ms, then the 40 ms one (frame 1400)
     * passes the second: 100 frames, one slow, so the p99 (the second
     * slowest of 100) is 10 ms and the max 40. */
    CHECK(s.frames == 100 && s.max_ms == 40.0f && s.p99_ms == 10.0f);
    CHECK(SDL_fabsf(s.cpu_ms - 2.0f) < 1e-5f && SDL_fabsf(s.pace_ms - 5.0f) < 1e-5f);
    CHECK(SDL_fabsf(s.fps - (float)(100.0 * 1000.0 / 1030.0)) < 0.01f);
    /* 1024 frames, the 11 slowest at 30 ms: more than 1 %, so the p99 is 30. */
    for (int i = 0; i < PERF_HISTORY; i++) ring[i] = (PerfSample){ .frame_ms = i < 11 ? 30.0f : 1.0f };
    const PerfSummary t = perf_overlay_summarise(ring, PERF_HISTORY, 0, PERF_HISTORY, 2000.0);
    CHECK(t.frames == PERF_HISTORY && t.p99_ms == 30.0f && t.max_ms == 30.0f);
    /* The GPU's average counts only the frames it was timed on (below 0: not). */
    CHECK(t.gpu_ms == 0.0f);   /* designated initialisers left gpu_ms 0: timed, at 0 ms */
    for (int i = 0; i < PERF_HISTORY; i++) ring[i] = (PerfSample){ .frame_ms = 10.0f, .gpu_ms = (i % 2) ? 4.0f : -1.0f };
    CHECK(SDL_fabsf(perf_overlay_summarise(ring, PERF_HISTORY, 0, PERF_HISTORY, 1000.0).gpu_ms - 4.0f) < 1e-5f);
    for (int i = 0; i < PERF_HISTORY; i++) ring[i].gpu_ms = -1.0f;
    CHECK(perf_overlay_summarise(ring, PERF_HISTORY, 0, PERF_HISTORY, 1000.0).gpu_ms < 0.0f);
    const PerfSummary none = perf_overlay_summarise(ring, PERF_HISTORY, 0, 0, 1000.0);
    CHECK(none.frames == 0 && none.fps == 0.0f);
}

/* The overlay's two GPU lines (perf_overlay_gpu_lines): what they say for
 * ordinary numbers, and that they fit the panel for ANY numbers, the
 * largest a Uint64 and a Uint32 hold among them: in characters
 * (PERF_PANEL_CHARS) and as drawn (the panel is 720 units wide with 10 of
 * margin each side, its text 15 high). */
static void test_perf_gpu_lines(void)
{
    const Uint64 mib = 1024u * 1024u;
    char lines[PERF_GPU_LINES][PERF_LINE_LEN];   /* an array of two lines, each an array of chars */
    GpuLedgerTotals t;
    SDL_zero(t);
    t.bytes = 512 * mib;
    t.peak_bytes = 1536 * mib;
    t.count = 63;
    CHECK(perf_overlay_gpu_lines(&t, lines, PERF_GPU_LINES) == 2);
    CHECK(SDL_strcmp(lines[0], "GPU MEM 512.0 MB  PEAK 1.5 GB") == 0);
    CHECK(SDL_strcmp(lines[1], "GPU OBJECTS 63  CREATED LAST FRAME 0") == 0);
    /* Refusals by the budget: a third line, only then. */
    t.refused = 2;
    t.refused_bytes = 1536 * mib;
    CHECK(perf_overlay_gpu_lines(&t, lines, PERF_GPU_LINES) == 3 && SDL_strcmp(lines[2], "GPU REFUSED 2  ASKED 1.5 GB") == 0);
    t.refused = 0;
    t.refused_bytes = 0;
    t.frame_created = 7;   /* churn: the number the ledger exists for is on the panel */
    CHECK(perf_overlay_gpu_lines(&t, lines, PERF_GPU_LINES) == 2 && SDL_strstr(lines[1], "CREATED LAST FRAME 7") != NULL);
    /* Fewer lines asked for: no more written. */
    lines[1][0] = '\0';
    CHECK(perf_overlay_gpu_lines(&t, lines, 1) == 1 && lines[1][0] == '\0');
    CHECK(perf_overlay_gpu_lines(&t, lines, 0) == 0);

    const Uint64 sizes[] = { 0, 1, 999 * mib, 1023 * mib + mib - 1, 1024 * mib, 20480 * mib, 9999999 * mib, SDL_MAX_UINT64 };
    const Uint32 counts[] = { 0, 9, 16384, 99999, 100000, SDL_MAX_UINT32 };
    int too_long = 0, too_wide = 0;
    for (int a = 0; a < (int)SDL_arraysize(sizes); a++) {
        for (int b = 0; b < (int)SDL_arraysize(counts); b++) {
            t.bytes = sizes[a];
            t.peak_bytes = sizes[SDL_arraysize(sizes) - 1 - (size_t)a];
            t.count = counts[b];
            t.frame_created = counts[SDL_arraysize(counts) - 1 - (size_t)b];
            t.refused = counts[b];
            t.refused_bytes = sizes[a];
            const int want = counts[b] > 0 ? 3 : 2;
            CHECK(perf_overlay_gpu_lines(&t, lines, PERF_GPU_LINES) == want);
            for (int i = 0; i < want; i++) {
                too_long += SDL_strlen(lines[i]) > (size_t)PERF_PANEL_CHARS;
                too_wide += vecfont_text_width(VECFONT_DISPLAY, lines[i], 15.0f) > 700.0f;
            }
        }
    }
    CHECK(too_long == 0 && too_wide == 0);
    /* The ledger's own line is the long form, for a log: it would not fit. */
    char full[GPU_LEDGER_LINE_LEN];
    gpu_ledger_format(full, sizeof full);
    CHECK(SDL_strlen(full) > (size_t)PERF_PANEL_CHARS && SDL_strlen(full) < sizeof full - 1);
}

/* The GPU ledger (render/gpu_ledger.h), headless: made-up handles stand for
 * GPU objects. Counts and bytes by kind and tag, the hash table through many
 * makes and releases (in another order), a frame's churn, bad releases, and
 * the leak report naming what a game forgot. */
static void test_gpu_ledger(void)
{
    gpu_ledger_reset();
    static Uint8 fake[3000];   /* addresses only: the ledger never reads them */
    for (int i = 0; i < 3000; i++) {
        const GpuKind kind = i % 3 == 0 ? GPU_KIND_TEXTURE : GPU_KIND_BUFFER;
        CHECK(gpu_ledger_note_create(kind, i % 2 ? "test.odd" : "test.even", 100, &fake[i]));
    }
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    CHECK(t.count == 3000 && t.bytes == 300000 && t.live[GPU_KIND_TEXTURE] == 1000 && t.live[GPU_KIND_BUFFER] == 2000);
    CHECK(t.frame_created == 0);   /* the frame is not closed yet */
    gpu_ledger_frame_end();
    gpu_ledger_totals(&t);
    CHECK(t.frame_created == 3000 && t.frame_created_bytes == 300000);
    CHECK(!gpu_ledger_note_create(GPU_KIND_BUFFER, "test.odd", 1, &fake[1]));   /* already alive */
    /* Released backwards, all but every hundredth; every lookup still finds its object. */
    for (int i = 2999; i >= 0; i--) {
        if (i % 100 == 0) continue;
        const GpuKind kind = i % 3 == 0 ? GPU_KIND_TEXTURE : GPU_KIND_BUFFER;
        CHECK(gpu_ledger_note_release(kind, &fake[i]));
    }
    gpu_ledger_frame_end();
    gpu_ledger_totals(&t);
    CHECK(t.count == 30 && t.bytes == 3000 && t.peak_bytes == 300000 && t.frame_created == 0 && t.frame_released == 2970);
    CHECK(!gpu_ledger_note_release(GPU_KIND_BUFFER, &fake[1]));      /* released already */
    CHECK(!gpu_ledger_note_release(GPU_KIND_BUFFER, &fake[0]));      /* a texture, not a buffer */
    gpu_ledger_totals(&t);
    CHECK(t.bad_releases == 3);   /* the make above and these two */
    CHECK(gpu_ledger_tag_count() == 2);
    GpuLedgerTag tag;
    REQUIRE(gpu_ledger_tag(0, &tag));
    CHECK(SDL_strcmp(tag.tag, "test.even") == 0 && tag.live == 30 && tag.created == 1500 && tag.peak_bytes == 150000);
    CHECK(!gpu_ledger_tag(2, &tag));
    CHECK(gpu_ledger_report_leaks() == 30 && gpu_ledger_leaked() == 30);
    for (int i = 0; i < 3000; i += 100) CHECK(gpu_ledger_note_release(i % 3 == 0 ? GPU_KIND_TEXTURE : GPU_KIND_BUFFER, &fake[i]));
    CHECK(gpu_ledger_report_leaks() == 0 && gpu_ledger_live_bytes() == 0 && gpu_ledger_live_count() == 0);
    char line[256];
    gpu_ledger_format(line, sizeof line);
    CHECK(SDL_strstr(line, "gpu memory: 0.0 MB in 0 buffers / 0 textures") != NULL && SDL_strstr(line, "peak 0.3 MB") != NULL);

    /* A texture's bytes: every level, every layer, times the samples. */
    const SDL_GPUTextureCreateInfo rgba = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                            .width = 8, .height = 4, .layer_count_or_depth = 1, .num_levels = 4 };
    CHECK(gpu_ledger_texture_bytes(&rgba) == (8 * 4 + 4 * 2 + 2 * 1 + 1 * 1) * 4);
    SDL_GPUTextureCreateInfo msaa = rgba;
    msaa.num_levels = 1;
    msaa.layer_count_or_depth = 3;
    msaa.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    msaa.sample_count = SDL_GPU_SAMPLECOUNT_4;
    CHECK(gpu_ledger_texture_bytes(&msaa) == 8 * 4 * 4 * 3 * 4);
    gpu_ledger_reset();
}

/* The GPU budget's decision (render/gpu_budget.h), headless, with made-up
 * cards: under it, over the program's budget, over the card's reserve, no
 * card's numbers, the environment's override, numbers that would overflow a
 * sum. Then the live wrapper with a small budget: refused before SDL is
 * asked, counted, the tag named. */
static void test_gpu_budget(void)
{
    const Uint64 MB = 1024u * 1024u;
    GpuBudgetNumbers n = { .program_bytes = 900 * MB, .program_limit = 1024 * MB, .card_known = true,
                           .card_total = 20480 * MB, .card_used = 4096 * MB, .reserve = 2560 * MB };
    CHECK(gpu_budget_decide(&n, 0) == GPU_BUDGET_OK);
    CHECK(gpu_budget_decide(&n, 100 * MB) == GPU_BUDGET_OK);
    CHECK(gpu_budget_decide(&n, 124 * MB) == GPU_BUDGET_OK);             /* exactly up to the budget */
    CHECK(gpu_budget_decide(&n, 124 * MB + 1) == GPU_BUDGET_OVER_PROGRAM);
    CHECK(gpu_budget_decide(&n, SDL_MAX_UINT64) == GPU_BUDGET_OVER_PROGRAM);   /* no sum wraps round */
    /* The card nearly full (other programs): 20480 - 2560 = 17920 MB usable. */
    n.program_limit = 8192 * MB;
    n.card_used = 17800 * MB;
    CHECK(gpu_budget_decide(&n, 120 * MB) == GPU_BUDGET_OK);
    CHECK(gpu_budget_decide(&n, 121 * MB) == GPU_BUDGET_OVER_CARD);
    n.card_used = 19000 * MB;   /* already past the reserve: even a small make is refused */
    CHECK(gpu_budget_decide(&n, 1) == GPU_BUDGET_OVER_CARD);
    /* No card's numbers (another driver, macOS): only the budget applies. */
    n.card_known = false;
    CHECK(gpu_budget_decide(&n, 1000 * MB) == GPU_BUDGET_OK);
    CHECK(gpu_budget_decide(&n, 7300 * MB) == GPU_BUDGET_OVER_PROGRAM);
    /* A card no bigger than the reserve. */
    n = (GpuBudgetNumbers){ .program_limit = 8192 * MB, .card_known = true, .card_total = 2048 * MB, .reserve = 2560 * MB };
    CHECK(gpu_budget_decide(&n, 1) == GPU_BUDGET_OVER_CARD);

    /* The budget: min(8 GB, 45 %) of the card, 8 GB when it is not known, the environment over both. */
    CHECK(gpu_budget_program_limit(20480 * MB, NULL) == 8192 * MB);
    CHECK(gpu_budget_program_limit(8192 * MB, NULL) == 8192 * MB / 100 * 45);
    CHECK(gpu_budget_program_limit(0, NULL) == 8192 * MB);
    CHECK(gpu_budget_program_limit(20480 * MB, "64") == 64 * MB);
    CHECK(gpu_budget_program_limit(0, "100000") == 100000 * MB);   /* the override may pass the default */
    const char *bad[] = { "", "0", "-5", "64x", " 64", "lots", "99999999999999999999" };
    for (int i = 0; i < (int)SDL_arraysize(bad); i++) CHECK(gpu_budget_program_limit(20480 * MB, bad[i]) == 8192 * MB);
    /* The reserve: 2.5 GB, at most a quarter of the card; above the outside watchdog's 1.5 GB on a big card. */
    CHECK(gpu_budget_reserve(20480 * MB) == 2560 * MB && gpu_budget_reserve(4096 * MB) == 1024 * MB);
    CHECK(gpu_budget_reserve(0) == 2560 * MB && gpu_budget_reserve(20480 * MB) > 1536 * MB);
    CHECK(SDL_strcmp(gpu_budget_verdict_name(GPU_BUDGET_OVER_CARD), "over the card's reserve") == 0);

    /* The live wrapper: a 64 MB budget, a 128 MB buffer asked twice. Refused
     * before SDL (no device here: SDL would only have said no for that). */
    gpu_ledger_reset();
    gpu_budget_set_program_limit(64 * MB);
    GpuBudgetNumbers live;
    gpu_budget_numbers(&live);
    CHECK(live.program_limit == 64 * MB && live.program_bytes == 0);
    const SDL_GPUBufferCreateInfo big = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = 128u * 1024u * 1024u };
    CHECK(gpu_create_buffer(NULL, &big, "test.big") == NULL);
    CHECK(gpu_create_buffer(NULL, &big, "test.big") == NULL);
    const SDL_GPUTextureCreateInfo cube = { .type = SDL_GPU_TEXTURETYPE_3D, .format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT,
                                            .width = 256, .height = 256, .layer_count_or_depth = 256, .num_levels = 1 };
    CHECK(gpu_create_texture(NULL, &cube, "test.volume") == NULL);   /* 256 MB */
    const char *last = NULL;
    CHECK(gpu_ledger_refused(&last) == 3 && last != NULL && SDL_strcmp(last, "test.volume") == 0);
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    CHECK(t.refused == 3 && t.refused_bytes == 512 * MB && t.count == 0 && t.bytes == 0);   /* nothing written as made */
    GpuLedgerTag tag;
    REQUIRE(gpu_ledger_tag(0, &tag));
    CHECK(SDL_strcmp(tag.tag, "test.big") == 0 && tag.refused == 2 && tag.created == 0);
    char line[GPU_LEDGER_LINE_LEN];
    gpu_ledger_format(line, sizeof line);
    CHECK(SDL_strstr(line, "| REFUSED 3 (512.0 MB)") != NULL);
    CHECK(!gpu_ledger_note_refused("test.big", 1) && gpu_ledger_note_refused("test.new", 1));   /* the first of a tag only */
    gpu_budget_set_program_limit(0);
    gpu_ledger_reset();
    CHECK(gpu_ledger_refused(NULL) == 0);
}

/* PAST THE TABLE: with GPU_LEDGER_MAX_LIVE objects alive, more are still
 * counted, and releasing them takes them out of the totals again: nothing
 * stays inflated, no tag is left looking like a leak, and a release of
 * something never made is still a bad one. */
static void test_gpu_ledger_past_table(void)
{
    gpu_ledger_reset();
    enum { PAST_BUFFERS = 100, PAST_TEXTURES = 50, PAST = PAST_BUFFERS + PAST_TEXTURES };
    static Uint8 fake[GPU_LEDGER_MAX_LIVE + PAST + 1];   /* addresses only */
    bool made = true;
    for (int i = 0; i < GPU_LEDGER_MAX_LIVE; i++) made = made && gpu_ledger_note_create(GPU_KIND_BUFFER, "test.table", 10, &fake[i]);
    const Uint64 table_bytes = (Uint64)GPU_LEDGER_MAX_LIVE * 10;
    /* 100 buffers of 1000 bytes, then 50 textures: 49 of 4000 bytes and one of 7. */
    const Uint8 *past = &fake[GPU_LEDGER_MAX_LIVE];   /* a pointer to the first address past the table's */
    for (int i = 0; i < PAST_BUFFERS; i++) made = made && gpu_ledger_note_create(GPU_KIND_BUFFER, "test.past", 1000, &past[i]);
    for (int i = PAST_BUFFERS; i < PAST; i++) {
        made = made && gpu_ledger_note_create(GPU_KIND_TEXTURE, "test.past", i == PAST - 1 ? 7 : 4000, &past[i]);
    }
    CHECK(made);
    const Uint64 texture_bytes = (Uint64)(PAST_TEXTURES - 1) * 4000 + 7;
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    CHECK(t.untracked == PAST && t.count == GPU_LEDGER_MAX_LIVE + PAST && t.live[GPU_KIND_TEXTURE] == PAST_TEXTURES);
    CHECK(t.bytes == table_bytes + PAST_BUFFERS * 1000 + texture_bytes && t.live_bytes[GPU_KIND_TEXTURE] == texture_bytes);
    GpuLedgerTag tag;
    REQUIRE(gpu_ledger_tag_count() == 2 && gpu_ledger_tag(1, &tag));
    CHECK(SDL_strcmp(tag.tag, "test.past") == 0 && tag.live == 0 && tag.bytes == 0 && tag.created == PAST);

    /* Half the buffers go: each takes the pool's average (here every one is 1000 bytes). */
    bool released = true;
    for (int i = 0; i < PAST_BUFFERS / 2; i++) released = released && gpu_ledger_note_release(GPU_KIND_BUFFER, &past[i]);
    gpu_ledger_totals(&t);
    CHECK(released && t.untracked == PAST - PAST_BUFFERS / 2 && t.bytes == table_bytes + (PAST_BUFFERS / 2) * 1000 + texture_bytes);
    /* The rest, the uneven textures too: back to the table's own numbers exactly. */
    for (int i = PAST_BUFFERS / 2; i < PAST; i++) {
        released = released && gpu_ledger_note_release(i < PAST_BUFFERS ? GPU_KIND_BUFFER : GPU_KIND_TEXTURE, &past[i]);
    }
    gpu_ledger_totals(&t);
    CHECK(released && t.untracked == 0 && t.count == GPU_LEDGER_MAX_LIVE && t.bytes == table_bytes && t.bad_releases == 0);
    CHECK(t.live[GPU_KIND_TEXTURE] == 0 && t.live_bytes[GPU_KIND_TEXTURE] == 0 && t.live[GPU_KIND_BUFFER] == GPU_LEDGER_MAX_LIVE);
    CHECK(t.live_bytes[GPU_KIND_BUFFER] == table_bytes && t.released == PAST);
    /* Nothing is past the table now: an address never made is a bad release, as before. */
    CHECK(!gpu_ledger_note_release(GPU_KIND_TEXTURE, &fake[GPU_LEDGER_MAX_LIVE + PAST]));
    gpu_ledger_totals(&t);
    CHECK(t.bad_releases == 1 && t.count == GPU_LEDGER_MAX_LIVE);

    /* The table's own objects go: nothing alive, so no leak line for any tag. */
    for (int i = 0; i < GPU_LEDGER_MAX_LIVE; i++) released = released && gpu_ledger_note_release(GPU_KIND_BUFFER, &fake[i]);
    CHECK(released && gpu_ledger_report_leaks() == 0 && gpu_ledger_live_bytes() == 0);
    for (int i = 0; i < gpu_ledger_tag_count(); i++) {
        REQUIRE(gpu_ledger_tag(i, &tag));
        CHECK(tag.live == 0 && tag.bytes == 0);
    }
    gpu_ledger_reset();
}

/* CHURN: the same 64 objects made and released 200 times over (as a driver
 * hands back the same addresses), in a different order each round. Nothing
 * may grow: every round ends with nothing alive, the peak stays one round's
 * bytes, every release finds its object (the hash table's backward shift
 * leaves no dead slots behind), and each closed frame says 64 made. */
static void test_gpu_ledger_churn(void)
{
    gpu_ledger_reset();
    enum { OBJECTS = 64, ROUNDS = 200, BYTES = 1000 };
    static Uint8 fake[OBJECTS];
    bool clean = true, found = true, frames = true;
    for (int round = 0; round < ROUNDS; round++) {
        for (int i = 0; i < OBJECTS; i++) {
            const GpuKind kind = i % 4 == 0 ? GPU_KIND_TRANSFER : GPU_KIND_BUFFER;
            found = found && gpu_ledger_note_create(kind, "test.churn", BYTES, &fake[(i * 7 + round) % OBJECTS]);
        }
        for (int i = 0; i < OBJECTS; i++) {
            const int at = (i * 13 + round * 5) % OBJECTS;   /* another order: 13 and 64 share no factor */
            const int made = ((at - round) % OBJECTS + OBJECTS) * 55 % OBJECTS;   /* 55 = 7's inverse mod 64: the i that made it */
            found = found && gpu_ledger_note_release(made % 4 == 0 ? GPU_KIND_TRANSFER : GPU_KIND_BUFFER, &fake[at]);
        }
        gpu_ledger_frame_end();
        GpuLedgerTotals t;
        gpu_ledger_totals(&t);
        clean = clean && t.count == 0 && t.bytes == 0 && t.untracked == 0 && t.bad_releases == 0;
        frames = frames && t.frame_created == OBJECTS && t.frame_released == OBJECTS && t.frame_created_bytes == OBJECTS * BYTES;
    }
    CHECK(found && clean && frames);
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    CHECK(t.created == OBJECTS * ROUNDS && t.released == OBJECTS * ROUNDS && t.peak_bytes == OBJECTS * BYTES);
    CHECK(gpu_ledger_tag_count() == 1 && gpu_ledger_report_leaks() == 0);
    /* A frame that makes nothing reads 0: what a steady game loop must show. */
    gpu_ledger_frame_end();
    gpu_ledger_totals(&t);
    CHECK(t.frame_created == 0 && t.frame_released == 0);
    gpu_ledger_reset();
}

/* The heap counter (core/heapcount.h): installed here as main installs it,
 * a frame's allocations counted, frees balance the blocks alive. */
static void test_heapcount(void)
{
    if (!heapcount_installed()) return;   /* SDL refused: nothing to check */
    heapcount_frame_end();
    const Sint64 live = heapcount_live();
    void *a = SDL_malloc(16), *b = SDL_calloc(4, 4), *c = SDL_realloc(NULL, 8);
    void *grown = SDL_realloc(c, 32);   /* a reallocation: traffic, not a new block */
    if (grown != NULL) c = grown;       /* on a failure 'c' is still the block to free */
    heapcount_frame_end();
    CHECK(heapcount_last_frame() == 4);
    CHECK(heapcount_live() == live + 3);
    SDL_free(a);
    SDL_free(b);
    SDL_free(c);
    SDL_free(NULL);   /* not a block */
    heapcount_frame_end();
    CHECK(heapcount_last_frame() == 0 && heapcount_live() == live);
    CHECK(heapcount_rss_bytes() > 0);   /* Linux: /proc/self/statm */
}

static int by_value_then_index(const void *a, const void *b)
{
    const int *x = a, *y = b;   /* pairs: value, index */
    if (x[0] != y[0]) return x[0] < y[0] ? -1 : 1;
    return (x[1] > y[1]) - (x[1] < y[1]);
}

/* sort_array (core/sort.h): the order qsort's rule asks for, any size, no allocation. */
static void test_sort(void)
{
    static int pairs[500][2];
    for (int n = 0; n <= 500; n += 7) {
        for (int i = 0; i < n; i++) {
            pairs[i][0] = (int)(hash_mix_u32((Uint32)(i * 31 + n)) % 50u);
            pairs[i][1] = i;
        }
        heapcount_frame_end();
        sort_array(pairs, (size_t)n, sizeof pairs[0], by_value_then_index);
        heapcount_frame_end();
        CHECK(heapcount_last_frame() == 0);
        for (int i = 1; i < n; i++) CHECK(by_value_then_index(pairs[i - 1], pairs[i]) < 0);
    }
    /* Elements bigger than the swap buffer (64 bytes) move whole. */
    typedef struct Big { int key; char fill[100]; int check; } Big;
    static Big big[40];
    for (int i = 0; i < 40; i++) big[i] = (Big){ .key = (i * 17) % 40, .check = (i * 17) % 40 * 3 };
    sort_array(big, 40, sizeof big[0], by_value_then_index);   /* compares 'key' then the first fill bytes (0) */
    for (int i = 0; i < 40; i++) CHECK(big[i].key == i && big[i].check == i * 3);
}

/* The kept transfer buffer's size (render/gpu_staging.h). */
static void test_staging_size(void)
{
    CHECK(gpu_staging_size_for(0, 100) == GPU_STAGING_MIN);
    CHECK(gpu_staging_size_for(GPU_STAGING_MIN, 100) == GPU_STAGING_MIN);         /* fits: kept */
    CHECK(gpu_staging_size_for(GPU_STAGING_MIN, 100000) == 128 * 1024);          /* grows to a power of two */
    CHECK(gpu_staging_size_for(0, GPU_STAGING_KEEP_MAX) == GPU_STAGING_KEEP_MAX);
    CHECK(gpu_staging_size_for(GPU_STAGING_KEEP_MAX, GPU_STAGING_KEEP_MAX + 1) == 0);   /* too big: its own */
    GpuStaging none = { 0 };
    SDL_GPUTransferBuffer *tb = (SDL_GPUTransferBuffer *)&none;
    CHECK(gpu_staging_begin(&none, 64, &tb) == NULL && tb == NULL);   /* no device: nothing */
    gpu_staging_release(&none);
}

/* An array texture's upload (render/texture_array.h): the bytes of all its
 * layers as one Uint32, and 0 for what a Uint32 cannot hold, so that
 * texture_array_load refuses it before it allocates (no GPU needed here). */
static void test_texture_array_bytes(void)
{
    CHECK(texture_array_total_bytes(1, 1) == 4 && texture_array_total_bytes(2, 3) == 3 * (16 + 4));
    CHECK(texture_array_total_bytes(2048, TEXTURE_ARRAY_MAX_LAYERS) == (Uint32)texture_array_layer_bytes(2048) * TEXTURE_ARRAY_MAX_LAYERS);
    /* 8192 a side: 357 913 940 bytes a layer, so twelve are 15 bytes under 4 GB and thirteen are over. */
    CHECK(texture_array_layer_bytes(8192) == 357913940u);
    CHECK(texture_array_total_bytes(8192, 12) == 4294967280u && texture_array_total_bytes(8192, 13) == 0);
    CHECK(texture_array_total_bytes(16384, 3) > 0 && texture_array_total_bytes(16384, 4) == 0);
    CHECK(texture_array_total_bytes(32768, 1) == 0 && texture_array_total_bytes(SDL_MAX_UINT32, 1) == 0);
    CHECK(texture_array_total_bytes(0, 4) == 0 && texture_array_total_bytes(64, 0) == 0 && texture_array_total_bytes(64, -3) == 0);
}

/* The benchmark's memory line, and the soak's verdict (core/bench.h). */
static void test_bench_memory(void)
{
    static BenchStats s;
    for (int i = 0; i < 10; i++) {
        const BenchFrame f = { .frame_ms = 2.0, .gpu_created = i == 4 ? 3u : 0u, .heap_allocs = i < 5 ? 1u : 0u };
        bench_stats_add(&s, &f, 0, 0);
    }
    CHECK(s.gpu_created_sum == 3 && s.gpu_created_max == 3 && s.gpu_churn_frames == 1 && s.heap_allocs_sum == 5);
    GpuLedgerTotals t = { 0 };
    t.bytes = 3u * 1024u * 1024u;
    t.live[GPU_KIND_BUFFER] = 2;
    t.live[GPU_KIND_TEXTURE] = 5;
    t.peak_bytes = 4u * 1024u * 1024u;
    char line[320];
    bench_format_memory(&s, &t, line, sizeof line);
    CHECK(SDL_strstr(line, "gpu memory: 3.0 MB in 2 buffers / 5 textures") != NULL && SDL_strstr(line, "peak 4.0 MB") != NULL);
    CHECK(SDL_strstr(line, "created a frame: avg 0.30 max 3 (1 frames)") != NULL && SDL_strstr(line, "heap allocations a frame: avg 0.50 max 1") != NULL);

    /* Five samples, flat: STABLE. */
    BenchSoakSample x[6];
    for (int i = 0; i < 6; i++) {
        x[i] = (BenchSoakSample){ .seconds = 30.0 * (i + 1), .gpu_bytes = 100u << 20, .gpu_objects = 50, .frames = 1000,
                                  .rss_bytes = 200u << 20, .heap_live = 4000 };
    }
    char why[512];
    CHECK(bench_soak_verdict(x, 6, why, sizeof why) == BENCH_SOAK_STABLE);
    CHECK(SDL_strstr(why, "gpu +0.00 MB, +0 objects") != NULL);
    CHECK(bench_soak_verdict(x, 1, why, sizeof why) == BENCH_SOAK_TOO_SHORT);
    /* A spike in the RSS that comes back down is not growth (the least of the last third counts). */
    x[4].rss_bytes = 400u << 20;
    CHECK(bench_soak_verdict(x, 6, why, sizeof why) == BENCH_SOAK_STABLE);
    /* GPU bytes that keep growing: GROWING, said in words. */
    for (int i = 0; i < 6; i++) x[i].gpu_bytes = (100u + 2u * (Uint64)i) << 20;
    CHECK(bench_soak_verdict(x, 6, why, sizeof why) == BENCH_SOAK_GROWING);
    CHECK(SDL_strstr(why, "gpu +10.00 MB") != NULL && SDL_strstr(why, "(GROWING)") != NULL);
    CHECK(SDL_strcmp(bench_soak_verdict_name(BENCH_SOAK_GROWING), "GROWING") == 0);
    /* Flat again, but GPU objects made in every steady frame: CHURNING. The first interval does not count. */
    for (int i = 0; i < 6; i++) x[i].gpu_bytes = 100u << 20;
    x[0].churn_frames = 1000;
    CHECK(bench_soak_verdict(x, 6, why, sizeof why) == BENCH_SOAK_STABLE);
    for (int i = 1; i < 6; i++) x[i].churn_frames = x[i].gpu_created = 1000;
    CHECK(bench_soak_verdict(x, 6, why, sizeof why) == BENCH_SOAK_CHURNING);
    CHECK(SDL_strstr(why, "made in 5000 of 5000 steady frames") != NULL);
    bench_soak_format(&x[1], line, sizeof line);
    CHECK(SDL_strstr(line, "1:00 | gpu 100.0 MB in 50 objects, 1000 made | rss 200.0 MB") != NULL);
}

int main(void)
{
    heapcount_install();   /* as main.c does: before the tests allocate */
    printf("test_perf\n");
    test_pacing_schedule();
    test_pacing_plan();
    test_pacing_settings();
    test_perf_summary();
    test_perf_gpu_lines();
    test_gpu_ledger();
    test_gpu_budget();
    test_gpu_ledger_past_table();
    test_gpu_ledger_churn();
    test_heapcount();
    test_sort();
    test_staging_size();
    test_texture_array_bytes();
    test_bench_memory();
    return test_finish();
}
