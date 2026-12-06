/* =============================================================================
 * render3d/building3d_plan.c: planning a building on its lot (the frame,
 * the fitted footprint, the helpers every use's rules share), its bounds
 * and heights
 *
 * The rules for each use are in building3d_homes.c, building3d_town.c and
 * building3d_works.c; they all start from what is made here: the spec's
 * FRAME (an origin on the frontage, u along it, w back from it, turned as
 * x and z so a cross product in the frame is one in the world) and the lot
 * written in that frame. Pure: whole-number randomness (B3Rng) and the four
 * arithmetic operations and square roots, which IEEE floats give the same
 * on every machine.
 * ============================================================================= */
#include "render3d/building3d.h"
#include "render3d/building3d_internal.h"

#include <SDL3/SDL.h>

/* ---- Palettes ------------------------------------------------------------------ */
/* 'static const' tables: they live for the whole run; sizeof table / sizeof
 * one entry is how many entries (an array, not a pointer, so sizeof sees all). */

static const Color BRICKS[] = {
    { 0.50f, 0.22f, 0.16f, 1 }, { 0.58f, 0.30f, 0.21f, 1 }, { 0.42f, 0.21f, 0.16f, 1 }, { 0.64f, 0.40f, 0.28f, 1 },
    { 0.72f, 0.60f, 0.44f, 1 }, { 0.40f, 0.27f, 0.20f, 1 }, { 0.55f, 0.26f, 0.22f, 1 },
};
static const Color RENDERS[] = {
    { 0.86f, 0.82f, 0.70f, 1 }, { 0.90f, 0.89f, 0.85f, 1 }, { 0.88f, 0.81f, 0.60f, 1 }, { 0.76f, 0.76f, 0.73f, 1 },
    { 0.86f, 0.72f, 0.66f, 1 }, { 0.80f, 0.84f, 0.80f, 1 },
};
static const Color STONES[] = {
    { 0.70f, 0.66f, 0.56f, 1 }, { 0.60f, 0.58f, 0.54f, 1 }, { 0.76f, 0.70f, 0.58f, 1 },
};
static const Color ROOFS[] = {
    { 0.20f, 0.22f, 0.25f, 1 }, { 0.16f, 0.16f, 0.18f, 1 }, { 0.52f, 0.21f, 0.14f, 1 }, { 0.40f, 0.24f, 0.17f, 1 },
    { 0.28f, 0.29f, 0.31f, 1 }, { 0.58f, 0.30f, 0.20f, 1 },
};
static const Color CLADDINGS[] = {
    { 0.62f, 0.65f, 0.68f, 1 }, { 0.28f, 0.40f, 0.54f, 1 }, { 0.34f, 0.48f, 0.40f, 1 }, { 0.84f, 0.85f, 0.85f, 1 },
    { 0.30f, 0.32f, 0.35f, 1 }, { 0.70f, 0.66f, 0.58f, 1 },
};
static const Color TRIMS[] = {
    { 0.92f, 0.92f, 0.89f, 1 }, { 0.86f, 0.82f, 0.72f, 1 }, { 0.09f, 0.09f, 0.10f, 1 }, { 0.12f, 0.24f, 0.16f, 1 },
};
static const Color DOORS[] = {
    { 0.52f, 0.07f, 0.07f, 1 }, { 0.09f, 0.18f, 0.42f, 1 }, { 0.08f, 0.28f, 0.18f, 1 }, { 0.07f, 0.07f, 0.08f, 1 },
    { 0.78f, 0.62f, 0.14f, 1 }, { 0.42f, 0.28f, 0.16f, 1 }, { 0.90f, 0.90f, 0.88f, 1 }, { 0.36f, 0.50f, 0.56f, 1 },
};
static const Color SIGNS[] = {
    { 0.08f, 0.20f, 0.42f, 1 }, { 0.50f, 0.06f, 0.08f, 1 }, { 0.06f, 0.30f, 0.20f, 1 }, { 0.10f, 0.10f, 0.11f, 1 },
    { 0.80f, 0.55f, 0.08f, 1 }, { 0.42f, 0.10f, 0.40f, 1 }, { 0.85f, 0.85f, 0.82f, 1 },
};
static const Color FRAMES[] = {
    { 0.92f, 0.92f, 0.90f, 1 }, { 0.14f, 0.14f, 0.15f, 1 }, { 0.42f, 0.30f, 0.20f, 1 }, { 0.55f, 0.57f, 0.60f, 1 },
};

const Color B3_PAVING   = { 0.62f, 0.60f, 0.56f, 1 };
const Color B3_CONCRETE = { 0.66f, 0.65f, 0.62f, 1 };
const Color B3_TARMAC   = { 0.22f, 0.22f, 0.23f, 1 };
const Color B3_TIMBER   = { 0.42f, 0.31f, 0.20f, 1 };
const Color B3_HEDGE    = { 0.16f, 0.32f, 0.12f, 1 };
const Color B3_MESH     = { 0.16f, 0.30f, 0.20f, 1 };
const Color B3_GLASS    = { 0.10f, 0.13f, 0.17f, 1 };
const Color B3_GLASS_LIT = { 0.24f, 0.21f, 0.16f, 1 };   /* dim by day; its glow (about 4) lights it by night */

/* Entry i of a table of 'n', wrapped (i may be any int). */
static Color pick(const Color *table, int n, int i)
{
    const int k = ((i % n) + n) % n;
    return table[k];
}

#define PICK(table, i) pick((table), (int)(sizeof(table) / sizeof((table)[0])), (i))
Color b3_brick(int i)       { return PICK(BRICKS, i); }
Color b3_render(int i)      { return PICK(RENDERS, i); }
Color b3_stone(int i)       { return PICK(STONES, i); }
Color b3_roof_tile(int i)   { return PICK(ROOFS, i); }
Color b3_cladding(int i)    { return PICK(CLADDINGS, i); }
Color b3_trim(int i)        { return PICK(TRIMS, i); }
Color b3_door(int i)        { return PICK(DOORS, i); }
Color b3_sign(int i)        { return PICK(SIGNS, i); }
Color b3_glass_frame(int i) { return PICK(FRAMES, i); }
#undef PICK

/* ---- The frame -------------------------------------------------------------------- */

/* Sets the spec's frame from the lot's frontage and writes the lot in it.
 * False for a lot with too few corners or a frontage of no length. */
static bool make_frame(const Building3Lot *lot, Building3Spec *s)
{
    const int n = lot->corner_count;
    if (n < 3 || n > BUILDING3_LOT_MAX_CORNERS) return false;
    const int f = ((lot->front_edge % n) + n) % n;
    const Building3Corner a = lot->corners[f], b = lot->corners[(f + 1) % n];
    const float dx = b.x - a.x, dz = b.z - a.z, len = SDL_sqrtf(dx * dx + dz * dz);
    if (!(len > 0.01f)) return false;
    float cx = 0.0f, cz = 0.0f;   /* the corners' mean: inside a convex lot */
    for (int i = 0; i < n; i++) {
        cx += lot->corners[i].x;
        cz += lot->corners[i].z;
    }
    cx /= (float)n;
    cz /= (float)n;
    s->origin_x = a.x;
    s->origin_z = a.z;
    s->ux = dx / len;
    s->uz = dz / len;
    /* w = (-uz, ux) keeps (u, y, w) turned as (x, y, z); if that points out of
     * the lot, walk the frontage the other way (from its other end). */
    if ((cx - a.x) * -s->uz + (cz - a.z) * s->ux < 0.0f) {
        s->origin_x = b.x;
        s->origin_z = b.z;
        s->ux = -s->ux;
        s->uz = -s->uz;
    }
    s->wx = -s->uz;
    s->wz = s->ux;
    s->ground = lot->ground;
    s->lot_count = n;
    for (int i = 0; i < n; i++) {
        const float px = lot->corners[i].x - s->origin_x, pz = lot->corners[i].z - s->origin_z;
        s->lot_u[i] = px * s->ux + pz * s->uz;
        s->lot_w[i] = px * s->wx + pz * s->wz;
    }
    return true;
}

float b3_lot_depth(const Building3Spec *s)
{
    float d = 0.0f;
    for (int i = 0; i < s->lot_count; i++) d = SDL_max(d, s->lot_w[i]);
    return d;
}

/* Where the line at depth 'w' crosses the lot: the least and greatest u
 * (out). False when it misses. */
static bool cross_section(const Building3Spec *s, float w, float *lo, float *hi)
{
    bool hit = false;
    for (int i = 0; i < s->lot_count; i++) {
        const int j = (i + 1) % s->lot_count;
        const float pw = s->lot_w[i], qw = s->lot_w[j];
        if ((pw - w) * (qw - w) > 0.0f || pw == qw) continue;
        const float u = s->lot_u[i] + (w - pw) * (s->lot_u[j] - s->lot_u[i]) / (qw - pw);
        *lo = hit ? SDL_min(*lo, u) : u;
        *hi = hit ? SDL_max(*hi, u) : u;
        hit = true;
    }
    return hit;
}

bool b3_fit(const Building3Spec *s, float w0, float w1, float margin, B3Fit *out)
{
    enum { SAMPLES = 9 };
    out->w0 = w0;
    out->w1 = w1;
    out->u0 = -1.0e9f;
    out->u1 = 1.0e9f;
    for (int k = 0; k < SAMPLES; k++) {
        float lo = 0.0f, hi = 0.0f;
        const float w = w0 + (w1 - w0) * (float)k / (float)(SAMPLES - 1);
        if (!cross_section(s, w, &lo, &hi)) {
            out->u1 = out->u0;
            return false;
        }
        out->u0 = SDL_max(out->u0, lo + margin);
        out->u1 = SDL_min(out->u1, hi - margin);
    }
    return out->u1 > out->u0 && w1 > w0;
}

/* ---- Adding masses and features --------------------------------------------------- */

Building3Mass *b3_add_mass(Building3Spec *s, float u0, float u1, float w0, float w1)
{
    if (s->mass_count >= BUILDING3_MAX_MASSES) return NULL;
    Building3Mass *m = &s->masses[s->mass_count++];
    SDL_memset(m, 0, sizeof *m);   /* sizeof *m: one mass, whatever its fields */
    m->u0 = SDL_min(u0, u1);
    m->u1 = SDL_max(u0, u1);
    m->w0 = SDL_min(w0, w1);
    m->w1 = SDL_max(w0, w1);
    m->units = 1;
    m->window_w = 1.0f;
    m->window_h = 1.3f;
    m->sill = 0.9f;
    m->bay = 2.6f;
    return m;
}

void b3_set_storeys(Building3Mass *m, int storeys, float ground_storey, float storey)
{
    m->storeys = SDL_max(1, storeys);
    m->ground_storey = ground_storey;
    m->storey = storey;
    m->eaves = m->base + ground_storey + (float)(m->storeys - 1) * storey + 0.3f;   /* + the roof's structure */
    m->ridge = SDL_max(m->ridge, m->eaves);
}

void b3_set_roof(Building3Mass *m, Building3Roof roof, float pitch, float overhang, bool ridge_along_w)
{
    const float du = m->u1 - m->u0, dw = m->w1 - m->w0;
    if (roof == BUILDING3_ROOF_HIP) ridge_along_w = dw > du;   /* a hip's ridge runs along the longer side */
    m->roof = (Uint8)roof;
    m->pitch = pitch;
    m->overhang = roof == BUILDING3_ROOF_FLAT ? 0.0f : overhang;
    m->ridge_along_w = ridge_along_w;
    const float half = (ridge_along_w ? du : dw) * 0.5f;
    switch (roof) {
    case BUILDING3_ROOF_GABLE:
    case BUILDING3_ROOF_HIP:
    case BUILDING3_ROOF_PORTAL:   m->ridge = m->eaves + half * pitch; break;
    case BUILDING3_ROOF_MANSARD:  m->ridge = m->eaves + SDL_min(2.6f, half * 2.4f); break;
    case BUILDING3_ROOF_SAWTOOTH: {
        const int teeth = SDL_max(1, (int)(half * 2.0f / 7.0f + 0.5f));
        m->ridge = m->eaves + (half * 2.0f / (float)teeth) * pitch;
        break;
    }
    default:                      m->ridge = m->eaves; break;
    }
}

Building3Feature *b3_add_feature(Building3Spec *s, Building3FeatureKind kind)
{
    if (s->feature_count >= BUILDING3_MAX_FEATURES) return NULL;
    Building3Feature *f = &s->features[s->feature_count++];
    SDL_memset(f, 0, sizeof *f);
    f->kind = (Uint8)kind;
    return f;
}

Building3Feature *b3_add_wall_feature(Building3Spec *s, Building3FeatureKind kind, int mass, int side, float at,
                                      float y, Vec3 size, Color color)
{
    Building3Feature *f = b3_add_feature(s, kind);
    if (f == NULL) return NULL;
    f->mass = (Uint8)mass;
    f->side = (Uint8)side;
    f->at = at;
    f->y = y;
    f->size = size;
    f->color = color;
    f->color2 = color;
    return f;
}

void b3_add_paving(Building3Spec *s, float u0, float u1, float w0, float w1, Color color)
{
    if (u1 - u0 < 0.2f || w1 - w0 < 0.2f) return;
    Building3Feature *f = b3_add_feature(s, BUILDING3_PAVING);
    if (f == NULL) return;
    f->u = (u0 + u1) * 0.5f;
    f->w = (w0 + w1) * 0.5f;
    f->size = vec3((u1 - u0) * 0.5f, 0.0f, (w1 - w0) * 0.5f);
    f->y = 0.03f;
    f->color = color;
}

/* Adds a boundary of 'kind' along edge i of the lot from fraction t0 to t1. */
static void add_edge(Building3Spec *s, Building3FeatureKind kind, int i, float t0, float t1, float h, Color c)
{
    if (t1 - t0 < 0.01f) return;
    Building3Feature *f = b3_add_feature(s, kind);
    if (f == NULL) return;
    f->side = (Uint8)i;
    f->at = t0;
    f->size = vec3(0.0f, h, t1);
    f->color = c;
    f->color2 = c;
}

void b3_add_boundary(Building3Spec *s, Building3FeatureKind front_kind, float front_h, Building3FeatureKind kind, float h,
                     const float *gaps, int gap_count, Color front_color, Color color)
{
    for (int i = 0; i < s->lot_count; i++) {
        if (s->shared_edges & (1u << i)) continue;   /* the neighbour's fence stands there */
        if (i != s->front_index) {
            add_edge(s, kind, i, 0.0f, 1.0f, h, color);
            continue;
        }
        if (front_kind >= BUILDING3_FEATURE_KIND_COUNT) continue;   /* an open frontage */
        /* The frontage, cut round the gaps (gates, paths, drives): each gap's
         * u range as fractions along the edge, sorted, then the pieces between. */
        const float ua = s->lot_u[i], ub = s->lot_u[(i + 1) % s->lot_count];
        float t0s[8], t1s[8];
        const int n = SDL_min(gap_count, 8);
        for (int g = 0; g < n; g++) {
            const float ta = (gaps[2 * g] - ua) / (ub - ua), tb = (gaps[2 * g + 1] - ua) / (ub - ua);
            t0s[g] = SDL_min(ta, tb);
            t1s[g] = SDL_max(ta, tb);
        }
        for (int a = 0; a < n; a++) {   /* a few gaps: a plain insertion sort */
            for (int b = a + 1; b < n; b++) {
                if (t0s[b] < t0s[a]) {
                    const float x0 = t0s[a], x1 = t1s[a];
                    t0s[a] = t0s[b]; t1s[a] = t1s[b];
                    t0s[b] = x0; t1s[b] = x1;
                }
            }
        }
        float t = 0.0f;
        for (int g = 0; g < n; g++) {
            add_edge(s, front_kind, i, t, t0s[g], front_h, front_color);
            t = SDL_max(t, t1s[g]);
        }
        add_edge(s, front_kind, i, t, 1.0f, front_h, front_color);
    }
}

void b3_add_chimney(Building3Spec *s, int mi, float u, float w, float above, Color color, int pots)
{
    const Building3Mass *m = &s->masses[mi];
    Building3Feature *f = b3_add_feature(s, BUILDING3_CHIMNEY);
    if (f == NULL) return;
    f->mass = (Uint8)mi;
    f->u = u;
    f->w = w;
    f->y = m->eaves - 0.6f;   /* from inside the roof */
    f->size = vec3(0.62f + 0.3f * (float)(pots > 2), b3_roof_height_at(m, u, w) + above, 0.62f);
    f->style = (Uint8)pots;
    f->color = color;
    f->color2 = (Color){ 0.62f, 0.32f, 0.22f, 1 };   /* clay pots */
}

/* ---- The plan --------------------------------------------------------------------- */

Building3Lot building3_lot_rect(float x0, float z0, float width, float depth, float ground, Building3Use use, Uint64 seed)
{
    Building3Lot lot;
    SDL_memset(&lot, 0, sizeof lot);
    lot.corners[0] = (Building3Corner){ x0, z0 };
    lot.corners[1] = (Building3Corner){ x0 + width, z0 };
    lot.corners[2] = (Building3Corner){ x0 + width, z0 + depth };
    lot.corners[3] = (Building3Corner){ x0, z0 + depth };
    lot.corner_count = 4;
    lot.front_edge = 0;
    lot.ground = ground;
    lot.use = use;
    lot.seed = seed;
    return lot;
}

void building3_plan(const Building3Lot *lot, Building3Spec *out)
{
    SDL_memset(out, 0, sizeof *out);   /* every byte, padding too: two plans of one lot compare equal */
    out->use = lot->use;
    out->seed = lot->seed;
    if (!make_frame(lot, out)) return;
    out->front_index = ((lot->front_edge % lot->corner_count) + lot->corner_count) % lot->corner_count;
    out->shared_edges = lot->shared_edges;
    B3Rng r = b3_rng(lot->seed, 0x6B1D0000u + (Uint32)lot->use);
    switch (lot->use) {
    case BUILDING3_DETACHED:   b3_plan_detached(out, &r); break;
    case BUILDING3_SEMI:       b3_plan_semi(out, &r); break;
    case BUILDING3_TERRACE:    b3_plan_terrace(out, &r); break;
    case BUILDING3_APARTMENTS: b3_plan_apartments(out, &r); break;
    case BUILDING3_SHOP:       b3_plan_shop(out, &r); break;
    case BUILDING3_OFFICE:     b3_plan_office(out, &r); break;
    case BUILDING3_CIVIC:      b3_plan_civic(out, &r, lot->civic); break;
    case BUILDING3_WORKSHOP:   b3_plan_workshop(out, &r); break;
    case BUILDING3_WAREHOUSE:  b3_plan_warehouse(out, &r); break;
    case BUILDING3_HEAVY:      b3_plan_heavy(out, &r); break;
    default:                   break;
    }
}

/* ---- Bounds and heights ------------------------------------------------------------ */

/* Grows the local box (lo, hi) to hold (u, y, w). */
static void grow(Vec3 *lo, Vec3 *hi, float u, float y, float w)
{
    lo->x = SDL_min(lo->x, u); hi->x = SDL_max(hi->x, u);
    lo->y = SDL_min(lo->y, y); hi->y = SDL_max(hi->y, y);
    lo->z = SDL_min(lo->z, w); hi->z = SDL_max(hi->z, w);
}

/* Grows the local box to hold feature 'f' (generously: a box round it). */
static void grow_feature(const Building3Spec *s, const Building3Feature *f, Vec3 *lo, Vec3 *hi)
{
    const Vec3 z = f->size;
    switch (f->kind) {
    case BUILDING3_FENCE: case BUILDING3_WALL: case BUILDING3_HEDGE: {
        const int j = (f->side + 1) % s->lot_count;
        grow(lo, hi, s->lot_u[f->side], z.y + 0.2f, s->lot_w[f->side]);
        grow(lo, hi, s->lot_u[j], 0.0f, s->lot_w[j]);
        return;
    }
    case BUILDING3_PAVING: case BUILDING3_PLANT:
        grow(lo, hi, f->u - z.x, f->y, f->w - z.z);
        grow(lo, hi, f->u + z.x, f->y + z.y + 0.1f, f->w + z.z);
        return;
    case BUILDING3_CHIMNEY:
        grow(lo, hi, f->u - z.x, f->y, f->w - z.z);
        grow(lo, hi, f->u + z.x, z.y + 0.6f, f->w + z.z);
        return;
    case BUILDING3_WATER_TANK: case BUILDING3_STACK: case BUILDING3_TANK: case BUILDING3_SILO: {
        const float r = SDL_max(z.x, z.z) + 0.3f;
        grow(lo, hi, f->u - r, f->y, f->w - r);
        grow(lo, hi, f->u + r, f->y + z.y + r, f->w + r);
        return;
    }
    default: break;
    }
    /* On a wall: the width either side, out by its depth and a little more. */
    const B3Side sd = b3_side(&s->masses[f->mass], f->side);
    const float a0 = f->at - z.x * 0.5f - 0.4f, a1 = f->at + z.x * 0.5f + 0.4f;
    const float top = f->y + z.y * 1.6f + 0.6f;
    for (int k = 0; k < 4; k++) {
        const Vec3 p = b3_side_pt(&sd, (k & 1) ? a1 : a0, 0.0f, (k & 2) ? z.z + 0.4f : -0.2f);
        grow(lo, hi, p.x, f->y, p.z);
        grow(lo, hi, p.x, top, p.z);
    }
}

void building3_bounds(const Building3Spec *spec, Vec3 *lo, Vec3 *hi)
{
    Vec3 a = vec3(1.0e9f, 0.0f, 1.0e9f), b = vec3(-1.0e9f, 0.0f, -1.0e9f);
    for (int i = 0; i < spec->mass_count; i++) {
        const Building3Mass *m = &spec->masses[i];
        const float o = SDL_max(m->overhang, 0.3f) + 0.05f;   /* fins, sills and frames stand out of the walls */
        grow(&a, &b, m->u0 - o, m->base, m->w0 - o);
        grow(&a, &b, m->u1 + o, SDL_max(m->ridge, b3_wall_top(m)) + 0.1f, m->w1 + o);
    }
    for (int i = 0; i < spec->feature_count; i++) grow_feature(spec, &spec->features[i], &a, &b);
    if (a.x > b.x) a = b = vec3(0.0f, 0.0f, 0.0f);   /* nothing planned: a point at the origin */
    *lo = vec3(1.0e9f, spec->ground + a.y, 1.0e9f);
    *hi = vec3(-1.0e9f, spec->ground + b.y, -1.0e9f);
    for (int k = 0; k < 4; k++) {   /* the four corners of the local box, in the world */
        const float u = (k & 1) ? b.x : a.x, w = (k & 2) ? b.z : a.z;
        const float x = spec->origin_x + spec->ux * u + spec->wx * w, z = spec->origin_z + spec->uz * u + spec->wz * w;
        lo->x = SDL_min(lo->x, x); hi->x = SDL_max(hi->x, x);
        lo->z = SDL_min(lo->z, z); hi->z = SDL_max(hi->z, z);
    }
}

float building3_eaves_height(const Building3Spec *spec)
{
    return spec->ground + (spec->mass_count > 0 ? spec->masses[0].eaves : 0.0f);
}

float building3_ridge_height(const Building3Spec *spec)
{
    float top = 0.0f;
    for (int i = 0; i < spec->mass_count; i++) {
        top = SDL_max(top, SDL_max(spec->masses[i].ridge, b3_wall_top(&spec->masses[i])));
    }
    return spec->ground + top;
}

bool building3_has_feature(const Building3Spec *spec, Building3FeatureKind kind)
{
    for (int i = 0; i < spec->feature_count; i++) {
        if (spec->features[i].kind == (Uint8)kind) return true;
    }
    return false;
}

const char *building3_use_name(Building3Use use)
{
    static const char *const NAMES[BUILDING3_USE_COUNT] = {
        "DETACHED HOUSE", "SEMI-DETACHED PAIR", "TERRACED ROW", "APARTMENT BLOCK", "SHOPS WITH FLATS",
        "OFFICE BLOCK", "CIVIC BUILDING", "WORKSHOP", "WAREHOUSE", "HEAVY INDUSTRY",
    };
    return (use >= 0 && use < BUILDING3_USE_COUNT) ? NAMES[use] : "BUILDING";
}
