/* =============================================================================
 * render3d/sphere3d.c: lit spheres seen from afar, their bands and rings
 *
 * The maths is at the top of render3d/sphere3d.h: how a sphere is seen
 * (sphere3_project), the lit part of a disc built row by row, the flat
 * picture of a surface line on a disc, and the rings in two halves. The
 * close-up in 3D is in sphere3d_near.c.
 *
 * Every drawing goes into the caller's Renderer, flat on the screen
 * (renderer_triangle, renderer_line) for a disc, through the camera
 * (view3r_line, view3r_triangle: cut at the near plane) for the rings and
 * the close-up. The View3R, styles and projections are only read.
 * Nothing kept, nothing allocated.
 * ============================================================================= */

#include "render3d/sphere3d.h"
#include "render3d/sphere3d_internal.h"

#include <float.h>   /* FLT_MAX: the largest finite float */
#include <SDL3/SDL.h>
#include "render/color.h"
#include "render/neon.h"
#include "render3d/clip3d.h"

/* Rows of the lit strips, at most (more for a bigger disc). */
#define LIT_ROWS_MAX 64
/* A disc's glow reaches about this many radii: past it, off the screen. */
#define GLOW_REACH 4.0f
/* The lit steps' levels go from the terminator (0) up to this. */
#define STEP_TOP 0.8f
/* Pieces of the rings at most (a near or big sphere). */
#define RING_SEGS_MAX 128

/* ---- small helpers -------------------------------------------------------- */

static bool finite3(Vec3 p)
{
    return !SDL_isnanf(p.x) && !SDL_isinff(p.x) && !SDL_isnanf(p.y) && !SDL_isinff(p.y) && !SDL_isnanf(p.z) &&
           !SDL_isinff(p.z);
}

/* The light as a direction of length 1 (zero or broken: from the eye). */
static Vec3 light_unit(Vec3 light_dir, Vec3 to_eye)
{
    return finite3(light_dir) ? vec3_normalise(light_dir, to_eye) : to_eye;
}

/* Any direction square to 'a' (length 1). */
static Vec3 any_square_to(Vec3 a)
{
    const Vec3 side = SDL_fabsf(a.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
    return vec3_normalise(vec3_cross(side, a), vec3(1.0f, 0.0f, 0.0f));
}

Sphere3Frame sphere3_frame(Vec3 pole, float turn)
{
    Sphere3Frame f;
    f.axis = finite3(pole) ? vec3_normalise(pole, vec3(0.0f, 1.0f, 0.0f)) : vec3(0.0f, 1.0f, 0.0f);
    f.e0 = any_square_to(f.axis);
    f.e1 = vec3_cross(f.e0, f.axis);   /* both length 1 and square: so is their cross */
    const float c = SDL_cosf(turn), s = SDL_sinf(turn);
    f.s0 = vec3_add(vec3_scale(f.e0, c), vec3_scale(f.e1, s));
    f.s1 = vec3_sub(vec3_scale(f.e1, c), vec3_scale(f.e0, s));
    return f;
}

Vec3 sphere3_frame_point(const Sphere3Frame *f, float lat, float lon)
{
    const Vec3 round = vec3_add(vec3_scale(f->s0, SDL_cosf(lon)), vec3_scale(f->s1, SDL_sinf(lon)));
    return vec3_add(vec3_scale(f->axis, SDL_sinf(lat)), vec3_scale(round, SDL_cosf(lat)));
}

/* ---- the defaults ----------------------------------------------------------- */

Sphere3Style sphere3_style_default(void)
{
    Sphere3Style s;
    SDL_zero(s);   /* every field, padding too, starts at 0 */
    s.night = (Color){ 0.02f, 0.03f, 0.06f, 1.0f };
    s.day = (Color){ 0.25f, 0.4f, 0.6f, 1.0f };
    s.steps = 3;
    s.softness = 0.3f;
    s.line = (Color){ 0.6f, 0.9f, 1.4f, 1.0f };
    s.line_width = 2.0f;
    s.band_colors[0] = (Color){ 0.5f, 0.7f, 1.0f, 1.0f };
    s.band_colors[1] = (Color){ 0.3f, 0.45f, 0.75f, 1.0f };
    s.rim = (Color){ 0.5f, 0.8f, 1.0f, 1.0f };
    s.atmosphere = 0.5f;
    s.pole = vec3(0.0f, 1.0f, 0.0f);
    s.dot_below = 2.0f;
    return s;
}

Sphere3Rings sphere3_rings_default(void)
{
    static const float OPACITY[5] = { 0.22f, 0.04f, 0.32f, 0.05f, 0.18f };
    Sphere3Rings g;
    SDL_zero(g);
    g.inner = 1.4f;
    g.outer = 2.3f;
    g.bands = 5;
    for (int i = 0; i < 5; i++) g.opacity[i] = OPACITY[i];
    g.fill = (Color){ 0.8f, 0.7f, 0.5f, 1.0f };
    g.edge = (Color){ 1.4f, 1.2f, 0.8f, 1.0f };
    g.gap_line = (Color){ 0.7f, 0.6f, 0.45f, 1.0f };
    g.line_width = 1.2f;
    g.pole = vec3(0.0f, 1.0f, 0.0f);
    return g;
}

/* ---- how it is seen ----------------------------------------------------------- */

/* The outline's radius on the screen: focal * R / sqrt(d^2 - R^2), in
 * double: (d - R)(d + R) keeps its digits when d is close to R. Through an
 * orthographic camera (render3d/view3d.h) nothing shrinks with distance:
 * the outline is R at the camera's fixed scale. */
static float screen_radius(const View3R *v, float radius, float dist)
{
    if (v->base.ortho > 0.0f) return v->base.ortho * radius;
    const double R = radius, d = dist;
    double under = (d - R) * (d + R);
    const double tiny = R * R * 1e-6;
    if (!(under > tiny)) under = tiny;
    return (float)((double)v->base.focal * R / SDL_sqrt(under));
}

/* The disc's axes: the screen's right and down, made square to the line of
 * sight (so they are the disc's own, wherever it is on the screen). */
static void disc_axes(const View3R *v, Sphere3Proj *p)
{
    const Vec3 right = v->basis.right, up = v->basis.up, e = p->to_eye;
    p->img_x = vec3_normalise(vec3_sub(right, vec3_scale(e, vec3_dot(right, e))), right);
    const Vec3 u2 = vec3_sub(up, vec3_add(vec3_scale(e, vec3_dot(up, e)), vec3_scale(p->img_x, vec3_dot(up, p->img_x))));
    p->img_y = vec3_scale(vec3_normalise(u2, up), -1.0f);
    p->img_k = 1.0f / SDL_sqrtf(SDL_max(1.0f - p->horizon * p->horizon, 1e-6f));
}

Sphere3Seen sphere3_project(const View3R *v, Vec3 centre, float radius, Sphere3Proj *out)
{
    SDL_zerop(out);
    if (v == NULL) return SPHERE3_UNSEEN;
    out->centre = centre;
    out->radius = radius;
    const Vec3 rel = vec3_sub(centre, v->base.eye);
    out->dist = vec3_length(rel);
    if (!finite3(rel) || !(radius > 0.0f) || !(out->dist > 0.0f) || SDL_isinff(out->dist)) return SPHERE3_UNSEEN;
    out->to_eye = vec3_scale(rel, -1.0f / out->dist);
    out->horizon = SDL_min(radius / out->dist, 1.0f);
    if (out->dist <= radius * 1.0005f) return out->seen = SPHERE3_INSIDE;
    const float ahead = view3r_depth(v, centre);
    if (ahead < -radius) return SPHERE3_UNSEEN;   /* all of it behind the eye */
    out->screen_r = screen_radius(v, radius, out->dist);
    const bool disc = ahead > radius * 1.05f + v->base.near && out->screen_r < SPHERE3_DISC_MAX_SCREEN &&
                      view3r_project(v, centre, &out->screen, NULL);
    if (!disc) {
        out->screen = vec2(0.0f, 0.0f);
        out->screen_r = 0.0f;
        return out->seen = SPHERE3_NEAR;
    }
    const float reach = out->screen_r * GLOW_REACH + 40.0f;
    const Vec2 scr = v->base.screen;
    if (out->screen.x < -reach || out->screen.y < -reach || out->screen.x > scr.x + reach || out->screen.y > scr.y + reach)
        return SPHERE3_UNSEEN;
    disc_axes(v, out);
    return out->seen = SPHERE3_DISC;
}

/* ---- lines on the surface ------------------------------------------------------ */

bool sphere3_surface_point(const Sphere3Proj *p, Vec3 n, Vec2 *screen)
{
    if (p == NULL || p->seen != SPHERE3_DISC || !(vec3_dot(n, p->to_eye) > p->horizon)) return false;
    const float s = p->screen_r * p->img_k;
    *screen = vec2(p->screen.x + s * vec3_dot(n, p->img_x), p->screen.y + s * vec3_dot(n, p->img_y));
    return true;
}

void sphere3_surface_line(Renderer *r, const View3R *v, const Sphere3Proj *p, Vec3 n0, Vec3 n1, float width,
                          Color color, Vec3 light_dir, float glow)
{
    if (p == NULL || (p->seen != SPHERE3_DISC && p->seen != SPHERE3_NEAR)) return;
    const float h = p->horizon;
    const float f0 = vec3_dot(n0, p->to_eye) - h, f1 = vec3_dot(n1, p->to_eye) - h;
    if (!(f0 > 0.0f) || !(f1 > 0.0f)) return;   /* behind the horizon (or NaN) */
    const Vec3 light = light_unit(light_dir, p->to_eye);
    const float lit_here = SDL_max(vec3_dot(vec3_add(n0, n1), light) * 0.5f, 0.0f);
    const float lit = glow + (1.0f - glow) * (0.15f + 0.85f * lit_here);
    /* Faded near the edge of the seen cap, so lines do not crowd the outline. */
    const float edge = SDL_clamp(SDL_min(f0, f1) / SDL_max(1.0f - h, 1e-6f) * 4.0f, 0.0f, 1.0f);
    const Color c = color_scale(color, lit * edge);
    if (p->seen == SPHERE3_NEAR) {
        const Vec3 a = vec3_add(p->centre, vec3_scale(n0, p->radius));
        const Vec3 b = vec3_add(p->centre, vec3_scale(n1, p->radius));
        view3r_line(r, v, a, b, width, c);
        return;
    }
    Vec2 a, b;
    if (sphere3_surface_point(p, n0, &a) && sphere3_surface_point(p, n1, &b)) renderer_line(r, a, b, width, c);
}

/* Pieces of a closed line on the surface: more on a big disc. */
static int surface_segs(const Sphere3Proj *p)
{
    return p->seen == SPHERE3_NEAR ? 96 : (int)SDL_clamp(p->screen_r * 0.25f, 16.0f, 64.0f);
}

void sphere3_draw_bands(Renderer *r, const View3R *v, const Sphere3Proj *p, const Sphere3Frame *f, Vec3 light,
                        const Sphere3Style *style)
{
    const int count = SDL_clamp(style->bands, 0, SPHERE3_BANDS_MAX);
    const int segs = surface_segs(p);
    const float width = p->seen == SPHERE3_NEAR ? 2.0f : SDL_clamp(0.8f + p->screen_r * 0.006f, 1.0f, 2.5f);
    for (int i = 0; i < count; i++) {
        /* Evenly from 1.35 radians south to 1.35 north; each band its own
         * number of waves and phase, fixed by its index. */
        const float lat = -1.35f + 2.7f * ((float)i + 0.5f) / (float)count;
        const float amp = style->band_wave * (0.6f + 0.2f * (float)(i % 3));
        const float waves = (float)(3 + i % 4), phase = (float)i * 1.7f;
        Vec3 prev = sphere3_frame_point(f, lat + amp * SDL_sinf(phase), 0.0f);
        for (int k = 1; k <= segs; k++) {
            const float lon = 2.0f * SDL_PI_F * (float)k / (float)segs;
            const Vec3 n = sphere3_frame_point(f, lat + amp * SDL_sinf(waves * lon + phase), lon);
            sphere3_surface_line(r, v, p, prev, n, width, style->band_colors[i & 1], light, style->glow);
            prev = n;
        }
    }
}

/* ---- the 2D disc ------------------------------------------------------------------ */

/* The light on the disc: '*u' the direction towards it on the screen
 * (length 1), sin(theta) and p (see the header's top). */
static void disc_light(const Sphere3Proj *p, Vec3 light, Vec2 *u, float *sin_theta, float *pz)
{
    *pz = SDL_clamp(vec3_dot(light, p->to_eye), -1.0f, 1.0f);
    const Vec2 across = vec2(vec3_dot(light, p->img_x), vec3_dot(light, p->img_y));
    const float len = vec2_length(across);
    *sin_theta = SDL_sqrtf(SDL_max(0.0f, 1.0f - *pz * *pz));
    *u = len > 1e-6f ? vec2_scale(across, 1.0f / len) : vec2(1.0f, 0.0f);
}

/* A filled circle, a fan of 'segs' triangles. */
static void disc_fill(Renderer *r, Vec2 s, float rs, int segs, Color c)
{
    Vec2 prev = vec2(s.x + rs, s.y);
    for (int i = 1; i <= segs; i++) {
        const float a = (float)i * 2.0f * SDL_PI_F / (float)segs;
        const Vec2 next = vec2(s.x + rs * SDL_cosf(a), s.y + rs * SDL_sinf(a));
        renderer_triangle(r, s, prev, next, c);
        prev = next;
    }
}

/* The part of each row lit more than 'c', filled as strips. An empty row
 * shrinks to the point nearest the light, so a crescent's horns close. */
static void disc_lit(Renderer *r, const Sphere3Proj *p, Vec3 light, float c, int rows, Color col)
{
    Vec2 u;
    float sin_theta, pz;
    disc_light(p, light, &u, &sin_theta, &pz);
    const Vec2 w = vec2(-u.y, u.x);
    const float psi0 = SDL_atan2f(pz, sin_theta);
    Vec2 prev_lo = p->screen, prev_hi = p->screen;
    for (int i = 0; i <= rows; i++) {
        const float a = -SDL_PI_F * 0.5f + SDL_PI_F * (float)i / (float)rows;
        const float wy = SDL_sinf(a), rho = SDL_cosf(a);
        float lo = 0.0f, hi = 0.0f;   /* the lit part's angles psi */
        if (rho > 1e-5f && c / rho < 1.0f) {
            const float half = SDL_acosf(SDL_max(c / rho, -1.0f));   /* below -1: the whole row */
            lo = SDL_max(psi0 - half, 0.0f);
            hi = SDL_min(psi0 + half, SDL_PI_F);
        }
        if (!(hi > lo)) lo = hi = SDL_clamp(psi0, 0.0f, SDL_PI_F);
        /* psi 0 is the edge towards the light (x = rho), psi pi the far one. */
        const Vec2 row = vec2_add(p->screen, vec2_scale(w, wy * p->screen_r));
        const Vec2 p_hi = vec2_add(row, vec2_scale(u, rho * SDL_cosf(lo) * p->screen_r));
        const Vec2 p_lo = vec2_add(row, vec2_scale(u, rho * SDL_cosf(hi) * p->screen_r));
        if (i > 0) {
            renderer_triangle(r, prev_lo, prev_hi, p_hi, col);
            renderer_triangle(r, prev_lo, p_hi, p_lo, col);
        }
        prev_lo = p_lo;
        prev_hi = p_hi;
    }
}

/* A ring of short lines 'scale' radii out, each as bright as the light on
 * that edge ('dark': the share left on the night side). */
static void disc_rim(Renderer *r, const Sphere3Proj *p, Vec3 light, float scale, float width, Color c, float dark)
{
    Vec2 u;
    float sin_theta, pz;
    disc_light(p, light, &u, &sin_theta, &pz);
    const Vec2 w = vec2(-u.y, u.x);
    const int segs = (int)SDL_clamp(p->screen_r * 0.6f, 16.0f, 96.0f);
    const float rad = p->screen_r * scale;
    Vec2 prev = vec2_add(p->screen, vec2_scale(u, rad));
    for (int i = 1; i <= segs; i++) {
        const float a0 = ((float)i - 0.5f) * 2.0f * SDL_PI_F / (float)segs;
        const float a1 = (float)i * 2.0f * SDL_PI_F / (float)segs;
        const Vec2 next = vec2_add(p->screen, vec2_add(vec2_scale(u, rad * SDL_cosf(a1)), vec2_scale(w, rad * SDL_sinf(a1))));
        /* The edge's normal (cos a, sin a, 0) has light cos(a) sin(theta),
         * a little wrapped round (an atmosphere scatters past the terminator). */
        const float lit = SDL_clamp(SDL_cosf(a0) * sin_theta + 0.25f * pz + 0.15f, 0.0f, 1.0f);
        renderer_line(r, prev, next, width, color_scale(c, dark + (1.0f - dark) * lit));
        prev = next;
    }
}

/* Too small for a disc: a bright point with a soft glow, dimmer as its lit
 * share shrinks (a new moon is darker than a full one). */
static void draw_dot(Renderer *r, const Sphere3Proj *p, Vec3 light, Color c)
{
    const float k = 0.55f + 0.45f * vec3_dot(light, p->to_eye);
    const Vec2 s = p->screen;
    renderer_glow(r, s, 3.0f + p->screen_r * 3.0f, color_with_alpha(color_scale(c, 0.6f * k), 0.6f * k * c.a));
    const float a = 1.2f + p->screen_r * 0.5f;
    const Color hot = color_scale(c, 1.6f * k);
    renderer_line(r, vec2(s.x - a, s.y), vec2(s.x + a, s.y), 1.5f, hot);
    renderer_line(r, vec2(s.x, s.y - a), vec2(s.x, s.y + a), 1.5f, hot);
}

/* The disc: night fill, the steps of light, bands, atmosphere, outline. */
static void draw_disc(Renderer *r, const View3R *v, const Sphere3Proj *p, Vec3 light, const Sphere3Style *style)
{
    const float rs = p->screen_r;
    const int segs = (int)SDL_clamp(rs * 0.6f, 12.0f, 96.0f);
    const int rows = (int)SDL_clamp(rs * 0.4f, 8.0f, (float)LIT_ROWS_MAX);
    disc_fill(r, p->screen, rs, segs, style->night);
    const int steps = SDL_clamp(style->steps, 1, SPHERE3_STEPS_MAX);
    const float first = -0.5f * SDL_clamp(style->softness, 0.0f, 1.0f);
    for (int k = 0; k < steps; k++) {
        const float c = first + (STEP_TOP - first) * (float)k / (float)steps;
        disc_lit(r, p, light, c, rows, color_lerp(style->night, style->day, (float)(k + 1) / (float)steps));
    }
    if (style->bands > 0 && rs > 6.0f) {
        const Sphere3Frame f = sphere3_frame(style->pole, style->turn);
        sphere3_draw_bands(r, v, p, &f, light, style);
    }
    const float width = SDL_clamp(style->line_width * (0.5f + rs * 0.005f), 1.0f, style->line_width * 1.5f);
    if (style->atmosphere > 0.0f) {
        const float atm = SDL_min(style->atmosphere, 1.0f);
        const float thick = atm * SDL_clamp(rs * 0.02f, 1.0f, 8.0f);
        for (int i = 3; i >= 1; i--) {   /* three soft layers outwards, the faintest outermost */
            const float out = 1.0f + (float)i * 0.012f * atm + (float)i * 1.2f / rs;
            const Color c = color_with_alpha(color_scale(style->rim, atm * 0.5f / (float)i), style->rim.a * 0.5f / (float)i);
            disc_rim(r, p, light, out, width + thick * (float)i, c, 0.05f);
        }
    }
    if (style->line.a > 0.0f) disc_rim(r, p, light, 1.0f, width, style->line, 0.25f);
}

void sphere3_draw_lit(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                      const Sphere3Style *style, Sphere3Proj *out)
{
    Sphere3Proj local;
    Sphere3Proj *p = out != NULL ? out : &local;   /* the caller's, or one of our own for the call */
    if (r == NULL || style == NULL) {
        SDL_zerop(p);
        return;
    }
    const Sphere3Seen seen = sphere3_project(v, centre, radius, p);
    if (seen != SPHERE3_DISC && seen != SPHERE3_NEAR) return;
    const Vec3 light = light_unit(light_dir, p->to_eye);
    if (seen == SPHERE3_NEAR) {
        const Sphere3Frame f = sphere3_frame(style->pole, style->turn);
        sphere3_draw_near(r, v, p, &f, light, style);
    } else if (p->screen_r < style->dot_below) {
        draw_dot(r, p, light, style->day);
    } else {
        draw_disc(r, v, p, light, style);
    }
}

/* ---- rings -------------------------------------------------------------------------- */

static Vec3 ring_point(Vec3 centre, Vec3 d, float rho)
{
    return vec3_add(centre, vec3_scale(d, rho));
}

/* One piece of the rings, between the equator directions 'd0' and 'd1':
 * the parts of it on the 'back' side of the split (see draw_rings). */
static void ring_piece(Renderer *r, const View3R *v, const Sphere3Proj *p, const Sphere3Rings *g, Vec3 d0, Vec3 d1,
                       float lit, bool back)
{
    const int bands = SDL_clamp(g->bands, 1, SPHERE3_RING_BANDS_MAX);
    const float inner = p->radius * g->inner, outer = p->radius * g->outer;
    const float toward = vec3_dot(vec3_normalise(vec3_add(d0, d1), d0), p->to_eye);   /* the piece's middle */
    const float cut = p->radius * p->horizon;   /* the horizon's plane, this far from the centre towards the eye */
    float rho0 = inner;
    for (int k = 0; k <= bands; k++) {
        const float rho = inner + (outer - inner) * (float)k / (float)bands;
        const bool band_back = toward * (rho0 + rho) * 0.5f < cut;
        if (k > 0 && g->opacity[k - 1] > 0.0f && band_back == back) {   /* the band from the last edge to this one */
            const Color c = color_with_alpha(color_scale(g->fill, 0.8f * lit), g->fill.a * g->opacity[k - 1]);
            const Vec3 i0 = ring_point(p->centre, d0, rho0), i1 = ring_point(p->centre, d1, rho0);
            const Vec3 o0 = ring_point(p->centre, d0, rho), o1 = ring_point(p->centre, d1, rho);
            view3r_triangle(r, v, i0, o0, o1, c);
            view3r_triangle(r, v, i0, o1, i1, c);
        }
        const bool edge = k == 0 || k == bands;
        const Color line = edge ? g->edge : g->gap_line;
        if (line.a > 0.0f && (toward * rho < cut) == back) {
            view3r_line(r, v, ring_point(p->centre, d0, rho), ring_point(p->centre, d1, rho),
                        g->line_width * (edge ? 1.5f : 1.0f), color_scale(line, lit));
        }
        rho0 = rho;
    }
}

/* The half of the rings that the sphere may hide ('back' true) or the half
 * it cannot. The split is the plane of the sphere's horizon (square to the
 * line of sight, R^2 / d from the centre towards the eye): everything of
 * the sphere the eye sees is beyond it, so a piece of ring on the eye's
 * side is never hidden. From afar the plane is nearly through the centre;
 * close by it moves towards the eye, so pieces just beyond the horizon are
 * not drawn over the ground. */
static void draw_rings(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir, const Sphere3Rings *g,
                       bool back)
{
    if (r == NULL || v == NULL || g == NULL || !(g->outer > g->inner) || !(g->inner > 0.0f)) return;
    Sphere3Proj p;
    const Sphere3Seen seen = sphere3_project(v, centre, radius, &p);
    if (seen == SPHERE3_INSIDE || !(p.dist > 0.0f)) return;
    if (!view3r_sphere_visible(v, centre, radius * g->outer, FLT_MAX)) return;   /* FLT_MAX: no far limit */
    int segs = RING_SEGS_MAX;
    if (seen == SPHERE3_DISC) {
        const float outer_screen = p.screen_r * g->outer;
        if (outer_screen < 1.5f) return;   /* smaller than a dot */
        segs = (int)SDL_clamp(outer_screen * 0.5f, 24.0f, (float)RING_SEGS_MAX);
    }
    const Sphere3Frame f = sphere3_frame(g->pole, 0.0f);
    const Vec3 light = light_unit(light_dir, p.to_eye);
    /* Lit on whichever face the light shines on; edge-on to it, dim. */
    const float lit = 0.25f + 0.75f * SDL_fabsf(vec3_dot(f.axis, light));
    Vec3 d0 = f.e0;
    for (int i = 1; i <= segs; i++) {
        const float a = 2.0f * SDL_PI_F * (float)i / (float)segs;
        const Vec3 d1 = vec3_add(vec3_scale(f.e0, SDL_cosf(a)), vec3_scale(f.e1, SDL_sinf(a)));
        ring_piece(r, v, &p, g, d0, d1, lit, back);
        d0 = d1;
    }
}

void sphere3_draw_rings_back(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                             const Sphere3Rings *rings)
{
    draw_rings(r, v, centre, radius, light_dir, rings, true);
}

void sphere3_draw_rings_front(Renderer *r, const View3R *v, Vec3 centre, float radius, Vec3 light_dir,
                              const Sphere3Rings *rings)
{
    draw_rings(r, v, centre, radius, light_dir, rings, false);
}
