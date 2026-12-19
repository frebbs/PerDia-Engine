/* =============================================================================
 * physics/block3d_ray.c: a ray walked through a block grid (see block3d_ray.h)
 *
 * The walk keeps, for each axis, the cell it is in along that axis (a whole
 * number), the number of walls it has crossed that way, and the time of the
 * next wall, worked out afresh from that count each time (never added up).
 * Times are in metres along the ray (the direction is made length 1 first).
 * ============================================================================= */
#include "physics/block3d_ray.h"

#include <SDL3/SDL.h>
#include "physics/block3d_read_internal.h"

/* Further than any time the walk compares against (BLOCK3_RAY_MAX is 65536). */
static const double NEVER = 1.0e300;

/* One axis of the walk. */
typedef struct RayAxis {
    Sint64 cell;   /* the cell the walk is in along this axis (a world position) */
    int    step;   /* +1, -1, or 0 (the ray runs along this axis's walls) */
    double frac;   /* the start's place in its start cell: 0 .. 1 (1 only going down the axis) */
    double u;      /* the direction's part along this axis (the direction has length 1) */
    Sint64 n;      /* walls crossed so far */
    double next;   /* the time of the next wall, NEVER when there is none */
} RayAxis;

bool block3_filter_accepts(const Block3Frame *f, const Block3Filter *filter, Block3Cell cell)
{
    const Uint32 mode = filter != NULL ? filter->mode : (Uint32)BLOCK3_STOP_SOLID;
    switch (mode) {
    case BLOCK3_STOP_NOT_AIR: return cell != 0;
    case BLOCK3_STOP_FLAGS: return (b3r_flags(f->kinds, f->kind_count, cell) & filter->flags) != 0;
    case BLOCK3_STOP_KINDS: {
        const Uint32 k = block3_kind_of(cell);
        return filter->kinds != NULL && ((filter->kinds[k >> 5] >> (k & 31u)) & 1u) != 0;
    }
    default: return (b3r_flags(f->kinds, f->kind_count, cell) & BLOCK3_SOLID) != 0;
    }
}

Vec3 block3_face_normal(int face)
{
    static const float N[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    if (face < 0 || face > 5) return vec3(0, 0, 0);
    return vec3(N[face][0], N[face][1], N[face][2]);
}

Block3Pos block3_face_step(Block3Pos cell, int face)
{
    if (face < 0 || face > 5) return cell;
    const Sint32 d = (face & 1) ? 1 : -1;
    if (face / 2 == 0) cell.x += d;
    else if (face / 2 == 1) cell.y += d;
    else cell.z += d;
    return cell;
}

/* The time of the axis's next wall, from the walls crossed so far. */
static void next_wall(RayAxis *a)
{
    if (a->step > 0) a->next = ((double)(a->n + 1) - a->frac) / a->u;
    else if (a->step < 0) a->next = ((double)a->n + a->frac) / -a->u;
    else a->next = NEVER;
}

/* Sets up one axis: the start's cell and place in it, by the rule that a
 * point on a wall belongs to the cell the ray goes on into. */
static void axis_begin(RayAxis *a, Sint32 origin, double p, double u)
{
    const double fl = SDL_floor(p);   /* exact: a whole number */
    a->cell = (Sint64)origin + (Sint64)fl;
    a->frac = p - fl;                 /* exact: p's bits past the point */
    a->u = u;
    a->step = u > 0.0 ? 1 : u < 0.0 ? -1 : 0;
    if (a->step < 0 && a->frac == 0.0) {   /* on a wall going down: the cell below it */
        a->cell -= 1;
        a->frac = 1.0;
    }
    a->n = 0;
    next_wall(a);
}

static bool in_range(Sint64 v)
{
    return v >= SDL_MIN_SINT32 && v <= SDL_MAX_SINT32;
}

static bool finite_vec(Vec3 v)
{
    /* x - x is 0 for a finite x and NaN for NaN or an infinity. */
    return (v.x - v.x) == 0.0f && (v.y - v.y) == 0.0f && (v.z - v.z) == 0.0f;
}

static Block3Pos pos_of(const RayAxis ax[3])
{
    return (Block3Pos){ (Sint32)ax[0].cell, (Sint32)ax[1].cell, (Sint32)ax[2].cell };
}

/* The face of a hit entered by the last step ('mask': the axes it stepped):
 * the first of y, x, z whose cell in front is not accepted, else the first. */
static int entered_face(const Block3Frame *f, const Block3Filter *filter, B3Reader *rd, const RayAxis ax[3], Uint32 mask)
{
    static const int ORDER[3] = { 1, 0, 2 };
    int first = BLOCK3_FACE_NONE;
    const bool several = (mask & (mask - 1u)) != 0;
    for (int i = 0; i < 3; i++) {
        const int a = ORDER[i];
        if (!(mask & (1u << a))) continue;
        const int face = a * 2 + (ax[a].step > 0 ? 0 : 1);   /* stepping +x enters by the -x face */
        if (!several) return face;
        if (first < 0) first = face;
        Sint64 c[3] = { ax[0].cell, ax[1].cell, ax[2].cell };
        c[a] -= ax[a].step;
        if (!block3_filter_accepts(f, filter, b3r_get(rd, c[0], c[1], c[2]))) return face;
    }
    return first;
}

/* Fills the answer for a hit entered at time 't' by the last step. */
static void fill_hit(Block3Ray *out, const Block3Frame *f, const Block3Filter *filter, B3Reader *rd, const RayAxis ax[3],
                     Uint32 mask, const double from[3], double t)
{
    out->hit = true;
    out->cell = pos_of(ax);
    out->face = entered_face(f, filter, rd, ax, mask);
    out->before = block3_face_step(out->cell, out->face);
    out->normal = block3_face_normal(out->face);
    out->distance = (float)t;
    const Sint32 origin[3] = { f->origin.x, f->origin.y, f->origin.z };
    double p[3];
    for (int a = 0; a < 3; a++) p[a] = from[a] + ax[a].u * t;
    /* On the face's own plane exactly: the wall is a whole number of cells from the origin. */
    const int fa = out->face / 2;
    p[fa] = (double)(ax[fa].cell + (ax[fa].step > 0 ? 0 : 1) - (Sint64)origin[fa]);
    out->point = vec3((float)p[0], (float)p[1], (float)p[2]);
}

Block3Ray block3_ray(const Block3Frame *f, Vec3 from, Vec3 dir, float length, const Block3Filter *filter)
{
    Block3Ray out;
    SDL_memset(&out, 0, sizeof out);
    out.face = BLOCK3_FACE_NONE;
    if (!finite_vec(from) || !finite_vec(dir) || !(length == length)) return out;   /* length != length: NaN */
    const double dx = dir.x, dy = dir.y, dz = dir.z;
    const double dl = SDL_sqrt(dx * dx + dy * dy + dz * dz);   /* sqrt is rounded exactly by IEEE rules */
    double len = SDL_clamp((double)length, 0.0, (double)BLOCK3_RAY_MAX);
    const double u[3] = { dl > 0.0 ? dx / dl : 0.0, dl > 0.0 ? dy / dl : 0.0, dl > 0.0 ? dz / dl : 0.0 };
    if (dl == 0.0) len = 0.0;
    const double p[3] = { from.x, from.y, from.z };
    const Sint32 origin[3] = { f->origin.x, f->origin.y, f->origin.z };
    RayAxis ax[3];
    for (int a = 0; a < 3; a++) {
        axis_begin(&ax[a], origin[a], p[a], u[a]);
        if (!in_range(ax[a].cell)) return out;
    }
    B3Reader rd;
    b3r_begin(&rd, f->grid);
    Block3Cell last = 0;
    bool last_known = false, last_accepted = false;
    Uint32 mask = 0;   /* the axes the last step crossed (0: none yet, the start) */
    double t = 0.0;
    for (;;) {
        const Block3Cell c = b3r_get(&rd, ax[0].cell, ax[1].cell, ax[2].cell);
        out.visited++;
        if (!last_known || c != last) {   /* most cells repeat the one before (air): no table look */
            last = c;
            last_accepted = block3_filter_accepts(f, filter, c);
            last_known = true;
        }
        if (last_accepted) {
            out.value = c;
            if (mask == 0) {   /* the start's own cell */
                out.hit = out.inside = true;
                out.cell = out.before = pos_of(ax);
                out.point = from;
                return out;
            }
            fill_hit(&out, f, filter, &rd, ax, mask, p, t);
            return out;
        }
        const double tn = SDL_min(ax[0].next, SDL_min(ax[1].next, ax[2].next));
        if (!(tn < len)) break;   /* the next cell begins at or past the end */
        mask = 0;
        bool inside_range = true;
        for (int a = 0; a < 3; a++) {
            if (ax[a].next != tn) continue;   /* the walls met at this same time: all crossed together */
            ax[a].cell += ax[a].step;
            ax[a].n++;
            next_wall(&ax[a]);
            mask |= 1u << a;
            inside_range = inside_range && in_range(ax[a].cell);
        }
        t = tn;
        if (!inside_range) {   /* past the cells the grid can name: stop there */
            for (int a = 0; a < 3; a++) ax[a].cell = SDL_clamp(ax[a].cell, (Sint64)SDL_MIN_SINT32, (Sint64)SDL_MAX_SINT32);
            len = t;
            break;
        }
    }
    out.cell = out.before = pos_of(ax);
    out.distance = (float)len;
    out.point = vec3((float)(p[0] + u[0] * len), (float)(p[1] + u[1] * len), (float)(p[2] + u[2] * len));
    return out;
}
