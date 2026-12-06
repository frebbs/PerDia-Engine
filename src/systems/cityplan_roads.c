/* =============================================================================
 * systems/cityplan_roads.c: the town plan's roads, laid in the order a
 * town grew
 *
 *   1. THE SQUARE: a ring of five to seven streets round the market place,
 *      at the centre (high street kind: shops face it).
 *   2. THE MAIN ROADS: from the ring out to the town's edge, one towards
 *      each arrival, in steps that bend round water and steep ground. The
 *      two most opposite make the main road through the core: within it,
 *      they are the HIGH STREET.
 *   3. THE OLD CORE: a ring road at the core's edge, and irregular streets
 *      and lanes growing from the square's corners.
 *   4. GROWTH: every junction of a main road past the core, and of the
 *      core's ring, starts streets either side. Streets grow nearest the
 *      centre first, each in the STYLE of where it starts: crooked and
 *      short in the core; a straight GRID close in; CURVED streets that end
 *      in cul-de-sacs farther out; long straight roads in the industrial
 *      district. Each street starts side streets of its own as it grows.
 *      Dead ends far out get a footpath to the nearest road, where one is
 *      close.
 *
 * Every segment goes through lay(), which keeps the roads a planar graph
 * and the town believable: a segment that would cross a road stops at the
 * crossing (a new junction there); one that ends near a junction or a road
 * joins it; and a segment is refused when it crosses water, climbs steeper
 * than the grade allowed, meets another road at a sharp angle (under 30
 * degrees), or runs closer than its kind's clearance to a road it does not
 * meet (no two streets side by side).
 * ============================================================================= */

#include "systems/cityplan_internal.h"

#include <SDL3/SDL.h>

/* How streets grow, by where they start. */
enum { STYLE_CORE, STYLE_GRID, STYLE_CURVE, STYLE_INDUSTRY, STYLE_COUNT };

typedef struct StyleRule {
    float step, step_jitter;   /* a segment's length, metres, and how much it varies either way */
    float turn;                /* radians a step a street bends (its sign picked per street) */
    float wobble;              /* radians a step it wanders, at random */
    int   max_steps;           /* the most segments a street has */
    int   branch_every;        /* side streets may start every this many segments */
    float branch_chance;       /* the chance for each side */
    int   max_gen;             /* side streets of side streets ... this deep */
    CityRoadKind kind;
} StyleRule;

static const StyleRule STYLES[STYLE_COUNT] = {
    [STYLE_CORE]     = { 34.0f, 10.0f, 0.00f, 0.22f, 5, 1, 0.50f, 3, CITYPLAN_ROAD_RESIDENTIAL },
    [STYLE_GRID]     = { 82.0f, 16.0f, 0.00f, 0.03f, 14, 1, 0.90f, 4, CITYPLAN_ROAD_RESIDENTIAL },
    [STYLE_CURVE]    = { 36.0f, 6.0f, 0.2f, 0.05f, 8, 2, 0.65f, 4, CITYPLAN_ROAD_RESIDENTIAL },
    [STYLE_INDUSTRY] = { 115.0f, 20.0f, 0.00f, 0.02f, 8, 1, 0.75f, 2, CITYPLAN_ROAD_INDUSTRIAL },
};

/* The rules' numbers: metres and radians. */
static const float MIN_SEGMENT    = 9.0f;     /* no road shorter */
static const float END_SNAP       = 12.0f;    /* a crossing this near a road's end joins at the end */
static const float MIN_ANGLE_COS  = 0.866f;   /* roads meet at 30 degrees or more (cos 30) */
static const float SAMPLE_STEP    = 5.0f;     /* the ground is looked at this often along a road */
static const float SQUARE_R_MIN   = 30.0f;    /* the square's ring, from the centre */
static const float SQUARE_R_MAX   = 44.0f;
static const float MAIN_STEP_CORE = 40.0f;    /* a main road's segments in the core ... */
static const float MAIN_STEP      = 62.0f;    /* ... and beyond */
static const float MAIN_WOBBLE    = 0.07f;
static const float HIGH_STREET_REACH = 1.4f;  /* the high street runs to this share of the core's radius */
static const float CORE_RING_STEP = 50.0f;    /* the core's ring road, between corners */
static const float INDUSTRY_HALF  = 0.5f;     /* the district's half angle, radians */
static const float PATH_REACH     = 45.0f;    /* a dead end's footpath, at most */
static const float TRY_TURNS[]    = { 0.0f, 0.22f, -0.22f, 0.45f, -0.45f, 0.7f, -0.7f };   /* a blocked main road tries these */

/* What lay() made. */
typedef struct Laid {
    int  road;     /* the new segment */
    int  end;      /* the junction it ends at */
    bool joined;   /* it ended on a road or junction that was there */
} Laid;

/* ---- Junctions and segments --------------------------------------------------- */

static Vec2 jpos(const CityGen *g, int j)
{
    return g->plan->junctions[j].pos;
}

static int add_junction(CityGen *g, Vec2 pos)
{
    CityPlan *p = g->plan;
    if (p->junction_count >= CITYPLAN_MAX_JUNCTIONS) {
        p->full |= CITYPLAN_FULL_JUNCTIONS;
        return -1;
    }
    p->junctions[p->junction_count] = (CityJunction){ pos, 0 };
    return p->junction_count++;
}

/* A segment from junction a to b; -1 when the pool is full. */
static int add_segment(CityGen *g, int a, int b, CityRoadKind kind, int street)
{
    CityPlan *p = g->plan;
    if (a < 0 || b < 0) return -1;   /* an end that add_junction could not make (its pool was full) */
    if (p->road_count >= CITYPLAN_MAX_ROADS) {
        p->full |= CITYPLAN_FULL_ROADS;
        return -1;
    }
    const int r = p->road_count++;
    p->roads[r] = (CityRoad){ a, b, kind, CP_KINDS[kind].width, CP_KINDS[kind].pavement, street, -1, -1 };
    p->junctions[a].degree++;
    p->junctions[b].degree++;
    cp_grid_add_road(p, r);
    return r;
}

/* Cuts road r at x (on it): r ends there, a new segment goes on to its old
 * end. Returns the new junction, or -1 when a pool is full. */
static int split_road(CityGen *g, int r, Vec2 x)
{
    CityPlan *p = g->plan;
    if (p->road_count >= CITYPLAN_MAX_ROADS) {
        p->full |= CITYPLAN_FULL_ROADS;
        return -1;
    }
    const int k = add_junction(g, x);
    if (k < 0) return -1;
    const int old_b = p->roads[r].b;
    p->roads[r].b = k;
    p->junctions[k].degree++;
    p->junctions[old_b].degree--;   /* add_segment counts it again */
    (void)add_segment(g, k, old_b, p->roads[r].kind, p->roads[r].street);
    return k;
}

/* The roads that end at junction j (at most 'max'), into 'out'. */
static int incident(CityGen *g, int j, int *out, int max)
{
    CityPlan *p = g->plan;
    const Vec2 at = jpos(g, j);
    const int n = cp_grid_query(p, vec2_sub(at, vec2(0.5f, 0.5f)), vec2_add(at, vec2(0.5f, 0.5f)));
    int count = 0;
    for (int i = 0; i < n && count < max; i++) {
        const int r = p->found[i];
        if (r < CITYPLAN_MAX_ROADS && (p->roads[r].a == j || p->roads[r].b == j)) out[count++] = r;
    }
    return count;
}

/* True when a road leaving j along 'dir' (length 1) keeps 30 degrees from every road there. */
static bool angles_ok(CityGen *g, int j, Vec2 dir)
{
    int roads[8];
    if (g->plan->junctions[j].degree >= 4) return false;
    const int n = incident(g, j, roads, 8);
    for (int i = 0; i < n; i++) {
        const CityRoad *r = &g->plan->roads[roads[i]];
        const Vec2 other = vec2_normalise(vec2_sub(jpos(g, r->a == j ? r->b : r->a), jpos(g, j)), dir);
        if (vec2_dot(dir, other) > MIN_ANGLE_COS) return false;
    }
    return true;
}

/* True when junctions a and b already share a road. */
static bool connected(CityGen *g, int a, int b)
{
    int roads[8];
    const int n = incident(g, a, roads, 8);
    for (int i = 0; i < n; i++) {
        if (g->plan->roads[roads[i]].a == b || g->plan->roads[roads[i]].b == b) return true;
    }
    return false;
}

/* ---- What a new segment may do ------------------------------------------------ */

/* The first road the segment from junction 'from' (at p) to q crosses, not
 * counting roads at 'from' or 'end' (-1: none) or road 'ignore': its
 * number, or -1; '*t' how far along p-q. */
static int first_crossing(CityGen *g, int from, int end, Vec2 p, Vec2 q, int ignore, float *t)
{
    CityPlan *pl = g->plan;
    const Vec2 lo = vec2(SDL_min(p.x, q.x) - 1.0f, SDL_min(p.y, q.y) - 1.0f), hi = vec2(SDL_max(p.x, q.x) + 1.0f, SDL_max(p.y, q.y) + 1.0f);
    const int n = cp_grid_query(pl, lo, hi);
    int best = -1;
    *t = 2.0f;
    for (int i = 0; i < n; i++) {
        const int r = pl->found[i];
        if (r >= CITYPLAN_MAX_ROADS || r == ignore || pl->roads[r].a == from || pl->roads[r].b == from) continue;
        if (end >= 0 && (pl->roads[r].a == end || pl->roads[r].b == end)) continue;
        float tt, uu;
        if (cp_segments_cross(p, q, jpos(g, pl->roads[r].a), jpos(g, pl->roads[r].b), &tt, &uu) && tt > 1e-4f && tt < *t) {
            *t = tt;
            best = r;
        }
    }
    return best;
}

/* The junction nearest 'to' within 'snap', not 'from' nor one beside it; -1: none. */
static int near_junction(CityGen *g, int from, Vec2 to, float snap)
{
    CityPlan *p = g->plan;
    const int n = cp_grid_query(p, vec2_sub(to, vec2(snap, snap)), vec2_add(to, vec2(snap, snap)));
    int best = -1;
    float best_d = snap;
    for (int i = 0; i < n; i++) {
        if (p->found[i] >= CITYPLAN_MAX_ROADS) continue;
        const CityRoad *r = &p->roads[p->found[i]];
        if (r->a == from || r->b == from) continue;   /* both its ends are 'from' or beside it */
        for (int e = 0; e < 2; e++) {
            const int j = e == 0 ? r->a : r->b;
            const float d = vec2_length(vec2_sub(jpos(g, j), to));
            if (d < best_d || (d == best_d && j < best)) {
                best_d = d;
                best = j;
            }
        }
    }
    return best;
}

/* The road nearest 'to' within 'snap' that does not end at 'from': its
 * number and the nearest point on it ('*at'), or -1. */
static int near_road(CityGen *g, int from, Vec2 to, float snap, Vec2 *at)
{
    CityPlan *p = g->plan;
    const int n = cp_grid_query(p, vec2_sub(to, vec2(snap, snap)), vec2_add(to, vec2(snap, snap)));
    int best = -1;
    float best_d = snap;
    for (int i = 0; i < n; i++) {
        const int r = p->found[i];
        if (r >= CITYPLAN_MAX_ROADS || p->roads[r].a == from || p->roads[r].b == from) continue;
        const Vec2 a = jpos(g, p->roads[r].a), b = jpos(g, p->roads[r].b), ab = vec2_sub(b, a);
        const float len2 = vec2_dot(ab, ab);
        if (len2 < 1e-6f) continue;
        const float u = clampf(vec2_dot(vec2_sub(to, a), ab) / len2, 0.0f, 1.0f);
        const Vec2 x = vec2_add(a, vec2_scale(ab, u));
        const float d = vec2_length(vec2_sub(x, to));
        if (d < best_d) {
            best_d = d;
            best = r;
            *at = x;
        }
    }
    return best;
}

/* True when the ground along p-q is dry and no steeper than the grade allows. */
static bool ground_ok(const CityGen *g, Vec2 p, Vec2 q, CityRoadKind kind)
{
    const float len = vec2_length(vec2_sub(q, p));
    const int steps = SDL_max(1, (int)SDL_ceilf(len / SAMPLE_STEP));
    const float grade = g->max_grade * (kind == CITYPLAN_ROAD_PATH ? 1.6f : 1.0f);
    float last = cp_height(g, p);
    for (int i = 0; i <= steps; i++) {
        const Vec2 s = vec2_lerp(p, q, (float)i / (float)steps);
        if (cp_water(g, s)) return false;
        if (i == 0) continue;
        const float h = cp_height(g, s);
        if (SDL_fabsf(h - last) > grade * (len / (float)steps) + 1e-4f) return false;
        last = h;
    }
    return true;
}

/* True when segment p-q keeps its clearance from every road it does not
 * meet (those at junctions 'from' or 'end', and road 'split' it joins). */
static bool clear_ok(CityGen *g, Vec2 p, Vec2 q, CityRoadKind kind, int from, int end, int split)
{
    CityPlan *pl = g->plan;
    const float clear = CP_KINDS[kind].clear;
    const Vec2 lo = vec2(SDL_min(p.x, q.x) - clear, SDL_min(p.y, q.y) - clear), hi = vec2(SDL_max(p.x, q.x) + clear, SDL_max(p.y, q.y) + clear);
    const int n = cp_grid_query(pl, lo, hi);
    for (int i = 0; i < n; i++) {
        const int r = pl->found[i];
        if (r >= CITYPLAN_MAX_ROADS || r == split) continue;
        const CityRoad *o = &pl->roads[r];
        if (o->a == from || o->b == from || (end >= 0 && (o->a == end || o->b == end))) continue;
        const float need = SDL_min(clear, CP_KINDS[o->kind].clear);
        if (cp_segment_distance(p, q, jpos(g, o->a), jpos(g, o->b)) < need) return false;
    }
    return true;
}

/* 'to' moved back along the line from p until it is inside the town's
 * radius; false when p itself is not inside. */
static bool keep_inside(const CityGen *g, Vec2 p, Vec2 *to)
{
    const float r2 = g->radius * g->radius;
    if (vec2_dot(*to, *to) <= r2) return true;
    const float c = vec2_dot(p, p) - r2;
    if (c >= 0.0f) return false;
    const Vec2 d = vec2_sub(*to, p);
    const float a = vec2_dot(d, d), b = 2.0f * vec2_dot(p, d);
    const float s = (-b + SDL_sqrtf(b * b - 4.0f * a * c)) / (2.0f * a);   /* where |p + s d| is the radius */
    *to = vec2_add(p, vec2_scale(d, s * 0.999f));
    return true;
}

/* Where the segment from 'from' towards 'to' really ends: at the first road
 * it crosses, or a junction or road near 'to' within 'snap', or 'to'.
 * '*end' is the junction it joins (-1: none), '*split' the road it joins
 * between its ends (-1: none). False when the way there is crossed. */
static bool find_end(CityGen *g, int from, Vec2 to, float snap, Vec2 *at, int *end, int *split)
{
    const Vec2 p = jpos(g, from);
    float t;
    *at = to;
    *end = *split = -1;
    const int cross = first_crossing(g, from, -1, p, to, -1, &t);
    if (cross >= 0) {
        const CityRoad *r = &g->plan->roads[cross];
        *at = vec2_lerp(p, to, t);
        if (vec2_length(vec2_sub(*at, jpos(g, r->a))) < END_SNAP) *end = r->a;
        else if (vec2_length(vec2_sub(*at, jpos(g, r->b))) < END_SNAP) *end = r->b;
        else *split = cross;
    } else {
        *end = near_junction(g, from, to, snap);
        if (*end < 0) *split = near_road(g, from, to, snap, at);
    }
    if (*split >= 0) {   /* a point on a road this near one of its ends joins at that end */
        const CityRoad *r = &g->plan->roads[*split];
        if (vec2_length(vec2_sub(*at, jpos(g, r->a))) < END_SNAP) *end = r->a;
        else if (vec2_length(vec2_sub(*at, jpos(g, r->b))) < END_SNAP) *end = r->b;
        if (*end >= 0) *split = -1;
    }
    if (*end >= 0) *at = jpos(g, *end);
    /* The way to a junction or road moved to may cross another road. */
    return (*end < 0 && *split < 0) || first_crossing(g, from, *end, p, *at, *split, &t) < 0;
}

/* Lays one segment of 'kind' from junction 'from' towards 'to' (see the top
 * of the file for what it may do). 'must_join': only if it ends on a road
 * or junction that is there. True: '*out' says what was made. */
static bool lay(CityGen *g, int from, Vec2 to, CityRoadKind kind, int street, float snap, bool must_join, Laid *out)
{
    const Vec2 p = jpos(g, from);
    if (!keep_inside(g, p, &to) || vec2_length(vec2_sub(to, p)) < MIN_SEGMENT) return false;
    Vec2 at;
    int end, split;
    if (!find_end(g, from, to, snap, &at, &end, &split)) return false;
    if (split >= 0 && g->plan->roads[split].street == g->square_street) return false;   /* streets reach the square at its corners */
    const float len = vec2_length(vec2_sub(at, p));
    if (len < MIN_SEGMENT || end == from || (end >= 0 && connected(g, from, end))) return false;
    const bool joined = end >= 0 || split >= 0;
    if (must_join && !joined) return false;
    const Vec2 dir = vec2_scale(vec2_sub(at, p), 1.0f / len);
    if (!ground_ok(g, p, at, kind) || !angles_ok(g, from, dir)) return false;
    if (end >= 0 && !angles_ok(g, end, vec2_scale(dir, -1.0f))) return false;
    if (split >= 0) {
        const CityRoad *r = &g->plan->roads[split];
        const Vec2 along = vec2_normalise(vec2_sub(jpos(g, r->b), jpos(g, r->a)), dir);
        if (SDL_fabsf(vec2_dot(along, dir)) > MIN_ANGLE_COS) return false;
    }
    if (!clear_ok(g, p, at, kind, from, end, split)) return false;
    if (split >= 0) end = split_road(g, split, at);
    else if (end < 0) end = add_junction(g, at);
    if (end < 0) return false;
    const int r = add_segment(g, from, end, kind, street);
    if (r < 0) return false;
    *out = (Laid){ r, end, joined };
    return true;
}

/* Lays segments from 'from' to 'target', on through any roads crossed on
 * the way. Returns the junction reached (within 'snap' of the target), or
 * -1 when the way is blocked. */
static int lay_through(CityGen *g, int from, Vec2 target, CityRoadKind kind, int street, float snap)
{
    int cur = from;
    for (int tries = 0; tries < 6; tries++) {
        Laid l;
        if (!lay(g, cur, target, kind, street, snap, false, &l)) return -1;
        cur = l.end;
        if (vec2_length(vec2_sub(jpos(g, cur), target)) <= snap) return cur;
    }
    return -1;
}

/* A junction standing alone at 'at' to start a road from: -1 on water or
 * too near a road. */
static int free_junction(CityGen *g, Vec2 at, CityRoadKind kind)
{
    if (cp_water(g, at)) return -1;
    CityPlan *p = g->plan;
    const float clear = CP_KINDS[kind].clear;
    const int n = cp_grid_query(p, vec2_sub(at, vec2(clear, clear)), vec2_add(at, vec2(clear, clear)));
    for (int i = 0; i < n; i++) {
        const int r = p->found[i];
        if (r < CITYPLAN_MAX_ROADS && segment_point_distance(jpos(g, p->roads[r].a), jpos(g, p->roads[r].b), at) < clear) return -1;
    }
    return add_junction(g, at);
}

/* ---- Streets waiting to grow ---------------------------------------------------- */

/* How a street starting at p grows, given the style of the street it leaves. */
static int style_at(const CityGen *g, Vec2 p, int parent)
{
    const float r = vec2_length(p);
    if (cp_in_industry(g, p)) return STYLE_INDUSTRY;
    if (r < g->core_r) return STYLE_CORE;
    if (parent == STYLE_CURVE) return STYLE_CURVE;
    if (r < g->radius * 0.42f) return STYLE_GRID;
    /* Farther out each of seven sectors has a character of its own: mostly curves and cul-de-sacs. */
    const int sector = (int)SDL_floorf((SDL_atan2f(p.y, p.x) + SDL_PI_F) / (2.0f * SDL_PI_F) * 7.0f);
    return cp_hash(g, 11, sector, 0) < 0.72f ? STYLE_CURVE : STYLE_GRID;
}

static void push_seed(CityGen *g, int j, Vec2 dir, int style, int gen)
{
    CityPlan *p = g->plan;
    if (p->seed_count >= CITYPLAN_MAX_SEEDS) {
        p->full |= CITYPLAN_FULL_SEEDS;
        return;
    }
    p->seeds[p->seed_count++] = (CityPlanSeed){ j, dir, style, gen, vec2_length(jpos(g, j)) };
}

/* Side streets either side of junction j of a street heading 'dir', each with 'chance'. */
static void push_sides(CityGen *g, int j, Vec2 dir, int parent, int gen, float chance)
{
    for (int side = -1; side <= 1; side += 2) {
        if (rng_float01(&g->rng) >= chance) continue;
        const Vec2 d = vec2_scale(vec2_perp(dir), (float)side);
        push_seed(g, j, d, style_at(g, vec2_add(jpos(g, j), vec2_scale(d, 20.0f)), parent), gen);
    }
}

/* Grows one street from seed s, step by step, starting side streets. */
static void grow(CityGen *g, const CityPlanSeed *s)
{
    const StyleRule *rule = &STYLES[s->style];
    const CityRoadKind kind = (s->style == STYLE_CORE && s->gen >= 2) ? CITYPLAN_ROAD_LANE : rule->kind;
    const int street = g->streets++;
    const float bend = rule->turn * rng_float_range(&g->rng, 0.5f, 1.0f) * ((rng_u32(&g->rng) & 1u) ? 1.0f : -1.0f);
    const float snap = clampf(rule->step * 0.4f, 10.0f, 30.0f);
    Vec2 dir = s->dir;
    int j = s->junction;
    for (int step = 0; step < rule->max_steps; step++) {
        const float len = rule->step + rng_float_range(&g->rng, -rule->step_jitter, rule->step_jitter);
        dir = vec2_rotate(dir, bend + rng_float_range(&g->rng, -rule->wobble, rule->wobble));
        Laid l;
        bool ok = false;
        for (int k = 0; k < 3 && !ok; k++) {
            const Vec2 d = vec2_rotate(dir, k == 0 ? 0.0f : (k == 1 ? 0.2f : -0.2f));
            ok = lay(g, j, vec2_add(jpos(g, j), vec2_scale(d, len)), kind, street, snap, false, &l);
            if (ok) dir = d;
        }
        if (!ok) break;
        j = l.end;
        if (l.joined || vec2_length(jpos(g, j)) >= g->radius - 5.0f) break;
        if (s->gen < rule->max_gen && (step + 1) % rule->branch_every == 0) push_sides(g, j, dir, s->style, s->gen + 1, rule->branch_chance);
    }
}

/* Grows every street waiting, the nearest the centre first (new ones join the queue). */
static void grow_all(CityGen *g)
{
    CityPlan *p = g->plan;
    while (p->seed_count > 0) {
        int best = 0;
        for (int i = 1; i < p->seed_count; i++) {
            if (p->seeds[i].dist < p->seeds[best].dist) best = i;
        }
        const CityPlanSeed s = p->seeds[best];   /* a copy: the slot is reused below */
        p->seeds[best] = p->seeds[--p->seed_count];
        grow(g, &s);
    }
}

/* ---- The square, the main roads, the core ---------------------------------------- */

static bool convex_ring(const Vec2 *pts, int n)
{
    for (int i = 0; i < n; i++) {
        const Vec2 e0 = vec2_sub(pts[(i + 1) % n], pts[i]), e1 = vec2_sub(pts[(i + 2) % n], pts[(i + 1) % n]);
        if (vec2_cross(e0, e1) <= 0.0f) return false;
    }
    return true;
}

/* The ring of streets round the market place: its junctions into 'ring'
 * (anticlockwise), their count returned (0: the centre is under water). */
static int build_square(CityGen *g, int ring[8])
{
    Vec2 pts[8];
    const int n = rng_range(&g->rng, 5, 8);
    const float base = rng_float_range(&g->rng, 0.0f, 2.0f * SDL_PI_F), r0 = rng_float_range(&g->rng, SQUARE_R_MIN, SQUARE_R_MAX);
    float jitter = 0.35f, spread = 0.12f;
    for (int attempt = 0; attempt < 2; attempt++) {
        for (int i = 0; i < n; i++) {
            const float a = base + 2.0f * SDL_PI_F * ((float)i + jitter * rng_float_range(&g->rng, -0.5f, 0.5f)) / (float)n;
            const float r = r0 * (1.0f + rng_float_range(&g->rng, -spread, spread));
            pts[i] = vec2(SDL_cosf(a) * r, SDL_sinf(a) * r);
        }
        if (convex_ring(pts, n)) break;
        jitter = spread = 0.0f;   /* a regular ring: always convex */
    }
    for (int i = 0; i < n; i++) {
        if (cp_water(g, pts[i])) return 0;
    }
    for (int i = 0; i < n; i++) {
        ring[i] = add_junction(g, pts[i]);
        g->ring[i] = pts[i];
    }
    g->ring_n = n;
    for (int i = 0; i < n; i++) (void)add_segment(g, ring[i], ring[(i + 1) % n], CITYPLAN_ROAD_HIGH_STREET, g->square_street);
    return n;
}

/* The directions main roads leave in: the description's, or three to five from the seed. */
static int arrival_dirs(CityGen *g, Vec2 *dirs)
{
    const CityPlanDesc *d = g->desc;
    if (d->arrival_count > 0) {
        for (int i = 0; i < d->arrival_count; i++) dirs[i] = vec2_normalise(d->arrivals[i], vec2_rotate(vec2(1.0f, 0.0f), (float)i));
        return d->arrival_count;
    }
    const int count = 3 + (g->radius > 700.0f ? 1 : 0) + (g->radius > 1400.0f ? 1 : 0);
    const float base = rng_float_range(&g->rng, 0.0f, 2.0f * SDL_PI_F);
    for (int i = 0; i < count; i++) {
        const float a = base + 2.0f * SDL_PI_F * ((float)i + rng_float_range(&g->rng, -0.3f, 0.3f)) / (float)count;
        dirs[i] = vec2(SDL_cosf(a), SDL_sinf(a));
    }
    return count;
}

/* One main road from junction 'start' out along 'dir' to the town's edge. */
static void lay_main(CityGen *g, int start, Vec2 dir, int street, bool through)
{
    Vec2 heading = dir;
    int j = start;
    for (int step = 0; step < 200; step++) {
        const Vec2 p = jpos(g, j);
        const float r = vec2_length(p);
        if (r >= g->radius - 2.0f) break;
        const float len = r < g->core_r ? MAIN_STEP_CORE : MAIN_STEP;
        const CityRoadKind kind = (through && r < g->core_r * HIGH_STREET_REACH) ? CITYPLAN_ROAD_HIGH_STREET : CITYPLAN_ROAD_ARTERIAL;
        heading = vec2_rotate(heading, rng_float_range(&g->rng, -MAIN_WOBBLE, MAIN_WOBBLE));
        heading = vec2_normalise(vec2_add(vec2_scale(heading, 0.75f), vec2_scale(dir, 0.25f)), dir);   /* pulled back towards its way */
        Laid l;
        bool ok = false;
        for (int k = 0; k < (int)SDL_arraysize(TRY_TURNS) && !ok; k++) {
            const Vec2 h = vec2_rotate(heading, TRY_TURNS[k]);
            ok = lay(g, j, vec2_add(p, vec2_scale(h, len)), kind, street, 6.0f, false, &l);
            if (ok && k > 0) heading = h;
        }
        if (!ok) break;
        j = l.end;
        const float out = vec2_length(jpos(g, j));
        if (out > g->core_r * 0.6f && out < g->radius - 30.0f) push_sides(g, j, heading, STYLE_GRID, 0, out < g->core_r ? 0.5f : 0.92f);
    }
}

/* The old ring road at the core's edge, with streets off it both ways. */
static void build_core_ring(CityGen *g)
{
    Vec2 pts[48];
    const int street = g->streets++;
    const int n = SDL_clamp((int)(2.0f * SDL_PI_F * g->core_r / CORE_RING_STEP), 8, 48);
    const float base = rng_float_range(&g->rng, 0.0f, 2.0f * SDL_PI_F);
    for (int i = 0; i < n; i++) {
        const float a = base + 2.0f * SDL_PI_F * ((float)i + rng_float_range(&g->rng, -0.25f, 0.25f)) / (float)n;
        const float r = g->core_r * rng_float_range(&g->rng, 0.92f, 1.08f);
        pts[i] = vec2(SDL_cosf(a) * r, SDL_sinf(a) * r);
    }
    int first = -1, cur = -1;
    for (int i = 0; i <= n; i++) {
        const Vec2 target = i < n ? pts[i] : (first >= 0 ? jpos(g, first) : pts[0]);
        if (cur < 0) {
            if (i == n) break;
            cur = free_junction(g, target, CITYPLAN_ROAD_RESIDENTIAL);
            if (first < 0) first = cur;
            continue;
        }
        cur = lay_through(g, cur, target, CITYPLAN_ROAD_RESIDENTIAL, street, 10.0f);
        if (cur < 0) continue;
        const Vec2 at = jpos(g, cur), out = vec2_normalise(at, vec2(1.0f, 0.0f));
        push_seed(g, cur, out, style_at(g, vec2_add(at, vec2_scale(out, 20.0f)), STYLE_GRID), 0);
        if (rng_float01(&g->rng) < 0.6f) push_seed(g, cur, vec2_scale(out, -1.0f), STYLE_CORE, 1);
    }
}

/* Dead ends of streets past the core: a footpath on to the nearest road, if one is near. */
static void add_paths(CityGen *g)
{
    CityPlan *p = g->plan;
    const int street = g->streets++;
    const int count = p->junction_count;   /* paths make junctions: not walked again */
    for (int j = 0; j < count; j++) {
        int roads[1];
        if (p->junctions[j].degree != 1 || vec2_length(jpos(g, j)) < g->core_r || incident(g, j, roads, 1) != 1) continue;
        const CityRoad *r = &p->roads[roads[0]];
        if (r->kind != CITYPLAN_ROAD_RESIDENTIAL) continue;
        const Vec2 dir = vec2_normalise(vec2_sub(jpos(g, j), jpos(g, r->a == j ? r->b : r->a)), vec2(1.0f, 0.0f));
        Laid l;
        (void)lay(g, j, vec2_add(jpos(g, j), vec2_scale(dir, PATH_REACH)), CITYPLAN_ROAD_PATH, street, 15.0f, true, &l);
    }
}

/* Where the industrial district goes: towards the coast, or along a main
 * road that is not the one through the core. */
static Vec2 industry_direction(CityGen *g, const Vec2 *dirs, int count, int m0, int m1)
{
    if (g->desc->has_coast) return vec2_normalise(g->desc->coast, dirs[0]);
    if (count <= 2) return vec2_perp(dirs[m0]);
    int pick = rng_range(&g->rng, 0, count);
    while (pick == m0 || pick == m1) pick = (pick + 1) % count;
    return dirs[pick];
}

void cp_roads_build(CityGen *g)
{
    int ring[8];
    Vec2 dirs[CITYPLAN_MAX_ARRIVALS];
    g->square_street = g->streets++;
    const int n = build_square(g, ring);
    if (n <= 0) return;   /* never below 0, but ring[0] is read below only when it is filled */
    const int count = arrival_dirs(g, dirs);
    int m0 = 0, m1 = count > 1 ? 1 : 0;   /* the main road through: the two most opposite */
    for (int i = 0; i < count; i++) {
        for (int k = i + 1; k < count; k++) {
            if (vec2_dot(dirs[i], dirs[k]) < vec2_dot(dirs[m0], dirs[m1])) {
                m0 = i;
                m1 = k;
            }
        }
    }
    g->industry_dir = industry_direction(g, dirs, count, m0, m1);
    g->industry_cos = SDL_cosf(INDUSTRY_HALF);
    g->industry_r0 = SDL_max(g->core_r * 1.8f, g->radius * 0.45f);
    for (int i = 0; i < count; i++) {
        int start = ring[0];
        for (int k = 1; k < n; k++) {
            if (vec2_dot(jpos(g, ring[k]), dirs[i]) > vec2_dot(jpos(g, start), dirs[i])) start = ring[k];
        }
        const int street = g->streets++;
        if (i == m0) g->main_street[0] = street;
        if (i == m1 && count > 1) g->main_street[1] = street;
        lay_main(g, start, dirs[i], street, i == m0 || i == m1);
    }
    build_core_ring(g);
    for (int i = 0; i < n; i++) push_seed(g, ring[i], vec2_normalise(jpos(g, ring[i]), vec2(1.0f, 0.0f)), STYLE_CORE, 0);
    grow_all(g);
    add_paths(g);
}
