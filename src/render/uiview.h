/* =============================================================================
 * render/uiview.h: the seam between the interface and whichever renderer
 * drew the world
 *
 * The engine draws a world three ways: the 2D batch through a Camera
 * (render/camera.h), a projected view (render3d/view3d.h, and the line of
 * render/eyeview.h), and the lit 3D pass (render3d/depth3d.h). A label
 * pinned to a thing, or a click on it, must not care which one is in use.
 * It asks a UiView two questions:
 *   - ui_view_project: where on the 1920 x 1080 screen is this point of
 *     the world, is it in front of the camera, and how far?
 *   - ui_view_ray: what line of the world lies under this place on the
 *     screen? (ui_view_pick_nearest: which of these points is under it?)
 *
 * A UiView is PLAIN DATA, no function pointers: an eye, three directions,
 * a scale and a kind are enough for every renderer the engine has.
 *   PERSPECTIVE  the eye and its right, up and forward; 'scale' is the
 *                focal length (screen units from the eye to the picture).
 *   ORTHO        the same eye and directions; 'scale' is screen units per
 *                world unit at every depth.
 *   FLAT         a 2D world: an ORTHO view looking straight into the
 *                screen, with no near plane. The "ray" is the world point
 *                under the pointer (its origin; z is 0) and a direction
 *                into the screen.
 *   STRIP        the eye-view's line: an eye IN a plane sees one row; a
 *                point's place along the row is its ANGLE from the facing.
 * The host fills one once a frame, after it has placed its camera, with the
 * filler of the renderer it draws with:
 *   render/uiview2d.h      ui_view_from_camera, ui_view_from_eyeview
 *   render3d/uiview3d.h    ui_view_from_view3, ui_view_from_view3r
 *   render3d/uiview_lit.h  ui_view_from_depth3
 * or with the plain fillers below, from its own numbers.
 *
 * BIG WORLDS. The eye is a DVec3 (doubles, render3d/dvec3.h) and points are
 * given as DVec3: the difference is taken in doubles first, so a label
 * stays on its thing a billion metres from the origin, where a float could
 * only place it to 64 m. A world kept in floats widens its points with
 * dvec3_from_vec3 (exact), or picks with ui_view_pick_nearest3.
 *
 * Ownership: a UiView is a small value the host owns (a local, or a field
 * of its frame's state); every function here only reads it ('const').
 * Nothing is kept or allocated. Pure functions of their arguments.
 *
 * Example (from labs/game/lab_rig3d.c):
 *     const UiView ui = ui_view_from_view3r(&v);
 *     Vec2 at;
 *     if (ui_view_project(&ui, dvec3_from_vec3(pillar_top(i)), &at, NULL)) neon_ring(r, at, 16.0f, 16, 2.0f, MARK_COLOR);
 *     s->hover = ui_view_pick_nearest3(&ui, tops, PILLAR_COUNT, s->pointer, PICK_RADIUS);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render3d/dvec3.h"
#include "render3d/math3d.h"

/* Which projection a UiView holds (see the top of this file). */
typedef enum UiViewKind {
    UI_VIEW_PERSPECTIVE,
    UI_VIEW_ORTHO,
    UI_VIEW_FLAT,
    UI_VIEW_STRIP,
} UiViewKind;

/* The view, filled by a ui_view_ filler and then only read. */
typedef struct UiView {
    UiViewKind kind;
    float scale;      /* PERSPECTIVE: the focal length. ORTHO, FLAT: screen units per world unit. STRIP: screen units per radian */
    float near;       /* PERSPECTIVE, ORTHO: a point nearer than this along the view is refused. STRIP: nearer than this to the eye */
    float half_fov;   /* STRIP only: half the eye's field, radians; a point farther round is refused */
    Vec2  centre;     /* where the view's middle is on the screen */
    Vec3  right;      /* the camera's right in the world, length 1 (FLAT: +x) */
    Vec3  up;         /* its up, length 1 (FLAT: -y, since a 2D world's y grows DOWN the screen) */
    Vec3  forward;    /* the way it looks, length 1 (FLAT: +z, into the screen; STRIP: the facing, in the plane) */
    DVec3 eye;        /* where the camera is in the world, in doubles (FLAT: the world point at 'centre') */
} UiView;

/* The line of the world under a place on the screen. Every point
 * origin + dir * t (t >= 0) is drawn on that place. The origin is in
 * doubles, as the eye is; 'dir' has length 1, so t is a distance. */
typedef struct UiRay {
    DVec3 origin;
    Vec3  dir;
} UiRay;

/* ---- Filling one from plain numbers ---------------------------------------- */

/* The focal length of a view 'fov_x' radians across a picture 'width'
 * screen units wide: half the width is seen at half the angle. */
float ui_view_focal(float fov_x, float width);

/* A perspective camera at 'eye' with the given right, up and forward
 * (length 1, at right angles), a focal length (ui_view_focal) and a near
 * plane; the view's middle at 'centre' on the screen. */
UiView ui_view_perspective(DVec3 eye, Vec3 right, Vec3 up, Vec3 forward, float focal, float near, Vec2 centre);

/* An orthographic camera: 'scale' screen units per world unit. */
UiView ui_view_ortho(DVec3 eye, Vec3 right, Vec3 up, Vec3 forward, float scale, float near, Vec2 centre);

/* A flat 2D world: the world point 'at' is shown at 'centre', 'zoom' screen
 * units per world unit (0 or less counts as 1). */
UiView ui_view_flat(Vec2 at, float zoom, Vec2 centre);

/* The line an eye in a plane sees: the eye at 'eye' facing 'facing'
 * radians (the direction (cos, sin)), 'fov' radians from the left end of
 * the line, at screen x 'x0', to its right end at 'x1'; the line is at
 * screen y 'cy'. Angles grow to the RIGHT of the line, as in a plane whose
 * y points down the screen (render/eyeview.h). */
UiView ui_view_strip(Vec2 eye, float facing, float fov, float x0, float x1, float cy);

/* ---- The two questions ------------------------------------------------------ */

/* Where 'p' lands on the screen ('*screen') and how far it is from the
 * camera ('*ahead': along the view; STRIP: from the eye; FLAT: 0 for a
 * point of the plane). Both are the caller's variables and either may be
 * NULL. False, and nothing written, if the camera cannot show it: nearer
 * than the near plane or behind the camera (PERSPECTIVE, ORTHO), outside
 * the field (STRIP). A FLAT view shows every point. On purpose: a point
 * off the edge of the screen is still projected (true): an arrow at the
 * edge towards it needs the place. */
bool ui_view_project(const UiView *v, DVec3 p, Vec2 *screen, double *ahead);

/* The line of the world under 'screen'. Every point of it projects back
 * onto 'screen' (ui_view_project). PERSPECTIVE and STRIP: from the eye,
 * fanning out. ORTHO and FLAT: along the view, from the point beside the
 * eye that lands there; for a FLAT view the origin IS the 2D world point
 * under the pointer (x and y; z 0). */
UiRay ui_view_ray(const UiView *v, Vec2 screen);

/* Which of 'points' (an array of 'count', only read) lands nearest the
 * screen place 'pointer', no farther than 'radius' screen units from it:
 * its index, or -1 if none does. Points the view refuses (behind the
 * camera) are skipped. Equally near on the screen: the one in FRONT, then
 * the lower index. The same rule as view3_pick_nearest (render3d/pick3d.h),
 * which keeps its choice with this file's UiPick. */
int ui_view_pick_nearest(const UiView *v, const DVec3 *points, int count, Vec2 pointer, float radius);

/* The same for a world kept in floats (each point widened exactly). */
int ui_view_pick_nearest3(const UiView *v, const Vec3 *points, int count, Vec2 pointer, float radius);

/* ---- The arithmetic the pickers share --------------------------------------- */

/* The direction of a perspective ray, length 1: one unit forward, 'across'
 * to the right and 'above' upwards (each the screen offset from the view's
 * middle divided by the focal length; the screen's y grows down, so above
 * is (centre.y - screen.y) / focal). */
static inline Vec3 ui_ray_dir(Vec3 right, Vec3 up, Vec3 forward, float across, float above)
{
    return vec3_normalise(vec3_add(forward, vec3_add(vec3_scale(right, across), vec3_scale(up, above))), forward);
}

/* The best candidate so far while picking the point nearest a pointer: a
 * small value the picking loop owns. Start it with ui_pick_begin, offer
 * every candidate that could be projected, read 'best' at the end. */
typedef struct UiPick {
    int   best;         /* the index offered that is nearest so far, -1: none yet */
    float best_d2;      /* its squared distance from the pointer (no square root is needed to compare) */
    float best_depth;   /* how far ahead of the camera it is: breaks a tie */
} UiPick;

/* Nothing picked yet; only candidates within 'radius' screen units count. */
static inline UiPick ui_pick_begin(float radius)
{
    return (UiPick){ .best = -1, .best_d2 = radius * radius, .best_depth = 0.0f };
}

/* Offers candidate 'index', projected to 'screen' at 'depth' ahead of the
 * camera: kept if it is nearer the pointer than the best so far, or
 * equally near and in front of it. Offer candidates in index order, so the
 * lower index wins what is left of a tie. */
static inline void ui_pick_offer(UiPick *pick, int index, Vec2 screen, float depth, Vec2 pointer)
{
    const float dx = screen.x - pointer.x, dy = screen.y - pointer.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > pick->best_d2) return;
    if (pick->best >= 0 && d2 == pick->best_d2 && depth >= pick->best_depth) return;   /* a tie: the one in front stays */
    pick->best = index;
    pick->best_d2 = d2;
    pick->best_depth = depth;
}
