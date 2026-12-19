/* =============================================================================
 * render3d/props3d_hulls_fittings.c: the hulls of the fittings (see render3d/
 * props3d_hulls.h): console, pipe run, vent, locker, tank, ceiling light,
 * railing, girder and truss, rubble, hull fragment
 *
 * As render3d/props3d_hulls.c: each builder reads the params the fitting is
 * drawn from (render3d/props3d_fittings.c and props3d_wreck.c) and the same
 * proportions; tests/test_props3d_hulls.c draws each into a collecting pass
 * and checks every corner drawn lies in a hull. Pure; no allocation.
 * ============================================================================= */
#include "render3d/props3d_hulls.h"
#include "render3d/props3d_hulls_parts.h"

#include <SDL3/SDL.h>

/* ---- The console: a pedestal under a sloping deck, a screen leaning back -------------- */

int props3_console_hulls(const Props3Console *c, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float w = c->width, h = c->height, dp = c->depth;
    /* The plinth, 0.08 m high, then the pedestal: its front slopes out from the plinth (the pedestal is w * 0.40 wide
     * at 0.08 m and dp * 0.12 ahead, dp * 0.3 ahead at h * 0.55), under the deck. */
    (void)props3i_hull_box(&o, vec3(-w * 0.48f, 0.0f, -dp * 0.5f), vec3(w * 0.48f, 0.08f, dp * 0.34f));
    Brush3 *ped = props3i_hull_box(&o, vec3(-w * 0.5f, 0.0f, -dp * 0.5f), vec3(w * 0.5f, h * 0.64f, dp * 0.5f));
    props3i_hull_cut(&o, ped, vec3(0.0f, 0.08f, dp * 0.12f), vec3(0.0f, -(dp * 0.18f), h * 0.55f - 0.08f));
    const Vec3 deck_up = vec3(0.0f, SDL_cosf(0.3f), SDL_sinf(0.3f));
    props3i_hull_cut(&o, ped, vec3_add(vec3(0.0f, h * 0.57f, dp * 0.2f), vec3_scale(deck_up, 0.03f)), deck_up);
    /* The deck of keys, turned 0.3 rad so it falls to the front, 0.03 m thick (its keys 0.01 m proud), its middle
     * h * 0.57 up and dp * 0.2 ahead: it stands out past the pedestal. */
    const Vec3 deck_ahead = vec3(0.0f, -SDL_sinf(0.3f), SDL_cosf(0.3f));
    (void)props3i_hull_oriented(&o, vec3(0.0f, h * 0.57f, dp * 0.2f), vec3(1, 0, 0), deck_up, deck_ahead,
                                vec3(w * 0.5f, 0.04f, dp * 0.3f + 0.004f));
    /* The screen's housing and its hood: a slab leaning back 0.2 rad from h * 0.61 up and dp * 0.3 behind, h * 0.39
     * tall with the hood on top, from 0.05 m behind its middle to the hood's front 0.12 m ahead. */
    const Vec3 foot = vec3(0.0f, h * 0.61f, -dp * 0.3f);
    const Vec3 up = vec3(0.0f, SDL_cosf(0.2f), -SDL_sinf(0.2f)), ahead = vec3(0.0f, SDL_sinf(0.2f), SDL_cosf(0.2f));
    const float tall = h * 0.39f + 0.026f, back = 0.05f, front = 0.12f;
    Brush3 *screen = props3i_hull_box(&o, vec3(-w * 0.52f, foot.y - 0.05f, foot.z + tall * up.z - back - 0.05f),
                                      vec3(w * 0.52f, foot.y + tall + 0.03f, foot.z + front + 0.02f));
    props3i_hull_cut(&o, screen, foot, vec3_scale(up, -1.0f));                                    /* its foot */
    props3i_hull_cut(&o, screen, vec3_add(foot, vec3_scale(up, tall)), up);                       /* the hood's top */
    props3i_hull_cut(&o, screen, vec3_add(foot, vec3_scale(ahead, front)), ahead);                /* the screen's face */
    props3i_hull_cut(&o, screen, vec3_sub(foot, vec3_scale(ahead, back)), vec3_scale(ahead, -1.0f));   /* its back */
    return props3i_hull_end(&o, yaw);
}

/* ---- The pipe run ------------------------------------------------------------------------- */

int props3_pipes_hulls(const Props3Pipes *p, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const int count = SDL_clamp(p->count, 1, 4);
    const float r = p->radius, half = p->length * 0.5f;
    const float stack = (float)(count - 1) * (2.0f * r + p->gap);
    /* The pipes sit a gap apart (a few centimetres), joined by their brackets: the run is one block from the wall
     * to the couplings' front (r * 1.3 over the axis), a flange's reach (r * 1.5) past the pipes' ends, from the
     * brackets' lowest edge to their top. */
    (void)props3i_hull_box(&o, vec3(-half - r * 1.5f, p->height - r - 0.07f, 0.0f),
                           vec3(half + r * 1.5f, p->height + stack + r + 0.07f, p->stand_off + r * 1.3f));
    if (p->cable) {   /* the cable sags under the lowest pipe, between the first bracket and the last */
        (void)props3i_hull_box(&o, vec3(-half + 0.1f, p->height - r - 0.2f, p->stand_off - 0.02f),
                               vec3(half - 0.1f, p->height - r - 0.07f, p->stand_off + 0.02f));
    }
    return props3i_hull_end(&o, yaw);
}

/* ---- The vent and the locker: their housings ------------------------------------------------ */

int props3_vent_hulls(const Props3Vent *v, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    (void)props3i_hull_solid(&o, props3_vent_solid(v));
    return props3i_hull_end(&o, yaw);
}

int props3_locker_hulls(const Props3Locker *l, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    (void)props3i_hull_solid(&o, props3_locker_solid(l));   /* an open door is not counted, as in the solid */
    return props3i_hull_end(&o, yaw);
}

/* ---- The tank: a lying cylinder with domed ends, on two cradles and skids, with its pipework -- */

/* The shell: a box round it, its four long edges cut at 45 degrees to an octagon round the shell, and each end's
 * eight-sided cone (the dome: from the shell's radius at 'half' to 0.74 of it, 0.32 of the radius further out;
 * then a nearly flat cap out to 0.46 of the radius) cut on its four sides. */
static void tank_shell(Props3HullOut *o, const Props3Tank *t, float yc, float half)
{
    const float r = t->radius, end = half + r * 0.46f;
    Brush3 *b = props3i_hull_box(o, vec3(-end, yc - r, -r), vec3(end, yc + r, r));
    for (int sy = -1; sy <= 1; sy += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            const Vec3 n = vec3(0.0f, (float)sy * 0.70710678f, (float)sz * 0.70710678f);
            props3i_hull_cut(o, b, vec3_add(vec3(0.0f, yc, 0.0f), vec3_scale(n, r)), n);
        }
    }
    const float slope_x = r * 0.26f, slope_out = r * 0.32f;   /* the dome's cone: in by 0.26 r over 0.32 r */
    for (int sx = -1; sx <= 1; sx += 2) {
        const float x = (float)sx;
        props3i_hull_cut(o, b, vec3(x * half, yc + r, 0.0f), vec3(x * slope_x, slope_out, 0.0f));
        props3i_hull_cut(o, b, vec3(x * half, yc - r, 0.0f), vec3(x * slope_x, -slope_out, 0.0f));
        props3i_hull_cut(o, b, vec3(x * half, yc, r), vec3(x * slope_x, 0.0f, slope_out));
        props3i_hull_cut(o, b, vec3(x * half, yc, -r), vec3(x * slope_x, 0.0f, -slope_out));
    }
}

int props3_tank_hulls(const Props3Tank *t, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float r = t->radius, half = t->length * 0.5f, yc = t->cradle + r;
    tank_shell(&o, t, yc, half);
    /* The two cradles (saddles 0.1 m thick at 0.62 of the half length, up to 0.4 r into the shell) and, under each,
     * its skid along the floor. */
    for (int s = -1; s <= 1; s += 2) {
        const float x = (float)s * half * 0.62f;
        (void)props3i_hull_box(&o, vec3(x - 0.05f, 0.0f, -r * 0.92f), vec3(x + 0.05f, t->cradle + r * 0.4f, r * 0.92f));
        (void)props3i_hull_box(&o, vec3(-half * 0.8f, 0.0f, (float)s * r * 0.7f - 0.045f),
                               vec3(half * 0.8f, 0.06f, (float)s * r * 0.7f + 0.045f));
    }
    /* The pipework: the valve on top (a stem and a flange 0.13 wide), the drain at one end (out, then down to the
     * floor) and the gauge on the front. */
    const float vx = half * 0.3f, dx = half + r * 0.45f;
    (void)props3i_hull_box(&o, vec3(vx - 0.13f, yc + r * 0.9f, -0.13f), vec3(vx + 0.13f, yc + r + 0.225f, 0.13f));
    (void)props3i_hull_box(&o, vec3(dx - 0.05f, yc - 0.045f, -0.045f), vec3(dx + 0.12f + 0.045f, yc + 0.045f, 0.045f));
    (void)props3i_hull_box(&o, vec3(dx + 0.12f - 0.045f, 0.0f, -0.045f), vec3(dx + 0.12f + 0.045f, yc + 0.045f, 0.045f));
    (void)props3i_hull_box(&o, vec3(-half * 0.3f - 0.1f, yc - 0.1f, r * 0.9f), vec3(-half * 0.3f + 0.1f, yc + 0.1f, r + 0.076f));
    return props3i_hull_end(&o, yaw);
}

/* ---- The ceiling light ---------------------------------------------------------------------------- */

int props3_ceiling_light_hulls(const Props3CeilingLight *l, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float hx = l->length * 0.5f, hz = l->width * 0.5f, y = -l->drop;
    /* The housing, its end caps, the tube and the cage: one block from the housing's top to the cage's underside. */
    (void)props3i_hull_box(&o, vec3(-hx, y - 0.175f, -hz), vec3(hx, y, hz));
    for (int s = -1; s <= 1; s += 2) {   /* two stems, each from a plate on the ceiling */
        const float x = (float)s * hx * 0.7f;
        (void)props3i_hull_box(&o, vec3(x - 0.018f, y, -0.018f), vec3(x + 0.018f, 0.0f, 0.018f));
        (void)props3i_hull_box(&o, vec3(x - 0.06f, -0.02f, -0.06f), vec3(x + 0.06f, 0.0f, 0.06f));
    }
    return props3i_hull_end(&o, yaw);
}

/* ---- The railing ------------------------------------------------------------------------------------ */

int props3_railing_hulls(const Props3Railing *r, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float half = r->length * 0.5f, rr = r->radius;
    const int posts = SDL_clamp((int)SDL_ceilf(r->length / SDL_max(r->post_gap, 0.3f)) + 1, 2, 32);
    for (int i = 0; i < posts; i++) {   /* each post with the plate under it */
        const float x = -half + 0.07f + (r->length - 0.14f) * (float)i / (float)(posts - 1);
        (void)props3i_hull_box(&o, vec3(x - 0.07f, 0.0f, -0.07f), vec3(x + 0.07f, 0.024f, 0.07f));
        (void)props3i_hull_box(&o, vec3(x - rr * 1.4f, 0.0f, -rr * 1.4f), vec3(x + rr * 1.4f, r->height, rr * 1.4f));
    }
    (void)props3i_hull_box(&o, vec3(-half, r->height - rr * 1.25f, -rr * 1.25f), vec3(half, r->height + rr * 1.25f, rr * 1.25f));
    const int rails = SDL_clamp(r->rails, 0, 3);
    for (int i = 0; i < rails; i++) {
        const float y = r->kick + (r->height - r->kick) * (float)(i + 1) / (float)(rails + 1);
        (void)props3i_hull_box(&o, vec3(-half, y - rr, -rr), vec3(half, y + rr, rr));
    }
    if (r->kick > 0.0f) (void)props3i_hull_box(&o, vec3(-half, 0.02f, -0.008f), vec3(half, 0.02f + r->kick, 0.008f));
    return props3i_hull_end(&o, yaw);
}

/* ---- The girder and the truss ------------------------------------------------------------------------- */

/* The truss: two chords, a post at every bay's end, a diagonal across every bay and a gusset at each joint. */
static void truss_hulls(Props3HullOut *o, const Props3Girder *g)
{
    const float half = g->length * 0.5f, t = g->thick, hw = g->width * 0.5f, lo = t * 2.0f, hi = g->height - t * 2.0f;
    const int bays = SDL_clamp((int)(g->length / SDL_max(g->bay, 0.2f) + 0.5f), 1, 32);
    (void)props3i_hull_box(o, vec3(-half, 0.0f, -hw), vec3(half, lo, hw));
    (void)props3i_hull_box(o, vec3(-half, hi, -hw), vec3(half, g->height, hw));
    for (int i = 0; i <= bays; i++) {
        const float x = -half + t + (g->length - 2.0f * t) * (float)i / (float)bays;
        (void)props3i_hull_box(o, vec3(x - t * 0.8f, lo, -t * 0.8f), vec3(x + t * 0.8f, hi, t * 0.8f));
        if (i < bays) {
            const float next = -half + t + (g->length - 2.0f * t) * (float)(i + 1) / (float)bays;
            const bool up = i % 2 == 0;
            const Vec3 a = vec3(x, up ? lo : hi, 0.0f), b = vec3(next, up ? hi : lo, 0.0f);
            const float len = vec3_length(vec3_sub(b, a));
            const Vec3 along = vec3_scale(vec3_sub(b, a), 1.0f / len);
            (void)props3i_hull_oriented(o, vec3_scale(vec3_add(a, b), 0.5f), along, vec3(-along.y, along.x, 0.0f), vec3(0, 0, 1),
                                        vec3(len * 0.5f, t * 0.9f, t * 0.9f));
        }
        const float gx = SDL_clamp(x, -half + 0.12f, half - 0.12f);   /* the end gussets are moved in */
        (void)props3i_hull_box(o, vec3(gx - 0.12f, lo, -(t * 0.8f + 0.006f)), vec3(gx + 0.12f, lo + 0.14f, t * 0.8f + 0.006f));
        (void)props3i_hull_box(o, vec3(gx - 0.12f, hi - 0.14f, -(t * 0.8f + 0.006f)), vec3(gx + 0.12f, hi, t * 0.8f + 0.006f));
    }
}

int props3_girder_hulls(const Props3Girder *g, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const float half = g->length * 0.5f, t = g->thick, hw = g->width * 0.5f;
    if (g->truss) {
        truss_hulls(&o, g);
    } else {   /* two flanges, the web between them, and the plates stiffening it */
        (void)props3i_hull_box(&o, vec3(-half, 0.0f, -hw), vec3(half, t, hw));
        (void)props3i_hull_box(&o, vec3(-half, g->height - t, -hw), vec3(half, g->height, hw));
        (void)props3i_hull_box(&o, vec3(-half, t, -t * 0.5f), vec3(half, g->height - t, t * 0.5f));
        const int stiffeners = SDL_clamp((int)(g->length / SDL_max(g->bay, 0.2f) + 0.5f), 1, 32);
        for (int i = 0; i <= stiffeners; i++) {
            const float x = -half + t + (g->length - 2.0f * t) * (float)i / (float)stiffeners;
            (void)props3i_hull_box(&o, vec3(x - t * 0.4f, t, -hw * 0.92f), vec3(x + t * 0.4f, g->height - t, hw * 0.92f));
        }
    }
    return props3i_hull_end(&o, yaw);
}

/* ---- Wreckage: rubble and the hull fragment ---------------------------------------------------------------- */

int props3_rubble_hulls(const Props3Rubble *r, Vec3 base, float yaw, Brush3 *out, int max)
{
    /* Every piece's place is a seed's: the heap's outline changes with it, so the hull is the heap's solid, the
     * core every seed covers. */
    Props3HullOut o = props3i_hull_begin(base, out, max);
    (void)props3i_hull_solid(&o, props3_rubble_solid(r));
    return props3i_hull_end(&o, yaw);
}

int props3_hull_fragment_hulls(const Props3Hull *h, Vec3 base, float yaw, Brush3 *out, int max)
{
    Props3HullOut o = props3i_hull_begin(base, out, max);
    const int panels = SDL_clamp(h->panels, 3, 10);
    const float arc = SDL_clamp(h->arc, 0.3f, SDL_PI_F), half = h->length * 0.5f, R = h->radius;
    const float sink = R * SDL_cosf(arc * 0.5f), da = arc / (float)panels;
    /* One slab per plate, 0.2 m thick inside the skin (the ribs and stringers stand in that), as long as the piece
     * whatever each plate's torn ends (a seed's). Under the arch is empty. */
    for (int i = 0; i < panels; i++) {
        const float tm = -arc * 0.5f + da * ((float)i + 0.5f);
        const Vec3 radial = vec3(0.0f, SDL_cosf(tm), SDL_sinf(tm)), tangent = vec3(0.0f, -SDL_sinf(tm), SDL_cosf(tm));
        const Vec3 c = vec3_add(vec3(0.0f, -sink, 0.0f), vec3_scale(radial, R - 0.1f));
        Brush3 *slab = props3i_hull_oriented(&o, c, vec3(1, 0, 0), radial, tangent, vec3(half, 0.1f, R * SDL_sinf(da * 0.5f)));
        props3i_hull_cut(&o, slab, vec3(0, 0, 0), vec3(0, -1, 0));   /* its edges rest on the ground, not in it */
    }
    return props3i_hull_end(&o, yaw);
}
