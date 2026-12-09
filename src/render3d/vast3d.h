/* =============================================================================
 * render3d/vast3d.h: a camera and places across vast ranges of scale
 *
 * WHAT IT IS FOR. A world where the eye goes from a box hundreds of
 * megaparsecs across (1e25 m) into one galaxy (1e21 m), into a star cluster
 * (1e17 m), down to a star and its planets (1e11 m) and a planet (1e7 m):
 * eighteen powers of ten, with no shaking, no surfaces fighting in the depth
 * buffer and nothing popping in or out. Four pieces:
 *   1. PLACES IN TWO LEVELS (Vast3Pos): an anchor and an offset, both in
 *      doubles. A double keeps 16 digits: at 1e20 m from the origin the
 *      nearest doubles are 16 km apart, so one double cannot place a planet
 *      1 m from the eye there. A place near its own anchor (a planet's
 *      anchor is its star) keeps every digit of its offset, and the
 *      difference of two places with the same anchor is exact.
 *   2. THE CAMERA (Vast3Camera): it looks at a TARGET from a distance, and
 *      keeps the LOGARITHM of that distance. Every zoom (a wheel notch, a
 *      held key) adds to the logarithm, so it multiplies the distance by a
 *      factor: the zoom feels the same at 1 km as at 1 Mpc, the speed is
 *      proportional to the distance. The change is EASED (it follows its
 *      goal with a time constant, in the logarithm). A zoom may keep a
 *      point still under the pointer, and a FLIGHT takes the camera from
 *      one target and distance to another along the path that zooms out,
 *      pans and zooms in again (van Wijk and Nuij, below).
 *   3. DRAWING RELATIVE TO THE EYE, IN UNITS OF THE VIEW (Vast3View): what
 *      is drawn goes to the float lit pass as (place - eye) / unit, the
 *      difference taken in the two-level doubles first, with the unit the
 *      camera's distance to its target. The eye is (0, 0, 0) and the target
 *      one unit ahead: what is looked at is near 1, and a float's 7 digits
 *      are spent where the eye is. Things far off are distance / unit units
 *      away (a box 1e23 m off seen from a planet 3e7 m away: 3e15 units),
 *      exact to a float's share of that distance, which is all a far thing
 *      needs; a shader that SQUARES such a length can still overflow a float
 *      (3e38) past about 1e19 units, so the lit pass's own sums take lengths,
 *      not squares, for what may be far (the point sets do).
 *      Scaling the whole scene about the eye does not change the picture
 *      (the same directions, the same angular sizes), only the numbers it
 *      is drawn from. The lit pass's depth is already "reversed" with no far
 *      plane in a float depth texture (render3d/depth3d.h, DEPTH): its
 *      precision is the same at every distance, so the near plane is a fixed
 *      share of the distance to the target (VAST3_NEAR_SHARE) and nothing
 *      fights. render3d/depth3d_vast.h hands a view to a Depth3Scene and
 *      gives a point set (render3d/depth3d_points.h) its offset and scale.
 *   4. SCALE LAYERS AND THE SCALE BAR: a host says which length scale each
 *      of its layers shows (a cosmic web at 1e24 m, a cluster at 1e17 m ...)
 *      and gets a weight 0..1 for each from the view's scale, cross-faded
 *      smoothly in the logarithm: it draws only the layers with weight and
 *      fades them in and out. vast3_scale_bar makes the bar a map has
 *      ("1 kpc", "200 AU", "5 ly").
 *
 * ANCHORS, AND REBASING THE CAMERA. A place is only as exact as its offset
 * is small: an offset of 1.7e22 m is good to 2e6 m. The camera's target
 * moves (a zoom at the pointer slides it towards what is pointed at; a
 * flight carries it from one end to the other), and it stays on the anchor
 * it had, so a zoom from the whole box down to a planet would leave the
 * target 1.7e22 m from its anchor and the view shaking by kilometres. So a
 * host DECLARES its anchors (the origin, each cluster's middle, each star)
 * and calls vast3_camera_rebase_nearest every tick after vast3_camera_tick:
 * the target, the last tick's target and the point a zoom keeps still move
 * onto the declared anchor nearest the target once it is less than half as
 * far as their own (the half: no flapping between two anchors equally far).
 * A rebase costs a double's rounding of the anchors' difference, once (2e6 m
 * from the origin to a star 1.4e22 m out, while the view is wider than
 * that); from then on the target keeps every digit round its new anchor.
 * vast3_camera_rebase moves it onto a given anchor.
 *
 * PRECISION, what is guaranteed (the tests and the lab VAST SCALE check it):
 * a place 1 m from the eye at 1e20 m from the origin (both anchored on the
 * same anchor) reaches the lit pass within 1e-6 m of where it is; a place
 * that only one double held would be up to 8 km out, and move in 16 km steps
 * as the eye moves. A point set drawn through a frame (vast3_points_frame) is
 * good to about 1e-7 of its frame's distance from the eye plus its own size,
 * in floats: put what is near the eye in a frame near the eye (a star's
 * planets in the star's frame, not the cluster's). A set too big for one
 * frame (a galaxy seen from one of its stars) is split into CHUNKS, each
 * with a frame of its own (render3d/depth3d_vast.h, vast3_points_chunks).
 *
 * THE FLIGHT ("Smooth and efficient zooming and panning", J. J. van Wijk and
 * W. A. A. Nuij, IEEE InfoVis 2003). With w the width of the view and u the
 * way along the line between the two targets, the path that looks smoothest
 * zooms out while it pans and in again as it arrives (the paper's optimal
 * path, where moving across the view and zooming each cost what they look
 * like they cost). In closed form:
 *     b0 = (w1^2 - w0^2 + rho^4 u1^2) / (2 w0 rho^2 u1),  r0 = -asinh(b0)
 *     b1 = (w1^2 - w0^2 - rho^4 u1^2) / (2 w1 rho^2 u1),  r1 = -asinh(b1)
 *     S  = (r1 - r0) / rho                                 (the path's length)
 *     w(s) = w0 cosh(r0) / cosh(rho s + r0)
 *     u(s) = (w0 / rho^2) sinh(rho s) / cosh(rho s + r0)
 * (the paper's u(s), cosh(r0) tanh(rho s + r0) - sinh(r0), written as one
 * quotient: the paper's form takes two numbers of the size of u1 from each
 * other at the start and loses every digit of a small w0). The second half of
 * the way is worked from the far end (the same formulas on the path flown
 * backwards), so the arrival is as exact as the start. With no way to pan
 * (u1 within a millionth of the view) it is a pure zoom: w = w0 e^(+-rho s),
 * S = |ln(w1 / w0)| / rho. rho = sqrt(2) (VAST3_FLIGHT_RHO), the value the
 * paper's viewers liked best: a larger one zooms out further. The time along
 * the path is eased in and out (a smoothstep of the clock), and the flight
 * lasts S / speed seconds, between VAST3_FLIGHT_MIN_TIME and _MAX_TIME.
 *
 * UNITS: metres for every length, seconds, radians. The camera's yaw and
 * pitch are View3's (render3d/view3d.h; basis3_from_yaw_pitch_roll): yaw 0
 * looks north (+z), pitch above 0 looks down.
 *
 * OWNERSHIP: every type here is a plain value the caller owns (a Vast3Camera
 * lives in the host's state: no pointer, nothing allocated; it may be
 * copied, compared byte for byte and replayed). Pure functions of their
 * arguments, except those that change the camera their pointer names.
 *
 * Example (from labs/game/lab_vast_scale.c):
 *     vast3_camera_init(&s->cam, box_middle, BOX_DISTANCE, 0.6f, 0.45f);
 *     // a tick: the wheel zooms at the pointer, the camera eases on
 *     const Vast3View v = vast3_camera_view(&s->cam, 1.0f);
 *     vast3_camera_zoom_at(&s->cam, in->wheel * ZOOM_PER_NOTCH, vast3_view_pointer_point(&v, pointer));
 *     vast3_camera_tick(&s->cam, t->dt);
 *     (void)vast3_camera_rebase_nearest(&s->cam, ANCHORS, ANCHOR_COUNT);
 *     // a frame: the scene and a point set in units of the view
 *     const Vast3View view = vast3_camera_view(&s->cam, alpha);
 *     vast3_scene(&view, &scene);
 *     vast3_points_frame(&view, cluster_middle, CLUSTER_UNIT, &stars);
 *     vast3_layer_weights(LAYERS, LAYER_COUNT, view.dist, LAYER_BAND, weights);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/dvec3.h"
#include "render3d/orient3d.h"   /* Basis3 */

/* ---- Places in two levels ------------------------------------------------- */

/* A place: 'anchor' + 'local', each in doubles (metres). The anchor is
 * usually the middle of whatever the place belongs to (a star for its
 * planets, a cluster for its stars), the same for everything near it. */
typedef struct Vast3Pos {
    DVec3 anchor;
    DVec3 local;
} Vast3Pos;

/* The place 'local' from 'anchor'. */
static inline Vast3Pos vast3_pos(DVec3 anchor, DVec3 local)
{
    return (Vast3Pos){ anchor, local };
}

/* The place 'p' moved by 'd' (added to its offset: the anchor stays). */
static inline Vast3Pos vast3_pos_move(Vast3Pos p, DVec3 d)
{
    return (Vast3Pos){ p.anchor, dvec3_add(p.local, d) };
}

/* From 'b' to 'a', in doubles: (a.anchor - b.anchor) + (a.local - b.local).
 * Exact to a double's rounding of the anchors' difference and of the
 * offsets' difference: with one anchor the first is exactly 0. */
DVec3 vast3_pos_sub(Vast3Pos a, Vast3Pos b);

/* The place as one DVec3 (anchor + local): what is lost is what this header
 * is for. For a readout, or a place far from everything. */
DVec3 vast3_pos_world(Vast3Pos p);

/* The same place on another anchor: local = (p.anchor - anchor) + p.local. */
Vast3Pos vast3_pos_rebase(Vast3Pos p, DVec3 anchor);

/* The share 't' of the way from 'a' to 'b', on a's anchor (t = 0: exactly a)
 * or, for t of a half and above, on b's (t = 1: exactly b). */
Vast3Pos vast3_pos_lerp(Vast3Pos a, Vast3Pos b, double t);

/* ---- The camera ------------------------------------------------------------- */

/* The near plane as a share of the distance to the target, the field of
 * view a camera starts with, and how near level the pitch may come to
 * straight down or up (radians). The share is small because the reversed
 * float depth keeps its precision at any ratio of near to far. */
#define VAST3_NEAR_SHARE  1e-4
#define VAST3_FOV_X       1.1f
#define VAST3_PITCH_LIMIT 1.55f
/* rho of the flight, its least and most seconds, and the speed a flight
 * gets when it is given none (path lengths a second: a zoom by e^(rho) each). */
#define VAST3_FLIGHT_RHO      1.41421356237309505
#define VAST3_FLIGHT_MIN_TIME 0.6
#define VAST3_FLIGHT_MAX_TIME 9.0
#define VAST3_FLIGHT_SPEED    4.0

/* A flight under way (vast3_camera_fly_to fills it; the camera steps it). */
typedef struct Vast3Flight {
    Vast3Pos from, to;        /* the targets at its ends */
    DVec3    dir;             /* from 'from' to 'to', length 1 (zero for a pure zoom) */
    DVec3    shift;           /* how far 'to' has moved since (vast3_camera_fly_follow): added as it arrives */
    double   u1;              /* metres between the targets */
    double   w0, w1;          /* the view's width at each end, metres */
    double   r0, r1, length;  /* the path's constants and its length S (above) */
    double   time, duration;  /* seconds flown, seconds it lasts */
    float    yaw0, pitch0, yaw1, pitch1;   /* turned from the first pair to the second on the way */
    bool     active;
} Vast3Flight;

/* The camera: a target, the logarithm of the distance to it, and a turn.
 * prev_* hold the last tick's, for drawing between ticks. */
typedef struct Vast3Camera {
    Vast3Pos target, prev_target;
    double   log_dist, prev_log_dist;   /* ln(metres to the target) */
    double   log_goal;                  /* where the zoom eases to */
    double   log_min, log_max;          /* the nearest and farthest it may go */
    float    yaw, pitch, prev_yaw, prev_pitch;
    float    fov_x;                     /* the horizontal field of view, radians */
    float    ease;                      /* seconds: the zoom's time constant (0: no easing) */
    Vast3Pos zoom_at;                   /* the place a zoom keeps still on the screen ... */
    bool     zooming_at;                /* ... while this is set */
    bool     zoomed_at;                 /* the last tick scaled the target about zoom_at (the view blends it so) */
    Vast3Flight flight;
} Vast3Camera;

/* A camera looking at 'target' from 'dist' metres, turned by 'yaw' and
 * 'pitch'; no easing under way. Nearest 1 m, farthest 1e27 m, the field of
 * view VAST3_FOV_X, a zoom's time constant 0.12 s: change the fields after. */
void vast3_camera_init(Vast3Camera *c, Vast3Pos target, double dist, float yaw, float pitch);

/* Zoom IN by 'amount' (a natural log: 0.25 brings the goal 22 % nearer;
 * below 0 zooms out). The goal moves at once and the camera eases after it.
 * Ends a flight and a zoom at a point; an amount of 0 does nothing at all. */
void vast3_camera_zoom(Vast3Camera *c, double amount);

/* The same, keeping 'point' where it is on the screen while the camera
 * eases (the target and the eye move towards it as the distance shrinks,
 * away as it grows). 'point': vast3_view_pointer_point, under the pointer. */
void vast3_camera_zoom_at(Vast3Camera *c, double amount, Vast3Pos point);

/* Turns by 'yaw' and 'pitch' radians (pitch kept within VAST3_PITCH_LIMIT
 * of level). Ends a flight; no turn (0, 0) does nothing at all. */
void vast3_camera_turn(Vast3Camera *c, float yaw, float pitch);

/* A new target at once, the distance and turn kept. A host riding with a
 * moving thing calls it every tick AFTER vast3_camera_tick, with the thing's
 * place at this tick: the tick has kept the last one in prev_target, so a
 * frame between ticks blends the target as the thing's own place is blended,
 * and the thing stays still on the screen. Ends a zoom at a point. */
void vast3_camera_follow(Vast3Camera *c, Vast3Pos target);

/* Begins a flight to 'target', 'dist' metres from it, turned to 'yaw' and
 * 'pitch', at 'speed' path lengths a second (0 or less: VAST3_FLIGHT_SPEED).
 * Returns its duration, seconds. */
double vast3_camera_fly_to(Vast3Camera *c, Vast3Pos target, double dist, float yaw, float pitch, double speed);

/* The flight's goal has moved to 'target' (a planet on its orbit): the rest
 * of the way bends to it, more as the flight arrives, and ends on it. */
void vast3_camera_fly_follow(Vast3Camera *c, Vast3Pos target);

/* True while a flight is under way. */
bool vast3_camera_flying(const Vast3Camera *c);

/* True when the last flight ended by arriving (false while one is under way,
 * and when a zoom or a turn ended it on the way). */
bool vast3_camera_arrived(const Vast3Camera *c);

/* Moves the target, the last tick's target and the point a zoom keeps still
 * onto 'anchor' (the same places, other anchor: vast3_pos_rebase). */
void vast3_camera_rebase(Vast3Camera *c, DVec3 anchor);

/* Of the host's 'count' declared 'anchors', rebases onto the one nearest the
 * target when it is less than half as far as the target's own anchor; call
 * every tick after vast3_camera_tick (ANCHORS, above). True if it rebased. */
bool vast3_camera_rebase_nearest(Vast3Camera *c, const DVec3 *anchors, int count);

/* One tick of 'dt' seconds: the flight on, or the zoom eased towards its
 * goal (in the logarithm: the distance changes by the same factor in the
 * same time at every scale). */
void vast3_camera_tick(Vast3Camera *c, float dt);

/* The distance to the target now, metres. */
double vast3_camera_dist(const Vast3Camera *c);

/* ---- The flight's path (pure; the tests and the lab check them) ----------- */

/* A flight from target 'from' seen 'w0' metres wide to 'to' seen 'w1' wide
 * (the turn: yaw0 .. yaw1 and so on, set by the caller). */
Vast3Flight vast3_flight_plan(Vast3Pos from, double w0, Vast3Pos to, double w1);

/* Where the path is at 's' (0 .. f->length): the target '*target' and the
 * view's width (returned, metres). */
double vast3_flight_at(const Vast3Flight *f, double s, Vast3Pos *target);

/* ---- A view for one frame --------------------------------------------------- */

/* Everything a frame draws from: the eye and the target (two-level places),
 * the turn, the distance between them and the drawing's unit. */
typedef struct Vast3View {
    Vast3Pos eye, target;
    Basis3   basis;   /* right, up, forward: the way it looks */
    double   dist;    /* metres from the eye to the target */
    double   unit;    /* metres one drawing unit is: the distance, so the target is 1 ahead */
    float    fov_x;
} Vast3View;

/* The view between the last tick and this one ('alpha' 0 .. 1). */
Vast3View vast3_camera_view(const Vast3Camera *c, float alpha);

/* A place as the lit pass takes it: (p - eye) / unit, in floats. */
Vec3 vast3_view_place(const Vast3View *v, Vast3Pos p);

/* A length in drawing units: metres / unit. */
float vast3_view_length(const Vast3View *v, double metres);

/* Metres one pixel covers at the target's distance, for a picture 'width'
 * pixels wide: what a scale bar needs. */
double vast3_view_metres_per_pixel(const Vast3View *v, float width);

/* The way through the screen point 'at' (the 1920 x 1080 game area, y down)
 * from the eye, in the world: length 1. */
DVec3 vast3_view_ray(const Vast3View *v, Vec2 at);

/* The place under the screen point 'at' on the plane through the target
 * square to the view: what a zoom at the pointer keeps still. On the eye's
 * anchor (the target's: rebase it, ANCHORS above). A pixel's ray is only as
 * fine as a float pixel (1e-4 of one): to zoom at a thing picked far off,
 * give vast3_camera_zoom_at the thing's own place, not this point. */
Vast3Pos vast3_view_pointer_point(const Vast3View *v, Vec2 at);

/* Where 'p' is on the screen (the game area, y down): false if it is behind
 * the eye. Worked in doubles, so a label sits on its thing at any scale. */
bool vast3_view_project(const Vast3View *v, Vast3Pos p, Vec2 *at);

/* ---- Scale layers ---------------------------------------------------------- */

enum { VAST3_MAX_LAYERS = 16 };
/* A weight below this is not worth drawing (less than a step of 8-bit colour). */
#define VAST3_LAYER_HIDDEN (1.0f / 256.0f)

/* One layer of a host's world, by the length scale it shows. */
typedef struct Vast3Layer {
    double scale;   /* metres: the view's scale (vast3_camera_dist) at which it is shown in full */
    bool   stays;   /* once in, it stays in full at every smaller scale (its things remain round the eye) */
} Vast3Layer;

/* The weight of each of 'count' layers (at most VAST3_MAX_LAYERS, given from
 * the LARGEST scale to the smallest) at the view scale 'view' (metres), into
 * 'weights' (the caller's, 'count' floats). Between two neighbours the
 * larger fades out as the smaller fades in, a smoothstep in log10 of the
 * view over 'band' decades (at most the gap between their scales; 0 or
 * less: one decade) centred on the middle of the two in the logarithm. So,
 * with no layer that stays, the weights sum to 1 at every scale, at most
 * two are above 0 and each is 1 at its own scale. The largest layer is in
 * full above its scale, the smallest below. Returns false (all weights 0)
 * when the scales are not falling, or the count is out of range. */
bool vast3_layer_weights(const Vast3Layer *layers, int count, double view, double band, float *weights);

/* ---- The scale bar ------------------------------------------------------------ */

/* Which family of units a length is told in. */
typedef enum Vast3Units {
    VAST3_UNITS_PARSECS,       /* m, km, AU, pc, kpc, Mpc, Gpc */
    VAST3_UNITS_LIGHT_YEARS,   /* m, km, AU, ly, kly, Mly, Gly */
} Vast3Units;

/* A bar: a round length (1, 2 or 5 times a power of ten of a unit) and how
 * many pixels it covers. */
typedef struct Vast3ScaleBar {
    double metres;     /* its length */
    float  pixels;     /* drawn this long */
    double value;      /* the length in 'unit' */
    const char *unit;  /* "kpc", "AU" ... (a string literal) */
    char   text[32];   /* "1 kpc", "200 AU", "20,000 km" */
} Vast3ScaleBar;

/* The longest round bar no longer than 'max_pixels', with one pixel
 * 'metres_per_pixel' long, told in 'units'. A zeroed bar (text "") for a
 * scale of 0 or less. */
Vast3ScaleBar vast3_scale_bar(double metres_per_pixel, float max_pixels, Vast3Units units);

/* A length told in the unit that suits it, to three digits: "1.42 kpc",
 * "384,000 km", "0.5 ly". Writes 'out' ('size' bytes, the caller's). */
void vast3_format_length(double metres, Vast3Units units, char *out, int size);
