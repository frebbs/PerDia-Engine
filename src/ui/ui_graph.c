/* =============================================================================
 * ui/ui_graph.c: the graph pieces and their ring buffer of samples (see ui_graph.h)
 *
 * Three parts: the UiSeries (a ring: 'head' is where the next sample goes,
 * and once 'count' reaches UI_SERIES_MAX the oldest is the one at 'head'),
 * the nice numbers of a grid (pure arithmetic, tested on its own), and the
 * two pieces, which are written as every reading piece of ui_pieces.c is:
 * ask the layout for a box, leave if there is none, draw into it. The
 * drawing calls do nothing in a tick's pass (ui->r is NULL there), so a
 * graph costs a tick only its place in the panel.
 *
 * A plot's box is cut in two: a line of words on top (the label, the
 * latest values) and the plot under it, where a value v is drawn at
 *     y = bottom - (v - min) / (max - min) * height
 * (the picture's y grows downwards, so a bigger value is higher up).
 * ============================================================================= */

#include "ui/ui_graph.h"

#include <math.h>    /* floor, ceil, log10, pow, isfinite, NAN */
#include <stdio.h>   /* snprintf */
#include <string.h>  /* memset */
#include <SDL3/SDL.h>
#include "ui/ui_internal.h"

/* How many grid lines an axis is cut into when its range is found or
 * given; the inset of the plotted lines from the plot's edge; the size of
 * the grid's numbers against the style's small words; the lines'
 * thicknesses at the normal HUD size; how faint the grid is. */
static const int   GRID_LINES      = 4;
static const float PLOT_INSET      = 3.0f;
static const float GRID_TEXT_SHARE = 0.8f;
static const float DATA_THICKNESS  = 2.0f;
static const float GRID_THICKNESS  = 1.0f;
static const float GRID_ALPHA      = 0.3f;
static const float ZERO_ALPHA      = 0.75f;
static const float TRAIL_FLOOR     = 0.12f;   /* the oldest point of a trail keeps this share of its colour's alpha */
static const float MARK_SIZE       = 7.0f;    /* the newest point of a trail: a square this wide */

/* ---- The ring buffer ---------------------------------------------------------- */

void ui_series_clear(UiSeries *s)
{
    memset(s, 0, sizeof *s);   /* sizeof *s: the whole struct, the array inside it too */
}

void ui_series_push(UiSeries *s, float value)
{
    s->values[s->head] = value;
    s->head = (s->head + 1) % UI_SERIES_MAX;
    if (s->count < UI_SERIES_MAX) s->count++;
}

float ui_series_at(const UiSeries *s, int i)
{
    if (i < 0 || i >= s->count) return 0.0f;
    /* The oldest sample is 'count' slots behind the head. Adding
     * UI_SERIES_MAX before the % keeps the index from going negative. */
    const int oldest = (s->head - s->count + UI_SERIES_MAX) % UI_SERIES_MAX;
    return s->values[(oldest + i) % UI_SERIES_MAX];
}

float ui_series_latest(const UiSeries *s)
{
    return ui_series_at(s, s->count - 1);
}

bool ui_series_latest_finite(const UiSeries *s, float *value)
{
    for (int i = s->count - 1; i >= 0; i--) {   /* newest first: the first finite one found wins */
        const float v = ui_series_at(s, i);
        if (isfinite(v)) {
            *value = v;
            return true;
        }
    }
    return false;
}

bool ui_series_range(const UiSeries *s, int window, float *min, float *max)
{
    if (window <= 0 || window > s->count) window = s->count;
    bool found = false;
    float lo = 0.0f, hi = 0.0f;
    for (int i = s->count - window; i < s->count; i++) {
        const float v = ui_series_at(s, i);
        if (!isfinite(v)) continue;
        if (!found || v < lo) lo = v;
        if (!found || v > hi) hi = v;
        found = true;
    }
    if (found) {
        *min = lo;
        *max = hi;
    }
    return found;
}

/* ---- Nice numbers -------------------------------------------------------------- */

float ui_graph_nice_step(float span, int lines)
{
    if (!isfinite(span) || span <= 0.0f || lines < 1) return 0.0f;
    /* The raw step, as a mantissa 1 <= f < 10 times a power of ten; the
     * mantissa is rounded to the nearest of 1, 2, 5 and 10. In doubles: the
     * powers of ten of a float range are exact enough there. */
    const double raw = (double)span / (double)lines;
    const double power = pow(10.0, floor(log10(raw)));
    const double f = raw / power;
    const double nice = f < 1.5 ? 1.0 : f < 3.0 ? 2.0 : f < 7.0 ? 5.0 : 10.0;
    return (float)(nice * power);
}

void ui_graph_nice_range(float lo, float hi, int lines, float *min, float *max, float *step)
{
    if (!isfinite(lo) || !isfinite(hi)) {
        lo = 0.0f;
        hi = 1.0f;
    }
    if (lo > hi) {
        const float t = lo;
        lo = hi;
        hi = t;
    }
    if (hi - lo <= 0.0f) {
        const float open = lo != 0.0f ? SDL_fabsf(lo) * 0.1f : 1.0f;
        lo -= open;
        hi += open;
    }
    float s = ui_graph_nice_step(hi - lo, SDL_max(lines, 1));
    if (s <= 0.0f) s = 1.0f;   /* hi - lo overflowed a float: not a range worth a grid */
    *step = s;
    *min = (float)(floor((double)lo / s) * s);
    *max = (float)(ceil((double)hi / s) * s);
    if (*max <= *min) *max = *min + s;
}

/* ---- Drawing helpers -------------------------------------------------------- */

/* One axis of a plot: the range it shows and its grid's step. */
typedef struct GraphAxis {
    float min, max, step;
} GraphAxis;

/* The axis for 'min' .. 'max' as given (min < max: kept, with a nice step
 * for its grid) or found from 'lo' .. 'hi' (found false: no samples). */
static GraphAxis graph_axis(float min, float max, bool found, float lo, float hi)
{
    GraphAxis a;
    if (min < max && isfinite(min) && isfinite(max)) {
        a.min = min;
        a.max = max;
        a.step = ui_graph_nice_step(max - min, GRID_LINES);
    } else {
        if (!found) {
            lo = 0.0f;
            hi = 1.0f;
        }
        ui_graph_nice_range(lo, hi, GRID_LINES, &a.min, &a.max, &a.step);
    }
    return a;
}

/* Where 'v' lies along 'a', as a share 0 (min) .. 1 (max), clamped. */
static float axis_share(const GraphAxis *a, float v)
{
    return SDL_clamp((v - a->min) / (a->max - a->min), 0.0f, 1.0f);
}

void ui_graph_format(char *out, size_t size, float v)
{
    if (!isfinite(v)) {
        snprintf(out, size, "-");   /* printf would write "nan" or "inf": not a reading */
        return;
    }
    snprintf(out, size, "%.3g", (double)v);
}

/* 'v' as a grid line's number (ui_graph_format). A value within a millionth
 * of the step of zero is written 0, not -1e-09. */
static void graph_number(char *out, size_t size, float v, float step)
{
    if (SDL_fabsf(v) < step * 1e-6f) v = 0.0f;
    ui_graph_format(out, size, v);
}

/* The line on top of a plot's box: the label (dim, on the left) and, from
 * the right edge leftwards, 'count' values in their colours (NaN: a dash,
 * for "no value"; ui_graph_format). Returns the
 * line's height (scaled). */
static float graph_head(Ui *ui, UiRect at, const char *label, const float *values, const Color *colors, int count)
{
    const float size = ui->style.text_small * ui_internal_scale(ui);
    const float head = ui_internal_line(ui, ui->style.text_small);
    const float y = ui_internal_text_y((UiRect){ at.x, at.y, at.w, head }, size);
    float right = at.x + at.w;
    for (int i = count - 1; i >= 0; i--) {
        char text[32];
        graph_number(text, sizeof text, values[i], 0.0f);
        const float width = ui_internal_text_width(ui, text, size);
        ui_internal_text(ui, text, vec2(right, y), size, FONT_ALIGN_RIGHT, colors[i], 0.0f);
        right -= width + size;
    }
    ui_internal_text(ui, label, vec2(at.x, y), size, FONT_ALIGN_LEFT, ui->style.dim, SDL_max(right - at.x, size));
    return head;
}

/* The grid lines of one axis across the plot 'p' (vertical: lines across
 * at heights; else lines up at places across), the zero line brighter,
 * and their numbers beside them, small. 'keep_bottom': the numbers of the
 * lines across stay above the bottom edge's row, where the numbers of the
 * lines up go (a plot with both). */
static void graph_grid(Ui *ui, UiRect p, const GraphAxis *a, bool vertical, bool keep_bottom)
{
    if (ui->r == NULL || a->step <= 0.0f) return;
    const float s = ui_internal_scale(ui);
    const float size = ui->style.text_small * GRID_TEXT_SHARE * s;
    const Color faint = ui->style.panel_edge, dim = ui->style.dim;
    const double first = ceil((double)a->min / a->step), last = floor((double)a->max / a->step);
    const int lines = (int)SDL_min(last - first, (double)UI_GRAPH_MAX_GRID);   /* (whole lines: a counter, not a float) */
    for (int i = 0; i <= lines; i++) {
        const double k = first + (double)i;
        const float v = (float)(k * a->step);
        const bool zero = SDL_fabsf(v) < a->step * 1e-6f;
        Color c = zero ? dim : faint;
        c.a *= zero ? ZERO_ALPHA : GRID_ALPHA;
        const float t = axis_share(a, v);
        char text[32];
        graph_number(text, sizeof text, v, a->step);
        if (vertical) {
            const float y = p.y + p.h - t * p.h;
            renderer_line(ui->r, vec2(p.x, y), vec2(p.x + p.w, y), GRID_THICKNESS * s, c);
            const float lowest = p.y + p.h - size * (keep_bottom ? 2.6f : 1.0f) - 2.0f * s;
            const float ty = SDL_clamp(y - size * 1.4f, p.y + 2.0f * s, lowest);
            ui_internal_text(ui, text, vec2(p.x + 4.0f * s, ty), size, FONT_ALIGN_LEFT, dim, 0.0f);
        } else {
            const float x = p.x + t * p.w;
            renderer_line(ui->r, vec2(x, p.y), vec2(x, p.y + p.h), GRID_THICKNESS * s, c);
            const float tx = SDL_clamp(x + 3.0f * s, p.x + 2.0f * s, p.x + p.w - size * 3.0f);
            ui_internal_text(ui, text, vec2(tx, p.y + p.h - size - 3.0f * s), size, FONT_ALIGN_LEFT, dim, 0.0f);
        }
    }
}

/* The box of a graph piece in the open panel: a line of words and 'height'
 * (scaled) for the plot. w 0: no panel is open. */
static UiRect graph_place(Ui *ui, float height)
{
    ui_internal_count(ui);
    const float s = ui_internal_scale(ui);
    return ui_internal_place(ui, ui_internal_line(ui, ui->style.text_small) + SDL_max(height, 0.0f) * s);
}

/* The plot under the head line 'head' tall: its background drawn, and the
 * box the lines are drawn in (inset from its edge) returned. */
static UiRect graph_plot_box(Ui *ui, UiRect at, float head)
{
    const UiRect back = { at.x, at.y + head, at.w, at.h - head };
    ui_internal_box(ui, back, ui->style.bar_back);
    const float inset = PLOT_INSET * ui_internal_scale(ui);
    return (UiRect){ back.x + inset, back.y + inset, back.w - 2.0f * inset, back.h - 2.0f * inset };
}

/* ---- ui_graph --------------------------------------------------------------- */

/* One series' line in the plot 'p': its newest sample at the right edge,
 * 'dx' across between two samples, every 'stride'-th sample. */
static void graph_series(Ui *ui, UiRect p, const GraphAxis *a, const UiSeries *series, float dx, int stride, Color color)
{
    const float thick = DATA_THICKNESS * ui_internal_scale(ui);
    bool have = false;
    Vec2 prev = vec2(0.0f, 0.0f);
    for (int back = 0; back < series->count; back += stride) {
        const float v = ui_series_at(series, series->count - 1 - back);
        if (!isfinite(v)) {
            have = false;   /* the line breaks over a sample that is not a number */
            continue;
        }
        const Vec2 at = vec2(p.x + p.w - (float)back * dx, p.y + p.h - axis_share(a, v) * p.h);
        if (have) renderer_line(ui->r, prev, at, thick, color);
        prev = at;
        have = true;
    }
}

void ui_graph(Ui *ui, const char *label, const UiSeries *const *series, const Color *colors, int series_count,
              float min, float max, float height)
{
    const UiRect at = graph_place(ui, height);
    if (at.w <= 0.0f || ui->r == NULL) return;   /* a tick's pass: the place was all it needed */
    series_count = SDL_clamp(series_count, 0, UI_GRAPH_MAX_SERIES);

    /* The range from every series, and the longest one's count. */
    bool found = false;
    float lo = 0.0f, hi = 0.0f, latest[UI_GRAPH_MAX_SERIES] = { 0.0f };   /* (zeroed: an optimising build cannot see the loop fills what is read) */
    int longest = 0;
    for (int i = 0; i < series_count; i++) {
        latest[i] = NAN;   /* no finite sample (or no series): a dash on the top line */
        if (series[i] != NULL) ui_series_latest_finite(series[i], &latest[i]);
        float a, b;
        if (series[i] == NULL || !ui_series_range(series[i], 0, &a, &b)) continue;
        lo = found ? SDL_min(lo, a) : a;
        hi = found ? SDL_max(hi, b) : b;
        found = true;
        longest = SDL_max(longest, series[i]->count);
    }
    const GraphAxis axis = graph_axis(min, max, found, lo, hi);

    const float head = graph_head(ui, at, label, latest, colors, series_count);
    const UiRect p = graph_plot_box(ui, at, head);
    graph_grid(ui, p, &axis, true, false);
    if (longest < 2) return;
    const float dx = p.w / (float)(longest - 1);
    const int stride = SDL_max(1, (longest - 1 + UI_GRAPH_MAX_SEGMENTS - 1) / UI_GRAPH_MAX_SEGMENTS);
    for (int i = 0; i < series_count; i++) {
        if (series[i] != NULL) graph_series(ui, p, &axis, series[i], dx, stride, colors[i]);
    }
}

/* ---- ui_plot_xy ---------------------------------------------------------- */

/* The trail of 'n' paired points, newest first, every 'stride'-th, fading
 * towards the oldest; then the newest marked with a small square, on top. */
static void plot_trail(Ui *ui, UiRect p, const GraphAxis *ax, const GraphAxis *ay, const UiSeries *x, const UiSeries *y,
                       int n, int stride, Color color)
{
    const float s = ui_internal_scale(ui);
    bool have = false, marked = false;
    Vec2 prev = vec2(0.0f, 0.0f), mark = vec2(0.0f, 0.0f);
    for (int back = 0; back < n; back += stride) {
        const float vx = ui_series_at(x, x->count - 1 - back), vy = ui_series_at(y, y->count - 1 - back);
        if (!isfinite(vx) || !isfinite(vy)) {
            have = false;
            continue;
        }
        const Vec2 at = vec2(p.x + axis_share(ax, vx) * p.w, p.y + p.h - axis_share(ay, vy) * p.h);
        if (have) {
            Color c = color;
            c.a *= TRAIL_FLOOR + (1.0f - TRAIL_FLOOR) * (1.0f - (float)back / (float)n);
            renderer_line(ui->r, prev, at, DATA_THICKNESS * s, c);
        } else if (back == 0) {
            mark = at;
            marked = true;
        }
        prev = at;
        have = true;
    }
    const float m = MARK_SIZE * s;
    if (marked) ui_internal_box(ui, (UiRect){ mark.x - m * 0.5f, mark.y - m * 0.5f, m, m }, ui->style.value);
}

/* The newest of the 'n' paired samples whose x and y are both finite (the
 * point the trail marks, or the newest left after a gap), into 'pair';
 * NaN, NaN (dashes on the top line) when there is none. */
static void plot_newest_pair(const UiSeries *x, const UiSeries *y, int n, float pair[2])
{
    pair[0] = pair[1] = NAN;
    for (int back = 0; back < n; back++) {
        const float vx = ui_series_at(x, x->count - 1 - back), vy = ui_series_at(y, y->count - 1 - back);
        if (isfinite(vx) && isfinite(vy)) {
            pair[0] = vx;
            pair[1] = vy;
            return;
        }
    }
}

void ui_plot_xy(Ui *ui, const char *label, const UiSeries *x, const UiSeries *y, Color color,
                float x_min, float x_max, float y_min, float y_max, float height)
{
    const UiRect at = graph_place(ui, height);
    if (at.w <= 0.0f || ui->r == NULL) return;

    const int n = (x != NULL && y != NULL) ? SDL_min(x->count, y->count) : 0;
    float lo_x = 0.0f, hi_x = 0.0f, lo_y = 0.0f, hi_y = 0.0f;
    const bool found_x = n > 0 && ui_series_range(x, n, &lo_x, &hi_x);
    const bool found_y = n > 0 && ui_series_range(y, n, &lo_y, &hi_y);
    const GraphAxis ax = graph_axis(x_min, x_max, found_x, lo_x, hi_x);
    const GraphAxis ay = graph_axis(y_min, y_max, found_y, lo_y, hi_y);

    float newest[2];
    plot_newest_pair(x, y, n, newest);
    const Color colors[2] = { color, color };
    const float head = graph_head(ui, at, label, newest, colors, 2);
    const UiRect p = graph_plot_box(ui, at, head);
    graph_grid(ui, p, &ay, true, true);
    graph_grid(ui, p, &ax, false, false);
    if (n < 1) return;
    const int stride = SDL_max(1, (n - 1 + UI_GRAPH_MAX_SEGMENTS - 1) / UI_GRAPH_MAX_SEGMENTS);
    plot_trail(ui, p, &ax, &ay, x, y, n, stride, color);
}
