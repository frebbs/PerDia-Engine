/* =============================================================================
 * render3d/kepler_lines3d.c: orbits drawn as lines in the lit pass (see
 * kepler_lines3d.h)
 *
 * The orbits are kept as given (doubles); each one's points are worked out
 * only when it changed (its 'stale' mark), into the one CPU array made by
 * init, and the whole array of held orbits is sent when any changed (the
 * buffer is cycled: a frame still drawing keeps the old points, so all the
 * held points are sent, not only the changed ones). The drawing is the lit
 * pass's: a set of lines (render3d/depth3d_points.h).
 * ============================================================================= */
#include "render3d/kepler_lines3d.h"

#include "render3d/depth3d_points.h"

/* ---- Pure ---------------------------------------------------------------------- */

void kepler_lines3_fill(const KeplerLine3 *line, Uint32 segments, Depth3Point *out)
{
    const double step = 2.0 * SDL_PI_D / (double)SDL_max(segments, 1u);
    for (Uint32 k = 0; k < segments; k++) {
        const DVec3 at = kepler_axes_at(&line->axes, step * (double)k);   /* in doubles, narrowed once */
        out[k] = (Depth3Point){ (float)at.x, (float)at.y, (float)at.z, 0.0f,
                                line->color.r, line->color.g, line->color.b, line->color.a };
    }
}

float kepler_lines3_half_pixels(float angle, Uint32 width, float fov_x)
{
    /* A small angle covers angle x (pixels a unit covers one unit ahead) pixels; half of it each side. */
    return 0.5f * SDL_max(angle, 0.0f) * depth3_points_pixels_per_unit(width, fov_x);
}

/* ---- The orbits ------------------------------------------------------------------ */

bool kepler_lines3_init(KeplerLines3 *l, Depth3 *d, Uint32 orbits_max, Uint32 segments)
{
    SDL_memset(l, 0, sizeof *l);
    if (orbits_max == 0 || orbits_max > KEPLER_LINES3_MAX_ORBITS || segments < KEPLER_LINES3_MIN_SEGMENTS ||
        segments > KEPLER_LINES3_MAX_SEGMENTS) {
        SDL_Log("kepler_lines3: %u orbits of %u points is out of range", (unsigned)orbits_max, (unsigned)segments);
        return false;
    }
    const Uint32 total = orbits_max * segments;   /* at most 256 x 8192 = 2 million: fits */
    l->points = SDL_calloc(total, sizeof *l->points);
    if (l->points == NULL) return false;
    l->orbits_max = orbits_max;
    l->segments = segments;
    if (d != NULL) l->buffer = depth3_points_buffer_create(d, total);   /* NULL with no GPU: headless */
    return true;
}

void kepler_lines3_release(KeplerLines3 *l, Depth3 *d)
{
    if (d != NULL) depth3_points_buffer_release(d, l->buffer);   /* safe on NULL */
    SDL_free(l->points);
    SDL_memset(l, 0, sizeof *l);
}

bool kepler_lines3_set(KeplerLines3 *l, Uint32 i, const KeplerAxes *axes, Color color)
{
    if (i > l->count || i >= l->orbits_max || !(axes->e >= 0.0 && axes->e < 1.0)) return false;
    const KeplerLine3 want = { *axes, color };
    /* Field by field (no padding is assumed): the same numbers are the same orbit. */
    const KeplerLine3 *have = &l->line[i];
    const bool same = i < l->count && have->axes.p.x == want.axes.p.x && have->axes.p.y == want.axes.p.y &&
                      have->axes.p.z == want.axes.p.z && have->axes.q.x == want.axes.q.x &&
                      have->axes.q.y == want.axes.q.y && have->axes.q.z == want.axes.q.z &&
                      have->axes.e == want.axes.e && have->color.r == want.color.r && have->color.g == want.color.g &&
                      have->color.b == want.color.b && have->color.a == want.color.a;
    if (same) return true;
    l->line[i] = want;
    l->stale[i] = true;
    l->dirty = true;
    if (i == l->count) l->count++;
    return true;
}

void kepler_lines3_keep(KeplerLines3 *l, Uint32 count)
{
    if (count < l->count) {
        l->count = count;
        l->dirty = true;   /* fewer to send; the dropped ones' points are left as they were */
    }
}

bool kepler_lines3_upload(KeplerLines3 *l, Depth3 *d)
{
    if (l->points == NULL) return false;
    for (Uint32 i = 0; i < l->count; i++) {
        if (!l->stale[i]) continue;
        kepler_lines3_fill(&l->line[i], l->segments, &l->points[i * l->segments]);
        l->stale[i] = false;
    }
    if (l->buffer == NULL || d == NULL) return false;
    if (!l->dirty) return true;
    if (l->count == 0) {
        l->dirty = false;   /* nothing to send: the set draws nothing */
        return true;
    }
    l->dirty = !depth3_points_upload(d, l->buffer, l->count * l->segments, l->points);
    return !l->dirty;
}

Depth3Points kepler_lines3_points(const KeplerLines3 *l)
{
    return (Depth3Points){ .buffer = l->buffer, .count = l->count * l->segments, .strip = l->segments,
                           .closed = true, .brightness = 1.0f };
}
