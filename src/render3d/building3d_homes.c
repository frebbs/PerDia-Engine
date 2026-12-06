/* =============================================================================
 * render3d/building3d_homes.c: the rules for homes: a detached house, a
 * semi-detached pair, a terraced row
 *
 * What makes them read as houses: a front garden behind a wall, a hedge or
 * a fence, a path to the door (and a drive beside a detached house); two
 * storeys of 2.6 to 2.9 m under a pitched roof (gable or hip, 32 to 44
 * degrees) with its overhang; windows in columns, sash or casement; a door
 * with a hood or a porch; bay windows, dormers, chimneys with pots; a back
 * extension. A house's LOOK (its materials, roof, windows) is chosen once
 * from the seed: a semi's two halves and a terrace's houses share it, and
 * vary only in what neighbours vary in (a door's colour).
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* A house's look, shared by the houses of one lot. */
typedef struct HouseLook {
    Color wall, roof, trim, frame;
    Building3Roof roof_kind;
    float pitch, storey;
    Uint8 windows;
    float win_w, win_h, bay;
    int   porch;      /* 0 a hood, 1 a closed porch, 2 an open one on posts */
    bool  canted;     /* bays canted, not square */
} HouseLook;

static HouseLook house_look(B3Rng *r)
{
    HouseLook k;
    const bool brick = b3_chance(r, 0.6f);
    k.wall = brick ? b3_brick(b3_int(r, 7)) : b3_render(b3_int(r, 6));
    k.roof = b3_roof_tile(b3_int(r, 6));
    k.trim = brick ? b3_stone(b3_int(r, 3)) : b3_trim(b3_int(r, 2));
    k.frame = b3_chance(r, 0.6f) ? b3_glass_frame(0) : b3_glass_frame(b3_int(r, 4));
    k.roof_kind = b3_chance(r, 0.55f) ? BUILDING3_ROOF_GABLE : BUILDING3_ROOF_HIP;
    k.pitch = b3_range(r, 0.62f, 0.95f);
    k.storey = b3_range(r, 2.6f, 2.9f);
    k.windows = (Uint8)(b3_chance(r, 0.55f) ? BUILDING3_WINDOWS_SASH : BUILDING3_WINDOWS_CASEMENT);
    k.win_w = k.windows == BUILDING3_WINDOWS_SASH ? b3_range(r, 0.85f, 1.05f) : b3_range(r, 1.1f, 1.45f);
    k.win_h = k.windows == BUILDING3_WINDOWS_SASH ? b3_range(r, 1.35f, 1.6f) : b3_range(r, 1.1f, 1.3f);
    k.bay = k.win_w + b3_range(r, 1.3f, 1.8f);
    const float p = b3_f01(r);
    k.porch = p < 0.6f ? 0 : (p < 0.8f ? 1 : 2);
    k.canted = b3_chance(r, 0.65f);
    return k;
}

/* Gives mass 'm' the look's walls, roof colour and windows. */
static void apply_look(Building3Mass *m, const HouseLook *k)
{
    m->wall = k->wall;
    m->roof_color = k->roof;
    m->trim = k->trim;
    m->frame = k->frame;
    m->windows = k->windows;
    m->window_w = k->win_w;
    m->window_h = k->win_h;
    m->sill = 0.85f;
    m->bay = k->bay;
    m->lit = 0.35f;
}

/* A door on column u of side 0 of mass mi, with the look's porch if 'porch'. */
static void front_door(Building3Spec *s, int mi, float u, Color door, const HouseLook *k, bool porch, float room)
{
    const float h = 2.1f + 0.45f * (float)(k->windows == BUILDING3_WINDOWS_SASH);   /* a sash house's door has a fanlight */
    (void)b3_add_wall_feature(s, BUILDING3_DOOR, mi, BUILDING3_FRONT, u, 0.0f, vec3(0.95f, h, 0.0f), door);
    if (!porch) return;
    const int style = (k->porch == 0 || room < 2.6f) ? 0 : k->porch;
    Building3Feature *f = NULL;
    if (style == 0) f = b3_add_wall_feature(s, BUILDING3_PORCH, mi, BUILDING3_FRONT, u, h + 0.12f, vec3(1.55f, 0.4f, 0.8f), k->roof);
    if (style == 1) f = b3_add_wall_feature(s, BUILDING3_PORCH, mi, BUILDING3_FRONT, u, 0.0f, vec3(2.2f, 2.6f, 1.4f), k->roof);
    if (style == 2) f = b3_add_wall_feature(s, BUILDING3_PORCH, mi, BUILDING3_FRONT, u, h + 0.3f, vec3(2.2f, 0.4f, 1.5f), k->roof);
    if (f == NULL) return;
    f->style = (Uint8)style;
    f->color2 = k->wall;
}

/* A bay window on column u of side 0 of mass mi, one storey or two. */
static void front_bay(Building3Spec *s, int mi, float u, const HouseLook *k, int storeys, float width)
{
    const Building3Mass *m = &s->masses[mi];
    Building3Feature *f = b3_add_wall_feature(s, BUILDING3_BAY, mi, BUILDING3_FRONT, u, 0.0f,
                                              vec3(width, m->ground_storey * (float)storeys - 0.05f, 0.72f), k->wall);
    if (f == NULL) return;
    f->style = (Uint8)(k->canted ? 0 : 1);
    f->color2 = k->roof;
}

/* Dormers on the front slope of mass mi, over its columns cols[0..n) that are inside a..b. */
static void dormers(Building3Spec *s, int mi, const float *cols, int n, float a, float b, const HouseLook *k)
{
    for (int i = 0; i < n; i++) {
        if (cols[i] - 0.9f < a || cols[i] + 0.9f > b) continue;
        Building3Feature *f = b3_add_wall_feature(s, BUILDING3_DORMER, mi, BUILDING3_FRONT, cols[i], 0.0f, vec3(1.5f, 1.0f, 0.0f), k->wall);
        if (f != NULL) f->color2 = k->roof;
    }
}

/* A garden's boundary and the paving: a path to u_door (and a drive at du0..du0 + 3 if du0 >= -1e8). */
static void garden(Building3Spec *s, B3Rng *r, const HouseLook *k, const float *paths, int n_paths, float path_to, float drive_u0,
                   float drive_to)
{
    float gaps[16];
    int n = 0;
    for (int i = 0; i < n_paths && n < 7; i++) {
        b3_add_paving(s, paths[i] - 0.6f, paths[i] + 0.6f, 0.0f, path_to, B3_PAVING);
        gaps[2 * n] = paths[i] - 0.65f;
        gaps[2 * n + 1] = paths[i] + 0.65f;
        n++;
    }
    if (drive_u0 > -1.0e8f) {
        b3_add_paving(s, drive_u0, drive_u0 + 3.0f, 0.0f, drive_to, B3_TARMAC);
        gaps[2 * n] = drive_u0;
        gaps[2 * n + 1] = drive_u0 + 3.0f;
        n++;
    }
    const float pick = b3_f01(r);
    const Building3FeatureKind front = pick < 0.35f ? BUILDING3_WALL : (pick < 0.7f ? BUILDING3_HEDGE : BUILDING3_FENCE);
    const float front_h = front == BUILDING3_WALL ? 0.75f : (front == BUILDING3_HEDGE ? 1.1f : 1.0f);
    const Color front_c = front == BUILDING3_WALL ? k->wall : (front == BUILDING3_HEDGE ? B3_HEDGE : k->frame);
    const bool hedges = b3_chance(r, 0.3f);
    b3_add_boundary(s, front, front_h, hedges ? BUILDING3_HEDGE : BUILDING3_FENCE, 1.8f, gaps, n, front_c, hedges ? B3_HEDGE : B3_TIMBER);
}

/* The fitted space for a house: front garden 'front' deep, a back garden behind. */
static bool house_fit(Building3Spec *s, float front, float back, float side, B3Fit *fit)
{
    const float depth = b3_lot_depth(s);
    if (b3_fit(s, front, depth - back, side, fit)) return true;
    return b3_fit(s, b3_minf(front, depth * 0.2f), depth - b3_minf(back, depth * 0.15f), 0.5f, fit);
}

/* The main block of a house: its mass with the look, storeys and roof. */
static int main_block(Building3Spec *s, const HouseLook *k, float u0, float u1, float w0, float w1, int storeys, float overhang)
{
    Building3Mass *m = b3_add_mass(s, u0, u1, w0, w1);
    if (m == NULL) return -1;
    apply_look(m, k);
    b3_set_storeys(m, storeys, k->storey, k->storey);
    b3_set_roof(m, k->roof_kind, k->pitch, overhang, false);
    return s->mass_count - 1;
}

/* A one- or two-storey back extension behind mass mi, at u0..u1, 'deep' long. */
static void back_extension(Building3Spec *s, B3Rng *r, int mi, float u0, float u1, float deep, int storeys, const HouseLook *k)
{
    const float w0 = s->masses[mi].w1;
    Building3Mass *e = b3_add_mass(s, u0, u1, w0, w0 + deep);
    if (e == NULL) return;
    apply_look(e, k);
    e->shared = 1u << BUILDING3_FRONT;   /* against the house's back wall */
    b3_set_storeys(e, storeys, k->storey, k->storey);
    if (storeys == 1 && b3_chance(r, 0.5f)) {
        e->parapet = 0.2f;
        b3_set_roof(e, BUILDING3_ROOF_FLAT, 0.0f, 0.0f, false);
    } else {
        b3_set_roof(e, BUILDING3_ROOF_GABLE, b3_minf(k->pitch, 0.7f), 0.25f, true);
    }
}

void b3_plan_detached(Building3Spec *s, B3Rng *r)
{
    const HouseLook k = house_look(r);
    const float depth = b3_lot_depth(s);
    const float front = b3_minf(b3_range(r, 4.5f, 7.5f), depth * 0.3f), back = b3_minf(b3_range(r, 6.0f, 12.0f), depth * 0.3f);
    B3Fit fit;
    if (!house_fit(s, front, back, 1.0f, &fit)) return;
    const float avail = fit.u1 - fit.u0;
    const bool drive = avail > 11.5f && b3_chance(r, 0.65f), drive_left = b3_chance(r, 0.5f);
    const float room = drive ? avail - 3.4f : avail;
    const float mw = b3_maxf(3.0f, b3_minf(room, b3_range(r, 7.5f, 10.5f)));
    const float md = b3_maxf(3.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 6.5f, 9.0f)));
    const float u0 = drive ? (drive_left ? fit.u1 - mw : fit.u0) : fit.u0 + (avail - mw) * b3_range(r, 0.3f, 0.7f);
    const float w0 = fit.w0;
    const int storeys = b3_chance(r, 0.15f) ? 1 : 2;
    const int mi = main_block(s, &k, u0, u0 + mw, w0, w0 + md, storeys, 0.35f);
    if (mi < 0) return;
    float wing_a = 1.0e9f, wing_b = -1.0e9f;   /* the front the wing covers */
    if (b3_chance(r, 0.4f) && w0 > 4.0f && mw > 7.0f) {   /* an L: a wing with its gable to the street */
        const float ww = b3_minf(b3_range(r, 3.2f, 4.2f), mw * 0.45f), p = b3_minf(b3_range(r, 1.2f, 2.4f), w0 - 3.0f);
        const float wu0 = b3_chance(r, 0.5f) ? u0 : u0 + mw - ww;
        Building3Mass *wing = b3_add_mass(s, wu0, wu0 + ww, w0 - p, w0 + md * 0.55f);
        if (wing != NULL) {
            apply_look(wing, &k);
            b3_set_storeys(wing, storeys, k.storey, k.storey);
            b3_set_roof(wing, BUILDING3_ROOF_GABLE, k.pitch, 0.35f, true);
            wing_a = wu0 - 0.3f;
            wing_b = wu0 + ww + 0.3f;
        }
    }
    if (b3_chance(r, 0.55f) && fit.w1 - (w0 + md) > 3.0f) {
        const float ew = b3_minf(b3_range(r, 3.0f, 5.0f), mw * 0.6f);
        const float eu0 = b3_chance(r, 0.5f) ? u0 + 0.3f : u0 + mw - ew - 0.3f;
        back_extension(s, r, mi, eu0, eu0 + ew, b3_minf(b3_range(r, 2.5f, 4.0f), fit.w1 - (w0 + md)), 1, &k);
    }
    float cols[B3_MAX_COLUMNS], free_cols[B3_MAX_COLUMNS];
    const int nc = b3_wall_columns(&s->masses[mi], BUILDING3_FRONT, cols, B3_MAX_COLUMNS);
    int nf = 0;
    for (int i = 0; i < nc; i++) {
        if (cols[i] < wing_a || cols[i] > wing_b) free_cols[nf++] = cols[i];
    }
    if (nf == 0) return;
    const int door_i = nf >= 3 ? nf / 2 : b3_int(r, nf);
    const float door_u = free_cols[door_i];
    front_door(s, mi, door_u, b3_door(b3_int(r, 8)), &k, b3_chance(r, 0.75f), w0);
    if (b3_chance(r, 0.45f) && nf >= 2) {
        const int bay_i = door_i == 0 ? nf - 1 : 0;
        front_bay(s, mi, free_cols[bay_i], &k, storeys == 2 && b3_chance(r, 0.3f) ? 2 : 1, b3_minf(2.4f, k.bay - 0.2f));
    }
    if ((storeys == 1 || b3_chance(r, 0.25f)) && k.pitch > 0.7f) {
        dormers(s, mi, free_cols, nf, u0 + (k.roof_kind == BUILDING3_ROOF_HIP ? md * 0.5f : 0.6f),
                u0 + mw - (k.roof_kind == BUILDING3_ROOF_HIP ? md * 0.5f : 0.6f), &k);
    }
    if (b3_chance(r, 0.8f)) {
        const float cu = b3_chance(r, 0.5f) ? u0 + 0.7f : u0 + mw - 0.7f;
        b3_add_chimney(s, mi, cu, w0 + md * 0.5f, 0.9f, k.wall, 1 + b3_int(r, 3));
    }
    float back_cols[B3_MAX_COLUMNS];
    const int nb = b3_wall_columns(&s->masses[mi], BUILDING3_BACK, back_cols, B3_MAX_COLUMNS);
    if (nb > 0 && s->mass_count == 1 + (wing_b > wing_a)) {   /* a back door when no extension stands there */
        (void)b3_add_wall_feature(s, BUILDING3_DOOR, mi, BUILDING3_BACK, back_cols[nb - 1], 0.0f, vec3(0.9f, 2.05f, 0.0f), b3_door(b3_int(r, 8)));
    }
    const float drive_u0 = drive ? (drive_left ? fit.u0 : fit.u1 - 3.0f) : -1.0e9f;
    garden(s, r, &k, &door_u, 1, w0 - (k.porch == 1 ? 1.4f : 0.0f), drive_u0, w0 + md * 0.6f);
}

void b3_plan_semi(Building3Spec *s, B3Rng *r)
{
    const HouseLook k = house_look(r);
    const float depth = b3_lot_depth(s);
    const float front = b3_minf(b3_range(r, 4.0f, 6.5f), depth * 0.3f), back = b3_minf(b3_range(r, 6.0f, 10.0f), depth * 0.3f);
    B3Fit fit;
    if (!house_fit(s, front, back, 1.0f, &fit)) return;
    const float avail = fit.u1 - fit.u0;
    const float uw = b3_maxf(3.0f, b3_minf(avail * 0.5f, b3_range(r, 5.5f, 7.2f)));
    const float u0 = fit.u0 + (avail - 2.0f * uw) * 0.5f, w0 = fit.w0;
    const float md = b3_maxf(3.0f, b3_minf(fit.w1 - w0, b3_range(r, 7.0f, 9.0f)));
    const int mi = main_block(s, &k, u0, u0 + 2.0f * uw, w0, w0 + md, 2, 0.35f);
    if (mi < 0) return;
    s->masses[mi].units = 2;
    float cols[B3_MAX_COLUMNS];
    const int nc = b3_wall_columns(&s->masses[mi], BUILDING3_FRONT, cols, B3_MAX_COLUMNS);
    if (nc < 2) return;
    const bool by_party = b3_chance(r, 0.6f);   /* the doors side by side at the middle, or at the outer ends */
    const float doors[2] = { by_party ? cols[nc / 2 - 1] : cols[0], by_party ? cols[nc / 2] : cols[nc - 1] };
    const bool porches = b3_chance(r, 0.7f), bays = b3_chance(r, 0.5f) && nc >= 4;
    const Color door0 = b3_door(b3_int(r, 8)), door1 = b3_door(b3_int(r, 8));
    front_door(s, mi, doors[0], door0, &k, porches, w0);
    front_door(s, mi, doors[1], door1, &k, porches, w0);
    if (bays) {
        front_bay(s, mi, by_party ? cols[0] : cols[nc / 2 - 1], &k, 1, b3_minf(2.3f, k.bay - 0.2f));
        front_bay(s, mi, by_party ? cols[nc - 1] : cols[nc / 2], &k, 1, b3_minf(2.3f, k.bay - 0.2f));
    }
    b3_add_chimney(s, mi, u0 + uw, w0 + md * 0.5f, 0.9f, k.wall, 4);   /* on the party wall */
    if (b3_chance(r, 0.5f) && fit.w1 - (w0 + md) > 3.0f) {   /* mirrored extensions, side by side at the party wall */
        const float ew = b3_minf(3.2f, uw * 0.55f), ed = b3_minf(3.5f, fit.w1 - (w0 + md));
        back_extension(s, r, mi, u0 + uw - ew, u0 + uw, ed, 1, &k);
        back_extension(s, r, mi, u0 + uw, u0 + uw + ew, ed, 1, &k);
        const int n = s->mass_count;
        if (n >= 3) {   /* the two share the wall between them */
            s->masses[n - 2].shared |= 1u << BUILDING3_RIGHT;
            s->masses[n - 1].shared |= 1u << BUILDING3_LEFT;
            s->masses[n - 1].roof = s->masses[n - 2].roof;
            s->masses[n - 1].ridge = s->masses[n - 2].ridge;
            s->masses[n - 1].parapet = s->masses[n - 2].parapet;
            s->masses[n - 1].overhang = s->masses[n - 2].overhang;
        }
    }
    garden(s, r, &k, doors, 2, w0 - (k.porch == 1 ? 1.4f : 0.0f), -1.0e9f, 0.0f);
}

/* A terrace's outriggers: a narrow back wing per house, in mirrored pairs
 * that share a wall, a storey lower than the row. */
static void outriggers(Building3Spec *s, B3Rng *r, int mi, int n, float uw, const HouseLook *k)
{
    const Building3Mass row = s->masses[mi];   /* a copy: adding masses may not move it, but the copy is plain */
    const float deep = b3_minf(b3_range(r, 3.0f, 5.0f), b3_lot_depth(s) - row.w1 - 2.5f);
    if (deep < 2.0f) return;
    const float ow = b3_minf(3.2f, uw * 0.48f);
    const int storeys = SDL_max(1, row.storeys - 1);
    for (int i = 0; i < n; i++) {
        const bool right = (i % 2) == 0;   /* houses 0 and 1 put theirs side by side at the wall between them */
        const float hu0 = row.u0 + uw * (float)i, hu1 = hu0 + uw;
        const float a = right ? hu1 - ow : hu0, b = right ? hu1 : hu0 + ow;
        Building3Mass *e = b3_add_mass(s, a, b, row.w1, row.w1 + deep);
        if (e == NULL) return;
        apply_look(e, k);
        e->shared = (Uint8)((1u << BUILDING3_FRONT) | (i + 1 < n && right ? 1u << BUILDING3_RIGHT : 0u) | (!right ? 1u << BUILDING3_LEFT : 0u));
        b3_set_storeys(e, storeys, k->storey, k->storey);
        b3_set_roof(e, BUILDING3_ROOF_GABLE, 0.55f, 0.25f, true);
    }
}

void b3_plan_terrace(Building3Spec *s, B3Rng *r)
{
    HouseLook k = house_look(r);
    k.roof_kind = BUILDING3_ROOF_GABLE;
    if (k.porch == 1) k.porch = 0;   /* a terrace's porches are hoods */
    const bool bays = b3_chance(r, 0.45f);
    const float depth = b3_lot_depth(s);
    const float front = bays ? b3_minf(b3_range(r, 1.8f, 3.2f), depth * 0.2f) : b3_range(r, 0.3f, 1.2f);
    B3Fit fit;
    if (!b3_fit(s, front, depth - b3_minf(6.0f, depth * 0.3f), 0.35f, &fit)) return;
    const float avail = fit.u1 - fit.u0;
    const int n = b3_clampi((int)(avail / b3_range(r, 4.6f, 5.8f)), 1, 8);
    const float uw = b3_minf(avail / (float)n, 6.5f);   /* a row of up to 8 narrow houses; a wider lot keeps a garden at its end */
    fit.u1 = fit.u0 + uw * (float)n;
    const float md = b3_maxf(3.0f, b3_minf(fit.w1 - fit.w0, b3_range(r, 7.5f, 9.5f)));
    const int storeys = b3_chance(r, 0.25f) ? 3 : 2;
    k.storey = b3_range(r, 2.75f, 3.05f);
    const int mi = main_block(s, &k, fit.u0, fit.u1, fit.w0, fit.w0 + md, storeys, front > 0.6f ? 0.3f : 0.2f);
    if (mi < 0) return;
    Building3Mass *m = &s->masses[mi];
    m->units = (Uint8)n;
    m->bay = b3_maxf(k.win_w + 0.9f, uw * 0.5f);   /* two bays a house: the door and a window, two windows above */
    float cols[B3_MAX_COLUMNS];
    const int nc = b3_wall_columns(m, BUILDING3_FRONT, cols, B3_MAX_COLUMNS);
    const int per = nc / n;
    float paths[8];
    for (int i = 0; i < n && per >= 1; i++) {
        const bool left = (i % 2) == 1;   /* doors in pairs at the walls between houses */
        const float door_u = cols[i * per + (left ? 0 : per - 1)];
        paths[i] = door_u;
        front_door(s, mi, door_u, b3_door(b3_int(r, 8)), &k, front > 1.0f, front);
        if (bays && per >= 2) front_bay(s, mi, cols[i * per + (left ? per - 1 : 0)], &k, 1, b3_minf(2.2f, uw * 0.45f));
        if (i > 0) b3_add_chimney(s, mi, fit.u0 + uw * (float)i, fit.w0 + md * 0.5f, 0.8f, k.wall, 4);
    }
    if (b3_chance(r, 0.7f)) outriggers(s, r, mi, n, uw, &k);
    if (front > 0.9f && per >= 1) {   /* paths only to doors: with fewer columns than houses there are none */
        for (int i = 0; i < n; i++) b3_add_paving(s, paths[i] - 0.55f, paths[i] + 0.55f, 0.0f, fit.w0, B3_PAVING);
        float gaps[16];
        for (int i = 0; i < n; i++) {
            gaps[2 * i] = paths[i] - 0.6f;
            gaps[2 * i + 1] = paths[i] + 0.6f;
        }
        b3_add_boundary(s, BUILDING3_WALL, 0.7f, BUILDING3_WALL, 1.8f, gaps, n, k.wall, k.wall);
    } else {
        b3_add_boundary(s, BUILDING3_FEATURE_KIND_COUNT, 0.0f, BUILDING3_WALL, 1.8f, NULL, 0, k.wall, k.wall);
    }
}
