/* =============================================================================
 * physics/block3d_sweep.c: a box moved through a block grid, and the
 *                          questions about a box (see block3d_sweep.h)
 *
 * Inside, a box is three SweepAxis, one per axis: its low and high faces at
 * the start, counted in cells from 'base' (the world cell the start's
 * centre is in), and its move. A layer of cells along an axis is a whole
 * number j (local: the world's cell is base + j).
 *
 * The time a face meets a wall, and the times a moving box covers a layer
 * along another axis, are worked out with the SAME two formulas (enter_time
 * and exit_time) everywhere: so when two walls are met at once (a box
 * moving onto a corner), the axes agree on which came first, and a cell
 * under the corner is never missed by both.
 * ============================================================================= */
#include "physics/block3d_sweep.h"

#include <SDL3/SDL.h>
#include "physics/block3d_read_internal.h"

static const double NEVER = 1.0e300;
/* The farthest from the frame's origin a box is taken, metres (a float
 * there is long past any use; this only keeps the sums whole numbers). */
static const double FAR = 1.0e9;

/* One axis of a box. */
typedef struct SweepAxis {
    Sint64 base;    /* the world cell of local cell 0 */
    double lo, hi;  /* the box's faces at the start, local */
    double d;       /* its move, metres */
    int    step;    /* the move's sign: +1, -1, 0 */
    Sint64 k;       /* the next layer the leading face enters */
    double t;       /* when (a share of the move), NEVER when not within the move */
    double limit;   /* the last time looked at: the move's end plus the gap */
} SweepAxis;

typedef struct Sweeper {
    const Block3Frame *f;
    B3Reader           rd;
    SweepAxis          ax[3];
    Uint32             visited;
} Sweeper;

static bool solid(Sweeper *w, const Sint64 local[3], Block3Cell *value)
{
    const Block3Cell c = b3r_get(&w->rd, w->ax[0].base + local[0], w->ax[1].base + local[1], w->ax[2].base + local[2]);
    w->visited++;
    *value = c;
    return (b3r_flags(w->f->kinds, w->f->kind_count, c) & BLOCK3_SOLID) != 0;
}

static Block3Pos world_pos(const Sweeper *w, const Sint64 local[3])
{
    Sint64 p[3];
    for (int a = 0; a < 3; a++) p[a] = SDL_clamp(w->ax[a].base + local[a], (Sint64)SDL_MIN_SINT32, (Sint64)SDL_MAX_SINT32);
    return (Block3Pos){ (Sint32)p[0], (Sint32)p[1], (Sint32)p[2] };
}

/* Sets up the box: centre 'c' and half size 'h' along one axis, moving 'd'.
 * False when the numbers are not finite or absurdly far. */
static bool axis_begin(SweepAxis *a, Sint32 origin, float c, float h, double d)
{
    const double p = c, half = h > 0.0f ? (double)h : 0.0;   /* a NaN or negative half: 0 */
    const double most = (double)BLOCK3_SWEEP_MAX;
    if (!(p > -FAR && p < FAR && d >= -most && d <= most && half < FAR)) return false;
    const double fl = SDL_floor(p);
    a->base = (Sint64)origin + (Sint64)fl;
    a->lo = (p - fl) - half;
    a->hi = (p - fl) + half;
    a->d = d;
    a->step = d > 0.0 ? 1 : d < 0.0 ? -1 : 0;
    return true;
}

/* The time the box's leading face along this axis reaches layer j, and the
 * time its trailing face leaves it (shares of the move; the axis moves). */
static double enter_time(const SweepAxis *a, Sint64 j)
{
    return a->step > 0 ? ((double)j - a->hi) / a->d : (a->lo - (double)(j + 1)) / -a->d;
}

static double exit_time(const SweepAxis *a, Sint64 j)
{
    return a->step > 0 ? ((double)(j + 1) - a->lo) / a->d : (a->hi - (double)j) / -a->d;
}

/* The layers the box covers along this axis just after time 'te': those it
 * has entered (enter_time <= te) and not left (exit_time > te). A guess from
 * the faces' places, then put right by the two times (a step or two). */
static void cover(const SweepAxis *a, double te, Sint64 *jmin, Sint64 *jmax)
{
    if (a->step == 0) {   /* not moving this way: the layers it overlaps (touching is not overlapping) */
        *jmin = (Sint64)SDL_floor(a->lo);
        *jmax = (Sint64)SDL_ceil(a->hi) - 1;
        return;
    }
    Sint64 g0 = (Sint64)SDL_floor(a->lo + a->d * te), g1 = (Sint64)SDL_ceil(a->hi + a->d * te) - 1;
    for (int i = 0; i < 4; i++) {   /* each test moves a bound by one at most; a guess is out by one at most */
        if (a->step > 0) {   /* entered: j up to the last; not left: j from the first */
            if (enter_time(a, g1 + 1) <= te) g1++;
            else if (enter_time(a, g1) > te) g1--;
            if (exit_time(a, g0 - 1) > te) g0--;
            else if (exit_time(a, g0) <= te) g0++;
        } else {             /* going down: entered from the top, left from the bottom */
            if (enter_time(a, g0 - 1) <= te) g0--;
            else if (enter_time(a, g0) > te) g0++;
            if (exit_time(a, g1 + 1) > te) g1++;
            else if (exit_time(a, g1) <= te) g1--;
        }
    }
    *jmin = g0;
    *jmax = g1;
}

/* The layers a box with faces lo, hi is INSIDE (deeper than BLOCK3_TOUCH). */
static void inside_range(double lo, double hi, Sint64 *jmin, Sint64 *jmax)
{
    *jmin = (Sint64)SDL_floor(lo + (double)BLOCK3_TOUCH);
    *jmax = (Sint64)SDL_ceil(hi - (double)BLOCK3_TOUCH) - 1;
}

/* Whether the box, moved by 'share' of its move, is inside a solid cell
 * (the first found in '*at', '*value'). */
static bool inside_any(Sweeper *w, double share, Sint64 at[3], Block3Cell *value)
{
    Sint64 lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        const double m = w->ax[a].d * share;
        inside_range(w->ax[a].lo + m, w->ax[a].hi + m, &lo[a], &hi[a]);
        if (lo[a] > hi[a]) return false;
    }
    Sint64 l[3];
    for (l[1] = lo[1]; l[1] <= hi[1]; l[1]++)
        for (l[2] = lo[2]; l[2] <= hi[2]; l[2]++)
            for (l[0] = lo[0]; l[0] <= hi[0]; l[0]++) {
                if (solid(w, l, value)) {
                    for (int a = 0; a < 3; a++) at[a] = l[a];
                    return true;
                }
            }
    return false;
}

/* The layer k along axis 'a', entered at time 'te', under the box's
 * cross-section then: the first solid cell whose face toward the box is
 * EXPOSED (the cell behind it, where the box comes from, is not solid).
 * Here is where a kind's own shape (a slab, stairs) would be read, as its
 * boxes instead of the whole cube: a follow-up. */
static bool layer_contact(Sweeper *w, int a, Sint64 k, double te, Sint64 at[3], Block3Cell *value)
{
    const int b = (a + 1) % 3, c = (a + 2) % 3;
    Sint64 b0, b1, c0, c1;
    cover(&w->ax[b], te, &b0, &b1);
    cover(&w->ax[c], te, &c0, &c1);
    Sint64 l[3];
    l[a] = k;
    for (l[c] = c0; l[c] <= c1; l[c]++) {
        for (l[b] = b0; l[b] <= b1; l[b]++) {
            if (!solid(w, l, value)) continue;
            Sint64 behind[3] = { l[0], l[1], l[2] };
            behind[a] -= w->ax[a].step;
            Block3Cell back;
            if (solid(w, behind, &back)) continue;   /* a seam inside the solid: no face to meet */
            for (int i = 0; i < 3; i++) at[i] = l[i];
            return true;
        }
    }
    return false;
}

/* The first layer the leading face meets along a moving axis: a layer the
 * box is in by no more than BLOCK3_TOUCH counts as met at once. */
static void first_event(SweepAxis *a)
{
    if (a->step == 0) {
        a->t = NEVER;
        return;
    }
    a->k = a->step > 0 ? (Sint64)SDL_ceil(a->hi - (double)BLOCK3_TOUCH) : (Sint64)SDL_floor(a->lo + (double)BLOCK3_TOUCH) - 1;
    a->limit = 1.0 + (double)BLOCK3_SWEEP_GAP / (a->d > 0.0 ? a->d : -a->d);
    a->t = enter_time(a, a->k);
    if (a->t > a->limit) a->t = NEVER;
}

static void next_event(SweepAxis *a)
{
    a->k += a->step;
    a->t = enter_time(a, a->k);
    if (a->t > a->limit) a->t = NEVER;
}

/* The walk: the walls the leading faces meet, soonest first, until a layer
 * holds an exposed face. True with the answer filled. */
static bool walk(Sweeper *w, Block3Sweep *out)
{
    static const int ORDER[3] = { 1, 0, 2 };   /* y first: a box landing on an edge stands on it */
    for (int a = 0; a < 3; a++) first_event(&w->ax[a]);
    for (;;) {
        const double t = SDL_min(w->ax[0].t, SDL_min(w->ax[1].t, w->ax[2].t));
        if (t >= NEVER) return false;
        const double te = SDL_clamp(t, 0.0, 1.0);   /* the cross-section: never before the start or past the end */
        double stop = NEVER;
        for (int i = 0; i < 3; i++) {
            SweepAxis *ax = &w->ax[ORDER[i]];
            Sint64 at[3];
            Block3Cell v;
            if (ax->t != t || !layer_contact(w, ORDER[i], ax->k, te, at, &v)) continue;
            const double f = t - (double)BLOCK3_SWEEP_GAP / (ax->d > 0.0 ? ax->d : -ax->d);
            if (stop >= NEVER) {   /* the first face touched names the normal */
                out->face = ORDER[i] * 2 + (ax->step > 0 ? 0 : 1);
                out->cell = world_pos(w, at);
                out->value = v;
            }
            stop = SDL_min(stop, f);
        }
        if (stop < NEVER) {
            out->hit = true;
            out->fraction = (float)SDL_clamp(stop, 0.0, 1.0);
            out->normal = block3_face_normal(out->face);
            return true;
        }
        for (int a = 0; a < 3; a++)
            if (w->ax[a].t == t) next_event(&w->ax[a]);
    }
}

Block3Sweep block3_sweep(const Block3Frame *f, Vec3 start, Vec3 end, Vec3 half)
{
    Block3Sweep out;
    SDL_memset(&out, 0, sizeof out);
    out.fraction = 1.0f;
    out.end = end;
    out.face = BLOCK3_FACE_NONE;
    Sweeper w;
    w.f = f;
    w.visited = 0;
    b3r_begin(&w.rd, f->grid);
    const Sint32 origin[3] = { f->origin.x, f->origin.y, f->origin.z };
    const float s[3] = { start.x, start.y, start.z }, e[3] = { end.x, end.y, end.z }, h[3] = { half.x, half.y, half.z };
    bool ok = true;
    for (int a = 0; a < 3; a++) ok = ok && axis_begin(&w.ax[a], origin[a], s[a], h[a], (double)e[a] - (double)s[a]);
    if (!ok) {   /* not finite, absurdly far or too long a move: refused, as if stuck */
        out.fraction = 0.0f;
        out.end = start;
        out.hit = out.start_solid = out.all_solid = true;
        return out;
    }
    Sint64 at[3];
    Block3Cell v;
    if (inside_any(&w, 0.0, at, &v)) {
        out.start_solid = true;
        if (inside_any(&w, 1.0, at, &v)) {   /* never gets out: refused */
            out.fraction = 0.0f;
            out.end = start;
            out.hit = out.all_solid = true;
            out.cell = world_pos(&w, at);
            out.value = v;
            out.visited = w.visited;
            return out;
        }
    }
    if (walk(&w, &out)) {
        const double fr = out.fraction;
        out.end = vec3((float)((double)s[0] + w.ax[0].d * fr), (float)((double)s[1] + w.ax[1].d * fr),
                       (float)((double)s[2] + w.ax[2].d * fr));
    }
    out.visited = w.visited;
    return out;
}

/* ---- Questions about a box ------------------------------------------------------- */

/* Sets up a still box for the questions below. */
static bool still_box(Sweeper *w, const Block3Frame *f, Vec3 centre, Vec3 half)
{
    w->f = f;
    w->visited = 0;
    b3r_begin(&w->rd, f->grid);
    return axis_begin(&w->ax[0], f->origin.x, centre.x, half.x, 0.0) && axis_begin(&w->ax[1], f->origin.y, centre.y, half.y, 0.0) &&
           axis_begin(&w->ax[2], f->origin.z, centre.z, half.z, 0.0);
}

bool block3_box_overlaps(const Block3Frame *f, Vec3 centre, Vec3 half)
{
    Sweeper w;
    if (!still_box(&w, f, centre, half)) return true;   /* not a place: never free */
    Sint64 at[3];
    Block3Cell v;
    return inside_any(&w, 0.0, at, &v);
}

Uint32 block3_box_cells(const Block3Frame *f, Vec3 centre, Vec3 half, Block3Pos *out, Uint32 cap)
{
    Sweeper w;
    if (!still_box(&w, f, centre, half)) return 0;
    Sint64 lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        inside_range(w.ax[a].lo, w.ax[a].hi, &lo[a], &hi[a]);
        if (lo[a] > hi[a]) return 0;
    }
    Uint32 n = 0;
    Sint64 l[3];
    Block3Cell v;
    for (l[1] = lo[1]; l[1] <= hi[1]; l[1]++)
        for (l[2] = lo[2]; l[2] <= hi[2]; l[2]++)
            for (l[0] = lo[0]; l[0] <= hi[0]; l[0]++) {
                if (!solid(&w, l, &v)) continue;
                if (out != NULL && n < cap) out[n] = world_pos(&w, l);
                n++;
            }
    return n;
}

/* ---- Standing on, and in -------------------------------------------------------- */

/* The world cell holding frame position 'p' along one axis. */
static Sint64 cell_of(Sint32 origin, float p)
{
    return (Sint64)origin + (Sint64)SDL_floor((double)p);
}

static Block3Pos clamp_pos(Sint64 x, Sint64 y, Sint64 z)
{
    return (Block3Pos){ (Sint32)SDL_clamp(x, (Sint64)SDL_MIN_SINT32, (Sint64)SDL_MAX_SINT32),
                        (Sint32)SDL_clamp(y, (Sint64)SDL_MIN_SINT32, (Sint64)SDL_MAX_SINT32),
                        (Sint32)SDL_clamp(z, (Sint64)SDL_MIN_SINT32, (Sint64)SDL_MAX_SINT32) };
}

/* The solid cell of layer 'y' under the box's footprint: the one under the
 * feet's middle, else the nearest to it (the first in z, x order on a tie). */
static bool ground_cell(const Block3Frame *f, B3Reader *rd, Vec3 feet, float hw, Sint64 y, Block3Pos *at, Block3Cell *value)
{
    const Sint64 mx = cell_of(f->origin.x, feet.x), mz = cell_of(f->origin.z, feet.z);
    const Sint64 x0 = cell_of(f->origin.x, feet.x - hw), x1 = cell_of(f->origin.x, feet.x + hw);
    const Sint64 z0 = cell_of(f->origin.z, feet.z - hw), z1 = cell_of(f->origin.z, feet.z + hw);
    double best = NEVER;
    for (Sint64 z = z0; z <= z1; z++) {
        for (Sint64 x = x0; x <= x1; x++) {
            const Block3Cell c = b3r_get(rd, x, y, z);
            if (!(b3r_flags(f->kinds, f->kind_count, c) & BLOCK3_SOLID)) continue;
            /* From the feet to the nearest point of the cell's top, in the frame. */
            const double cx = SDL_clamp((double)feet.x, (double)(x - f->origin.x), (double)(x - f->origin.x + 1));
            const double cz = SDL_clamp((double)feet.z, (double)(z - f->origin.z), (double)(z - f->origin.z + 1));
            double dd = (cx - feet.x) * (cx - feet.x) + (cz - feet.z) * (cz - feet.z);
            if (x == mx && z == mz) dd = -1.0;   /* under the middle: always first */
            if (dd < best) {
                best = dd;
                *at = clamp_pos(x, y, z);
                *value = c;
            }
        }
    }
    return best < NEVER;
}

Block3Stand block3_stand(const Block3Frame *f, Vec3 feet, float half_width, float eye)
{
    Block3Stand s;
    SDL_memset(&s, 0, sizeof s);
    if (!(feet.x > -FAR && feet.x < FAR && feet.y > -FAR && feet.y < FAR && feet.z > -FAR && feet.z < FAR)) return s;
    B3Reader rd;
    b3r_begin(&rd, f->grid);
    const float hw = half_width > 0.0f ? half_width : 0.0f;
    const Sint64 x = cell_of(f->origin.x, feet.x), z = cell_of(f->origin.z, feet.z);
    const Sint64 below = cell_of(f->origin.y, feet.y - BLOCK3_STAND_PROBE);
    s.on = ground_cell(f, &rd, feet, hw, below, &s.under_cell, &s.under);
    const Sint64 fy = cell_of(f->origin.y, feet.y + BLOCK3_STAND_PROBE), ey = cell_of(f->origin.y, feet.y + eye);
    s.feet_cell = clamp_pos(x, fy, z);
    s.feet = b3r_get(&rd, x, fy, z);
    s.eyes_cell = clamp_pos(x, ey, z);
    s.eyes = b3r_get(&rd, x, ey, z);
    s.feet_liquid = (b3r_flags(f->kinds, f->kind_count, s.feet) & BLOCK3_LIQUID) != 0;
    s.eyes_liquid = (b3r_flags(f->kinds, f->kind_count, s.eyes) & BLOCK3_LIQUID) != 0;
    s.eyes_solid = (b3r_flags(f->kinds, f->kind_count, s.eyes) & BLOCK3_SOLID) != 0;
    return s;
}

float block3_liquid_depth(const Block3Frame *f, Vec3 feet, float reach)
{
    const double most = SDL_clamp((double)reach, 0.0, (double)BLOCK3_LIQUID_REACH);   /* NaN: 0 */
    if (!(feet.x > -FAR && feet.x < FAR && feet.y > -FAR && feet.y < FAR && feet.z > -FAR && feet.z < FAR) || !(most > 0.0)) return 0.0f;
    B3Reader rd;
    b3r_begin(&rd, f->grid);
    const Sint64 x = cell_of(f->origin.x, feet.x), z = cell_of(f->origin.z, feet.z);
    Sint64 y = cell_of(f->origin.y, feet.y + BLOCK3_STAND_PROBE);
    if (!(b3r_flags(f->kinds, f->kind_count, b3r_get(&rd, x, y, z)) & BLOCK3_LIQUID)) return 0.0f;
    /* Up the column while the cells are liquid and the top is within reach. */
    double top = (double)(y + 1 - f->origin.y) - (double)feet.y;
    while (top < most && (b3r_flags(f->kinds, f->kind_count, b3r_get(&rd, x, y + 1, z)) & BLOCK3_LIQUID)) {
        y++;
        top += 1.0;
    }
    return (float)SDL_min(top, most);
}

/* ---- The nearest free place -------------------------------------------------------- */

enum { FREE_MAX = 2 * (2 * 8 + 3) + 1 };   /* the places tried along one axis at BLOCK3_FREE_REACH */

/* The centres tried along one axis, nearest first: where the box is, and
 * each place that puts one of its faces BLOCK3_SWEEP_GAP off a wall (the
 * nearest free place has each coordinate either unchanged or so: the free
 * places are boxes lined up with the walls). Returns how many. */
static int free_candidates(double c, double h, double reach, double out[FREE_MAX])
{
    const double gap = (double)BLOCK3_SWEEP_GAP;
    int n = 0;
    out[n++] = c;
    for (double wall = SDL_floor(c - h - reach) - 1.0; wall <= c + h + reach + 1.0 && n + 2 <= FREE_MAX; wall += 1.0) {
        const double up = wall + gap + h, down = wall - gap - h;   /* low face just above the wall, high face just below */
        if (SDL_fabs(up - c) <= reach && up != c) out[n++] = up;
        if (SDL_fabs(down - c) <= reach && down != c) out[n++] = down;
    }
    for (int i = 1; i < n; i++) {   /* nearest first; the lower first on a tie (a fixed order) */
        const double v = out[i];
        int j = i;
        while (j > 1 && (SDL_fabs(out[j - 1] - c) > SDL_fabs(v - c) || (SDL_fabs(out[j - 1] - c) == SDL_fabs(v - c) && out[j - 1] > v))) {
            out[j] = out[j - 1];
            j--;
        }
        out[j] = v;
    }
    return n;
}

bool block3_free_place(const Block3Frame *f, Vec3 centre, Vec3 half, float reach, Vec3 *out)
{
    const double r = SDL_clamp((double)reach, 0.0, (double)BLOCK3_FREE_REACH);
    const double c[3] = { centre.x, centre.y, centre.z }, h[3] = { half.x, half.y, half.z };
    for (int a = 0; a < 3; a++)
        if (!(c[a] > -FAR && c[a] < FAR && h[a] >= 0.0 && h[a] < FAR)) return false;
    double cand[3][FREE_MAX];
    int n[3];
    for (int a = 0; a < 3; a++) n[a] = free_candidates(c[a], h[a], r, cand[a]);
    double best = NEVER;
    Vec3 found = centre;
    /* Nearest first along each axis, so a loop stops as soon as its own part is no nearer than the best. */
    for (int i = 0; i < n[1]; i++) {
        const double dy = (cand[1][i] - c[1]) * (cand[1][i] - c[1]);
        if (dy >= best) break;
        for (int j = 0; j < n[0]; j++) {
            const double dx = (cand[0][j] - c[0]) * (cand[0][j] - c[0]);
            if (dy + dx >= best) break;
            for (int k = 0; k < n[2]; k++) {
                const double dz = (cand[2][k] - c[2]) * (cand[2][k] - c[2]);
                if (dy + dx + dz >= best) break;
                const Vec3 p = vec3((float)cand[0][j], (float)cand[1][i], (float)cand[2][k]);
                if (block3_box_overlaps(f, p, half)) continue;
                best = dy + dx + dz;
                found = p;
            }
        }
    }
    if (best >= NEVER) return false;
    *out = found;
    return true;
}
