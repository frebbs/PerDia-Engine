/* =============================================================================
 * systems/level3d_text_internal.h: what the level reader's four files share
 *                                  (not for a game)
 *
 * systems/level3d_text.h is cut in four by job: level3d_text.c checks the
 * game's tables and runs the two passes (and 'repeat', 'define', 'place');
 * level3d_text_values.c reads what carries the game's values (things,
 * lights, records, settings) and the places; level3d_text_solids.c makes
 * the single solids (box, block, prism, ramp, cut, steps);
 * level3d_text_rooms.c the rooms and walls round their gaps. This header
 * is the seam: the state of one pass over the text (L3Parse) and the few
 * functions the files call in each other.
 * A game includes systems/level3d_text.h and never this.
 *
 * Pattern: one L3Parse on level3_parse's stack for each pass; every
 * function takes it, returns false after noting the first mistake
 * (lineparse_fail), and a statement's words are read from a 'char **rest'
 * that moves along the caller's copy of the line (systems/lineparse.h).
 * Nothing is allocated and nothing outlives the call.
 *
 * THREE THINGS WAIT FOR THE LINES AFTER THEM, so they are kept open in the
 * L3Parse and written when a line of another sort (or the text's end)
 * comes: the last SOLID (a 'cut' line may still slant it), the last ROOM
 * ('gap' and 'open' lines still change its sides) and the last WALL (its
 * 'gap' lines).
 *
 * Example (from src/systems/level3d_text_solids.c): a statement, whole:
 *     Vec3 at;
 *     if (!level3_internal_vec(p, &rest, "prism", "its base (x y z)", &at)) return false;
 *     ...
 *     brush3_prism(&p->solid, vec3_add(at, p->origin), radius, height, (int)sides, o.mat.id);
 *     p->solid_open = true;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "systems/level3d_text.h"
#include "systems/lineparse.h"

/* A material a line may or may not have named. */
typedef struct L3Mat {
    bool set;
    int  id;     /* the game's number, when set */
} L3Mat;

/* The sides of a room, in the order of the words "north south east west
 * floor ceil". The first four are its walls. */
typedef enum L3Side { L3_NORTH, L3_SOUTH, L3_EAST, L3_WEST, L3_FLOOR, L3_CEIL, L3_SIDE_COUNT } L3Side;

/* The option words of a room, a wall or a 'default' line. */
typedef struct L3Opts {
    bool  thick_set, lintel_set;
    float thick;                                    /* a room's walls, metres */
    float lintel;                                   /* how deep the trim over a gap is; 0: to the top of the wall */
    L3Mat mat, walls, floor, ceil, trim, roof;
    L3Mat side[4];                                  /* 'north <m>' ...: one wall's own material (L3_NORTH .. L3_WEST) */
} L3Opts;

/* One gap. In a WALL (a doorway, a window): 'from' .. 'to' along the wall
 * (x for north and south, z for east and west), y0 .. y1 tall. In a FLOOR
 * or a CEILING (a shaft, a hatch): 'from' .. 'to' along x and z0 .. z1.
 * World coordinates. */
typedef struct L3Gap {
    int   side;        /* an L3Side */
    float from, to;
    float y0, y1;      /* a wall's gap: its bottom and its top */
    float z0, z1;      /* a floor's or a ceiling's gap */
    float lintel;      /* the trim over it, metres deep; 0: to the top of the wall */
    int   trim;        /* what that trim is made of */
} L3Gap;

/* A room being written: the space inside, and what its lines asked for. */
typedef struct L3Room {
    Vec3  lo, hi;                   /* the space walked in; the walls are built outside it */
    float thick, lintel;
    int   walls[4], floor, ceil, trim, roof;   /* materials (the game's numbers) */
    bool  open[L3_SIDE_COUNT];      /* a side left out */
    L3Gap gaps[LEVEL3_ROOM_GAPS];
    int   gap_count;
    int   line;                     /* the 'room' line */
} L3Room;

/* A 'wall' being written: a wall of its own from one point to another,
 * along x or along z. */
typedef struct L3Wall {
    bool  along_x;                  /* it runs along x (else along z) */
    float from, to;                 /* along it */
    float c0, c1;                   /* across it: the two faces (the line it was given on is their middle) */
    float y0, y1;
    float lintel, floor_thick;
    int   mat, trim;
    L3Mat floor;                    /* set: a slab of this under every gap that reaches the wall's foot */
    L3Gap gaps[LEVEL3_ROOM_GAPS];   /* their 'side' is L3_NORTH */
    int   gap_count;
    int   line;
} L3Wall;

/* A group of lines between 'define <name>' and 'end': where its lines are
 * in the text being read (BORROWED: the text outlives the pass). */
typedef struct L3Define {
    char        name[LEVEL3_NAME_LEN];
    const char *text;    /* the first line after 'define' */
    int         line;    /* the 'define' line's number */
    int         lines;   /* lines between 'define' and 'end' */
} L3Define;

/* How many records of each sort the text has held so far: counted in both
 * passes, whether or not they fit the caller's arrays. */
typedef struct L3Seen {
    int brushes, things, lights, points, areas, settings, records;
} L3Seen;

/* One pass over a level's text. */
typedef struct L3Parse {
    LineParse          lp;             /* the line number and the first mistake */
    const Level3Words *words;          /* BORROWED: the game's tables */
    Level3            *out;            /* BORROWED: the caller's level */
    bool               write;          /* false: the first pass, which writes nothing to '*out' */
    L3Seen             seen;
    int                statements;     /* lines that held a statement */
    Vec3               origin;         /* added to every place read ('origin', 'repeat', 'place') */
    L3Opts             defaults;       /* the 'default' lines so far */
    bool               solid_open;     /* 'solid' waits for a 'cut' */
    Brush3             solid;
    Level3Surface      solid_surface;
    float              solid_turn;     /* 'turn': radians about the upright line through 'solid_pivot', when written */
    Vec3               solid_pivot;
    bool               room_open;      /* 'room' waits for 'gap' and 'open' */
    L3Room             room;
    bool               wall_open;      /* 'wall' waits for 'gap' */
    L3Wall             wall;
    bool               has_spawn;
    Vec3               spawn;
    float              spawn_yaw;
    Uint64             settings_set;   /* bit i: settings[i] of the game's table has had its 'set' line */
    L3Define           defines[LEVEL3_MAX_DEFINES];
    int                define_count;
    bool               defining;       /* between 'define' and 'end': the lines are kept, not run */
    bool               placing;        /* a group's lines are being run ('place', or the try at its 'end') */
} L3Parse;

/* ---- level3d_text.c ------------------------------------------------------ */

/* True if both strings are the same (case counts). */
bool level3_internal_same(const char *a, const char *b);

/* True if 'word' can be a name: 1 .. LEVEL3_NAME_LEN - 1 letters, digits, _ . - */
bool level3_internal_name_ok(const char *word);

/* The next word of the line as a number into '*out'. A mistake (no word,
 * or not a number) names the statement 'stmt' and 'what' the number is. */
bool level3_internal_num(L3Parse *p, char **rest, const char *stmt, const char *what, float *out);

/* Three numbers into '*out' (x y z). The origin is NOT added. */
bool level3_internal_vec(L3Parse *p, char **rest, const char *stmt, const char *what, Vec3 *out);

/* The next word as one of the game's materials, after the option word
 * 'after' ("mat", "floor" ...), into '*out' (set). */
bool level3_internal_material(L3Parse *p, char **rest, const char *after, L3Mat *out);

/* Notes the mistake of a word the statement 'stmt' does not know. Returns false. */
bool level3_internal_unknown(L3Parse *p, const char *stmt, const char *word);

/* True at the end of the line; a word still there is the mistake above. */
bool level3_internal_end(L3Parse *p, char **rest, const char *stmt);

/* ---- level3d_text_values.c ----------------------------------------------- */

/* The statements that make records, each handed the rest of its line. */
bool level3_internal_thing(L3Parse *p, const Level3Kind *kind, char *rest);
bool level3_internal_record(L3Parse *p, const Level3RecordKind *kind, char *rest);
bool level3_internal_light(L3Parse *p, char *rest, bool spot);
bool level3_internal_spawn(L3Parse *p, char *rest);
bool level3_internal_point(L3Parse *p, char *rest);
bool level3_internal_area(L3Parse *p, char *rest);
bool level3_internal_set(L3Parse *p, char *rest);

/* A name (of a point, an area, a thing, a group) from the next word into
 * 'out' (LEVEL3_NAME_LEN bytes). */
bool level3_internal_name(L3Parse *p, char **rest, const char *stmt, char *out);

/* True if 'word' is one of the reader's own option words of a 'light' or
 * a 'spot' line (a game's light key may not take it). */
bool level3_internal_light_word(const char *word);

/* ---- level3d_text_solids.c ----------------------------------------------- */

/* Counts one brush and, in the writing pass with room left, copies '*b'
 * and its surface into the caller's arrays. */
void level3_internal_emit_brush(L3Parse *p, const Brush3 *b, const Level3Surface *surface);

/* One box of a room, a wall or a staircase with the surface '*s'; nothing
 * when it would have no size (two gaps side by side leave no wall between
 * them). */
void level3_internal_emit_box(L3Parse *p, Vec3 lo, Vec3 hi, const Level3Surface *s);

/* Writes the solid kept open for a 'cut', if there is one (turned, if its
 * line said 'turn'). */
void level3_internal_flush_solid(L3Parse *p);

/* A side's word ("north" ... "ceil") as an L3Side, or -1. */
int level3_internal_side(const char *word);

/* Two corners in any order into a sorted 'lo' and 'hi', the origin added. */
void level3_internal_corners(const L3Parse *p, Vec3 a, Vec3 b, Vec3 *lo, Vec3 *hi);

/* The statements that make solids, each handed the rest of its line. */
bool level3_internal_box(L3Parse *p, char *rest, bool block);   /* 'box' (two corners) or 'block' (foot and size) */
bool level3_internal_prism(L3Parse *p, char *rest);
bool level3_internal_ramp(L3Parse *p, char *rest);
bool level3_internal_cut(L3Parse *p, char *rest);
bool level3_internal_steps(L3Parse *p, char *rest);

/* ---- level3d_text_rooms.c ------------------------------------------------ */

/* Writes the room or the wall kept open for 'gap' and 'open': its floor,
 * its ceiling and its walls round their gaps. */
void level3_internal_flush_walls(L3Parse *p);

bool level3_internal_room(L3Parse *p, char *rest);
bool level3_internal_wall(L3Parse *p, char *rest);
bool level3_internal_gap(L3Parse *p, char *rest);
bool level3_internal_open(L3Parse *p, char *rest);
bool level3_internal_default(L3Parse *p, char *rest);
