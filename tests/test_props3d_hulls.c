/* =============================================================================
 * tests/test_props3d_hulls.c: the props' hulls (render3d/props3d_hulls.h),
 * with no window
 *
 * Every prop is drawn into a COLLECTING Depth3 (depth3_begin_collect: the
 * vertices land in an array here) on a frame that stands off the origin and
 * is turned, and its hulls are made for the same place and yaw. Then:
 *   - COVER: every corner drawn lies in one of the prop's hulls, within a few
 *     centimetres (the trim boards, keys and handles a hull leaves out). This
 *     is what stops a drawing from drifting away from its hulls.
 *   - INSIDE: no hull reaches further than the prop's clip box grown by what
 *     the drawing itself reaches out of it (a tank's valve, a pipe run's ends).
 *   - COUNT: the count returned does not depend on the array's size; a small
 *     array gets the first hulls, and nothing past its end is written.
 *   - SHOTS: a trace beside a pillar's shaft, inside its clip box, passes; a
 *     trace into the shaft stops; a turned tank's hulls leave the space
 *     between its cradles open.
 * The wreckage (rubble, hull fragment) is checked INSIDE only: its pieces are
 * a seed's and its torn teeth stand outside every hull.
 *
 * Names carry a ph_ prefix: this test is built with every game, and
 * test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render3d/props3d.h"
#include "render3d/props3d_fittings.h"
#include "render3d/props3d_hulls.h"

enum { PH_CAPACITY = 60000, PH_MAX = PROPS3_HULLS_TYPICAL + 8 };
static Depth3Vertex ph_buffer[PH_CAPACITY];   /* static: 2.9 MB, never on the stack */
static Depth3 ph_d;
static Brush3 ph_hulls[PH_MAX];
static float ph_yaw;   /* the yaw the prop in hand is drawn at (a lamp post takes a yaw, not a frame) */

typedef enum PhKind {
    PH_CRATE, PH_BARREL, PH_HAZARD_BARREL, PH_PANEL, PH_PILLAR, PH_ARCH, PH_LAMP, PH_CONSOLE, PH_PIPES, PH_VENT, PH_LOCKER,
    PH_TANK, PH_HAZARD_TANK, PH_CEILING_LIGHT, PH_RAILING, PH_GIRDER, PH_TRUSS, PH_RUBBLE, PH_FRAGMENT, PH_KINDS
} PhKind;

static const char *const PH_NAMES[PH_KINDS] = {
    "crate", "barrel", "hazard barrel", "panel", "pillar", "arch", "lamp", "console", "pipes", "vent", "locker",
    "tank", "hazard tank", "ceiling light", "railing", "girder", "truss", "rubble", "fragment" };

/* Draws kind 'k' on 'f'; returns its clip box's solid (what a game's clip brush is made from). */
static Props3Solid ph_draw(PhKind k, const Frame3 *f)
{
    Depth3 *d = &ph_d;
    switch (k) {
    case PH_CRATE:          { const Props3Crate p = props3_crate_default(); props3_crate(d, f, &p); return props3_crate_solid(&p); }
    case PH_BARREL:
    case PH_HAZARD_BARREL:  { const Props3Barrel p = props3_barrel_default(k == PH_HAZARD_BARREL); props3_barrel(d, f, &p); return props3_barrel_solid(&p); }
    case PH_PANEL:          { const Props3Panel p = props3_panel_default(); props3_wall_panel(d, f, &p); return props3_panel_solid(&p); }
    case PH_PILLAR:         { const Props3Pillar p = props3_pillar_default(); props3_pillar(d, f, &p); return props3_pillar_solid(&p); }
    case PH_ARCH:           { const Props3Arch p = props3_arch_default(); props3_arch(d, f, &p);
                              const float top = p.height + p.width * 0.5f + p.post * 2.15f;   /* the curve's crown (the posts' solids stop at the springing) */
                              return (Props3Solid){ vec3(0, top * 0.5f, 0), vec3(p.width * 0.5f + p.post * 2.0f, top * 0.5f, p.depth * 1.08f) }; }
    case PH_LAMP:           { const Props3Lamp p = props3_lamp_default(); (void)props3_lamp_post(d, f->o, ph_yaw, &p); return props3_lamp_solid(&p); }
    case PH_CONSOLE:        { const Props3Console p = props3_console_default(); props3_console(d, f, &p, 1.0f); return props3_console_solid(&p); }
    case PH_PIPES:          { const Props3Pipes p = props3_pipes_default(); props3_pipes(d, f, &p); return props3_pipes_solid(&p); }
    case PH_VENT:           { const Props3Vent p = props3_vent_default(); props3_vent(d, f, &p, 0.4f); return props3_vent_solid(&p); }
    case PH_LOCKER:         { const Props3Locker p = props3_locker_default(); props3_locker(d, f, &p); return props3_locker_solid(&p); }
    case PH_TANK:
    case PH_HAZARD_TANK:    { const Props3Tank p = props3_tank_default(k == PH_HAZARD_TANK); props3_tank(d, f, &p); return props3_tank_solid(&p); }
    case PH_CEILING_LIGHT:  { const Props3CeilingLight p = props3_ceiling_light_default(); (void)props3_ceiling_light(d, f, &p); return props3_ceiling_light_solid(&p); }
    case PH_RAILING:        { const Props3Railing p = props3_railing_default(); props3_railing(d, f, &p); return props3_railing_solid(&p); }
    case PH_GIRDER:
    case PH_TRUSS:          { const Props3Girder p = props3_girder_default(k == PH_TRUSS); props3_girder(d, f, &p); return props3_girder_solid(&p); }
    case PH_RUBBLE:         { const Props3Rubble p = props3_rubble_default(); props3_rubble(d, f, &p, 9); return props3_rubble_solid(&p); }
    default:                { const Props3Hull p = props3_hull_default(); props3_hull(d, f, &p, 5); return props3_hull_solid(&p); }
    }
}

/* Kind 'k''s hulls at 'base', turned by 'yaw'. */
static int ph_make(PhKind k, Vec3 base, float yaw, Brush3 *out, int max)
{
    switch (k) {
    case PH_CRATE:          { const Props3Crate p = props3_crate_default(); return props3_crate_hulls(&p, base, yaw, out, max); }
    case PH_BARREL:
    case PH_HAZARD_BARREL:  { const Props3Barrel p = props3_barrel_default(k == PH_HAZARD_BARREL); return props3_barrel_hulls(&p, base, yaw, out, max); }
    case PH_PANEL:          { const Props3Panel p = props3_panel_default(); return props3_panel_hulls(&p, base, yaw, out, max); }
    case PH_PILLAR:         { const Props3Pillar p = props3_pillar_default(); return props3_pillar_hulls(&p, base, yaw, out, max); }
    case PH_ARCH:           { const Props3Arch p = props3_arch_default(); return props3_arch_hulls(&p, base, yaw, out, max); }
    case PH_LAMP:           { const Props3Lamp p = props3_lamp_default(); return props3_lamp_hulls(&p, base, yaw, out, max); }
    case PH_CONSOLE:        { const Props3Console p = props3_console_default(); return props3_console_hulls(&p, base, yaw, out, max); }
    case PH_PIPES:          { const Props3Pipes p = props3_pipes_default(); return props3_pipes_hulls(&p, base, yaw, out, max); }
    case PH_VENT:           { const Props3Vent p = props3_vent_default(); return props3_vent_hulls(&p, base, yaw, out, max); }
    case PH_LOCKER:         { const Props3Locker p = props3_locker_default(); return props3_locker_hulls(&p, base, yaw, out, max); }
    case PH_TANK:
    case PH_HAZARD_TANK:    { const Props3Tank p = props3_tank_default(k == PH_HAZARD_TANK); return props3_tank_hulls(&p, base, yaw, out, max); }
    case PH_CEILING_LIGHT:  { const Props3CeilingLight p = props3_ceiling_light_default(); return props3_ceiling_light_hulls(&p, base, yaw, out, max); }
    case PH_RAILING:        { const Props3Railing p = props3_railing_default(); return props3_railing_hulls(&p, base, yaw, out, max); }
    case PH_GIRDER:
    case PH_TRUSS:          { const Props3Girder p = props3_girder_default(k == PH_TRUSS); return props3_girder_hulls(&p, base, yaw, out, max); }
    case PH_RUBBLE:         { const Props3Rubble p = props3_rubble_default(); return props3_rubble_hulls(&p, base, yaw, out, max); }
    default:                { const Props3Hull p = props3_hull_default(); return props3_hull_fragment_hulls(&p, base, yaw, out, max); }
    }
}

/* True if 'p' lies in one of the 'n' hulls, or within 'tol' of it. */
static bool ph_covered(const Brush3 *h, int n, Vec3 p, float tol)
{
    for (int i = 0; i < n; i++) {
        if (brush3_contains(&h[i], p, -tol)) return true;
    }
    return false;
}

static void ph_begin(void)
{
    depth3_begin_collect(&ph_d, ph_buffer, PH_CAPACITY);
    (void)depth3_begin(&ph_d, NULL);
}

/* The prop's hulls cover every corner it draws, within 'tol' (4 cm: trim boards, keys, handles). */
static void test_cover(PhKind k, float yaw, Vec3 base, int n)
{
    const Frame3 f = frame3_yaw(base, yaw);
    ph_yaw = yaw;
    ph_begin();
    (void)ph_draw(k, &f);
    CHECK(ph_d.count > 0 && ph_d.dropped == 0);
    int missed = 0;
    float worst = 0.0f;
    for (Uint32 i = 0; i < ph_d.count; i++) {
        const Vec3 p = vec3(ph_buffer[i].x, ph_buffer[i].y, ph_buffer[i].z);
        if (ph_covered(ph_hulls, n, p, 0.04f)) continue;
        missed++;
        float best = 1e9f;   /* how far outside: the least margin that would take it */
        for (float tol = 0.04f; tol < 0.6f && best > 1e8f; tol += 0.01f) {
            if (ph_covered(ph_hulls, n, p, tol)) best = tol;
        }
        worst = SDL_max(worst, best);
        if (SDL_getenv("PH_DEBUG")) printf("   miss local %.3f %.3f %.3f\n", p.x-base.x, p.y-base.y, p.z-base.z);
    }
    if (missed > 0) printf("  %s (yaw %.2f): %d of %u corners outside every hull, the worst %.2f m\n", PH_NAMES[k], yaw, missed, ph_d.count, worst);
    CHECK(missed == 0);
}

/* No hull reaches past the clip box grown by 'grow' (the drawing's own reach out of it). */
static void test_inside(PhKind k, float yaw, Vec3 base, int n, float grow)
{
    const Frame3 f = frame3_yaw(base, yaw);
    ph_yaw = yaw;
    ph_begin();
    const Props3Solid s = ph_draw(k, &f);
    grow += 1e-3f;   /* a hull that is the clip box exactly, turned and turned back */
    Vec3 lo, hi;
    props3_solid_box(&f, &s, &lo, &hi);
    for (int i = 0; i < n; i++) {
        const Brush3 *b = &ph_hulls[i];
        const bool in = b->mins.x >= lo.x - grow && b->mins.y >= lo.y - grow && b->mins.z >= lo.z - grow &&
                        b->maxs.x <= hi.x + grow && b->maxs.y <= hi.y + grow && b->maxs.z <= hi.z + grow;
        if (!in) printf("  %s hull %d: (%.2f %.2f %.2f)..(%.2f %.2f %.2f) past the clip box (%.2f %.2f %.2f)..(%.2f %.2f %.2f)\n", PH_NAMES[k], i,
                        b->mins.x, b->mins.y, b->mins.z, b->maxs.x, b->maxs.y, b->maxs.z, lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
        CHECK(in);
    }
}

static void test_every_kind(void)
{
    static const float GROW[PH_KINDS] = {   /* how far a hull may reach out of the clip box */
        0.0f, 0.06f, 0.06f, 0.0f, 0.0f, 0.05f, 0.7f, 0.05f, 0.25f, 0.0f, 0.0f,
        0.3f, 0.3f, 0.05f, 0.1f, 0.0f, 0.0f, 0.0f, 0.05f };
    static const bool COVER[PH_KINDS] = {   /* wreckage has loose pieces and torn teeth: no cover test */
        true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, false, false };
    const float yaws[3] = { 0.0f, 0.7f, -2.3f };
    for (int k = 0; k < PH_KINDS; k++) {
        for (int y = 0; y < 3; y++) {
            const Vec3 base = vec3(3.0f, 0.5f, -2.0f);
            const int n = ph_make((PhKind)k, base, yaws[y], ph_hulls, PH_MAX);
            CHECK(n > 0 && n <= PROPS3_HULLS_TYPICAL);
            if (COVER[k]) test_cover((PhKind)k, yaws[y], base, n);
            test_inside((PhKind)k, yaws[y], base, n, GROW[k]);
            /* The count does not depend on the array; a small array gets the first hulls and nothing past its end. */
            CHECK(ph_make((PhKind)k, base, yaws[y], NULL, 0) == n);
            Brush3 small[2];
            SDL_memset(small, 0x5a, sizeof small);
            CHECK(ph_make((PhKind)k, base, yaws[y], small, 1) == n);
            CHECK(small[0].plane_count == ph_hulls[0].plane_count && small[1].plane_count == 0x5a5a5a5a);
        }
    }
}

/* A hull is convex and whole: its box has volume, and every hull holds its own middle. */
static void test_hulls_are_solids(void)
{
    for (int k = 0; k < PH_KINDS; k++) {
        const int n = ph_make((PhKind)k, vec3(0, 0, 0), 0.0f, ph_hulls, PH_MAX);
        for (int i = 0; i < n; i++) {
            const Brush3 *b = &ph_hulls[i];
            const Vec3 mid = vec3((b->mins.x + b->maxs.x) * 0.5f, (b->mins.y + b->maxs.y) * 0.5f, (b->mins.z + b->maxs.z) * 0.5f);
            CHECK(b->maxs.x > b->mins.x && b->maxs.y > b->mins.y && b->maxs.z > b->mins.z);
            CHECK(b->plane_count >= 6 && b->plane_count <= BRUSH3_MAX_PLANES);
            if (k != PH_ARCH && k != PH_FRAGMENT) CHECK(brush3_contains(b, mid, 0.0f));   /* (a curve's block may be thin) */
        }
    }
}

/* Traces against the hulls: a shot passes where only the box is, and stops where something is drawn. */
static bool ph_hit(int n, Vec3 from, Vec3 to)
{
    Trace3 t;
    brush3_trace_begin(&t);
    for (int i = 0; i < n; i++) {
        if (brush3_trace_may_touch(&ph_hulls[i], from, to, vec3(0, 0, 0))) brush3_trace_clip(&t, &ph_hulls[i], i, from, to, vec3(0, 0, 0));
    }
    brush3_trace_finish(&t, from, to);
    return t.fraction < 1.0f;
}

static void test_shots(void)
{
    /* The pillar: its shaft is narrower than its plinth, so a shot at 1.5 m high, 0.43 m from the axis, misses the
     * shaft's 0.35 m, though the clip box (0.47 m) holds it. */
    const Props3Pillar pillar = props3_pillar_default();
    int n = props3_pillar_hulls(&pillar, vec3(0, 0, 0), 0.0f, ph_hulls, PH_MAX);
    CHECK(!ph_hit(n, vec3(0.43f, 1.5f, -3.0f), vec3(0.43f, 1.5f, 3.0f)));
    CHECK(ph_hit(n, vec3(0.2f, 1.5f, -3.0f), vec3(0.2f, 1.5f, 3.0f)));
    CHECK(ph_hit(n, vec3(0.43f, 0.15f, -3.0f), vec3(0.43f, 0.15f, 3.0f)));   /* but the plinth stops it */
    /* The tank, turned half a circle: a shot low between its cradles passes under the shell, and one along it hits a cradle. */
    const Props3Tank tank = props3_tank_default(false);
    n = props3_tank_hulls(&tank, vec3(0, 0, 0), SDL_PI_F, ph_hulls, PH_MAX);
    CHECK(ph_hit(n, vec3(-4.0f, 0.15f, 0.0f), vec3(4.0f, 0.15f, 0.0f)));          /* along it: a cradle */
    CHECK(!ph_hit(n, vec3(0.0f, 0.15f, -3.0f), vec3(0.0f, 0.15f, 3.0f)));       /* between the cradles, under the shell */
    CHECK(ph_hit(n, vec3(0.0f, 0.9f, -3.0f), vec3(0.0f, 0.9f, 3.0f)));          /* through the shell */
}

int main(void)
{
    printf("test_props3d_hulls\n");
    test_every_kind();
    test_hulls_are_solids();
    test_shots();
    return test_finish();
}
