/* =============================================================================
 * render3d/building3d_internal.h: what the files of render3d/building3d.h
 * share and a game never calls
 *
 * The building's files: building3d_plan.c (the frame on the lot, fitting
 * the footprint, the helpers every use's rules call, the bounds),
 * building3d_homes.c, building3d_town.c and building3d_works.c (each use's
 * RULES: houses, the town centre's buildings, industry), building3d_emit.c
 * (writing triangles: the frame turned into the world, boxes and prisms),
 * building3d_mesh.c (the levels, walls and their openings),
 * building3d_window.c (a window's or a door's depth: reveals, frames,
 * sills), building3d_roof.c (every roof shape), building3d_parts.c (the
 * features on walls) and building3d_site.c (the standing ones, the lot's
 * boundaries and paving).
 *
 * LOCAL POINTS: everything is built in the building's frame as a Vec3
 * (u, y, w): u along the street, y up from the lot's ground, w back from
 * the street. b3_tri turns such points into the world as it writes them.
 *
 * OWNERSHIP: a B3Out BORROWS the caller's vertex array and the spec for one
 * building3_mesh call; a B3Rng is a value (a 64-bit state). Nothing here
 * allocates.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/building3d.h"

/* ---- Deterministic numbers ------------------------------------------------- */

/* A small generator: "splitmix64", the same numbers on every machine (whole
 * numbers only; the floats are made from 24 of their bits, exactly). */
typedef struct B3Rng {
    Uint64 s;
} B3Rng;

/* The next 64 random bits. */
static inline Uint64 b3_next(B3Rng *r)
{
    Uint64 z = (r->s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

/* 0 .. just under 1. */
static inline float b3_f01(B3Rng *r)
{
    return (float)(b3_next(r) >> 40) / 16777216.0f;   /* 24 bits: exact in a float */
}

/* lo .. hi. */
static inline float b3_range(B3Rng *r, float lo, float hi)
{
    return lo + (hi - lo) * b3_f01(r);
}

/* 0 .. n - 1 (n >= 1). */
static inline int b3_int(B3Rng *r, int n)
{
    return (int)(b3_next(r) % (Uint64)n);
}

/* True with probability p. */
static inline bool b3_chance(B3Rng *r, float p)
{
    return b3_f01(r) < p;
}

/* 0 .. just under 1 for (seed, a, b), with no generator: which window is lit. */
static inline float b3_hash01(Uint64 seed, Uint32 a, Uint32 b)
{
    B3Rng r = { seed ^ ((Uint64)a * 0xD6E8FEB86659FD93ull) ^ ((Uint64)b * 0x94D049BB133111EBull) };
    return b3_f01(&r);
}

/* A generator for one part of a building: the seed and a salt. */
static inline B3Rng b3_rng(Uint64 seed, Uint32 salt)
{
    B3Rng r = { seed ^ ((Uint64)salt * 0xBF58476D1CE4E5B9ull) };
    (void)b3_next(&r);
    return r;
}

/* SDL_min, SDL_max and SDL_clamp are MACROS: each argument may be worked
 * out twice, so SDL_min(a, b3_range(r, ...)) would draw two numbers and
 * could return the second, unchecked. The planners use these functions
 * instead: each argument is worked out once, before the call. */
static inline float b3_minf(float a, float b) { return a < b ? a : b; }
static inline float b3_maxf(float a, float b) { return a > b ? a : b; }
static inline float b3_clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline int b3_clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* ---- Colours and materials -------------------------------------------------- */

/* 'c' times k (r, g and b; alpha kept). */
static inline Color b3_shade(Color c, float k)
{
    return (Color){ c.r * k, c.g * k, c.b * k, c.a };
}

/* The material codes the building uses (made once by b3_materials). */
typedef struct B3Materials {
    float plain;     /* a plain matte surface */
    float glass;     /* shiny, its glow shown only by night */
    float metal;     /* a satin sheen (cladding, rails, roller doors) */
    float panels;    /* the PANELS pattern: cladding's seams */
    float slate;     /* a roof's faint sheen */
    float night;     /* plain, its glow only by night (a sign's lettering) */
    float leaf;      /* the ROCK pattern: a hedge's leaves */
} B3Materials;

/* The material codes (pure: the same every call). */
B3Materials b3_materials(void);

/* A side of a mass as a plane: a point (a, y, d) on it is
 * base + along * a + up * y + out * d: 'a' along the wall from a0 to a1,
 * 'd' out of it (negative: into the wall). */
typedef struct B3Side {
    Vec3  base, along, out;
    float a0, a1;
} B3Side;

/* The local point (a, y, d) on side 's'. */
static inline Vec3 b3_side_pt(const B3Side *s, float a, float y, float d)
{
    return vec3(s->base.x + s->along.x * a + s->out.x * d, y, s->base.z + s->along.z * a + s->out.z * d);
}

/* ---- Writing triangles ----------------------------------------------------- */

/* One building3_mesh call: where the vertices go and which frame they are in. */
typedef struct B3Out {
    Depth3Vertex        *v;        /* BORROWED: the caller's array (NULL: only counting) */
    int                  count;    /* vertices written */
    int                  cap;      /* room: the capacity, or the level's budget if smaller */
    int                  wanted;   /* vertices asked for, written or not */
    const Building3Spec *spec;     /* BORROWED: the frame, the seed, the masses */
    Building3Level       level;
    B3Materials          mat;
    float                see_through;   /* given to the vertices written (0: solid; a mesh fence's) */
} B3Out;

/* One triangle of local points: its normal from its corners, turned to the
 * side of 'hint' (any direction on the lit side), written in the world.
 * Nothing for a triangle of no area. Counted in 'wanted' always, written
 * only while there is room. */
void b3_tri(B3Out *o, Vec3 a, Vec3 b, Vec3 c, Vec3 hint, Color col, float code, float glow);

/* A flat four-cornered piece (corners in order round it) as two triangles. */
void b3_quad(B3Out *o, Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 hint, Color col, float code, float glow);

/* Bits of b3_box's 'skip': faces left out (never seen: against a wall, on the ground). */
enum {
    B3_SKIP_BOTTOM = 1, B3_SKIP_TOP = 2, B3_SKIP_UMIN = 4, B3_SKIP_UMAX = 8, B3_SKIP_WMIN = 16, B3_SKIP_WMAX = 32,
};

/* A box with its sides along the frame's axes, from 'lo' to 'hi' (local). */
void b3_box(B3Out *o, Vec3 lo, Vec3 hi, Color col, float code, Uint8 skip);

/* A box standing on side 's' of a mass: a0..a1 along it, y0..y1 up, d0..d1
 * out of it; its face, top, underside and ends, and its back when 'back'.
 * 'glow' lights its face only. */
void b3_side_box(B3Out *o, const B3Side *s, float a0, float a1, float y0, float y1, float d0, float d1, Color col,
                 float code, float glow, bool back);

/* A round upright shape: a prism of 12 sides ('every' 1; 2: 6 sides, 3: 4)
 * round (cu, cw) from y0 (radius r0) to y1 (radius r1: a taper, 0 a cone),
 * its top capped when 'cap' and r1 > 0. */
void b3_prism(B3Out *o, float cu, float cw, float y0, float y1, float r0, float r1, int every, Color col, float code,
              bool cap);

/* ---- A mass's sides ----------------------------------------------------------- */

/* Side 'side' (BUILDING3_FRONT...) of 'm'. */
B3Side b3_side(const Building3Mass *m, int side);

/* The floor of storey k (0: the ground storey) of 'm', above the ground. */
static inline float b3_floor(const Building3Mass *m, int k)
{
    return k <= 0 ? m->base : m->base + m->ground_storey + (float)(k - 1) * m->storey;
}

/* The height of storey k of 'm'. */
static inline float b3_storey_h(const Building3Mass *m, int k)
{
    return k <= 0 ? m->ground_storey : m->storey;
}

/* The top of a mass's walls: the eaves, and a flat roof's parapet. */
static inline float b3_wall_top(const Building3Mass *m)
{
    return m->eaves + m->parapet;
}

enum { B3_MAX_COLUMNS = 96 };   /* window columns along one wall */

/* The middles of the window columns along a wall from a0 to a1 split into
 * 'units' equal parts (a row's houses), 'margin' kept clear at each part's
 * ends, columns about 'bay' apart; written to 'out' (room for 'max').
 * Returns how many. The plan and the mesh both call it, so a door the plan
 * put on a column is where the mesh leaves that column's window out. */
int b3_columns(float a0, float a1, int units, float bay, float margin, float *out, int max);

/* The window columns of side 'side' of 'm' (b3_columns with the wall's
 * own spacing: an end wall of a home has fewer). The plan puts its doors,
 * bays and dormers on these; the mesh leaves out the windows they cover. */
int b3_wall_columns(const Building3Mass *m, int side, float *out, int max);

/* Column 'col' of side 'side' of mass 'mi' in storey 'storey' is lit by night. */
bool b3_lit(const Building3Spec *spec, int mi, int side, int storey, int col);

/* ---- The planners' helpers (building3d_plan.c) ------------------------------- */

/* The space a use's rules plan in: the lot's fitted rectangle. */
typedef struct B3Fit {
    float u0, u1;     /* across the lot at the setback, inside its sides */
    float w0, w1;     /* the setback from the street and the deepest point kept */
} B3Fit;

/* The widest u range at depths w0 .. w1 of the lot (inside every
 * cross-section sampled), less 'margin' at each side. False when there is
 * none (u1 <= u0 is then written). */
bool b3_fit(const Building3Spec *s, float w0, float w1, float margin, B3Fit *out);

/* The lot's depth from the frontage (its largest w). */
float b3_lot_depth(const Building3Spec *s);

/* A new mass of the spec (zeroed, with the given footprint and one unit),
 * or NULL when the spec is full. */
Building3Mass *b3_add_mass(Building3Spec *s, float u0, float u1, float w0, float w1);

/* Sets a mass's storeys and the heights that follow from them (eaves). */
void b3_set_storeys(Building3Mass *m, int storeys, float ground_storey, float storey);

/* Sets a mass's roof and its ridge height from its footprint. */
void b3_set_roof(Building3Mass *m, Building3Roof roof, float pitch, float overhang, bool ridge_along_w);

/* A new feature of the spec (zeroed, its kind set), or NULL when full. */
Building3Feature *b3_add_feature(Building3Spec *s, Building3FeatureKind kind);

/* A wall feature: on side 'side' of mass 'mass', 'at' along, from 'y', of 'size'. */
Building3Feature *b3_add_wall_feature(Building3Spec *s, Building3FeatureKind kind, int mass, int side, float at,
                                      float y, Vec3 size, Color color);

/* A paved rectangle (u0..u1, w0..w1) on the ground. */
void b3_add_paving(Building3Spec *s, float u0, float u1, float w0, float w1, Color color);

/* A boundary on every edge of the lot but the shared ones: 'front_kind'
 * (BUILDING3_FEATURE_KIND_COUNT: none) on the frontage, cut round the
 * 'gap_count' gaps (pairs u0, u1 in 'gaps', only read; at most 8), 'kind'
 * on the others; heights 'front_h' and 'h'. */
void b3_add_boundary(Building3Spec *s, Building3FeatureKind front_kind, float front_h, Building3FeatureKind kind, float h,
                     const float *gaps, int gap_count, Color front_color, Color color);

/* A chimney on mass 'mi' at (u, w), rising 'above' over the ridge. */
void b3_add_chimney(Building3Spec *s, int mi, float u, float w, float above, Color color, int pots);

/* Palettes: entry i of each (wrapped), so a seed picks one. */
Color b3_brick(int i);
Color b3_render(int i);
Color b3_stone(int i);
Color b3_roof_tile(int i);
Color b3_cladding(int i);
Color b3_trim(int i);
Color b3_door(int i);
Color b3_sign(int i);
Color b3_glass_frame(int i);

/* The colours paths, yards and fences take. */
extern const Color B3_PAVING, B3_CONCRETE, B3_TARMAC, B3_TIMBER, B3_HEDGE, B3_MESH, B3_GLASS, B3_GLASS_LIT;

/* Each use's rules (building3d_homes.c, _town.c, _works.c): they read the
 * spec's frame and lot and add its masses and features. */
void b3_plan_detached(Building3Spec *s, B3Rng *r);
void b3_plan_semi(Building3Spec *s, B3Rng *r);
void b3_plan_terrace(Building3Spec *s, B3Rng *r);
void b3_plan_apartments(Building3Spec *s, B3Rng *r);
void b3_plan_shop(Building3Spec *s, B3Rng *r);
void b3_plan_office(Building3Spec *s, B3Rng *r);
void b3_plan_civic(Building3Spec *s, B3Rng *r, int civic);   /* civic: a Building3Civic (0: the seed's) */
void b3_plan_workshop(Building3Spec *s, B3Rng *r);
void b3_plan_warehouse(Building3Spec *s, B3Rng *r);
void b3_plan_heavy(Building3Spec *s, B3Rng *r);

/* ---- The mesh's parts ---------------------------------------------------------- */

/* One opening in a wall: a window, a door, a shop's glass, a roller door. */
typedef enum B3OpeningKind {
    B3_OPEN_WINDOW, B3_OPEN_DOOR, B3_OPEN_SHOP, B3_OPEN_ROLLER, B3_OPEN_FRENCH, B3_OPEN_STRIP,
} B3OpeningKind;

typedef struct B3Opening {
    float a0, a1, y0, y1;   /* along the wall and up */
    Uint8 kind;             /* a B3OpeningKind */
    bool  lit;              /* glows by night */
    Uint8 style;            /* the window's kind (a Building3Windows) or the door's style */
    Color color;            /* a door's leaf, a roller's slats */
    Color under;            /* the wall below it (a shop's stallriser), alpha 0: the wall's */
} B3Opening;

enum { B3_MAX_OPENINGS = 128 };   /* openings in one storey of one wall */

/* The openings of storey 'k' of side 'side' of mass 'mi', sorted along the
 * wall, none overlapping. Returns how many. */
int b3_openings(const Building3Spec *spec, int mi, int side, int k, B3Opening *out, int max);

/* A window's or a door's depth at NEAR (reveals, the pane or leaf, the
 * frame, glazing bars, a sill), or a flat pane at MID. */
void b3_opening_near(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op);
void b3_opening_flat(B3Out *o, const Building3Mass *m, const B3Side *s, const B3Opening *op);

/* A curtain wall's side (glass between fins) at NEAR or MID. */
void b3_curtain_side(B3Out *o, int mi, int side);

/* Every mass's roof, its gable ends and parapets. */
void b3_roof(B3Out *o, const Building3Mass *m);

/* The height of the roof of 'm' at the local point (u, w) on it: for
 * chimneys and dormers (the eaves outside the slopes). */
float b3_roof_height_at(const Building3Mass *m, float u, float w);

/* Every feature of the spec, at the level's detail (building3d_site.c). */
void b3_features(B3Out *o);

/* A feature on a wall (feature number 'fi' of the spec), at the level's
 * detail (building3d_parts.c). */
void b3_wall_feature(B3Out *o, const Building3Feature *f, int fi);
