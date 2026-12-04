/* =============================================================================
 * systems/level3d_text_rooms.c: the level reader's rooms and walls (see
 *                               level3d_text.h and level3d_text_internal.h)
 *
 * A ROOM is given as the space walked in. Its walls, floor and ceiling are
 * built OUTSIDE that space, 'thick' metres deep:
 *
 *        +---+-------------------+---+      north (+z)
 *        |   north wall (with corners)|
 *        +---+-------------------+---+
 *        | w |                   | e |      the floor and the ceiling
 *        | e |   lo  ...  hi     | a |      cover the whole square,
 *        | s |                   | s |      walls included
 *        | t |                   | t |
 *        +---+-------------------+---+
 *        |   south wall (with corners)|
 *        +---+-------------------+---+
 *
 * A side left 'open' builds NOTHING outside the space on that side: no
 * wall, and the floor, the ceiling and the corner pieces end at the space's
 * own edge there. So a room set against another room's wall ('open' on the
 * side they share) takes no part of that wall or of the floor under it:
 * nothing of the two lies in the same place, and nothing flickers.
 *
 * A WALL of its own ('wall') runs from one point to another along x or
 * along z, its thickness half to each side of that line.
 *
 * A wall with gaps is cut along its length into the pieces between the
 * gaps, each the wall's full height, plus a sill under a gap that starts
 * above the floor and, over one that ends below the top, a lintel of the
 * trim ('lintel' metres deep, the wall's material above it; or the trim to
 * the top). A floor or a ceiling with gaps (a shaft, a hatch) is cut into
 * strips along x at every gap's edges, and each strip into the pieces
 * between its gaps along z.
 *
 * A room and a wall wait in the L3Parse for their 'gap' and 'open' lines
 * and are written by level3_internal_flush_walls.
 * ============================================================================= */
#include "systems/level3d_text_internal.h"

#include <SDL3/SDL.h>

static const float MIN_SIZE = 0.001f;    /* a piece thinner than this along an axis is not made */
static const float MAX_THICK = 100.0f;   /* a wall's thickness at most, metres */

/* A room's sides as a message names them (the order of L3Side). */
static const char *const SIDE_NAMES[L3_SIDE_COUNT] = { "north wall", "south wall", "east wall", "west wall", "floor", "ceiling" };

/* Who reads option words: each takes its own. */
typedef enum Owner { OWNER_ROOM, OWNER_DEFAULT, OWNER_WALL } Owner;

/* One wall to build: a room's side, or a 'wall'. */
typedef struct WallRun {
    bool         along_x;       /* it runs along x (else along z) */
    float        from, end;     /* along it */
    float        c0, c1;        /* across it: its two faces */
    float        y0, y1;
    int          material;
    const L3Gap *gaps;          /* BORROWED: the room's or the wall's gaps ... */
    int          gap_count;
    int          side;          /* ... of which those with this 'side' are this wall's */
    int          line;
} WallRun;

/* ---- Option words -------------------------------------------------------- */

/* The option words after a statement's numbers: 'thick', 'lintel', 'mat'
 * and 'trim' for all three owners; 'walls', 'ceil' and 'roof' for a room
 * and a 'default' line; 'floor' for all (a wall's is laid under its
 * doorways); 'north' 'south' 'east' 'west' for a room. */
static bool read_opts(L3Parse *p, char **rest, const char *stmt, Owner who, L3Opts *o)
{
    const char *word;
    while ((word = lineparse_word(rest)) != NULL) {
        const int side = who == OWNER_ROOM ? level3_internal_side(word) : -1;
        L3Mat *mat = NULL;
        if (level3_internal_same(word, "mat")) mat = &o->mat;
        else if (level3_internal_same(word, "trim")) mat = &o->trim;
        else if (level3_internal_same(word, "floor")) mat = &o->floor;
        else if (who != OWNER_WALL && level3_internal_same(word, "walls")) mat = &o->walls;
        else if (who != OWNER_WALL && level3_internal_same(word, "ceil")) mat = &o->ceil;
        else if (who != OWNER_WALL && level3_internal_same(word, "roof")) mat = &o->roof;
        else if (side >= L3_NORTH && side <= L3_WEST) mat = &o->side[side];
        if (mat != NULL) {
            if (!level3_internal_material(p, rest, word, mat)) return false;
        } else if (level3_internal_same(word, "thick")) {
            if (!level3_internal_num(p, rest, stmt, "the walls' thickness", &o->thick)) return false;
            if (o->thick < MIN_SIZE || o->thick > MAX_THICK) return lineparse_fail(&p->lp, "'%s': 'thick' must be above 0 (and at most %g)", stmt, (double)MAX_THICK);
            o->thick_set = true;
        } else if (level3_internal_same(word, "lintel")) {
            if (!level3_internal_num(p, rest, stmt, "the lintel's depth", &o->lintel)) return false;
            if (o->lintel < 0.0f) return lineparse_fail(&p->lp, "'%s': 'lintel' must not be negative (0: the trim to the top of the wall)", stmt);
            o->lintel_set = true;
        } else {
            return level3_internal_unknown(p, stmt, word);
        }
    }
    return true;
}

/* The first of the materials that was given, into '*out'. False: none was. */
static bool first_set(const L3Mat *choices, int count, int *out)
{
    for (int i = 0; i < count; i++) {
        if (choices[i].set) {
            *out = choices[i].id;
            return true;
        }
    }
    return false;
}

bool level3_internal_default(L3Parse *p, char *rest)
{
    /* Read into a copy: a line with a mistake changes nothing. */
    L3Opts o = p->defaults;
    if (lineparse_peek(rest) == '\0') {
        return lineparse_fail(&p->lp, "'default' needs 'thick', 'lintel', 'mat', 'walls', 'floor', 'ceil', 'roof' or 'trim'");
    }
    if (!read_opts(p, &rest, "default", OWNER_DEFAULT, &o)) return false;
    p->defaults = o;
    return true;
}

/* ---- room and wall ------------------------------------------------------- */

/* 'room x0 y0 z0 x1 y1 z1 [thick t] [lintel d] [mat m] [walls m] [north m]
 * [south m] [east m] [west m] [floor m] [ceil m] [roof m] [trim m]' */
bool level3_internal_room(L3Parse *p, char *rest)
{
    Vec3 a, b;
    if (!level3_internal_vec(p, &rest, "room", "the first corner (x y z)", &a) ||
        !level3_internal_vec(p, &rest, "room", "the second corner (x y z)", &b)) {
        return false;
    }
    L3Room *r = &p->room;
    SDL_zerop(r);
    r->line = p->lp.line;
    level3_internal_corners(p, a, b, &r->lo, &r->hi);
    if (r->hi.x - r->lo.x < MIN_SIZE || r->hi.y - r->lo.y < MIN_SIZE || r->hi.z - r->lo.z < MIN_SIZE) {
        return lineparse_fail(&p->lp, "'room': the space has no size");
    }
    L3Opts o;
    SDL_zero(o);
    if (!read_opts(p, &rest, "room", OWNER_ROOM, &o)) return false;
    const L3Opts *d = &p->defaults;
    r->thick = o.thick_set ? o.thick : (d->thick_set ? d->thick : LEVEL3_DEFAULT_THICK);
    r->lintel = o.lintel_set ? o.lintel : (d->lintel_set ? d->lintel : 0.0f);
    /* Each side's material: the line's own word for it, the line's 'walls'
     * (for a wall), the line's 'mat', the default of that side, the default
     * 'mat'. */
    bool ok = true;
    for (int side = L3_NORTH; side <= L3_WEST; side++) {
        const L3Mat walls[] = { o.side[side], o.walls, o.mat, d->walls, d->mat };
        ok = ok && first_set(walls, 5, &r->walls[side]);
    }
    const L3Mat floor[] = { o.floor, o.mat, d->floor, d->mat }, ceil[] = { o.ceil, o.mat, d->ceil, d->mat };
    if (!ok || !first_set(floor, 4, &r->floor) || !first_set(ceil, 4, &r->ceil)) {
        return lineparse_fail(&p->lp, "'room' needs its materials: 'mat <m>', or 'walls', 'floor' and 'ceil' (here or on a 'default' line)");
    }
    /* The trim (over a doorway) is each wall's own material unless named;
     * the roof (the ceiling seen from above) the ceiling's. */
    const L3Mat trim[] = { o.trim, d->trim }, roof[] = { o.roof, d->roof };
    if (!first_set(trim, 2, &r->trim)) r->trim = -1;
    if (!first_set(roof, 2, &r->roof)) r->roof = r->ceil;
    p->room_open = true;   /* written when the next line is not a 'gap' or an 'open' */
    return true;
}

/* 'wall x0 y0 z0 x1 y1 z1 [thick t] [lintel d] [mat m] [trim m] [floor m]':
 * from (x0, z0) to (x1, z1), which share their x or their z, y0 to y1 tall. */
bool level3_internal_wall(L3Parse *p, char *rest)
{
    Vec3 a, b, lo, hi;
    if (!level3_internal_vec(p, &rest, "wall", "its first corner (x y z)", &a) ||
        !level3_internal_vec(p, &rest, "wall", "its second corner (x y z)", &b)) {
        return false;
    }
    level3_internal_corners(p, a, b, &lo, &hi);
    const bool same_x = hi.x - lo.x < MIN_SIZE, same_z = hi.z - lo.z < MIN_SIZE;
    if (same_x && same_z) return lineparse_fail(&p->lp, "'wall': it has no length");
    if (!same_x && !same_z) return lineparse_fail(&p->lp, "'wall': it runs along x or along z, so its two corners share their z or their x (a slanted wall is a 'box' with 'turn')");
    if (hi.y - lo.y < MIN_SIZE) return lineparse_fail(&p->lp, "'wall': it has no height");
    L3Opts o;
    SDL_zero(o);
    if (!read_opts(p, &rest, "wall", OWNER_WALL, &o)) return false;
    const L3Opts *d = &p->defaults;
    L3Wall *w = &p->wall;
    SDL_zerop(w);
    w->line = p->lp.line;
    w->along_x = same_z;
    w->from = same_z ? lo.x : lo.z;
    w->to = same_z ? hi.x : hi.z;
    const float thick = o.thick_set ? o.thick : (d->thick_set ? d->thick : LEVEL3_DEFAULT_THICK), middle = same_z ? lo.z : lo.x;
    w->c0 = middle - thick * 0.5f;
    w->c1 = middle + thick * 0.5f;
    w->y0 = lo.y;
    w->y1 = hi.y;
    w->lintel = o.lintel_set ? o.lintel : (d->lintel_set ? d->lintel : 0.0f);
    w->floor_thick = d->thick_set ? d->thick : LEVEL3_DEFAULT_THICK;   /* as deep as a room's floor beside it */
    w->floor = o.floor;
    const L3Mat mat[] = { o.mat, d->walls, d->mat }, trim[] = { o.trim, d->trim };
    if (!first_set(mat, 3, &w->mat)) return lineparse_fail(&p->lp, "'wall' needs 'mat <material>' (or a 'default walls' or 'default mat' line before it)");
    if (!first_set(trim, 2, &w->trim)) w->trim = w->mat;
    p->wall_open = true;   /* written when the next line is not a 'gap' */
    return true;
}

/* ---- gap and open -------------------------------------------------------- */

/* True if the next word of 'rest' starts as a number does. */
static bool number_next(const char *rest)
{
    const char c = lineparse_peek(rest);
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

/* A gap in a wall, after its side: '<centre> <width> [<height> [<sill>]]
 * [lintel <d>] [trim <m>]'. The wall goes from w0 to w1 along and y_lo to
 * y_hi; 'shift' is the origin along it (the file's numbers to the
 * world's); 'g' comes in with its side, lintel and trim as the wall has
 * them. 'name' is the wall in a message ("north wall", "wall"). */
static bool read_wall_gap(L3Parse *p, char **rest, const char *name, float shift, float w0, float w1, float y_lo, float y_hi, L3Gap *g)
{
    float centre = 0.0f, width = 0.0f, height = y_hi - y_lo, sill = 0.0f;
    if (!level3_internal_num(p, rest, "gap", "its centre along the wall", &centre) || !level3_internal_num(p, rest, "gap", "its width", &width)) return false;
    if (number_next(*rest) && !level3_internal_num(p, rest, "gap", "its height", &height)) return false;
    if (number_next(*rest) && !level3_internal_num(p, rest, "gap", "its sill", &sill)) return false;
    const char *word;
    while ((word = lineparse_word(rest)) != NULL) {
        if (level3_internal_same(word, "lintel")) {
            if (!level3_internal_num(p, rest, "gap", "the lintel's depth", &g->lintel)) return false;
            if (g->lintel < 0.0f) return lineparse_fail(&p->lp, "'gap': 'lintel' must not be negative (0: the trim to the top of the wall)");
        } else if (level3_internal_same(word, "trim")) {
            L3Mat trim = { false, 0 };
            if (!level3_internal_material(p, rest, "trim", &trim)) return false;
            g->trim = trim.id;
        } else {
            return level3_internal_unknown(p, "gap", word);
        }
    }
    if (width < MIN_SIZE || height < MIN_SIZE || sill < 0.0f) return lineparse_fail(&p->lp, "'gap': the width and the height must be above 0, the sill not negative");
    g->from = centre + shift - width * 0.5f;
    g->to = centre + shift + width * 0.5f;
    g->y0 = y_lo + sill;
    g->y1 = y_lo + sill + height;
    if (g->from < w0 - MIN_SIZE || g->to > w1 + MIN_SIZE) {
        return lineparse_fail(&p->lp, "'gap': %g to %g is outside the %s (%g to %g)", (double)(g->from - shift), (double)(g->to - shift), name,
                              (double)(w0 - shift), (double)(w1 - shift));
    }
    if (g->y1 > y_hi + MIN_SIZE) return lineparse_fail(&p->lp, "'gap': it ends above the top of the %s", name);
    return true;
}

/* A gap in a room's floor or ceiling, after its side: '<x> <z> <size x>
 * <size z>', its middle and its size, inside the room's space. */
static bool read_slab_gap(L3Parse *p, char **rest, const L3Room *r, L3Gap *g)
{
    float x = 0.0f, z = 0.0f, sx = 0.0f, sz = 0.0f;
    if (!level3_internal_num(p, rest, "gap", "its middle's x", &x) || !level3_internal_num(p, rest, "gap", "its middle's z", &z) ||
        !level3_internal_num(p, rest, "gap", "its size along x", &sx) || !level3_internal_num(p, rest, "gap", "its size along z", &sz) ||
        !level3_internal_end(p, rest, "gap")) {
        return false;
    }
    if (sx < MIN_SIZE || sz < MIN_SIZE) return lineparse_fail(&p->lp, "'gap': both sizes must be above 0");
    g->from = x + p->origin.x - sx * 0.5f;
    g->to = x + p->origin.x + sx * 0.5f;
    g->z0 = z + p->origin.z - sz * 0.5f;
    g->z1 = z + p->origin.z + sz * 0.5f;
    if (g->from < r->lo.x - MIN_SIZE || g->to > r->hi.x + MIN_SIZE || g->z0 < r->lo.z - MIN_SIZE || g->z1 > r->hi.z + MIN_SIZE) {
        return lineparse_fail(&p->lp, "'gap': it reaches outside the room's space (a gap in the %s is given as 'x z size-x size-z')", SIDE_NAMES[g->side]);
    }
    return true;
}

/* True if gap 'g' lies over one of the 'count' gaps before it on its side. */
static bool gap_overlaps(const L3Gap *gaps, int count, const L3Gap *g)
{
    for (int i = 0; i < count; i++) {
        if (gaps[i].side != g->side || g->from >= gaps[i].to || g->to <= gaps[i].from) continue;
        if (g->side < L3_FLOOR || (g->z0 < gaps[i].z1 && g->z1 > gaps[i].z0)) return true;
    }
    return false;
}

/* 'gap <centre> <width> ...' under a 'wall'. */
static bool wall_gap(L3Parse *p, char *rest)
{
    L3Wall *w = &p->wall;
    if (w->gap_count >= LEVEL3_ROOM_GAPS) return lineparse_fail(&p->lp, "'gap': more than %d gaps in one wall", LEVEL3_ROOM_GAPS);
    if (!number_next(rest)) return lineparse_fail(&p->lp, "'gap': under a 'wall' it starts with its centre along the wall (no side)");
    L3Gap g;
    SDL_zero(g);
    g.side = L3_NORTH;
    g.lintel = w->lintel;
    g.trim = w->trim;
    if (!read_wall_gap(p, &rest, "wall", w->along_x ? p->origin.x : p->origin.z, w->from, w->to, w->y0, w->y1, &g)) return false;
    if (gap_overlaps(w->gaps, w->gap_count, &g)) return lineparse_fail(&p->lp, "'gap': it overlaps another gap of the wall");
    w->gaps[w->gap_count++] = g;
    return true;
}

/* 'gap <north|south|east|west> <centre> <width> [<height> [<sill>]]
 * [lintel <d>] [trim <m>]': a doorway (or, with a sill, a window) in a
 * wall of the room above; the centre is x for the north and south walls, z
 * for the east and west ones. 'gap <floor|ceil> <x> <z> <size x> <size z>':
 * a hole in its floor or its ceiling. Under a 'wall': no side. */
bool level3_internal_gap(L3Parse *p, char *rest)
{
    if (p->wall_open) return wall_gap(p, rest);
    if (!p->room_open) return lineparse_fail(&p->lp, "'gap' needs a 'room' or a 'wall' before it");
    L3Room *r = &p->room;
    const char *word = lineparse_word(&rest);
    const int side = word == NULL ? -1 : level3_internal_side(word);
    if (side < 0) return lineparse_fail(&p->lp, "'gap': the side (north, south, east, west, floor or ceil) is missing");
    if (r->open[side]) return lineparse_fail(&p->lp, "'gap': the %s is left out by 'open'", SIDE_NAMES[side]);
    if (r->gap_count >= LEVEL3_ROOM_GAPS) return lineparse_fail(&p->lp, "'gap': more than %d gaps in one room", LEVEL3_ROOM_GAPS);
    L3Gap g;
    SDL_zero(g);
    g.side = side;
    if (side >= L3_FLOOR) {
        if (!read_slab_gap(p, &rest, r, &g)) return false;
    } else {
        const bool along_x = side == L3_NORTH || side == L3_SOUTH;
        g.lintel = r->lintel;
        g.trim = r->trim >= 0 ? r->trim : r->walls[side];
        if (!read_wall_gap(p, &rest, SIDE_NAMES[side], along_x ? p->origin.x : p->origin.z, along_x ? r->lo.x : r->lo.z, along_x ? r->hi.x : r->hi.z, r->lo.y, r->hi.y, &g)) {
            return false;
        }
    }
    if (gap_overlaps(r->gaps, r->gap_count, &g)) return lineparse_fail(&p->lp, "'gap': it overlaps another gap of the %s", SIDE_NAMES[side]);
    r->gaps[r->gap_count++] = g;
    return true;
}

/* 'open <side>...': leaves sides of the room above out (a courtyard has no
 * ceiling; a room set against another's wall has none of its own there). */
bool level3_internal_open(L3Parse *p, char *rest)
{
    if (!p->room_open) return lineparse_fail(&p->lp, "'open' needs a 'room' before it");
    L3Room *r = &p->room;
    const char *word = lineparse_word(&rest);
    if (word == NULL) return lineparse_fail(&p->lp, "'open': a side (north, south, east, west, floor or ceil) is missing");
    for (; word != NULL; word = lineparse_word(&rest)) {
        const int side = level3_internal_side(word);
        if (side < 0) return lineparse_fail(&p->lp, "'open': '%s' is not a side (north, south, east, west, floor or ceil)", word);
        for (int i = 0; i < r->gap_count; i++) {
            if (r->gaps[i].side == side) return lineparse_fail(&p->lp, "'open': the %s has a gap", SIDE_NAMES[side]);
        }
        r->open[side] = true;
    }
    return true;
}

/* ---- Building ------------------------------------------------------------ */

/* One piece of a wall: from a0 to a1 along it, y0 to y1 tall. */
static void wall_piece(L3Parse *p, const WallRun *w, float a0, float a1, float y0, float y1, int material)
{
    const Level3Surface s = { material, material, material, w->line };
    if (w->along_x) level3_internal_emit_box(p, vec3(a0, y0, w->c0), vec3(a1, y1, w->c1), &s);
    else level3_internal_emit_box(p, vec3(w->c0, y0, a0), vec3(w->c1, y1, a1), &s);
}

/* One wall round its gaps, taken from the lowest along the wall upwards. */
static void build_wall(L3Parse *p, const WallRun *w)
{
    float at = w->from;
    bool used[LEVEL3_ROOM_GAPS] = { false };
    for (;;) {
        int next = -1;
        for (int i = 0; i < w->gap_count; i++) {
            if (w->gaps[i].side == w->side && !used[i] && (next < 0 || w->gaps[i].from < w->gaps[next].from)) next = i;
        }
        if (next < 0) break;
        used[next] = true;
        const L3Gap *g = &w->gaps[next];
        /* The trim over the gap: 'lintel' deep, or to the top. */
        const float trim_top = g->lintel > 0.0f ? SDL_min(g->y1 + g->lintel, w->y1) : w->y1;
        wall_piece(p, w, at, g->from, w->y0, w->y1, w->material);        /* the wall up to the gap */
        wall_piece(p, w, g->from, g->to, w->y0, g->y0, w->material);     /* a sill under it */
        wall_piece(p, w, g->from, g->to, g->y1, trim_top, g->trim);      /* a lintel over it */
        wall_piece(p, w, g->from, g->to, trim_top, w->y1, w->material);  /* the wall over a lintel that is not to the top */
        at = g->to;
    }
    wall_piece(p, w, at, w->end, w->y0, w->y1, w->material);
}

/* A room's floor or ceiling: the box lo..hi round the gaps of 'side'. */
static void build_slab(L3Parse *p, const L3Room *r, int side, Vec3 lo, Vec3 hi, const Level3Surface *s)
{
    /* Every x at which a strip starts or ends, sorted (an insertion sort:
     * each number is moved down past the larger ones before it). */
    float xs[2 * LEVEL3_ROOM_GAPS + 2];
    int   n = 0;
    xs[n++] = lo.x;
    xs[n++] = hi.x;
    for (int i = 0; i < r->gap_count; i++) {
        if (r->gaps[i].side != side) continue;
        xs[n++] = r->gaps[i].from;
        xs[n++] = r->gaps[i].to;
    }
    for (int i = 1; i < n; i++) {
        const float x = xs[i];
        int k = i;
        for (; k > 0 && xs[k - 1] > x; k--) xs[k] = xs[k - 1];
        xs[k] = x;
    }
    for (int i = 0; i + 1 < n; i++) {
        const float xa = xs[i], xb = xs[i + 1], middle = (xa + xb) * 0.5f;
        if (xb - xa < MIN_SIZE) continue;
        float z = lo.z;
        bool used[LEVEL3_ROOM_GAPS] = { false };
        for (;;) {
            int next = -1;   /* the strip's next gap towards north */
            for (int g = 0; g < r->gap_count; g++) {
                const L3Gap *gap = &r->gaps[g];
                if (gap->side != side || used[g] || middle < gap->from || middle > gap->to) continue;
                if (next < 0 || gap->z0 < r->gaps[next].z0) next = g;
            }
            if (next < 0) break;
            used[next] = true;
            level3_internal_emit_box(p, vec3(xa, lo.y, z), vec3(xb, hi.y, r->gaps[next].z0), s);
            z = r->gaps[next].z1;
        }
        level3_internal_emit_box(p, vec3(xa, lo.y, z), vec3(xb, hi.y, hi.z), s);
    }
}

static void flush_room(L3Parse *p)
{
    const L3Room *r = &p->room;
    const float t = r->thick;
    /* How far the room builds outside its space on each side: nothing where it is open. */
    const float west = r->lo.x - (r->open[L3_WEST] ? 0.0f : t), east = r->hi.x + (r->open[L3_EAST] ? 0.0f : t);
    const float south = r->lo.z - (r->open[L3_SOUTH] ? 0.0f : t), north = r->hi.z + (r->open[L3_NORTH] ? 0.0f : t);
    const Level3Surface floor = { r->floor, r->floor, r->floor, r->line }, ceil = { r->ceil, r->roof, r->ceil, r->line };
    if (!r->open[L3_FLOOR]) build_slab(p, r, L3_FLOOR, vec3(west, r->lo.y - t, south), vec3(east, r->lo.y, north), &floor);
    if (!r->open[L3_CEIL]) build_slab(p, r, L3_CEIL, vec3(west, r->hi.y, south), vec3(east, r->hi.y + t, north), &ceil);
    for (int side = L3_NORTH; side <= L3_WEST; side++) {
        if (r->open[side]) continue;
        WallRun w = { .y0 = r->lo.y, .y1 = r->hi.y, .material = r->walls[side], .gaps = r->gaps, .gap_count = r->gap_count, .side = side, .line = r->line };
        /* The north and south walls take the corners; the east and west ones fit between them. */
        switch (side) {
        case L3_NORTH: w.along_x = true, w.from = west, w.end = east, w.c0 = r->hi.z, w.c1 = r->hi.z + t; break;
        case L3_SOUTH: w.along_x = true, w.from = west, w.end = east, w.c0 = r->lo.z - t, w.c1 = r->lo.z; break;
        case L3_EAST:  w.from = r->lo.z, w.end = r->hi.z, w.c0 = r->hi.x, w.c1 = r->hi.x + t; break;
        default:       w.from = r->lo.z, w.end = r->hi.z, w.c0 = r->lo.x - t, w.c1 = r->lo.x; break;
        }
        build_wall(p, &w);
    }
}

static void flush_wall(L3Parse *p)
{
    const L3Wall *w = &p->wall;
    const WallRun run = { w->along_x, w->from, w->to, w->c0, w->c1, w->y0, w->y1, w->mat, w->gaps, w->gap_count, L3_NORTH, w->line };
    build_wall(p, &run);
    if (!w->floor.set) return;
    /* A floor under every doorway: where the wall stands nothing shows, and
     * the rooms either side end at their own space. */
    for (int i = 0; i < w->gap_count; i++) {
        const L3Gap *g = &w->gaps[i];
        if (g->y0 > w->y0 + MIN_SIZE) continue;   /* a window: the wall goes on under it */
        const WallRun slab = { w->along_x, g->from, g->to, w->c0, w->c1, w->y0 - w->floor_thick, w->y0, w->floor.id, NULL, 0, L3_NORTH, w->line };
        wall_piece(p, &slab, g->from, g->to, slab.y0, slab.y1, slab.material);
    }
}

void level3_internal_flush_walls(L3Parse *p)
{
    if (p->room_open) {
        p->room_open = false;
        flush_room(p);
    }
    if (p->wall_open) {
        p->wall_open = false;
        flush_wall(p);
    }
}
