/* =============================================================================
 * render3d/kepler_cloud3d.h: a CLOUD of small bodies on Kepler orbits (up to
 * a few million asteroids, comets, belt objects), placed at a date by a
 * compute shader and drawn as points of light, the CPU listing nothing per
 * body per frame
 *
 * WHAT IT IS FOR. A body on an orbit is never moved tick by tick: its place
 * is worked out from the date alone (render3d/kepler.h, in doubles, for a
 * few named bodies). For a catalogue of half a million asteroids that is
 * too much for the CPU every frame, and a buffer of half a million points
 * copied to the GPU every frame is worse. Here the ORBITS go to the GPU
 * once; whenever the date changes, one dispatch of a compute shader
 * (assets/shaders/engine_kepler3d.comp, one thread a body) solves Kepler's
 * equation for every body and writes its place, its colour and its light
 * straight into a point buffer, which the lit pass draws as it is
 * (render3d/depth3d_points.h). When the date stands, nothing runs at all.
 *
 * A BODY (KeplerBody3, 48 bytes: three vec4, std430). Its orbit by its two
 * axes (render3d/kepler.h, KeplerAxes) already turned into the caller's
 * axes and units, then its clock and its look:
 *     p[0..2] = a P   (to the nearest point, as long as the semi-major axis)   p[3] = e
 *     q[0..2] = a sqrt(1 - e^2) Q (square to it, the way it goes)              q[3] = n, the mean motion, radians a day
 *     m[0] = M0, the mean anomaly at the epoch (radians)    m[1] = the epoch, days after the layout's zero
 *     m[2] = H, the absolute magnitude                      m[3] = the kind, a small whole number (as a float)
 * Its place at the date D (days after the same zero) is
 *     p (cos E - e) + q sin E,   E - e sin E = M0 + n (D - epoch)
 * relative to the orbit's focus (its star). The layout and its order are
 * the ones a solar-system data library packs on the CPU (three vec4 of
 * floats a body), so such a packing is copied in as it is; with the elements
 * alone, kepler_cloud3_pack makes one. "Days" may be any unit of time, the
 * same for n, the epochs and the date.
 *
 * WHAT A BODY LOOKS LIKE is the caller's (KeplerCloud3Look), not classes
 * named here: its COLOUR is its kind's in a palette of up to
 * KEPLER_CLOUD3_KINDS colours ('other' for a kind past it); its LIGHT is
 *     gain x 10^(-slope (H - h_zero)),  kept between 'least' and 'most'
 * (light reflected by a body goes as 10^(-0.4 H): slope 0.4 is the true
 * law; a smaller slope shows the small ones more, and the picture should
 * say so); every point has the same radius (in the layout's units: the
 * lit pass draws it no smaller than its 'min_pixels', dimmed for it).
 *
 * FLOAT, AND ITS LIMIT. The GPU works in floats (the sums are in
 * engine_kepler3d.glsl, which the test compiles as C and holds to
 * kepler_cloud3_point_cpu, the double-precision reference). Places are good
 * to 6e-7 of an orbit's size at e = 0, 1e-6 at 0.5 and 3.6e-6 just under
 * 0.99 (the test measures it; a GPU's coarser sin and cos may add up to
 * about 1e-3, kepler_cloud3_check reads a GPU's places back and says).
 * Towards e = 1 Kepler's equation near the nearest point grows too
 * ill-conditioned for float, and the solver is shown good only below
 * KEPLER_CLOUD3_MAX_E. So a body with e >= KEPLER_CLOUD3_MAX_E (0.99), e < 0 or e not a
 * number is REFUSED: written as a point of no light, never drawn in a wrong
 * place (kepler_cloud3_body_ok says which; an upload counts them in
 * 'rejected'). Such a body (a long-period comet) is the caller's to place on
 * the CPU in doubles (kepler.h) and draw as a point set of its own.
 * THE DATE goes to the GPU as two floats (kepler_cloud3_date: hi + lo), and
 * the time since each body's epoch is (hi - epoch) + lo, exact when the
 * epochs are near the date; so pick the layout's zero freely (J2000), but
 * keep the epochs near the dates shown (osculating elements of the
 * catalogue's own epoch are). See the .glsl for the numbers.
 *
 * WHEN IN THE FRAME. kepler_cloud3_place records the dispatch on the frame's
 * command buffer (renderer_frame_commands, render/renderer.h) BEFORE
 * depth3_begin; then the set from kepler_cloud3_points goes to depth3_points
 * between depth3_begin and depth3_end. It dispatches only when the date
 * (compared exactly, a double) or the bodies or the look changed since the
 * last placing; a date that stands costs nothing.
 *
 * OWNERSHIP. A KeplerCloud3 is the caller's (a plain struct: keep it in
 * static or allocated state; about 1 KB). It OWNS its compute pipeline and
 * its two GPU buffers (the orbits, 48 bytes a body, and the points, 32),
 * made by kepler_cloud3_init for 'capacity' bodies and freed by
 * kepler_cloud3_release before the pass is shut down. Bodies handed to an
 * upload are copied at once (the caller's array may go). Nothing is
 * allocated in a frame.
 *
 * THE GPU IT NEEDS: storage buffers up to 96 MB (KEPLER_CLOUD3_MAX bodies;
 * Vulkan guarantees 128 MiB a binding), groups of 256 threads.
 *
 * TESTS AND HEADLESS. With no GPU (a collecting pass: the tests) init makes
 * nothing and returns false, an upload still counts what it was given (and
 * its refusals), kepler_cloud3_place does nothing and the set has a NULL
 * buffer, which a collecting pass keeps all the same. The maths is checked
 * headless against known answers (tests/test_kepler_cloud3d.c); a GPU's own
 * results are read back and compared by kepler_cloud3_check (the KEPLER
 * CLOUD lab shows it).
 *
 * Example (from labs/game/lab_kepler_cloud.c):
 *     ok = kepler_cloud3_init(&g_cloud, d, BODIES);                       // once, on the pass's device
 *     kepler_cloud3_set_look(&g_cloud, &look);                             // palette, light law, radius
 *     (void)kepler_cloud3_upload(&g_cloud, d, bodies, BODIES);            // copied: the array may go
 *     ...   // each frame, before depth3_begin:
 *     (void)kepler_cloud3_place(&g_cloud, renderer_frame_commands(r), days);   // only if the date moved
 *     ...   // between depth3_begin and depth3_end:
 *     Depth3Points set = kepler_cloud3_points(&g_cloud);
 *     set.offset = sun_at; set.scale = SCALE; set.min_pixels = 0.8f;
 *     (void)depth3_points(d, &set);
 *     ...   // the GPU shutdown:
 *     kepler_cloud3_release(&g_cloud, d);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/gpu_compute.h"         /* GpuCompute: the placing shader */
#include "render3d/depth3d_points.h"    /* Depth3Point, Depth3Points: what it writes and how it is drawn */
#include "render3d/kepler.h"            /* KeplerAxes: an orbit by its axes */

enum {
    KEPLER_CLOUD3_KINDS = 32,                /* colours a palette holds (KEPLER3_KINDS in the shader) */
    KEPLER_CLOUD3_BODY_BYTES = 48,           /* bytes a body: three vec4 */
    KEPLER_CLOUD3_MAX = 2 * 1024 * 1024,     /* bodies a cloud may hold (96 MB of orbits: under 128 MiB a binding) */
    KEPLER_CLOUD3_THREADS = 256,             /* the shader's group */
    KEPLER_CLOUD3_CHECK_MAX = 65536,         /* bodies kepler_cloud3_check reads back, at most */
};
/* The most eccentric orbit placed on the GPU: at and above it, refused (see FLOAT, above). */
#define KEPLER_CLOUD3_MAX_E 0.99f

/* One body as the GPU reads it (the layout above). */
typedef struct KeplerBody3 {
    float p[4];   /* xyz: a P (the caller's axes and units); w: e */
    float q[4];   /* xyz: a sqrt(1 - e^2) Q; w: n, radians a day */
    float m[4];   /* x: M0 (radians); y: the epoch (days after the layout's zero); z: H; w: the kind */
} KeplerBody3;
_Static_assert(sizeof(KeplerBody3) == KEPLER_CLOUD3_BODY_BYTES, "engine_kepler3d.comp: a body is three vec4");

/* How the bodies look. Zero it, then fill what is needed: a zero gain is
 * dark; a zero 'most' leaves the light law unkept. */
typedef struct KeplerCloud3Look {
    float  palette[KEPLER_CLOUD3_KINDS][3];   /* kind k's colour (rgb, HDR) */
    Uint32 kinds;                             /* how many of 'palette' are used (at most KEPLER_CLOUD3_KINDS) */
    float  other[3];                          /* the colour of a kind at or past 'kinds' (or below 0) */
    float  radius;                            /* every point's radius, the layout's units */
    float  gain;                              /* the light law (above): times this */
    float  slope;                             /* ... 10^(-slope (H - h_zero)): 0.4 is reflected light's own */
    float  h_zero;                            /* ... the H that shines 'gain' */
    float  least, most;                       /* ... kept between these when 'most' is above 0 */
} KeplerCloud3Look;

/* A cloud: its GPU objects and what they hold. Zero it or kepler_cloud3_init
 * it; read its fields, change them only through the functions. */
typedef struct KeplerCloud3 {
    GpuCompute       place;        /* OWNED: engine_kepler3d.comp's pipeline */
    SDL_GPUBuffer   *orbits;       /* OWNED: 'capacity' bodies */
    SDL_GPUBuffer   *points;       /* OWNED: 'capacity' Depth3Points, written by the shader */
    Uint32           capacity;     /* bodies the buffers hold */
    Uint32           count;        /* bodies of the last upload */
    Uint32           rejected;     /* of them, how many are not drawn (kepler_cloud3_body_ok false) */
    KeplerCloud3Look look;
    double           placed_days;  /* the date the points hold, when 'placed' */
    bool             placed;       /* the points hold 'placed_days' for these bodies and this look */
} KeplerCloud3;

/* What kepler_cloud3_check found. */
typedef struct KeplerCloud3Check {
    Uint32 compared;       /* bodies read back and compared */
    double place_error;    /* the largest |GPU place - CPU place| / a (its semi-major axis) */
    double light_error;    /* the largest |GPU light - CPU light| / CPU light, over rgb */
    Uint32 wrong_refusals; /* bodies drawn that should not be, or not drawn that should */
} KeplerCloud3Check;

/* Zeroes '*c', then on d's device loads the placing shader and makes the two
 * buffers for 'capacity' bodies (1 to KEPLER_CLOUD3_MAX). False (logged
 * unless there is simply no GPU) and nothing made on failure or with no GPU;
 * the cloud then still counts uploads (headless). */
bool kepler_cloud3_init(KeplerCloud3 *c, Depth3 *d, Uint32 capacity);

/* Releases what init made and zeroes '*c' (safe on a zeroed one). Before the
 * pass ('d') is shut down. */
void kepler_cloud3_release(KeplerCloud3 *c, Depth3 *d);

/* The look from now on (copied; 'kinds' kept to KEPLER_CLOUD3_KINDS). A
 * look that differs from the one held makes the next placing run. */
void kepler_cloud3_set_look(KeplerCloud3 *c, const KeplerCloud3Look *look);

/* The cloud's bodies from now on: 'count' (at most its capacity) copied from
 * 'bodies' to the GPU at once (on a command buffer of its own, run before
 * any frame submitted after it), and counted ('count', 'rejected') even with
 * no GPU. The next placing runs. False if 'count' is over the capacity (then
 * nothing changes), or nothing could be sent (no GPU: counted all the same). */
bool kepler_cloud3_upload(KeplerCloud3 *c, Depth3 *d, const KeplerBody3 *bodies, Uint32 count);

/* Places every body at 'days' (after the layout's zero) on 'cmd' (the frame's
 * command buffer: before depth3_begin), if the date, the bodies or the look
 * changed since the last placing. True when the points hold 'days' after
 * the call (placed now or before); false with no command buffer (no GPU),
 * no pipeline or no bodies. */
bool kepler_cloud3_place(KeplerCloud3 *c, SDL_GPUCommandBuffer *cmd, double days);

/* A point set of the cloud's bodies for depth3_points (render3d/depth3d_points.h):
 * its buffer (NULL with no GPU), its count, brightness 1. The caller sets
 * the rest: 'offset' (the focus, the star, in the view's space), 'scale'
 * (the layout's unit in the view's), 'min_pixels'. */
Depth3Points kepler_cloud3_points(const KeplerCloud3 *c);

/* ---- Pure (the tests check them; the shader does the same sums in float) ---- */

/* True if the GPU places (and draws) this body: 0 <= e < KEPLER_CLOUD3_MAX_E. */
bool kepler_cloud3_body_ok(const KeplerBody3 *b);

/* A body from its orbit's axes (kepler_axes_from_elements, already in the
 * caller's axes and units), its mean anomaly 'mean' at its 'epoch' (days
 * after the layout's zero), its mean motion 'motion' (radians a day), its H
 * and its kind. Narrowed to floats once, here. */
void kepler_cloud3_pack(const KeplerAxes *axes, double mean, double epoch, double motion, float h, int kind,
                        KeplerBody3 *out);

/* The date 'days' as the shader gets it: out[0] = the nearest float, out[1]
 * = what that left out (so out[0] + out[1] is 'days' to about 10^-14 of it). */
void kepler_cloud3_date(double days, float out[2]);

/* The body's place at 'days' worked out in doubles from its (float) layout:
 * the reference the shader is held to. (0, 0, 0) for a refused body. */
DVec3 kepler_cloud3_place_cpu(const KeplerBody3 *b, double days);

/* The point the shader writes for this body at 'days' under 'look', worked
 * out in doubles (kepler_cloud3_place_cpu, the light law, the palette) and
 * narrowed at the end. A refused body: all zeros. */
Depth3Point kepler_cloud3_point_cpu(const KeplerCloud3Look *look, const KeplerBody3 *b, double days);

/* ---- A check on a real GPU (a lab, a tool: it waits for the GPU) ------------ */

/* Places the cloud at 'days' on a command buffer of its own, waits, reads
 * back the first min(count, KEPLER_CLOUD3_CHECK_MAX) points and compares
 * them with kepler_cloud3_point_cpu of 'bodies' (the same array that was
 * uploaded, BORROWED for the call). Allocates the read-back for the call.
 * False if there is no GPU, no pipeline, nothing to compare or the GPU
 * refused; '*out' then holds what was found up to there. */
bool kepler_cloud3_check(KeplerCloud3 *c, SDL_GPUDevice *gpu, const KeplerBody3 *bodies, double days,
                         KeplerCloud3Check *out);
