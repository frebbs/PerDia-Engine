/* =============================================================================
 * render3d/building3d_parts.c: the features that stand on a building's
 * walls: porches, bay windows, dormers, shopfronts, awnings, balconies,
 * entrance canopies, porticoes, loading docks
 *
 * Each is placed by its wall: the mass's side as a plane (B3Side), 'at'
 * along it, 'y' up, out of it by its depth. Openings the wall itself needs
 * (a door behind a porch, a shop's glass, a roller door) are cut by
 * building3d_mesh.c; here is what stands out of the wall. NEAR draws them
 * whole; MID keeps their big shapes (a bay's box and glass, a sign band, an
 * awning, a balcony's slab and front); FAR none.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A flat face between two points of the wall's plan, (a, d) to (a2, d2),
 * from y0 to y1, lit towards 'out' (a local direction). */
static void plan_face(B3Out *o, const B3Side *s, float a, float d, float a2, float d2, float y0, float y1, Vec3 out, Color c,
                      float code, float glow)
{
    b3_quad(o, b3_side_pt(s, a, y0, d), b3_side_pt(s, a2, y0, d2), b3_side_pt(s, a2, y1, d2), b3_side_pt(s, a, y1, d), out, c,
            code, glow);
}

/* The local direction of (along, up, out) on side s. */
static Vec3 side_dir(const B3Side *s, float along, float up, float out)
{
    return vec3(s->along.x * along + s->out.x * out, up, s->along.z * along + s->out.z * out);
}

/* A little gable on the wall: its front at depth d, from a0 to a1, eaves at
 * y, ridge 'rise' above, running back to the wall (d = 0). */
static void small_gable(B3Out *o, const B3Side *s, float a0, float a1, float y, float rise, float d, Color roof, Color face)
{
    const float mid = (a0 + a1) * 0.5f;
    b3_tri(o, b3_side_pt(s, a0, y, d), b3_side_pt(s, a1, y, d), b3_side_pt(s, mid, y + rise, d), s->out, face, o->mat.plain, 0.0f);
    b3_quad(o, b3_side_pt(s, a0 - 0.08f, y - 0.05f, d + 0.08f), b3_side_pt(s, mid, y + rise, d + 0.08f), b3_side_pt(s, mid, y + rise, 0),
            b3_side_pt(s, a0 - 0.08f, y - 0.05f, 0), side_dir(s, -1, 1, 0), roof, o->mat.slate, 0.0f);
    b3_quad(o, b3_side_pt(s, a1 + 0.08f, y - 0.05f, d + 0.08f), b3_side_pt(s, mid, y + rise, d + 0.08f), b3_side_pt(s, mid, y + rise, 0),
            b3_side_pt(s, a1 + 0.08f, y - 0.05f, 0), side_dir(s, 1, 1, 0), roof, o->mat.slate, 0.0f);
}

/* A porch: 0 a hood on brackets, 1 a little closed porch, 2 an open one on posts. */
static void porch(B3Out *o, const Building3Mass *m, const B3Side *s, const Building3Feature *f)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, d = f->size.z, y = f->y;
    const bool near = o->level == BUILDING3_NEAR;
    if (f->style == 1) {
        const float h = f->size.y;
        b3_side_box(o, s, a0, a1, 0.0f, h, 0.0f, d, f->color2, o->mat.plain, 0.0f, false);
        const float da = (a0 + a1) * 0.5f;
        b3_quad(o, b3_side_pt(s, da - 0.45f, 0.05f, d + 0.01f), b3_side_pt(s, da + 0.45f, 0.05f, d + 0.01f),
                b3_side_pt(s, da + 0.45f, 2.1f, d + 0.01f), b3_side_pt(s, da - 0.45f, 2.1f, d + 0.01f), s->out, B3_GLASS, o->mat.glass,
                0.0f);
        small_gable(o, s, a0, a1, h, (a1 - a0) * 0.35f, d, f->color, f->color2);
        return;
    }
    if (f->style == 2 && near) {   /* posts and a step */
        b3_side_box(o, s, a0, a0 + 0.12f, 0.0f, y, d - 0.14f, d - 0.02f, m->trim, o->mat.plain, 0.0f, true);
        b3_side_box(o, s, a1 - 0.12f, a1, 0.0f, y, d - 0.14f, d - 0.02f, m->trim, o->mat.plain, 0.0f, true);
        b3_side_box(o, s, a0, a1, 0.0f, 0.15f, 0.0f, d, b3_stone(1), o->mat.plain, 0.0f, false);
    }
    b3_side_box(o, s, a0, a1, y, y + 0.12f, 0.0f, d, m->trim, o->mat.plain, 0.0f, false);
    if (!near) return;
    small_gable(o, s, a0, a1, y + 0.12f, (a1 - a0) * 0.3f, d, f->color, m->trim);
    if (f->style == 0) {   /* brackets under the hood */
        b3_side_box(o, s, a0 + 0.05f, a0 + 0.13f, y - 0.4f, y, 0.0f, d * 0.55f, m->trim, o->mat.plain, 0.0f, false);
        b3_side_box(o, s, a1 - 0.13f, a1 - 0.05f, y - 0.4f, y, 0.0f, d * 0.55f, m->trim, o->mat.plain, 0.0f, false);
    }
}

/* One face of a bay from (a, d) to (a2, d2), y0..y1: a panel under the
 * glass, the glass (inset at NEAR, with a frame), a band over it. */
static void bay_face(B3Out *o, const Building3Mass *m, const B3Side *s, float a, float d, float a2, float d2, float y0, float y1,
                     bool lit)
{
    const float da = a2 - a, dd = d2 - d, len = SDL_sqrtf(da * da + dd * dd);
    if (len < 0.05f) return;
    const Vec3 out = side_dir(s, -dd / len, 0, da / len);   /* the face's outward normal: its line turned a right angle */
    const float g0 = y0 + 0.75f, g1 = y1 - 0.3f, code = o->mat.plain;
    plan_face(o, s, a, d, a2, d2, y0, g0, out, m->wall, code, 0.0f);
    plan_face(o, s, a, d, a2, d2, g1, y1, out, m->wall, code, 0.0f);
    const float in = o->level == BUILDING3_NEAR ? 0.06f : 0.0f;   /* the glass set back into the face */
    const float pa = (dd / len) * in, pd = -(da / len) * in;   /* 'in' metres against the outward normal */
    plan_face(o, s, a + pa, d + pd, a2 + pa, d2 + pd, g0, g1, out, lit ? B3_GLASS_LIT : B3_GLASS, o->mat.glass, lit ? 4.0f : 0.0f);
    if (o->level != BUILDING3_NEAR) return;
    const float fw = 0.07f / len;   /* the frame's posts at both ends, as fractions of the face */
    for (int k = 0; k < 2; k++) {
        const float t0 = k == 0 ? 0.0f : 1.0f - fw, t1 = k == 0 ? fw : 1.0f;
        plan_face(o, s, a + da * t0, d + dd * t0, a + da * t1, d + dd * t1, g0, g1, out, m->frame, code, 0.0f);
    }
    plan_face(o, s, a, d, a2, d2, g1 - 0.4f, g1 - 0.36f, out, m->frame, code, 0.0f);   /* a transom */
    plan_face(o, s, a, d, a2, d2, g0 - 0.06f, g0, vec3(0, 1, 0), m->trim, code, 0.0f);  /* the sill's top edge */
}

/* A bay window: canted (style 0) or square (1), one or more storeys, a lean-to roof. */
static void bay(B3Out *o, const Building3Mass *m, const B3Side *s, const Building3Feature *f, int fi)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, dp = f->size.z;
    const float c = f->style == 0 ? SDL_min(dp, (a1 - a0) * 0.3f) : 0.0f;
    const float yb = f->y, yt = f->y + f->size.y;
    const int storeys = SDL_max(1, (int)(f->size.y / SDL_max(2.0f, m->storey) + 0.5f));
    for (int k = 0; k < storeys; k++) {
        const float y0 = yb + (yt - yb) * (float)k / (float)storeys, y1 = yb + (yt - yb) * (float)(k + 1) / (float)storeys;
        const bool lit = b3_hash01(o->spec->seed, 0xBA70u + (Uint32)k, (Uint32)fi) < m->lit;
        bay_face(o, m, s, a0, 0.0f, a0 + c, dp, y0, y1, lit);
        bay_face(o, m, s, a0 + c, dp, a1 - c, dp, y0, y1, lit);
        bay_face(o, m, s, a1 - c, dp, a1, 0.0f, y0, y1, lit);
    }
    const float rise = 0.5f;
    const Vec3 up = side_dir(s, 0, 1, 0.6f);
    b3_quad(o, b3_side_pt(s, a0, yt + rise, 0), b3_side_pt(s, a0 + c, yt, dp + 0.08f), b3_side_pt(s, a1 - c, yt, dp + 0.08f),
            b3_side_pt(s, a1, yt + rise, 0), up, f->color2, o->mat.slate, 0.0f);
    b3_tri(o, b3_side_pt(s, a0, yt, 0), b3_side_pt(s, a0 + c, yt, dp + 0.08f), b3_side_pt(s, a0, yt + rise, 0), side_dir(s, -1, 0.2f, 0),
           f->color2, o->mat.slate, 0.0f);
    b3_tri(o, b3_side_pt(s, a1, yt, 0), b3_side_pt(s, a1 - c, yt, dp + 0.08f), b3_side_pt(s, a1, yt + rise, 0), side_dir(s, 1, 0.2f, 0),
           f->color2, o->mat.slate, 0.0f);
}

/* A dormer on the front or back slope of a pitched roof: a window in a
 * little gabled box, its cheeks running back into the roof. */
static void dormer(B3Out *o, const Building3Mass *m, const Building3Feature *f)
{
    const bool front = f->side == BUILDING3_FRONT;
    const float sg = front ? 1.0f : -1.0f, wall = front ? m->w0 : m->w1, mid_w = (m->w0 + m->w1) * 0.5f;
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, am = f->at;
    const float wf = wall + sg * (m->roof == BUILDING3_ROOF_MANSARD ? 0.15f : 0.45f);   /* its face, set back up the slope */
    const float yb = b3_roof_height_at(m, am, wf);
    const float yt = yb + f->size.y + 0.35f, rise = f->size.x * 0.4f;
    float wb = wf, wr = wf;                                    /* where the roof reaches its eaves and its ridge */
    for (int i = 0; i < 200 && (wb - mid_w) * sg < 0.0f && b3_roof_height_at(m, am, wb) < yt; i++) wb += sg * 0.05f;
    for (int i = 0; i < 200 && (wr - mid_w) * sg < 0.0f && b3_roof_height_at(m, am, wr) < yt + rise; i++) wr += sg * 0.05f;
    const Vec3 out = vec3(0, 0, -sg);
    const Color c = f->color, roof = f->color2;
    const float g0 = yb + 0.2f, g1 = yt - 0.15f, code = o->mat.plain;
    b3_quad(o, vec3(a0, yb, wf), vec3(a1, yb, wf), vec3(a1, g0, wf), vec3(a0, g0, wf), out, c, code, 0.0f);
    b3_quad(o, vec3(a0, g1, wf), vec3(a1, g1, wf), vec3(a1, yt, wf), vec3(a0, yt, wf), out, c, code, 0.0f);
    b3_quad(o, vec3(a0, g0, wf), vec3(a0 + 0.12f, g0, wf), vec3(a0 + 0.12f, g1, wf), vec3(a0, g1, wf), out, c, code, 0.0f);
    b3_quad(o, vec3(a1 - 0.12f, g0, wf), vec3(a1, g0, wf), vec3(a1, g1, wf), vec3(a1 - 0.12f, g1, wf), out, c, code, 0.0f);
    const bool lit = b3_hash01(o->spec->seed, 0xD0u, (Uint32)(Sint32)(am * 8.0f)) < m->lit;
    const float gi = o->level == BUILDING3_NEAR ? 0.08f * sg : 0.0f;
    b3_quad(o, vec3(a0 + 0.12f, g0, wf + gi), vec3(a1 - 0.12f, g0, wf + gi), vec3(a1 - 0.12f, g1, wf + gi), vec3(a0 + 0.12f, g1, wf + gi),
            out, lit ? B3_GLASS_LIT : B3_GLASS, o->mat.glass, lit ? 4.0f : 0.0f);
    if (o->level == BUILDING3_NEAR) {
        b3_quad(o, vec3(am - 0.03f, g0, wf + gi * 0.5f), vec3(am + 0.03f, g0, wf + gi * 0.5f), vec3(am + 0.03f, g1, wf + gi * 0.5f),
                vec3(am - 0.03f, g1, wf + gi * 0.5f), out, m->frame, code, 0.0f);
    }
    b3_tri(o, vec3(a0, yb, wf), vec3(a0, yt, wf), vec3(a0, yt, wb), vec3(-1, 0, 0), c, code, 0.0f);   /* the cheeks */
    b3_tri(o, vec3(a1, yb, wf), vec3(a1, yt, wf), vec3(a1, yt, wb), vec3(1, 0, 0), c, code, 0.0f);
    b3_tri(o, vec3(a0, yt, wf), vec3(a1, yt, wf), vec3(am, yt + rise, wf), out, c, code, 0.0f);       /* its gable */
    const float e = wf - sg * 0.1f;
    b3_quad(o, vec3(a0 - 0.1f, yt - 0.05f, e), vec3(am, yt + rise, e), vec3(am, yt + rise, wr), vec3(a0 - 0.1f, yt - 0.05f, wr),
            vec3(-1, 1, 0), roof, o->mat.slate, 0.0f);
    b3_quad(o, vec3(a1 + 0.1f, yt - 0.05f, e), vec3(am, yt + rise, e), vec3(am, yt + rise, wr), vec3(a1 + 0.1f, yt - 0.05f, wr),
            vec3(1, 1, 0), roof, o->mat.slate, 0.0f);
}

/* A shopfront's surround: pilasters either side, the fascia (the sign
 * band) with its lettering glowing by night, a cornice over it. */
static void shopfront(B3Out *o, const B3Side *s, const Building3Feature *f, int fi)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, top = f->y + f->size.y;
    const float fy0 = top - 0.75f, code = o->mat.plain;
    b3_side_box(o, s, a0 - 0.12f, a1 + 0.12f, fy0, top, 0.0f, 0.2f, f->color, o->mat.slate, 0.0f, false);
    const float lw = 0.35f + 0.3f * b3_hash01(o->spec->seed, 0x516Eu, (Uint32)fi);   /* the lettering's share of the band */
    const float la = f->at - f->size.x * lw * 0.5f, lb = f->at + f->size.x * lw * 0.5f;
    b3_quad(o, b3_side_pt(s, la, fy0 + 0.22f, 0.205f), b3_side_pt(s, lb, fy0 + 0.22f, 0.205f), b3_side_pt(s, lb, top - 0.22f, 0.205f),
            b3_side_pt(s, la, top - 0.22f, 0.205f), s->out, (Color){ 0.95f, 0.92f, 0.80f, 1 }, o->mat.night, 2.0f);
    if (o->level != BUILDING3_NEAR) return;
    b3_side_box(o, s, a0 - 0.42f, a0 - 0.12f, 0.0f, top + 0.1f, 0.0f, 0.14f, f->color2, code, 0.0f, false);
    b3_side_box(o, s, a1 + 0.12f, a1 + 0.42f, 0.0f, top + 0.1f, 0.0f, 0.14f, f->color2, code, 0.0f, false);
    b3_side_box(o, s, a0 - 0.5f, a1 + 0.5f, top, top + 0.14f, 0.0f, 0.3f, f->color2, code, 0.0f, false);
}

/* An awning: a striped canvas slope from the wall, a valance, two cheeks. */
static void awning(B3Out *o, const B3Side *s, const Building3Feature *f)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, y = f->y, drop = f->size.y, d = f->size.z;
    const int strips = o->level == BUILDING3_NEAR ? SDL_max(1, (int)((a1 - a0) / 0.4f)) : 1;
    const Vec3 up = side_dir(s, 0, d, drop);
    for (int i = 0; i < strips; i++) {
        const float sa = a0 + (a1 - a0) * (float)i / (float)strips, sb = a0 + (a1 - a0) * (float)(i + 1) / (float)strips;
        const Color c = (i & 1) ? f->color2 : f->color;
        b3_quad(o, b3_side_pt(s, sa, y, 0), b3_side_pt(s, sb, y, 0), b3_side_pt(s, sb, y - drop, d), b3_side_pt(s, sa, y - drop, d), up, c,
                o->mat.plain, 0.0f);
        b3_quad(o, b3_side_pt(s, sa, y - drop, d), b3_side_pt(s, sb, y - drop, d), b3_side_pt(s, sb, y - drop - 0.25f, d),
                b3_side_pt(s, sa, y - drop - 0.25f, d), s->out, c, o->mat.plain, 0.0f);
    }
    b3_tri(o, b3_side_pt(s, a0, y, 0), b3_side_pt(s, a0, y - drop, d), b3_side_pt(s, a0, y - drop, 0), side_dir(s, -1, 0, 0), f->color,
           o->mat.plain, 0.0f);
    b3_tri(o, b3_side_pt(s, a1, y, 0), b3_side_pt(s, a1, y - drop, d), b3_side_pt(s, a1, y - drop, 0), side_dir(s, 1, 0, 0), f->color,
           o->mat.plain, 0.0f);
}

/* A balcony: a slab, a balustrade on three sides (solid, or railings when style 1). */
static void balcony(B3Out *o, const B3Side *s, const Building3Feature *f)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, y = f->y, d = f->size.z, h = f->size.y;
    b3_side_box(o, s, a0, a1, y - 0.18f, y, 0.0f, d, b3_shade(B3_CONCRETE, 1.05f), o->mat.plain, 0.0f, false);
    const float code = f->style == 1 ? o->mat.metal : o->mat.plain;
    b3_side_box(o, s, a0, a1, y, y + h, d - 0.06f, d, f->color, code, 0.0f, false);
    if (o->level != BUILDING3_NEAR) return;
    b3_side_box(o, s, a0, a0 + 0.06f, y, y + h, 0.0f, d - 0.06f, f->color, code, 0.0f, false);
    b3_side_box(o, s, a1 - 0.06f, a1, y, y + h, 0.0f, d - 0.06f, f->color, code, 0.0f, false);
}

/* A portico: steps, columns, an entablature and a pediment. */
static void portico(B3Out *o, const B3Side *s, const Building3Feature *f)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, h = f->size.y, d = f->size.z;
    const Color stone = f->color;
    for (int k = 0; k < 3; k++) {
        const float st = 0.5f * (float)(3 - k);
        b3_side_box(o, s, a0 - st * 0.5f, a1 + st * 0.5f, 0.17f * (float)k, 0.17f * (float)(k + 1), 0.0f, d + st, stone, o->mat.plain, 0.0f, false);
    }
    const float base = 0.51f;
    const int cols = SDL_max(2, (int)f->style);
    for (int i = 0; i < cols; i++) {
        const float a = a0 + 0.45f + (a1 - a0 - 0.9f) * (float)i / (float)(cols - 1);
        const Vec3 p = b3_side_pt(s, a, 0.0f, d - 0.45f);
        b3_prism(o, p.x, p.z, base, base + h, 0.34f, 0.3f, o->level == BUILDING3_NEAR ? 1 : 2, stone, o->mat.plain, false);
    }
    b3_side_box(o, s, a0, a1, base + h, base + h + 0.75f, 0.0f, d, stone, o->mat.plain, 0.0f, false);
    small_gable(o, s, a0, a1, base + h + 0.75f, (a1 - a0) * 0.2f, d, f->color2, stone);
}

/* A loading dock round a roller door: a black shelter and a canopy over it. */
static void dock(B3Out *o, const Building3Mass *m, const B3Side *s, const Building3Feature *f)
{
    const float a0 = f->at - f->size.x * 0.5f, a1 = f->at + f->size.x * 0.5f, y0 = f->y, y1 = f->y + f->size.y;
    const Color black = { 0.06f, 0.06f, 0.07f, 1 };
    const float code = o->mat.plain;
    b3_side_box(o, s, a0 - 0.35f, a0, y0, y1 + 0.35f, 0.0f, 0.5f, black, code, 0.0f, false);
    b3_side_box(o, s, a1, a1 + 0.35f, y0, y1 + 0.35f, 0.0f, 0.5f, black, code, 0.0f, false);
    b3_side_box(o, s, a0, a1, y1, y1 + 0.35f, 0.0f, 0.5f, black, code, 0.0f, false);
    const float ct = SDL_min(y1 + 1.2f, b3_wall_top(m) - 0.2f);
    if (ct > y1 + 0.5f) b3_side_box(o, s, a0 - 0.8f, a1 + 0.8f, ct - 0.15f, ct, 0.0f, 2.2f, f->color2, o->mat.metal, 0.0f, false);
    b3_side_box(o, s, a0 - 0.3f, a0 - 0.05f, y0 - 0.5f, y0, 0.0f, 0.15f, black, code, 0.0f, false);   /* bumpers */
    b3_side_box(o, s, a1 + 0.05f, a1 + 0.3f, y0 - 0.5f, y0, 0.0f, 0.15f, black, code, 0.0f, false);
}

void b3_wall_feature(B3Out *o, const Building3Feature *f, int fi)
{
    const Building3Spec *spec = o->spec;
    if (f->mass >= spec->mass_count || o->level == BUILDING3_FAR) return;
    const Building3Mass *m = &spec->masses[f->mass];
    const B3Side s = b3_side(m, f->side);
    const bool near = o->level == BUILDING3_NEAR;
    switch (f->kind) {
    case BUILDING3_PORCH:     porch(o, m, &s, f); break;
    case BUILDING3_BAY:       bay(o, m, &s, f, fi); break;
    case BUILDING3_DORMER:    dormer(o, m, f); break;
    case BUILDING3_SHOPFRONT: shopfront(o, &s, f, fi); break;
    case BUILDING3_AWNING:    awning(o, &s, f); break;
    case BUILDING3_BALCONY:   balcony(o, &s, f); break;
    case BUILDING3_PORTICO:   portico(o, &s, f); break;
    case BUILDING3_ENTRANCE:
        b3_side_box(o, &s, f->at - f->size.x * 0.5f, f->at + f->size.x * 0.5f, f->y, f->y + f->size.y, 0.0f, f->size.z, f->color,
                    o->mat.metal, 0.0f, false);
        break;
    case BUILDING3_ROLLER:
        if (near && f->style == 1) dock(o, m, &s, f);
        break;
    default: break;
    }
}
