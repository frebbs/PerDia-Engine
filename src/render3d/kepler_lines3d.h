/* =============================================================================
 * render3d/kepler_lines3d.h: ORBITS DRAWN AS LINES in the lit pass, a few
 * dozen to a few hundred closed ellipses, as thin on the screen from a
 * planet's side as from far outside the system
 *
 * WHAT IT IS. Each orbit is an ellipse round its focus given by its axes
 * (render3d/kepler.h, KeplerAxes: from a, e, i, node and the argument of
 * the nearest point by kepler_axes_from_elements, or straight from P and
 * Q) and a colour. The orbits are cut into 'segments' points each, at even
 * steps of the ECCENTRIC anomaly (an ellipse is as curved at both ends of
 * its long axis, and even steps of E put as many points at each end; even
 * steps of the angle round the focus would crowd the near end and starve
 * the far one), worked out in doubles and kept in ONE point buffer on the
 * GPU, drawn as ONE set of lines (render3d/depth3d_points.h, "LINES": runs
 * of 'segments' points, closed): one draw call for every orbit.
 *
 * REDRAWN ONLY WHEN THEY CHANGE. kepler_lines3_set compares an orbit with
 * the one it holds and marks it only if it differs; kepler_lines3_upload
 * works out the points of the marked orbits again and sends the buffer, and
 * does nothing when none is marked. A frame whose orbits stand costs one
 * draw and no copy.
 *
 * READABLE FROM FAR. A line's half width is its set's 'min_pixels' at any
 * distance (the points' radius is 0: a line of constant ANGLE on the
 * screen; render3d/depth3d_points.h, LINES). kepler_lines3_half_pixels
 * turns an angle (radians across the whole line) into it for a picture.
 *
 * PRECISION. The points are floats in the caller's unit, relative to their
 * focus: good to about 6e-8 of the orbit's size (Neptune's, 30 AU: some
 * 300 km), and the chord between two points bows inside the true ellipse
 * by about a (pi / segments)^2 / 2 at most (with 2048 a lap, 1.2e-6 a: for
 * the Earth's orbit some 180 km, under 3% of the Earth's radius). The
 * focus is the set's 'offset' (the star relative to the eye, worked out by
 * the caller in doubles); for orbits round different moving focuses
 * (moons round their planets) give the set a chunk table of one row an
 * orbit ('chunk_points' = 'segments'): each orbit is then drawn round its
 * own row.
 *
 * OWNERSHIP. A KeplerLines3 is the caller's (about 20 KB: keep it in static
 * or allocated state). It OWNS a CPU array of the points (allocated ONCE by
 * kepler_lines3_init, orbits_max x segments x 32 bytes) and the GPU buffer
 * of the same size; kepler_lines3_release frees both, before the pass is
 * shut down. Nothing is allocated after init.
 *
 * TESTS AND HEADLESS. Everything but the copy to the GPU runs with no GPU:
 * the points are worked out the same (the tests read them), and the set
 * has a NULL buffer, which a collecting pass keeps all the same.
 *
 * Example (from labs/game/lab_kepler_cloud.c):
 *     ok = kepler_lines3_init(&g_lines, d, PLANETS, ORBIT_SEGMENTS);      // once
 *     ...   // when an orbit may have changed (cheap when it has not):
 *     (void)kepler_lines3_set(&g_lines, i, &axes, color);
 *     (void)kepler_lines3_upload(&g_lines, d);                            // before or in the frame
 *     ...   // between depth3_begin and depth3_end:
 *     Depth3Points lines = kepler_lines3_points(&g_lines);
 *     lines.offset = sun_at; lines.scale = SCALE; lines.min_pixels = kepler_lines3_half_pixels(LINE_ANGLE, d->width, fov);
 *     (void)depth3_points(d, &lines);
 *     ...   // the GPU shutdown:
 *     kepler_lines3_release(&g_lines, d);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/color.h"
#include "render3d/depth3d_points.h"   /* Depth3Point, Depth3Points: the buffer and its set of lines */
#include "render3d/kepler.h"           /* KeplerAxes */

enum {
    KEPLER_LINES3_MAX_ORBITS = 256,       /* orbits a KeplerLines3 holds */
    KEPLER_LINES3_MIN_SEGMENTS = 8,       /* points an orbit, the fewest ... */
    KEPLER_LINES3_MAX_SEGMENTS = 8192,    /* ... and the most */
};

/* One orbit: its axes (relative to its focus, the caller's units) and its line's light (rgb x a, HDR). */
typedef struct KeplerLine3 {
    KeplerAxes axes;
    Color      color;
} KeplerLine3;

/* The orbits, their points and their buffer. kepler_lines3_init it; read
 * its fields, change them only through the functions. */
typedef struct KeplerLines3 {
    KeplerLine3    line[KEPLER_LINES3_MAX_ORBITS];   /* the orbits held, 'count' of them */
    bool           stale[KEPLER_LINES3_MAX_ORBITS];  /* this orbit's points are to be worked out again */
    Uint32         count;          /* orbits held */
    Uint32         orbits_max;     /* orbits the arrays have room for */
    Uint32         segments;       /* points an orbit */
    Depth3Point   *points;         /* OWNED (init): orbits_max x segments, orbit i from i x segments */
    SDL_GPUBuffer *buffer;         /* OWNED: the same on the GPU (NULL with no GPU) */
    bool           dirty;          /* something to send */
} KeplerLines3;

/* Zeroes '*l' and makes room for 'orbits_max' (1 to KEPLER_LINES3_MAX_ORBITS)
 * orbits of 'segments' points (KEPLER_LINES3_MIN_SEGMENTS to _MAX_SEGMENTS):
 * the CPU array always, the GPU buffer when 'd' has a GPU. False (logged)
 * for sizes out of range or an allocation that failed (then nothing is
 * kept); a missing GPU is not a failure. */
bool kepler_lines3_init(KeplerLines3 *l, Depth3 *d, Uint32 orbits_max, Uint32 segments);

/* Frees what init made and zeroes '*l' (safe on a zeroed one). */
void kepler_lines3_release(KeplerLines3 *l, Depth3 *d);

/* Orbit 'i' from now on: 'i' below 'count' replaces one, 'i' equal to it
 * adds one (up to orbits_max). Marked to be worked out again only if it
 * differs from the one held. False (nothing changed) for 'i' past 'count'
 * or past the room, or axes that are not an ellipse (e outside 0 <= e < 1). */
bool kepler_lines3_set(KeplerLines3 *l, Uint32 i, const KeplerAxes *axes, Color color);

/* Keeps the first 'count' orbits (fewer than held: the rest are dropped). */
void kepler_lines3_keep(KeplerLines3 *l, Uint32 count);

/* Works out the points of every marked orbit again and, if any changed,
 * sends the held orbits' points to the GPU (on a command buffer of its own,
 * run before any frame submitted after it). True when the GPU holds the
 * orbits as they are (sent now or before); false with no GPU (the points
 * are still worked out) or if the copy failed (tried again next call). */
bool kepler_lines3_upload(KeplerLines3 *l, Depth3 *d);

/* The set of lines for depth3_points: the buffer (NULL with no GPU), the
 * held orbits' points as closed runs of 'segments', brightness 1. The
 * caller sets 'offset' (the focus in the view's space), 'scale' and
 * 'min_pixels' (the half width), or a chunk table of one row an orbit. */
Depth3Points kepler_lines3_points(const KeplerLines3 *l);

/* ---- Pure ---------------------------------------------------------------------- */

/* Fills 'out' (the caller's, 'segments' of them) with the orbit's points
 * at E = 2 pi k / segments (k from 0: the nearest point first), worked out
 * in doubles and narrowed once, radius 0, the colour's rgb and a. */
void kepler_lines3_fill(const KeplerLine3 *line, Uint32 segments, Depth3Point *out);

/* The half width in pixels ('min_pixels') of a line 'angle' radians across
 * for a picture 'width' pixels wide seen with the horizontal field of view
 * 'fov_x' (a line 0.0007 rad wide in a 1920-pixel picture 60 degrees
 * across: about 0.6 pixel each side). */
float kepler_lines3_half_pixels(float angle, Uint32 width, float fov_x);
