/* =============================================================================
 * systems/level3d_text_solids.c: the level reader's single solids (see
 *                                level3d_text.h and level3d_text_internal.h)
 *
 * box, block, prism and ramp make ONE brush each (brush3_box, brush3_prism,
 * brush3_cut); it is kept open in the L3Parse so that 'cut' lines after it
 * can still slant it, and written when another line comes
 * (level3_internal_flush_solid). 'turn <degrees>' on its line turns it
 * about the upright line through its middle WHEN IT IS WRITTEN, after its
 * cuts: a solid is shaped square to the axes and then turned
 * (brush3_turn), so the cuts' numbers stay easy.
 *
 * steps makes a brush for each step at once.
 *
 * Rooms and walls are in level3d_text_rooms.c.
 * ============================================================================= */
#include "systems/level3d_text_internal.h"

#include <SDL3/SDL.h>

static const char *const SIDES[L3_SIDE_COUNT] = { "north", "south", "east", "west", "floor", "ceil" };

static const float MIN_SIZE = 0.001f;    /* a solid thinner than this along an axis is a mistake (or a piece not made) */
static const float DEGREES = SDL_PI_F / 180.0f;   /* radians in one degree */

/* ---- Small pieces -------------------------------------------------------- */

void level3_internal_emit_brush(L3Parse *p, const Brush3 *b, const Level3Surface *surface)
{
    const int slot = p->seen.brushes++;
    if (!p->write || slot >= p->out->brush_max) return;
    p->out->brushes[slot] = *b;   /* a Brush3 is plain data: '=' copies all of it */
    if (p->out->surfaces != NULL) p->out->surfaces[slot] = *surface;
}

void level3_internal_flush_solid(L3Parse *p)
{
    if (!p->solid_open) return;
    p->solid_open = false;
    if (p->solid_turn != 0.0f) brush3_turn(&p->solid, p->solid_pivot, p->solid_turn);
    level3_internal_emit_brush(p, &p->solid, &p->solid_surface);
}

void level3_internal_emit_box(L3Parse *p, Vec3 lo, Vec3 hi, const Level3Surface *s)
{
    if (hi.x - lo.x < MIN_SIZE || hi.y - lo.y < MIN_SIZE || hi.z - lo.z < MIN_SIZE) return;
    Brush3 b;
    brush3_box(&b, lo, hi, s->side);
    level3_internal_emit_brush(p, &b, s);
}

void level3_internal_corners(const L3Parse *p, Vec3 a, Vec3 b, Vec3 *lo, Vec3 *hi)
{
    *lo = vec3_add(vec3(SDL_min(a.x, b.x), SDL_min(a.y, b.y), SDL_min(a.z, b.z)), p->origin);
    *hi = vec3_add(vec3(SDL_max(a.x, b.x), SDL_max(a.y, b.y), SDL_max(a.z, b.z)), p->origin);
}

int level3_internal_side(const char *word)
{
    return lineparse_key(word, SIDES, L3_SIDE_COUNT);
}

/* A solid's option words after its numbers: 'mat <m>' (or the default
 * one) for its sides, 'top <m>' and 'bottom <m>' for its faces looking up
 * and down, 'turn <degrees>' ('*turn', radians; 0 without it). */
static bool solid_opts(L3Parse *p, char **rest, const char *stmt, Level3Surface *s, float *turn)
{
    L3Mat mat = p->defaults.mat, top = { false, 0 }, bottom = { false, 0 };
    const char *word;
    *turn = 0.0f;
    while ((word = lineparse_word(rest)) != NULL) {
        L3Mat *named = level3_internal_same(word, "mat") ? &mat : (level3_internal_same(word, "top") ? &top : (level3_internal_same(word, "bottom") ? &bottom : NULL));
        if (named != NULL) {
            if (!level3_internal_material(p, rest, word, named)) return false;
        } else if (level3_internal_same(word, "turn")) {
            float degrees = 0.0f;
            if (!level3_internal_num(p, rest, stmt, "the turn in degrees", &degrees)) return false;
            *turn = degrees * DEGREES;
        } else {
            return level3_internal_unknown(p, stmt, word);
        }
    }
    if (!mat.set) return lineparse_fail(&p->lp, "'%s' needs 'mat <material>' (or a 'default mat' line before it)", stmt);
    *s = (Level3Surface){ mat.id, top.set ? top.id : mat.id, bottom.set ? bottom.id : mat.id, p->lp.line };
    return true;
}

/* Keeps the solid just made open for 'cut' lines; 'pivot' is what its
 * 'turn' (already in p->solid_turn) turns it about. */
static void open_solid(L3Parse *p, Vec3 pivot)
{
    p->solid_pivot = pivot;
    p->solid_open = true;   /* written when the next line is not a 'cut' */
}

/* True if the box lo..hi has a size along every axis; else the mistake. */
static bool has_size(L3Parse *p, const char *stmt, Vec3 lo, Vec3 hi)
{
    if (hi.x - lo.x >= MIN_SIZE && hi.y - lo.y >= MIN_SIZE && hi.z - lo.z >= MIN_SIZE) return true;
    return lineparse_fail(&p->lp, "'%s': the solid has no size along %s", stmt, hi.x - lo.x < MIN_SIZE ? "x" : (hi.y - lo.y < MIN_SIZE ? "y" : "z"));
}

/* ---- One brush: box, block, prism, cut ----------------------------------- */

bool level3_internal_box(L3Parse *p, char *rest, bool block)
{
    const char *stmt = block ? "block" : "box";
    Vec3 a, b, lo, hi;
    if (!level3_internal_vec(p, &rest, stmt, block ? "the middle of its foot (x y z)" : "the first corner (x y z)", &a) ||
        !level3_internal_vec(p, &rest, stmt, block ? "its size (x y z)" : "the second corner (x y z)", &b)) {
        return false;
    }
    if (block) {
        /* 'block x y z sx sy sz': standing on (x y z), sx wide, sy tall, sz deep. */
        if (b.x <= 0.0f || b.y <= 0.0f || b.z <= 0.0f) return lineparse_fail(&p->lp, "'block': every size must be above 0");
        const Vec3 foot = a, size = b;
        a = vec3(foot.x - size.x * 0.5f, foot.y, foot.z - size.z * 0.5f);
        b = vec3(foot.x + size.x * 0.5f, foot.y + size.y, foot.z + size.z * 0.5f);
    }
    level3_internal_corners(p, a, b, &lo, &hi);
    if (!has_size(p, stmt, lo, hi) || !solid_opts(p, &rest, stmt, &p->solid_surface, &p->solid_turn)) return false;
    brush3_box(&p->solid, lo, hi, p->solid_surface.side);
    open_solid(p, vec3_scale(vec3_add(lo, hi), 0.5f));
    return true;
}

bool level3_internal_prism(L3Parse *p, char *rest)
{
    Vec3 at;
    float radius = 0.0f, height = 0.0f, sides = 0.0f;
    if (!level3_internal_vec(p, &rest, "prism", "the middle of its foot (x y z)", &at) ||
        !level3_internal_num(p, &rest, "prism", "the radius", &radius) || !level3_internal_num(p, &rest, "prism", "the height", &height) ||
        !level3_internal_num(p, &rest, "prism", "the number of sides", &sides)) {
        return false;
    }
    if (radius < MIN_SIZE || height < MIN_SIZE) return lineparse_fail(&p->lp, "'prism': the radius and the height must be above 0");
    if (sides != SDL_floorf(sides) || sides < 3.0f || sides > (float)(BRUSH3_MAX_PLANES - 2)) {
        return lineparse_fail(&p->lp, "'prism': the sides are a whole number, 3 to %d", BRUSH3_MAX_PLANES - 2);
    }
    if (!solid_opts(p, &rest, "prism", &p->solid_surface, &p->solid_turn)) return false;
    brush3_prism(&p->solid, vec3_add(at, p->origin), radius, height, (int)sides, p->solid_surface.side);
    open_solid(p, vec3_add(at, p->origin));
    return true;
}

/* 'ramp x0 y0 z0 x1 y1 z1 <north|south|east|west> [mat ...] [turn d]': the
 * box between the corners with everything above a slope cut away. The
 * slope climbs from the box's bottom edge on the side away from the one
 * named to its top edge on the side named. */
bool level3_internal_ramp(L3Parse *p, char *rest)
{
    Vec3 a, b, lo, hi;
    if (!level3_internal_vec(p, &rest, "ramp", "the first corner (x y z)", &a) ||
        !level3_internal_vec(p, &rest, "ramp", "the second corner (x y z)", &b)) {
        return false;
    }
    const char *word = lineparse_word(&rest);
    const int side = word == NULL ? -1 : level3_internal_side(word);
    if (side < 0 || side > L3_WEST) return lineparse_fail(&p->lp, "'ramp': the way up (north, south, east or west) is missing after the corners");
    level3_internal_corners(p, a, b, &lo, &hi);
    if (!has_size(p, "ramp", lo, hi) || !solid_opts(p, &rest, "ramp", &p->solid_surface, &p->solid_turn)) return false;
    brush3_box(&p->solid, lo, hi, p->solid_surface.side);
    /* The slope's plane goes through the low edge; its normal points up
     * and back towards that edge: 'run' metres along for 'rise' up. */
    const float rise = hi.y - lo.y, run = (side == L3_NORTH || side == L3_SOUTH) ? hi.z - lo.z : hi.x - lo.x;
    switch (side) {
    case L3_NORTH: (void)brush3_cut(&p->solid, lo, vec3(0.0f, run, -rise)); break;
    case L3_SOUTH: (void)brush3_cut(&p->solid, vec3(lo.x, lo.y, hi.z), vec3(0.0f, run, rise)); break;
    case L3_EAST:  (void)brush3_cut(&p->solid, lo, vec3(-rise, run, 0.0f)); break;
    default:       (void)brush3_cut(&p->solid, vec3(hi.x, lo.y, lo.z), vec3(rise, run, 0.0f)); break;
    }
    open_solid(p, vec3_scale(vec3_add(lo, hi), 0.5f));
    return true;
}

bool level3_internal_cut(L3Parse *p, char *rest)
{
    if (!p->solid_open) return lineparse_fail(&p->lp, "'cut' needs a 'box', 'block', 'prism' or 'ramp' on the line before it");
    Vec3 point, normal;
    if (!level3_internal_vec(p, &rest, "cut", "a point of the plane (x y z)", &point) ||
        !level3_internal_vec(p, &rest, "cut", "the side cut away (nx ny nz)", &normal)) {
        return false;
    }
    if (!level3_internal_end(p, &rest, "cut")) return false;
    if (vec3_length(normal) <= 1e-6f) return lineparse_fail(&p->lp, "'cut': the direction (nx ny nz) is zero");
    if (!brush3_cut(&p->solid, vec3_add(point, p->origin), normal)) {
        return lineparse_fail(&p->lp, "'cut': the solid already has %d planes", BRUSH3_MAX_PLANES);
    }
    /* A solid still has at least four faces; a cut that took everything leaves none. */
    int faces = 0;
    for (int i = 0; i < p->solid.plane_count; i++) {
        Vec3 points[BRUSH3_MAX_FACE_POINTS];   /* a local array: brush3_face fills it, nothing is kept */
        if (brush3_face(&p->solid, i, points) >= 3) faces++;
    }
    if (faces < 4) return lineparse_fail(&p->lp, "'cut': nothing of the solid is left");
    return true;
}

/* ---- Many brushes: steps ------------------------------------------------- */

/* 'steps x0 y0 z0 x1 y1 z1 <count> <north|south|east|west> [mat ...]
 * [turn d]': a staircase filling the box, climbing towards the side named.
 * Each step is a box from the bottom up to its tread; with 'turn' each is
 * turned about the staircase's middle. */
bool level3_internal_steps(L3Parse *p, char *rest)
{
    Vec3 a, b, lo, hi;
    float count = 0.0f;
    if (!level3_internal_vec(p, &rest, "steps", "the first corner (x y z)", &a) ||
        !level3_internal_vec(p, &rest, "steps", "the second corner (x y z)", &b) ||
        !level3_internal_num(p, &rest, "steps", "the number of steps", &count)) {
        return false;
    }
    if (count != SDL_floorf(count) || count < 1.0f || count > (float)LEVEL3_MAX_STEPS) {
        return lineparse_fail(&p->lp, "'steps': the number of steps is a whole number, 1 to %d", LEVEL3_MAX_STEPS);
    }
    const char *word = lineparse_word(&rest);
    const int side = word == NULL ? -1 : level3_internal_side(word);
    if (side < 0 || side > L3_WEST) return lineparse_fail(&p->lp, "'steps': the way up (north, south, east or west) is missing after the count");
    level3_internal_corners(p, a, b, &lo, &hi);
    if (hi.x - lo.x < MIN_SIZE || hi.y - lo.y < MIN_SIZE || hi.z - lo.z < MIN_SIZE) return lineparse_fail(&p->lp, "'steps': the box has no size");
    Level3Surface s = { 0 };   /* filled by solid_opts; zeroed so no path reads rubbish */
    float turn = 0.0f;
    if (!solid_opts(p, &rest, "steps", &s, &turn)) return false;
    const int n = (int)count;
    const bool along_z = side == L3_NORTH || side == L3_SOUTH;
    const float from = along_z ? lo.z : lo.x, run = ((along_z ? hi.z : hi.x) - from) / (float)n, rise = (hi.y - lo.y) / (float)n;
    for (int i = 0; i < n; i++) {
        /* Step i is the i-th from the low end; towards south or west the low end is the far one. */
        const int place = (side == L3_NORTH || side == L3_EAST) ? i : n - 1 - i;
        const float t0 = from + run * (float)place, t1 = t0 + run, top = lo.y + rise * (float)(i + 1);
        Brush3 step;
        if (along_z) brush3_box(&step, vec3(lo.x, lo.y, t0), vec3(hi.x, top, t1), s.side);
        else brush3_box(&step, vec3(t0, lo.y, lo.z), vec3(t1, top, hi.z), s.side);
        if (turn != 0.0f) brush3_turn(&step, vec3_scale(vec3_add(lo, hi), 0.5f), turn);
        level3_internal_emit_brush(p, &step, &s);
    }
    return true;
}

