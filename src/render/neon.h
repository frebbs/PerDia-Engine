/* =============================================================================
 * render/neon.h: "neon tube" drawing helpers built on the renderer
 *
 * A neon line is a single line drawn in an over-bright (HDR) version of its
 * colour. The real glow comes from the bloom pass in postfx.c, which spreads
 * light from bright pixels into their surroundings.
 *
 * Pure drawing functions of their arguments (no state of their own): each
 * one only appends lines to the renderer's batch, through the 'Renderer *'
 * it borrows for the call. Point arrays are only read during the call.
 * Used by every game for its vector shapes, and by the engine's menus
 * (neon_panel behind the pause screen).
 *
 * Example (from sample/game/world_draw.c and halls/game/ship.c):
 *     const Vec2 shape[4] = { { 0, -half }, { half * 0.8f, 0 }, { 0, half }, { -half * 0.8f, 0 } };
 *     neon_poly(r, shape, 4, pos, tune.vector_line_width, color_scale(POD_COLOR, pulse));
 *     neon_line(r, pos, vec2(pos.x, pos.y + tune.shot_length), tune.shot_width, SHOT_COLOR);
 *     neon_ring(r, vec2(pos.x, pos.y - 0.38f * a), 0.16f * a, 12, tune.vector_line_width, c);
 * ============================================================================= */
#pragma once

#include "render/renderer.h"

/* How much brighter than its nominal colour a neon tube is drawn. Values
 * above 1.0 bloom strongly and turn slightly white-hot after tone mapping. */
#define NEON_INTENSITY 2.0f

/* Returns a copy of 'c' with a different opacity. Color is passed BY VALUE,
 * so changing the copy doesn't affect the caller's variable. */
static inline Color color_with_alpha(Color c, float a)
{
    c.a = a;
    return c;
}

/* How bright a neon tube is drawn where 'r' is drawing now: NEON_INTENSITY
 * in the scene, where the bloom turns it into a glow; 1 in an interface
 * layer (render/layer.h), which is drawn after the bloom: a colour above 1
 * there would only be cut off at white. */
float neon_intensity(const Renderer *r);

/* A neon tube from 'a' to 'b', 'width' units thick: renderer_line in
 * 'color' brightened by neon_intensity, so the bloom makes it glow. */
void neon_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color);

/* Colour aid (M10 accessibility): with it on, every danger warning (enemy
 * shots, bombs, ground marks, beam warnings) uses this one bright yellow.
 * Yellow on dark blue stays clear for every common kind of colour
 * blindness, and it's far from the player's cyan in BRIGHTNESS too. The
 * shapes change as well (dashes, arrowheads, stripes), so nothing relies
 * on colour alone. */
#define NEON_AID_DANGER ((Color){ 1.0f, 0.9f, 0.15f, 1.0f })

/* The most dashes one neon_dashed_line draws: a line that would need more
 * (dashes far too short to see) is drawn solid. */
enum { NEON_DASH_MAX = 4096 };

/* A neon line broken into 'dash'-long pieces with 'gap' between them,
 * starting with a dash at 'a'. Nothing for a zero-length line or a 'dash'
 * of 0 or less; one solid line for a 'gap' of 0 or less (the dashes would
 * touch) and for more than NEON_DASH_MAX dashes. */
void neon_dashed_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color, float dash, float gap);

/* A warning line ("something will hit here"): solid normally, dashed when
 * the renderer's colour aid is on, so it reads differently from shots. */
void neon_warning_line(Renderer *r, Vec2 a, Vec2 b, float width, Color color);

/* Draws a CLOSED outline through 'count' points (the last joins the first),
 * shifted by 'offset'.
 *
 * 'const Vec2 *points' is a pointer to the first element of an array. In C
 * a function can't receive a whole array, only a pointer to its start, so
 * the function can't know the array's length. That's why 'count' must be
 * passed separately. */
void neon_poly(Renderer *r, const Vec2 *points, int count, Vec2 offset, float width, Color color);

/* M12: a UI panel: a dark glass rectangle ('fill_alpha' opaque) centred on
 * 'center', 'size' wide and tall, with a thin neon frame in 'color' and
 * brighter L-shaped accents on the corners. Used behind menus. */
void neon_panel(Renderer *r, Vec2 center, Vec2 size, Color color, float fill_alpha);

/* ---- Circles made of straight pieces ----------------------------------------
 * A vector game draws a circle as a ring of short straight lines. The
 * games did it in a few different ways, each with its own sums for the
 * angles; the shapes look the same but their points differ in the last
 * bit, so each way is its own function here and a game keeps the one it
 * had. Angles are in radians; the screen's y grows DOWNWARDS, so a
 * growing angle turns clockwise on the screen. */

/* A ring of 'segments' neon lines round 'c': piece k runs from the angle
 * k / segments * 2 pi to (k + 1) / segments * 2 pi, starting at the right
 * (3 o'clock). 'segments' below 3 is 3. */
void neon_ring(Renderer *r, Vec2 c, float radius, int segments, float width, Color color);

/* The same ring drawn with plain renderer_line, not brightened to a neon
 * tube: for a HUD that should not bloom. */
void neon_ring_plain(Renderer *r, Vec2 c, float radius, int segments, float width, Color color);

/* A regular polygon outline with 'n' corners (3 .. NEON_NGON_MAX, clamped)
 * round 'c', its first corner at the angle 'turn' and corner i at
 * turn + i * 2 pi / n; drawn closed with neon_poly. A hexagon, a bead, a
 * slowly turning star (turn grows with time). */
enum { NEON_NGON_MAX = 32 };
/* (neon_ngon: the polygon described above; 'radius' is centre to corner.) */
void neon_ngon(Renderer *r, Vec2 c, float radius, int n, float turn, float width, Color color);

/* A timer ring: an arc from the top (12 o'clock) clockwise round 'c',
 * 'fraction' (0..1, clamped) of the way round, drawn as the first
 * round(fraction * pieces) of the 'pieces' straight pieces a full circle
 * would have. It drains as the fraction falls. */
void neon_arc(Renderer *r, Vec2 c, float radius, float fraction, int pieces, float width, Color color);

/* A dome: from the left (9 o'clock) over the top to the right in
 * 'segments' pieces, the upper half of a circle; with 'full' on round the
 * bottom back to the left, the whole circle in twice as many. For a blast
 * on the ground (a dome) or in the air (a ring). */
void neon_dome(Renderer *r, Vec2 c, float radius, int segments, float width, Color color, bool full);
