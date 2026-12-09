/* =============================================================================
 * tests/test_ui_graph.c: the graph pieces (ui/ui_graph.h), with no window and no GPU
 *
 * What is checked:
 *   - THE RING BUFFER: pushing fills it in order, going round drops the
 *     oldest, the samples are read oldest first, the latest, clearing, and
 *     the range over a window (non-finite samples left out), and the newest
 *     finite sample (what the top line prints: a NaN never shows as "nan");
 *   - THE NUMBERS AS WRITTEN: three significant figures, a dash for NaN and
 *     the infinities;
 *   - THE NICE NUMBERS: the step is 1, 2 or 5 times a power of ten and cuts
 *     the span into about the parts asked for; a range is widened out to
 *     whole steps, and a range of no width, a reversed one and a NaN are
 *     given sensible ones;
 *   - THE PIECES, drawn into the renderer's COLLECTING mode: a graph and a
 *     plot take the same place in a tick's pass as in a frame's, draw in a
 *     frame's pass only, stay inside their box, keep under a written number
 *     of vertices with full series, and draw empty or NaN-filled series
 *     without trouble.
 *
 * The names start with grt_: test_common.h brings in a game's headers,
 * whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* NAN, INFINITY */
#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "ui/ui.h"
#include "ui/ui_graph.h"

/* Big things are static: a Renderer, a vertex array and series do not belong on the stack. */
static Renderer g_grt_r;
static Vertex   g_grt_batch[RENDERER_MAX_VERTICES];
static UiSeries g_grt_a, g_grt_b;

/* The panel the pieces go in, and the plots' heights. */
static const float GRT_X = 100.0f, GRT_Y = 100.0f, GRT_W = 600.0f, GRT_H = 200.0f;

/* True when a and b differ by less than a millionth of their size. */
static bool grt_near(float a, float b)
{
    return SDL_fabsf(a - b) <= 1e-6f * SDL_max(1.0f, SDL_fabsf(b));
}

static void test_series(void)
{
    UiSeries *s = &g_grt_a;
    ui_series_clear(s);
    CHECK(s->count == 0 && ui_series_latest(s) == 0.0f && ui_series_at(s, 0) == 0.0f);
    float lo = 7.0f, hi = 7.0f;
    CHECK(!ui_series_range(s, 0, &lo, &hi) && lo == 7.0f && hi == 7.0f);   /* empty: left alone */

    for (int i = 0; i < 10; i++) ui_series_push(s, (float)i);
    CHECK(s->count == 10 && ui_series_at(s, 0) == 0.0f && ui_series_at(s, 9) == 9.0f && ui_series_latest(s) == 9.0f);
    CHECK(ui_series_at(s, -1) == 0.0f && ui_series_at(s, 10) == 0.0f);   /* out of range: 0 */

    /* Round the ring: the oldest go, the order holds. */
    for (int i = 10; i < UI_SERIES_MAX + 100; i++) ui_series_push(s, (float)i);
    CHECK(s->count == UI_SERIES_MAX);
    CHECK(ui_series_at(s, 0) == 100.0f && ui_series_latest(s) == (float)(UI_SERIES_MAX + 99));
    bool ordered = true;
    for (int i = 1; i < s->count; i++) ordered &= ui_series_at(s, i) == ui_series_at(s, i - 1) + 1.0f;
    CHECK(ordered);

    /* The range over all of it and over the newest few. */
    CHECK(ui_series_range(s, 0, &lo, &hi) && lo == 100.0f && hi == (float)(UI_SERIES_MAX + 99));
    CHECK(ui_series_range(s, 5, &lo, &hi) && lo == (float)(UI_SERIES_MAX + 95) && hi == (float)(UI_SERIES_MAX + 99));
    CHECK(ui_series_range(s, 100000, &lo, &hi) && lo == 100.0f);   /* a window wider than held: all */

    /* A sample that is not a number is held but not ranged. */
    ui_series_clear(s);
    ui_series_push(s, -2.0f);
    ui_series_push(s, NAN);
    ui_series_push(s, INFINITY);
    ui_series_push(s, 3.0f);
    CHECK(s->count == 4 && ui_series_range(s, 0, &lo, &hi) && lo == -2.0f && hi == 3.0f);
    ui_series_clear(s);
    ui_series_push(s, NAN);
    CHECK(!ui_series_range(s, 0, &lo, &hi));

    /* Cleared, it is every byte zero: two empty series are equal. */
    ui_series_clear(&g_grt_b);
    ui_series_clear(s);
    CHECK(SDL_memcmp(s, &g_grt_b, sizeof *s) == 0);
}

/* The newest finite sample, which the top line of a graph prints. */
static void test_latest_finite(void)
{
    UiSeries *s = &g_grt_a;
    ui_series_clear(s);
    float v = 7.0f;
    CHECK(!ui_series_latest_finite(s, &v) && v == 7.0f);   /* empty: false, left alone */
    ui_series_push(s, NAN);
    ui_series_push(s, INFINITY);
    CHECK(!ui_series_latest_finite(s, &v) && v == 7.0f);   /* nothing finite: the same */

    ui_series_push(s, 2.5f);
    ui_series_push(s, NAN);                                /* the case that printed "nan" */
    CHECK(isnan(ui_series_latest(s)));
    CHECK(ui_series_latest_finite(s, &v) && v == 2.5f);    /* the one before the NaN */
    ui_series_push(s, -INFINITY);
    CHECK(ui_series_latest_finite(s, &v) && v == 2.5f);
    ui_series_push(s, -4.0f);
    CHECK(ui_series_latest_finite(s, &v) && v == -4.0f);   /* a finite newest is the newest */

    /* Round the ring with NaN only after one finite sample: still found,
     * across the wrap. */
    ui_series_clear(s);
    ui_series_push(s, 9.0f);
    for (int i = 0; i < UI_SERIES_MAX - 1; i++) ui_series_push(s, NAN);
    CHECK(s->count == UI_SERIES_MAX && ui_series_latest_finite(s, &v) && v == 9.0f);
    ui_series_push(s, NAN);                                /* the 9 falls off the end */
    v = 7.0f;
    CHECK(!ui_series_latest_finite(s, &v) && v == 7.0f);
}

/* How a value is written: never "nan" or "inf" on screen. */
static void test_format(void)
{
    char text[16];
    ui_graph_format(text, sizeof text, 12.345f);
    CHECK(SDL_strcmp(text, "12.3") == 0);
    ui_graph_format(text, sizeof text, 0.004567f);
    CHECK(SDL_strcmp(text, "0.00457") == 0);
    ui_graph_format(text, sizeof text, NAN);
    CHECK(SDL_strcmp(text, "-") == 0);
    ui_graph_format(text, sizeof text, INFINITY);
    CHECK(SDL_strcmp(text, "-") == 0);
    ui_graph_format(text, sizeof text, -INFINITY);
    CHECK(SDL_strcmp(text, "-") == 0);
}

static void test_nice_step(void)
{
    CHECK(grt_near(ui_graph_nice_step(10.0f, 5), 2.0f));
    CHECK(grt_near(ui_graph_nice_step(10.0f, 10), 1.0f));
    CHECK(grt_near(ui_graph_nice_step(10.0f, 2), 5.0f));
    CHECK(grt_near(ui_graph_nice_step(0.7f, 4), 0.2f));
    CHECK(grt_near(ui_graph_nice_step(100.0f, 4), 20.0f));   /* raw 25: mantissa 2.5 rounds to 2 */
    CHECK(grt_near(ui_graph_nice_step(80.0f, 4), 20.0f));
    CHECK(grt_near(ui_graph_nice_step(9.0f, 1), 10.0f));     /* raw 9: rounds up to the next power */
    CHECK(grt_near(ui_graph_nice_step(3.0e-4f, 3), 1.0e-4f));
    CHECK(grt_near(ui_graph_nice_step(4.0e6f, 4), 1.0e6f));
    CHECK(ui_graph_nice_step(0.0f, 4) == 0.0f && ui_graph_nice_step(-1.0f, 4) == 0.0f);
    CHECK(ui_graph_nice_step(NAN, 4) == 0.0f && ui_graph_nice_step(INFINITY, 4) == 0.0f && ui_graph_nice_step(1.0f, 0) == 0.0f);

    /* Every step over many spans: 1, 2 or 5 times a power of ten, and it
     * cuts the span into between a third and three times the parts asked. */
    bool nice = true;
    for (float span = 1e-3f; span < 1e6f; span *= 1.37f) {
        const float step = ui_graph_nice_step(span, 4);
        const double m = (double)step / pow(10.0, floor(log10((double)step) + 1e-6));
        nice &= fabs(m - 1.0) < 1e-4 || fabs(m - 2.0) < 1e-4 || fabs(m - 5.0) < 1e-4;
        const float parts = span / step;
        nice &= parts > 4.0f / 3.0f && parts < 12.0f;
    }
    CHECK(nice);
}

static void test_nice_range(void)
{
    float lo, hi, step;
    ui_graph_nice_range(-0.83f, 0.91f, 4, &lo, &hi, &step);
    CHECK(grt_near(step, 0.5f) && grt_near(lo, -1.0f) && grt_near(hi, 1.0f));
    ui_graph_nice_range(3.2f, 17.9f, 4, &lo, &hi, &step);
    CHECK(grt_near(step, 5.0f) && grt_near(lo, 0.0f) && grt_near(hi, 20.0f));
    ui_graph_nice_range(17.9f, 3.2f, 4, &lo, &hi, &step);   /* reversed: swapped */
    CHECK(grt_near(lo, 0.0f) && grt_near(hi, 20.0f));
    ui_graph_nice_range(5.0f, 5.0f, 4, &lo, &hi, &step);    /* no width: opened by a tenth */
    CHECK(lo < 5.0f && hi > 5.0f && lo >= 4.0f && hi <= 6.0f && step > 0.0f);
    ui_graph_nice_range(0.0f, 0.0f, 4, &lo, &hi, &step);    /* about zero: by 1 */
    CHECK(grt_near(lo, -1.0f) && grt_near(hi, 1.0f));
    ui_graph_nice_range(NAN, 2.0f, 4, &lo, &hi, &step);     /* not a number: 0 .. 1 */
    CHECK(grt_near(lo, 0.0f) && grt_near(hi, 1.0f) && step > 0.0f);
    ui_graph_nice_range(-1.0f, 1.0f, 0, &lo, &hi, &step);   /* lines below 1 are 1 */
    CHECK(lo <= -1.0f && hi >= 1.0f && step > 0.0f);
}

/* Fills the two series with a full lap of a slow swing and its speed. */
static void grt_fill(void)
{
    ui_series_clear(&g_grt_a);
    ui_series_clear(&g_grt_b);
    for (int i = 0; i < UI_SERIES_MAX + 37; i++) {
        ui_series_push(&g_grt_a, 3.0f * SDL_sinf((float)i * 0.05f));
        ui_series_push(&g_grt_b, 0.15f * SDL_cosf((float)i * 0.05f));
    }
}

/* One panel with a graph and a plot; 'r' NULL: a tick's pass. Returns the
 * panel's depth (how far its rows came). */
static float grt_pieces(Ui *ui, Renderer *r, const UiInput *in)
{
    ui_begin(ui, r, in, in != NULL ? 1.0f / 60.0f : 0.0f);
    ui_panel_begin_at(ui, vec2(GRT_X, GRT_Y), GRT_W, "GRAPHS");
    const UiSeries *const lines[2] = { &g_grt_a, &g_grt_b };
    const Color colors[2] = { { 1.0f, 0.6f, 0.2f, 1.0f }, { 0.3f, 0.8f, 1.0f, 1.0f } };
    ui_graph(ui, "SWING", lines, colors, 2, 0.0f, 0.0f, GRT_H);
    ui_plot_xy(ui, "PHASE", &g_grt_a, &g_grt_b, colors[0], 0.0f, 0.0f, 0.0f, 0.0f, GRT_H);
    const float depth = ui->panel.cursor - ui->panel.y;
    ui_end(ui);
    return depth;
}

static void test_pieces(void)
{
    grt_fill();
    Ui ui;
    UiStyle clean = ui_style_clean();
    clean.shadow = 0.0f;   /* the soft shadow reaches past the panel on purpose: this is about what is in it */
    ui_init(&ui, &clean);

    /* The tick's pass lays out the same rows, and draws nothing. */
    const UiInput none = { 0 };
    const float tick_depth = grt_pieces(&ui, NULL, &none);
    renderer_begin_collect(&g_grt_r, g_grt_batch, RENDERER_MAX_VERTICES);
    const float frame_depth = grt_pieces(&ui, &g_grt_r, NULL);
    CHECK(tick_depth > 2.0f * GRT_H && grt_near(tick_depth, frame_depth));
    const RendererStats st = renderer_stats(&g_grt_r);
    CHECK(st.dropped == 0);

    /* Two full series and a full trail: each at most UI_GRAPH_MAX_SEGMENTS
     * lines of 6 vertices, plus the grid, the words and the panel. */
    CHECK(st.vertices > 3u * 100u * 6u && st.vertices < 3u * UI_GRAPH_MAX_SEGMENTS * 6u + 6000u);

    /* Every vertex inside the panel (with the edge's smoothing rim). */
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_grt_r, 0, st.vertices, &lo, &hi));
    CHECK(lo.x >= GRT_X - 4.0f && hi.x <= GRT_X + GRT_W + 4.0f && lo.y >= GRT_Y - 4.0f);

    /* Empty, NULL and NaN series draw (grid and words only) with no trouble. */
    ui_series_clear(&g_grt_a);
    ui_series_clear(&g_grt_b);
    ui_series_push(&g_grt_b, NAN);
    renderer_begin_collect(&g_grt_r, g_grt_batch, RENDERER_MAX_VERTICES);
    CHECK(grt_near(grt_pieces(&ui, &g_grt_r, NULL), frame_depth));
    ui_begin(&ui, &g_grt_r, NULL, 0.0f);
    ui_panel_begin_at(&ui, vec2(GRT_X, GRT_Y), GRT_W, NULL);
    const UiSeries *const missing[1] = { NULL };
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    ui_graph(&ui, "NONE", missing, &white, 1, -1.0f, 1.0f, GRT_H);
    ui_plot_xy(&ui, "NONE", NULL, &g_grt_b, white, 0.0f, 0.0f, 0.0f, 0.0f, GRT_H);
    ui_end(&ui);
    CHECK(renderer_stats(&g_grt_r).dropped == 0 && renderer_stats(&g_grt_r).vertices > 0);

    /* With no panel open a graph does nothing. */
    renderer_begin_collect(&g_grt_r, g_grt_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_grt_r, NULL, 0.0f);
    ui_graph(&ui, "ALONE", missing, &white, 1, 0.0f, 0.0f, GRT_H);
    ui_end(&ui);
    CHECK(renderer_stats(&g_grt_r).vertices == 0);
}

int main(void)
{
    test_series();
    test_latest_finite();
    test_format();
    test_nice_step();
    test_nice_range();
    test_pieces();
    return test_finish();
}
