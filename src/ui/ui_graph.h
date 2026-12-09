/* =============================================================================
 * ui/ui_graph.h: graphs among the interface's pieces: numbers over time
 *
 * Two READING pieces for ui/ui.h's panels, and the small store of samples
 * they read:
 *   UiSeries     a RING BUFFER of the last UI_SERIES_MAX numbers of one
 *                quantity (a reading taken once a tick: a speed, an energy,
 *                a count). Pushing past the end overwrites the oldest, so
 *                it never grows and never allocates.
 *   ui_graph     one or more series drawn as lines against time, the newest
 *                at the right edge: the label and the latest values above,
 *                faint grid lines at "nice" numbers (1, 2 or 5 times a power
 *                of ten) with their values, and the zero line brighter.
 *   ui_plot_xy   two series drawn against EACH OTHER: sample i of one is the
 *                x, sample i of the other the y. A trail that fades from the
 *                oldest point to the newest, which is marked: a path in a
 *                plane, or a PHASE PORTRAIT (a position against its speed,
 *                where a damped swing is an inward spiral).
 *
 * Both pieces take a range; a range with min >= max is found from the
 * samples (AUTO-RANGING), widened out to the grid's nice numbers so the
 * lines do not crowd the edges. The arithmetic of those numbers is pure
 * and public (ui_graph_nice_step, ui_graph_nice_range), so a host can label
 * an axis of its own the same way.
 *
 * How they are drawn: renderer lines, in the Ui's layer (ui/ui.h, WHICH
 * LAYER): in the interface's layer they are smoothed at the edges and
 * stay sharp at any resolution. Like every reading piece they take their
 * place in a tick's pass and draw only in a frame's pass, so the same
 * function of pieces serves both (ui/ui.h, THE TICK AND THE FRAME). A
 * NaN or an infinite sample is left out: the line breaks there.
 *
 * Ownership: a UiSeries is a plain value of fixed size (about 2 KB), owned
 * by whoever keeps it (a World, a lab's state, a static); it holds no
 * pointer, so it may be copied, compared byte for byte or saved. The
 * pieces BORROW the series and the colours for their call and keep
 * nothing. Depends on no game: a host links it from the library perdia.
 *
 * Example (from labs/game/lab_graph.c):
 *     // The update, once a tick: the newest samples.
 *     ui_series_push(&s->position, s->x);
 *     ui_series_push(&s->velocity, s->v);
 *
 *     // The pieces, called from both passes:
 *     const UiSeries *const lines[2] = { &s->position, &s->velocity };
 *     const Color colors[2] = { POSITION_COLOR, VELOCITY_COLOR };
 *     ui_graph(ui, "POSITION AND VELOCITY", lines, colors, 2, 0.0f, 0.0f, GRAPH_HEIGHT);
 *     ui_plot_xy(ui, "PHASE PORTRAIT: VELOCITY AGAINST POSITION", &s->position, &s->velocity, PHASE_COLOR,
 *                0.0f, 0.0f, 0.0f, 0.0f, PHASE_HEIGHT);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>    /* size_t */
#include "render/renderer.h"   /* Color */
#include "ui/ui.h"

/* How many samples a UiSeries holds: at one a tick (60 a second) a little
 * over eight seconds. */
enum { UI_SERIES_MAX = 512 };

/* The most line segments one series is drawn with. A series with more
 * samples than that is drawn from every second (third...) sample: a
 * plot a few hundred units wide shows no more, and the batch of a frame
 * (RENDERER_MAX_VERTICES) is shared with everything else. On purpose:
 * a spike one sample wide may then fall between two drawn samples. */
enum { UI_GRAPH_MAX_SEGMENTS = 256 };

/* The most series one ui_graph draws (more are left out). */
enum { UI_GRAPH_MAX_SERIES = 8 };

/* The most grid lines one axis is drawn with (and that ui_graph_nice_step
 * is asked for, at most). */
enum { UI_GRAPH_MAX_GRID = 12 };

/* A ring buffer of samples: 'values' is filled from index 0 up; once it is
 * full, 'head' (the slot the next push writes) goes round and overwrites
 * the oldest. Zeroed, it is empty. Read it through the functions: the
 * oldest sample is not values[0] once it has gone round. */
typedef struct UiSeries {
    float values[UI_SERIES_MAX];   /* the samples, in ring order (an array inside the struct: copied with it) */
    int   count;                   /* how many are held, 0 .. UI_SERIES_MAX */
    int   head;                    /* where the next one goes, 0 .. UI_SERIES_MAX - 1 */
} UiSeries;

/* Empties '*s' (every byte zeroed, so two empty series are equal). */
void ui_series_clear(UiSeries *s);

/* Adds 'value' as the newest sample; when full, the oldest is dropped.
 * Any float is kept, NaN too (it is left out when drawn and ranged). */
void ui_series_push(UiSeries *s, float value);

/* Sample 'i' counted from the OLDEST held (0) to the newest (count - 1).
 * 'i' out of that range: 0. */
float ui_series_at(const UiSeries *s, int i);

/* The newest sample; 0 when empty. It may be NaN or an infinity (any float
 * is kept): ui_series_latest_finite is the one to print. */
float ui_series_latest(const UiSeries *s);

/* The newest FINITE sample (NaN and infinities skipped, newest first),
 * written to '*value'. False, and '*value' left alone, when the series holds
 * no finite sample. What the graphs' top line shows, so that a value that
 * went bad for a moment does not print "nan". */
bool ui_series_latest_finite(const UiSeries *s, float *value);

/* 'v' as the graphs write a value: three significant figures (12.3, 0.00456,
 * 1.2e+06), and a dash "-" for NaN or an infinity (plain ASCII, never "nan"
 * or "inf"). 'out' is 'size' bytes (16 hold any). Pure. */
void ui_graph_format(char *out, size_t size, float v);

/* The smallest and largest of the newest 'window' samples (window 0 or
 * less, or more than are held: all of them), finite ones only. False, and
 * '*min' and '*max' left alone, when there is no finite sample there. */
bool ui_series_range(const UiSeries *s, int window, float *min, float *max);

/* The gap between grid lines that cuts 'span' into about 'lines' parts and
 * is a NICE number: 1, 2 or 5 times a power of ten (span 10, 5 lines: 2;
 * span 0.7, 4 lines: 0.2). 0 when 'span' is not a positive finite number
 * or 'lines' is less than 1. Pure. */
float ui_graph_nice_step(float span, int lines);

/* Widens 'lo' .. 'hi' out to whole multiples of a nice step about 'lines'
 * of which cover it, and writes the range and the step. A range of no
 * width (lo == hi) is first opened by a tenth of its size either way (by 1
 * about zero); lo > hi are swapped; a NaN or an infinity gives 0 .. 1.
 * '*min' < '*max' and '*step' > 0 always. Pure. */
void ui_graph_nice_range(float lo, float hi, int lines, float *min, float *max, float *step);

/* A GRAPH AGAINST TIME, as a row of the open panel ('height' units tall
 * for the plot, scaled with the HUD, plus a line of words above it):
 * 'label' and the newest finite value of each series (in its colour; a
 * dash when it has none) on the top line, then each of 'series_count' series (at most UI_GRAPH_MAX_SERIES; 'series': an array of that
 * many pointers, each may be NULL) drawn as a line in 'colors[i]' (an
 * array as long: BORROWED), the newest sample at the right edge, one
 * sample's step across being the width over the longest series' count.
 * The plot runs from 'min' at the bottom to 'max' at the top (min >= max:
 * from all the series' samples, ui_graph_nice_range); a sample outside is
 * drawn at the edge. Grid lines at nice numbers, faint, with their values
 * at the left; the zero line brighter when zero is inside. A reading
 * piece: it takes its place in a tick's pass and draws in a frame's. */
void ui_graph(Ui *ui, const char *label, const UiSeries *const *series, const Color *colors, int series_count,
              float min, float max, float height);

/* A PLOT OF ONE SERIES AGAINST ANOTHER, as a row of the open panel like
 * ui_graph: the point (x's sample, y's sample), paired from the newest
 * backwards (as many as the shorter series holds), joined into a trail
 * in 'color' that fades towards the oldest, the newest point marked.
 * 'x_min' .. 'x_max' across and 'y_min' .. 'y_max' up (either pair with
 * min >= max: found from its samples). Grid lines at nice numbers both
 * ways, the zero lines brighter; the label and the newest pair with both
 * values finite on the top line (dashes when there is none). 'x' or 'y' NULL: an empty plot. */
void ui_plot_xy(Ui *ui, const char *label, const UiSeries *x, const UiSeries *y, Color color,
                float x_min, float x_max, float y_min, float y_max, float height);
