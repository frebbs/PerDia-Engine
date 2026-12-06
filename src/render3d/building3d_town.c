/* =============================================================================
 * render3d/building3d_town.c: the rules for a town's centre: a block of
 * flats, shops with flats above, an office block, a civic building (a
 * hall, a school or a church)
 *
 * Shops are built to the pavement (or behind a paved forecourt when they
 * have awnings), a parade of shopfronts of 5.5 to 8 m each with a sign band,
 * flats above in storeys of about 3 m over a ground floor of 4 to 4.4 m.
 * Flats stand behind a strip of planting, four to eight storeys, with
 * balconies; offices behind a paved plaza, four to twelve storeys of 3.6 to
 * 3.9 m in a curtain wall or ribbon windows, plant on the roof. A hall has a
 * portico, a school a long block and a playground, a church a steep-roofed
 * nave and a tower with a spire.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* Room kept for the features added after balconies and such. */
enum { SPARE_FEATURES = 16 };

/* A main block, centred across the fit, 'len' along the street and 'deep' back. */
static Building3Mass *centred_block(Building3Spec *s, const B3Fit *fit, float len, float deep)
{
    const float u0 = (fit->u0 + fit->u1 - len) * 0.5f;
    return b3_add_mass(s, u0, u0 + len, fit->w0, fit->w0 + deep);
}

/* Boxes of plant on the flat roof of mass mi (and a water tank if 'tank'). */
static void roof_plant(Building3Spec *s, B3Rng *r, int mi, int boxes, bool tank)
{
    const Building3Mass m = s->masses[mi];   /* a copy: the pointer could be stale after adding */
    const float y = m.eaves, iu = (m.u1 - m.u0) * 0.5f - 2.5f, iw = (m.w1 - m.w0) * 0.5f - 2.5f;
    if (iu <= 0.5f || iw <= 0.5f) return;
    const float cu = (m.u0 + m.u1) * 0.5f, cw = (m.w0 + m.w1) * 0.5f;
    for (int i = 0; i < boxes; i++) {
        Building3Feature *f = b3_add_feature(s, BUILDING3_PLANT);
        if (f == NULL) return;
        const float hx = b3_range(r, 0.8f, 2.2f), hz = b3_range(r, 0.8f, 1.8f);
        f->u = cu + b3_range(r, -1.0f, 1.0f) * b3_maxf(0.0f, iu - hx);
        f->w = cw + b3_range(r, -1.0f, 1.0f) * b3_maxf(0.0f, iw - hz);
        f->y = y;
        f->size = vec3(hx, b3_range(r, 1.2f, 2.6f), hz);
        f->color = b3_cladding(b3_chance(r, 0.6f) ? 0 : 4);
    }
    if (!tank) return;
    Building3Feature *t = b3_add_feature(s, BUILDING3_WATER_TANK);
    if (t == NULL) return;
    t->u = cu - iu * 0.6f;
    t->w = cw + iw * 0.6f;
    t->y = y;
    t->size = vec3(b3_minf(1.8f, b3_minf(iu, iw) * 0.5f + 0.6f), 3.2f, 0.0f);
    t->color = (Color){ 0.62f, 0.58f, 0.50f, 1 };
}

void b3_plan_apartments(Building3Spec *s, B3Rng *r)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 3.0f, 7.0f), depth * 0.25f), depth - b3_minf(b3_range(r, 4.0f, 9.0f), depth * 0.25f), 2.0f, &fit)) return;
    const float len = b3_maxf(4.0f, b3_minf(fit.u1 - fit.u0, b3_range(r, 18.0f, 44.0f)));
    const float deep = b3_maxf(4.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 11.0f, 15.0f)));
    Building3Mass *m = centred_block(s, &fit, len, deep);
    if (m == NULL) return;
    const bool brick = b3_chance(r, 0.5f);
    m->wall = brick ? b3_brick(b3_int(r, 7)) : b3_render(b3_int(r, 6));
    m->trim = brick ? b3_stone(b3_int(r, 3)) : b3_brick(b3_int(r, 7));
    m->plinth = brick ? 0.0f : 3.2f;   /* a rendered block stands on a brick ground floor */
    m->roof_color = b3_roof_tile(b3_int(r, 6));
    m->frame = b3_glass_frame(b3_int(r, 4));
    m->windows = (Uint8)(b3_chance(r, 0.6f) ? BUILDING3_WINDOWS_WIDE : BUILDING3_WINDOWS_CASEMENT);
    m->window_w = b3_range(r, 1.5f, 1.9f);
    m->window_h = 1.45f;
    m->sill = 0.8f;
    m->bay = m->window_w + b3_range(r, 1.4f, 1.9f);
    m->lit = 0.45f;
    const int storeys = 4 + b3_int(r, 5);
    b3_set_storeys(m, storeys, 3.2f, 2.9f);
    if (storeys <= 5 && b3_chance(r, 0.35f)) {
        b3_set_roof(m, BUILDING3_ROOF_HIP, 0.45f, 0.5f, false);
    } else {
        m->parapet = 0.9f;
        b3_set_roof(m, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    }
    const Building3Mass block = *m;
    float cols[B3_MAX_COLUMNS];
    const int nc = b3_wall_columns(&block, BUILDING3_FRONT, cols, B3_MAX_COLUMNS);
    if (nc == 0) return;
    const float door_u = cols[nc / 2];
    Building3Feature *door = b3_add_wall_feature(s, BUILDING3_DOOR, 0, BUILDING3_FRONT, door_u, 0.0f, vec3(1.8f, 2.4f, 0.0f), B3_GLASS);
    if (door != NULL) door->style = 2;
    (void)b3_add_wall_feature(s, BUILDING3_ENTRANCE, 0, BUILDING3_FRONT, door_u, 2.75f, vec3(3.4f, 0.25f, 1.6f), b3_cladding(4));
    b3_add_paving(s, door_u - 1.0f, door_u + 1.0f, 0.0f, fit.w0, B3_PAVING);
    if (block.roof == BUILDING3_ROOF_FLAT) {
        Building3Mass *core = b3_add_mass(s, door_u - 2.0f, door_u + 2.0f, block.w0 + deep * 0.35f, block.w0 + deep * 0.65f);
        if (core != NULL) {   /* the stair and lift core on the roof */
            core->wall = block.wall;
            core->roof_color = block.roof_color;
            core->trim = block.trim;
            core->frame = block.frame;
            core->base = block.eaves;
            b3_set_storeys(core, 1, 2.8f, 2.8f);
            core->parapet = 0.3f;
            b3_set_roof(core, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
        }
        roof_plant(s, r, 0, 1 + b3_int(r, 2), false);
    }
    const int style = b3_int(r, 3);   /* balconies: none, every column, every other */
    const Color rail = b3_chance(r, 0.5f) ? block.wall : (Color){ 0.16f, 0.17f, 0.19f, 1 };
    for (int k = 1; k < storeys && style > 0; k++) {
        for (int c = 0; c < nc; c++) {
            if (style == 2 && (c % 2) == 0) continue;
            if (s->feature_count >= BUILDING3_MAX_FEATURES - SPARE_FEATURES) break;
            Building3Feature *f = b3_add_wall_feature(s, BUILDING3_BALCONY, 0, BUILDING3_FRONT, cols[c], b3_floor(&block, k),
                                                      vec3(b3_minf(block.bay - 0.4f, 2.8f), 1.05f, 1.3f), rail);
            if (f != NULL) f->style = (Uint8)(rail.r < 0.3f);
        }
    }
    b3_add_boundary(s, b3_chance(r, 0.5f) ? BUILDING3_HEDGE : BUILDING3_FEATURE_KIND_COUNT, 0.9f, BUILDING3_FENCE, 1.8f,
                    (const float[]){ door_u - 1.1f, door_u + 1.1f }, 1, B3_HEDGE, B3_TIMBER);
}

/* A shop's back store: one storey, flat, across the parade's back. */
static void back_store(Building3Spec *s, B3Rng *r, const Building3Mass *front, float room)
{
    if (room < 3.5f || !b3_chance(r, 0.7f)) return;
    Building3Mass *e = b3_add_mass(s, front->u0, front->u1, front->w1, front->w1 + b3_minf(b3_range(r, 4.0f, 6.0f), room - 1.5f));
    if (e == NULL) return;
    e->wall = front->wall;
    e->trim = front->trim;
    e->frame = front->frame;
    e->roof_color = (Color){ 0.25f, 0.25f, 0.26f, 1 };
    e->shared = 1u << BUILDING3_FRONT;
    e->windows = BUILDING3_WINDOWS_NONE;
    b3_set_storeys(e, 1, 3.4f, 3.0f);
    e->parapet = 0.3f;
    b3_set_roof(e, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
}

void b3_plan_shop(Building3Spec *s, B3Rng *r)
{
    const bool awnings = b3_chance(r, 0.55f);
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, awnings ? 1.7f : b3_range(r, 0.2f, 0.4f), depth - b3_minf(4.0f, depth * 0.2f), 0.3f, &fit)) return;
    const float avail = fit.u1 - fit.u0;
    const int n = b3_clampi((int)(avail / b3_range(r, 5.5f, 8.0f)), 1, 6);
    const float uw = avail / (float)n;
    const float deep = b3_maxf(4.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 10.0f, 15.0f)));
    Building3Mass *m = b3_add_mass(s, fit.u0, fit.u1, fit.w0, fit.w0 + deep);
    if (m == NULL) return;
    const float pick = b3_f01(r);
    m->wall = pick < 0.5f ? b3_brick(b3_int(r, 7)) : (pick < 0.8f ? b3_render(b3_int(r, 6)) : b3_stone(b3_int(r, 3)));
    m->trim = pick < 0.5f ? b3_stone(b3_int(r, 3)) : b3_trim(b3_int(r, 2));
    m->roof_color = b3_roof_tile(b3_int(r, 6));
    m->frame = b3_glass_frame(b3_chance(r, 0.7f) ? 0 : 2);
    m->windows = BUILDING3_WINDOWS_SASH;
    m->window_w = b3_range(r, 1.0f, 1.2f);
    m->window_h = b3_range(r, 1.6f, 1.8f);
    m->sill = 0.75f;
    m->bay = b3_maxf(m->window_w + 1.0f, uw / (float)(uw > 6.5f ? 3 : 2));
    m->units = (Uint8)n;
    m->lit = 0.35f;
    const float g = b3_range(r, 4.0f, 4.4f);
    const float roll = b3_f01(r);
    const int storeys = roll < 0.35f ? 2 : (roll < 0.8f ? 3 : 4);
    b3_set_storeys(m, storeys, g, b3_range(r, 2.9f, 3.1f));
    const float roof_pick = b3_f01(r);
    if (roof_pick < 0.5f) {
        m->parapet = 1.0f;
        b3_set_roof(m, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    } else {
        b3_set_roof(m, roof_pick < 0.85f ? BUILDING3_ROOF_GABLE : BUILDING3_ROOF_MANSARD, 0.75f, 0.15f, false);
    }
    const Building3Mass block = *m;
    const Color pilaster = b3_chance(r, 0.5f) ? block.trim : (Color){ 0.12f, 0.12f, 0.13f, 1 };
    for (int i = 0; i < n; i++) {
        const float mid = fit.u0 + uw * ((float)i + 0.5f);
        Building3Feature *f = b3_add_wall_feature(s, BUILDING3_SHOPFRONT, 0, BUILDING3_FRONT, mid, 0.0f, vec3(uw - 0.9f, g - 0.2f, 0.0f),
                                                  b3_sign(b3_int(r, 7)));
        if (f != NULL) {
            f->color2 = pilaster;
            f->style = (Uint8)b3_int(r, 2);
        }
        if (awnings && b3_chance(r, 0.75f)) {
            Building3Feature *a = b3_add_wall_feature(s, BUILDING3_AWNING, 0, BUILDING3_FRONT, mid, g - 0.95f, vec3(uw - 1.4f, 0.8f, 1.45f),
                                                      b3_sign(b3_int(r, 7)));
            if (a != NULL) a->color2 = (Color){ 0.92f, 0.9f, 0.84f, 1 };
        }
        if (i > 0 && block.roof == BUILDING3_ROOF_GABLE) b3_add_chimney(s, 0, fit.u0 + uw * (float)i, block.w0 + deep * 0.5f, 0.9f, block.wall, 4);
    }
    if (block.roof == BUILDING3_ROOF_MANSARD) {   /* the attic's windows are dormers in the mansard */
        float cols[B3_MAX_COLUMNS];
        const int nc = b3_wall_columns(&block, BUILDING3_FRONT, cols, B3_MAX_COLUMNS);
        for (int c = 0; c < nc; c++) {
            Building3Feature *d = b3_add_wall_feature(s, BUILDING3_DORMER, 0, BUILDING3_FRONT, cols[c], 0.0f, vec3(1.3f, 1.0f, 0.0f), block.trim);
            if (d != NULL) d->color2 = block.roof_color;
        }
    }
    if (awnings) b3_add_paving(s, fit.u0, fit.u1, 0.0f, fit.w0, B3_PAVING);
    back_store(s, r, &block, fit.w1 - block.w1);
    b3_add_boundary(s, BUILDING3_FEATURE_KIND_COUNT, 0.0f, BUILDING3_WALL, 2.0f, NULL, 0, block.wall, b3_brick(b3_int(r, 7)));
}

void b3_plan_office(Building3Spec *s, B3Rng *r)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 3.0f, 8.0f), depth * 0.25f), depth - b3_minf(4.0f, depth * 0.2f), 2.0f, &fit)) return;
    const float len = b3_maxf(4.0f, b3_minf(fit.u1 - fit.u0, b3_range(r, 20.0f, 46.0f)));
    const float deep = b3_maxf(4.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 14.0f, 22.0f)));
    Building3Mass *m = centred_block(s, &fit, len, deep);
    if (m == NULL) return;
    const bool curtain = b3_chance(r, 0.55f);
    static const Color GLASS_TINTS[] = { { 0.16f, 0.24f, 0.30f, 1 }, { 0.14f, 0.20f, 0.22f, 1 }, { 0.22f, 0.26f, 0.32f, 1 } };
    m->wall = curtain ? GLASS_TINTS[b3_int(r, 3)] : (b3_chance(r, 0.5f) ? b3_stone(b3_int(r, 3)) : b3_render(3));
    m->trim = b3_shade(m->wall, 0.8f);
    m->frame = curtain ? b3_glass_frame(b3_chance(r, 0.5f) ? 3 : 1) : b3_glass_frame(1);
    m->roof_color = (Color){ 0.3f, 0.3f, 0.31f, 1 };
    m->windows = (Uint8)(curtain ? BUILDING3_WINDOWS_CURTAIN : BUILDING3_WINDOWS_RIBBON);
    m->bay = 3.0f;
    m->window_w = 2.7f;
    m->window_h = 1.7f;
    m->sill = 0.9f;
    m->lit = 0.55f;
    const int storeys = 4 + b3_int(r, 9);
    const bool stepped = storeys >= 6 && b3_chance(r, 0.4f);
    b3_set_storeys(m, stepped ? storeys - 1 : storeys, 4.5f, b3_range(r, 3.6f, 3.9f));
    m->parapet = curtain ? 0.6f : 1.0f;
    b3_set_roof(m, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    const Building3Mass block = *m;
    int roof_mass = 0;
    if (stepped) {   /* a top storey set back behind a terrace */
        Building3Mass *t = b3_add_mass(s, block.u0 + 2.5f, block.u1 - 2.5f, block.w0 + 2.5f, block.w1 - 2.5f);
        if (t != NULL) {
            *t = block;
            t->u0 = block.u0 + 2.5f; t->u1 = block.u1 - 2.5f; t->w0 = block.w0 + 2.5f; t->w1 = block.w1 - 2.5f;
            t->base = block.eaves;
            t->ridge = 0.0f;
            b3_set_storeys(t, 1, block.storey, block.storey);
            b3_set_roof(t, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
            roof_mass = 1;
        }
    }
    const float mid = (block.u0 + block.u1) * 0.5f;
    if (!curtain) {
        Building3Feature *door = b3_add_wall_feature(s, BUILDING3_DOOR, 0, BUILDING3_FRONT, mid, 0.0f, vec3(2.4f, 2.8f, 0.0f), B3_GLASS);
        if (door != NULL) door->style = 2;
    }
    (void)b3_add_wall_feature(s, BUILDING3_ENTRANCE, 0, BUILDING3_FRONT, mid, 3.7f, vec3(b3_minf(7.0f, len * 0.4f), 0.35f, 3.0f),
                              b3_glass_frame(3));
    roof_plant(s, r, roof_mass, 2 + b3_int(r, 3), b3_chance(r, 0.3f));
    b3_add_paving(s, block.u0 - 1.5f, block.u1 + 1.5f, 0.0f, block.w0, B3_CONCRETE);
}

/* A civic HALL: a symmetrical stone block with a portico, maybe a cupola. */
static void civic_hall(Building3Spec *s, B3Rng *r, const B3Fit *fit)
{
    const float len = b3_maxf(6.0f, b3_minf(fit->u1 - fit->u0, b3_range(r, 22.0f, 34.0f)));
    const float deep = b3_maxf(6.0f, b3_minf(fit->w1 - fit->w0, b3_range(r, 16.0f, 24.0f)));
    const float front = fit->w0 + b3_minf(3.6f, fit->w0 * 0.5f);   /* room for the portico before it */
    const float u0 = (fit->u0 + fit->u1 - len) * 0.5f;
    Building3Mass *m = b3_add_mass(s, u0, u0 + len, front, b3_minf(fit->w1, front + deep));
    if (m == NULL) return;
    const bool stone = b3_chance(r, 0.7f);
    m->wall = stone ? b3_stone(b3_int(r, 3)) : b3_brick(b3_int(r, 7));
    m->trim = stone ? b3_shade(m->wall, 1.1f) : b3_stone(0);
    m->frame = b3_glass_frame(0);
    m->roof_color = b3_roof_tile(b3_chance(r, 0.6f) ? 0 : 4);
    m->windows = BUILDING3_WINDOWS_TALL;
    m->window_w = 1.25f;
    m->window_h = 2.6f;
    m->sill = 1.0f;
    m->bay = 3.4f;
    m->lit = 0.4f;
    b3_set_storeys(m, 2, 4.6f, 4.2f);
    if (b3_chance(r, 0.6f)) {
        b3_set_roof(m, BUILDING3_ROOF_HIP, 0.45f, 0.6f, false);
    } else {
        m->parapet = 1.2f;
        b3_set_roof(m, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    }
    const Building3Mass block = *m;
    const float mid = u0 + len * 0.5f, pw = b3_clampf(len * 0.4f, 7.0f, 12.0f);
    Building3Feature *door = b3_add_wall_feature(s, BUILDING3_DOOR, 0, BUILDING3_FRONT, mid, 0.51f, vec3(1.9f, 3.4f, 0.0f), (Color){ 0.25f, 0.15f, 0.08f, 1 });
    if (door != NULL) door->style = 0;
    Building3Feature *p = b3_add_wall_feature(s, BUILDING3_PORTICO, 0, BUILDING3_FRONT, mid, 0.0f,
                                              vec3(pw, block.ground_storey + block.storey - 1.6f, b3_minf(3.2f, front - 0.3f)), block.trim);
    if (p != NULL) {
        p->style = (Uint8)(pw > 9.0f ? 6 : 4);
        p->color2 = block.roof_color;
    }
    if (b3_chance(r, 0.5f)) {   /* a cupola with a clock stage on the roof */
        const float cw = (block.w0 + block.w1) * 0.5f;
        Building3Mass *c = b3_add_mass(s, mid - 1.8f, mid + 1.8f, cw - 1.8f, cw + 1.8f);
        if (c != NULL) {
            c->wall = block.trim;
            c->trim = block.trim;
            c->roof_color = (Color){ 0.25f, 0.45f, 0.38f, 1 };   /* weathered copper */
            c->base = block.roof == BUILDING3_ROOF_FLAT ? block.eaves : block.ridge - 0.6f;
            b3_set_storeys(c, 1, 3.6f, 3.6f);
            b3_set_roof(c, BUILDING3_ROOF_HIP, 1.6f, 0.2f, false);
        }
    }
    b3_add_paving(s, mid - pw * 0.5f, mid + pw * 0.5f, 0.0f, front, B3_PAVING);
    b3_add_boundary(s, BUILDING3_WALL, 0.6f, BUILDING3_HEDGE, 1.6f, (const float[]){ mid - pw * 0.5f, mid + pw * 0.5f }, 1, block.trim, B3_HEDGE);
}

/* A SCHOOL: a long brick block under a hipped roof, big windows, a gabled
 * entrance bay, a playground behind a mesh fence. */
static void civic_school(Building3Spec *s, B3Rng *r, const B3Fit *fit)
{
    const float len = b3_maxf(6.0f, b3_minf(fit->u1 - fit->u0, b3_range(r, 30.0f, 50.0f)));
    const float deep = b3_maxf(6.0f, b3_minf(fit->w1 - fit->w0 - 6.0f, b3_range(r, 10.0f, 13.0f)));
    const float u0 = (fit->u0 + fit->u1 - len) * 0.5f, w0 = fit->w0 + 2.0f;
    Building3Mass *m = b3_add_mass(s, u0, u0 + len, w0, w0 + deep);
    if (m == NULL) return;
    m->wall = b3_brick(b3_int(r, 7));
    m->trim = b3_stone(0);
    m->frame = b3_glass_frame(0);
    m->roof_color = b3_roof_tile(b3_int(r, 6));
    m->windows = BUILDING3_WINDOWS_WIDE;
    m->window_w = 2.4f;
    m->window_h = 2.0f;
    m->sill = 0.9f;
    m->bay = 3.4f;
    m->lit = 0.3f;
    const int storeys = 2 + b3_int(r, 2);
    b3_set_storeys(m, storeys, 3.8f, 3.6f);
    b3_set_roof(m, BUILDING3_ROOF_HIP, 0.5f, 0.5f, false);
    const Building3Mass block = *m;
    const float mid = u0 + len * 0.5f;
    Building3Mass *e = b3_add_mass(s, mid - 3.2f, mid + 3.2f, w0 - 2.0f, w0 + 2.0f);   /* the entrance bay */
    if (e != NULL) {
        const Building3Mass keep = *e;
        *e = block;
        e->u0 = keep.u0; e->u1 = keep.u1; e->w0 = keep.w0; e->w1 = keep.w1;
        e->ridge = 0.0f;
        b3_set_storeys(e, storeys, 3.8f, 3.6f);
        b3_set_roof(e, BUILDING3_ROOF_GABLE, 0.8f, 0.4f, true);
        e->window_w = 1.6f;
    }
    Building3Feature *door = b3_add_wall_feature(s, BUILDING3_DOOR, 1, BUILDING3_FRONT, mid, 0.0f, vec3(2.0f, 2.6f, 0.0f), B3_GLASS);
    if (door != NULL) door->style = 2;
    (void)b3_add_wall_feature(s, BUILDING3_ENTRANCE, 1, BUILDING3_FRONT, mid, 2.9f, vec3(4.0f, 0.25f, 1.6f), b3_shade(block.trim, 0.8f));
    b3_add_chimney(s, 0, u0 + 3.0f, w0 + deep * 0.5f, 1.2f, block.wall, 2);
    b3_add_paving(s, mid - 1.5f, mid + 1.5f, 0.0f, w0 - 2.0f, B3_PAVING);
    b3_add_paving(s, u0, u0 + len, w0 + deep + 0.5f, fit->w1, B3_TARMAC);   /* the playground */
    b3_add_boundary(s, BUILDING3_FENCE, 2.0f, BUILDING3_FENCE, 2.4f, (const float[]){ mid - 2.0f, mid + 2.0f }, 1, B3_MESH, B3_MESH);
    for (int i = 0; i < s->feature_count; i++) {
        if (s->features[i].kind == BUILDING3_FENCE) s->features[i].style = 1;   /* mesh */
    }
}

/* A CHURCH: a steep-roofed stone nave running back from the street, maybe
 * an aisle beside it, a tower at its front with a spire or battlements. */
static void civic_church(Building3Spec *s, B3Rng *r, const B3Fit *fit)
{
    const float tower = b3_range(r, 4.5f, 6.0f);
    const float nw = b3_maxf(5.0f, b3_minf((fit->u1 - fit->u0) * 0.6f, b3_range(r, 10.0f, 14.0f)));
    const float w0 = fit->w0 + tower - 0.3f;
    const float nl = b3_maxf(6.0f, b3_minf(fit->w1 - w0, b3_range(r, 22.0f, 32.0f)));
    const float mid = (fit->u0 + fit->u1) * 0.5f + (b3_chance(r, 0.5f) ? -1.0f : 1.0f) * b3_maxf(0.0f, (fit->u1 - fit->u0 - nw) * 0.25f);
    Building3Mass *m = b3_add_mass(s, mid - nw * 0.5f, mid + nw * 0.5f, w0, w0 + nl);
    if (m == NULL) return;
    m->wall = b3_stone(b3_int(r, 3));
    m->trim = b3_shade(m->wall, 1.12f);
    m->frame = (Color){ 0.2f, 0.2f, 0.22f, 1 };
    m->roof_color = b3_roof_tile(b3_chance(r, 0.7f) ? 0 : 2);
    m->windows = BUILDING3_WINDOWS_TALL;
    m->window_w = 1.1f;
    m->window_h = 4.4f;
    m->sill = 1.8f;
    m->bay = 3.6f;
    m->lit = 0.5f;
    b3_set_storeys(m, 1, b3_range(r, 7.0f, 8.5f), 4.0f);
    b3_set_roof(m, BUILDING3_ROOF_GABLE, b3_range(r, 1.2f, 1.5f), 0.4f, true);
    const Building3Mass nave = *m;
    if (b3_chance(r, 0.5f) && nave.u1 + 3.6f < fit->u1) {   /* a lower aisle along one side */
        Building3Mass *a = b3_add_mass(s, nave.u1, nave.u1 + 3.5f, w0 + 2.0f, w0 + nl * 0.85f);
        if (a != NULL) {
            const Building3Mass keep = *a;
            *a = nave;
            a->u0 = keep.u0; a->u1 = keep.u1; a->w0 = keep.w0; a->w1 = keep.w1;
            a->window_h = 2.4f;
            a->sill = 1.0f;
            a->ridge = 0.0f;
            a->shared = 1u << BUILDING3_LEFT;
            b3_set_storeys(a, 1, 4.2f, 4.0f);
            b3_set_roof(a, BUILDING3_ROOF_GABLE, 0.6f, 0.3f, true);
        }
    }
    Building3Mass *t = b3_add_mass(s, mid - tower * 0.5f, mid + tower * 0.5f, fit->w0, fit->w0 + tower);
    if (t == NULL) return;
    t->wall = nave.wall;
    t->trim = nave.trim;
    t->frame = nave.frame;
    t->roof_color = nave.roof_color;
    t->windows = BUILDING3_WINDOWS_TALL;
    t->window_w = 0.9f;
    t->window_h = 2.2f;
    t->sill = 2.4f;
    t->bay = tower;
    t->lit = 0.2f;
    t->plinth = 0.6f;
    b3_set_storeys(t, 3, 6.0f, 5.5f);
    if (b3_chance(r, 0.6f)) {
        b3_set_roof(t, BUILDING3_ROOF_HIP, b3_range(r, 3.5f, 5.0f), 0.15f, false);   /* a spire */
    } else {
        t->parapet = 1.2f;
        b3_set_roof(t, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    }
    const int ti = s->mass_count - 1;
    Building3Feature *door = b3_add_wall_feature(s, BUILDING3_DOOR, ti, BUILDING3_FRONT, mid, 0.0f, vec3(1.7f, 3.0f, 0.0f), (Color){ 0.22f, 0.13f, 0.07f, 1 });
    if (door != NULL) door->style = 0;
    b3_add_paving(s, mid - 1.2f, mid + 1.2f, 0.0f, fit->w0, B3_PAVING);
    b3_add_boundary(s, BUILDING3_WALL, 0.9f, BUILDING3_WALL, 1.2f, (const float[]){ mid - 1.3f, mid + 1.3f }, 1, nave.wall, nave.wall);
}

void b3_plan_civic(Building3Spec *s, B3Rng *r, int civic)
{
    const float depth = b3_lot_depth(s);
    B3Fit fit;
    if (!b3_fit(s, b3_minf(b3_range(r, 5.0f, 8.0f), depth * 0.25f), depth - b3_minf(5.0f, depth * 0.2f), 2.0f, &fit)) return;
    s->variant = b3_int(r, 3);   /* drawn even when the kind is given: the numbers after it stay the same */
    if (civic > BUILDING3_CIVIC_ANY && civic <= BUILDING3_CIVIC_CHURCH) s->variant = civic - 1;
    if (s->variant == 0) civic_hall(s, r, &fit);
    else if (s->variant == 1) civic_school(s, r, &fit);
    else civic_church(s, r, &fit);
}
