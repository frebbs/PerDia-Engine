/* =============================================================================
 * systems/cityplan_lots.c: the town plan's lots, laid along its streets
 *
 * Every lot is laid along one SIDE of one road: its front edge on the line
 * where the pavement ends, its depth straight back from it. A side is
 * walked from one end to the other, a lot at a time, each in the use its
 * place calls for (pick_use); a lot that would overlap a road (with its
 * pavements) or another lot, leave the town, stand on water or on too
 * steep a slope is tried shallower, then a little farther along.
 *
 * The order is the town's: the market place (the SQUARE lot inside the
 * ring of streets round it), the church and the hall facing it, then the
 * SPECIALS spread through the town (schools, parks, allotments, car parks,
 * each kept a distance from the last of its kind), then every other street
 * side, the nearest the centre first, until the target number of
 * buildings is reached.
 *
 * What a lot is FOR follows where it is: shops along the high street and
 * round the square, built to the pavement; offices and apartments near
 * the core and along main roads; terraces close in, semi-detached pairs
 * further out, detached houses with deep front gardens at the edge; and
 * workshops, warehouses and works in the industrial district. Each side
 * of a street has a CHARACTER (a hash of the street and side), so a street
 * is a row of one kind of house, as real streets are, and it changes only
 * as the street runs out of one zone into the next. Terraces come in rows
 * of four to ten with an alley between rows.
 * ============================================================================= */

#include "systems/cityplan_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"
#include "core/sort.h"

/* A use's lot: frontage and depth (metres), the building's setback from
 * the front edge, its storeys, and whether it shares side walls. */
typedef struct UseRule {
    float front_lo, front_hi;
    float depth_lo, depth_hi;
    float set_lo, set_hi;
    int   storeys_lo, storeys_hi;   /* 0: no building */
    bool  attached;
} UseRule;

static const UseRule USES[CITYPLAN_USE_COUNT] = {
    [CITYPLAN_USE_DETACHED]       = { 12.0f, 20.0f, 28.0f, 45.0f, 6.0f, 10.0f, 1, 2, false },
    [CITYPLAN_USE_SEMI]           = { 7.0f, 9.5f, 25.0f, 40.0f, 4.0f, 7.0f, 2, 2, true },
    [CITYPLAN_USE_TERRACE]        = { 4.5f, 6.0f, 15.0f, 30.0f, 0.0f, 3.0f, 2, 3, true },
    [CITYPLAN_USE_APARTMENTS]     = { 20.0f, 40.0f, 20.0f, 32.0f, 2.0f, 6.0f, 3, 7, false },
    [CITYPLAN_USE_SHOP]           = { 5.0f, 8.0f, 15.0f, 30.0f, 0.0f, 0.0f, 2, 4, true },
    [CITYPLAN_USE_OFFICE]         = { 15.0f, 35.0f, 18.0f, 30.0f, 0.0f, 4.0f, 3, 9, false },
    [CITYPLAN_USE_CHURCH]         = { 18.0f, 30.0f, 30.0f, 50.0f, 5.0f, 10.0f, 2, 2, false },
    [CITYPLAN_USE_HALL]           = { 20.0f, 32.0f, 20.0f, 35.0f, 2.0f, 5.0f, 2, 3, false },
    [CITYPLAN_USE_SCHOOL]         = { 55.0f, 90.0f, 50.0f, 80.0f, 8.0f, 15.0f, 2, 3, false },
    [CITYPLAN_USE_LIGHT_INDUSTRY] = { 20.0f, 40.0f, 30.0f, 50.0f, 4.0f, 8.0f, 1, 2, false },
    [CITYPLAN_USE_WAREHOUSE]      = { 30.0f, 80.0f, 40.0f, 80.0f, 6.0f, 12.0f, 1, 1, false },
    [CITYPLAN_USE_HEAVY_INDUSTRY] = { 60.0f, 110.0f, 60.0f, 110.0f, 10.0f, 15.0f, 1, 3, false },
    [CITYPLAN_USE_PARK]           = { 40.0f, 90.0f, 40.0f, 90.0f, 0.0f, 0.0f, 0, 0, false },
    [CITYPLAN_USE_SQUARE]         = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, false },
    [CITYPLAN_USE_CAR_PARK]       = { 25.0f, 45.0f, 25.0f, 45.0f, 0.0f, 0.0f, 0, 0, false },
    [CITYPLAN_USE_ALLOTMENT]      = { 30.0f, 60.0f, 40.0f, 70.0f, 0.0f, 0.0f, 0, 0, false },
};

/* The rules' numbers, metres. */
static const float GAP       = 0.05f;   /* lots stand this far off the pavement, and may touch each other */
static const float STEP_ON   = 1.5f;    /* a lot that does not fit is tried this much farther along */
static const float ALLEY     = 1.2f;    /* between two rows of terraces */
static const float SHALLOWER = 0.8f;    /* a lot that does not fit is tried this much shallower ... */
static const float MIN_DEPTH = 1.0f;    /* ... down to this share of its use's least depth */
static const float FILL_SHARE = 0.5f;   /* the share of a street's length lots fill, for the estimate */

/* One side of one road, as the lots see it: along u from 'start', the
 * lots' side to the left (n), their front edge 'off' from the centre line. */
typedef struct SideFrame {
    Vec2  start, u, n;
    float len, off;
    int   road, side;
} SideFrame;

/* The frame of side 'side' of road r; false for a footpath or a road too short. */
static bool side_frame(const CityGen *g, int r, int side, SideFrame *f)
{
    const CityPlan *p = g->plan;
    const CityRoad *road = &p->roads[r];
    if (road->kind == CITYPLAN_ROAD_PATH) return false;
    Vec2 a = p->junctions[road->a].pos, b = p->junctions[road->b].pos;
    if (side == 1) {   /* the right side going a to b is the left going b to a */
        const Vec2 t = a;
        a = b;
        b = t;
    }
    f->start = a;
    f->len = vec2_length(vec2_sub(b, a));
    f->u = vec2_normalise(vec2_sub(b, a), vec2(1.0f, 0.0f));
    f->n = vec2_perp(f->u);
    f->off = cp_road_reach(road) + GAP;
    f->road = r;
    f->side = side;
    return f->len >= 4.0f;
}

/* The point 'along' metres down the side and 'out' metres back from its front edge. */
static Vec2 side_point(const SideFrame *f, float along, float out)
{
    return vec2_add(f->start, vec2_add(vec2_scale(f->u, along), vec2_scale(f->n, f->off + out)));
}

/* The quad from t0 to t1 along the side, 'depth' deep: anticlockwise, the front edge first. */
static void side_quad(const SideFrame *f, float t0, float t1, float depth, Vec2 out[4])
{
    out[0] = side_point(f, t0, 0.0f);
    out[1] = side_point(f, t1, 0.0f);
    out[2] = side_point(f, t1, depth);
    out[3] = side_point(f, t0, depth);
}

/* True when the polygon c (n corners) may be a lot: inside the town, dry, not too
 * steep, clear of every road's footprint and every lot. */
static bool lot_fits(CityGen *g, const Vec2 *c, int n)
{
    CityPlan *p = g->plan;
    Vec2 lo = c[0], hi = c[0], mid = vec2(0.0f, 0.0f);
    float h_lo = 1e30f, h_hi = -1e30f;
    for (int i = 0; i < n; i++) {
        if (vec2_length(c[i]) > g->radius || cp_water(g, c[i])) return false;
        const float h = cp_height(g, c[i]);
        h_lo = SDL_min(h_lo, h);
        h_hi = SDL_max(h_hi, h);
        lo = vec2(SDL_min(lo.x, c[i].x), SDL_min(lo.y, c[i].y));
        hi = vec2(SDL_max(hi.x, c[i].x), SDL_max(hi.y, c[i].y));
        mid = vec2_add(mid, vec2_scale(c[i], 1.0f / (float)n));
    }
    const float span = SDL_max(vec2_length(vec2_sub(hi, lo)), 1.0f);
    if (cp_water(g, mid) || h_hi - h_lo > g->max_lot_slope * span) return false;
    const int found = cp_grid_query(p, lo, hi);
    for (int i = 0; i < found; i++) {
        const int item = p->found[i];
        if (item < CITYPLAN_MAX_ROADS) {
            const CityRoad *r = &p->roads[item];
            if (cp_polygon_segment_distance(c, n, p->junctions[r->a].pos, p->junctions[r->b].pos) < cp_road_reach(r) - 0.01f) return false;
        } else {
            const CityLot *o = &p->lots[item - CITYPLAN_MAX_ROADS];
            if (cp_convex_overlap(c, n, o->corners, o->corner_count, GAP)) return false;
        }
    }
    return true;
}

/* Adds a lot (it fits: lot_fits said so). Returns its number, or -1 when the pool is full. */
static int add_lot(CityGen *g, const Vec2 *c, int n, int road, int side, CityLotUse use, Rng *rng)
{
    CityPlan *p = g->plan;
    if (p->lot_count >= CITYPLAN_MAX_LOTS) {
        p->full |= CITYPLAN_FULL_LOTS;
        g->stopped = true;
        return -1;
    }
    const int l = p->lot_count++;
    CityLot *lot = &p->lots[l];
    const UseRule *u = &USES[use];
    SDL_zerop(lot);
    for (int i = 0; i < n; i++) lot->corners[i] = c[i];
    lot->corner_count = n;
    lot->road = road;
    lot->side = side;
    lot->block = -1;
    lot->use = use;
    lot->seed = hash_mix_u32((Uint32)p->seed ^ (Uint32)(p->seed >> 32) ^ hash_mix_u32((Uint32)l * 2654435761u + 1u));
    const float rn = clampf(vec2_length(cityplan_lot_centre(lot)) / g->radius, 0.0f, 1.0f);
    lot->setback = u->set_lo + (u->set_hi - u->set_lo) * rng_float01(rng) * clampf(0.35f + rn, 0.0f, 1.0f);
    if (u->storeys_hi > 0) {   /* taller near the centre */
        const int span = u->storeys_hi - u->storeys_lo + 1;
        const int storeys = u->storeys_lo + (int)((float)span * rng_float01(rng) * (1.0f - 0.6f * rn));   /* drawn once: SDL_min is a macro that reads its arguments twice */
        lot->storeys = SDL_min(u->storeys_hi, storeys);
        p->building_count++;
    }
    for (int i = 0; i < n; i++) p->town_radius = SDL_max(p->town_radius, vec2_length(c[i]));
    cp_grid_add_lot(p, l);
    if (p->building_count >= g->target) g->stopped = true;
    return l;
}

/* Lays 'parts' lots side by side, each 'width' wide, from t along the side,
 * as deep as 'depth' or shallower down to 'least'. Returns the last one's
 * number, or -1 when they do not fit. Two parts are a semi-detached pair. */
static int place(CityGen *g, const SideFrame *f, float t, float width, int parts, float depth, float least, CityLotUse use, Rng *rng)
{
    enum { MAX_TRIES = 32 };   /* far more than any use's depths need: SHALLOWER to the 32nd is under 0.001 */
    Vec2 quads[2][4];
    /* Counted in tries; the depth is multiplied by SHALLOWER after each, so
     * it is the same float as ever (a power computed from the count could
     * round differently). The count also ends the loop when 'least' is 0. */
    float d = depth;
    for (int tries = 0; tries < MAX_TRIES && d >= least; tries++) {
        bool fits = true;
        for (int k = 0; k < parts && fits; k++) {
            side_quad(f, t + width * (float)k, t + width * (float)(k + 1), d, quads[k]);
            fits = lot_fits(g, quads[k], 4);
        }
        if (fits) {
            int last = -1;
            for (int k = 0; k < parts; k++) last = add_lot(g, quads[k], 4, f->road, f->side, use, rng);
            if (parts == 2 && last >= 1) {
                g->plan->lots[last - 1].attached |= CITYPLAN_ATTACHED_END;
                g->plan->lots[last].attached |= CITYPLAN_ATTACHED_START;
            }
            return last;
        }
        d *= SHALLOWER;
    }
    return -1;
}

/* The keys' order: by key, then by id (sort_array is not stable). */
static int compare_ids(const void *x, const void *y)
{
    const CityPlanKey *a = x, *b = y;
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    return a->id - b->id;
}

/* ---- What a lot is for ------------------------------------------------------------ */

/* A house at r metres out on a street side of character h (0..1): terraces
 * close in, semi-detached, then detached farther out. */
static CityLotUse house(const CityGen *g, float r, float h)
{
    const float terrace_edge = SDL_max(g->radius * 0.45f, g->core_r + 50.0f);
    const float terrace = 0.85f * clampf(1.0f - (r - g->core_r) / (terrace_edge - g->core_r), 0.0f, 1.0f);
    const float detached = clampf((r / g->radius - 0.4f) / 0.5f, 0.0f, 0.85f);
    if (h < terrace) return CITYPLAN_USE_TERRACE;
    if (h > 1.0f - detached) return CITYPLAN_USE_DETACHED;
    return CITYPLAN_USE_SEMI;
}

/* The use for a lot at p on side 'side' of 'road'; 'rng' gives the lot its own variety. */
static CityLotUse pick_use(const CityGen *g, Vec2 p, const CityRoad *road, int side, Rng *rng)
{
    const float r = vec2_length(p), rn = r / g->radius, core = g->core_r;
    const float h = cp_hash(g, 21, road->street, side);   /* the street side's character */
    const float k = rng_float01(rng);                     /* this lot's own */
    if (road->kind == CITYPLAN_ROAD_INDUSTRIAL || (cp_in_industry(g, p) && road->kind != CITYPLAN_ROAD_HIGH_STREET)) {
        const float x = 0.6f * h + 0.4f * k;
        if (x > 0.62f && rn > 0.55f) return CITYPLAN_USE_HEAVY_INDUSTRY;
        return x > 0.4f ? CITYPLAN_USE_WAREHOUSE : CITYPLAN_USE_LIGHT_INDUSTRY;
    }
    switch (road->kind) {
    case CITYPLAN_ROAD_HIGH_STREET:
        if (k < 0.82f) return CITYPLAN_USE_SHOP;
        return (r < core && k < 0.94f) ? CITYPLAN_USE_OFFICE : CITYPLAN_USE_APARTMENTS;
    case CITYPLAN_ROAD_ARTERIAL:
        if (r < core * 2.2f) return k < 0.4f ? CITYPLAN_USE_SHOP : (k < 0.65f ? CITYPLAN_USE_OFFICE : (k < 0.85f ? CITYPLAN_USE_APARTMENTS : CITYPLAN_USE_TERRACE));
        if (rn < 0.5f) {
            if (k < 0.22f) return CITYPLAN_USE_APARTMENTS;
            if (k < 0.3f && rn < 0.35f) return CITYPLAN_USE_OFFICE;
            if (k < 0.36f) return CITYPLAN_USE_SHOP;
            return house(g, r, h);
        }
        return k < 0.1f ? CITYPLAN_USE_APARTMENTS : house(g, r, h);
    case CITYPLAN_ROAD_LANE:
        return r < core * 1.2f ? CITYPLAN_USE_TERRACE : house(g, r, h);
    default:
        if (r < core) {
            if (k < 0.12f && r < core * 0.7f) return CITYPLAN_USE_SHOP;
            if (k < 0.2f) return CITYPLAN_USE_APARTMENTS;
            if (k < 0.25f) return CITYPLAN_USE_OFFICE;
            return CITYPLAN_USE_TERRACE;
        }
        if (k < 0.06f * (1.0f - rn)) return CITYPLAN_USE_APARTMENTS;
        return house(g, r, h);
    }
}

/* ---- Walking a street side ------------------------------------------------------------ */

/* Fills one side of road r with lots, from one end to the other. */
static void fill_side(CityGen *g, int r, int side)
{
    SideFrame f;
    if (!side_frame(g, r, side, &f)) return;
    Rng rng;
    rng_seed(&rng, g->plan->seed ^ 0x6c6f7473ull, (Uint64)(r * 2 + side) + 1u);   /* "lots": a stream for each side */
    float t = 0.0f;
    int prev = -1, run = 0, run_max = rng_range(&rng, 4, 11);
    while (t < f.len - 4.0f && !g->stopped) {
        const CityLotUse use = pick_use(g, side_point(&f, t + 3.0f, 12.0f), &g->plan->roads[r], side, &rng);
        const UseRule *u = &USES[use];
        const int parts = use == CITYPLAN_USE_SEMI ? 2 : 1;
        float width = rng_float_range(&rng, u->front_lo, u->front_hi);
        if (t + width * (float)parts > f.len) width = (f.len - t) / (float)parts;
        if (width < u->front_lo) break;   /* the side's end: no room left for this use */
        const float depth = rng_float_range(&rng, u->depth_lo, u->depth_hi);
        const int last = place(g, &f, t, width, parts, depth, u->depth_lo * MIN_DEPTH, use, &rng);
        if (last < 0) {
            t += STEP_ON;
            prev = -1;
            continue;
        }
        CityLot *lots = g->plan->lots;
        const int first = last - parts + 1;
        if (u->attached && parts == 1 && prev >= 0 && lots[prev].use == use) {   /* a row: walls shared */
            lots[prev].attached |= CITYPLAN_ATTACHED_END;
            lots[first].attached |= CITYPLAN_ATTACHED_START;
        }
        t += width * (float)parts;
        prev = last;
        run = use == CITYPLAN_USE_TERRACE ? run + 1 : 0;
        if (run >= run_max) {   /* the row ends: an alley before the next */
            t += ALLEY;
            prev = -1;
            run = 0;
            run_max = rng_range(&rng, 4, 11);
        }
    }
}

/* Lays one big lot of 'use' in the middle of a side; its number, or -1. */
static int place_middle(CityGen *g, const SideFrame *f, CityLotUse use, Rng *rng)
{
    const UseRule *u = &USES[use];
    const float wish = rng_float_range(rng, u->front_lo, u->front_hi);   /* drawn once: SDL_min reads its arguments twice */
    const float width = SDL_min(wish, f->len - 6.0f);
    if (width < u->front_lo * 0.75f) return -1;
    const float depth = rng_float_range(rng, u->depth_lo, u->depth_hi);
    return place(g, f, (f->len - width) * 0.5f, width, 1, depth, u->depth_lo * MIN_DEPTH, use, rng);
}

/* ---- The square and the civic lots on it ------------------------------------------- */

/* Where lines p1 + t d1 and p2 + s d2 meet (they are not parallel here). */
static Vec2 lines_meet(Vec2 p1, Vec2 d1, Vec2 p2, Vec2 d2)
{
    const float den = vec2_cross(d1, d2);
    if (SDL_fabsf(den) < 1e-6f) return p2;
    return vec2_add(p1, vec2_scale(d1, vec2_cross(vec2_sub(p2, p1), d2) / den));
}

/* The market place: the ring round it, each side moved in by the ring
 * road's reach. Corner i starts edge i, so edge 0 (the front) lies along
 * the ring's first road. */
static void place_square(CityGen *g)
{
    const int n = g->ring_n;
    if (n < 3 || n > CITYPLAN_LOT_CORNERS) return;
    const float in = cp_road_reach(&g->plan->roads[0]) + GAP;
    Vec2 at[CITYPLAN_LOT_CORNERS], dir[CITYPLAN_LOT_CORNERS], c[CITYPLAN_LOT_CORNERS];
    for (int i = 0; i < n; i++) {
        dir[i] = vec2_normalise(vec2_sub(g->ring[(i + 1) % n], g->ring[i]), vec2(1.0f, 0.0f));
        at[i] = vec2_add(g->ring[i], vec2_scale(vec2_perp(dir[i]), in));   /* the left of an anticlockwise ring is inside */
    }
    for (int i = 0; i < n; i++) c[i] = lines_meet(at[(i + n - 1) % n], dir[(i + n - 1) % n], at[i], dir[i]);
    Rng rng;
    rng_seed(&rng, g->plan->seed, 0x7371u);
    if (lot_fits(g, c, n)) (void)add_lot(g, c, n, 0, 0, CITYPLAN_USE_SQUARE, &rng);
}

/* The church and the hall, facing the square from across its ring: on the
 * outer sides of its roads, the longest first (a lot too deep for one
 * side is tried on the next). */
static void place_civic(CityGen *g)
{
    CityPlan *p = g->plan;
    Rng rng;
    rng_seed(&rng, p->seed, 0x636976u);   /* "civ" */
    int n = 0;
    for (int r = 0; r < p->road_count && n < 2 * CITYPLAN_LOT_CORNERS; r++) {
        if (p->roads[r].street != g->square_street) continue;
        const float len = vec2_length(vec2_sub(p->junctions[p->roads[r].b].pos, p->junctions[p->roads[r].a].pos));
        p->keys[n++] = (CityPlanKey){ -len, r };   /* the longest first */
    }
    sort_array(p->keys, (size_t)n, sizeof p->keys[0], compare_ids);
    const CityLotUse want[2] = { CITYPLAN_USE_CHURCH, CITYPLAN_USE_HALL };
    for (int w = 0, i = 0; w < 2 && i < n; i++) {
        SideFrame f;
        if (side_frame(g, p->keys[i].id, 1, &f) && place_middle(g, &f, want[w], &rng) >= 0) w++;
    }
}

/* ---- The specials ------------------------------------------------------------------- */

/* True when 'p' is at least 'gap' from each of the n places in 'at'. */
static bool far_from(const Vec2 *at, int n, Vec2 p, float gap)
{
    for (int i = 0; i < n; i++) {
        if (vec2_length(vec2_sub(at[i], p)) < gap) return false;
    }
    return true;
}

/* The specials placed so far, where they are (for keeping the next apart). */
typedef struct Specials {
    Vec2 schools[16], parks[48], allotments[4], car_parks[8];
    int  school_n, park_n, allotment_n, car_park_n;
} Specials;

/* The special a side at 'mid' could take, given those placed; CITYPLAN_USE_COUNT: none. */
static CityLotUse special_for(const CityGen *g, const Specials *s, Vec2 mid, CityRoadKind kind)
{
    const float d = vec2_length(mid), rn = d / g->radius, R = g->radius;
    if (rn > 0.15f && rn < 0.85f && d > g->core_r && s->school_n < 16 && far_from(s->schools, s->school_n, mid, clampf(0.5f * R, 350.0f, 800.0f))) {
        return CITYPLAN_USE_SCHOOL;
    }
    if (rn > 0.1f && s->park_n < 48 && far_from(s->parks, s->park_n, mid, clampf(0.3f * R, 200.0f, 450.0f))) return CITYPLAN_USE_PARK;
    if (rn > 0.55f && s->allotment_n < 3 && far_from(s->allotments, s->allotment_n, mid, 0.5f * R)) return CITYPLAN_USE_ALLOTMENT;
    if (d < g->core_r * 1.6f && kind != CITYPLAN_ROAD_HIGH_STREET && s->car_park_n < SDL_min(8, 1 + (int)(R / 600.0f)) &&
        far_from(s->car_parks, s->car_park_n, mid, 150.0f)) {
        return CITYPLAN_USE_CAR_PARK;
    }
    return CITYPLAN_USE_COUNT;
}

/* Schools, parks, allotments and car parks, on street sides taken in an
 * order the seed shuffles, each kept a distance from the others of its kind. */
static void place_specials(CityGen *g)
{
    CityPlan *p = g->plan;
    Specials s;
    SDL_zero(s);
    int n = 0;
    for (int r = 0; r < p->road_count; r++) {
        if (p->roads[r].kind == CITYPLAN_ROAD_PATH || p->roads[r].kind == CITYPLAN_ROAD_INDUSTRIAL) continue;
        for (int side = 0; side < 2; side++) p->keys[n++] = (CityPlanKey){ cp_hash(g, 31, r, side), r * 2 + side };
    }
    sort_array(p->keys, (size_t)n, sizeof p->keys[0], compare_ids);
    Rng rng;
    rng_seed(&rng, p->seed, 0x737063u);   /* "spc" */
    for (int i = 0; i < n; i++) {
        SideFrame f;
        if (!side_frame(g, p->keys[i].id >> 1, p->keys[i].id & 1, &f) || f.len < 30.0f) continue;
        const Vec2 mid = side_point(&f, f.len * 0.5f, 25.0f);
        if (vec2_length(mid) > g->build_r || cp_in_industry(g, mid)) continue;
        const CityLotUse use = special_for(g, &s, mid, p->roads[f.road].kind);
        if (use == CITYPLAN_USE_COUNT || place_middle(g, &f, use, &rng) < 0) continue;
        switch (use) {
        case CITYPLAN_USE_SCHOOL:    s.schools[s.school_n++] = mid; break;
        case CITYPLAN_USE_PARK:      s.parks[s.park_n++] = mid; break;
        case CITYPLAN_USE_ALLOTMENT: s.allotments[s.allotment_n++] = mid; break;
        default:                     s.car_parks[s.car_park_n++] = mid; break;
        }
    }
}

/* ---- The fill ------------------------------------------------------------------------- */

/* Every street side but footpaths into p->keys, by distance from the centre; returns how many. */
static int sides_by_distance(CityGen *g)
{
    CityPlan *p = g->plan;
    int n = 0;
    for (int r = 0; r < p->road_count; r++) {
        if (p->roads[r].kind == CITYPLAN_ROAD_PATH) continue;
        const Vec2 mid = vec2_scale(vec2_add(p->junctions[p->roads[r].a].pos, p->junctions[p->roads[r].b].pos), 0.5f);
        for (int side = 0; side < 2; side++) p->keys[n++] = (CityPlanKey){ vec2_length(mid), r * 2 + side };
    }
    sort_array(p->keys, (size_t)n, sizeof p->keys[0], compare_ids);
    return n;
}

/* How far out the town will reach before its target is met, roughly: the
 * specials stay inside it, so no park lies beyond the houses. */
static void estimate_reach(CityGen *g)
{
    g->build_r = g->radius;
    const bool lots = g->target >= CITYPLAN_MAX_LOTS;   /* the pool, not the target, will stop it: count every lot */
    const float target = lots ? (float)CITYPLAN_MAX_LOTS * 0.9f : (float)g->target;
    const int n = sides_by_distance(g);
    float count = 0.0f;
    Rng rng;
    rng_seed(&rng, g->plan->seed, 0x657374u);   /* "est": its own stream, so the plan does not depend on it */
    for (int i = 0; i < n; i++) {
        SideFrame f;
        if (!side_frame(g, g->plan->keys[i].id >> 1, g->plan->keys[i].id & 1, &f)) continue;
        const CityLotUse use = pick_use(g, side_point(&f, f.len * 0.5f, 12.0f), &g->plan->roads[f.road], f.side, &rng);
        if (!lots && !cityplan_use_has_building(use)) continue;
        count += FILL_SHARE * f.len / (0.5f * (USES[use].front_lo + USES[use].front_hi));
        if (count >= target) {
            g->build_r = SDL_min(g->radius, g->plan->keys[i].key + 60.0f);
            return;
        }
    }
}

void cp_lots_place(CityGen *g)
{
    if (g->plan->road_count == 0) return;
    estimate_reach(g);
    place_square(g);
    place_civic(g);
    place_specials(g);
    const int n = sides_by_distance(g);
    g->fill_edge = g->radius;
    for (int i = 0; i < n; i++) {
        fill_side(g, g->plan->keys[i].id >> 1, g->plan->keys[i].id & 1);
        if (g->stopped) {
            g->fill_edge = g->plan->keys[i].key;
            break;
        }
    }
}
