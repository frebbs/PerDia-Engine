/* =============================================================================
 * systems/cityplan_graph.c: the town plan's geometry, its lookup grid, and
 * the last step: streets nothing fronts removed, the blocks found
 *
 * GEOMETRY. Segments that cross, the distance between two segments, convex
 * polygons that overlap (the separating axis test: two convex shapes are
 * apart exactly when some edge's outward direction has one shape's shadow
 * wholly beyond the other's), a point in a convex polygon.
 *
 * THE LOOKUP GRID. CITYPLAN_GRID x CITYPLAN_GRID square cells over the
 * town; a road or a lot is written into every cell its box touches, as an
 * entry of a linked list kept in two fixed arrays (grid_item, grid_next:
 * each cell's head is the first entry's index, each entry the next's).
 * "What is near here?" then looks at a few cells instead of every thing. A
 * thing met in two cells is reported once: each query has a number (the
 * stamp), and a thing is marked with it when it is first reported. Entries
 * are never removed: a road cut in two keeps its old, longer entry, which
 * only makes the grid answer a little more than needed (the callers test
 * the real shapes). Should the entries run out, every query answers with
 * every thing: slower, never wrong.
 *
 * THE BLOCKS. The roads form a planar graph (they meet only at junctions),
 * so the areas they enclose are its FACES. Each road is two HALF-EDGES,
 * one each way; at every junction the half-edges leaving it are sorted
 * by angle, anticlockwise. Walking a face with it on the left: from a
 * half-edge arriving at junction v, the next is the one leaving v just
 * clockwise of the way back. A walk that comes round with a positive area
 * (anticlockwise) is a block; the one with a negative area is the open
 * land round the town.
 * ============================================================================= */

#include "systems/cityplan_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"

/* ---- Geometry ------------------------------------------------------------- */

bool cp_segments_cross(Vec2 p, Vec2 q, Vec2 a, Vec2 b, float *t, float *u)
{
    const Vec2 r = vec2_sub(q, p), s = vec2_sub(b, a);
    const float den = vec2_cross(r, s);
    if (SDL_fabsf(den) < 1e-9f) return false;   /* parallel */
    const Vec2 ap = vec2_sub(a, p);
    const float tt = vec2_cross(ap, s) / den, uu = vec2_cross(ap, r) / den;
    if (tt < 0.0f || tt > 1.0f || uu < 0.0f || uu > 1.0f) return false;
    *t = tt;
    *u = uu;
    return true;
}

float cp_segment_distance(Vec2 p, Vec2 q, Vec2 a, Vec2 b)
{
    float t, u;
    if (cp_segments_cross(p, q, a, b, &t, &u)) return 0.0f;
    const float d0 = segment_point_distance(a, b, p), d1 = segment_point_distance(a, b, q);
    const float d2 = segment_point_distance(p, q, a), d3 = segment_point_distance(p, q, b);
    return SDL_min(SDL_min(d0, d1), SDL_min(d2, d3));
}

/* The shadows of polygons a and b on the outward directions of a's edges:
 * false when one of them separates the two by at least -tolerance. */
static bool overlap_on_edges(const Vec2 *a, int na, const Vec2 *b, int nb, float tolerance)
{
    for (int i = 0; i < na; i++) {
        const Vec2 e = vec2_sub(a[(i + 1) % na], a[i]);
        const float len = vec2_length(e);
        if (len < 1e-6f) continue;
        const Vec2 axis = vec2_scale(vec2(e.y, -e.x), 1.0f / len);   /* outward for an anticlockwise polygon */
        float a_lo = 1e30f, a_hi = -1e30f, b_lo = 1e30f, b_hi = -1e30f;
        for (int k = 0; k < na; k++) {
            const float d = vec2_dot(a[k], axis);
            a_lo = SDL_min(a_lo, d);
            a_hi = SDL_max(a_hi, d);
        }
        for (int k = 0; k < nb; k++) {
            const float d = vec2_dot(b[k], axis);
            b_lo = SDL_min(b_lo, d);
            b_hi = SDL_max(b_hi, d);
        }
        if (SDL_min(a_hi, b_hi) - SDL_max(a_lo, b_lo) <= tolerance) return false;
    }
    return true;
}

bool cp_convex_overlap(const Vec2 *a, int na, const Vec2 *b, int nb, float tolerance)
{
    return overlap_on_edges(a, na, b, nb, tolerance) && overlap_on_edges(b, nb, a, na, tolerance);
}

bool cp_point_in_convex(const Vec2 *poly, int n, Vec2 p)
{
    for (int i = 0; i < n; i++) {
        const Vec2 e = vec2_sub(poly[(i + 1) % n], poly[i]);
        if (vec2_cross(e, vec2_sub(p, poly[i])) < -1e-4f * vec2_length(e)) return false;
    }
    return n >= 3;
}

float cp_polygon_segment_distance(const Vec2 *poly, int n, Vec2 p, Vec2 q)
{
    if (cp_point_in_convex(poly, n, p) || cp_point_in_convex(poly, n, q)) return 0.0f;
    float best = 1e30f;
    for (int i = 0; i < n; i++) best = SDL_min(best, cp_segment_distance(p, q, poly[i], poly[(i + 1) % n]));
    return best;
}

float cp_road_reach(const CityRoad *r)
{
    return r->width * 0.5f + r->pavement;
}

/* ---- The lookup grid ------------------------------------------------------ */

void cp_grid_reset(CityPlan *plan, float radius)
{
    const float extent = radius + 160.0f;   /* room for lots and roads just past the edge */
    plan->grid_cell = SDL_max(2.0f * extent / (float)CITYPLAN_GRID, 32.0f);
    const float half = plan->grid_cell * (float)CITYPLAN_GRID * 0.5f;
    plan->grid_origin = vec2(-half, -half);
    for (int i = 0; i < CITYPLAN_GRID * CITYPLAN_GRID; i++) plan->grid_head[i] = -1;
    plan->grid_used = 0;
    plan->grid_overflow = false;
}

/* The grid column (or row) of 'cells', a place in cells from the grid's
 * corner, clamped to the grid: 0 .. CITYPLAN_GRID - 1. The comparisons come
 * before the float becomes an int, so a place far off the grid (or not a
 * number) never reaches the conversion, whose result would be undefined;
 * for a place from 0 up, truncating to int is rounding down. */
static int grid_index(float cells)
{
    if (!(cells >= 0.0f)) return 0;   /* also a NaN, for which every comparison is false */
    if (cells >= (float)(CITYPLAN_GRID - 1)) return CITYPLAN_GRID - 1;
    /* Already 0 .. CITYPLAN_GRID - 1; the clamp says it again on the int, for
     * clang's analyzer, which does not carry the float comparisons over the
     * conversion (and so would see grid_head read out of bounds). */
    const int index = (int)cells;
    return SDL_clamp(index, 0, CITYPLAN_GRID - 1);
}

void cp_grid_cells(const CityPlan *plan, Vec2 lo, Vec2 hi, int *x0, int *y0, int *x1, int *y1)
{
    const float inv = 1.0f / plan->grid_cell;
    *x0 = grid_index((lo.x - plan->grid_origin.x) * inv);
    *y0 = grid_index((lo.y - plan->grid_origin.y) * inv);
    *x1 = grid_index((hi.x - plan->grid_origin.x) * inv);
    *y1 = grid_index((hi.y - plan->grid_origin.y) * inv);
}

void cp_grid_add(CityPlan *plan, int item, Vec2 lo, Vec2 hi)
{
    int x0, y0, x1, y1;
    cp_grid_cells(plan, lo, hi, &x0, &y0, &x1, &y1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            if (plan->grid_used >= CITYPLAN_GRID_ENTRIES) {
                plan->grid_overflow = true;
                plan->full |= CITYPLAN_FULL_GRID;
                return;
            }
            const int cell = y * CITYPLAN_GRID + x, e = plan->grid_used++;
            plan->grid_item[e] = item;
            plan->grid_next[e] = plan->grid_head[cell];
            plan->grid_head[cell] = e;
        }
    }
}

int cp_grid_query(CityPlan *plan, Vec2 lo, Vec2 hi)
{
    int count = 0;
    if (plan->grid_overflow) {
        for (int r = 0; r < plan->road_count; r++) plan->found[count++] = r;
        for (int l = 0; l < plan->lot_count; l++) plan->found[count++] = CITYPLAN_MAX_ROADS + l;
        return count;
    }
    if (++plan->grid_stamp == 0) {   /* the counter wrapped: forget every mark */
        SDL_memset(plan->seen, 0, sizeof plan->seen);
        plan->grid_stamp = 1;
    }
    int x0, y0, x1, y1;
    cp_grid_cells(plan, lo, hi, &x0, &y0, &x1, &y1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            for (int e = plan->grid_head[y * CITYPLAN_GRID + x]; e >= 0; e = plan->grid_next[e]) {
                const int item = plan->grid_item[e];
                if (plan->seen[item] == plan->grid_stamp) continue;
                plan->seen[item] = plan->grid_stamp;
                plan->found[count++] = item;
            }
        }
    }
    return count;
}

void cp_grid_add_road(CityPlan *plan, int r)
{
    const CityRoad *road = &plan->roads[r];
    const Vec2 a = plan->junctions[road->a].pos, b = plan->junctions[road->b].pos;
    const float m = cp_road_reach(road);
    cp_grid_add(plan, r, vec2(SDL_min(a.x, b.x) - m, SDL_min(a.y, b.y) - m), vec2(SDL_max(a.x, b.x) + m, SDL_max(a.y, b.y) + m));
}

void cp_grid_add_lot(CityPlan *plan, int l)
{
    const CityLot *lot = &plan->lots[l];
    Vec2 lo = lot->corners[0], hi = lot->corners[0];
    for (int i = 1; i < lot->corner_count; i++) {
        lo = vec2(SDL_min(lo.x, lot->corners[i].x), SDL_min(lo.y, lot->corners[i].y));
        hi = vec2(SDL_max(hi.x, lot->corners[i].x), SDL_max(hi.y, lot->corners[i].y));
    }
    cp_grid_add(plan, CITYPLAN_MAX_ROADS + l, lo, hi);
}

/* ---- Removing what nothing fronts ------------------------------------------ */

static bool is_main_road(const CityRoad *r)
{
    return r->kind == CITYPLAN_ROAD_ARTERIAL || r->kind == CITYPLAN_ROAD_HIGH_STREET;
}

/* The junctions' degrees, counted again from the roads kept (keep[r] != 0). */
static void count_degrees(CityPlan *p, const int *keep)
{
    for (int j = 0; j < p->junction_count; j++) p->junctions[j].degree = 0;
    for (int r = 0; r < p->road_count; r++) {
        if (keep != NULL && !keep[r]) continue;
        p->junctions[p->roads[r].a].degree++;
        p->junctions[p->roads[r].b].degree++;
    }
}

/* When the target stopped the town early: the side streets past where the
 * fill reached that no lot fronts go, then dead ends nothing fronts, again
 * and again (removing one may make another a dead end). Main roads stay:
 * they lead on to other towns. Marks road_remap[r] 1 to keep, 0 to remove. */
static void prune(CityGen *g)
{
    CityPlan *p = g->plan;
    int *keep = p->road_remap;
    const float edge = g->fill_edge;
    for (int r = 0; r < p->road_count; r++) {
        const CityRoad *road = &p->roads[r];
        const Vec2 mid = vec2_scale(vec2_add(p->junctions[road->a].pos, p->junctions[road->b].pos), 0.5f);
        keep[r] = is_main_road(road) || p->road_lots[r] > 0 || vec2_length(mid) <= edge;
    }
    count_degrees(p, keep);
    for (bool changed = true; changed;) {
        changed = false;
        for (int r = 0; r < p->road_count; r++) {
            CityRoad *road = &p->roads[r];
            if (!keep[r] || is_main_road(road) || p->road_lots[r] > 0) continue;
            if (p->junctions[road->a].degree > 1 && p->junctions[road->b].degree > 1) continue;
            keep[r] = 0;
            p->junctions[road->a].degree--;
            p->junctions[road->b].degree--;
            changed = true;
        }
    }
}

/* Moves the roads kept (road_remap[r] != 0) and the junctions they use down
 * over the gaps, and points the roads and lots at their new numbers. */
static void compact(CityPlan *p)
{
    int n = 0;
    for (int r = 0; r < p->road_count; r++) {
        if (!p->road_remap[r]) {
            p->road_remap[r] = -1;
            continue;
        }
        p->road_remap[r] = n;
        p->roads[n++] = p->roads[r];   /* n <= r: a move down, never over a road still to be read */
    }
    p->road_count = n;
    for (int j = 0; j < p->junction_count; j++) p->remap[j] = -1;
    for (int r = 0; r < p->road_count; r++) p->remap[p->roads[r].a] = p->remap[p->roads[r].b] = 0;
    int m = 0;
    for (int j = 0; j < p->junction_count; j++) {
        if (p->remap[j] < 0) continue;
        p->remap[j] = m;
        p->junctions[m++] = p->junctions[j];
    }
    p->junction_count = m;
    for (int r = 0; r < p->road_count; r++) {
        p->roads[r].a = p->remap[p->roads[r].a];
        p->roads[r].b = p->remap[p->roads[r].b];
    }
    for (int l = 0; l < p->lot_count; l++) p->lots[l].road = p->road_remap[p->lots[l].road];
}

/* ---- The blocks ------------------------------------------------------------- */

/* Where half-edge h leaves from and goes to (h = road * 2: a to b; + 1: b to a). */
static int half_from(const CityPlan *p, int h)
{
    return (h & 1) ? p->roads[h >> 1].b : p->roads[h >> 1].a;
}
static int half_to(const CityPlan *p, int h)
{
    return (h & 1) ? p->roads[h >> 1].a : p->roads[h >> 1].b;
}

static int compare_keys(const void *x, const void *y)
{
    const CityPlanKey *a = x, *b = y;
    if (a->key != b->key) return a->key < b->key ? -1 : 1;
    return a->id - b->id;
}

/* Sorts the half-edges by the junction they leave and then by angle. */
static void sort_halves(CityPlan *p)
{
    const int halves = p->road_count * 2;
    /* At most CITYPLAN_MAX_JUNCTIONS (add_junction stops there); the clamp
     * says so where the junction_first[j + 1] below can see it. */
    const int junctions = SDL_min(p->junction_count, CITYPLAN_MAX_JUNCTIONS);
    for (int h = 0; h < halves; h++) {
        const Vec2 d = vec2_sub(p->junctions[half_to(p, h)].pos, p->junctions[half_from(p, h)].pos);
        /* The junction's number times 8 keeps each junction's half-edges together; the angle
         * (-pi .. pi, plus 4) orders them within it. */
        p->keys[h] = (CityPlanKey){ (float)half_from(p, h) * 8.0f + SDL_atan2f(d.y, d.x) + 4.0f, h };
    }
    sort_array(p->keys, (size_t)halves, sizeof p->keys[0], compare_keys);
    for (int j = 0; j <= junctions; j++) p->junction_first[j] = halves;
    for (int i = halves - 1; i >= 0; i--) {
        p->half_pos[p->keys[i].id] = i;
        p->junction_first[half_from(p, p->keys[i].id)] = i;
    }
    for (int j = junctions - 1; j >= 0; j--) {   /* a junction with no road starts where the next does */
        if (p->junction_first[j] == halves) p->junction_first[j] = p->junction_first[j + 1];
    }
}

/* The next half-edge round the face on h's left. */
static int half_next(const CityPlan *p, int h)
{
    const int v = half_to(p, h), back = p->half_pos[h ^ 1];
    const int first = p->junction_first[v], degree = p->junction_first[v + 1] - first;
    return p->keys[first + (back - first - 1 + degree) % degree].id;
}

/* Walks the face left of half-edge h, marking its half-edges with 'face'
 * and writing its corners into block_corners from 'start' (as many as fit).
 * Returns the corner count; '*area2' is twice its signed area and '*c' the
 * sum for its centroid. */
static int walk_face(CityPlan *p, int h, int face, int start, float *area2, Vec2 *c)
{
    int count = 0, e = h;
    *area2 = 0.0f;
    *c = vec2(0.0f, 0.0f);
    do {
        p->half_face[e] = face;
        const Vec2 a = p->junctions[half_from(p, e)].pos, b = p->junctions[half_to(p, e)].pos;
        const float cr = vec2_cross(a, b);
        *area2 += cr;
        *c = vec2_add(*c, vec2_scale(vec2_add(a, b), cr));
        const int at = start + count;   /* 'start' is a corner count, never negative; both bounds are checked, for clang's analyzer */
        if (at >= 0 && at < CITYPLAN_MAX_BLOCK_CORNERS) p->block_corners[at] = half_from(p, e);
        count++;
        e = half_next(p, e);
    } while (e != h && count <= 2 * p->road_count);
    return count;
}

static void find_blocks(CityPlan *p)
{
    const int halves = p->road_count * 2;
    sort_halves(p);
    for (int h = 0; h < halves; h++) p->half_face[h] = -2;   /* -2: not walked yet */
    for (int h = 0; h < halves; h++) {
        if (p->half_face[h] != -2) continue;
        float area2;
        Vec2 c;
        const int start = p->block_corner_count, face = p->block_count;
        const int count = walk_face(p, h, face, start, &area2, &c);
        const bool fits = start + count <= CITYPLAN_MAX_BLOCK_CORNERS && face < CITYPLAN_MAX_BLOCKS;
        if (area2 * 0.5f > 50.0f && fits) {
            p->blocks[face] = (CityBlock){ start, count, area2 * 0.5f, vec2_scale(c, 1.0f / (3.0f * area2)) };
            p->block_count++;
            p->block_corner_count += count;
            continue;
        }
        if (area2 * 0.5f > 50.0f) p->full |= CITYPLAN_FULL_BLOCKS;
        for (int e = h, k = 0; k < count; k++, e = half_next(p, e)) p->half_face[e] = -1;   /* open land, or no room */
    }
    for (int r = 0; r < p->road_count; r++) {
        p->roads[r].block_left = p->half_face[2 * r];
        p->roads[r].block_right = p->half_face[2 * r + 1];
    }
    for (int l = 0; l < p->lot_count; l++) {
        const CityLot *lot = &p->lots[l];
        p->lots[l].block = lot->road >= 0 ? p->half_face[2 * lot->road + lot->side] : -1;
    }
}

void cp_graph_finish(CityGen *g)
{
    CityPlan *p = g->plan;
    for (int r = 0; r < p->road_count; r++) p->road_lots[r] = 0;
    for (int l = 0; l < p->lot_count; l++) p->road_lots[p->lots[l].road]++;
    if (g->stopped) {
        prune(g);
    } else {
        for (int r = 0; r < p->road_count; r++) p->road_remap[r] = 1;
    }
    compact(p);
    count_degrees(p, NULL);
    find_blocks(p);
    cp_grid_reset(p, p->radius);
    for (int r = 0; r < p->road_count; r++) cp_grid_add_road(p, r);
    for (int l = 0; l < p->lot_count; l++) cp_grid_add_lot(p, l);
}
