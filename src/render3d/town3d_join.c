/* =============================================================================
 * render3d/town3d_join.c: THE JOIN, a plan's lots to buildings (see
 * render3d/town3d.h, section 1)
 *
 * Pure: it reads the plan and writes the Town3Join, nothing else (no GPU,
 * no clock, no allocation), so tests/test_town3d.c runs it headless and two
 * runs give the same bytes.
 *
 * IN THREE STEPS:
 *   1. LINKS. A lot whose END wall is shared (CITYPLAN_ATTACHED_END) is
 *      linked to the lot beyond that wall: the one that holds a point just
 *      past its front edge's second corner (cityplan_lot_at), when that lot
 *      faces the same road on the same side, has the same use, shares its
 *      START wall, and its front edge starts where this one's ends and
 *      runs the same way. The links make CHAINS of lots.
 *   2. GROUPS. Each chain, from its first lot, is cut into groups that are
 *      built as one: semi-detached halves two by two, terraced houses into
 *      rows of at most TOWN3_ROW_LOTS (as even as can be), shops into
 *      parades of at most TOWN3_PARADE_LOTS; every other use one lot a
 *      building. A group also ends where the fronts stop being in line
 *      (a street that bends). A group of one lot keeps the lot's polygon;
 *      a group of several gets ONE four-cornered lot: the front from the
 *      first lot's first corner to the last lot's second, as deep as the
 *      shallowest of them (so it stays inside their union), its sides along
 *      the end lots' side walls.
 *   3. FENCES. For each edge of each building's lot, a point just outside
 *      its middle: when that lies in another building's lot with a lower
 *      number, that building fences the edge, so this one leaves it
 *      (Building3Lot.shared_edges).
 * ============================================================================= */

#include "render3d/town3d.h"

#include <SDL3/SDL.h>

/* The join's numbers, metres and cosines. */
static const float LINK_GAP   = 0.6f;    /* the most a front edge may end from the next one's start */
static const float LINK_PROBE = 1.0f;    /* the point probed past a front's second corner, in from the road */
static const float IN_LINE    = 0.985f;  /* fronts in one group: at most about 10 degrees apart */
static const float FRONT_OFF  = 0.6f;    /* ... and no front corner farther than this from the group's front line */
static const float MIN_DEPTH  = 3.0f;    /* a group shallower than this is not joined */
static const float FENCE_PROBE = 0.5f;   /* how far outside an edge its neighbour is looked for */

bool town3_building_use(CityLotUse use, Building3Use *out, Building3Civic *civic)
{
    Building3Civic kind = BUILDING3_CIVIC_ANY;
    Building3Use b;
    switch (use) {
    case CITYPLAN_USE_DETACHED:       b = BUILDING3_DETACHED; break;
    case CITYPLAN_USE_SEMI:           b = BUILDING3_SEMI; break;
    case CITYPLAN_USE_TERRACE:        b = BUILDING3_TERRACE; break;
    case CITYPLAN_USE_APARTMENTS:     b = BUILDING3_APARTMENTS; break;
    case CITYPLAN_USE_SHOP:           b = BUILDING3_SHOP; break;
    case CITYPLAN_USE_OFFICE:         b = BUILDING3_OFFICE; break;
    case CITYPLAN_USE_CHURCH:         b = BUILDING3_CIVIC; kind = BUILDING3_CIVIC_CHURCH; break;
    case CITYPLAN_USE_HALL:           b = BUILDING3_CIVIC; kind = BUILDING3_CIVIC_HALL; break;
    case CITYPLAN_USE_SCHOOL:         b = BUILDING3_CIVIC; kind = BUILDING3_CIVIC_SCHOOL; break;
    case CITYPLAN_USE_LIGHT_INDUSTRY: b = BUILDING3_WORKSHOP; break;
    case CITYPLAN_USE_WAREHOUSE:      b = BUILDING3_WAREHOUSE; break;
    case CITYPLAN_USE_HEAVY_INDUSTRY: b = BUILDING3_HEAVY; break;
    default:                          return false;   /* a park, the square, a car park, allotments */
    }
    if (out != NULL) *out = b;
    if (civic != NULL) *civic = kind;
    return true;
}

/* True when lot 'l' gets a building (a use with one, and storeys). */
static bool builds(const CityLot *l)
{
    return l->storeys > 0 && town3_building_use(l->use, NULL, NULL);
}

/* The unit direction of a lot's front edge (corners[0] to [1]). */
static Vec2 front_dir(const CityLot *l)
{
    return vec2_normalise(vec2_sub(l->corners[1], l->corners[0]), vec2(1.0f, 0.0f));
}

/* Into the lot from its front edge: the front's left (the lots go round anticlockwise). */
static Vec2 inward(Vec2 dir)
{
    return vec2(-dir.y, dir.x);
}

/* ---- 1. Links --------------------------------------------------------------------- */

/* The lot beyond lot i's END wall, or -1. */
static int link_of(const CityPlan *plan, int i)
{
    const CityLot *a = &plan->lots[i];
    if ((a->attached & CITYPLAN_ATTACHED_END) == 0 || !builds(a)) return -1;
    const Vec2 dir = front_dir(a);
    const Vec2 probe = vec2_add(vec2_add(a->corners[1], vec2_scale(dir, LINK_PROBE)), vec2_scale(inward(dir), LINK_PROBE));
    const int j = cityplan_lot_at(plan, probe);
    if (j < 0 || j == i) return -1;
    const CityLot *b = &plan->lots[j];
    if (b->road != a->road || b->side != a->side || b->use != a->use || (b->attached & CITYPLAN_ATTACHED_START) == 0 || !builds(b)) {
        return -1;
    }
    if (vec2_length(vec2_sub(b->corners[0], a->corners[1])) > LINK_GAP || vec2_dot(front_dir(b), dir) < IN_LINE) return -1;
    return j;
}

/* Fills out->next and out->has_prev. A link to a lot that is already some
 * lot's next is refused, so every chain is a simple run. */
static void make_links(const CityPlan *plan, Town3Join *out)
{
    for (int i = 0; i < plan->lot_count; i++) {
        out->next[i] = -1;
        out->has_prev[i] = 0;
    }
    for (int i = 0; i < plan->lot_count; i++) {
        const int j = link_of(plan, i);
        if (j < 0 || out->has_prev[j]) continue;
        out->next[i] = j;
        out->has_prev[j] = 1;
    }
}

/* ---- 2. Groups ---------------------------------------------------------------------- */

/* The most lots of 'use' built as one. */
static int group_most(CityLotUse use)
{
    switch (use) {
    case CITYPLAN_USE_SEMI:    return 2;
    case CITYPLAN_USE_TERRACE: return TOWN3_ROW_LOTS;
    case CITYPLAN_USE_SHOP:    return TOWN3_PARADE_LOTS;
    default:                   return 1;
    }
}

/* The point on the edge from 'a' to 'b' at depth 'want' behind the front
 * line through 'f0' with inward normal 'n' ('a' is at the front). */
static Vec2 at_depth(Vec2 a, Vec2 b, Vec2 f0, Vec2 n, float want)
{
    const float da = vec2_dot(vec2_sub(a, f0), n), db = vec2_dot(vec2_sub(b, f0), n);
    const float k = db - da > 1e-4f ? SDL_clamp((want - da) / (db - da), 0.0f, 1.0f) : 1.0f;
    return vec2_add(a, vec2_scale(vec2_sub(b, a), k));
}

/* The lot of a group of 'n' plan lots ('ids', in chain order) as one
 * four-cornered lot (out: 'q'). False when they are not in line or too
 * shallow to be one building. */
static bool group_quad(const CityPlan *plan, const int *ids, int n, Vec2 q[4])
{
    const CityLot *first = &plan->lots[ids[0]], *last = &plan->lots[ids[n - 1]];
    const Vec2 f0 = first->corners[0], f1 = last->corners[1];
    if (vec2_length(vec2_sub(f1, f0)) < 1.0f) return false;
    const Vec2 dir = vec2_normalise(vec2_sub(f1, f0), vec2(1.0f, 0.0f)), nrm = inward(dir);
    float depth = 1.0e9f;
    for (int k = 0; k < n; k++) {
        const CityLot *l = &plan->lots[ids[k]];
        if (SDL_fabsf(vec2_dot(vec2_sub(l->corners[0], f0), nrm)) > FRONT_OFF ||
            SDL_fabsf(vec2_dot(vec2_sub(l->corners[1], f0), nrm)) > FRONT_OFF) {
            return false;
        }
        for (int c = 2; c < l->corner_count; c++) depth = SDL_min(depth, vec2_dot(vec2_sub(l->corners[c], f0), nrm));
    }
    if (depth < MIN_DEPTH) return false;
    q[0] = f0;
    q[1] = f1;
    q[2] = at_depth(f1, last->corners[2], f0, nrm, depth);                         /* along the last lot's END wall */
    q[3] = at_depth(f0, first->corners[first->corner_count - 1], f0, nrm, depth);   /* along the first's START wall */
    return true;
}

/* Adds a building of the 'n' plan lots 'ids' to 'out'. */
static void add_building(const CityPlan *plan, const int *ids, int n, Town3Join *out)
{
    if (out->building_count >= TOWN3_MAX_BUILDINGS || out->lot_count + n > CITYPLAN_MAX_LOTS) return;
    const CityLot *first = &plan->lots[ids[0]];
    Town3Building *b = &out->buildings[out->building_count];
    SDL_memset(b, 0, sizeof *b);
    Building3Civic civic = BUILDING3_CIVIC_ANY;
    (void)town3_building_use(first->use, &b->lot.use, &civic);
    b->use = first->use;
    b->lot.civic = (Uint8)civic;
    b->lot.seed = (Uint64)first->seed;
    b->lot.front_edge = 0;
    b->lot.ground = 0.0f;
    Vec2 q[4];
    if (n > 1 && group_quad(plan, ids, n, q)) {
        for (int c = 0; c < 4; c++) b->lot.corners[c] = (Building3Corner){ q[c].x, q[c].y };
        b->lot.corner_count = 4;
    } else {
        n = 1;   /* not joinable after all: the first lot alone (the caller goes on from the next) */
        for (int c = 0; c < first->corner_count && c < BUILDING3_LOT_MAX_CORNERS; c++) {
            b->lot.corners[c] = (Building3Corner){ first->corners[c].x, first->corners[c].y };
        }
        b->lot.corner_count = SDL_min(first->corner_count, BUILDING3_LOT_MAX_CORNERS);
    }
    if (n == 1 && b->lot.use == BUILDING3_SEMI) b->lot.use = BUILDING3_DETACHED;   /* half a pair, alone: one house */
    b->first_lot = out->lot_count;
    b->lot_count = n;
    for (int k = 0; k < n; k++) {
        out->lots[out->lot_count++] = ids[k];
        out->lot_building[ids[k]] = out->building_count;
    }
    out->building_count++;
}

/* The chain from lot 'start' into 'ids' (room for CITYPLAN_MAX_LOTS); returns its length. */
static int chain_from(const Town3Join *out, int start, int *ids)
{
    int n = 0;
    for (int i = start; i >= 0 && n < CITYPLAN_MAX_LOTS; i = out->next[i]) ids[n++] = i;
    return n;
}

/* Cuts a chain of 'n' lots into groups and adds a building for each. */
static void add_chain(const CityPlan *plan, const int *ids, int n, Town3Join *out)
{
    const int most = group_most(plan->lots[ids[0]].use);
    const int groups = (n + most - 1) / most;
    int at = 0;
    for (int g = 0; g < groups && at < n; g++) {
        int size = (n - at + (groups - g) - 1) / (groups - g);   /* as even as can be: the rest over the groups left */
        if (most == 2) size = SDL_min(2, n - at);                /* semi-detached: strictly two by two */
        int k = 1;   /* the run in line from 'at' */
        const Vec2 d0 = front_dir(&plan->lots[ids[at]]);
        while (k < size && vec2_dot(front_dir(&plan->lots[ids[at + k]]), d0) >= IN_LINE) k++;
        const int before = out->building_count;
        add_building(plan, &ids[at], k, out);
        at += out->building_count > before ? out->buildings[out->building_count - 1].lot_count : k;
    }
    while (at < n) {   /* what the groups left (a bend cut one short) */
        const int before = out->building_count;
        add_building(plan, &ids[at], 1, out);
        if (out->building_count == before) return;   /* full */
        at++;
    }
}

/* ---- 3. Fences ---------------------------------------------------------------------- */

static void mark_shared_edges(const CityPlan *plan, Town3Join *out)
{
    for (int b = 0; b < out->building_count; b++) {
        Building3Lot *lot = &out->buildings[b].lot;
        lot->shared_edges = 0;
        float area2 = 0.0f;   /* twice the signed area: which way round the corners go */
        for (int c = 0; c < lot->corner_count; c++) {
            const Building3Corner p = lot->corners[c], q = lot->corners[(c + 1) % lot->corner_count];
            area2 += p.x * q.z - q.x * p.z;
        }
        const float out_sign = area2 >= 0.0f ? 1.0f : -1.0f;   /* anticlockwise: outside is on the right */
        for (int c = 0; c < lot->corner_count; c++) {
            const Building3Corner p = lot->corners[c], q = lot->corners[(c + 1) % lot->corner_count];
            const Vec2 e = vec2_normalise(vec2(q.x - p.x, q.z - p.z), vec2(1.0f, 0.0f));
            const Vec2 o = vec2_scale(vec2(e.y, -e.x), out_sign * FENCE_PROBE);
            const int l = cityplan_lot_at(plan, vec2((p.x + q.x) * 0.5f + o.x, (p.z + q.z) * 0.5f + o.y));
            if (l < 0) continue;
            const int other = out->lot_building[l];
            if (other >= 0 && other < b) lot->shared_edges |= (Uint8)(1u << c);
        }
    }
}

int town3_join(const CityPlan *plan, Town3Join *out)
{
    SDL_memset(out, 0, sizeof *out);   /* every byte, padding too: two joins of one plan compare equal */
    if (plan == NULL) return 0;
    for (int i = 0; i < CITYPLAN_MAX_LOTS; i++) out->lot_building[i] = -1;
    make_links(plan, out);
    int *ids = out->chain;   /* one chain at a time: the join's own scratch (too big for the stack) */
    for (int i = 0; i < plan->lot_count; i++) {
        if (!builds(&plan->lots[i]) || out->has_prev[i]) continue;   /* no building, or inside a chain */
        const int n = chain_from(out, i, ids);
        add_chain(plan, ids, n, out);
    }
    for (int i = 0; i < plan->lot_count; i++) {   /* a lot no chain reached (links in a ring): alone */
        if (builds(&plan->lots[i]) && out->lot_building[i] < 0) add_building(plan, &i, 1, out);
    }
    mark_shared_edges(plan, out);
    return out->building_count;
}
