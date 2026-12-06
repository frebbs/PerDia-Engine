/* =============================================================================
 * render3d/building3d_site.c: the features that stand on their own: a
 * chimney's stack and pots, roof plant and water tanks, an industrial
 * stack, tanks and silos; the lot's fences, walls and hedges; paving. And
 * b3_features, which draws every feature of a spec at the pass's level.
 *
 * A boundary runs along an edge of the lot, set in from it, in panels about
 * 2.4 m long between posts; a panel that would run into one of the
 * building's masses is left out (a row built to its sides has walls only
 * behind it). A mesh fence is drawn see-through (screen-door, the vertex's
 * see_through), so it reads as wire, not as a wall.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A chimney: the stack, a cap, its pots. */
static void chimney(B3Out *o, const Building3Feature *f)
{
    const float hx = f->size.x * 0.5f, hz = f->size.z * 0.5f, top = f->size.y;
    b3_box(o, vec3(f->u - hx, f->y, f->w - hz), vec3(f->u + hx, top, f->w + hz), f->color, o->mat.plain, B3_SKIP_BOTTOM);
    if (o->level != BUILDING3_NEAR) return;
    b3_box(o, vec3(f->u - hx - 0.05f, top, f->w - hz - 0.05f), vec3(f->u + hx + 0.05f, top + 0.1f, f->w + hz + 0.05f),
           b3_shade(f->color, 0.8f), o->mat.plain, B3_SKIP_BOTTOM);
    const int pots = SDL_clamp((int)f->style, 0, 4);
    for (int i = 0; i < pots; i++) {
        const float u = f->u - hx + f->size.x * ((float)i + 0.5f) / (float)pots;
        b3_prism(o, u, f->w, top + 0.1f, top + 0.5f, 0.12f, 0.1f, 2, f->color2, o->mat.plain, false);
    }
}

/* Roof plant: a box with louvres and a fan on top. */
static void plant(B3Out *o, const Building3Feature *f)
{
    const Vec3 lo = vec3(f->u - f->size.x, f->y, f->w - f->size.z), hi = vec3(f->u + f->size.x, f->y + f->size.y, f->w + f->size.z);
    b3_box(o, lo, hi, f->color, o->mat.metal, B3_SKIP_BOTTOM);
    if (o->level != BUILDING3_NEAR) return;
    const Color dark = b3_shade(f->color, 0.45f);
    b3_prism(o, f->u, f->w, hi.y, hi.y + 0.06f, SDL_min(f->size.x, f->size.z) * 0.7f, SDL_min(f->size.x, f->size.z) * 0.7f, 2, dark,
             o->mat.metal, true);
    b3_quad(o, vec3(lo.x + 0.1f, lo.y + 0.2f, lo.z - 0.01f), vec3(hi.x - 0.1f, lo.y + 0.2f, lo.z - 0.01f),
            vec3(hi.x - 0.1f, hi.y - 0.2f, lo.z - 0.01f), vec3(lo.x + 0.1f, hi.y - 0.2f, lo.z - 0.01f), vec3(0, 0, -1), dark, o->mat.metal, 0.0f);
}

/* Four legs of half-width 0.1 round (u, w) at 'r', from 0 to 'h' above y. */
static void legs(B3Out *o, float u, float w, float y, float r, float h, Color c)
{
    for (int i = 0; i < 4; i++) {
        const float lu = u + ((i & 1) ? r : -r) * 0.7f, lw = w + ((i & 2) ? r : -r) * 0.7f;
        b3_box(o, vec3(lu - 0.1f, y, lw - 0.1f), vec3(lu + 0.1f, y + h, lw + 0.1f), c, o->mat.metal, B3_SKIP_BOTTOM);
    }
}

/* Round things: a water tank, a stack, a tank, a silo. */
static void round_feature(B3Out *o, const Building3Feature *f)
{
    const bool near = o->level == BUILDING3_NEAR, far = o->level == BUILDING3_FAR;
    const int every = near ? 1 : (far ? 3 : 2);
    const float r = f->size.x, y = f->y, top = f->y + f->size.y;
    const Color steel = { 0.35f, 0.36f, 0.38f, 1 };
    switch (f->kind) {
    case BUILDING3_WATER_TANK:
        legs(o, f->u, f->w, y, r, 1.0f, steel);
        b3_prism(o, f->u, f->w, y + 1.0f, top, r, r, every, f->color, o->mat.metal, false);
        b3_prism(o, f->u, f->w, top, top + r * 0.3f, r, 0.0f, every, b3_shade(f->color, 0.9f), o->mat.metal, false);
        break;
    case BUILDING3_STACK:
        b3_prism(o, f->u, f->w, y, top, r, f->size.z, every, f->color, o->mat.plain, false);
        b3_prism(o, f->u, f->w, top, top + 0.01f, f->size.z, 0.0f, every, (Color){ 0.05f, 0.05f, 0.05f, 1 }, o->mat.plain, false);
        if (!near) break;
        for (int k = 0; k < 3; k++) {   /* bands near the top, and one low down */
            const float t = k == 2 ? 0.25f : 0.86f + 0.07f * (float)k, rr = r + (f->size.z - r) * t + 0.08f;
            b3_prism(o, f->u, f->w, y + f->size.y * t, y + f->size.y * t + 0.5f, rr, rr, 1, f->color2, o->mat.plain, true);
        }
        break;
    case BUILDING3_TANK:
        b3_prism(o, f->u, f->w, y, top, r, r, every, f->color, o->mat.metal, far);
        if (!far) b3_prism(o, f->u, f->w, top, top + r * 0.12f, r, 0.0f, every, b3_shade(f->color, 0.9f), o->mat.metal, false);
        if (near) b3_prism(o, f->u, f->w, y + f->size.y * 0.5f, y + f->size.y * 0.5f + 0.25f, r + 0.05f, r + 0.05f, 1, f->color2, o->mat.metal, false);
        break;
    default: {   /* a silo: legs, a hopper, the barrel, a cone */
        const float lh = far ? 0.0f : f->size.z, hop = lh + r * 0.8f;
        if (far) {
            b3_prism(o, f->u, f->w, y, top, r, r, every, f->color, o->mat.metal, true);
            break;
        }
        legs(o, f->u, f->w, y, r, hop, steel);
        b3_prism(o, f->u, f->w, y + lh, y + hop, 0.3f, r, every, b3_shade(f->color, 0.85f), o->mat.metal, false);
        b3_prism(o, f->u, f->w, y + hop, top, r, r, every, f->color, o->mat.metal, false);
        b3_prism(o, f->u, f->w, top, top + r * 0.55f, r, 0.25f, every, b3_shade(f->color, 0.92f), o->mat.metal, true);
        break;
    }
    }
}

/* True when the local point (u, w) is within 'pad' of a mass's footprint. */
static bool in_building(const Building3Spec *s, float u, float w, float pad)
{
    for (int i = 0; i < s->mass_count; i++) {
        const Building3Mass *m = &s->masses[i];
        if (m->base > 0.5f) continue;   /* a mass on a roof */
        if (u > m->u0 - pad && u < m->u1 + pad && w > m->w0 - pad && w < m->w1 + pad) return true;
    }
    return false;
}

/* An upright slab from (u0, w0) to (u1, w1) on the ground, 'half' either
 * side of its line, y0..y1: its two faces, top, and both ends. */
static void slab(B3Out *o, float u0, float w0, float u1, float w1, float half, float y0, float y1, Color c, float code)
{
    const float du = u1 - u0, dw = w1 - w0, len = SDL_sqrtf(du * du + dw * dw);
    if (len < 0.01f) return;
    const float nu = -dw / len * half, nw = du / len * half;
    const Vec3 a0 = vec3(u0 + nu, y0, w0 + nw), b0 = vec3(u1 + nu, y0, w1 + nw), a1 = vec3(u0 - nu, y0, w0 - nw), b1 = vec3(u1 - nu, y0, w1 - nw);
    const Vec3 up = vec3(0, y1 - y0, 0);
    b3_quad(o, a0, b0, vec3_add(b0, up), vec3_add(a0, up), vec3(nu, 0, nw), c, code, 0.0f);
    b3_quad(o, a1, b1, vec3_add(b1, up), vec3_add(a1, up), vec3(-nu, 0, -nw), c, code, 0.0f);
    b3_quad(o, vec3_add(a0, up), vec3_add(b0, up), vec3_add(b1, up), vec3_add(a1, up), vec3(0, 1, 0), c, code, 0.0f);
    b3_quad(o, a0, a1, vec3_add(a1, up), vec3_add(a0, up), vec3(-du, 0, -dw), c, code, 0.0f);
    b3_quad(o, b0, b1, vec3_add(b1, up), vec3_add(b0, up), vec3(du, 0, dw), c, code, 0.0f);
}

/* A boundary along edge f->side of the lot from fraction f->at to f->size.z. */
static void boundary(B3Out *o, const Building3Feature *f)
{
    const Building3Spec *s = o->spec;
    const int i = f->side % s->lot_count, j = (i + 1) % s->lot_count;
    float cu = 0.0f, cw = 0.0f;
    for (int k = 0; k < s->lot_count; k++) {
        cu += s->lot_u[k] / (float)s->lot_count;
        cw += s->lot_w[k] / (float)s->lot_count;
    }
    const float pu = s->lot_u[i], pw = s->lot_w[i], eu = s->lot_u[j] - pu, ew = s->lot_w[j] - pw;
    const float len = SDL_sqrtf(eu * eu + ew * ew);
    if (len < 0.1f) return;
    float nu = -ew / len, nw = eu / len;   /* into the lot */
    if ((cu - pu) * nu + (cw - pw) * nw < 0.0f) { nu = -nu; nw = -nw; }
    const float inset = f->kind == BUILDING3_HEDGE ? 0.5f : 0.2f, h = f->size.y;
    const float run = len * (f->size.z - f->at);
    const int panels = SDL_clamp((int)(run / 2.4f + 0.5f), 1, 64);
    for (int k = 0; k < panels; k++) {
        const float t0 = f->at + (f->size.z - f->at) * (float)k / (float)panels, t1 = f->at + (f->size.z - f->at) * (float)(k + 1) / (float)panels;
        const float u0 = pu + eu * t0 + nu * inset, w0 = pw + ew * t0 + nw * inset;
        const float u1 = pu + eu * t1 + nu * inset, w1 = pw + ew * t1 + nw * inset;
        if (in_building(s, (u0 + u1) * 0.5f, (w0 + w1) * 0.5f, 0.6f)) continue;
        switch (f->kind) {
        case BUILDING3_HEDGE:
            slab(o, u0, w0, u1, w1, 0.4f, 0.0f, h, f->color, o->mat.leaf);
            break;
        case BUILDING3_WALL:
            slab(o, u0, w0, u1, w1, 0.12f, 0.0f, h, f->color, o->mat.plain);
            slab(o, u0, w0, u1, w1, 0.16f, h, h + 0.07f, b3_stone(0), o->mat.plain);
            break;
        default:
            if (f->style == 1) o->see_through = 0.55f;   /* a mesh fence: see-through */
            slab(o, u0, w0, u1, w1, 0.02f, 0.05f, h, f->color, o->mat.plain);
            o->see_through = 0.0f;
            slab(o, u0, w0, u0 + eu / len * 0.1f, w0 + ew / len * 0.1f, 0.05f, 0.0f, h + 0.05f, b3_shade(f->color, 0.8f), o->mat.plain);
            break;
        }
    }
}

void b3_features(B3Out *o)
{
    const Building3Spec *s = o->spec;
    const bool near = o->level == BUILDING3_NEAR, far = o->level == BUILDING3_FAR;
    for (int i = 0; i < s->feature_count; i++) {
        const Building3Feature *f = &s->features[i];
        switch (f->kind) {
        case BUILDING3_CHIMNEY:
            if (!far) chimney(o, f);
            break;
        case BUILDING3_PLANT:
            if (!far) plant(o, f);
            break;
        case BUILDING3_WATER_TANK:
            if (!far) round_feature(o, f);
            break;
        case BUILDING3_STACK: case BUILDING3_TANK: case BUILDING3_SILO:
            round_feature(o, f);
            break;
        case BUILDING3_FENCE: case BUILDING3_WALL: case BUILDING3_HEDGE:
            if (near) boundary(o, f);
            break;
        case BUILDING3_PAVING:
            if (!far) {
                const float u0 = f->u - f->size.x, u1 = f->u + f->size.x, w0 = f->w - f->size.z, w1 = f->w + f->size.z;
                b3_quad(o, vec3(u0, f->y, w0), vec3(u1, f->y, w0), vec3(u1, f->y, w1), vec3(u0, f->y, w1), vec3(0, 1, 0), f->color,
                        o->mat.plain, 0.0f);
            }
            break;
        default:
            b3_wall_feature(o, f, i);
            break;
        }
    }
}
