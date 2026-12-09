/* =============================================================================
 * ui/perf_overlay.c: the performance overlay (see perf_overlay.h)
 * ============================================================================= */

#include "ui/perf_overlay.h"
#include "game/game_info.h"   /* the game's optional GAME_PERF_LINES hook */

#include "render/font.h"
#include "render/gpu_ledger.h"

#define SUMMARY_EVERY_MS 500.0    /* the numbers and the text are worked out twice a second */
#define LOG_EVERY_MS     1000.0
#define WINDOW_MS        1000.0   /* the summary covers the last second */

/* The panel's place and look, in game units (the screen is 1920 x 1080).
 * Not tuning numbers: a developer's tool, the same in every game. */
#define PANEL_X      16.0f
#define PANEL_Y      16.0f
#define PANEL_W      720.0f   /* PERF_PANEL_CHARS characters of TEXT_SIZE fit (a glyph advances one TEXT_SIZE) */
#define TEXT_SIZE    15.0f
#define LINE_STEP    23.0f
#define GRAPH_H      90.0f
#define GRAPH_MAX_MS 50.0f        /* the graph's top: slower frames are cut off there */
#define GRAPH_TARGET_MS (1000.0f / 60.0f)

static const Color TEXT_COLOR  = { 0.85f, 0.95f, 1.0f, 1.0f };
static const Color DIM_COLOR   = { 0.45f, 0.55f, 0.65f, 1.0f };
static const Color PANEL_COLOR = { 0.0f, 0.0f, 0.02f, 0.72f };
static const Color GOOD_COLOR  = { 0.2f, 0.9f, 0.4f, 1.0f };
static const Color SLOW_COLOR  = { 1.0f, 0.8f, 0.2f, 1.0f };
static const Color BAD_COLOR   = { 1.0f, 0.25f, 0.25f, 1.0f };
static const Color CAP_COLOR   = { 0.3f, 0.6f, 1.0f, 1.0f };

void perf_overlay_init(PerfOverlay *p)
{
    SDL_zerop(p);
    const char *v = SDL_getenv("PERDIA_PERF");   /* borrowed: owned by the environment */
    p->forced = v != NULL && v[0] != '\0' && v[0] != '0';
    p->shown = p->forced;
    v = SDL_getenv("PERDIA_PERF_LOG");
    p->log = v != NULL && v[0] != '\0' && v[0] != '0';
    v = SDL_getenv("PERDIA_PERF_GPU");
    p->gpu_timed = v != NULL && v[0] != '\0' && v[0] != '0';
    p->text_stale = true;
}

/* Index of the i-th newest sample (0 = the newest) in a ring whose next free
 * place is 'head'. Adding 'capacity' before the % keeps it positive. */
static int newest(int head, int capacity, int i)
{
    return (head - 1 - i + capacity * 2) % capacity;
}

PerfSummary perf_overlay_summarise(const PerfSample *ring, int capacity, int head, int count, double window_ms)
{
    PerfSummary s = { 0 };
    /* p99 without sorting: keep the 'k' slowest frames seen in a small
     * array, slowest first; the k-th of them is the p99 (k = 1 + n / 100).
     * First, how many frames the window covers. */
    double covered = 0.0;
    int n = 0;
    while (n < count && covered < window_ms) {
        covered += (double)ring[newest(head, capacity, n)].frame_ms;
        n++;
    }
    if (n == 0) return s;
    enum { TOP_MAX = PERF_HISTORY / 100 + 1 };
    float top[TOP_MAX];
    const int k = SDL_min(1 + n / 100, (int)TOP_MAX);
    int kept = 0;
    double cpu = 0.0, wait = 0.0, pace = 0.0, gpu = 0.0;
    int gpu_n = 0;
    for (int i = 0; i < n; i++) {
        const PerfSample *f = &ring[newest(head, capacity, i)];
        cpu += (double)f->cpu_ms;  wait += (double)f->wait_ms;  pace += (double)f->pace_ms;
        if (f->gpu_ms >= 0.0f) { gpu += (double)f->gpu_ms; gpu_n++; }
        s.max_ms = SDL_max(s.max_ms, f->frame_ms);
        /* Into 'top' (slowest first) if it belongs there: at the end while
         * there is room, else over the fastest kept; then moved up past the
         * faster ones (one step of an insertion sort). */
        int at;
        if (kept < k) {
            at = kept++;
        } else if (f->frame_ms > top[k - 1]) {
            at = k - 1;
        } else {
            continue;
        }
        while (at > 0 && top[at - 1] < f->frame_ms) {
            top[at] = top[at - 1];
            at--;
        }
        top[at] = f->frame_ms;
    }
    s.frames  = n;
    s.avg_ms  = (float)(covered / (double)n);
    s.fps     = covered > 0.0 ? (float)((double)n * 1000.0 / covered) : 0.0f;
    s.p99_ms  = top[kept - 1];
    s.cpu_ms  = (float)(cpu / (double)n);
    s.wait_ms = (float)(wait / (double)n);
    s.pace_ms = (float)(pace / (double)n);
    s.gpu_ms  = gpu_n > 0 ? (float)(gpu / (double)gpu_n) : -1.0f;
    return s;
}

void perf_overlay_record(PerfOverlay *p, double frame_ms, double cpu_ms, double wait_ms, double pace_ms, double gpu_ms)
{
    p->ring[p->head] = (PerfSample){ (float)frame_ms, (float)SDL_max(cpu_ms, 0.0), (float)wait_ms, (float)pace_ms,
                                     (float)gpu_ms };
    p->head = (p->head + 1) % PERF_HISTORY;
    p->count = SDL_min(p->count + 1, (int)PERF_HISTORY);
    p->since_summary_ms += frame_ms;
    p->since_log_ms += frame_ms;
    if (p->since_summary_ms < SUMMARY_EVERY_MS || (!p->shown && !p->log)) return;   /* nobody reads it: no work */
    p->since_summary_ms = 0.0;
    p->summary = perf_overlay_summarise(p->ring, PERF_HISTORY, p->head, p->count, WINDOW_MS);
    p->text_stale = true;
    if (p->log && p->since_log_ms >= LOG_EVERY_MS) {
        p->since_log_ms = 0.0;
        const PerfSummary *s = &p->summary;
        SDL_Log("PERF | %.0f fps | frame avg %.2f p99 %.2f max %.2f ms | cpu %.2f | gpu %.2f (-1: not timed) | swapchain wait %.2f | pacer %.2f ms",
                (double)s->fps, (double)s->avg_ms, (double)s->p99_ms, (double)s->max_ms, (double)s->cpu_ms,
                (double)s->gpu_ms, (double)s->wait_ms, (double)s->pace_ms);
        /* The ledger's long line (every kind counted): the log has the
         * room the panel lacks. A local array: gone when this returns. */
        char gpu[GPU_LEDGER_LINE_LEN];
        gpu_ledger_format(gpu, sizeof gpu);
        SDL_Log("PERF | %s", gpu);
    }
}

static const char *present_name(SDL_GPUPresentMode mode)
{
    switch (mode) {
    case SDL_GPU_PRESENTMODE_VSYNC:     return "VSYNC";
    case SDL_GPU_PRESENTMODE_MAILBOX:   return "MAILBOX";
    case SDL_GPU_PRESENTMODE_IMMEDIATE: return "IMMEDIATE";
    }
    return "?";
}

/* 'bytes' as the panel shows memory: megabytes with one decimal, or
 * gigabytes from 1024 MB up, never more than nine characters ("1023.9 MB",
 * "9999.9 GB": past that the number stays at 9999.9). 'out' is the caller's
 * array of 'size' bytes. */
static void memory_text(char *out, size_t size, Uint64 bytes)
{
    const double mb = (double)bytes / (1024.0 * 1024.0);
    if (mb < 1023.95) {   /* "%.1f" rounds 1023.95 up to 1024.0, a tenth character */
        SDL_snprintf(out, size, "%.1f MB", mb);
    } else {
        SDL_snprintf(out, size, "%.1f GB", SDL_min(mb / 1024.0, 9999.9));
    }
}

int perf_overlay_gpu_lines(const GpuLedgerTotals *t, char lines[][PERF_LINE_LEN], int max)
{
    /* A count of six digits or more would push its line past the panel's
     * edge: it stays at 99999 here (the log's line has the true number). */
    const Uint32 most = 99999u;
    char now[16], peak[16];
    int n = 0;
    if (n < max) {
        memory_text(now, sizeof now, t->bytes);
        memory_text(peak, sizeof peak, t->peak_bytes);
        SDL_snprintf(lines[n++], PERF_LINE_LEN, "GPU MEM %s  PEAK %s", now, peak);
    }
    if (n < max) {
        SDL_snprintf(lines[n++], PERF_LINE_LEN, "GPU OBJECTS %u  CREATED LAST FRAME %u", SDL_min(t->count, most),
                     SDL_min(t->frame_created, most));
    }
    if (n < max && t->refused > 0) {
        /* The budget said no (render/gpu_budget.h): only shown when it did. */
        char asked[16];
        memory_text(asked, sizeof asked, t->refused_bytes);
        SDL_snprintf(lines[n++], PERF_LINE_LEN, "GPU REFUSED %u  ASKED %s", SDL_min(t->refused, most), asked);
    }
    return n;
}

/* The text lines, from the summary, the pacer, the renderer and the game. */
static void format_lines(PerfOverlay *p, const Renderer *r, const Pacer *pacer, const World *world)
{
    const PerfSummary *s = &p->summary;
    int n = 0;
    SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "%.0f FPS  AVG %.2f MS  P99 %.2f  MAX %.2f",
                 (double)s->fps, (double)s->avg_ms, (double)s->p99_ms, (double)s->max_ms);
    SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "CPU %.2f MS  SWAPCHAIN %.2f  PACER %.2f",
                 (double)s->cpu_ms, (double)s->wait_ms, (double)s->pace_ms);
    if (s->gpu_ms >= 0.0f) {
        SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "GPU %.2f MS  SERIAL: FPS LOWER THAN PLAY", (double)s->gpu_ms);
    } else {
        SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "GPU NOT TIMED: PERDIA_PERF_GPU=1 TIMES IT");
    }
    if (!pacer->enabled) {
        SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "NOT PACED: AN UNATTENDED RUN");
    } else {
        SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "AIM %.0f: %s%s  DISPLAY %.0f HZ", (double)pacer->plan.target_hz,
                     present_name(pacer->plan.present), pacer->plan.period_ns > 0 && !pacer->plan.backstop ? " + TIMER" : "", (double)pacer->refresh_hz);
    }
    const RendererStats rs = renderer_stats(r);
    if (rs.pass_capacity > 0) {
        SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "DEPTH: %u / %u VERTS  %u INST  %u LIGHTS",
                     rs.pass_vertices, rs.pass_capacity, rs.pass_instances, rs.pass_lights);
    }
    SDL_snprintf(p->lines[n++], PERF_LINE_LEN, "2D: %u VERTS  %u RUNS", rs.vertices, rs.runs);
    /* GPU memory, from the ledger (render/gpu_ledger.h): what the engine's
     * live GPU objects asked for. '&p->lines[n]' is the address of line n:
     * the lines from there on, for the helper to fill. */
    GpuLedgerTotals gpu;
    gpu_ledger_totals(&gpu);
    n += perf_overlay_gpu_lines(&gpu, &p->lines[n], PERF_GPU_LINES);
#ifdef GAME_PERF_LINES
    const int game = GAME_PERF_LINES(world, &p->lines[n], PERF_GAME_LINES);
    n += SDL_clamp(game, 0, (int)PERF_GAME_LINES);
#else
    (void)world;
#endif
    p->line_count = n;
}

/* The graph: one bar a frame, oldest on the left; 16.7 ms and the cap's
 * period as lines across. */
static void draw_graph(const PerfOverlay *p, Renderer *r, float top, float cap_ms)
{
    const float bottom = top + GRAPH_H;
    const float bar_w = (PANEL_W - 20.0f) / (float)PERF_GRAPH_FRAMES;
    const float per_ms = GRAPH_H / GRAPH_MAX_MS;
    const int shown = SDL_min(p->count, (int)PERF_GRAPH_FRAMES);
    for (int i = 0; i < shown; i++) {
        const float ms = p->ring[newest(p->head, PERF_HISTORY, i)].frame_ms;
        const float h = SDL_min(ms, GRAPH_MAX_MS) * per_ms;
        const float x = PANEL_X + 10.0f + (float)(PERF_GRAPH_FRAMES - 1 - i) * bar_w + bar_w * 0.5f;
        const Color c = ms <= GRAPH_TARGET_MS * 1.05f ? GOOD_COLOR : ms <= GRAPH_TARGET_MS * 2.05f ? SLOW_COLOR : BAD_COLOR;
        renderer_rect(r, vec2(x, bottom - h * 0.5f), bar_w * 0.8f, h, c);
    }
    const float left = PANEL_X + 10.0f, right = PANEL_X + PANEL_W - 10.0f;
    const float y60 = bottom - GRAPH_TARGET_MS * per_ms;
    renderer_line(r, vec2(left, y60), vec2(right, y60), 1.5f, DIM_COLOR);
    if (cap_ms > 0.0f && cap_ms < GRAPH_MAX_MS && SDL_fabsf(cap_ms - GRAPH_TARGET_MS) > 0.2f) {
        const float yc = bottom - cap_ms * per_ms;
        renderer_line(r, vec2(left, yc), vec2(right, yc), 1.5f, CAP_COLOR);
    }
    renderer_line(r, vec2(left, bottom), vec2(right, bottom), 1.0f, DIM_COLOR);
}

void perf_overlay_draw(PerfOverlay *p, Renderer *r, const Pacer *pacer, const World *world)
{
    if (p->text_stale) {
        format_lines(p, r, pacer, world);
        p->text_stale = false;
    }
    const float text_h = (float)p->line_count * LINE_STEP;
    const float panel_h = 12.0f + text_h + GRAPH_H + 14.0f;
    /* Drawn in screen units whatever the screen before set (a game's camera
     * offset or zoom), then those are left as the frame's end needs none. */
    renderer_set_offset(r, vec2(0.0f, 0.0f));
    renderer_reset_scale(r);
    renderer_rect(r, vec2(PANEL_X + PANEL_W * 0.5f, PANEL_Y + panel_h * 0.5f), PANEL_W, panel_h, PANEL_COLOR);
    for (int i = 0; i < p->line_count; i++) {
        font_draw_text(r, p->lines[i], vec2(PANEL_X + 10.0f, PANEL_Y + 12.0f + (float)i * LINE_STEP), TEXT_SIZE,
                       FONT_ALIGN_LEFT, TEXT_COLOR);
    }
    const float cap_ms = pacer->plan.target_hz > 0.0f ? 1000.0f / pacer->plan.target_hz : 0.0f;
    draw_graph(p, r, PANEL_Y + 12.0f + text_h, cap_ms);
}
