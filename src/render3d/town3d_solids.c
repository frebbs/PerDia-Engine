/* =============================================================================
 * render3d/town3d_solids.c: a town's SOLIDS, what a camera or a ray must not
 * pass through, and the questions asked of them (render3d/town3d.h, section 6)
 *
 * A SOLID is one box of a building on its footprint, in the building's own
 * frame (building3d.h: u along the street, w back from it), its top cut by
 * the roof's slopes. Every roof building3d.h draws is such a shape: a
 * gable's two slopes, a hip's four, a mansard's four steep ones, each the
 * plane "eaves + slope x the distance in from a wall", all under the
 * ridge's level: so the height over a point is the LEAST of those planes
 * and the top (town3_solids_of turns a mass into its numbers, the same sum
 * as building3d_roof.c's roof heights). A solid is therefore CONVEX: the
 * points inside all of its at most ten flat faces (four walls, the floor,
 * the top, up to four slopes), and a ray enters it where it has crossed
 * into the last of them (the Cyrus-Beck clip, solid_ray below).
 *
 * THE GRID. The town's frame is cut into square cells; each cell lists the
 * solids whose footprint's box touches it (a solid in several cells is
 * listed in each), and keeps the highest top in it. A height asks the
 * cell under the point (and, with a spread, the cells near enough to
 * matter); a ray walks the cells it crosses, nearest first, and stops at
 * the first cell whose far side is beyond a hit already found.
 *
 * OWNERSHIP: town3_solids_make allocates the four arrays (one call each)
 * and a building's spec as scratch for the call; nothing is allocated
 * after it. Every query only reads.
 * ============================================================================= */

#include "render3d/town3d.h"

#include <SDL3/SDL.h>

static const float CELL_SIDE   = 32.0f;     /* metres a side of a cell (more for a vast town) */
enum { MAX_CELLS = 1 << 18 };               /* cells at most: the side grows until they fit */
static const float FLAT_EPS    = 1.0e-12f;  /* a ray this near parallel to a face is taken as parallel */

/* ---- One building's solids ----------------------------------------------------- */

/* A solid of 'spec' on footprint u0..u1, w0..w1, from 'base' up to 'top'
 * (metres above the lot's ground), no slopes. */
static Town3Solid box_solid(const Building3Spec *spec, int building, float u0, float u1, float w0, float w1, float base, float top)
{
    Town3Solid s = {
        .ox = spec->origin_x, .oz = spec->origin_z, .ux = spec->ux, .uz = spec->uz, .wx = spec->wx, .wz = spec->wz,
        .u0 = u0, .u1 = u1, .w0 = w0, .w1 = w1,
        .base = spec->ground + base, .eaves = spec->ground + top, .top = spec->ground + top,
        .building = building,
    };
    const float cu = (u0 + u1) * 0.5f, cw = (w0 + w1) * 0.5f, hu = (u1 - u0) * 0.5f, hw = (w1 - w0) * 0.5f;
    s.cx = s.ox + s.ux * cu + s.wx * cw;
    s.cz = s.oz + s.uz * cu + s.wz * cw;
    s.radius = SDL_sqrtf(hu * hu + hw * hw);
    return s;
}

/* A mass with its roof: the slopes building3d_roof.c's roof heights have. */
static Town3Solid mass_solid(const Building3Spec *spec, int building, const Building3Mass *m)
{
    const float top = SDL_max(m->ridge, m->eaves + m->parapet);   /* building3_ridge_height's: a parapet's top counts */
    Town3Solid s = box_solid(spec, building, m->u0, m->u1, m->w0, m->w1, m->base, top);
    s.eaves = spec->ground + m->eaves;
    switch (m->roof) {
    case BUILDING3_ROOF_GABLE:
    case BUILDING3_ROOF_PORTAL:   /* two slopes, rising from the walls along the ridge */
        if (m->ridge_along_w) s.slope_u = m->pitch;
        else s.slope_w = m->pitch;
        break;
    case BUILDING3_ROOF_HIP:      s.slope_u = s.slope_w = m->pitch; break;
    case BUILDING3_ROOF_MANSARD:  s.slope_u = s.slope_w = 3.2f; break;   /* building3d_roof.c's steep lower slope */
    default:                      s.eaves = s.top; break;                /* flat or sawtooth: a box to the top */
    }
    return s;
}

int town3_solids_of(const Building3Spec *spec, int building, Town3Solid *out, int room)
{
    int n = 0;
    for (int i = 0; i < spec->mass_count && n < room; i++) out[n++] = mass_solid(spec, building, &spec->masses[i]);
    for (int i = 0; i < spec->feature_count && n < room; i++) {
        const Building3Feature *f = &spec->features[i];
        const Vec3 z = f->size;
        switch (f->kind) {   /* the boxes building3_bounds grows round them */
        case BUILDING3_CHIMNEY:   /* its size.y is its top above the ground, its pots 0.6 m more */
            out[n++] = box_solid(spec, building, f->u - z.x, f->u + z.x, f->w - z.z, f->w + z.z, f->y, z.y + 0.6f);
            break;
        case BUILDING3_PLANT:
            out[n++] = box_solid(spec, building, f->u - z.x, f->u + z.x, f->w - z.z, f->w + z.z, f->y, f->y + z.y + 0.1f);
            break;
        case BUILDING3_WATER_TANK: case BUILDING3_STACK: case BUILDING3_TANK: case BUILDING3_SILO: {
            const float r = SDL_max(z.x, z.z) + 0.3f;   /* round: the square round it, and its cone or lid */
            out[n++] = box_solid(spec, building, f->u - r, f->u + r, f->w - r, f->w + r, f->y, f->y + z.y + r);
            break;
        }
        default: break;   /* the rest are low (doors, fences, paving) or on the walls */
        }
    }
    return n;
}

/* ---- Heights ------------------------------------------------------------------- */

/* (x, z) of the town's frame in solid 's''s building frame (out: '*u', '*w'). */
static void to_local(const Town3Solid *s, float x, float z, float *u, float *w)
{
    const float dx = x - s->ox, dz = z - s->oz;
    *u = dx * s->ux + dz * s->uz;
    *w = dx * s->wx + dz * s->wz;
}

/* The solid's height over local (u, w), which is on its footprint. */
static float roof_at(const Town3Solid *s, float u, float w)
{
    float h = s->top;
    if (s->slope_u > 0.0f) h = SDL_min(h, s->eaves + s->slope_u * SDL_min(u - s->u0, s->u1 - u));
    if (s->slope_w > 0.0f) h = SDL_min(h, s->eaves + s->slope_w * SDL_min(w - s->w0, s->w1 - w));
    return h;
}

/* What solid 's' gives at (x, z): exactly (spread 0: its roof over its
 * footprint, -1 elsewhere) or its cover (its top less the distance from
 * its footprint over 'spread'). */
static float solid_height(const Town3Solid *s, float x, float z, float spread)
{
    float u, w;
    to_local(s, x, z, &u, &w);
    const float du = SDL_max(SDL_max(s->u0 - u, u - s->u1), 0.0f), dw = SDL_max(SDL_max(s->w0 - w, w - s->w1), 0.0f);
    if (spread <= 0.0f) return du == 0.0f && dw == 0.0f ? roof_at(s, u, w) : -1.0f;
    return s->top - SDL_sqrtf(du * du + dw * dw) / spread;
}

/* The cell (ix, iz) point (x, z) falls in; false when outside the grid. */
static bool cell_of(const Town3Solids *s, float x, float z, int *ix, int *iz)
{
    const float fx = (x - s->grid_x) / s->cell, fz = (z - s->grid_z) / s->cell;
    if (!(fx >= 0.0f && fz >= 0.0f && fx < (float)s->cells_x && fz < (float)s->cells_z)) return false;   /* NaN fails too */
    *ix = (int)fx;
    *iz = (int)fz;
    return true;
}

/* The best height so far, raised by cell c's solids at (x, z). */
static float cell_height(const Town3Solids *s, int c, float x, float z, float spread, float best)
{
    for (int k = s->cell_first[c]; k < s->cell_first[c + 1]; k++) {
        const Town3Solid *so = &s->solids[s->index[k]];
        const float dx = x - so->cx, dz = z - so->cz;
        const float out = SDL_max(SDL_sqrtf(dx * dx + dz * dz) - so->radius, 0.0f);   /* from the circle: never more than from the footprint */
        if (spread <= 0.0f ? out > 0.0f : so->top - out / spread <= best) continue;
        best = SDL_max(best, solid_height(so, x, z, spread));
    }
    return best;
}

float town3_solids_height(const Town3Solids *s, float x, float z, float spread)
{
    if (s->count == 0) return 0.0f;
    if (spread <= 0.0f) {
        int ix, iz;
        return cell_of(s, x, z, &ix, &iz) ? SDL_max(cell_height(s, iz * s->cells_x + ix, x, z, 0.0f, 0.0f), 0.0f) : 0.0f;
    }
    const float reach = s->top * spread;   /* farther than this from every footprint, nothing counts */
    const int x0 = SDL_max((int)SDL_floorf((x - reach - s->grid_x) / s->cell), 0);
    const int x1 = SDL_min((int)SDL_floorf((x + reach - s->grid_x) / s->cell), s->cells_x - 1);
    const int z0 = SDL_max((int)SDL_floorf((z - reach - s->grid_z) / s->cell), 0);
    const int z1 = SDL_min((int)SDL_floorf((z + reach - s->grid_z) / s->cell), s->cells_z - 1);
    float best = 0.0f;
    for (int iz = z0; iz <= z1; iz++) {
        for (int ix = x0; ix <= x1; ix++) {
            const int c = iz * s->cells_x + ix;
            const float lx = s->grid_x + (float)ix * s->cell, lz = s->grid_z + (float)iz * s->cell;
            const float dx = SDL_max(SDL_max(lx - x, x - lx - s->cell), 0.0f), dz = SDL_max(SDL_max(lz - z, z - lz - s->cell), 0.0f);
            if (s->cell_top[c] - SDL_sqrtf(dx * dx + dz * dz) / spread <= best) continue;   /* nothing in it can beat the best */
            best = cell_height(s, c, x, z, spread, best);
        }
    }
    return best;
}

float town3_height_at(const Town3 *t, float x, float z)
{
    return town3_solids_height(&t->solids, x, z, 0.0f);
}

/* ---- Rays -------------------------------------------------------------------------- */

/* The faces of solid 's' in its frame, each n . (u, y, w) <= c inside:
 * written to 'pl' (room for 10, [nu, ny, nw, c] each); returns how many. */
static int solid_planes(const Town3Solid *s, float pl[10][4])
{
    int n = 0;
    const float e = s->eaves, a = s->slope_u, b = s->slope_w;
    const float walls[6][4] = { { -1, 0, 0, -s->u0 }, { 1, 0, 0, s->u1 }, { 0, 0, -1, -s->w0 }, { 0, 0, 1, s->w1 },
                                { 0, -1, 0, -s->base }, { 0, 1, 0, s->top } };
    for (int i = 0; i < 6; i++, n++) SDL_memcpy(pl[n], walls[i], sizeof pl[n]);   /* sizeof pl[n]: one row, 4 floats */
    if (a > 0.0f) {   /* y <= e + a (u - u0) and y <= e + a (u1 - u) */
        const float r0[4] = { -a, 1, 0, e - a * s->u0 }, r1[4] = { a, 1, 0, e + a * s->u1 };
        SDL_memcpy(pl[n++], r0, sizeof r0);
        SDL_memcpy(pl[n++], r1, sizeof r1);
    }
    if (b > 0.0f) {
        const float r0[4] = { 0, 1, -b, e - b * s->w0 }, r1[4] = { 0, 1, b, e + b * s->w1 };
        SDL_memcpy(pl[n++], r0, sizeof r0);
        SDL_memcpy(pl[n++], r1, sizeof r1);
    }
    return n;
}

/* Where the ray o + t d (the town's frame, d of length 1) enters solid 's'
 * within 0 .. t_max: true, '*t' and the face's '*normal' set; the Cyrus-Beck
 * clip: the ray is inside a face's plane on one side of a crossing; inside
 * all of them between the last crossing in and the first crossing out. */
static bool solid_ray(const Town3Solid *s, Vec3 o, Vec3 d, float t_max, float *t, Vec3 *normal)
{
    float ou, ow;
    to_local(s, o.x, o.z, &ou, &ow);
    const float du = d.x * s->ux + d.z * s->uz, dw = d.x * s->wx + d.z * s->wz;
    float pl[10][4];
    const int n = solid_planes(s, pl);
    float t_in = -1.0e30f, t_out = t_max;
    int enter = -1;
    for (int k = 0; k < n; k++) {
        const float at = pl[k][0] * ou + pl[k][1] * o.y + pl[k][2] * ow;   /* n . origin */
        const float rate = pl[k][0] * du + pl[k][1] * d.y + pl[k][2] * dw;  /* n . dir */
        if (SDL_fabsf(rate) < FLAT_EPS) {
            if (at > pl[k][3]) return false;   /* along the face, outside it */
            continue;
        }
        const float cross = (pl[k][3] - at) / rate;
        if (rate < 0.0f) {   /* coming in through this face */
            if (cross > t_in) {
                t_in = cross;
                enter = k;
            }
        } else if (cross < t_out) {
            t_out = cross;
        }
        if (t_in > t_out) return false;
    }
    if (t_out < 0.0f) return false;   /* behind the origin */
    if (t_in <= 0.0f || enter < 0) {  /* the origin is inside */
        *t = 0.0f;
        *normal = vec3_scale(d, -1.0f);
        return true;
    }
    *t = t_in;
    const float *f = pl[enter];
    *normal = vec3_normalise(vec3(f[0] * s->ux + f[2] * s->wx, f[1], f[0] * s->uz + f[2] * s->wz), vec3(0.0f, 1.0f, 0.0f));
    return true;
}

/* Clips the ray's span t0 .. t1 to the slab lo <= o + t d <= hi of one axis. */
static bool clip_slab(float o, float d, float lo, float hi, float *t0, float *t1)
{
    if (SDL_fabsf(d) < FLAT_EPS) return o >= lo && o <= hi;
    float a = (lo - o) / d, b = (hi - o) / d;
    if (a > b) {
        const float swap = a;
        a = b;
        b = swap;
    }
    *t0 = SDL_max(*t0, a);
    *t1 = SDL_min(*t1, b);
    return *t0 <= *t1;
}

/* The ray's next cell crossing along one axis: the time to the first
 * border (out: '*next') and between borders (out: '*step'); 'dir' +1 or -1. */
static void cell_walk(float o, float d, float grid, float cell, int i, float *next, float *step, int *dir)
{
    if (SDL_fabsf(d) < FLAT_EPS) {
        *next = *step = 1.0e30f;
        *dir = 0;
        return;
    }
    *dir = d > 0.0f ? 1 : -1;
    const float border = grid + (float)(i + (d > 0.0f ? 1 : 0)) * cell;
    *next = (border - o) / d;
    *step = cell / SDL_fabsf(d);
}

bool town3_solids_ray(const Town3Solids *s, Vec3 origin, Vec3 dir, float length, Town3Hit *hit)
{
    const float len = vec3_length(dir);
    if (s->count == 0 || len <= 0.0f || length <= 0.0f) return false;
    const Vec3 d = vec3_scale(dir, 1.0f / len);
    float t0 = 0.0f, t1 = length;
    if (!clip_slab(origin.y, d.y, -1.0e30f, s->top, &t0, &t1) ||   /* above every top nothing is hit */
        !clip_slab(origin.x, d.x, s->grid_x, s->grid_x + (float)s->cells_x * s->cell, &t0, &t1) ||
        !clip_slab(origin.z, d.z, s->grid_z, s->grid_z + (float)s->cells_z * s->cell, &t0, &t1)) {
        return false;
    }
    const Vec3 p = vec3_add(origin, vec3_scale(d, t0));
    int ix = SDL_clamp((int)SDL_floorf((p.x - s->grid_x) / s->cell), 0, s->cells_x - 1);
    int iz = SDL_clamp((int)SDL_floorf((p.z - s->grid_z) / s->cell), 0, s->cells_z - 1);
    float tx, tz, sx, sz;
    int dx, dz;
    cell_walk(origin.x, d.x, s->grid_x, s->cell, ix, &tx, &sx, &dx);
    cell_walk(origin.z, d.z, s->grid_z, s->cell, iz, &tz, &sz, &dz);
    bool found = false;
    float best = t1;
    for (;;) {
        const int c = iz * s->cells_x + ix;
        for (int k = s->cell_first[c]; k < s->cell_first[c + 1]; k++) {
            float t;
            Vec3 n;
            if (solid_ray(&s->solids[s->index[k]], origin, d, best, &t, &n) && (!found || t < best)) {
                found = true;
                best = t;
                *hit = (Town3Hit){ .t = t, .point = vec3_add(origin, vec3_scale(d, t)), .normal = n,
                                   .building = s->solids[s->index[k]].building, .solid = s->index[k] };
            }
        }
        const float leave = SDL_min(tx, tz);   /* where the ray leaves this cell */
        if ((found && best <= leave) || leave > t1) break;
        if (tx < tz) {
            ix += dx;
            tx += sx;
        } else {
            iz += dz;
            tz += sz;
        }
        if (ix < 0 || iz < 0 || ix >= s->cells_x || iz >= s->cells_z) break;
    }
    return found;
}

bool town3_ray(const Town3 *t, Vec3 origin, Vec3 dir, float length, Town3Hit *hit)
{
    return town3_solids_ray(&t->solids, origin, dir, length, hit);
}

/* ---- Making and releasing ------------------------------------------------------------ */

/* The box round solid 's''s footprint, the town's frame. */
static void footprint_box(const Town3Solid *s, float *x0, float *x1, float *z0, float *z1)
{
    *x0 = *z0 = 1.0e30f;
    *x1 = *z1 = -1.0e30f;
    for (int k = 0; k < 4; k++) {
        const float u = (k & 1) ? s->u1 : s->u0, w = (k & 2) ? s->w1 : s->w0;
        const float x = s->ox + s->ux * u + s->wx * w, z = s->oz + s->uz * u + s->wz * w;
        *x0 = SDL_min(*x0, x); *x1 = SDL_max(*x1, x);
        *z0 = SDL_min(*z0, z); *z1 = SDL_max(*z1, z);
    }
}

/* The cells solid 's' touches (out: the inclusive range). */
static void cells_of(const Town3Solids *g, const Town3Solid *s, int *x0, int *x1, int *z0, int *z1)
{
    float a, b, c, d;
    footprint_box(s, &a, &b, &c, &d);
    *x0 = SDL_clamp((int)SDL_floorf((a - g->grid_x) / g->cell), 0, g->cells_x - 1);
    *x1 = SDL_clamp((int)SDL_floorf((b - g->grid_x) / g->cell), 0, g->cells_x - 1);
    *z0 = SDL_clamp((int)SDL_floorf((c - g->grid_z) / g->cell), 0, g->cells_z - 1);
    *z1 = SDL_clamp((int)SDL_floorf((d - g->grid_z) / g->cell), 0, g->cells_z - 1);
}

/* The grid over the solids: its size, then each cell's list (a counting
 * sort: cells counted, the counts summed into starts, the lists filled). */
static bool make_grid(Town3Solids *s)
{
    float lx = 1.0e30f, hx = -1.0e30f, lz = 1.0e30f, hz = -1.0e30f;
    for (int i = 0; i < s->count; i++) {
        float a, b, c, d;
        footprint_box(&s->solids[i], &a, &b, &c, &d);
        lx = SDL_min(lx, a); hx = SDL_max(hx, b);
        lz = SDL_min(lz, c); hz = SDL_max(hz, d);
        s->top = SDL_max(s->top, s->solids[i].top);
    }
    s->cell = CELL_SIDE;
    for (;;) {
        s->cells_x = SDL_max((int)SDL_ceilf((hx - lx) / s->cell), 1);
        s->cells_z = SDL_max((int)SDL_ceilf((hz - lz) / s->cell), 1);
        if (s->cells_x * s->cells_z <= MAX_CELLS) break;
        s->cell *= 2.0f;
    }
    s->grid_x = lx;
    s->grid_z = lz;
    const int cells = s->cells_x * s->cells_z;
    s->cell_first = SDL_calloc((size_t)cells + 1, sizeof *s->cell_first);
    s->cell_top = SDL_calloc((size_t)cells, sizeof *s->cell_top);
    int *at = SDL_calloc((size_t)cells, sizeof *at);   /* the fill's cursor in each cell, for this call */
    if (s->cell_first == NULL || s->cell_top == NULL || at == NULL) {
        SDL_free(at);
        return false;
    }
    for (int i = 0; i < s->count; i++) {
        int x0, x1, z0, z1;
        cells_of(s, &s->solids[i], &x0, &x1, &z0, &z1);
        for (int iz = z0; iz <= z1; iz++) {
            for (int ix = x0; ix <= x1; ix++) {
                const int c = iz * s->cells_x + ix;
                s->cell_first[c + 1]++;
                s->cell_top[c] = SDL_max(s->cell_top[c], s->solids[i].top);
            }
        }
    }
    for (int c = 0; c < cells; c++) {
        s->cell_first[c + 1] += s->cell_first[c];
        at[c] = s->cell_first[c];
    }
    s->index = SDL_malloc(sizeof *s->index * (size_t)SDL_max(s->cell_first[cells], 1));
    if (s->index != NULL) {
        for (int i = 0; i < s->count; i++) {
            int x0, x1, z0, z1;
            cells_of(s, &s->solids[i], &x0, &x1, &z0, &z1);
            for (int iz = z0; iz <= z1; iz++) {
                for (int ix = x0; ix <= x1; ix++) s->index[at[iz * s->cells_x + ix]++] = i;
            }
        }
    }
    SDL_free(at);
    return s->index != NULL;
}

bool town3_solids_make(Town3Solids *s, const Town3Join *join)
{
    SDL_memset(s, 0, sizeof *s);
    const int buildings = join->building_count;
    if (buildings <= 0) return true;   /* no buildings: no solids, every height 0 */
    Building3Spec *spec = SDL_malloc(sizeof *spec);   /* about 7 KB: not on the stack */
    Town3Solid *all = SDL_malloc(sizeof *all * (size_t)buildings * TOWN3_SOLIDS_PER_BUILDING);
    bool ok = spec != NULL && all != NULL;
    int count = 0;
    for (int b = 0; ok && b < buildings; b++) {
        building3_plan(&join->buildings[b].lot, spec);
        count += town3_solids_of(spec, b, all + count, TOWN3_SOLIDS_PER_BUILDING);
    }
    SDL_free(spec);
    if (ok && count > 0) {
        Town3Solid *fit = SDL_realloc(all, sizeof *all * (size_t)count);   /* give back the room not used */
        s->solids = fit != NULL ? fit : all;
        s->count = count;
        ok = make_grid(s);
    } else {
        SDL_free(all);
    }
    if (!ok) {
        SDL_Log("town3: no memory for the solids of %d buildings", buildings);
        town3_solids_release(s);
    }
    return ok;
}

void town3_solids_release(Town3Solids *s)
{
    SDL_free(s->solids);
    SDL_free(s->cell_first);
    SDL_free(s->index);
    SDL_free(s->cell_top);
    SDL_memset(s, 0, sizeof *s);
}
