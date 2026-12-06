/* =============================================================================
 * render3d/building3d_roof.c: every roof shape of render3d/building3d.h,
 * with its gable ends, parapets, fascias and soffits
 *
 * A pitched roof is worked out in a ROOF FRAME: 's' along the ridge, 't'
 * across it, so one piece of code covers a ridge along the street and one
 * running back from it. The slopes reach past the walls by the overhang
 * (not on a shared side), dropping as they go, so the pitch is kept. At
 * NEAR the eaves get a fascia board and a soffit under the overhang, the
 * gables bargeboards, the ridge a capping; MID and FAR keep the shapes.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A mass's roof in its own frame: s along the ridge, t across it; the
 * overhang at each of the four edges (0 on a shared side). */
typedef struct RoofFrame {
    float s0, s1, t0, t1;
    float os0, os1, ot0, ot1;
    bool  along_w;
    bool  end0, end1;   /* the walls at s0 and s1 are drawn (not shared) */
} RoofFrame;

/* The local point at (s, y, t) of the roof frame. */
static Vec3 rp(const RoofFrame *f, float s, float y, float t)
{
    return f->along_w ? vec3(t, y, s) : vec3(s, y, t);
}

/* A direction in the roof frame (ds, dy, dt) as a local one. */
static Vec3 rd(const RoofFrame *f, float ds, float dy, float dt)
{
    return f->along_w ? vec3(dt, dy, ds) : vec3(ds, dy, dt);
}

static RoofFrame roof_frame(const Building3Mass *m)
{
    RoofFrame f;   /* filled whole below, one way or the other */
    const float o = m->overhang;
    const bool sh_l = (m->shared >> BUILDING3_LEFT) & 1, sh_r = (m->shared >> BUILDING3_RIGHT) & 1;
    const bool sh_f = (m->shared >> BUILDING3_FRONT) & 1, sh_b = (m->shared >> BUILDING3_BACK) & 1;
    if (!m->ridge_along_w) {
        f = (RoofFrame){ m->u0, m->u1, m->w0, m->w1, sh_l ? 0 : o, sh_r ? 0 : o, sh_f ? 0 : o, sh_b ? 0 : o, false, !sh_l, !sh_r };
    } else {
        f = (RoofFrame){ m->w0, m->w1, m->u0, m->u1, sh_f ? 0 : o, sh_b ? 0 : o, sh_l ? 0 : o, sh_r ? 0 : o, true, !sh_f, !sh_b };
    }
    return f;
}

/* A fascia board under eave line a..b (local points at the eave's edge)
 * facing 'out', and its soffit back to the wall at 'wall_a', 'wall_b'. */
static void fascia(B3Out *o, const Building3Mass *m, Vec3 a, Vec3 b, Vec3 wall_a, Vec3 wall_b, Vec3 out)
{
    const float drop = 0.2f;
    const Vec3 a1 = vec3(a.x, a.y - drop, a.z), b1 = vec3(b.x, b.y - drop, b.z);
    b3_quad(o, a, b, b1, a1, out, m->trim, o->mat.plain, 0.0f);
    const Vec3 wa = vec3(wall_a.x, a1.y, wall_a.z), wb = vec3(wall_b.x, b1.y, wall_b.z);
    b3_quad(o, a1, b1, wb, wa, vec3(0, -1, 0), b3_shade(m->trim, 0.85f), o->mat.plain, 0.0f);
}

/* A gable or portal roof: two slopes, the gable ends in the wall's colour. */
static void gable(B3Out *o, const Building3Mass *m, float code)
{
    const RoofFrame f = roof_frame(m);
    const float e = m->eaves, p = m->pitch, tm = (f.t0 + f.t1) * 0.5f, r = e + (tm - f.t0) * p;
    const float sa = f.s0 - f.os0, sb = f.s1 + f.os1, ya = e - f.ot0 * p, yb = e - f.ot1 * p;
    const float ta = f.t0 - f.ot0, tb = f.t1 + f.ot1;
    b3_quad(o, rp(&f, sa, ya, ta), rp(&f, sb, ya, ta), rp(&f, sb, r, tm), rp(&f, sa, r, tm), rd(&f, 0, 1, -p), m->roof_color, code, 0.0f);
    b3_quad(o, rp(&f, sa, yb, tb), rp(&f, sb, yb, tb), rp(&f, sb, r, tm), rp(&f, sa, r, tm), rd(&f, 0, 1, p), m->roof_color, code, 0.0f);
    if (f.end0) b3_tri(o, rp(&f, f.s0, e, f.t0), rp(&f, f.s0, e, f.t1), rp(&f, f.s0, r, tm), rd(&f, -1, 0, 0), m->wall, o->mat.plain, 0.0f);
    if (f.end1) b3_tri(o, rp(&f, f.s1, e, f.t0), rp(&f, f.s1, e, f.t1), rp(&f, f.s1, r, tm), rd(&f, 1, 0, 0), m->wall, o->mat.plain, 0.0f);
    if (o->level != BUILDING3_NEAR) return;
    if (f.ot0 > 0.0f) fascia(o, m, rp(&f, sa, ya, ta), rp(&f, sb, ya, ta), rp(&f, sa, ya, f.t0), rp(&f, sb, ya, f.t0), rd(&f, 0, 0, -1));
    if (f.ot1 > 0.0f) fascia(o, m, rp(&f, sa, yb, tb), rp(&f, sb, yb, tb), rp(&f, sa, yb, f.t1), rp(&f, sb, yb, f.t1), rd(&f, 0, 0, 1));
    const Color board = m->trim;
    for (int end = 0; end < 2; end++) {   /* bargeboards along the verges */
        const float s = end == 0 ? sa : sb, os = end == 0 ? f.os0 : f.os1;
        if (os <= 0.0f) continue;
        const Vec3 out = rd(&f, end == 0 ? -1.0f : 1.0f, 0, 0);
        b3_quad(o, rp(&f, s, ya, ta), rp(&f, s, r, tm), rp(&f, s, r - 0.22f, tm), rp(&f, s, ya - 0.22f, ta), out, board, o->mat.plain, 0.0f);
        b3_quad(o, rp(&f, s, yb, tb), rp(&f, s, r, tm), rp(&f, s, r - 0.22f, tm), rp(&f, s, yb - 0.22f, tb), out, board, o->mat.plain, 0.0f);
    }
    const Color cap = b3_shade(m->roof_color, 0.75f);   /* the ridge's capping */
    b3_quad(o, rp(&f, sa, r - 0.02f, tm - 0.14f), rp(&f, sb, r - 0.02f, tm - 0.14f), rp(&f, sb, r + 0.07f, tm), rp(&f, sa, r + 0.07f, tm),
            rd(&f, 0, 1, -1), cap, code, 0.0f);
    b3_quad(o, rp(&f, sa, r - 0.02f, tm + 0.14f), rp(&f, sb, r - 0.02f, tm + 0.14f), rp(&f, sb, r + 0.07f, tm), rp(&f, sa, r + 0.07f, tm),
            rd(&f, 0, 1, 1), cap, code, 0.0f);
}

/* A hipped roof (a pyramid when the mass is square): four slopes. */
static void hip(B3Out *o, const Building3Mass *m, float code)
{
    const RoofFrame f = roof_frame(m);
    const float e = m->eaves, p = m->pitch, half = (f.t1 - f.t0) * 0.5f, tm = (f.t0 + f.t1) * 0.5f, r = m->ridge;
    float rs0 = f.s0 + half, rs1 = f.s1 - half;
    if (rs1 < rs0) rs0 = rs1 = (f.s0 + f.s1) * 0.5f;   /* shorter than wide: the ridge is a point */
    const float ov = m->overhang, ye = e - ov * p;
    const float sa = f.s0 - ov, sb = f.s1 + ov, ta = f.t0 - ov, tb = f.t1 + ov;
    const Vec3 r0 = rp(&f, rs0, r, tm), r1 = rp(&f, rs1, r, tm);
    const Vec3 c00 = rp(&f, sa, ye, ta), c10 = rp(&f, sb, ye, ta), c01 = rp(&f, sa, ye, tb), c11 = rp(&f, sb, ye, tb);
    b3_quad(o, c00, c10, r1, r0, rd(&f, 0, 1, -p), m->roof_color, code, 0.0f);
    b3_quad(o, c01, c11, r1, r0, rd(&f, 0, 1, p), m->roof_color, code, 0.0f);
    b3_tri(o, c00, c01, r0, rd(&f, -p, 1, 0), m->roof_color, code, 0.0f);
    b3_tri(o, c10, c11, r1, rd(&f, p, 1, 0), m->roof_color, code, 0.0f);
    if (o->level != BUILDING3_NEAR || ov <= 0.0f) return;
    fascia(o, m, c00, c10, rp(&f, sa, ye, f.t0), rp(&f, sb, ye, f.t0), rd(&f, 0, 0, -1));
    fascia(o, m, c01, c11, rp(&f, sa, ye, f.t1), rp(&f, sb, ye, f.t1), rd(&f, 0, 0, 1));
    fascia(o, m, c00, c01, rp(&f, f.s0, ye, ta), rp(&f, f.s0, ye, tb), rd(&f, -1, 0, 0));
    fascia(o, m, c10, c11, rp(&f, f.s1, ye, ta), rp(&f, f.s1, ye, tb), rd(&f, 1, 0, 0));
}

/* A mansard: a steep slope on every side up to an attic's height, a flat top. */
static void mansard(B3Out *o, const Building3Mass *m, float code)
{
    const float e = m->eaves, top = m->ridge, inset = (top - e) / 3.2f, ov = m->overhang;
    const float u0 = m->u0 - ov, u1 = m->u1 + ov, w0 = m->w0 - ov, w1 = m->w1 + ov, y0 = e - ov * 3.2f;
    const float iu0 = m->u0 + inset, iu1 = m->u1 - inset, iw0 = m->w0 + inset, iw1 = m->w1 - inset;
    b3_quad(o, vec3(u0, y0, w0), vec3(u1, y0, w0), vec3(iu1, top, iw0), vec3(iu0, top, iw0), vec3(0, 0.4f, -1), m->roof_color, code, 0.0f);
    b3_quad(o, vec3(u0, y0, w1), vec3(u1, y0, w1), vec3(iu1, top, iw1), vec3(iu0, top, iw1), vec3(0, 0.4f, 1), m->roof_color, code, 0.0f);
    b3_quad(o, vec3(u0, y0, w0), vec3(u0, y0, w1), vec3(iu0, top, iw1), vec3(iu0, top, iw0), vec3(-1, 0.4f, 0), m->roof_color, code, 0.0f);
    b3_quad(o, vec3(u1, y0, w0), vec3(u1, y0, w1), vec3(iu1, top, iw1), vec3(iu1, top, iw0), vec3(1, 0.4f, 0), m->roof_color, code, 0.0f);
    b3_quad(o, vec3(iu0, top, iw0), vec3(iu1, top, iw0), vec3(iu1, top, iw1), vec3(iu0, top, iw1), vec3(0, 1, 0),
            b3_shade(m->roof_color, 0.8f), o->mat.plain, 0.0f);
    if (o->level == BUILDING3_NEAR) {   /* a cornice under the slope */
        b3_box(o, vec3(m->u0 - ov - 0.05f, y0 - 0.25f, m->w0 - ov - 0.05f), vec3(m->u1 + ov + 0.05f, y0, m->w1 + ov + 0.05f),
               m->trim, o->mat.plain, B3_SKIP_TOP);
    }
}

/* A flat roof: the deck, and a parapet with its inner faces and coping. */
static void flat(B3Out *o, const Building3Mass *m)
{
    const float e = m->eaves, ph = m->parapet, th = ph > 0.0f ? 0.25f : 0.0f;
    const float u0 = m->u0, u1 = m->u1, w0 = m->w0, w1 = m->w1;
    const Color deck = { 0.30f, 0.30f, 0.31f, 1 };   /* felt and gravel, whatever the tiles elsewhere */
    const float y = o->level == BUILDING3_FAR ? e + ph : e;
    b3_quad(o, vec3(u0 + th, y, w0 + th), vec3(u1 - th, y, w0 + th), vec3(u1 - th, y, w1 - th), vec3(u0 + th, y, w1 - th),
            vec3(0, 1, 0), deck, o->mat.plain, 0.0f);
    if (ph <= 0.0f) return;
    const float t = e + ph;
    const Color cope = m->trim;
    b3_quad(o, vec3(u0, t, w0), vec3(u1, t, w0), vec3(u1, t, w0 + th), vec3(u0, t, w0 + th), vec3(0, 1, 0), cope, o->mat.plain, 0.0f);
    b3_quad(o, vec3(u0, t, w1 - th), vec3(u1, t, w1 - th), vec3(u1, t, w1), vec3(u0, t, w1), vec3(0, 1, 0), cope, o->mat.plain, 0.0f);
    b3_quad(o, vec3(u0, t, w0 + th), vec3(u0 + th, t, w0 + th), vec3(u0 + th, t, w1 - th), vec3(u0, t, w1 - th), vec3(0, 1, 0), cope, o->mat.plain, 0.0f);
    b3_quad(o, vec3(u1 - th, t, w0 + th), vec3(u1, t, w0 + th), vec3(u1, t, w1 - th), vec3(u1 - th, t, w1 - th), vec3(0, 1, 0), cope, o->mat.plain, 0.0f);
    if (o->level == BUILDING3_FAR) return;
    const Color in = b3_shade(m->wall, 0.85f);
    const float a0 = u0 + th, a1 = u1 - th, b0 = w0 + th, b1 = w1 - th;
    b3_quad(o, vec3(a0, e, b0), vec3(a1, e, b0), vec3(a1, t, b0), vec3(a0, t, b0), vec3(0, 0, 1), in, o->mat.plain, 0.0f);
    b3_quad(o, vec3(a0, e, b1), vec3(a1, e, b1), vec3(a1, t, b1), vec3(a0, t, b1), vec3(0, 0, -1), in, o->mat.plain, 0.0f);
    b3_quad(o, vec3(a0, e, b0), vec3(a0, e, b1), vec3(a0, t, b1), vec3(a0, t, b0), vec3(1, 0, 0), in, o->mat.plain, 0.0f);
    b3_quad(o, vec3(a1, e, b0), vec3(a1, e, b1), vec3(a1, t, b1), vec3(a1, t, b0), vec3(-1, 0, 0), in, o->mat.plain, 0.0f);
}

/* A sawtooth: teeth across t, each a slope and a glazed face, the end walls notched. */
static void sawtooth(B3Out *o, const Building3Mass *m, float code)
{
    const RoofFrame f = roof_frame(m);
    const float e = m->eaves, span = f.t1 - f.t0;
    const int teeth = SDL_max(1, (int)(span / 7.0f + 0.5f));
    const float tw = span / (float)teeth, th = m->ridge - e, dir = m->teeth_back ? 1.0f : -1.0f;
    for (int k = 0; k < teeth; k++) {
        const float ta = f.t0 + tw * (float)k, tb = ta + tw;
        const float low = m->teeth_back ? ta : tb, high = m->teeth_back ? tb : ta;   /* the slope rises towards the glass */
        b3_quad(o, rp(&f, f.s0, e, low), rp(&f, f.s1, e, low), rp(&f, f.s1, e + th, high), rp(&f, f.s0, e + th, high),
                rd(&f, 0, 1, -dir * th / tw), m->roof_color, code, 0.0f);
        const bool lit = b3_hash01(o->spec->seed, 0x7007u, (Uint32)k) < m->lit;
        b3_quad(o, rp(&f, f.s0, e, high), rp(&f, f.s1, e, high), rp(&f, f.s1, e + th, high), rp(&f, f.s0, e + th, high),
                rd(&f, 0, 0, dir), lit ? B3_GLASS_LIT : B3_GLASS, o->mat.glass, lit ? 3.0f : 0.0f);
        if (f.end0) b3_tri(o, rp(&f, f.s0, e, ta), rp(&f, f.s0, e, tb), rp(&f, f.s0, e + th, high), rd(&f, -1, 0, 0), m->wall, o->mat.plain, 0.0f);
        if (f.end1) b3_tri(o, rp(&f, f.s1, e, ta), rp(&f, f.s1, e, tb), rp(&f, f.s1, e + th, high), rd(&f, 1, 0, 0), m->wall, o->mat.plain, 0.0f);
        if (o->level != BUILDING3_NEAR) continue;
        const int bars = (int)((f.s1 - f.s0) / 1.6f);
        for (int b = 1; b < bars; b++) {   /* glazing bars down the glass */
            const float s = f.s0 + (f.s1 - f.s0) * (float)b / (float)bars;
            b3_quad(o, rp(&f, s - 0.04f, e, high + dir * 0.03f), rp(&f, s + 0.04f, e, high + dir * 0.03f),
                    rp(&f, s + 0.04f, e + th, high + dir * 0.03f), rp(&f, s - 0.04f, e + th, high + dir * 0.03f), rd(&f, 0, 0, dir),
                    m->frame, o->mat.metal, 0.0f);
        }
    }
}

void b3_roof(B3Out *o, const Building3Mass *m)
{
    const float tiles = m->roof == BUILDING3_ROOF_PORTAL || m->roof == BUILDING3_ROOF_SAWTOOTH ? o->mat.panels : o->mat.slate;
    switch (m->roof) {
    case BUILDING3_ROOF_GABLE:
    case BUILDING3_ROOF_PORTAL:   gable(o, m, tiles); break;
    case BUILDING3_ROOF_HIP:      hip(o, m, tiles); break;
    case BUILDING3_ROOF_MANSARD:  mansard(o, m, tiles); break;
    case BUILDING3_ROOF_SAWTOOTH: sawtooth(o, m, tiles); break;
    default:                      flat(o, m); break;
    }
}

float b3_roof_height_at(const Building3Mass *m, float u, float w)
{
    const float e = m->eaves;
    const float du = SDL_min(u - m->u0, m->u1 - u), dw = SDL_min(w - m->w0, m->w1 - w);   /* to the nearest walls */
    const float across = m->ridge_along_w ? du : dw, along = m->ridge_along_w ? dw : du;
    float h;
    switch (m->roof) {
    case BUILDING3_ROOF_GABLE:
    case BUILDING3_ROOF_PORTAL:   h = e + across * m->pitch; break;
    case BUILDING3_ROOF_HIP:      h = e + SDL_min(across, along) * m->pitch; break;
    case BUILDING3_ROOF_MANSARD:  h = e + SDL_min(du, dw) * 3.2f; break;
    case BUILDING3_ROOF_SAWTOOTH: h = m->ridge; break;
    default:                      h = e; break;
    }
    return SDL_clamp(h, e, SDL_max(e, m->ridge));
}
