/* =============================================================================
 * render3d/town3d_ground.c: a town's GROUND, chunk by chunk, and where its
 * lamps and trees stand (see render3d/town3d.h)
 *
 * Pure: it reads the plan and writes vertices or places, nothing else, so
 * the chunks' jobs run it on worker threads and the tests run it twice to
 * compare the bytes.
 *
 * THE LAYERS, a few centimetres apart so they never fight for a pixel: the
 * lots (coloured by use: gardens green, yards grey, the square paved in
 * flags), the carriageways (asphalt, run on past a junction by half their
 * width so the junction is filled), white dashes down the main roads, and
 * the PAVEMENTS, raised 15 cm on a kerb: a kerb stone along the road, the
 * paving behind it, the kerb's face down to the road, the pavement's back
 * edge down to the lots.
 *
 * THE CORNERS. At a junction each pavement must stop where it meets the
 * pavement of the road beside it, or it would run out into the other
 * road. Seen from the junction, the roads leaving it are sorted by their
 * direction; the pavement on the LEFT of a road ends where its kerb line
 * meets the kerb line of the next road anticlockwise (that road's right
 * kerb), and likewise on the right with the next one clockwise. A straight
 * road through a junction has its two kerb lines meet the other half's at
 * the junction itself; a dead end stops there too. The angles are compared
 * by a "pseudo-angle" (arithmetic only, no trigonometry), so the same plan
 * gives the same bytes on every machine.
 * ============================================================================= */

#include "render3d/town3d_internal.h"

#include <SDL3/SDL.h>
#include "core/sort.h"
#include "render3d/props3d.h"

/* Colours: art direction, so they stay in code. */
static const Color USE_GROUND[CITYPLAN_USE_COUNT] = {
    [CITYPLAN_USE_DETACHED]       = { 0.27f, 0.42f, 0.19f, 1.0f },
    [CITYPLAN_USE_SEMI]           = { 0.28f, 0.43f, 0.20f, 1.0f },
    [CITYPLAN_USE_TERRACE]        = { 0.30f, 0.40f, 0.22f, 1.0f },
    [CITYPLAN_USE_APARTMENTS]     = { 0.33f, 0.40f, 0.27f, 1.0f },
    [CITYPLAN_USE_SHOP]           = { 0.42f, 0.40f, 0.37f, 1.0f },
    [CITYPLAN_USE_OFFICE]         = { 0.44f, 0.43f, 0.41f, 1.0f },
    [CITYPLAN_USE_CHURCH]         = { 0.30f, 0.44f, 0.22f, 1.0f },
    [CITYPLAN_USE_HALL]           = { 0.47f, 0.45f, 0.40f, 1.0f },
    [CITYPLAN_USE_SCHOOL]         = { 0.31f, 0.50f, 0.22f, 1.0f },
    [CITYPLAN_USE_LIGHT_INDUSTRY] = { 0.40f, 0.39f, 0.37f, 1.0f },
    [CITYPLAN_USE_WAREHOUSE]      = { 0.37f, 0.37f, 0.36f, 1.0f },
    [CITYPLAN_USE_HEAVY_INDUSTRY] = { 0.33f, 0.31f, 0.29f, 1.0f },
    [CITYPLAN_USE_PARK]           = { 0.22f, 0.45f, 0.17f, 1.0f },
    [CITYPLAN_USE_SQUARE]         = { 0.62f, 0.58f, 0.52f, 1.0f },
    [CITYPLAN_USE_CAR_PARK]       = { 0.22f, 0.22f, 0.23f, 1.0f },
    [CITYPLAN_USE_ALLOTMENT]      = { 0.36f, 0.33f, 0.20f, 1.0f },
};
static const Color ASPHALT  = { 0.15f, 0.15f, 0.16f, 1.0f };
static const Color PAVING   = { 0.50f, 0.49f, 0.46f, 1.0f };
static const Color KERB     = { 0.62f, 0.61f, 0.58f, 1.0f };
static const Color PATH     = { 0.50f, 0.45f, 0.36f, 1.0f };
static const Color MARKING  = { 0.70f, 0.70f, 0.67f, 1.0f };

/* The ground's numbers, metres. */
static const float KERB_WIDTH = 0.2f;
static const float DASH = 3.0f, DASH_GAP = 6.0f, DASH_HALF = 0.07f;
static const float DASH_CLEAR = 4.0f;            /* no dashes this far into a junction of three roads or more */
static const float PARALLEL = 0.1f;               /* kerb lines this near parallel (a cross product) meet at the junction */

/* ---- Writing triangles -------------------------------------------------------- */

void town3_tri(Town3Writer *w, Vec3 a, Vec3 b, Vec3 c, Vec3 normal, Color color)
{
    if (w->count + 3 > w->capacity) {
        w->dropped += 3;
        return;
    }
    const Vec3 p[3] = { a, b, c };
    for (int k = 0; k < 3; k++) {
        Depth3Vertex *v = &w->out[w->count++];
        v->x = p[k].x - w->cx;
        v->y = p[k].y - town3_drop_at(w->drop, p[k].x, p[k].z);
        v->z = p[k].z - w->cz;
        v->nx = normal.x;
        v->ny = normal.y;
        v->nz = normal.z;
        v->r = color.r;
        v->g = color.g;
        v->b = color.b;
        v->emissive = 0.0f;
        v->pattern = w->material;
        v->see_through = 0.0f;
    }
}

void town3_quad(Town3Writer *w, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 normal, Color color)
{
    town3_tri(w, a, b, c, normal, color);
    town3_tri(w, a, c, d, normal, color);
}

/* A flat face at height y over the plan's point list (convex, either way round). */
static void flat_polygon(Town3Writer *w, const Vec2 *pts, int n, float y, Color color)
{
    /* The lit pass draws both sides of a face (no culling): the order round it does not matter. */
    for (int i = 1; i + 1 < n; i++) {
        const Vec3 a = vec3(pts[0].x, y, pts[0].y), b = vec3(pts[i].x, y, pts[i].y), c = vec3(pts[i + 1].x, y, pts[i + 1].y);
        town3_tri(w, a, b, c, vec3(0.0f, 1.0f, 0.0f), color);
    }
}

/* A flat band along the road from 'p' (its start, the town's frame) in
 * direction 'u' (length 1), from s0 to s1 along it and from o0 to o1 out to
 * its left ('n', length 1), at height y. */
static void band(Town3Writer *w, Vec2 p, Vec2 u, Vec2 n, float s0, float s1, float o0, float o1, float y, Color color)
{
    Vec2 q[4] = {
        vec2_add(p, vec2_add(vec2_scale(u, s0), vec2_scale(n, o0))), vec2_add(p, vec2_add(vec2_scale(u, s1), vec2_scale(n, o0))),
        vec2_add(p, vec2_add(vec2_scale(u, s1), vec2_scale(n, o1))), vec2_add(p, vec2_add(vec2_scale(u, s0), vec2_scale(n, o1))),
    };
    flat_polygon(w, q, 4, y, color);
}

/* An upright face along the road at offset 'o' from s0 to s1, from y0 up to
 * y1, facing 'face' (length 1, on the plane). */
static void wall(Town3Writer *w, Vec2 p, Vec2 u, Vec2 n, float s0, float s1, float o, float y0, float y1, Vec2 face, Color color)
{
    const Vec2 a = vec2_add(p, vec2_add(vec2_scale(u, s0), vec2_scale(n, o)));
    const Vec2 b = vec2_add(p, vec2_add(vec2_scale(u, s1), vec2_scale(n, o)));
    const Vec3 nrm = vec3(face.x, 0.0f, face.y);
    town3_quad(w, vec3(a.x, y0, a.y), vec3(b.x, y0, b.y), vec3(b.x, y1, b.y), vec3(a.x, y1, a.y), nrm, color);
}

/* ---- The corners ----------------------------------------------------------------- */

/* A direction's place round the circle, 0 .. 4 anticlockwise from +x, by
 * arithmetic alone (it grows with the angle; it is not the angle). */
static float pseudo_angle(Vec2 d)
{
    const float s = SDL_fabsf(d.x) + SDL_fabsf(d.y);
    if (s <= 0.0f) return 0.0f;
    const float p = d.x / s;   /* 1 at +x, -1 at -x */
    return d.y >= 0.0f ? 1.0f - p : 3.0f + p;
}

/* True for roads with a carriageway and kerbs (not a footpath). */
static bool kerbed(const CityRoad *r)
{
    return r->kind != CITYPLAN_ROAD_PATH;
}

/* Road r's unit direction from junction a to b, and its length. */
static Vec2 road_dir(const CityPlan *plan, const CityRoad *r, float *len)
{
    const Vec2 d = vec2_sub(plan->junctions[r->b].pos, plan->junctions[r->a].pos);
    *len = vec2_length(d);
    return vec2_normalise(d, vec2(1.0f, 0.0f));
}

/* Where the kerb line 'hu' metres to one side of u (sign +1: its left) meets
 * the kerb line 'hv' metres to the other side of v, both from the junction:
 * the distance along u. Parallel lines meet at the junction (0). */
static float kerb_meet(Vec2 u, float hu, float su, Vec2 v, float hv, float sv)
{
    const float den = vec2_cross(u, v);
    if (SDL_fabsf(den) < PARALLEL) return 0.0f;
    /* J + u t + L(u) hu su = J + v s + L(v) hv sv, with L(v) = (-v.y, v.x): solve for t. */
    const Vec2 c = vec2_sub(vec2_scale(vec2(-v.y, v.x), hv * sv), vec2_scale(vec2(-u.y, u.x), hu * su));
    return vec2_cross(c, v) / den;
}

/* By junction, then anticlockwise; equal ones by road and end (so the order is the same every time). */
static int compare_ends(const void *a, const void *b)
{
    const Town3End *x = a, *y = b;
    if (x->junction != y->junction) return x->junction < y->junction ? -1 : 1;
    if (x->angle != y->angle) return x->angle < y->angle ? -1 : 1;
    return x->road != y->road ? (x->road < y->road ? -1 : 1) : (x->end - y->end);
}

/* The corners at one junction, its 'n' ends sorted anticlockwise in 'ends'. */
static void corners_at(const CityPlan *plan, const Town3End *ends, int n, Town3Corners *c)
{
    for (int k = 0; k < n; k++) {
        const CityRoad *r = &plan->roads[ends[k].road];
        float len;
        Vec2 u = road_dir(plan, r, &len);
        if (ends[k].end == 1) u = vec2_scale(u, -1.0f);
        const float hu = r->width * 0.5f;
        float left = 0.0f, right = 0.0f;
        if (n > 1) {
            const Town3End *ccw = &ends[(k + 1) % n], *cw = &ends[(k + n - 1) % n];
            const CityRoad *rl = &plan->roads[ccw->road], *rr = &plan->roads[cw->road];
            float l2;
            Vec2 v = road_dir(plan, rl, &l2), w = road_dir(plan, rr, &l2);
            if (ccw->end == 1) v = vec2_scale(v, -1.0f);
            if (cw->end == 1) w = vec2_scale(w, -1.0f);
            left = kerb_meet(u, hu, 1.0f, v, rl->width * 0.5f, -1.0f);    /* my left kerb, its right one */
            right = kerb_meet(u, hu, -1.0f, w, rr->width * 0.5f, 1.0f);   /* my right kerb, its left one */
        }
        const float most = len * 0.45f, least = -3.0f * hu;
        c->trim[ends[k].road][ends[k].end][0] = SDL_clamp(left, least, most);
        c->trim[ends[k].road][ends[k].end][1] = SDL_clamp(right, least, most);
    }
}

void town3_corners(const Town3 *t, const CityPlan *plan, Town3Corners *c)
{
    SDL_memset(c, 0, sizeof *c);
    Town3End *ends = c->ends;   /* every kerbed road end: sorted by junction, then anticlockwise */
    int n = 0;
    for (int i = 0; i < plan->road_count; i++) {
        const CityRoad *r = &plan->roads[i];
        const Vec2 mid = vec2_scale(vec2_add(plan->junctions[r->a].pos, plan->junctions[r->b].pos), 0.5f);
        c->road_chunk[i] = town3_chunk_at(t, mid.x, mid.y);
        if (!kerbed(r)) continue;
        float len;
        const Vec2 u = road_dir(plan, r, &len);
        if (len < 0.01f) continue;
        ends[n++] = (Town3End){ r->a, pseudo_angle(u), i, 0 };
        ends[n++] = (Town3End){ r->b, pseudo_angle(vec2_scale(u, -1.0f)), i, 1 };
    }
    for (int i = 0; i < plan->lot_count; i++) {
        const Vec2 m = cityplan_lot_centre(&plan->lots[i]);
        c->lot_chunk[i] = town3_chunk_at(t, m.x, m.y);
    }
    sort_array(ends, (size_t)n, sizeof ends[0], compare_ends);
    for (int k = 0; k < n;) {
        int m = k + 1;
        while (m < n && ends[m].junction == ends[k].junction) m++;
        corners_at(plan, &ends[k], m - k, c);
        k = m;
    }
}

void town3_pavement_run(const CityPlan *plan, const Town3Corners *c, int r, int side, float *s0, float *s1)
{
    float len;
    (void)road_dir(plan, &plan->roads[r], &len);
    /* Side 0 (the road's left, going a to b) is the left of the way out at a and the right at b. */
    *s0 = c->trim[r][0][side == 0 ? 0 : 1];
    *s1 = len - c->trim[r][1][side == 0 ? 1 : 0];
}

int town3_chunk_at(const Town3 *t, float x, float z)
{
    const float size = t->desc.chunk;
    const int ix = SDL_clamp((int)SDL_floorf((x - t->grid_x) / size), 0, t->chunks_x - 1);
    const int iz = SDL_clamp((int)SDL_floorf((z - t->grid_z) / size), 0, t->chunks_z - 1);
    return iz * t->chunks_x + ix;
}

/* ---- A chunk's ground --------------------------------------------------------------- */

/* Lot i's face, coloured by its use (the square paved in flags). */
static void lot_face(Town3Writer *w, const CityLot *l, float plain, float flags)
{
    const int use = SDL_clamp((int)l->use, 0, CITYPLAN_USE_COUNT - 1);
    w->material = use == CITYPLAN_USE_SQUARE ? flags : plain;
    flat_polygon(w, l->corners, l->corner_count, TOWN3_LOT_Y, USE_GROUND[use]);
    w->material = plain;
}

/* One side's pavement of road r: kerb stone, paving, the kerb's face and the back edge. */
static void pavement(Town3Writer *w, const CityPlan *plan, const Town3Corners *c, int r, int side, float flags, float plain)
{
    const CityRoad *road = &plan->roads[r];
    float len, s0, s1;
    const Vec2 u = road_dir(plan, road, &len), p = plan->junctions[road->a].pos;
    town3_pavement_run(plan, c, r, side, &s0, &s1);
    if (s1 - s0 < 0.1f || road->pavement <= 0.0f) return;
    const Vec2 n = side == 0 ? vec2(-u.y, u.x) : vec2(u.y, -u.x);   /* out from the road's middle */
    const float h = road->width * 0.5f, k = SDL_min(KERB_WIDTH, road->pavement * 0.5f);
    band(w, p, u, n, s0, s1, h, h + k, TOWN3_PAVEMENT_Y, KERB);
    w->material = flags;
    band(w, p, u, n, s0, s1, h + k, h + road->pavement, TOWN3_PAVEMENT_Y, PAVING);
    w->material = plain;
    wall(w, p, u, n, s0, s1, h, TOWN3_ROAD_Y - 0.02f, TOWN3_PAVEMENT_Y, vec2_scale(n, -1.0f), KERB);
    wall(w, p, u, n, s0, s1, h + road->pavement, 0.0f, TOWN3_PAVEMENT_Y, n, PAVING);
    const Vec2 end0 = vec2_add(p, vec2_scale(u, s0)), end1 = vec2_add(p, vec2_scale(u, s1));
    wall(w, end0, n, u, h, h + road->pavement, 0.0f, 0.0f, TOWN3_PAVEMENT_Y, vec2_scale(u, -1.0f), PAVING);   /* the ends */
    wall(w, end1, n, u, h, h + road->pavement, 0.0f, 0.0f, TOWN3_PAVEMENT_Y, u, PAVING);
}

/* Road r: its carriageway (or a footpath), its centre line, its pavements. */
static void road_ground(Town3Writer *w, const CityPlan *plan, const Town3Corners *c, int r, float flags, float plain)
{
    const CityRoad *road = &plan->roads[r];
    float len;
    const Vec2 u = road_dir(plan, road, &len), p = plan->junctions[road->a].pos, n = vec2(-u.y, u.x);
    if (len < 0.01f) return;
    const float h = road->width * 0.5f;
    if (!kerbed(road)) {
        band(w, p, u, n, -h, len + h, -h, h, TOWN3_LOT_Y + 0.01f, PATH);
        return;
    }
    const int da = plan->junctions[road->a].degree, db = plan->junctions[road->b].degree;
    const float ea = da > 1 ? h : 0.0f, eb = db > 1 ? h : 0.0f;   /* on into a junction, not past a dead end */
    band(w, p, u, n, -ea, len + eb, -h, h, TOWN3_ROAD_Y, ASPHALT);
    if (road->kind == CITYPLAN_ROAD_ARTERIAL || road->kind == CITYPLAN_ROAD_HIGH_STREET) {
        const float from = da > 2 ? DASH_CLEAR + h : 1.0f, to = len - (db > 2 ? DASH_CLEAR + h : 1.0f);
        /* Dash i starts i dash-and-gaps from 'from'. The road widths are whole or
         * half metres (CP_KINDS), so 'from' plus i steps is the same float as the
         * step added i times. */
        for (int i = 0;; i++) {
            const float s = from + (float)i * (DASH + DASH_GAP);
            if (s + DASH > to) break;
            band(w, p, u, n, s, s + DASH, -DASH_HALF, DASH_HALF, TOWN3_MARK_Y, MARKING);
        }
    }
    pavement(w, plan, c, r, 0, flags, plain);
    pavement(w, plan, c, r, 1, flags, plain);
}

int town3_ground_chunk(const Town3 *t, const CityPlan *plan, const Town3Corners *c, int chunk, Depth3Vertex *out,
                       int capacity, int *dropped)
{
    const Town3Chunk *ch = &t->chunks[chunk];
    const float plain = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f);
    const float flags = depth3_material_code(DEPTH3_PATTERN_PANELS, 0, 0.0f);
    Town3Writer w = { out, capacity, 0, 0, ch->cx, ch->cz, t->desc.drop, plain };
    for (int i = 0; i < plan->lot_count; i++) {
        if (c->lot_chunk[i] == chunk) lot_face(&w, &plan->lots[i], plain, flags);
    }
    for (int r = 0; r < plan->road_count; r++) {
        if (c->road_chunk[r] == chunk) road_ground(&w, plan, c, r, flags, plain);
    }
    if (dropped != NULL) *dropped += w.dropped;
    return w.count;
}

/* ---- The furniture ---------------------------------------------------------------------- */

/* The furniture's numbers, metres. */
static const float LAMP_MARGIN = 4.0f;      /* no lamp this near a pavement's end */
static const float LAMP_IN     = 0.45f;     /* a lamp stands this far behind the kerb */
static const float TREE_STEP   = 15.0f;     /* street trees */
static const float TREE_MIN_PAVEMENT = 1.8f;
static const float TREE_CLEAR  = 3.0f;      /* no tree this near a lamp */
static const float PARK_STEP   = 12.0f;     /* park trees: a grid this fine, shaken */
static const float PARK_EDGE   = 2.5f;      /* ... kept this far inside the park */
static const float PARK_SHARE  = 0.75f;     /* ... and this share of its points */
/* The furniture's places are counted in whole steps, at most this many along
 * one side of a road or across one park: far more than ever fit (a road is
 * 4 km at most), and an end to the loop even if a step were too small to move
 * a large distance. Each place is the last one plus a step, as it always was,
 * so the same seed gives the same floats. */
enum { MAX_ALONG = 4096 };

/* A lamp's spacing along one side of a road of 'kind', and whether both
 * sides (else alternate sides) or only one (a lane) have them. */
static float lamp_step(CityRoadKind kind, int *sides)
{
    switch (kind) {
    case CITYPLAN_ROAD_ARTERIAL:    *sides = 2; return 28.0f;
    case CITYPLAN_ROAD_HIGH_STREET: *sides = 2; return 24.0f;
    case CITYPLAN_ROAD_LANE:        *sides = 1; return 28.0f;
    case CITYPLAN_ROAD_INDUSTRIAL:  *sides = 0; return 72.0f;
    default:                        *sides = 0; return 64.0f;   /* residential: every 32 m, alternate sides */
    }
}

/* A unit direction from two numbers 0..1 (no trigonometry: a square's point, made length 1). */
static Vec2 hashed_dir(float a, float b)
{
    return vec2_normalise(vec2(a - 0.5f, b - 0.5f), vec2(0.0f, 1.0f));
}

/* Adds a thing at 'p' facing 'd' to the list (out: 'list', room for 'max'). */
static void add_thing(const Town3 *t, Town3Thing *list, int *count, int max, Vec2 p, Vec2 d, float scale, int kind)
{
    if (*count >= max) return;
    list[(*count)++] = (Town3Thing){ p.x, p.y, d.x, d.y, scale, kind, town3_chunk_at(t, p.x, p.y) };
}

/* The lamps and street trees along one side of road r; 'k' numbers the hashes. */
static void road_side_furniture(Town3 *t, const CityPlan *plan, const Town3Corners *c, int r, int side, Uint32 seed)
{
    const CityRoad *road = &plan->roads[r];
    float len, s0, s1;
    const Vec2 u = road_dir(plan, road, &len), p = plan->junctions[road->a].pos;
    if (road->pavement > 0.0f) town3_pavement_run(plan, c, r, side, &s0, &s1);
    else { s0 = 0.0f; s1 = len; }
    const Vec2 n = side == 0 ? vec2(-u.y, u.x) : vec2(u.y, -u.x);
    const float h = road->width * 0.5f;
    int sides;
    const float step = lamp_step(road->kind, &sides);
    float lamps_at[64];   /* this side's lamps, for the trees to keep clear of (a road of 4 km at most) */
    int lamps = 0;
    if (sides != 1 || side == 0) {
        const float phase = side == 1 ? step * 0.5f : 0.0f;   /* the other side's lamps between this side's */
        float s = s0 + LAMP_MARGIN + phase;   /* the next lamp's place: one step on from the last */
        for (int i = 0; i < MAX_ALONG && s <= s1 - LAMP_MARGIN; i++) {
            const Vec2 at = vec2_add(p, vec2_add(vec2_scale(u, s), vec2_scale(n, h + (road->pavement > 0.0f ? LAMP_IN : 0.6f))));
            add_thing(t, t->lamps, &t->lamp_count, TOWN3_MAX_LAMPS, at, vec2_scale(n, -1.0f), 1.0f, 0);
            if (lamps < 64) lamps_at[lamps++] = s;
            s += step;
        }
    }
    if (road->kind != CITYPLAN_ROAD_RESIDENTIAL || road->pavement < TREE_MIN_PAVEMENT) return;
    Uint32 k = (Uint32)r * 977u + (Uint32)side * 131u;
    float s = s0 + TREE_STEP * 0.5f;   /* the next tree's place */
    for (int place = 0; place < MAX_ALONG && s <= s1 - LAMP_MARGIN; place++) {
        bool clear = true;
        for (int i = 0; i < lamps && clear; i++) clear = SDL_fabsf(lamps_at[i] - s) >= TREE_CLEAR;
        k += 3u;
        if (clear) {
            const Vec2 at = vec2_add(p, vec2_add(vec2_scale(u, s), vec2_scale(n, h + road->pavement * 0.62f)));
            const float pick = props3_hash01(seed, k);
            add_thing(t, t->trees, &t->tree_count, TOWN3_MAX_TREES, at,
                      hashed_dir(props3_hash01(seed, k + 1u), props3_hash01(seed, k + 2u)), 0.75f + 0.3f * pick, pick < 0.6f ? 0 : 1);
        }
        s += TREE_STEP;
    }
}

/* True when p lies inside the convex lot l, at least 'margin' from its edges. */
static bool inside_by(const CityLot *l, Vec2 p, float margin)
{
    float area2 = 0.0f;
    for (int i = 0; i < l->corner_count; i++) area2 += vec2_cross(l->corners[i], l->corners[(i + 1) % l->corner_count]);
    const float sign = area2 >= 0.0f ? 1.0f : -1.0f;
    for (int i = 0; i < l->corner_count; i++) {
        const Vec2 a = l->corners[i], b = l->corners[(i + 1) % l->corner_count];
        const float len = vec2_length(vec2_sub(b, a));
        if (len <= 0.0f) continue;
        if (sign * vec2_cross(vec2_sub(b, a), vec2_sub(p, a)) / len < margin) return false;
    }
    return true;
}

/* Trees scattered over park lot i. */
static void park_trees(Town3 *t, const CityLot *l, int i, Uint32 seed)
{
    Vec2 lo = l->corners[0], hi = l->corners[0];
    for (int c = 1; c < l->corner_count; c++) {
        lo = vec2(SDL_min(lo.x, l->corners[c].x), SDL_min(lo.y, l->corners[c].y));
        hi = vec2(SDL_max(hi.x, l->corners[c].x), SDL_max(hi.y, l->corners[c].y));
    }
    Uint32 k = 0x51EDu + (Uint32)i * 7919u;   /* each point uses seven hashes: k steps by more than that */
    float z = lo.y + PARK_STEP * 0.5f;   /* grid points a step apart, the first half a step in */
    for (int row = 0; row < MAX_ALONG && z < hi.y; row++) {
        float x = lo.x + PARK_STEP * 0.5f;
        for (int col = 0; col < MAX_ALONG && x < hi.x; col++) {
            k += 8u;
            const Vec2 p = vec2(x + (props3_hash01(seed, k) - 0.5f) * PARK_STEP * 0.7f, z + (props3_hash01(seed, k + 1u) - 0.5f) * PARK_STEP * 0.7f);
            if (props3_hash01(seed, k + 2u) <= PARK_SHARE && inside_by(l, p, PARK_EDGE)) {
                const float pick = props3_hash01(seed, k + 3u);
                const int kind = pick < 0.35f ? 0 : (pick < 0.6f ? 1 : (pick < 0.8f ? 2 : 3));
                add_thing(t, t->trees, &t->tree_count, TOWN3_MAX_TREES, p, hashed_dir(props3_hash01(seed, k + 4u), props3_hash01(seed, k + 5u)),
                          0.8f + 0.5f * props3_hash01(seed, k + 6u), kind);
            }
            x += PARK_STEP;
        }
        z += PARK_STEP;
    }
}

/* By chunk, then by place (equal ones in either order: their bytes are the same). */
static int compare_things(const void *a, const void *b)
{
    const Town3Thing *x = a, *y = b;
    if (x->chunk != y->chunk) return x->chunk < y->chunk ? -1 : 1;
    if (x->x != y->x) return x->x < y->x ? -1 : 1;
    return x->z < y->z ? -1 : (x->z > y->z ? 1 : 0);
}

void town3_place_furniture(Town3 *t, const CityPlan *plan, const Town3Corners *c)
{
    const Uint32 seed = (Uint32)(plan->seed ^ (plan->seed >> 32)) ^ 0x7A11u;
    t->lamp_count = t->tree_count = 0;
    for (int r = 0; r < plan->road_count; r++) {
        float len;
        (void)road_dir(plan, &plan->roads[r], &len);
        if (!kerbed(&plan->roads[r]) || len < 2.0f * LAMP_MARGIN) continue;
        road_side_furniture(t, plan, c, r, 0, seed);
        road_side_furniture(t, plan, c, r, 1, seed);
    }
    for (int i = 0; i < plan->lot_count; i++) {
        if (plan->lots[i].use == CITYPLAN_USE_PARK) park_trees(t, &plan->lots[i], i, seed);
    }
    sort_array(t->lamps, (size_t)t->lamp_count, sizeof t->lamps[0], compare_things);
    sort_array(t->trees, (size_t)t->tree_count, sizeof t->trees[0], compare_things);
    for (int ch = 0; ch < t->chunk_count; ch++) {
        t->chunks[ch].lamp_first = t->chunks[ch].tree_first = 0;
        t->chunks[ch].lamp_count = t->chunks[ch].tree_count = 0;
    }
    for (int i = t->lamp_count - 1; i >= 0; i--) {   /* backwards: each chunk's first is its lowest */
        Town3Chunk *ch = &t->chunks[t->lamps[i].chunk];
        ch->lamp_first = i;
        ch->lamp_count++;
    }
    for (int i = t->tree_count - 1; i >= 0; i--) {
        Town3Chunk *ch = &t->chunks[t->trees[i].chunk];
        ch->tree_first = i;
        ch->tree_count++;
    }
}
