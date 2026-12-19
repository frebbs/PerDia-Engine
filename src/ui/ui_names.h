/* =============================================================================
 * ui/ui_names.h: names in the world, chosen and placed: the one way to put a
 * word on a point of a 3D world
 *
 * WHAT. A name for a thing the picture shows (a sun, a planet, a ring, a
 * followed asteroid) is a LABEL PINNED TO A POINT of the world: ui_pin
 * (ui/ui.h), a small mark on the thing and beside it its name on a small
 * panel of the interface, with an optional second line (a state, a number).
 * It is drawn in the interface's own type, the same size whatever the zoom,
 * always upright and readable, and never hidden by the world (decided
 * 2026-12-09).
 *
 * WHICH ARE SHOWN. The caller hands ALL its names every pass, each with a
 * RANK (how much it matters), and this chooses:
 *   - a name whose thing is too small on the picture to tell apart is left
 *     out: its SPAN (a size in the world that goes with it, an orbit's
 *     radius) must look at least UI_NAME_MIN_PX wide (0: always shown);
 *   - a name whose point is off the picture, or behind the eye, is left
 *     out, unless it asks for an ARROW at the picture's edge that points
 *     the way to it (a thing the person must be able to find);
 *   - the names are placed in the order of their rank, the highest first:
 *     ui_pin moves a later label clear of the earlier ones, so the one that
 *     matters most keeps its place;
 *   - a name whose point lies within UI_NAME_CROWD_PX of a higher one's
 *     point on the picture is left out: two marks on one spot are read as
 *     one thing, and the higher name is enough.
 * The choice (ui_name_choose) is pure arithmetic on where the points fall,
 * tested headless (tests/test_ui_names.c).
 *
 * A NAME ON A FAST THING (optional: 'width', 'travel', 'calm'). A name pinned
 * to a thing that moves more than its own width a frame jumps with it and
 * cannot be read (a planet sped up eight times may go round half its orbit
 * a frame). Such a name is HELD: the caller says how wide the thing is, how
 * far it went along its path since the frame before (the length of its
 * smear: render3d/smear3d.h) and a CALM place for its name, steady from
 * frame to frame and on its path (an orbit's point where a long exposure
 * shows the body most: its aphelion; the mean of where it was in the last
 * second). The name is pinned on the thing while it moves less than
 * UI_NAME_FAST of its widths a frame, on the calm place from twice that, and
 * in between part of the way from one to the other (along 'way', the
 * thing's own path to the calm place, when given: an orbit's line; else
 * straight), by a smooth step in the speed: while the speed holds, the name
 * never jumps and never moves faster than about one of the thing's widths a
 * frame. (A speed that leaps, a speed-up button pressed, moves it to its
 * new place at once, as it changes the thing's look.) A thing seen smaller
 * than UI_NAME_MOVER_PX counts as that wide (a dot that moves a few pixels
 * a frame is readable). ui_name_point says where, tested headless.
 *
 * THE TWO WAYS ROUND (decided 2026-12-09). On a closed path there are two
 * ways from the thing to its calm place, and the shorter one changes sides
 * where the thing passes the point opposite the calm place (an orbit's
 * perihelion, opposite its aphelion): a name partly held along the shorter
 * way alone would jump there from one side of the orbit to the other, half
 * the orbit in one frame. No place along the path alone can avoid it: a
 * name that is partly held all the way round must leave the path
 * somewhere. So a caller with a closed path gives both ways ('way' and
 * 'way_other', either order), and the name is mixed from its point along
 * each, by a smooth step in the share of the whole round that each way is
 * (ui_name_side): along the shorter way alone while it is less than half a
 * round by UI_NAME_CROSS, then crossing over smoothly, inside the path, to
 * the other while the thing passes the opposite point. Where the two ways
 * are equal the mix is the same from either side, so the name never jumps.
 *
 * WHERE TO CALL IT: in both passes of the interface (ui/ui.h: the tick's and
 * the frame's), with the UiView of the camera the world is drawn with. The
 * points should be where the frame DRAWS the things (ahead of the state, if
 * the world draws its bodies there), so a name stays on its moving thing.
 *
 * A NAME THAT IS A BUTTON (decided 2026-12-09): with 'button' the name can
 * be clicked, and ui_names_click says which was, in the tick's pass; the
 * caller acts on it (flies to the thing named).
 *
 * Ownership: nothing is kept; the names and their texts are read during the
 * call only.
 *
 * Example:
 *     UiName names[] = { { .at = sun, .text = "SUN", .rank = 9 },
 *                        { .at = earth, .text = "EARTH", .rank = 5, .span = 1.0f, .arrow = true } };
 *     ui_names(ui, &view, names, 2);                  // both passes
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/uiview.h"
#include "ui/ui.h"

enum { UI_NAMES_MAX = 64 };   /* the most names one call places (more are left out, the lowest ranks first) */

/* The smallest a thing's span may look for its name to show, and how near
 * two marks may fall before the lower name is left out (the picture's
 * logical units: 1920 across). */
#define UI_NAME_MIN_PX 60.0f
#define UI_NAME_CROWD_PX 24.0f
/* A FAST THING'S NAME (above): held from UI_NAME_FAST of its widths a
 * frame, wholly on the calm place from twice that; the least width a thing
 * counts as on the picture (logical units). */
#define UI_NAME_FAST 1.0f
#define UI_NAME_MOVER_PX 12.0f
/* THE TWO WAYS ROUND (above): a partly held name crosses from one way to the
 * other while the shorter way is within this share of a whole round of half
 * a round (0 .. 0.5: 0 is a jump, 0.5 a mix all the way round). TUNED for the
 * screen: the name stays on the path for half the round and crosses over in
 * the other half, never more than about twice as far in a frame as its thing
 * moves (tests/test_ui_names.c; 0.35 and 0.5 measured hardly different). */
#define UI_NAME_CROSS 0.25f

/* One name. */
typedef struct UiName {
    Vec3        at;      /* the point named, in the world */
    const char *text;    /* the name: short, plain ASCII capitals (BORROWED for the call) */
    const char *sub;     /* NULL, or a second, smaller line: a state, a number */
    float       rank;    /* how much it matters: the higher is placed first and wins a crowded spot */
    float       span;    /* a size in the world that goes with it (an orbit's radius): it must look at least
                          * UI_NAME_MIN_PX on the picture for the name to show. 0: always */
    bool        arrow;   /* off the picture: an arrow at its edge points the way (else the name is left out) */
    bool        button;  /* the name can be clicked (ui_pin_button): ui_names_click says which was (a place to
                          * fly to). Its words must differ from every other button's (they make its id) */
    /* A FAST THING (above; all 0: the name stays on 'at'). */
    float       width;   /* the thing's width (world) */
    float       travel;  /* how far it went along its path since the frame before (world) */
    Vec3        calm;    /* where its name is held while it is fast: steady, on its path */
    const Vec3 *way;     /* NULL, or the way from 'at' to 'calm' along the thing's path, 'way_count' points from 'at'
                          * (BORROWED for the call): a name partly held moves along it (on an orbit's line), not straight */
    const Vec3 *way_other;   /* NULL, or on a closed path the other way round from 'at' to 'calm', 'way_count' points
                              * (BORROWED): the name is mixed from the two (THE TWO WAYS ROUND) and never jumps */
    int         way_count;
} UiName;

/* Where one name's point falls (ui_name_see). */
typedef struct UiNameSeen {
    Vec2  at;        /* on the picture (logical units) */
    bool  ahead;     /* the camera can show it (not behind the eye) */
    bool  inside;    /* ... and it falls inside the picture */
    float span_px;   /* its span as seen (0: no span) */
} UiNameSeen;

/* How much a fast thing's name is held on its calm place (0: on 'at', 1:
 * on 'calm'): a smooth step from UI_NAME_FAST to twice that in the
 * widths it moved since the frame before, as seen in 'view'. Pure. */
float ui_name_hold(const UiView *view, const UiName *l);
/* THE TWO WAYS ROUND (above): the weight of the point along a way 'way' long against the one along the other
 * way, 'other' long (both world): 1 while 'way' is less than half the whole round by more than
 * UI_NAME_CROSS of it, 0 while it is more than half by that, a smooth step between, and one half where they are equal. Pure. */
float ui_name_side(float way, float other);
/* Where the name is pinned: 'at', or toward 'calm' by ui_name_hold (that share of the way along 'way'
 * when there is one, mixed with the same share along 'way_other' by ui_name_side when that is given;
 * else of the straight line). Pure. */
Vec3 ui_name_point(const UiView *view, const UiName *l);

/* Where 'l' falls in 'view' (where its name is pinned: ui_name_point). Pure. */
void ui_name_see(const UiView *view, const UiName *l, UiNameSeen *out);

/* THE CHOICE (above): which of 'count' names (with where they fall, 'seen')
 * are shown, as indices into 'order' (room for 'count'), in the order they
 * are to be placed: the highest rank first, equal ranks in the order given.
 * Returns how many. Pure. */
int ui_name_choose(const UiName *labels, const UiNameSeen *seen, int count, int *order);

/* Chooses and places the names (ui_pin, an arrow for those that ask), in
 * either pass of the interface. Returns how many were placed. */
int ui_names(Ui *ui, const UiView *view, const UiName *labels, int count);
/* ui_names, and '*clicked' (may be NULL) the index into 'labels' of a name with 'button' that was clicked
 * (or confirmed) in this pass, else -1. Read it in the TICK's pass: the frame's pass
 * only draws. */
int ui_names_click(Ui *ui, const UiView *view, const UiName *labels, int count, int *clicked);
