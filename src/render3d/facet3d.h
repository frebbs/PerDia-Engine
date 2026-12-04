/* =============================================================================
 * render3d/facet3d.h: a kit of faceted shapes for the lit pass: strips and
 * sweeps along x, raised panels with chamfered borders, quads and fans lit
 * on a hinted side, lathed prisms with chamfered corners; an optional BEND
 * that curves them as they are written, and a FINISH picked by colour
 *
 * THE PATTERN: a BUILDER (Facet3Build) fills the caller's array of
 * Depth3Vertex, three a triangle, whole triangles only. The array is then
 * usually kept as a retained mesh (depth3_mesh_init / depth3_mesh_refill,
 * render3d/depth3d_mesh.h) and placed every frame by instances. Nothing is
 * drawn here and no Depth3 is needed: the functions only write vertices.
 *
 * THE BUILD'S SPACE: most hard-surface architecture is a CROSS-SECTION (a
 * line in z and y) swept along x: a corridor's outline, a wall's facets, a
 * rail. A point of the cross-section is a Facet3Pt (z, y), and the shapes
 * turn such lines into triangles:
 *   - a STRIP: a line of the cross-section swept from x0 to x1, cut into
 *     pieces no longer than the builder's 'piece' along x (so a BEND, below,
 *     curves it smoothly);
 *   - a SWEEP: a strip whose two long edges need not span the same x (a
 *     trapezoid: a bevel that narrows towards a panel's face);
 *   - a PANEL: one flat facet RAISED a little, with a narrow chamfered
 *     border on all four sides (creases that catch the light);
 *   - a QUAD and a FAN: flat pieces placed corner by corner (a rib's facets,
 *     a window's jamb), small enough that they need no cutting;
 *   - a LATHE: a profile turned round an axis, not smoothly but as a prism
 *     of a few faces with their corners chamfered (a column, a mast, a hub).
 *
 * WHICH SIDE IS LIT: a strip's normal is x crossed with its line's
 * direction, (0, -dz, dy). So a strip faces into a room when the room's
 * outline is walked floor (near to far, -z), far wall (up), ceiling (far to
 * near), near wall (down). A quad or a fan is given a HINT instead: any
 * direction on the side that should be lit. A lathe's bands face out when
 * its profile is walked with 's' growing. Every triangle's corners are
 * ordered anticlockwise seen from its lit side.
 *
 * THE BEND: an optional function of the caller's that maps each point and
 * normal from the build's space into the mesh's, as it is written: a deck
 * built flat comes out bent round a ring, a straight wall round an arc.
 * NULL: the points are written as given. It should be a rigid turn at each
 * point (a normal stays length 1; the lit side stays the lit side).
 *
 * THE FINISH: the builder holds a small table of colours with a shine and a
 * gloss each (depth3_material_shine). Every vertex's material code is its
 * colour's finish over the builder's 'pattern'; a colour not in the table
 * gets the pattern alone (no shine). So a surface's colour says its finish
 * too, and a colour added later is given one by one more line, not left
 * matte by every builder. An entry may also say its LATHE CHAMFERS turn to
 * the builder's EDGE colour (a satin metal whose creases are polished).
 *
 * OWNERSHIP: the builder BORROWS 'v' (the caller owns it; it must outlive
 * the build) and 'bend_user'; it owns nothing and allocates nothing. Every
 * array handed to a function is only read during the call. Pure: the same
 * calls give the same vertices, bit for bit.
 *
 * Example (from labs/game/lab_facet.c, a panelled wall bent round an arc):
 *     Facet3Build b;
 *     facet3_build_init(&b, out, max);
 *     b.bend = arc_bend;                       // the lab's: x round a circle
 *     b.bend_user = &ARC_RADIUS;
 *     b.panel_face = SILVER;
 *     b.edge = EDGE;
 *     (void)facet3_finish_add(&b, SILVER, 0.55f, 0.35f, true);
 *     (void)facet3_finish_add(&b, EDGE, 0.9f, 0.9f, false);
 *     facet3_panel(&b, x0, x1, facet3_pt(0.0f, 0.0f), facet3_pt(0.0f, 1.2f));
 *     return b.count;                          // the vertices written
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render3d/depth3d.h"   /* Depth3Vertex, depth3_material_shine; Color and Vec3 through it */

/* A point of the cross-section: z across, y up. */
typedef struct Facet3Pt {
    float z, y;
} Facet3Pt;

/* The point (z, y), by value. */
static inline Facet3Pt facet3_pt(float z, float y)
{
    return (Facet3Pt){ z, y };
}

/* The point a fraction 't' of the way from 'a' to 'b'. */
static inline Facet3Pt facet3_pt_lerp(Facet3Pt a, Facet3Pt b, float t)
{
    return (Facet3Pt){ a.z + (b.z - a.z) * t, a.y + (b.y - a.y) * t };
}

/* The cross-section's point 'p' at 'x' along the sweep, as a point of the build's space. */
static inline Vec3 facet3_at_x(Facet3Pt p, float x)
{
    return vec3(x, p.y, p.z);
}

/* A BEND: maps 'point' and its unit 'normal' from the build's space into
 * the mesh's, writing '*out_point' and '*out_normal'. 'user' is the
 * builder's bend_user, BORROWED (the caller's numbers: a radius, a turn). */
typedef void (*Facet3Bend)(const void *user, Vec3 point, Vec3 normal, Vec3 *out_point, Vec3 *out_normal);

/* One line of the finish table: a colour (matched exactly on r, g and b)
 * and how much of it is a mirror and how sharp (depth3_material_shine's
 * 'shine' and 'gloss', 0..1). 'chamfer_to_edge': a lathe's corner chamfers
 * cut into a band of this colour take the builder's edge colour. */
typedef struct Facet3Finish {
    Color color;
    float shine, gloss;
    bool  chamfer_to_edge;
} Facet3Finish;

enum { FACET3_MAX_FINISHES = 16 };   /* lines in a builder's finish table */
enum { FACET3_LATHE_MAX_SIDES = 16 }; /* a lathe's largest section, faces round it */

/* The array being filled and how. Fill it with facet3_build_init, then
 * change the fields wanted. A value: copying it copies the table, and both
 * copies then write into the same borrowed 'v'.
 * On purpose: once 'max' is reached further triangles are left out, whole
 * triangles only; 'count' says how many vertices were written. */
typedef struct Facet3Build {
    Depth3Vertex *v;             /* BORROWED: the caller's array, written from v[count] */
    int           count, max;    /* vertices written so far; room in 'v' */
    float         piece;         /* the longest piece of a strip along x, metres (<= 0: 1 m) */
    Facet3Bend    bend;          /* NULL: no bend, the points written as given */
    const void   *bend_user;     /* BORROWED: handed to 'bend' */
    float         pattern;       /* the material code under every finish (depth3_material_code; 0: plain) */
    Color         panel_face;    /* a panel's raised face */
    Color         edge;          /* a panel's borders and the chamfers of a finish with chamfer_to_edge
                                  * (alpha 0: none, they keep the face's or band's colour) */
    float         bevel;         /* a panel's border, metres (facet3_panel) */
    float         min_bevels;    /* a panel's facet must be this many bevels long and wide, or it is drawn flat (<= 0: 3) */
    float         chamfer;       /* a lathe's corner chamfer, a fraction of each face's half width, 0 .. 0.9 (0: sharp) */
    Facet3Finish  finishes[FACET3_MAX_FINISHES];
    int           finish_count;  /* lines of 'finishes' in use */
} Facet3Build;

/* Starts a build into 'v' (BORROWED, room for 'max' vertices): count 0,
 * 1 m pieces, no bend, plain pattern, an empty finish table, a pale grey
 * panel face and a paler edge, a 0.035 m bevel, 3 bevels at least, a
 * chamfer of 0.12. */
void facet3_build_init(Facet3Build *b, Depth3Vertex *v, int max);

/* Adds a line to the finish table (or changes the line of that colour, if
 * there is one). Returns false when the table is full (nothing added). */
bool facet3_finish_add(Facet3Build *b, Color c, float shine, float gloss, bool chamfer_to_edge);

/* The material code a vertex of colour 'c' gets: its finish over the
 * builder's pattern, or the pattern alone if 'c' is not in the table. */
float facet3_finish_code(const Facet3Build *b, Color c);

/* The unit normal of the line 'a' to 'b' in the cross-section, on its lit
 * side (see the top of the file); (0, 1) for a line of no length. */
Facet3Pt facet3_line_normal(Facet3Pt a, Facet3Pt b);

/* One triangle with normal 'n' (unit length, on the lit side); 'glow' is
 * its own light (0: none). The corners are put in the order that runs
 * anticlockwise seen from 'n', whatever order they came in. */
void facet3_tri(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 n, Color c, float glow);

/* A flat four-cornered piece, corners in order round it; its normal is
 * worked out from its diagonals and turned towards 'hint'. */
void facet3_quad(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 hint, Color c);

/* The same, glowing: 'glow' is its own light (0: none). */
void facet3_quad_glow(Facet3Build *b, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 hint, Color c, float glow);

/* A flat polygon at 'x', lit on the side 'facing' (+1: along +x, -1: back
 * along it). Drawn as a fan from pts[0]: every other corner must be seen
 * from it in a straight line. 'pts' ('count' of them) is only read. */
void facet3_fan(Facet3Build *b, float x, float facing, const Facet3Pt *pts, int count, Color c);

/* A sweep: the edge at 'a' runs from x a0 to a1, the edge at 'p' from p0
 * to p1; lit as the strip from 'a' to 'p'. */
void facet3_sweep(Facet3Build *b, Facet3Pt a, float a0, float a1, Facet3Pt p, float p0, float p1, Color c, float glow);

/* A strip: the line 'a' to 'p' swept from x0 to x1. */
void facet3_strip(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p, Color c, float glow);

/* A raised panel on the facet 'a' to 'p' (walked so its lit side is the
 * one wanted), from x0 to x1: a face of b->panel_face inset and raised by
 * b->bevel, and a chamfered border of b->edge (or the face's colour) on all
 * four sides. A facet too short or narrow to hold one is drawn as a plain
 * strip of the face's colour. */
void facet3_panel(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p);

/* The same with a border of 'bevel' metres instead of b->bevel (a panel
 * seen from far off wants a wide one). */
void facet3_panel_bevel(Facet3Build *b, float x0, float x1, Facet3Pt a, Facet3Pt p, float bevel);

/* A LATHE's axis: it starts at 'origin' and runs along 'along'; 'u' and 'v'
 * are at right angles to it and to each other (length 1 each). The section
 * has 'sides' faces (3 to FACET3_LATHE_MAX_SIDES), the middle of the first
 * 'phase' radians from u towards v. */
typedef struct Facet3LatheAxis {
    Vec3  origin, along, u, v;
    int   sides;
    float phase;
} Facet3LatheAxis;

/* A point of a lathe's profile: 's' metres along the axis, 'a' from the
 * axis to the faces (the apothem: to a face's middle, not its corner). The
 * band from this point to the next has colour 'c' and glow 'glow'. */
typedef struct Facet3LathePt {
    float s, a;
    Color c;
    float glow;
} Facet3LathePt;

/* Turns the profile 'pts' ('count' points, only read; walked with s
 * growing, so each band faces out) round the axis 'ax', each corner cut by
 * a chamfer of b->chamfer. A chamfer takes the builder's edge colour when
 * its band glows or its colour's finish says chamfer_to_edge, and never
 * glows (mullions between a band's panes); a band ACROSS the axis (a flat
 * end, a step) that does not glow keeps its colour in its chamfers: they
 * are no creases, only wedges of the same flat face. */
void facet3_lathe(Facet3Build *b, const Facet3LatheAxis *ax, const Facet3LathePt *pts, int count);
