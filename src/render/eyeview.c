/* =============================================================================
 * render/eyeview.c: the 2D-to-1D projection, the shape builders, the profile
 *
 * See eyeview.h for what it is and how to use it. Here are the maths: a ray
 * against a line segment, the fog's straight-line fall, the cast (one ray
 * per column, the nearest hit kept), the shape builders, and the profile a
 * bot reads. The drawing is in eyeview_draw.c.
 *
 * Pure: no clock, no drawing, no allocation, no globals. Every function
 * reads only its arguments and writes only what the caller hands it, so the
 * same inputs always give the same columns (the tests rely on it, and so
 * does a World that must be a pure function of its seed and input).
 * SDL_cosf, SDL_sinf and SDL_fabsf are the float versions of the maths
 * (the plain cos works in double, slower and needing a cast back).
 * ============================================================================= */

#include "render/eyeview.h"

#include <stddef.h>   /* NULL */
#include <SDL3/SDL_stdinc.h>

/* ---- Small vector helpers ------------------------------------------------ */

/* The unit vector in direction 'angle' (radians). */
static Vec2 ev_dir(float angle)
{
    return vec2(SDL_cosf(angle), SDL_sinf(angle));
}

/* ---- The fog ------------------------------------------------------------- */

float eyeview_fog(const EyeViewFog *fog, float distance)
{
    if (fog == NULL) return 1.0f;                     /* clear air */
    if (distance <= fog->clear) return 1.0f;
    if (distance >= fog->sight) return 0.0f;
    const float span = fog->sight - fog->clear;       /* > 0 here: clear < distance < sight */
    return 1.0f - (distance - fog->clear) / span;
}

/* ---- The cast ------------------------------------------------------------ */

/* How far along the ray (origin 'o', unit direction 'd') it meets the
 * segment a-b, or -1 if it does not. Solve o + t d = a + u (b - a) for t and
 * u with cross products: t is the distance along the ray (d is unit
 * length), u how far along the segment (0 at a, 1 at b). A hit needs t > 0
 * (in front of the eye) and u in [0, 1] (on the segment, its ends included
 * so a ray through a corner is not lost between two edges). Parallel lines
 * (cross 0) never hit. */
static float ray_segment(Vec2 o, Vec2 d, Vec2 a, Vec2 b)
{
    const Vec2 e = vec2_sub(b, a);
    const float denom = vec2_cross(d, e);
    if (SDL_fabsf(denom) < 1e-9f) return -1.0f;
    const Vec2 w = vec2_sub(a, o);
    const float t = vec2_cross(w, e) / denom;
    const float u = vec2_cross(w, d) / denom;
    if (t <= 1e-6f || u < 0.0f || u > 1.0f) return -1.0f;
    return t;
}

/* The nearest distance at which the ray meets any edge of 's', or -1. The
 * edges are corner i to corner i + 1, and the last corner back to the first
 * (the % wraps the index round). */
static float ray_shape(Vec2 o, Vec2 d, const EyeShape *s)
{
    float best = -1.0f;
    for (int i = 0; i < s->poly.count; i++) {
        const float t = ray_segment(o, d, s->poly.points[i], s->poly.points[(i + 1) % s->poly.count]);
        if (t > 0.0f && (best < 0.0f || t < best)) best = t;
    }
    return best;
}

float eyeview_column_angle(const EyeViewEye *eye, int column)
{
    const int n = eye->columns > 0 ? eye->columns : 1;
    /* (column + 0.5) / n: the column's centre, as a share of the view from
     * its left edge (0) to its right edge (1). */
    const float across = ((float)column + 0.5f) / (float)n;
    return eye->facing - eye->fov * 0.5f + eye->fov * across;
}

int eyeview_cast(const EyeViewEye *eye, const EyeShape *shapes, int shape_count,
                 const EyeViewFog *fog, EyeColumn *out, int out_max)
{
    const int n = eye->columns < out_max ? eye->columns : out_max;
    for (int c = 0; c < n; c++) {
        const Vec2 d = ev_dir(eyeview_column_angle(eye, c));
        EyeColumn col = { -1.0f, -1, 0.0f };
        for (int s = 0; s < shape_count; s++) {
            if (shapes[s].poly.count < 3) continue;        /* an empty pool slot */
            const float t = ray_shape(eye->pos, d, &shapes[s]);
            if (t > 0.0f && (col.shape < 0 || t < col.distance)) {
                col.distance = t;                     /* nearer: it hides what was behind */
                col.shape = s;
            }
        }
        if (col.shape >= 0) col.brightness = shapes[col.shape].brightness * eyeview_fog(fog, col.distance);
        out[c] = col;
    }
    return n > 0 ? n : 0;
}

/* ---- The profile --------------------------------------------------------- */

/* Where column 'c' hit, relative to the eye: its distance along its ray. */
static Vec2 hit_point(const EyeViewEye *eye, const EyeColumn *cols, int c)
{
    return vec2_scale(ev_dir(eyeview_column_angle(eye, c)), cols[c].distance);
}

/* Depth gained per unit of width from the nearest hit to the hit at column
 * 'end', measured in the frame of the nearest column's ray ('u' along it,
 * 'v' across it), written to *slope. False (and *slope untouched) when the
 * two are the same column: no width to measure. (A bool and an out
 * parameter, not a "-1 means none": a slope can be a little below 0, a face
 * seen not quite square-on.) */
static bool side_slope(const EyeViewEye *eye, const EyeColumn *cols, int nearest, int end, Vec2 u, Vec2 v,
                       float *slope)
{
    if (end == nearest) return false;
    const Vec2 step = vec2_sub(hit_point(eye, cols, end), hit_point(eye, cols, nearest));
    const float width = SDL_fabsf(vec2_dot(step, v));
    if (width < 1e-6f) return false;
    *slope = vec2_dot(step, u) / width;
    return true;
}

bool eyeview_profile(const EyeViewEye *eye, const EyeColumn *cols, int count, int shape, EyeProfile *out)
{
    int first = -1;
    int last = -1;
    int nearest = -1;
    for (int c = 0; c < count; c++) {
        if (cols[c].shape != shape) continue;
        if (first < 0) first = c;
        last = c;
        if (nearest < 0 || cols[c].distance < cols[nearest].distance) nearest = c;
    }
    if (first < 0) return false;

    EyeProfile p;
    p.first = first;
    p.last = last;
    p.nearest = nearest;
    p.nearest_distance = cols[nearest].distance;
    p.peak_brightness = cols[nearest].brightness;
    p.edge_brightness = 0.5f * (cols[first].brightness + cols[last].brightness);
    p.brightness_drop = p.peak_brightness - p.edge_brightness;

    /* The frame of the line of sight to the nearest point: u along it, v
     * square to it (u turned a quarter turn). */
    const Vec2 u = ev_dir(eyeview_column_angle(eye, nearest));
    const Vec2 v = vec2(-u.y, u.x);
    float left = 0.0f;
    float right = 0.0f;
    const bool has_left = side_slope(eye, cols, nearest, first, u, v, &left);
    const bool has_right = side_slope(eye, cols, nearest, last, u, v, &right);
    if (has_left && has_right) p.sharpness = 0.5f * (left + right);
    else if (has_left) p.sharpness = left;            /* the nearest point is at the run's right end */
    else if (has_right) p.sharpness = right;
    else p.sharpness = 0.0f;                          /* one column: no width to measure */
    *out = p;
    return true;
}
