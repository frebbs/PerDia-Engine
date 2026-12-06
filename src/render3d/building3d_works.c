/* =============================================================================
 * render3d/building3d_works.c: the rules for industry: a workshop, a
 * warehouse, heavy industry
 *
 * Industry keeps a YARD in front (a concrete or tarmac apron for vans and
 * lorries) behind a mesh fence with a gate. A workshop is a small clad
 * shed, 5.5 to 7 m to the eaves, on a brick plinth, with a roller door or
 * two and a little office; a warehouse is a big low-pitched shed, 8 to 12 m
 * to the eaves, with a row of loading docks and an office pod; heavy
 * industry is a brick hall under a sawtooth roof (its glazing facing north),
 * a taller boiler house, stacks, tanks and silos in the yard.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A shed: one storey 'eaves' high, clad, on a plinth, under a portal roof
 * with its ridge along the longer side. */
static Building3Mass *shed(Building3Spec *s, B3Rng *r, float u0, float u1, float w0, float w1, float eaves)
{
    Building3Mass *m = b3_add_mass(s, u0, u1, w0, w1);
    if (m == NULL) return NULL;
    m->wall = b3_cladding(b3_int(r, 6));
    m->trim = b3_chance(r, 0.6f) ? b3_brick(b3_int(r, 7)) : B3_CONCRETE;
    m->plinth = b3_range(r, 1.2f, 2.2f);
    m->roof_color = b3_chance(r, 0.5f) ? b3_cladding(4) : b3_cladding(0);
    m->frame = b3_glass_frame(3);
    m->windows = BUILDING3_WINDOWS_HIGH;
    m->bay = b3_range(r, 5.0f, 6.5f);
    m->window_w = m->bay - 0.8f;
    m->window_h = 1.0f;
    m->sill = eaves - 2.0f;
    m->lit = 0.4f;
    b3_set_storeys(m, 1, eaves - 0.3f, eaves - 0.3f);
    b3_set_roof(m, BUILDING3_ROOF_PORTAL, b3_range(r, 0.09f, 0.16f), 0.3f, (w1 - w0) > (u1 - u0));
    return m;
}

/* An office beside a shed: two storeys, flat, ribbon windows, a door. */
static int office_pod(Building3Spec *s, B3Rng *r, float u0, float u1, float w0, float w1)
{
    Building3Mass *o = b3_add_mass(s, u0, u1, w0, w1);
    if (o == NULL) return -1;
    o->wall = b3_chance(r, 0.5f) ? b3_brick(b3_int(r, 7)) : b3_render(1);
    o->trim = b3_shade(o->wall, 0.8f);
    o->frame = b3_glass_frame(1);
    o->roof_color = (Color){ 0.28f, 0.28f, 0.29f, 1 };
    o->windows = BUILDING3_WINDOWS_RIBBON;
    o->bay = 3.0f;
    o->window_w = 2.6f;
    o->window_h = 1.4f;
    o->sill = 0.9f;
    o->lit = 0.5f;
    b3_set_storeys(o, 2, 3.4f, 3.2f);
    o->parapet = 0.5f;
    b3_set_roof(o, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    const int mi = s->mass_count - 1;
    Building3Feature *d = b3_add_wall_feature(s, BUILDING3_DOOR, mi, BUILDING3_FRONT, (u0 + u1) * 0.5f, 0.0f, vec3(1.6f, 2.3f, 0.0f), B3_GLASS);
    if (d != NULL) d->style = 2;
    (void)b3_add_wall_feature(s, BUILDING3_ENTRANCE, mi, BUILDING3_FRONT, (u0 + u1) * 0.5f, 2.6f, vec3(3.0f, 0.2f, 1.4f), b3_glass_frame(3));
    return mi;
}

/* The yard in front (u0..u1, 0..w0) and a mesh fence round the lot with a gate at gu0..gu1. */
static void yard(Building3Spec *s, float u0, float u1, float w0, float gu0, float gu1, float fence_h, Color paving)
{
    b3_add_paving(s, u0, u1, 0.3f, w0, paving);
    const float gaps[2] = { gu0, gu1 };
    const int before = s->feature_count;
    b3_add_boundary(s, BUILDING3_FENCE, fence_h, BUILDING3_FENCE, fence_h, gaps, 1, B3_MESH, B3_MESH);
    for (int i = before; i < s->feature_count; i++) s->features[i].style = 1;   /* mesh */
}

void b3_plan_workshop(Building3Spec *s, B3Rng *r)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 7.0f, 12.0f), depth * 0.35f), depth - b3_minf(3.0f, depth * 0.1f), 1.5f, &fit)) return;
    const float len = b3_maxf(5.0f, b3_minf(fit.u1 - fit.u0, b3_range(r, 12.0f, 24.0f)));
    const float deep = b3_maxf(5.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 15.0f, 28.0f)));
    const float u0 = fit.u0 + (fit.u1 - fit.u0 - len) * b3_range(r, 0.0f, 1.0f);
    Building3Mass *m = shed(s, r, u0, u0 + len, fit.w0, fit.w0 + deep, b3_range(r, 5.5f, 7.0f));
    if (m == NULL) return;
    if (b3_chance(r, 0.5f)) {   /* a brick workshop with windows, not a clad shed */
        m->wall = b3_brick(b3_int(r, 7));
        m->plinth = 0.0f;
        m->windows = BUILDING3_WINDOWS_CASEMENT;
        m->window_w = 1.8f;
        m->window_h = 1.6f;
        m->sill = 1.2f;
        m->bay = 3.6f;
    }
    const Building3Mass block = *m;
    const int doors = len > 16.0f ? 2 : 1;
    const Color slats = b3_cladding(b3_int(r, 6));
    float gate = u0 + len * 0.3f;
    for (int i = 0; i < doors; i++) {
        const float at = u0 + len * ((float)i + 0.6f) / ((float)doors + 0.4f);
        (void)b3_add_wall_feature(s, BUILDING3_ROLLER, 0, BUILDING3_FRONT, at, 0.0f, vec3(b3_range(r, 3.5f, 4.5f), b3_minf(4.4f, block.eaves - 1.2f), 0.0f), slats);
        if (i == 0) gate = at;
    }
    (void)b3_add_wall_feature(s, BUILDING3_DOOR, 0, BUILDING3_FRONT, u0 + 1.2f, 0.0f, vec3(1.0f, 2.1f, 0.0f), b3_door(b3_int(r, 8)));
    if (b3_chance(r, 0.6f) && fit.w0 > 6.0f && len > 10.0f) {   /* an office pod at the front corner */
        const bool left = gate > u0 + len * 0.5f;
        const float ow = b3_minf(7.0f, len * 0.4f), od = b3_minf(4.5f, fit.w0 - 4.0f);
        const float ou0 = left ? u0 : u0 + len - ow;
        const int oi = office_pod(s, r, ou0, ou0 + ow, fit.w0 - od, fit.w0);
        if (oi >= 0) s->masses[oi].shared = 1u << BUILDING3_BACK;
    }
    yard(s, fit.u0, fit.u1, fit.w0, gate - 3.5f, gate + 3.5f, 2.0f, B3_CONCRETE);
}

void b3_plan_warehouse(Building3Spec *s, B3Rng *r)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 14.0f, 22.0f), depth * 0.4f), depth - b3_minf(4.0f, depth * 0.1f), 2.0f, &fit)) return;
    const float len = b3_maxf(6.0f, b3_minf(fit.u1 - fit.u0, b3_range(r, 40.0f, 110.0f)));
    const float deep = b3_maxf(6.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 30.0f, 80.0f)));
    const float u0 = (fit.u0 + fit.u1 - len) * 0.5f, eaves = b3_range(r, 8.0f, 12.0f);
    const bool twin = len > 60.0f;   /* two spans side by side, a valley between */
    Building3Mass *m = shed(s, r, u0, twin ? u0 + len * 0.5f : u0 + len, fit.w0, fit.w0 + deep, eaves);
    if (m == NULL) return;
    m->plinth = 2.4f;
    m->trim = B3_CONCRETE;
    if (b3_chance(r, 0.5f)) m->windows = BUILDING3_WINDOWS_NONE;
    const Building3Mass block = *m;
    if (twin) {
        Building3Mass *m2 = b3_add_mass(s, u0 + len * 0.5f, u0 + len, fit.w0, fit.w0 + deep);
        if (m2 != NULL) {
            *m2 = block;
            m2->u0 = u0 + len * 0.5f;
            m2->u1 = u0 + len;
            s->masses[0].shared = 1u << BUILDING3_RIGHT;
            m2->shared = 1u << BUILDING3_LEFT;
        }
    }
    const Color slats = b3_cladding(b3_int(r, 6)), canopy = b3_cladding(b3_int(r, 6));
    const int docks = SDL_clamp((int)(len / 6.5f), 2, 12);
    const float span = twin ? len * 0.5f : len, pod = b3_minf(12.0f, len * 0.2f);
    for (int i = 0; i < docks; i++) {
        const float at = u0 + pod + 4.0f + (float)i * 4.6f;
        const int mi = (twin && at > u0 + span) ? 1 : 0;
        if (at + 2.0f > u0 + len - 9.0f) break;   /* the last stretch is the level door's */
        if (mi == 0 && twin && at + 2.0f > u0 + span - 0.5f) continue;
        if (mi == 1 && at - 2.0f < u0 + span + 0.5f) continue;
        Building3Feature *f = b3_add_wall_feature(s, BUILDING3_ROLLER, mi, BUILDING3_FRONT, at, 1.2f, vec3(3.0f, 3.2f, 0.0f), slats);
        if (f != NULL) {
            f->style = 1;
            f->color2 = canopy;
        }
    }
    const float level_at = u0 + len - 5.0f;   /* a level door for vans */
    (void)b3_add_wall_feature(s, BUILDING3_ROLLER, twin ? 1 : 0, BUILDING3_FRONT, level_at, 0.0f, vec3(4.5f, 5.0f, 0.0f), slats);
    const float od = b3_minf(8.0f, fit.w0 - 8.0f);
    if (od > 4.0f) {
        const int oi = office_pod(s, r, u0 + 0.5f, u0 + pod, fit.w0 - od, fit.w0);
        if (oi >= 0) s->masses[oi].shared = 1u << BUILDING3_BACK;
    }
    yard(s, fit.u0, fit.u1, fit.w0, level_at - 6.0f, level_at + 6.0f, 2.4f, B3_TARMAC);
}

/* True when a round thing of radius 'rad' at (u, w) is clear of the masses
 * and of the round things already placed, and inside the fit. */
static bool clear_spot(const Building3Spec *s, const B3Fit *fit, float u, float w, float rad)
{
    if (u - rad < fit->u0 || u + rad > fit->u1 || w - rad < fit->w0 || w + rad > fit->w1) return false;
    for (int i = 0; i < s->mass_count; i++) {
        const Building3Mass *m = &s->masses[i];
        if (u + rad + 1.0f > m->u0 && u - rad - 1.0f < m->u1 && w + rad + 1.0f > m->w0 && w - rad - 1.0f < m->w1) return false;
    }
    for (int i = 0; i < s->feature_count; i++) {
        const Building3Feature *f = &s->features[i];
        if (f->kind != BUILDING3_STACK && f->kind != BUILDING3_TANK && f->kind != BUILDING3_SILO) continue;
        const float du = f->u - u, dw = f->w - w, need = f->size.x + rad + 1.0f;
        if (du * du + dw * dw < need * need) return false;
    }
    return true;
}

/* Places a round feature of 'kind' and radius 'rad' at the first clear spot
 * of a grid over the fit, starting at a random cell; NULL if none is clear. */
static Building3Feature *place_round(Building3Spec *s, B3Rng *r, const B3Fit *fit, Building3FeatureKind kind, float rad)
{
    enum { GRID = 12 };
    const int start = b3_int(r, GRID * GRID);
    for (int k = 0; k < GRID * GRID; k++) {
        const int cell = (start + k * 7) % (GRID * GRID);   /* 7 and 144 share no factor: every cell once */
        const int column = cell % GRID, row = cell / GRID;   /* a whole-number division on purpose: the row */
        const float u = fit->u0 + (fit->u1 - fit->u0) * ((float)column + 0.5f) / (float)GRID;
        const float w = fit->w0 + (fit->w1 - fit->w0) * ((float)row + 0.5f) / (float)GRID;
        if (!clear_spot(s, fit, u, w, rad)) continue;
        Building3Feature *f = b3_add_feature(s, kind);
        if (f == NULL) return NULL;
        f->u = u;
        f->w = w;
        f->size = vec3(rad, 0.0f, 0.0f);
        return f;
    }
    return NULL;
}

/* The hall of heavy industry: brick under a sawtooth (glazing north), or a tall portal shed. */
static void works_hall(Building3Spec *s, B3Rng *r, const B3Fit *fit, float len, float deep)
{
    Building3Mass *m = shed(s, r, fit->u0, fit->u0 + len, fit->w0, fit->w0 + deep, b3_range(r, 8.0f, 11.0f));
    if (m == NULL) return;
    if (b3_chance(r, 0.6f)) {   /* an old brick hall with tall windows */
        m->wall = b3_brick(b3_int(r, 7));
        m->plinth = 0.0f;
        m->windows = BUILDING3_WINDOWS_TALL;
        m->window_w = 1.8f;
        m->window_h = 3.6f;
        m->sill = 1.6f;
        m->bay = 4.5f;
        m->trim = b3_stone(1);
    }
    if (b3_chance(r, 0.65f)) {
        m->ridge_along_w = false;
        m->teeth_back = s->wz > 0.0f;   /* the glass faces north, where the sun never shines in */
        b3_set_roof(m, BUILDING3_ROOF_SAWTOOTH, 0.45f, 0.0f, false);
        m->roof_color = b3_cladding(4);
    }
    const float g = m->eaves - 1.0f;
    const Color slats = b3_cladding(b3_int(r, 6));
    (void)b3_add_wall_feature(s, BUILDING3_ROLLER, 0, BUILDING3_FRONT, fit->u0 + len * 0.3f, 0.0f, vec3(5.0f, b3_minf(5.5f, g - 1.0f), 0.0f), slats);
    if (len > 30.0f) {
        (void)b3_add_wall_feature(s, BUILDING3_ROLLER, 0, BUILDING3_FRONT, fit->u0 + len * 0.72f, 0.0f, vec3(5.0f, b3_minf(5.5f, g - 1.0f), 0.0f), slats);
    }
    (void)b3_add_wall_feature(s, BUILDING3_DOOR, 0, BUILDING3_FRONT, fit->u0 + len * 0.5f, 0.0f, vec3(1.0f, 2.2f, 0.0f), b3_door(3));
}

void b3_plan_heavy(Building3Spec *s, B3Rng *r)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 8.0f, 14.0f), depth * 0.3f), depth - b3_minf(3.0f, depth * 0.1f), 2.0f, &fit)) return;
    const float avail = fit.u1 - fit.u0;
    const float len = b3_maxf(6.0f, b3_minf(avail * 0.62f, b3_range(r, 30.0f, 60.0f)));
    const float deep = b3_maxf(6.0f, b3_minf((fit.w1 - fit.w0) * 0.7f, b3_range(r, 25.0f, 45.0f)));
    works_hall(s, r, &fit, len, deep);
    const float bu0 = fit.u0 + len + 3.0f, bw = b3_minf(fit.u1 - bu0, b3_range(r, 10.0f, 14.0f));
    if (bw > 6.0f) {   /* the boiler house, taller, beside the hall */
        Building3Mass *b = b3_add_mass(s, bu0, bu0 + bw, fit.w0 + 4.0f, fit.w0 + 4.0f + b3_minf(deep, b3_range(r, 12.0f, 16.0f)));
        if (b != NULL) {
            b->wall = b3_brick(b3_int(r, 7));
            b->trim = b3_stone(1);
            b->frame = b3_glass_frame(1);
            b->roof_color = b3_roof_tile(0);
            b->windows = BUILDING3_WINDOWS_TALL;
            b->window_w = 1.4f;
            b->window_h = 4.0f;
            b->sill = 2.0f;
            b->bay = 3.4f;
            b->lit = 0.3f;
            b3_set_storeys(b, 1, b3_range(r, 12.0f, 15.0f), 4.0f);
            b3_set_roof(b, BUILDING3_ROOF_GABLE, 0.5f, 0.3f, true);
        }
    }
    const int stacks = 1 + b3_int(r, 2);
    for (int i = 0; i < stacks; i++) {
        const float rad = b3_range(r, 1.6f, 2.3f);
        Building3Feature *f = place_round(s, r, &fit, BUILDING3_STACK, rad);
        if (f == NULL) break;
        f->size = vec3(rad, b3_range(r, 30.0f, 48.0f), rad * b3_range(r, 0.5f, 0.7f));
        f->color = b3_brick(b3_int(r, 7));
        f->color2 = (Color){ 0.12f, 0.12f, 0.13f, 1 };
    }
    const int tanks = 1 + b3_int(r, 3);
    for (int i = 0; i < tanks; i++) {
        const float rad = b3_range(r, 3.0f, 6.0f);
        Building3Feature *f = place_round(s, r, &fit, BUILDING3_TANK, rad);
        if (f == NULL) break;
        f->size = vec3(rad, b3_range(r, 6.0f, 12.0f), 0.0f);
        f->color = b3_chance(r, 0.6f) ? (Color){ 0.86f, 0.86f, 0.84f, 1 } : b3_cladding(0);
        f->color2 = (Color){ 0.5f, 0.5f, 0.52f, 1 };
    }
    const int silos = b3_int(r, 4);
    for (int i = 0; i < silos; i++) {
        const float rad = b3_range(r, 2.0f, 3.0f);
        Building3Feature *f = place_round(s, r, &fit, BUILDING3_SILO, rad);
        if (f == NULL) break;
        f->size = vec3(rad, b3_range(r, 16.0f, 24.0f), 3.0f);
        f->color = b3_cladding(b3_chance(r, 0.5f) ? 0 : 3);
    }
    yard(s, fit.u0, fit.u1, fit.w0, fit.u0 + len * 0.3f - 4.0f, fit.u0 + len * 0.3f + 4.0f, 2.4f, B3_CONCRETE);
}
