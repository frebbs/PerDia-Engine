/* =============================================================================
 * render3d/skin3d_figure.h: people and animals made from numbers, as skinned meshes
 *
 * GENERATORS, no art files: a person is a handful of numbers (Skin3Body:
 * height, build, sex, age, hair, a skirt or trousers, sleeves), an animal
 * a species and a few more (Skin3Beast: a dog, a cat, a horse, a deer).
 * Each is built into a SKELETON and a low-poly SKINNED MESH (render3d/skin3d.h)
 * at one of SKIN3_FIGURE_LODS levels of detail (0 the finest: a face, hands
 * and round limbs; 2 the coarsest: square limbs, no face), and comes with a
 * PALETTE from a seed: skin tones, hair, shirt, trousers or skirt, shoes; a
 * coat and its markings. A town of thousands is a few dozen bodies (meshes)
 * and as many palettes as people: the colours are the copy's, not the
 * mesh's (Skin3Palette, the paint slots below).
 *
 * THE PIECES (skin3d_build.c), for a game's own figures: a Skin3Build writes
 * into the caller's two arrays; a LOFT joins rings (an ellipse each, its
 * bones and paint) into a tube (a torso, a limb, a tail), a BLOB is a
 * squashed sphere on three half-axes (a head, a hand, a hoof), a DOME the
 * top part of one (hair). Every vertex gets its bones' shares
 * (skin3_vertex_weights): a ring at a joint shared half and half by the two
 * bones meeting there is what lets a knee bend without a crack.
 *
 * SPACE: metres, y up, the figure facing +z (as depth3_instance's yaw 0),
 * its feet on y = 0 at the origin; +x is its LEFT.
 *
 * DETERMINISTIC: the same numbers (and seed) give the same mesh and
 * palette, vertex for vertex, every run (core/hash.h; no clock, no rand).
 *
 * OWNERSHIP: everything is the caller's: the arrays a Skin3Build writes
 * into (it only borrows them), the skeleton and the palettes (values).
 * Nothing allocates.
 *
 * Example (from labs/game/lab_people.c):
 *     static Skin3Vertex verts[SKIN3_FIGURE_MAX_VERTICES];
 *     static Uint16 numbers[SKIN3_FIGURE_MAX_INDICES];
 *     const Skin3Body shape = skin3_body_random(seed);
 *     Skin3Skeleton skel;
 *     Skin3Build b;
 *     skin3_build_begin(&b, verts, SKIN3_FIGURE_MAX_VERTICES, numbers, SKIN3_FIGURE_MAX_INDICES);
 *     if (skin3_human_build(&shape, lod, &skel, &b)) (void)skin3_mesh_init(&mesh, d, verts, b.vertex_count, numbers, b.index_count);
 *     const Skin3Palette clothes = skin3_human_palette(seed, &shape);
 * ============================================================================= */
#pragma once

#include "render3d/skin3d.h"

/* Room a figure needs at its finest level (each generator stays within it),
 * and the levels of detail there are. */
enum { SKIN3_FIGURE_MAX_VERTICES = 4096, SKIN3_FIGURE_MAX_INDICES = 16384, SKIN3_FIGURE_LODS = 3 };

/* The paint slots the generators use (Skin3Vertex.paint, Skin3Palette). */
enum {
    SKIN3_PAINT_OWN    = 0,   /* the vertex's own colour (eyes) */
    SKIN3_PAINT_SKIN   = 1,   /* a person's skin; an animal's COAT */
    SKIN3_PAINT_HAIR   = 2,   /* a person's hair; an animal's MARKINGS (belly, mane, socks) */
    SKIN3_PAINT_TOP    = 3,   /* shirt, jacket, dress top */
    SKIN3_PAINT_BOTTOM = 4,   /* trousers or skirt */
    SKIN3_PAINT_SHOES  = 5,
    SKIN3_PAINT_ACCENT = 6,   /* a belt; antlers */
    SKIN3_PAINT_DARK   = 7,   /* a nose, hooves, a collar */
    SKIN3_PAINT_COAT   = SKIN3_PAINT_SKIN,
    SKIN3_PAINT_MARK   = SKIN3_PAINT_HAIR,
};

/* A person's bones, in skeleton order (+x the figure's left). */
enum {
    SKIN3_HUMAN_HIPS, SKIN3_HUMAN_SPINE, SKIN3_HUMAN_CHEST, SKIN3_HUMAN_NECK, SKIN3_HUMAN_HEAD,
    SKIN3_HUMAN_L_ARM, SKIN3_HUMAN_L_FOREARM, SKIN3_HUMAN_L_HAND,
    SKIN3_HUMAN_R_ARM, SKIN3_HUMAN_R_FOREARM, SKIN3_HUMAN_R_HAND,
    SKIN3_HUMAN_L_THIGH, SKIN3_HUMAN_L_SHIN, SKIN3_HUMAN_L_FOOT,
    SKIN3_HUMAN_R_THIGH, SKIN3_HUMAN_R_SHIN, SKIN3_HUMAN_R_FOOT,
    SKIN3_HUMAN_BONES
};

/* An animal's bones, in skeleton order: legs front left, front right,
 * hind left, hind right, three bones each (upper, lower, foot). */
enum {
    SKIN3_BEAST_PELVIS, SKIN3_BEAST_CHEST, SKIN3_BEAST_NECK, SKIN3_BEAST_HEAD, SKIN3_BEAST_TAIL, SKIN3_BEAST_TAIL_TIP,
    SKIN3_BEAST_FL_UPPER, SKIN3_BEAST_FL_LOWER, SKIN3_BEAST_FL_FOOT,
    SKIN3_BEAST_FR_UPPER, SKIN3_BEAST_FR_LOWER, SKIN3_BEAST_FR_FOOT,
    SKIN3_BEAST_HL_UPPER, SKIN3_BEAST_HL_LOWER, SKIN3_BEAST_HL_FOOT,
    SKIN3_BEAST_HR_UPPER, SKIN3_BEAST_HR_LOWER, SKIN3_BEAST_HR_FOOT,
    SKIN3_BEAST_BONES
};

/* Hair styles. */
typedef enum Skin3Hair { SKIN3_HAIR_NONE, SKIN3_HAIR_SHORT, SKIN3_HAIR_LONG, SKIN3_HAIR_BUN, SKIN3_HAIR_COUNT } Skin3Hair;

/* A person's shape (a value). Numbers outside their ranges are kept to them. */
typedef struct Skin3Body {
    float     height;         /* metres, soles to crown: 0.9 .. 2.2 */
    float     build;          /* 0 slight .. 1 heavy */
    float     sex;            /* 0 .. 1: shoulders broader towards 0, hips wider and a bust towards 1 */
    float     age;            /* 0 a small child (a big head, short legs) .. 0.3 grown .. 1 old (a stoop: skin3d_gait.h) */
    Skin3Hair hair;
    bool      skirt;          /* a skirt below the belt and bare legs, else trousers */
    bool      long_sleeves;   /* sleeves to the wrist, else to above the elbow */
} Skin3Body;

/* The animals there are. */
typedef enum Skin3Species { SKIN3_DOG, SKIN3_CAT, SKIN3_HORSE, SKIN3_DEER, SKIN3_SPECIES_COUNT } Skin3Species;

/* An animal's shape (a value). */
typedef struct Skin3Beast {
    Skin3Species species;
    float        size;      /* times the species' usual size: 0.5 .. 1.6 (a dog of 0.6: a small breed) */
    float        build;     /* 0 lean .. 1 stocky */
    float        legs;      /* times the usual leg length: 0.6 .. 1.4 */
    float        ears;      /* 0 hanging .. 1 standing up */
    bool         antlers;   /* a deer's (any species may wear them) */
} Skin3Beast;

/* Writes a figure into the caller's arrays (BORROWED: they must outlive the
 * build). Zeroed by skin3_build_begin; 'full' is set (and nothing more
 * written) when either array runs out. */
typedef struct Skin3Build {
    Skin3Vertex *vertices;
    Uint32       vertex_room, vertex_count;
    Uint16      *indices;
    Uint32       index_room, index_count;
    bool         full;
} Skin3Build;

/* Up to two bones and their shares (a value): how a piece follows the skeleton. */
typedef struct Skin3Bind {
    int   bone[2];
    float share[2];
} Skin3Bind;

/* One ring of a loft (a value): an ellipse round 'centre', its points at
 * centre + side cos a + front sin a; its bones; its paint and own colour;
 * 'under_paint' (not 0) paints the part of the ring facing away from
 * 'front' (sin a below -0.5: a belly). */
typedef struct Skin3Ring {
    Vec3      centre, side, front;
    Skin3Bind bind;
    int       paint, under_paint;
    Color     colour;
} Skin3Ring;

/* ---- The pieces --------------------------------------------------------------- */

/* Starts writing into 'vertices' (room for 'vertex_room') and 'indices' ('index_room'). */
void skin3_build_begin(Skin3Build *b, Skin3Vertex *vertices, Uint32 vertex_room, Uint16 *indices, Uint32 index_room);
/* One bone, all its own. */
Skin3Bind skin3_bind1(int bone);
/* 'a' and 'b' shared: 't' of it to 'b' (0: all 'a'). */
Skin3Bind skin3_bind2(int a, int b, float t);
/* A ring round 'centre' square to 'axis', 'r_side' across and 'r_front'
 * towards 'front_hint' (made square to the axis; it must not lie along it). */
Skin3Ring skin3_ring(Vec3 centre, Vec3 axis, Vec3 front_hint, float r_side, float r_front, Skin3Bind bind, int paint);
/* A tube through 'count' rings (2 or more), 'sides' points round each (3 to
 * 32), closed by a flat cap at the first and/or last ring when asked. */
void skin3_build_loft(Skin3Build *b, const Skin3Ring *rings, int count, int sides, bool cap_first, bool cap_last);
/* A squashed sphere: 'centre' and three half-axes ('side', 'up', 'front':
 * any lengths, square to each other), 'rings' bands from bottom to top (2
 * or more) of 'sides' points; from latitude 'from' to 'to' (radians, -pi/2
 * the bottom, pi/2 the top: the whole blob is -pi/2 .. pi/2, a cap of hair
 * 0 .. pi/2), bound and painted as given ('colour' its own colour). */
void skin3_build_blob(Skin3Build *b, Vec3 centre, Vec3 side, Vec3 up, Vec3 front, int rings, int sides, float from,
                      float to, Skin3Bind bind, int paint, Color colour);

/* ---- People ------------------------------------------------------------------- */

/* A person's shape from 'seed': children, grown-ups and the old, of both
 * sexes, every build, hair and clothes. */
Skin3Body skin3_body_random(Uint64 seed);
/* The colours a person wears from 'seed': a skin tone, hair (grey with
 * age), a top, trousers or a skirt, shoes, a belt. */
Skin3Palette skin3_human_palette(Uint64 seed, const Skin3Body *body);
/* Builds 'body' at level of detail 'lod' (0 .. SKIN3_FIGURE_LODS - 1, kept
 * to it): its skeleton into 'skel' (SKIN3_HUMAN_BONES bones) and its mesh
 * through 'b'. False when the arrays ran out ('b->full'). */
bool skin3_human_build(const Skin3Body *body, int lod, Skin3Skeleton *skel, Skin3Build *b);

/* ---- Animals ------------------------------------------------------------------ */

/* The species' usual animal. */
Skin3Beast skin3_beast_default(Skin3Species species);
/* One of 'species' from 'seed': its size, build, legs and ears varied. */
Skin3Beast skin3_beast_random(Skin3Species species, Uint64 seed);
/* The species' coats from 'seed' (coat, markings, nose and hooves). */
Skin3Palette skin3_beast_palette(Skin3Species species, Uint64 seed);
/* Builds 'beast' at 'lod': its skeleton (SKIN3_BEAST_BONES) and mesh. False when the arrays ran out. */
bool skin3_beast_build(const Skin3Beast *beast, int lod, Skin3Skeleton *skel, Skin3Build *b);
/* The height of the animal's back above its feet, metres (its size and legs taken in). */
float skin3_beast_height(const Skin3Beast *beast);
