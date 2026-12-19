/* =============================================================================
 * render3d/facet3d.c: the faceted shape kit (see facet3d.h)
 *
 * Every shape comes down to facet3_tri, which writes three vertices into the
 * builder's borrowed array or, with no room for all three, none. Each
 * vertex goes through corner(): the bend (if any) and the finish of its
 * colour. Every vertex is a small struct made on the stack and copied into
 * the array: no allocation anywhere.
 * ============================================================================= */

#include "render3d/facet3d.h"

#include <SDL3/SDL.h>

/* The defaults facet3_build_init gives (facet3d.h says what each is). */
#define DEFAULT_PIECE      1.0f    /* metres: at 300 m of radius a 1 m chord is 0.4 mm off the arc */
#define DEFAULT_BEVEL      0.035f  /* metres */
#define DEFAULT_MIN_BEVELS 3.0f
#define DEFAULT_CHAMFER    0.12f
#define MAX_CHAMFER        0.9f    /* a chamfer this much of a face's half width leaves a sliver of face */
static const Color DEFAULT_FACE = { 0.60f, 0.62f, 0.64f, 1.0f };
static const Color DEFAULT_EDGE = { 0.80f, 0.82f, 0.84f, 1.0f };

/* ---- The builder and its finishes --------------------------------------------- */

void facet3_build_init(Facet3Build *b, Depth3Vertex *v, int max)
{
    SDL_memset(b, 0, sizeof *b);   /* sizeof *b: the whole struct, table included */
    b->v = v;
    b->max = SDL_max(0, max);
    b->piece = DEFAULT_PIECE;
    b->pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    b->panel_face = DEFAULT_FACE;
    b->edge = DEFAULT_EDGE;
    b->bevel = DEFAULT_BEVEL;
    b->min_bevels = DEFAULT_MIN_BEVELS;
    b->chamfer = DEFAULT_CHAMFER;
}

/* Colours are matched exactly: a finish belongs to a colour the caller
 * names, not to one near it. */
static bool same_colour(Color a, Color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

/* The table's line for 'c', or NULL. A pointer into the builder: valid
 * while the builder is. */
static const Facet3Finish *finish_of(const Facet3Build *b, Color c)
{
    for (int i = 0; i < b->finish_count; i++) {
        if (same_colour(b->finishes[i].color, c)) return &b->finishes[i];
    }
    return NULL;
}

bool facet3_finish_add(Facet3Build *b, Color c, float shine, float gloss, bool chamfer_to_edge)
{
    Facet3Finish *line = NULL;
    for (int i = 0; i < b->finish_count; i++) {
        if (same_colour(b->finishes[i].color, c)) line = &b->finishes[i];
    }
    if (line == NULL) {
        if (b->finish_count >= FACET3_MAX_FINISHES) return false;
        line = &b->finishes[b->finish_count++];
    }
    *line = (Facet3Finish){ c, shine, gloss, chamfer_to_edge };
    return true;
}

float facet3_finish_code(const Facet3Build *b, Color c)
{
    const Facet3Finish *f = finish_of(b, c);
    return f != NULL ? depth3_material_shine(b->pattern, f->shine, f->gloss) : b->pattern;
}

/* ---- Triangles -------------------------------------------------------------------- */

Facet3Pt facet3_line_normal(Facet3Pt a, Facet3Pt b)
{
    const float dz = b.z - a.z, dy = b.y - a.y;
    const float len = SDL_sqrtf(dz * dz + dy * dy);
    if (len < 0.000001f) return facet3_pt(0.0f, 1.0f);
    return facet3_pt(dy / len, -dz / len);   /* z, then y: (0, -dz, dy) of the strip's normal, made unit */
}

/* One corner: a point and a normal of the build's space, bent into the
 * mesh's (or, with no bend, as they are), its colour's finish. */
static Depth3Vertex corner(const Facet3Build *b, Vec3 p, Vec3 n, Color c, float glow)
{
    Vec3 wp = p, wn = n;
    if (b->bend != NULL) b->bend(b->bend_user, p, n, &wp, &wn);
    return (Depth3Vertex){ wp.x, wp.y, wp.z, wn.x, wn.y, wn.z, c.r, c.g, c.b, glow, facet3_finish_code(b, c), 0.0f, 0.0f };
}

void facet3_tri(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 n, Color c, float glow)
{
    if (b->v == NULL || b->count + 3 > b->max) return;   /* whole triangles only */
    if (vec3_dot(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)), n) < 0.0f) {
        const Vec3 swap = p1;
        p1 = p2;
        p2 = swap;
    }
    b->v[b->count++] = corner(b, p0, n, c, glow);
    b->v[b->count++] = corner(b, p1, n, c, glow);
    b->v[b->count++] = corner(b, p2, n, c, glow);
}

void facet3_quad(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 hint, Color c)
{
    facet3_quad_glow(b, p0, p1, p2, p3, hint, c, 0.0f);
}

void facet3_quad_glow(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 hint, Color c, float glow)
{
    /* The normal from the two diagonals: right for a flat quad even if one
     * of its corners doubles up (a corner of a narrow bevel). */
    const Vec3 fallback = vec3_normalise(hint, vec3(0.0f, 1.0f, 0.0f));
    Vec3 n = vec3_normalise(vec3_cross(vec3_sub(p2, p0), vec3_sub(p3, p1)), fallback);
    if (vec3_dot(n, hint) < 0.0f) n = vec3_scale(n, -1.0f);
    facet3_tri(b, p0, p1, p2, n, c, glow);
    facet3_tri(b, p0, p2, p3, n, c, glow);
}

void facet3_fan(Facet3Build *b, float x, float facing, const Facet3Pt *pts, int count, Color c)
{
    const Vec3 n = vec3(facing < 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f);
    for (int i = 1; i + 1 < count; i++) {
        facet3_tri(b, facet3_at_x(pts[0], x), facet3_at_x(pts[i], x), facet3_at_x(pts[i + 1], x), n, c, 0.0f);
    }
}

/* ---- Strips, sweeps and panels ---------------------------------------------------- */

void facet3_sweep(Facet3Build *b, Facet3Pt a, float a0, float a1, Facet3Pt p, float p0, float p1, Color c, float glow)
{
    /* Both long edges run along x, so the piece is flat and its normal is
     * the cross-section line's, whatever x each edge spans. */
    const Facet3Pt ln = facet3_line_normal(a, p);
    const Vec3 n = vec3(0.0f, ln.y, ln.z);
    const float span = SDL_max(a1 - a0, p1 - p0);
    const float piece = b->piece > 0.0f ? b->piece : DEFAULT_PIECE;
    const int pieces = SDL_max(1, (int)SDL_ceilf(span / piece));
    for (int i = 0; i < pieces; i++) {
        const float t0 = (float)i / (float)pieces, t1 = (float)(i + 1) / (float)pieces;
        const Vec3 q0 = facet3_at_x(a, a0 + (a1 - a0) * t0), q1 = facet3_at_x(a, a0 + (a1 - a0) * t1);
        const Vec3 r0 = facet3_at_x(p, p0 + (p1 - p0) * t0), r1 = facet3_at_x(p, p0 + (p1 - p0) * t1);
        facet3_tri(b, q0, q1, r1, n, c, glow);
        facet3_tri(b, q0, r1, r0, n, c, glow);
    }
}

void facet3_strip(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p, Color c, float glow)
{
    facet3_sweep(b, a, x0, x1, p, x0, x1, c, glow);
}

void facet3_panel(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p)
{
    facet3_panel_bevel(b, x0, x1, a, p, b->bevel);
}

/* A panel's border meets its face at 45 degrees: the face is inset by the
 * bevel on every side and raised by the same, along the facet's normal.
 *
 *        q0 ________________ q1        <- the face, raised
 *          /                \          <- the borders
 *      a  /__________________\  p      <- the facet, flush with its neighbours
 */
void facet3_panel_bevel(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p, float bev)
{
    const Color face = b->panel_face, border = b->edge.a > 0.0f ? b->edge : b->panel_face;
    const float min = bev * (b->min_bevels > 0.0f ? b->min_bevels : DEFAULT_MIN_BEVELS);
    const float dz = p.z - a.z, dy = p.y - a.y, len = SDL_sqrtf(dz * dz + dy * dy);
    if (bev <= 0.0f || len < min || x1 - x0 < min) {
        facet3_strip(b, x0, x1, a, p, face, 0.0f);
        return;
    }
    const Facet3Pt t = facet3_pt(dz / len, dy / len), n = facet3_line_normal(a, p);
    const Facet3Pt q0 = facet3_pt(a.z + (t.z + n.z) * bev, a.y + (t.y + n.y) * bev);
    const Facet3Pt q1 = facet3_pt(p.z + (n.z - t.z) * bev, p.y + (n.y - t.y) * bev);
    const float f0 = x0 + bev, f1 = x1 - bev;   /* the face's ends along x */

    facet3_strip(b, f0, f1, q0, q1, face, 0.0f);            /* the face */
    facet3_sweep(b, a, x0, x1, q0, f0, f1, border, 0.0f);   /* the border at a: faces out and back towards a */
    facet3_sweep(b, q1, f0, f1, p, x0, x1, border, 0.0f);   /* the border at p */
    /* The borders at the two ends: across the facet, leaning back along x. */
    const Vec3 out = vec3(0.0f, n.y, n.z);
    facet3_quad(b, facet3_at_x(a, x0), facet3_at_x(p, x0), facet3_at_x(q1, f0), facet3_at_x(q0, f0),
                vec3_add(out, vec3(-1.0f, 0.0f, 0.0f)), border);
    facet3_quad(b, facet3_at_x(a, x1), facet3_at_x(p, x1), facet3_at_x(q1, f1), facet3_at_x(q0, f1),
                vec3_add(out, vec3(1.0f, 0.0f, 0.0f)), border);
}

/* ---- The lathe ---------------------------------------------------------------------- */

/* The colour of a chamfer cut into a band of colour 'c' glowing 'glow'
 * (facet3d.h, facet3_lathe). 'across': the band runs across the axis. */
static Color chamfer_colour(const Facet3Build *b, Color c, float glow, bool across)
{
    if (across && glow <= 0.0f) return c;
    if (b->edge.a <= 0.0f) return c;   /* no edge colour: every chamfer keeps its band's */
    const Facet3Finish *f = finish_of(b, c);
    return (glow > 0.0f || (f != NULL && f->chamfer_to_edge)) ? b->edge : c;
}

/* The unit direction round the axis at angle 'ang' from u towards v. */
static Vec3 round_dir(const Facet3LatheAxis *ax, float ang)
{
    return vec3_add(vec3_scale(ax->u, SDL_cosf(ang)), vec3_scale(ax->v, SDL_sinf(ang)));
}

/* One band of the lathe, from profile point p0 to p1, round the 'corners'
 * angles of 'ang' (corners + 1 of them: the last is the first again);
 * 'stretch' takes an apothem to a corner's distance. */
static void lathe_band(Facet3Build *b, const Facet3LatheAxis *ax, Facet3LathePt p0, Facet3LathePt p1, const float *ang,
                       int corners, float stretch, bool sharp)
{
    const float ds = p1.s - p0.s, da = p1.a - p0.a, len = SDL_sqrtf(ds * ds + da * da);
    if (len < 0.00001f || (p0.a <= 0.0f && p1.a <= 0.0f)) return;
    const float ns = -da / len, nr = ds / len;   /* the band's outward normal: along the axis, away from it */
    const Vec3 c0 = vec3_add(ax->origin, vec3_scale(ax->along, p0.s));
    const Vec3 c1 = vec3_add(ax->origin, vec3_scale(ax->along, p1.s));
    const float q0 = p0.a * stretch, q1 = p1.a * stretch;
    const Color edge = chamfer_colour(b, p0.c, p0.glow, SDL_fabsf(nr) < 0.01f);
    for (int k = 0; k < corners; k++) {
        const bool face = (k % 2) == 0;   /* even: a face; odd: the chamfer after it */
        if (!face && sharp) continue;     /* no chamfer: its corners meet, nothing to draw */
        const float a0 = ang[k], a1 = ang[k + 1];
        const Vec3 r0 = round_dir(ax, a0), r1 = round_dir(ax, a1), rm = round_dir(ax, 0.5f * (a0 + a1));
        facet3_quad_glow(b, vec3_add(c0, vec3_scale(r0, q0)), vec3_add(c0, vec3_scale(r1, q0)),
                         vec3_add(c1, vec3_scale(r1, q1)), vec3_add(c1, vec3_scale(r0, q1)),
                         vec3_add(vec3_scale(rm, nr), vec3_scale(ax->along, ns)),
                         face ? p0.c : edge, face ? p0.glow : 0.0f);
    }
}

/* The section is a polygon of 2 x sides corners, all the same distance
 * from the axis: two to a face, at its middle's angle plus and minus 'h'.
 * Between two faces' corners runs the chamfer. A face's middle is the
 * apothem 'a' from the axis, so its corners are a / cos(h) from it. */
void facet3_lathe(Facet3Build *b, const Facet3LatheAxis *ax, const Facet3LathePt *pts, int count)
{
    const int n = SDL_clamp(ax->sides, 3, FACET3_LATHE_MAX_SIDES), corners = 2 * n;
    const float cut = SDL_clamp(b->chamfer, 0.0f, MAX_CHAMFER);
    const float half = SDL_PI_F / (float)n, h = half * (1.0f - cut);
    const float stretch = 1.0f / SDL_cosf(h);
    float ang[2 * FACET3_LATHE_MAX_SIDES + 1];   /* an array on the stack: its size is fixed when compiled */
    for (int j = 0; j < n; j++) {
        ang[2 * j] = ax->phase + 2.0f * half * (float)j - h;
        ang[2 * j + 1] = ax->phase + 2.0f * half * (float)j + h;
    }
    ang[corners] = ang[0] + 2.0f * SDL_PI_F;   /* round again: the last chamfer closes the ring */
    for (int i = 0; i + 1 < count; i++) lathe_band(b, ax, pts[i], pts[i + 1], ang, corners, stretch, cut <= 0.0f);
}
