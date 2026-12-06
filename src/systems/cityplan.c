/* =============================================================================
 * systems/cityplan.c: a town's plan from a seed: the public half
 *
 * cityplan_generate checks the description, works out the numbers the
 * steps share (CityGen: the radius, the old core's, the target) and runs
 * the steps in a town's order: roads (cityplan_roads.c), lots
 * (cityplan_lots.c), then the finish (cityplan_graph.c: streets nothing
 * fronts removed, blocks, the lookup grid). The rest of this file answers
 * questions about a plan already made: accessors, a lot's centre and area,
 * the road nearest a point, the lot under one, and the names.
 *
 * The plan is the caller's (systems/cityplan.h); everything here only
 * reads it, except cityplan_generate, which writes it whole.
 * ============================================================================= */

#include "systems/cityplan_internal.h"

#include <SDL3/SDL.h>
#include "core/hash.h"

/* Each road kind's carriageway, pavement and the clearance its centre line
 * keeps from roads it does not meet (metres). */
const CityKindRule CP_KINDS[CITYPLAN_ROAD_KIND_COUNT] = {
    [CITYPLAN_ROAD_ARTERIAL]    = { 9.0f, 2.5f, 26.0f },
    [CITYPLAN_ROAD_HIGH_STREET] = { 8.0f, 3.5f, 20.0f },
    [CITYPLAN_ROAD_RESIDENTIAL] = { 6.0f, 2.0f, 26.0f },
    [CITYPLAN_ROAD_LANE]        = { 4.5f, 1.0f, 15.0f },
    [CITYPLAN_ROAD_INDUSTRIAL]  = { 8.0f, 1.5f, 45.0f },
    [CITYPLAN_ROAD_PATH]        = { 2.5f, 0.0f, 8.0f },
};

/* What each size means when the description leaves radius or target at 0. */
static const float SIZE_RADIUS[CITYPLAN_SIZE_COUNT] = { 350.0f, 800.0f, 1300.0f, 2000.0f };
static const int   SIZE_TARGET[CITYPLAN_SIZE_COUNT] = { 250, 2000, 5000, CITYPLAN_MAX_LOTS };

static const float DEFAULT_GRADE     = 0.12f;
static const float DEFAULT_LOT_SLOPE = 0.2f;
static const float CORE_SHARE        = 0.17f;    /* the old core's radius, a share of the town's ... */
static const float CORE_MIN          = 70.0f;    /* ... kept between these, metres */
static const float CORE_MAX          = 260.0f;

CityPlanDesc cityplan_desc_default(Uint64 seed)
{
    CityPlanDesc d;
    SDL_zero(d);   /* every field 0, NULL or false, the padding too */
    d.seed = seed;
    d.size = CITYPLAN_SIZE_TOWN;
    d.max_grade = DEFAULT_GRADE;
    d.max_lot_slope = DEFAULT_LOT_SLOPE;
    return d;
}

/* The description's numbers, checked: false when they cannot be made. */
static bool desc_numbers(const CityPlanDesc *desc, float *radius, int *target)
{
    if ((int)desc->size < 0 || (int)desc->size >= CITYPLAN_SIZE_COUNT) return false;
    if (desc->target_buildings < 0 || desc->arrival_count < 0 || desc->arrival_count > CITYPLAN_MAX_ARRIVALS) return false;
    *radius = desc->radius > 0.0f ? desc->radius : SIZE_RADIUS[desc->size];
    if (!(*radius >= CITYPLAN_RADIUS_MIN && *radius <= CITYPLAN_RADIUS_MAX)) return false;   /* a NaN fails too */
    *target = desc->target_buildings > 0 ? desc->target_buildings : SIZE_TARGET[desc->size];
    return true;
}

bool cityplan_generate(const CityPlanDesc *desc, CityPlan *plan)
{
    if (plan == NULL) return false;
    SDL_memset(plan, 0, sizeof *plan);   /* sizeof *plan: the whole plan, padding included, so two plans compare as bytes */
    float radius;
    int target;
    if (desc == NULL || !desc_numbers(desc, &radius, &target)) return false;

    CityGen g;
    SDL_zero(g);
    g.desc = desc;
    g.plan = plan;
    g.radius = radius;
    g.core_r = SDL_clamp(radius * CORE_SHARE, CORE_MIN, CORE_MAX);
    g.build_r = radius;
    g.target = target;
    g.main_street[0] = g.main_street[1] = -1;
    g.max_grade = desc->max_grade > 0.0f ? desc->max_grade : DEFAULT_GRADE;
    g.max_lot_slope = desc->max_lot_slope > 0.0f ? desc->max_lot_slope : DEFAULT_LOT_SLOPE;
    rng_seed(&g.rng, desc->seed, 0x63697479u);   /* "city": a stream of its own */

    plan->seed = desc->seed;
    plan->radius = radius;
    plan->core_radius = g.core_r;
    cp_grid_reset(plan, radius);
    cp_roads_build(&g);
    plan->industry_dir = g.industry_dir;
    cp_lots_place(&g);
    cp_graph_finish(&g);
    return true;
}

/* ---- The ground and the district ------------------------------------------ */

bool cp_water(const CityGen *g, Vec2 p)
{
    return g->desc->water != NULL && g->desc->water(g->desc->water_ctx, p.x, p.y);
}

float cp_height(const CityGen *g, Vec2 p)
{
    return g->desc->height != NULL ? g->desc->height(g->desc->height_ctx, p.x, p.y) : 0.0f;
}

bool cp_in_industry(const CityGen *g, Vec2 p)
{
    const float r = vec2_length(p);
    return r >= g->industry_r0 && vec2_dot(p, g->industry_dir) >= r * g->industry_cos;
}

float cp_hash(const CityGen *g, int salt, int i, int j)
{
    return hash_lattice01(g->plan->seed, salt, i, j);
}

/* ---- Accessors ------------------------------------------------------------- */

const CityJunction *cityplan_junction(const CityPlan *plan, int i)
{
    return (plan != NULL && i >= 0 && i < plan->junction_count) ? &plan->junctions[i] : NULL;
}

const CityRoad *cityplan_road(const CityPlan *plan, int i)
{
    return (plan != NULL && i >= 0 && i < plan->road_count) ? &plan->roads[i] : NULL;
}

const CityBlock *cityplan_block(const CityPlan *plan, int i)
{
    return (plan != NULL && i >= 0 && i < plan->block_count) ? &plan->blocks[i] : NULL;
}

const CityLot *cityplan_lot(const CityPlan *plan, int i)
{
    return (plan != NULL && i >= 0 && i < plan->lot_count) ? &plan->lots[i] : NULL;
}

int cityplan_block_polygon(const CityPlan *plan, int i, Vec2 *out, int max)
{
    const CityBlock *b = cityplan_block(plan, i);
    if (b == NULL || out == NULL) return 0;
    const int n = SDL_min(b->count, max);
    for (int k = 0; k < n; k++) out[k] = plan->junctions[plan->block_corners[b->first + k]].pos;
    return n;
}

int cityplan_lot_polygon(const CityPlan *plan, int i, Vec2 out[CITYPLAN_LOT_CORNERS])
{
    const CityLot *lot = cityplan_lot(plan, i);
    if (lot == NULL || out == NULL) return 0;
    for (int k = 0; k < lot->corner_count; k++) out[k] = lot->corners[k];
    return lot->corner_count;
}

/* ---- A lot's shape ---------------------------------------------------------- */

float cityplan_lot_area(const CityLot *lot)
{
    float a2 = 0.0f;   /* twice the area: the shoelace sum */
    for (int i = 0; i < lot->corner_count; i++) a2 += vec2_cross(lot->corners[i], lot->corners[(i + 1) % lot->corner_count]);
    return a2 * 0.5f;
}

Vec2 cityplan_lot_centre(const CityLot *lot)
{
    float a2 = 0.0f;
    Vec2 c = vec2(0.0f, 0.0f);
    for (int i = 0; i < lot->corner_count; i++) {
        const Vec2 a = lot->corners[i], b = lot->corners[(i + 1) % lot->corner_count];
        const float cr = vec2_cross(a, b);
        a2 += cr;
        c = vec2_add(c, vec2_scale(vec2_add(a, b), cr));
    }
    if (SDL_fabsf(a2) < 1e-6f) return lot->corner_count > 0 ? lot->corners[0] : c;
    return vec2_scale(c, 1.0f / (3.0f * a2));
}

float cityplan_lot_frontage(const CityLot *lot)
{
    return lot->corner_count >= 2 ? vec2_length(vec2_sub(lot->corners[1], lot->corners[0])) : 0.0f;
}

float cityplan_lot_depth(const CityLot *lot)
{
    if (lot->corner_count < 3) return 0.0f;
    const Vec2 a = lot->corners[0], e = vec2_sub(lot->corners[1], a);
    const float len = vec2_length(e);
    if (len < 1e-6f) return 0.0f;
    float deepest = 0.0f;   /* how far each corner is from the front edge's line */
    for (int i = 2; i < lot->corner_count; i++) deepest = SDL_max(deepest, vec2_cross(e, vec2_sub(lot->corners[i], a)) / len);
    return deepest;
}

/* ---- Questions about places ------------------------------------------------ */

/* The nearest road to p among the grid cells round it, 'half' metres each way. */
static int nearest_in_box(const CityPlan *plan, Vec2 p, float half, float *best)
{
    int x0, y0, x1, y1;
    cp_grid_cells(plan, vec2(p.x - half, p.y - half), vec2(p.x + half, p.y + half), &x0, &y0, &x1, &y1);
    int found = -1;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            for (int e = plan->grid_head[y * CITYPLAN_GRID + x]; e >= 0; e = plan->grid_next[e]) {
                const int r = plan->grid_item[e];
                if (r >= CITYPLAN_MAX_ROADS) continue;   /* a lot */
                const float d = segment_point_distance(plan->junctions[plan->roads[r].a].pos, plan->junctions[plan->roads[r].b].pos, p);
                if (d < *best || (d == *best && r < found)) {
                    *best = d;
                    found = r;
                }
            }
        }
    }
    return found;
}

int cityplan_road_at(const CityPlan *plan, Vec2 p, float *distance)
{
    if (plan == NULL || plan->road_count == 0) return -1;
    float best = 1e30f;
    int found = -1;
    if (!plan->grid_overflow) {
        /* A road whose line is within 'half' of p has its box in the cells
         * searched, so a nearest found within 'half' is the nearest of all.
         * The box doubles from one cell each way to the whole grid; a power of
         * two times the cell is exact, so it is counted in whole cells. */
        for (int cells = 1; cells < CITYPLAN_GRID * 2; cells *= 2) {
            const float half = plan->grid_cell * (float)cells;
            best = 1e30f;
            found = nearest_in_box(plan, p, half, &best);
            if (found >= 0 && best <= half) break;
        }
    }
    if (found < 0 || plan->grid_overflow) {
        best = 1e30f;
        for (int r = 0; r < plan->road_count; r++) {
            const float d = segment_point_distance(plan->junctions[plan->roads[r].a].pos, plan->junctions[plan->roads[r].b].pos, p);
            if (d < best) {
                best = d;
                found = r;
            }
        }
    }
    if (distance != NULL) *distance = best;
    return found;
}

int cityplan_lot_at(const CityPlan *plan, Vec2 p)
{
    if (plan == NULL) return -1;
    if (plan->grid_overflow) {
        for (int l = 0; l < plan->lot_count; l++) {
            if (cp_point_in_convex(plan->lots[l].corners, plan->lots[l].corner_count, p)) return l;
        }
        return -1;
    }
    const float inv = 1.0f / plan->grid_cell;
    const int x = (int)SDL_floorf((p.x - plan->grid_origin.x) * inv), y = (int)SDL_floorf((p.y - plan->grid_origin.y) * inv);
    if (x < 0 || y < 0 || x >= CITYPLAN_GRID || y >= CITYPLAN_GRID) return -1;
    int found = -1;   /* the lowest number, should two lots share an edge p lies on */
    for (int e = plan->grid_head[y * CITYPLAN_GRID + x]; e >= 0; e = plan->grid_next[e]) {
        const int l = plan->grid_item[e] - CITYPLAN_MAX_ROADS;
        if (l < 0 || (found >= 0 && l > found)) continue;
        if (cp_point_in_convex(plan->lots[l].corners, plan->lots[l].corner_count, p)) found = l;
    }
    return found;
}

/* ---- Uses and names --------------------------------------------------------- */

bool cityplan_use_has_building(CityLotUse use)
{
    return (int)use >= 0 && use < CITYPLAN_USE_COUNT && use != CITYPLAN_USE_PARK && use != CITYPLAN_USE_SQUARE &&
           use != CITYPLAN_USE_CAR_PARK && use != CITYPLAN_USE_ALLOTMENT;
}

bool cityplan_use_is_civic(CityLotUse use)
{
    return use == CITYPLAN_USE_CHURCH || use == CITYPLAN_USE_HALL || use == CITYPLAN_USE_SCHOOL;
}

bool cityplan_use_is_industry(CityLotUse use)
{
    return use == CITYPLAN_USE_LIGHT_INDUSTRY || use == CITYPLAN_USE_WAREHOUSE || use == CITYPLAN_USE_HEAVY_INDUSTRY;
}

const char *cityplan_use_name(CityLotUse use)
{
    static const char *const NAMES[CITYPLAN_USE_COUNT] = {
        "DETACHED", "SEMI-DETACHED", "TERRACE", "APARTMENTS", "SHOP", "OFFICE", "CHURCH", "HALL", "SCHOOL",
        "LIGHT INDUSTRY", "WAREHOUSE", "HEAVY INDUSTRY", "PARK", "SQUARE", "CAR PARK", "ALLOTMENT",
    };
    return ((int)use >= 0 && use < CITYPLAN_USE_COUNT) ? NAMES[use] : "?";
}

const char *cityplan_road_kind_name(CityRoadKind kind)
{
    static const char *const NAMES[CITYPLAN_ROAD_KIND_COUNT] = { "MAIN ROAD", "HIGH STREET", "STREET", "LANE", "INDUSTRIAL ROAD", "PATH" };
    return ((int)kind >= 0 && kind < CITYPLAN_ROAD_KIND_COUNT) ? NAMES[kind] : "?";
}
