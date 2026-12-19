/* =============================================================================
 * app/viewer.h: the viewer's state and the functions that act on it
 *
 * A blank start for a VIEWER: a program that shows something and lets the
 * person look at it, with no menus, no saves and no game rules round it. It
 * runs on the engine's host runtime (core/host.h: a window, the GPU, a
 * fixed-step loop and raw input), and shows ONE object lit by a sun in the
 * engine's lit pass (render3d/depth3d.h), an orbit camera round it
 * (render3d/orbitcam3d.h), a CLOCK that turns the object and can be
 * paused, slowed and sped up, and a small readout in the engine's interface
 * (ui/ui.h). What the viewer is to show is decided in DESIGN.md and built
 * from here.
 *
 * Three files:
 *   viewer.c       the PURE part: the state's start, one tick (the keys, the
 *                  camera, the clock), the clock's steps and its text. No
 *                  window and no GPU: the tests run it headless;
 *   viewer_draw.c  what one frame shows: the scene (the camera's eye, the
 *                  sun, the sky), the object's faces, the readout. The faces
 *                  go into any Depth3, a collecting one too, so the tests
 *                  check the drawing headless as well;
 *   main.c         the program: the command line, the host, the lit pass,
 *                  the loop's callbacks.
 *
 * THE TICK AND THE FRAME (core/host.h). Every tick (60 a second) reads that
 * tick's input and moves the state on by exactly 1/60 s; every frame draws
 * the state, blended 'alpha' of the way from the last tick to this one, so
 * the picture is smooth at any frame rate while the state only ever moves
 * in whole ticks. The same input gives the same state on every machine.
 *
 * Ownership: a Viewer is the caller's (main.c keeps one in a static; the
 * Ui inside it is a few kilobytes). Nothing here allocates; every function
 * borrows its pointers for the length of the call.
 *
 * Example (from app/main.c):
 *     static Viewer viewer;
 *     viewer_start(&viewer);
 *     viewer_tick(&viewer, &host->input, dt);        // each tick
 *     viewer_scene(&viewer, alpha, &scene);          // each frame
 *     viewer_draw_object(&depth, &viewer, alpha);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include "core/host.h"
#include "render3d/depth3d.h"
#include "render3d/orbitcam3d.h"
#include "ui/ui.h"

/* The window's title and the readout's heading. */
#define VIEWER_TITLE "PerDia Host Starter"

/* THE CLOCK: the time of what is shown, in seconds, apart from the real
 * time of the computer. Each tick moves it on by the tick's length times
 * 'rate' (unless paused); 'prev_seconds' is where it stood a tick before,
 * so a frame can blend the two. A value: zeroed it reads 0 s, rate 0. */
typedef struct ViewerClock {
    double seconds;        /* the time shown, seconds from the start */
    double prev_seconds;   /* the same, one tick ago (the frame's blend) */
    double rate;           /* seconds shown for each real second: 1 real time, 2 twice as fast */
    bool   paused;         /* true: the time shown stands still; the camera still moves */
} ViewerClock;

/* The clock's rates, each a power of two. Tuned, not derived: from a
 * sixty-fourth of real time up to about twelve days a second. A project
 * whose subject moves on another scale changes them. */
#define VIEWER_RATE_MIN (1.0 / 64.0)
#define VIEWER_RATE_MAX 1048576.0   /* 2^20 */

/* The whole state of the viewer. */
typedef struct Viewer {
    OrbitCam3   cam;        /* the camera round the object: a value, with last tick's numbers */
    ViewerClock clock;
    Ui          ui;         /* the readout: its tick pass says whether the pointer is over a panel */
    bool        hud;        /* H shows and hides the readout */
    float       frame_ms;   /* the frame's time, smoothed (main.c measures it; the readout shows it) */
} Viewer;

/* The first state: the camera three-quarters on, a few sizes away; the
 * clock at 0 s, real time, running; the readout shown. */
void viewer_start(Viewer *v);

/* One tick of 'dt' seconds with this tick's input 'in': the readout's tick
 * pass (so a drag or a wheel over a panel is the panel's), then the keys
 * (Space pauses, the comma and the full stop slow the clock and speed it
 * up, H hides the readout), the camera (a left-button drag and the arrows
 * turn it, the wheel and + and - zoom), then the clock. Esc and F11 are the
 * program's (main.c), not the state's. */
void viewer_tick(Viewer *v, const HostInput *in, float dt);

/* The clock moved on by 'dt' real seconds (nothing while paused), its
 * last value kept in prev_seconds. Pure. */
void viewer_clock_tick(ViewerClock *c, double dt);

/* The next rate up from 'rate' (twice it, at most VIEWER_RATE_MAX) and the
 * next down (half, at least VIEWER_RATE_MIN). Pure. */
double viewer_rate_faster(double rate);
double viewer_rate_slower(double rate);

/* The time shown 'alpha' (0..1) of the way from the last tick to this one. Pure. */
double viewer_clock_at(const ViewerClock *c, float alpha);

/* The clock's rate as the readout writes it ("x1", "x1/4", "x1024",
 * "paused") into 'out' of 'size' bytes. Pure. */
void viewer_rate_text(const ViewerClock *c, char *out, size_t size);

/* ---- The frame (viewer_draw.c) --------------------------------------------- */

/* How far round its upright axis the object has turned at the time shown,
 * 'alpha' of the way through the tick: radians, 0 .. 2 pi. Pure. */
float viewer_object_turn(const Viewer *v, float alpha);

/* The scene of the frame: the camera 'alpha' of the way through the tick,
 * the sun, the sky, the ambient light. Pure (fills '*scene'). */
void viewer_scene(const Viewer *v, float alpha, Depth3Scene *scene);

/* The object's faces into 'd', between the caller's depth3_begin and
 * depth3_end (a collecting Depth3 in the tests). */
void viewer_draw_object(Depth3 *d, const Viewer *v, float alpha);

/* The readout's pieces: called in the tick's pass and the frame's (ui/ui.h,
 * "THE TICK AND THE FRAME"). Keeps nothing. */
void viewer_hud(const Viewer *v, Ui *ui);
