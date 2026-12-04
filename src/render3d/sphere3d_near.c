/* =============================================================================
 * render3d/sphere3d_near.c: a lit sphere seen from close by, in 3D
 *
 * When a sphere reaches the camera's near plane or would cover several
 * screens (SPHERE3_NEAR, render3d/sphere3d.h), its 2D disc is no use: it is
 * drawn through the camera instead, so view3r_triangle and view3r_line cut
 * whatever passes behind the eye.
 *
 * THE HORIZON. From a distance d, a sphere of radius R is seen up to the
 * circle where the lines from the eye just touch it. Those lines and the
 * radius to the touching point make a right angle, so the circle lies in a
 * plane square to the line of sight. With k = R^2 / d^2, its centre is at
 * eye + (centre - eye)(1 - k) and its radius is R sqrt(1 - k) (from the
 * right-angled triangle eye, centre, touching point). All the camera can
 * see of the sphere is inside the cone from the eye through that circle,
 * so the flat disc filling the circle covers exactly the sphere's outline
 * on the screen. It is drawn in rings and sectors, each coloured by the
 * light on the ground under its middle: the ground, which hides the stars.
 * Over it the style's bands, a grid of latitude and longitude (finer the
 * lower the camera, so speed and height can be read) and the horizon line.
 *
 * Nothing kept, nothing allocated.
 * ============================================================================= */

#include "render3d/sphere3d_internal.h"

#include <SDL3/SDL.h>
#include "render/color.h"
#include "render/neon.h"
#include "render3d/clip3d.h"

/* The ground: rings and sectors of the horizon disc. */
#define NEAR_RINGS 6
#define NEAR_SECTORS 48
/* The horizon line's pieces. */
#define HORIZON_SEGS 128
/* The coarsest grid step (15 degrees), how many lines it may have, and
 * the pieces of each. */
#define GRID_STEP_MAX (SDL_PI_F / 12.0f)
#define GRID_LINES_MAX 48
#define GRID_LINE_SEGS 32

/* The horizon's circle: '*hc' its centre, '*hr' its radius, '*p' and '*q'
 * two directions across it. False if the eye is at or under the surface. */
static bool horizon_circle(const View3R *v, const Sphere3Proj *sp, Vec3 *hc, float *hr, Vec3 *p, Vec3 *q)
{
    /* 1 - k = (d - R)(d + R) / d^2: written so, it keeps its digits close to the ground. */
    const float d = sp->dist, R = sp->radius;
    const float one_k = (d - R) * (d + R) / (d * d);
    if (!(one_k > 1e-9f)) return false;
    *hc = vec3_add(v->base.eye, vec3_scale(vec3_sub(sp->centre, v->base.eye), one_k));
    *hr = R * SDL_sqrtf(one_k);
    const Vec3 e = sp->to_eye;
    const Vec3 side = SDL_fabsf(e.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
    *p = vec3_normalise(vec3_cross(e, side), vec3(1.0f, 0.0f, 0.0f));
    *q = vec3_cross(e, *p);
    return true;
}

/* The ground up to the horizon, each cell lit by the light under its middle. */
static void near_ground(Renderer *r, const View3R *v, const Sphere3Proj *sp, Vec3 light, const Sphere3Style *style,
                        Vec3 hc, float hr, Vec3 p, Vec3 q)
{
    for (int j = 0; j < NEAR_RINGS; j++) {
        const float r0 = hr * (float)j / NEAR_RINGS, r1 = hr * (float)(j + 1) / NEAR_RINGS;
        for (int i = 0; i < NEAR_SECTORS; i++) {
            const float a0 = 2.0f * SDL_PI_F * (float)i / NEAR_SECTORS, a1 = 2.0f * SDL_PI_F * (float)(i + 1) / NEAR_SECTORS;
            const Vec3 d0 = vec3_add(vec3_scale(p, SDL_cosf(a0)), vec3_scale(q, SDL_sinf(a0)));
            const Vec3 d1 = vec3_add(vec3_scale(p, SDL_cosf(a1)), vec3_scale(q, SDL_sinf(a1)));
            const Vec3 mid = vec3_add(hc, vec3_scale(vec3_normalise(vec3_add(d0, d1), d0), (r0 + r1) * 0.5f));
            const Vec3 n = vec3_normalise(vec3_sub(mid, sp->centre), sp->to_eye);
            const float lit = SDL_max(vec3_dot(n, light), 0.0f);
            const Color c = color_lerp(style->night, style->day, style->glow + (1.0f - style->glow) * lit);
            const Vec3 o0 = vec3_add(hc, vec3_scale(d0, r1)), o1 = vec3_add(hc, vec3_scale(d1, r1));
            if (j == 0) {
                view3r_triangle(r, v, hc, o0, o1, c);
                continue;
            }
            const Vec3 i0 = vec3_add(hc, vec3_scale(d0, r0)), i1 = vec3_add(hc, vec3_scale(d1, r0));
            view3r_triangle(r, v, i0, o0, o1, c);
            view3r_triangle(r, v, i0, o1, i1, c);
        }
    }
}

/* The horizon line: a wide soft one for the air, a thin bright one over it. */
static void near_horizon(Renderer *r, const View3R *v, const Sphere3Proj *sp, Vec3 light, const Sphere3Style *style,
                         Vec3 hc, float hr, Vec3 p, Vec3 q)
{
    const float atm = SDL_clamp(style->atmosphere, 0.0f, 1.0f);
    Vec3 prev = vec3_add(hc, vec3_scale(p, hr));
    for (int i = 1; i <= HORIZON_SEGS; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / HORIZON_SEGS;
        const Vec3 next = vec3_add(hc, vec3_add(vec3_scale(p, hr * SDL_cosf(a)), vec3_scale(q, hr * SDL_sinf(a))));
        const Vec3 n = vec3_normalise(vec3_sub(vec3_scale(vec3_add(prev, next), 0.5f), sp->centre), p);
        const float lit = 0.25f + 0.75f * SDL_clamp(vec3_dot(n, light) + 0.2f, 0.0f, 1.0f);
        if (atm > 0.0f) {
            view3r_line(r, v, prev, next, 3.0f + 10.0f * atm,
                        color_with_alpha(color_scale(style->rim, 0.35f * lit * atm), 0.4f * style->rim.a));
        }
        if (style->line.a > 0.0f) view3r_line(r, v, prev, next, style->line_width, color_scale(style->line, lit));
        prev = next;
    }
}

/* One line of the grid, from (lat0, lon0) to (lat1, lon1). */
static void grid_line(Renderer *r, const View3R *v, const Sphere3Proj *sp, const Sphere3Frame *f, Vec3 light,
                      const float from[2], const float to[2], Color c, float glow)
{
    Vec3 prev = sphere3_frame_point(f, from[0], from[1]);
    for (int i = 1; i <= GRID_LINE_SEGS; i++) {
        const float s = (float)i / GRID_LINE_SEGS;
        const Vec3 n = sphere3_frame_point(f, from[0] + (to[0] - from[0]) * s, from[1] + (to[1] - from[1]) * s);
        sphere3_surface_line(r, v, sp, prev, n, 1.5f, c, light, glow);
        prev = n;
    }
}

/* Latitude and longitude lines round the point under the eye, a step that
 * halves as the eye comes down so a few lines always cross the seen cap.
 * The lines that the next coarser step would drop fade out before it does,
 * so no line pops. */
static void near_grid(Renderer *r, const View3R *v, const Sphere3Proj *sp, const Sphere3Frame *f, Vec3 light,
                      Color c, float glow)
{
    const float cap = SDL_acosf(SDL_clamp(sp->horizon, -1.0f, 1.0f));   /* the seen cap's angle */
    if (!(cap > 1e-6f)) return;
    float step = GRID_STEP_MAX;
    while (step > cap / 3.0f && step > 1e-6f) step *= 0.5f;
    const float minor = step >= GRID_STEP_MAX ? 1.0f : SDL_clamp(2.0f - cap / 3.0f / step, 0.0f, 1.0f);
    const float lat0 = SDL_asinf(SDL_clamp(vec3_dot(sp->to_eye, f->axis), -1.0f, 1.0f));
    const float lon0 = SDL_atan2f(vec3_dot(sp->to_eye, f->s1), vec3_dot(sp->to_eye, f->s0));
    const float lat_lo = SDL_max(lat0 - cap, -SDL_PI_F * 0.5f), lat_hi = SDL_min(lat0 + cap, SDL_PI_F * 0.5f);
    /* How far round in longitude the cap reaches at its widest latitude. */
    const float widest = SDL_cosf(SDL_min(SDL_fabsf(lat0) + cap, SDL_PI_F * 0.5f));
    const float lon_reach = SDL_min(SDL_PI_F, cap / SDL_max(widest, 1e-3f));
    const int lat_first = (int)SDL_ceilf(lat_lo / step), lat_last = (int)SDL_floorf(lat_hi / step);
    for (int i = lat_first; i <= lat_last && i - lat_first < GRID_LINES_MAX; i++) {
        const float lat = (float)i * step;
        const float reach = SDL_min(SDL_PI_F, cap / SDL_max(SDL_cosf(lat), 1e-3f));
        const float from[2] = { lat, lon0 - reach }, to[2] = { lat, lon0 + reach };
        grid_line(r, v, sp, f, light, from, to, color_scale(c, (i & 1) ? minor : 1.0f), glow);
    }
    float lon_step = step;   /* coarser near a pole, where the meridians crowd */
    while (2.0f * lon_reach / lon_step > (float)GRID_LINES_MAX) lon_step *= 2.0f;
    const int lon_first = (int)SDL_ceilf((lon0 - lon_reach) / lon_step);
    const int lon_last = (int)SDL_floorf((lon0 + lon_reach) / lon_step);
    for (int j = lon_first; j <= lon_last && j - lon_first < GRID_LINES_MAX; j++) {
        const float k = lon_step > step ? 1.0f : ((j & 1) ? minor : 1.0f);
        const float from[2] = { lat_lo, (float)j * lon_step }, to[2] = { lat_hi, (float)j * lon_step };
        grid_line(r, v, sp, f, light, from, to, color_scale(c, k), glow);
    }
}

void sphere3_draw_near(Renderer *r, const View3R *v, const Sphere3Proj *p, const Sphere3Frame *f, Vec3 light,
                       const Sphere3Style *style)
{
    Vec3 hc, a, b;
    float hr;
    if (!horizon_circle(v, p, &hc, &hr, &a, &b)) return;   /* in the ground: nothing sensible to show */
    near_ground(r, v, p, light, style, hc, hr, a, b);
    if (style->bands > 0) sphere3_draw_bands(r, v, p, f, light, style);
    if (style->line.a > 0.0f) near_grid(r, v, p, f, light, color_scale(style->line, 0.45f), style->glow);
    near_horizon(r, v, p, light, style, hc, hr, a, b);
}
