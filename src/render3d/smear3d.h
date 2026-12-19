/* =============================================================================
 * render3d/smear3d.h: fast movers, a body that moves too far in a frame to be
 * seen as one, drawn as a smear
 *
 * WHY. A body that moves many of its own widths between two frames, drawn
 * where it is at each, jumps: the eye keeps the last few places at once and
 * sees a row of copies (a planet sped up eight times shows ten or more). A
 * camera shows no copies: its shutter is open for the whole frame, and the
 * body leaves a STREAK along the path it took, its light spread over the
 * streak. That is what is drawn here.
 *
 * THE RULE (numbers TUNED for the screen, the law is not):
 *   - a body that moved no more than SMEAR3_START of its widths since the
 *     frame before is drawn PLAIN (its places from frame to frame touch or
 *     nearly, and read as motion);
 *   - past that it is a SMEAR: soft points of light half a radius apart
 *     along the path it really took since the frame before (newest first),
 *     each its own radius wide;
 *   - LIGHT IS KEPT. A smear 'length' long of a body of radius r is a capsule
 *     of area 2 r L + pi r^2 against the body's pi r^2, so each part of it
 *     shines pi r^2 / (2 r L + pi r^2) of the body's light per area (as a
 *     camera's pixel is lit for the share of the exposure the body covers
 *     it). Over the first SMEAR3_START widths past the start the share goes
 *     straight from 1 to the law's, so nothing jumps (there the total is more
 *     than the body's: TUNED, not claimed);
 *   - A FLOOR for a NAMED body: the law alone leaves a body going a whole lap
 *     in a frame a few per cent of its light per area, lost on the screen; a
 *     body the person must find (a planet with a name) is drawn at least
 *     SMEAR3_FLOOR of it (TUNED). A crowd keeps the law exactly (its light
 *     adds up over thousands).
 * A smear never covers more than the path given: a caller hands at most one
 * lap of an orbit (a whole lap lit is what a long exposure shows).
 *
 * THE FRAME'S INTERVAL (Smear3Clock). The path runs from the moment the frame
 * before showed to the moment this one shows. Where the state is writable
 * before a frame, the caller notes the frame's moment: smear3_note; the span
 * is then smear3_span (0 when the time stands, paused, or when this frame
 * was not noted: a headless test draws everything plain).
 *
 * A FEW BODIES, ON THE CPU (Smear3): a handful of named bodies is made here,
 * a few hundred points each, sent to one small GPU buffer (OWNED by the
 * Smear3: made on first use, freed by smear3_release) and drawn in one call
 * (render3d/depth3d_points.h: their light adds, so a smear hides nothing
 * behind it, as a blur does not).
 *
 * A CROWD, ON THE GPU. Thousands of bodies are smeared by a compute shader
 * that writes the same points straight into a point buffer, nothing listed
 * by the CPU. One thread a point (SAMPLES points a body); a body's thread k
 * carries the body's state back by k / (SAMPLES - 1) of the span along its
 * own path (on a Kepler ellipse: the f and g functions), stops at the path's
 * length / (radius / 2) points, and gives each the light smear3_light gives
 * (times an exposure, TUNED, for a crowd seen as a whole); a body under
 * smear3_plain_arc is one point. The span and the plain arc are the uniforms
 * the CPU hands it from the same clock and rule as here.
 *
 * Ownership: a Smear3 OWNS its GPU buffer; nothing else is kept. The paths
 * are read during the call only. A Smear3 is some 270 KB: keep it in static
 * or allocated state, not on the stack.
 *
 * Example:
 *     smear3_note(&clock, now);                       // before the frame, the state writable
 *     smear3_begin(&s, d);
 *     smeared[i] = smear3_add(&s, path, n, radius, light, SMEAR3_FLOOR);
 *     if (!smear3_send(&s, d)) ...                    // every body plain this frame
 *     smear3_draw(&s, d);                             // in the lit pass; a body not smeared drawn plain
 *     smear3_release(&s, d);                          // before the pass goes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render3d/depth3d_points.h"

/* The widths a body may move in a frame and still be drawn plain, and the
 * least share of its light a named body's smear keeps (both TUNED). */
#define SMEAR3_START 3.0f
#define SMEAR3_FLOOR 0.25f

/* The most points of one Smear3's frame, and of one body's smear. */
enum {
    SMEAR3_POINTS = 8192,       /* the most points of one Smear3's frame (all its bodies) */
    SMEAR3_BODY_POINTS = 1024,  /* the most one body's smear may take */
};

/* ---- The law (pure: tests/test_smear3d.c) ---------------------------------------- */

/* The longest path (world) a body of 'radius' is drawn plain over: SMEAR3_START widths. */
float smear3_plain_arc(float radius);
/* The share of a body's light per area its smear of 'length' (world) is drawn with: 1 up to the plain
 * arc, then straight down to pi r^2 / (2 r L + pi r^2) over the next as much, then that. */
float smear3_light(float length, float radius);
/* A path's length (its points in order). */
float smear3_length(const Vec3 *path, int count);
/* A body's smear as soft points along 'path' (newest first, 'count' places), into 'out' (at most 'room'):
 * points half a radius apart (fewer, farther apart, when 'room' is short), each 'radius' wide, their light
 * 'light' (the body's own as seen) times max(smear3_light, 'floor') per area. A point's light falls as
 * (1 - q)^3 with q the square of the distance from its middle over its radius: along a line through its
 * middle that sums to 32/35 of its radius, so points 'gap' apart give the middle line light x 32/35 radius
 * / gap, which their light is divided by. Returns how many: 0 when the path is no longer than the plain
 * arc (the body is drawn plain then). */
int smear3_points(const Vec3 *path, int count, float radius, Color light, float floor, Depth3Point *out, int room);

/* ---- The frame's interval ------------------------------------------------------------ */

/* When the last two frames showed (smear3_note). */
typedef struct Smear3Clock {
    double shown;   /* the moment the last frame showed (the caller's own time unit) */
    double from;    /* the moment the frame before it showed: this frame's smears start here */
} Smear3Clock;

/* In 'prepare': this frame shows the moment 'now'. */
void smear3_note(Smear3Clock *c, double now);
/* The time this frame's smears cover, back from 'now': 0 when the time stands or the frame was not noted. */
double smear3_span(const Smear3Clock *c, double now);

/* ---- A few bodies, on the CPU, drawn from one buffer --------------------------------- */

/* A frame's smears of a few bodies, and the GPU buffer they are drawn from. */
typedef struct Smear3 {
    SDL_GPUBuffer *buffer;                    /* OWNED: SMEAR3_POINTS points (made on first use) */
    Depth3Point    up[SMEAR3_POINTS];    /* this frame's points, made on the CPU */
    int            filled;                    /* points in 'up' */
    int            drawn;                     /* points in the buffer to draw (0: none) */
    bool           live;                      /* a GPU to send to this frame */
    bool           failed;                    /* the GPU refused once: no smears from then on */
} Smear3;

/* A new frame's set, empty ('d' the lit pass; with no GPU nothing will be smeared). */
void smear3_begin(Smear3 *s, Depth3 *d);
/* A body's smear along 'path' (smear3_points). True: it is smeared (do not draw it plain); false:
 * draw it plain (too slow, no GPU, or no room left). */
bool smear3_add(Smear3 *s, const Vec3 *path, int count, float radius, Color light, float floor);
/* Sends the frame's points up. False: the GPU failed (and every body must be drawn plain this frame). */
bool smear3_send(Smear3 *s, Depth3 *d);
/* Draws the points sent (in 'draw'). */
void smear3_draw(const Smear3 *s, Depth3 *d);
/* Frees the buffer ('d' may be NULL: then only forgotten). */
void smear3_release(Smear3 *s, Depth3 *d);
