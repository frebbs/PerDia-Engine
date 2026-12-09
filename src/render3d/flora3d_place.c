/* =============================================================================
 * render3d/flora3d_place.c: where things grow (see render3d/flora3d.h)
 *
 * The cube's faces and the cells' keys; flora3_place, which turns a cell
 * into its plants and stones (a jittered grid of spots read against the
 * caller's rule, its keep-out and its ground, and the hedges of the fields
 * crossing it); and the pure level choice. Everything here is a function
 * of its arguments: doubles and integer hashes, no sine, no clock, no
 * state, so the queue's threads may call it at once and every machine gets
 * the same bytes. Nothing is allocated: a cell's lattice of rule samples
 * (25 Flora3Here, about 800 bytes) is on the stack.
 * ============================================================================= */

#include "render3d/flora3d_internal.h"

#include <SDL3/SDL.h>

/* The six faces: n (the face's middle), a (along u) and b (along v), with
 * a x b = n. 'static const': the tables live for the whole run. */
static const double FACE_N[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
static const double FACE_A[6][3] = { { 0, 0, -1 }, { 0, 0, 1 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { -1, 0, 0 } };
static const double FACE_B[6][3] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };

static const double JITTER = 0.9;        /* a spot moves up to this share of its spacing off its grid point */
static const double BOULDERS = 0.1;      /* the share of rocks that are boulders */
static const double HEDGE_RUN = 4.0;     /* a hedge's gaps are this many of its places long */
static const float  HEDGE_GRASS = 0.05f; /* a hedge grows only where the rule gives at least this much grass */

#define KEY_BIT (1ull << 63)   /* set in every key, so none is 0 */

/* ---- Faces and keys ---------------------------------------------------------------- */

Uint64 flora3i_key(Flora3Layer layer, int face, int i, int j)
{
    return KEY_BIT | ((Uint64)layer << 60) | ((Uint64)face << 57) | ((Uint64)(Uint32)i << 28) | (Uint64)(Uint32)j;
}

Flora3Key flora3i_key_split(Uint64 key)
{
    return (Flora3Key){
        .layer = (Flora3Layer)((key >> 60) & 3u), .face = (int)((key >> 57) & 7u),
        .i = (int)((key >> 28) & 0x0FFFFFFFu), .j = (int)(key & 0x0FFFFFFFu),
    };
}

/* THE WARP. A plain gnomonic map crowds a face's corners: its squares
 * there cover a fifth of the ground of those in the middle. Each cell
 * coordinate s (-1..1) is first warped to the gnomonic u = s (2 + |s|) / 3,
 * which stretches the squares near the edges, so a cell anywhere covers
 * 0.7 to 1 times the ground of one in the face's middle. Its inverse is
 * |s| = sqrt(1 + 3 |u|) - 1: only a square root, so the same bits on every
 * machine. Past the edge (|s| > 1, onto the next face) it goes on rising. */
static double warp(double s)
{
    return s * (2.0 + SDL_fabs(s)) / 3.0;
}

static double unwarp(double u)
{
    const double s = SDL_sqrt(1.0 + 3.0 * SDL_fabs(u)) - 1.0;
    return u < 0.0 ? -s : s;
}

double flora3i_spread(double s, double t)
{
    const double u = warp(s), v = warp(t), q = 1.0 + u * u + v * v;
    const double du = (2.0 + 2.0 * SDL_fabs(s)) / 3.0, dv = (2.0 + 2.0 * SDL_fabs(t)) / 3.0;   /* the warp's slopes */
    return du * dv / (q * SDL_sqrt(q)) * (9.0 / 4.0);   /* over the face's middle's (2/3 x 2/3 x 1) */
}

DVec3 flora3i_face_dir(int face, double s, double t)
{
    const double u = warp(s), v = warp(t);
    const double *n = FACE_N[face], *a = FACE_A[face], *b = FACE_B[face];
    const DVec3 p = dvec3(n[0] + a[0] * u + b[0] * v, n[1] + a[1] * u + b[1] * v, n[2] + a[2] * u + b[2] * v);
    return dvec3_normalise(p, dvec3(n[0], n[1], n[2]));
}

int flora3i_face_of(DVec3 dir, double *u, double *v)
{
    const double ax = SDL_fabs(dir.x), ay = SDL_fabs(dir.y), az = SDL_fabs(dir.z);
    int face;
    if (ax >= ay && ax >= az) face = dir.x >= 0.0 ? 0 : 1;
    else if (ay >= az) face = dir.y >= 0.0 ? 2 : 3;
    else face = dir.z >= 0.0 ? 4 : 5;
    const double *n = FACE_N[face], *a = FACE_A[face], *b = FACE_B[face];
    const double dn = dir.x * n[0] + dir.y * n[1] + dir.z * n[2];   /* > 0: the largest part of 'dir' */
    *u = unwarp((dir.x * a[0] + dir.y * a[1] + dir.z * a[2]) / dn);
    *v = unwarp((dir.x * b[0] + dir.y * b[1] + dir.z * b[2]) / dn);
    return face;
}

int flora3_cells_per_side(double radius, float cell, Flora3Layer layer)
{
    const double size = SDL_max((double)cell, 1.0) * (double)FLORA3_THIN_SPAN;
    int base = (int)SDL_ceil(radius * (SDL_PI_D * 0.5) / size) * FLORA3_THIN_SPAN;   /* the wood layers': a face's side is a quarter turn */
    base = SDL_clamp(base, FLORA3_THIN_SPAN, 0x01000000);
    if (layer == FLORA3_LAYER_THIN) return base / FLORA3_THIN_SPAN;
    if (layer == FLORA3_LAYER_COVER) return base * 4;
    return base;
}

/* The column (or row) of coordinate 'u' (-1..1) among 'n'. */
static int cell_index(double u, int n)
{
    const int i = (int)SDL_floor((u + 1.0) * 0.5 * (double)n);
    return SDL_clamp(i, 0, n - 1);
}

Uint64 flora3_cell_at(double radius, float cell, Flora3Layer layer, DVec3 dir)
{
    double u, v;
    const int face = flora3i_face_of(dir, &u, &v);
    const int n = flora3_cells_per_side(radius, cell, layer);
    return flora3i_key(layer, face, cell_index(u, n), cell_index(v, n));
}

DVec3 flora3_cell_middle(double radius, float cell, Uint64 key, double *corner)
{
    const Flora3Key k = flora3i_key_split(key);
    const double du = 2.0 / (double)flora3_cells_per_side(radius, cell, k.layer);
    const double u0 = -1.0 + du * (double)k.i, v0 = -1.0 + du * (double)k.j;
    const DVec3 mid = flora3i_face_dir(k.face, u0 + du * 0.5, v0 + du * 0.5);
    if (corner != NULL) {
        double most = 0.0;
        for (int c = 0; c < 4; c++) {
            const DVec3 p = flora3i_face_dir(k.face, u0 + du * (double)(c & 1), v0 + du * (double)(c >> 1));
            most = SDL_max(most, dvec3_distance(p, mid) * radius);
        }
        *corner = most;
    }
    return mid;
}

Uint64 flora3i_neighbour(const Flora3Desc *desc, const int side[FLORA3_LAYERS], Flora3Key k, int di, int dj)
{
    const int n = side[k.layer], i = k.i + di, j = k.j + dj;
    if (i >= 0 && i < n && j >= 0 && j < n) return flora3i_key(k.layer, k.face, i, j);
    /* Past the face's edge: the gnomonic map goes on past -1..1, onto the next face. */
    const double du = 2.0 / (double)n;
    const DVec3 dir = flora3i_face_dir(k.face, -1.0 + du * ((double)i + 0.5), -1.0 + du * ((double)j + 0.5));
    return flora3_cell_at(desc->radius, desc->cell, k.layer, dir);
}

/* ---- Placing ---------------------------------------------------------------------- */

/* What one flora3_place call is writing. */
typedef struct Placer {
    const Flora3Desc *desc;
    Flora3Item       *out;
    int               max, count, dropped;
    float             keep;
    DVec3             origin;
} Placer;

/* The rule's lattice read at (fu, fv), each 0..1 across the cell, 'lat'
 * being (side x side) samples. */
static void lattice_at(const Flora3Here *lat, int side, double fu, double fv, Flora3Here *out)
{
    const double x = SDL_clamp(fu, 0.0, 1.0) * (double)(side - 1), y = SDL_clamp(fv, 0.0, 1.0) * (double)(side - 1);
    const int a = SDL_min((int)x, side - 2), b = SDL_min((int)y, side - 2);
    const float tx = (float)(x - (double)a), ty = (float)(y - (double)b);
    const Flora3Here *p00 = &lat[b * side + a], *p10 = p00 + 1, *p01 = p00 + side, *p11 = p01 + 1;
#define LERP4(f) ((p00->f * (1.0f - tx) + p10->f * tx) * (1.0f - ty) + (p01->f * (1.0f - tx) + p11->f * tx) * ty)
    out->trees = LERP4(trees);
    out->bushes = LERP4(bushes);
    out->rocks = LERP4(rocks);
    out->grass = LERP4(grass);
    for (int s = 0; s < FLORA3_TREE_KINDS; s++) out->species[s] = LERP4(species[s]);
#undef LERP4
}

/* The rule asked at (side x side) points of the cell (u0, v0) .. + du. */
static void ask_lattice(const Flora3Desc *desc, int face, double u0, double v0, double du, int side, Flora3Here *lat)
{
    for (int b = 0; b < side; b++) {
        for (int a = 0; a < side; a++) {
            Flora3Here *h = &lat[b * side + a];
            SDL_zerop(h);   /* nothing grows unless the rule says so */
            desc->rule(desc->rule_ctx, flora3i_face_dir(face, u0 + du * a / (side - 1), v0 + du * b / (side - 1)), h);
        }
    }
}

/* Which tree, by the species' weights and the k-th number of 'h'. */
static Flora3Kind pick_tree(const Flora3Here *here, Uint64 h)
{
    float sum = 0.0f;
    for (int s = 0; s < FLORA3_TREE_KINDS; s++) sum += SDL_max(here->species[s], 0.0f);
    if (sum <= 0.0f) return FLORA3_BROADLEAF;
    float x = (float)flora3i_unit(h, 5) * sum;
    for (int s = 0; s < FLORA3_TREE_KINDS; s++) {
        x -= SDL_max(here->species[s], 0.0f);
        if (x < 0.0f) return (Flora3Kind)s;
    }
    return FLORA3_BROADLEAF;
}

/* A thing's size for its kind, from its hash. */
static float size_of(Flora3Kind kind, Uint64 h, Uint8 flags)
{
    const float u = (float)flora3i_unit(h, 8);
    if (flags & FLORA3_ITEM_HEDGE) return 1.3f + 0.6f * u;
    switch (kind) {
    case FLORA3_BIRCH: return 0.8f + 0.4f * u;
    case FLORA3_BUSH:  return 0.6f + 0.7f * u;
    case FLORA3_ROCK:  return flora3i_unit(h, 9) < BOULDERS ? 1.6f + 1.4f * u : 0.3f + 0.6f * u;
    case FLORA3_GRASS: return (flags & FLORA3_ITEM_CROP) ? 0.9f + 0.3f * u : 0.6f + 0.7f * u;
    default:           return 0.75f + 0.5f * u;
    }
}

/* Writes one item at 'dir' and returns it (NULL when the cell is full: then counted). */
static Flora3Item *emit(Placer *p, Flora3Kind kind, DVec3 dir, Uint64 h, float scale, Uint8 flags, Uint8 shade)
{
    if (p->count >= p->max) {
        p->dropped++;
        return NULL;
    }
    const Flora3Desc *desc = p->desc;
    const double ground = desc->ground(desc->ground_ctx, dir) - (double)desc->sink;
    Flora3Item *it = &p->out[p->count++];
    it->pos = dvec3_relative(dvec3_scale(dir, ground), p->origin);
    it->up = dvec3_to_vec3(dir);
    /* Its turn: a direction across the ground from two hashed numbers, made
     * length 1 (no sine: the same bits everywhere). */
    const DVec3 pole = SDL_fabs(dir.y) < 0.9 ? dvec3(0.0, 1.0, 0.0) : dvec3(1.0, 0.0, 0.0);
    const DVec3 t1 = dvec3_normalise(dvec3_cross(dir, pole), dvec3(1.0, 0.0, 0.0)), t2 = dvec3_cross(dir, t1);
    double a = flora3i_unit(h, 6) - 0.5, b = flora3i_unit(h, 7) - 0.5;
    const double len = SDL_sqrt(a * a + b * b);
    if (len < 1e-6) { a = 1.0; b = 0.0; } else { a /= len; b /= len; }
    it->side = dvec3_to_vec3(dvec3_add(dvec3_scale(t1, a), dvec3_scale(t2, b)));
    it->scale = scale;
    it->kind = (Uint8)kind;
    it->variant = (Uint8)(flora3i_mix(h ^ 0xA5A5u) % FLORA3_VARIANTS);
    it->shade = shade;
    it->flags = flags;
    return it;
}

/* True where the caller keeps things of 'kind' out. */
static bool kept_out(const Flora3Desc *desc, DVec3 dir, Flora3Kind kind)
{
    return desc->keep_out != NULL && desc->keep_out(desc->keep_ctx, dir, kind);
}

/* True when cell (u0, v0) .. + du of 'face' may meet the ring of fields. */
static bool fields_near(const Flora3Desc *desc, int face, double u0, double v0, double du)
{
    const Flora3Fields *fl = &desc->fields;
    if (fl->outer <= 0.0) return false;
    const DVec3 mid = flora3i_face_dir(face, u0 + du * 0.5, v0 + du * 0.5);
    const double corner = dvec3_distance(flora3i_face_dir(face, u0, v0), mid) * desc->radius * 1.5;
    const double d = dvec3_distance(mid, fl->centre) * desc->radius;
    return d < fl->outer + corner && d + corner > fl->inner;
}

/* One hedge place at map point (x, z) of line 'line' (its k-th place):
 * planted when it lies in this cell and the ring, is no gap, grows grass
 * by the rule, and is not kept out. */
static void hedge_place(Placer *p, const Flora3FieldFrame *fr, const Flora3Here *lat, Flora3Key cell, int n, double x, double z,
                        Uint64 line, Sint64 k)
{
    const Flora3Desc *desc = p->desc;
    const Flora3Fields *fl = &desc->fields;
    const DVec3 dir = flora3i_field_dir(fr, x, z);
    double u, v;
    if (flora3i_face_of(dir, &u, &v) != cell.face || cell_index(u, n) != cell.i || cell_index(v, n) != cell.j) return;
    const double d = dvec3_distance(dir, fl->centre) * desc->radius;
    if (d < fl->inner || d > fl->outer) return;
    const Uint64 seed = desc->seed ^ fl->seed ^ FLORA3_SALT_HEDGE;
    const Sint64 run = k >= 0 ? k / (Sint64)HEDGE_RUN : (k - (Sint64)HEDGE_RUN + 1) / (Sint64)HEDGE_RUN;   /* floor */
    if (flora3i_unit(flora3i_hash(seed, line, (Uint64)run, 7u), 0) < (double)fl->gap) return;   /* a gate, a gap */
    const Uint64 h = flora3i_hash(seed, line, (Uint64)k, 11u);
    if (p->keep < 1.0f && flora3i_unit(h, 4) >= (double)p->keep) return;
    const double du = 2.0 / (double)n;
    Flora3Here here;
    lattice_at(lat, FLORA3_LAT, (u - (-1.0 + du * cell.i)) / du, (v - (-1.0 + du * cell.j)) / du, &here);
    if (here.grass < HEDGE_GRASS) return;
    const Uint8 shade = (Uint8)(flora3i_mix(h ^ 0x5A5Au) >> 56);
    const Flora3Kind kind = flora3i_unit(h, 2) < (double)fl->hedge_trees ? pick_tree(&here, h) : FLORA3_BUSH;
    if (kept_out(desc, dir, kind)) return;
    if (kind == FLORA3_BUSH) (void)emit(p, kind, dir, h, size_of(kind, h, FLORA3_ITEM_HEDGE), FLORA3_ITEM_HEDGE, shade);
    else (void)emit(p, kind, dir, h, size_of(kind, h, 0) * 0.9f, 0, shade);
}

/* Every hedge crossing wood cell 'cell': the rows' lines (along the map's
 * x) and the columns' lines inside each row (along z), a place every
 * hedge_step metres counted from the map's origin, so two cells agree on
 * the places of a hedge they share. */
static void hedges(Placer *p, Flora3Key cell, int n, const Flora3Here *lat)
{
    const Flora3Fields *fl = &p->desc->fields;
    Flora3FieldFrame fr;
    flora3i_field_frame(fl, p->desc->radius, &fr);
    const double du = 2.0 / (double)n, u0 = -1.0 + du * cell.i, v0 = -1.0 + du * cell.j;
    double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
    for (int c = 0; c < 4; c++) {
        double x, z;
        flora3i_field_map(&fr, flora3i_face_dir(cell.face, u0 + du * (double)(c & 1), v0 + du * (double)(c >> 1)), &x, &z);
        x0 = SDL_min(x0, x); x1 = SDL_max(x1, x);
        z0 = SDL_min(z0, z); z1 = SDL_max(z1, z);
    }
    const double step = SDL_max((double)fl->hedge_step, 0.5), size = SDL_max((double)fl->size, 10.0);
    const int r0 = (int)SDL_floor(z0 / size) - 1, r1 = (int)SDL_floor(z1 / size) + 1;
    for (int row = r0; row <= r1; row++) {
        const double z = flora3i_row_edge(fl, row);   /* the line between rows row - 1 and row */
        if (z >= z0 && z <= z1) {
            for (Sint64 k = (Sint64)SDL_ceil(x0 / step); (double)k * step <= x1; k++) {
                hedge_place(p, &fr, lat, cell, n, (double)k * step, z, ((Uint64)(Uint32)row << 1), k);
            }
        }
        const double za = SDL_max(z, z0), zb = SDL_min(flora3i_row_edge(fl, row + 1), z1);
        if (za >= zb) continue;
        double off, width;
        flora3i_column_span(fl, row, &off, &width);
        const int c0 = (int)SDL_floor((x0 - off) / width) - 1, c1 = (int)SDL_floor((x1 - off) / width) + 1;
        for (int col = c0; col <= c1; col++) {
            const double x = flora3i_column_edge(fl, col, row);
            if (x < x0 || x > x1) continue;
            const Uint64 line = ((((Uint64)(Uint32)row << 32) | (Uint32)col) << 1) | 1u;
            for (Sint64 k = (Sint64)SDL_ceil(za / step); (double)k * step < zb; k++) {
                hedge_place(p, &fr, lat, cell, n, x, (double)k * step, line, k);
            }
        }
    }
}

/* Wood cell (face, i, j) of 'n' a side: its spots, then its hedges. */
static void place_wood(Placer *p, int face, int i, int j, int n)
{
    const Flora3Desc *desc = p->desc;
    Flora3Here lat[FLORA3_LAT * FLORA3_LAT];   /* 25 samples on the stack: about 800 bytes */
    const double du = 2.0 / (double)n, u0 = -1.0 + du * i, v0 = -1.0 + du * j;
    ask_lattice(desc, face, u0, v0, du, FLORA3_LAT, lat);
    const bool fields = fields_near(desc, face, u0, v0, du);
    const Uint64 seed = desc->seed ^ FLORA3_SALT_WOOD;
    for (int sj = 0; sj < FLORA3_SPOTS; sj++) {
        for (int si = 0; si < FLORA3_SPOTS; si++) {
            const Uint64 h = flora3i_hash(seed, (Uint64)face, (Uint64)i * FLORA3_SPOTS + (Uint64)si, (Uint64)j * FLORA3_SPOTS + (Uint64)sj);
            const double fu = ((double)si + 0.5 + (flora3i_unit(h, 1) - 0.5) * JITTER) / (double)FLORA3_SPOTS;
            const double fv = ((double)sj + 0.5 + (flora3i_unit(h, 2) - 0.5) * JITTER) / (double)FLORA3_SPOTS;
            const double u = u0 + du * fu, v = v0 + du * fv;
            const double area = flora3i_spread(u, v);   /* a spot's ground here over a spot's at the face's middle */
            Flora3Here here;
            lattice_at(lat, FLORA3_LAT, fu, fv, &here);
            const DVec3 dir = flora3i_face_dir(face, u, v);
            double open = 1.0;   /* the share of the woods' growth left (none inside a field) */
            Flora3Field fd;
            if (fields && flora3_field_at(&desc->fields, desc->radius, dir, &fd)) open = 1.0 - (double)fd.ring;
            const double t = here.trees * open * area, b = t + here.bushes * open * area, r = b + here.rocks * area;
            const double roll = flora3i_unit(h, 3);
            if (roll >= r) continue;
            const Flora3Kind kind = roll < t ? pick_tree(&here, h) : roll < b ? FLORA3_BUSH : FLORA3_ROCK;
            if (p->keep < 1.0f && ((int)kind >= FLORA3_TREE_KINDS || flora3i_unit(h, 4) >= (double)p->keep)) continue;
            if (kept_out(desc, dir, kind)) continue;
            (void)emit(p, kind, dir, h, size_of(kind, h, 0), 0, (Uint8)(flora3i_mix(h ^ 0x5A5Au) >> 56));
        }
    }
    if (fields) hedges(p, (Flora3Key){ FLORA3_LAYER_ITEMS, face, i, j }, n, lat);
}

/* Cover cell (face, i, j) of 'n' a side: grass tufts (a field's crop in a
 * field), a few flowering, and small stones. */
static void place_cover(Placer *p, int face, int i, int j, int n)
{
    const Flora3Desc *desc = p->desc;
    Flora3Here lat[4];
    const double du = 2.0 / (double)n, u0 = -1.0 + du * i, v0 = -1.0 + du * j;
    ask_lattice(desc, face, u0, v0, du, 2, lat);
    const bool fields = fields_near(desc, face, u0, v0, du);
    const Uint64 seed = desc->seed ^ FLORA3_SALT_COVER;
    for (int sj = 0; sj < FLORA3_COVER_SPOTS; sj++) {
        for (int si = 0; si < FLORA3_COVER_SPOTS; si++) {
            const Uint64 h = flora3i_hash(seed, (Uint64)face, (Uint64)i * FLORA3_COVER_SPOTS + (Uint64)si, (Uint64)j * FLORA3_COVER_SPOTS + (Uint64)sj);
            const double fu = ((double)si + 0.5 + (flora3i_unit(h, 1) - 0.5) * JITTER) / (double)FLORA3_COVER_SPOTS;
            const double fv = ((double)sj + 0.5 + (flora3i_unit(h, 2) - 0.5) * JITTER) / (double)FLORA3_COVER_SPOTS;
            const double u = u0 + du * fu, v = v0 + du * fv;
            const double area = flora3i_spread(u, v);
            Flora3Here here;
            lattice_at(lat, 2, fu, fv, &here);
            const DVec3 dir = flora3i_face_dir(face, u, v);
            double grass = here.grass;
            Uint8 flags = 0, shade = (Uint8)(flora3i_mix(h ^ 0x5A5Au) >> 56);
            Flora3Field fd;
            if (fields && here.grass > 0.0f && flora3_field_at(&desc->fields, desc->radius, dir, &fd) && fd.ring > 0.5f) {
                if (fd.crop == FLORA3_FIELD_CROPS - 1) grass *= 0.05;   /* ploughed earth: a weed or two */
                else if (fd.crop != 2) { grass = 0.9; flags = FLORA3_ITEM_CROP; shade = (Uint8)fd.crop; }   /* 2: pasture, grass as it is */
            }
            const double g = grass * area, r = g + here.rocks * 0.6 * area, roll = flora3i_unit(h, 3);
            if (roll >= r || kept_out(desc, dir, roll < g ? FLORA3_GRASS : FLORA3_ROCK)) continue;
            if (roll < g) {
                Flora3Item *it = emit(p, FLORA3_GRASS, dir, h, size_of(FLORA3_GRASS, h, flags), flags, shade);
                const double w = flora3i_unit(h, 10);
                if (it != NULL) it->variant = (Uint8)(flags != 0 ? 1 : w < 0.1 ? 2 : w < 0.4 ? 1 : 0);   /* a crop's blades are tall; a few tufts flower */
            } else {
                (void)emit(p, FLORA3_ROCK, dir, h, 0.08f + 0.2f * (float)flora3i_unit(h, 8), 0, shade);
            }
        }
    }
}

int flora3_place(const Flora3Desc *desc, Uint64 key, float keep, Flora3Item *out, int max, DVec3 *origin, int *dropped)
{
    const Flora3Key k = flora3i_key_split(key);
    Placer p = { .desc = desc, .out = out, .max = SDL_max(max, 0), .keep = SDL_clamp(keep, 0.0f, 1.0f) };
    p.origin = dvec3_scale(flora3_cell_middle(desc->radius, desc->cell, key, NULL), desc->radius);
    const int n = flora3_cells_per_side(desc->radius, desc->cell, k.layer);
    if (k.layer == FLORA3_LAYER_COVER) {
        place_cover(&p, k.face, k.i, k.j, n);
    } else if (k.layer == FLORA3_LAYER_THIN) {
        for (int b = 0; b < FLORA3_THIN_SPAN; b++) {
            for (int a = 0; a < FLORA3_THIN_SPAN; a++) {
                place_wood(&p, k.face, k.i * FLORA3_THIN_SPAN + a, k.j * FLORA3_THIN_SPAN + b, n * FLORA3_THIN_SPAN);
            }
        }
    } else {
        place_wood(&p, k.face, k.i, k.j, n);
    }
    if (origin != NULL) *origin = p.origin;
    if (dropped != NULL) *dropped += p.dropped;
    return p.count;
}

/* ---- The level choice ---------------------------------------------------------------- */

float flora3_fade(float distance, float edge, float band)
{
    if (band <= 0.0f) return distance < edge ? 0.0f : 1.0f;
    return SDL_clamp((distance - edge) / band, 0.0f, 1.0f);
}

int flora3_item_looks(float distance, const Flora3Levels *lv, Flora3Look out[2])
{
    const float near_band = lv->near * lv->band, items_band = lv->items * lv->band;
    if (distance >= lv->items + items_band) return 0;
    if (distance < lv->near) {
        out[0] = (Flora3Look){ FLORA3_NEAR, 0.0f };
        return 1;
    }
    out[0] = (Flora3Look){ FLORA3_MID, flora3_fade(distance, lv->items, items_band) };
    if (distance >= lv->near + near_band) return 1;
    out[1] = (Flora3Look){ FLORA3_NEAR, flora3_fade(distance, lv->near, near_band) };   /* fading in over the MID one */
    return 2;
}
